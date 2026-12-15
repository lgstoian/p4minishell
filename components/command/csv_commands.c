/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file csv_commands.c
 * @brief `csv` grid verbs and the ONE bounded =EXPR recalculation core.
 *
 * @module command
 * @layer command
 * @domain data
 * @provides shell_command_csv, csv_substitute_refs, csv_format_field,
 *            csv_recalc_scratch_bytes, csv_sheet_recalc
 * @status experimental
 * @test tools/host_spreadsheet_gate.py,test/main/test_csv.c
 * @hard-rule ai-context.md#hard-rules
 *
 * Parsing of file rows is the pure `csv_split_line()` core in components/
 * storage (unit-tested, no I/O). File input follows the text-utility
 * contract: an explicit file wins, otherwise the active `< file` / pipe
 * source is used (`storage_resolve_input_source`). Every verb returns an
 * ERRORLEVEL (0 ok, 1 none/error, 2 usage) and honours `/b` bare output.
 *
 * Defining P4_CSV_PURE_CORE selects the dependency-free half of this single
 * source file: the shared formatter, reference walker and recalculation core.
 * It is the same code the firmware calls - never a host-only copy.
 */

#include "csv_commands.h"
#include "calc.h"

#ifndef P4_CSV_PURE_CORE
#include "command.h"
#include "storage.h"
#include "storage_commands.h"
#include "shell.h"
#include "batch.h"
#include "ansi_palette.h"
#include "esp_heap_caps.h"
#include "p4heap.h"
#endif

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef P4_CONFIG_CSV_MAX_COLS
#define P4_CONFIG_CSV_MAX_COLS 32
#endif

#ifndef P4_CONFIG_CSV_FIELD_BYTES
#define P4_CONFIG_CSV_FIELD_BYTES 256
#endif

#ifndef P4_CONFIG_CSV_ROWS_MAX
#define P4_CONFIG_CSV_ROWS_MAX 256
#endif

#ifndef P4_CONFIG_CSV_PASSES
#define P4_CONFIG_CSV_PASSES 8
#endif

/* ========================================================================
 * SHARED FIELD FORMATTER (pure; compiled in both the firmware and host builds)
 * ======================================================================== */

/** Format one field with RFC-4180 quoting (`"a""b"`), for files and pipes.
 *  Pure, unit-tested, shared with the `export` command (single quoting
 *  implementation). With @p out NULL (or @p out_size 0) returns the bytes
 *  needed including the terminator. */
size_t csv_format_field(const char *text, char *out, size_t out_size)
{
    bool needs_quotes;
    size_t need = 1;
    const char *p;

    if (text == NULL) {
        text = "";
    }
    needs_quotes = (strchr(text, ',') != NULL) || (strchr(text, '"') != NULL) ||
                   (strchr(text, '\n') != NULL) || (strchr(text, '\r') != NULL);
    for (p = text; *p != '\0'; p++) {
        need++;
        if (*p == '"') {
            need++;
        }
    }
    if (needs_quotes) {
        need += 2;
    }
    if (out == NULL || out_size == 0) {
        return need;
    }
    {
        size_t used = 0;
        if (needs_quotes) {
            if (used + 1 >= out_size) {
                out[0] = '\0';
                return need;
            }
            out[used++] = '"';
        }
        for (p = text; *p != '\0'; p++) {
            if (*p == '"') {
                if (used + 2 >= out_size) {
                    break;
                }
                out[used++] = '"';
                out[used++] = '"';
            } else {
                if (used + 1 >= out_size) {
                    break;
                }
                out[used++] = *p;
            }
        }
        if (needs_quotes && used + 1 < out_size) {
            out[used++] = '"';
        }
        out[(used < out_size) ? used : out_size - 1] = '\0';
    }
    return need;
}

#ifndef P4_CSV_PURE_CORE
/* ========================================================================
 * VERB LAYER (firmware only: SD, transcript, heap, environment)
 * ======================================================================== */

static void shell_command_csv_usage(void)
{
    shell_print_usage("Usage: csv rows|cols|cell|get|eval <file> [row col] [/b] [/q] [/v:NAME]");
    shell_print_usage("Usage: csv set <file> <row> <col> <value...>");
}

/** Options accepted anywhere on the `csv` line. */
typedef struct {
    bool bare;
    bool quiet;
    char var[64];
    bool has_var;
} csv_opts_t;

/** Split subcommand/file/indices/options out of argv.
 *  @return 0 on success, 2 on a usage error (already reported). */
static int csv_parse_args(int argc, char **argv, const char **sub_out,
                          const char **file_out, long *row_out, long *col_out,
                          csv_opts_t *opts_out, int *numbers_seen_out)
{
    const char *sub = NULL;
    const char *file = NULL;
    long numbers[2] = {0, 0};
    int numbers_seen = 0;
    int i;

    memset(opts_out, 0, sizeof(*opts_out));
    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        char *end = NULL;
        long value;

        if (arg == NULL || arg[0] == '\0') {
            continue;
        }
        if (arg[0] == '/') {
            if (strcasecmp(arg, "/b") == 0) {
                opts_out->bare = true;
            } else if (strcasecmp(arg, "/q") == 0) {
                opts_out->quiet = true;
            } else if (strncasecmp(arg, "/v:", 3) == 0 && strlen(arg) > 3 &&
                       strlen(arg) < sizeof(opts_out->var)) {
                snprintf(opts_out->var, sizeof(opts_out->var), "%s", arg + 3);
                opts_out->has_var = true;
            } else {
                shell_command_csv_usage();
                return 2;
            }
        } else if (sub == NULL) {
            sub = arg;
        } else if (file == NULL && (arg[0] < '0' || arg[0] > '9')) {
            file = arg;
        } else if (numbers_seen < 2) {
            value = strtol(arg, &end, 10);
            if (end == arg || *end != '\0' || value < 1 || value > 1000000) {
                shell_command_csv_usage();
                return 2;
            }
            numbers[numbers_seen++] = value;
        } else {
            shell_command_csv_usage();
            return 2;
        }
    }
    /* A digit-leading file name is ambiguous with a row index; prefer the
     * file when it exists on the card is overkill here, so document the
     * rule instead: the first non-option token after the subcommand is the
     * file unless it parses as a bare number and no file was seen yet and
     * a later token looks like a path. Keep it simple: numbers are indices,
     * the file is the first non-numeric token. */
    if (sub == NULL) {
        shell_command_csv_usage();
        return 2;
    }
    *sub_out = sub;
    *file_out = file;
    *row_out = numbers[0];
    *col_out = numbers[1];
    *numbers_seen_out = numbers_seen;
    return 0;
}

/** Heap helper: PSRAM first (bulk CSV buffers must stay out of the scarce
 *  internal DMA heap). Freed with heap_caps_free. */
static void *csv_alloc(size_t size)
{
    return p4heap_alloc_psram(size);
}

/** Open @p file_arg (or the redirected source) guarded on the SD card.
 *  @return FILE on success (caller closes + ends the session), NULL on
 *          failure after reporting. @p resolved_out holds the live path. */
static FILE *csv_open_source(const char *file_arg, char *resolved_out, size_t resolved_size,
                             shell_sd_session_t *session_out, const char *what)
{
    esp_err_t error;
    FILE *file;

    error = storage_resolve_input_source(file_arg, resolved_out, resolved_size);
    if (error == ESP_ERR_NOT_FOUND) {
        shell_transcript_append_text("csv: no input file given and no input redirection active\n");
        shell_command_csv_usage();
        return NULL;
    }
    if (error != ESP_OK) {
        shell_print_error("csv: invalid path");
        return NULL;
    }
    if (shell_sd_begin(session_out) != ESP_OK) {
        shell_print_error("csv: SD card not present - insert and retry");
        return NULL;
    }
    file = fopen(resolved_out, "r");
    if (file == NULL) {
        shell_print_error("csv: cannot open %s (%s)", resolved_out, strerror(errno));
        shell_sd_end(session_out, what);
        return NULL;
    }
    return file;
}

/** Store @p value into the `/v:NAME` variable. */
static int csv_store_var(const csv_opts_t *opts, const char *value)
{
    if (!opts->has_var) {
        return 0;
    }
    if (shell_env_set(opts->var, value) != ESP_OK) {
        shell_print_error("csv: cannot store '%s' (bad name or table full)", opts->var);
        return 1;
    }
    return 0;
}

/** Read the next non-blank line. @return false at EOF. */
static bool csv_next_row(FILE *file, char *line, size_t size)
{
    while (fgets(line, (int)size, file) != NULL) {
        const char *p = line;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            p++;
        }
        if (*p != '\0') {
            return true;
        }
    }
    return false;
}

static int csv_cmd_rows(const char *file_arg, const csv_opts_t *opts)
{
    char resolved[P4_CONFIG_SD_PATH_BYTES];
    shell_sd_session_t session;
    FILE *file;
    char *line;
    long rows = 0;
    int rc = 0;

    line = csv_alloc(P4_CONFIG_TEXT_LINE_BYTES);
    if (line == NULL) {
        shell_print_error("csv: out of memory");
        return 1;
    }
    file = csv_open_source(file_arg, resolved, sizeof(resolved), &session, "csv");
    if (file == NULL) {
        heap_caps_free(line);
        return 2;
    }
    while (csv_next_row(file, line, P4_CONFIG_TEXT_LINE_BYTES)) {
        rows++;
    }
    fclose(file);
    shell_sd_end(&session, "csv");
    if (!opts->quiet) {
        if (!opts->bare) {
            shell_print_field_num("rows:", rows);
        } else {
            shell_transcript_appendf("%ld\n", rows);
        }
    }
    if (rows == 0) {
        rc = 1;
    } else if (opts->has_var) {
        char value[32];
        snprintf(value, sizeof(value), "%ld", rows);
        rc = csv_store_var(opts, value);
    }
    heap_caps_free(line);
    return rc;
}

static int csv_cmd_cols(const char *file_arg, const csv_opts_t *opts)
{
    char resolved[P4_CONFIG_SD_PATH_BYTES];
    shell_sd_session_t session;
    FILE *file;
    char *line;
    char *scratch;
    csv_field_t *fields;
    long cols = 0;
    int rc = 0;

    line = csv_alloc(P4_CONFIG_TEXT_LINE_BYTES);
    scratch = csv_alloc((size_t)P4_CONFIG_CSV_MAX_COLS * P4_CONFIG_CSV_FIELD_BYTES);
    fields = csv_alloc((size_t)P4_CONFIG_CSV_MAX_COLS * sizeof(csv_field_t));
    if (line == NULL || scratch == NULL || fields == NULL) {
        shell_print_error("csv: out of memory");
        heap_caps_free(line);
        heap_caps_free(scratch);
        heap_caps_free(fields);
        return 1;
    }
    file = csv_open_source(file_arg, resolved, sizeof(resolved), &session, "csv");
    if (file == NULL) {
        heap_caps_free(line);
        heap_caps_free(scratch);
        heap_caps_free(fields);
        return 2;
    }
    if (csv_next_row(file, line, P4_CONFIG_TEXT_LINE_BYTES)) {
        cols = csv_split_line(line, scratch,
                              (size_t)P4_CONFIG_CSV_MAX_COLS * P4_CONFIG_CSV_FIELD_BYTES,
                              fields, P4_CONFIG_CSV_MAX_COLS);
    }
    fclose(file);
    shell_sd_end(&session, "csv");
    if (!opts->quiet) {
        if (!opts->bare) {
            shell_print_field_num("cols:", cols);
        } else {
            shell_transcript_appendf("%ld\n", cols);
        }
    }
    if (cols == 0) {
        rc = 1;
    } else if (opts->has_var) {
        char value[32];
        snprintf(value, sizeof(value), "%ld", cols);
        rc = csv_store_var(opts, value);
    }
    heap_caps_free(line);
    heap_caps_free(scratch);
    heap_caps_free(fields);
    return rc;
}

static int csv_cmd_cell(const char *file_arg, long row, long col, int numbers_seen,
                        const csv_opts_t *opts)
{
    char resolved[P4_CONFIG_SD_PATH_BYTES];
    shell_sd_session_t session;
    FILE *file;
    char *line;
    char *scratch;
    csv_field_t *fields;
    long current = 0;
    int found = 0;
    int rc;

    if (numbers_seen < 2) {
        shell_command_csv_usage();
        return 2;
    }
    if (row > P4_CONFIG_CSV_ROWS_MAX || col > P4_CONFIG_CSV_MAX_COLS) {
        shell_print_error("csv: cell out of range (max %d rows x %d cols)",
                          P4_CONFIG_CSV_ROWS_MAX, P4_CONFIG_CSV_MAX_COLS);
        return 1;
    }
    line = csv_alloc(P4_CONFIG_TEXT_LINE_BYTES);
    scratch = csv_alloc((size_t)P4_CONFIG_CSV_MAX_COLS * P4_CONFIG_CSV_FIELD_BYTES);
    fields = csv_alloc((size_t)P4_CONFIG_CSV_MAX_COLS * sizeof(csv_field_t));
    if (line == NULL || scratch == NULL || fields == NULL) {
        shell_print_error("csv: out of memory");
        heap_caps_free(line);
        heap_caps_free(scratch);
        heap_caps_free(fields);
        return 1;
    }
    file = csv_open_source(file_arg, resolved, sizeof(resolved), &session, "csv");
    if (file == NULL) {
        heap_caps_free(line);
        heap_caps_free(scratch);
        heap_caps_free(fields);
        return 2;
    }
    rc = 1;
    while (csv_next_row(file, line, P4_CONFIG_TEXT_LINE_BYTES)) {
        int n;
        current++;
        if (current != row) {
            continue;
        }
        n = csv_split_line(line, scratch,
                           (size_t)P4_CONFIG_CSV_MAX_COLS * P4_CONFIG_CSV_FIELD_BYTES,
                           fields, P4_CONFIG_CSV_MAX_COLS);
        if (col > n) {
            shell_print_error("csv: row %ld has %d column(s)", row, n);
            break;
        }
        {
            char *value = csv_alloc(P4_CONFIG_CSV_FIELD_BYTES + 1);
            if (value == NULL) {
                shell_print_error("csv: out of memory");
                break;
            }
            snprintf(value, P4_CONFIG_CSV_FIELD_BYTES + 1, "%.*s",
                     (int)fields[col - 1].len, scratch + fields[col - 1].off);
            if (!opts->quiet) {
                if (!opts->bare) {
                    shell_print_field("cell:", "R%ldC%ld = %s", row, col, value);
                } else {
                    shell_transcript_appendf("%s\n", value);
                }
            }
            found = (csv_store_var(opts, value) == 0);
            heap_caps_free(value);
        }
        rc = found ? 0 : 1;
        break;
    }
    if (rc == 1 && current < row) {
        shell_print_error("csv: file has %ld row(s)", current);
    }
    fclose(file);
    shell_sd_end(&session, "csv");
    heap_caps_free(line);
    heap_caps_free(scratch);
    heap_caps_free(fields);
    return rc;
}

/* ========================================================================
 * SET (in-place cell mutation)
 * ======================================================================== */

/** True when every double-quote in @p text is closed (`""` counts as one). */
static bool csv_quotes_balanced(const char *text)
{
    bool open = false;

    for (; *text != '\0'; text++) {
        if (*text == '"') {
            if (open && *(text + 1) == '"') {
                text++;
            } else {
                open = !open;
            }
        }
    }
    return !open;
}

/**
 * `csv set <file> <row> <col> <value...>`: replace one cell, 1-based.
 * Untouched rows stream through byte-for-byte; only the edited row is
 * re-quoted (RFC-4180 via the shared formatter). Ragged rows extend with
 * empty fields, missing trailing rows append as empty lines. Multi-line
 * quoted fields are refused rather than corrupted. Atomic temp+rename
 * behind a free-space estimate.
 */
static int csv_cmd_set(int argc, char **argv)
{
    char resolved[P4_CONFIG_SD_PATH_BYTES];
    shell_sd_session_t session;
    FILE *file = NULL;
    FILE *tmpf = NULL;
    char *line = NULL;
    char *scratch = NULL;
    csv_field_t *fields = NULL;
    char *value = NULL;
    char *tmp_path = NULL;
    const char *file_arg = NULL;
    long row = 0;
    long col = 0;
    long current = 0;
    size_t value_len = 0;
    int rc = 1;
    int i;

    if (argc < 6) {
        shell_command_csv_usage();
        return 2;
    }
    file_arg = argv[2];
    {
        char *end = NULL;
        row = strtol(argv[3], &end, 10);
        if (end == argv[3] || *end != '\0' || row < 1 || row > P4_CONFIG_CSV_ROWS_MAX) {
            shell_print_error("csv: row must be 1..%d", P4_CONFIG_CSV_ROWS_MAX);
            return 2;
        }
        col = strtol(argv[4], &end, 10);
        if (end == argv[4] || *end != '\0' || col < 1 || col > P4_CONFIG_CSV_MAX_COLS) {
            shell_print_error("csv: col must be 1..%d", P4_CONFIG_CSV_MAX_COLS);
            return 2;
        }
    }
    /* The value is the rest of the line rejoined (quoting survives: the
     * tokenizer strips quotes, the formatter below re-quotes as needed). */
    for (i = 5; i < argc; i++) {
        value_len += strlen(argv[i]) + 1;
    }
    value = csv_alloc(value_len + 1);
    if (value == NULL) {
        shell_print_error("csv: out of memory");
        return 1;
    }
    value[0] = '\0';
    for (i = 5; i < argc; i++) {
        if (i > 5) {
            strcat(value, " ");
        }
        strcat(value, argv[i]);
    }
    line = csv_alloc(P4_CONFIG_TEXT_LINE_BYTES);
    scratch = csv_alloc((size_t)P4_CONFIG_CSV_MAX_COLS * P4_CONFIG_CSV_FIELD_BYTES);
    fields = csv_alloc((size_t)P4_CONFIG_CSV_MAX_COLS * sizeof(csv_field_t));
    tmp_path = csv_alloc(P4_CONFIG_SD_PATH_BYTES + 8);
    if (line == NULL || scratch == NULL || fields == NULL || tmp_path == NULL) {
        shell_print_error("csv: out of memory");
        goto done;
    }
    file = csv_open_source(file_arg, resolved, sizeof(resolved), &session, "csv");
    if (file == NULL) {
        rc = 2;
        goto done;
    }
    snprintf(tmp_path, P4_CONFIG_SD_PATH_BYTES + 8, "%s.tmp", resolved);
    {
        uint64_t needed = (uint64_t)strlen(value) + P4_CONFIG_TEXT_LINE_BYTES;
        uint64_t reclaim = (uint64_t)storage_get_file_size(resolved);
        if (!storage_check_free_space(needed, reclaim, "csv")) {
            goto close;
        }
    }
    tmpf = fopen(tmp_path, "w");
    if (tmpf == NULL) {
        shell_print_error("csv: cannot write %s", tmp_path);
        goto close;
    }
    while (csv_next_row(file, line, P4_CONFIG_TEXT_LINE_BYTES)) {
        int n;
        size_t llen = strlen(line);
        current++;
        /* The shared line model caps rows at TEXT_LINE_BYTES; a fragment
         * that fills the buffer without a newline may be a longer row the
         * verbs cannot parse. Refuse rather than corrupt it on write-back. */
        if (llen + 1 >= P4_CONFIG_TEXT_LINE_BYTES && line[llen - 1] != '\n') {
            shell_print_error("csv: row %ld exceeds %d bytes", current,
                              P4_CONFIG_TEXT_LINE_BYTES - 1);
            goto fail;
        }
        if (!csv_quotes_balanced(line)) {
            shell_print_error("csv: row %ld holds a multi-line field (unsupported)", current);
            goto fail;
        }
        if (current != row) {
            /* Untouched rows pass through byte-for-byte (quoting style and
             * raggedness preserved). Blank lines are dropped: they are not
             * rows in the csv verbs' shared numbering. */
            fputs(line, tmpf);
            if (line[strlen(line) - 1] != '\n') {
                fputc('\n', tmpf);
            }
            continue;
        }
        n = csv_split_line(line, scratch,
                           (size_t)P4_CONFIG_CSV_MAX_COLS * P4_CONFIG_CSV_FIELD_BYTES,
                           fields, P4_CONFIG_CSV_MAX_COLS);
        if (n > P4_CONFIG_CSV_MAX_COLS) {
            shell_print_error("csv: row %ld is wider than %d columns", row,
                              P4_CONFIG_CSV_MAX_COLS);
            goto fail;
        }
        for (i = 0; i < col; i++) {
            const char *text = "";
            char field[P4_CONFIG_CSV_FIELD_BYTES + 1];
            size_t need;
            char *quoted;
            if (i == col - 1) {
                text = value;
            } else if (i < n) {
                /* Never truncate a preserved field: refuse instead. */
                if (fields[i].len > P4_CONFIG_CSV_FIELD_BYTES) {
                    shell_print_error("csv: row %ld col %d exceeds %d bytes",
                                      row, i + 1, P4_CONFIG_CSV_FIELD_BYTES);
                    goto fail;
                }
                snprintf(field, sizeof(field), "%.*s",
                         (int)fields[i].len, scratch + fields[i].off);
                text = field;
            }
            need = csv_format_field(text, NULL, 0);
            quoted = csv_alloc(need);
            if (quoted == NULL) {
                shell_print_error("csv: out of memory");
                goto fail;
            }
            csv_format_field(text, quoted, need);
            fputs(quoted, tmpf);
            heap_caps_free(quoted);
            if (i + 1 < col) {
                fputc(',', tmpf);
            }
        }
        fputc('\n', tmpf);
    }
    /* Past-EOF rows: blank lines do not count as rows (csv_next_row skips
     * them, matching `cell`/`eval` numbering), so pad with "," filler rows
     * that do count, then write the new row itself. */
    while (current + 1 < row) {
        fputc(',', tmpf);
        fputc('\n', tmpf);
        current++;
    }
    if (current + 1 == row) {
        /* The target row never streamed (empty file / short file). */
        for (i = 0; i < col; i++) {
            size_t need;
            char *quoted;
            need = csv_format_field(i == col - 1 ? value : "", NULL, 0);
            quoted = csv_alloc(need);
            if (quoted == NULL) {
                shell_print_error("csv: out of memory");
                goto fail;
            }
            csv_format_field(i == col - 1 ? value : "", quoted, need);
            fputs(quoted, tmpf);
            heap_caps_free(quoted);
            if (i + 1 < col) {
                fputc(',', tmpf);
            }
        }
        fputc('\n', tmpf);
    }
    {
        int flush_rc = fflush(tmpf);
        int close_rc = fclose(tmpf);
        tmpf = NULL;
        if (flush_rc != 0 || close_rc != 0) {
            shell_print_error("csv: cannot write %s", tmp_path);
            goto close;
        }
    }
    /* FATFS rename refuses to overwrite: remove-then-rename like the store. */
    remove(resolved);
    if (rename(tmp_path, resolved) != 0) {
        remove(tmp_path);
        shell_print_error("csv: cannot replace %s", resolved);
        goto close;
    }
    shell_print_ok("csv: R%ldC%ld set", row, col);
    rc = 0;
    goto close;
fail:
    if (tmpf != NULL) {
        fclose(tmpf);
        tmpf = NULL;
    }
    remove(tmp_path);
    rc = 1;
close:
    if (tmpf != NULL) {
        fclose(tmpf);
    }
    if (file != NULL) {
        fclose(file);
        shell_sd_end(&session, "csv");
    }
done:
    heap_caps_free(line);
    heap_caps_free(scratch);
    heap_caps_free(fields);
    heap_caps_free(value);
    heap_caps_free(tmp_path);
    return rc;
}

#endif /* P4_CSV_PURE_CORE */

/* ========================================================================
 * EVAL / RECALC CORE (pure; compiled in both firmware and host builds)
 * ======================================================================== */

/** Numeric value of a grid cell for reference substitution (VAL semantics:
 *  leading-numeric parses, anything else reads as 0). */
static double csv_cell_number(const char *text)
{
    char *end = NULL;
    double value;

    if (text == NULL) {
        return 0.0;
    }
    while (*text == ' ' || *text == '\t') {
        text++;
    }
    if (*text == '\0') {
        return 0.0;
    }
    value = strtod(text, &end);
    if (end == text || !isfinite(value)) {
        return 0.0;
    }
    return value;
}

/** Aggregate ids for range functions (SUM/AVG/MIN/MAX/COUNT over R:C rects). */
typedef enum {
    CSV_AGG_NONE = 0,
    CSV_AGG_SUM,
    CSV_AGG_AVG,
    CSV_AGG_MIN,
    CSV_AGG_MAX,
    CSV_AGG_COUNT
} csv_agg_t;

/** Match an aggregate name at @p p (case-insensitive, '(' required). */
static csv_agg_t csv_agg_name(const char *p, size_t *len_out)
{
    static const struct {
        const char *name;
        csv_agg_t id;
    } table[] = {
        {"SUM", CSV_AGG_SUM},
        {"AVG", CSV_AGG_AVG},
        {"MIN", CSV_AGG_MIN},
        {"MAX", CSV_AGG_MAX},
        {"COUNT", CSV_AGG_COUNT},
    };
    size_t i;

    for (i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        size_t n = strlen(table[i].name);
        const char *q;
        if (strncasecmp(p, table[i].name, n) != 0) {
            continue;
        }
        /* "SUMMARY" must not match SUM: only '(' (after spaces) counts. */
        q = p + n;
        while (*q == ' ' || *q == '\t') {
            q++;
        }
        if (*q == '(') {
            *len_out = (size_t)(q - p) + 1;
            return table[i].id;
        }
        return CSV_AGG_NONE;
    }
    return CSV_AGG_NONE;
}

/** Skip spaces, reporting the new position. */
static const char *csv_skip_spaces(const char *p)
{
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    return p;
}

/** Optional observer invoked once per in-range cell a formula references.
 *  The substitution walker owns ALL reference parsing; recalculation reuses
 *  the same walk to find dependencies, so the two can never disagree. */
typedef void (*csv_ref_fn)(void *ctx, long row, long col);
typedef struct {
    void *ctx;
    csv_ref_fn fn;
} csv_ref_sink_t;

/** Parse one R<row>C<col> corner (no range check; caller clips). */
static bool csv_parse_corner(const char **p, long *row_out, long *col_out)
{
    const char *q = csv_skip_spaces(*p);
    char *end = NULL;

    if ((*q != 'R' && *q != 'r') || !isdigit((unsigned char)*(q + 1))) {
        return false;
    }
    *row_out = strtol(q + 1, &end, 10);
    q = end;
    if ((*q != 'C' && *q != 'c') || !isdigit((unsigned char)*(q + 1))) {
        return false;
    }
    *col_out = strtol(q + 1, &end, 10);
    *p = end;
    return true;
}

/**
 * Parse the spreadsheet A1 form (one to three column letters + 1-based row).
 * Word-boundary guards keep calc's own tokens intact: `1E12` is a number,
 * `C2F(10)` is a function call, and `R1C1` is the legacy grid form.
 */
static bool csv_parse_a1_corner(const char *p, const char *prev,
                                long *row_out, long *col_out, const char **end_out)
{
    const char *q = csv_skip_spaces(p);
    long col = 0;
    int letters = 0;
    char *end = NULL;
    long row;

    if (prev != NULL &&
        (isalnum((unsigned char)*prev) || *prev == '_' ||
         *prev == '&' || *prev == '.')) {
        return false;
    }
    while (isalpha((unsigned char)*q)) {
        if (++letters > 3) {
            return false;
        }
        col = col * 26 + (toupper((unsigned char)*q) - 'A' + 1);
        if (col > 1000000L) {
            return false;
        }
        q++;
    }
    if (letters == 0 || !isdigit((unsigned char)*q)) {
        return false;
    }
    row = strtol(q, &end, 10);
    if (end == q || row < 1 || row > 1000000L) {
        return false;
    }
    /* C2F/F2C are calc functions, not cell C2 followed by an F. */
    if (csv_skip_spaces(end)[0] == '(') {
        return false;
    }
    /* R1C9 is the legacy form, never column R row 1 then C9. */
    if ((*end == 'C' || *end == 'c') && isdigit((unsigned char)*(end + 1))) {
        return false;
    }
    *row_out = row;
    *col_out = col;
    *end_out = end;
    return true;
}

/** Parse either addressing form at @p, normalising to 1-based row/col. */
static bool csv_parse_cell_corner(const char **p, long *row_out, long *col_out,
                                  const char *prev)
{
    const char *end = NULL;

    if (csv_parse_corner(p, row_out, col_out)) {
        return true;
    }
    if (csv_parse_a1_corner(*p, prev, row_out, col_out, &end)) {
        *p = end;
        return true;
    }
    return false;
}

/**
 * Try FN(corner1:corner2) at @p p for the range aggregates. Either addressing
 * form is accepted and corners normalize (any order); only in-grid cells
 * contribute, like single refs. COUNT tallies non-empty cells; the math
 * functions fold VAL-semantics numbers. When @p sink is non-NULL every
 * in-range cell is reported through the ONE reference walker.
 * @return true with *value set and *end past ')' on a full match.
 */
static bool csv_parse_range_agg(const char *p, char **cells, int rows, int cols,
                                double *value, const char **end,
                                const csv_ref_sink_t *sink)
{
    size_t skip = 0;
    csv_agg_t agg = csv_agg_name(p, &skip);
    long r1, c1, r2, c2;
    long rtop, rbot, cleft, cright;
    long r, c;
    long n = 0;
    double acc = 0.0;
    double extreme = 0.0;
    bool have = false;

    if (agg == CSV_AGG_NONE) {
        return false;
    }
    p += skip;
    if (!csv_parse_cell_corner(&p, &r1, &c1, NULL)) {
        return false;
    }
    p = csv_skip_spaces(p);
    if (*p != ':') {
        return false;
    }
    p = csv_skip_spaces(p + 1);
    if (!csv_parse_cell_corner(&p, &r2, &c2, NULL)) {
        return false;
    }
    p = csv_skip_spaces(p);
    if (*p != ')') {
        return false;
    }
    rtop = (r1 < r2) ? r1 : r2;
    rbot = (r1 > r2) ? r1 : r2;
    cleft = (c1 < c2) ? c1 : c2;
    cright = (c1 > c2) ? c1 : c2;
    /* Clip before folding: an absurd corner (A1:A1000000) must not turn a
     * bounded evaluation into a million-iteration loop. */
    if (rtop < 1) {
        rtop = 1;
    }
    if (cleft < 1) {
        cleft = 1;
    }
    if (rbot > rows) {
        rbot = rows;
    }
    if (cright > cols) {
        cright = cols;
    }
    if (rtop > rbot || cleft > cright) {
        *value = 0.0;
        *end = p + 1;
        return true;
    }
    for (r = rtop; r <= rbot; r++) {
        for (c = cleft; c <= cright; c++) {
            const char *text = cells[(r - 1) * cols + (c - 1)];
            if (sink != NULL && sink->fn != NULL && text != NULL) {
                sink->fn(sink->ctx, r, c);
            }
            if (agg == CSV_AGG_COUNT) {
                if (text != NULL && text[0] != '\0') {
                    n++;
                }
                continue;
            }
            if (text == NULL) {
                continue;
            }
            {
                double v = csv_cell_number(text);
                if (!have) {
                    extreme = v;
                    have = true;
                }
                acc += v;
                n++;
                if (agg == CSV_AGG_MIN && v < extreme) {
                    extreme = v;
                }
                if (agg == CSV_AGG_MAX && v > extreme) {
                    extreme = v;
                }
            }
        }
    }
    switch (agg) {
    case CSV_AGG_SUM:
        *value = acc;
        break;
    case CSV_AGG_AVG:
        *value = (n > 0) ? acc / (double)n : 0.0;
        break;
    case CSV_AGG_MIN:
    case CSV_AGG_MAX:
        *value = have ? extreme : 0.0;
        break;
    case CSV_AGG_COUNT:
        *value = (double)n;
        break;
    default:
        return false;
    }
    *end = p + 1;
    return true;
}

/** Append text to the substituted expression, honouring the caller's cap. */
static void csv_put_text(char *out, size_t out_size, size_t *used, const char *text)
{
    size_t len = strlen(text);
    size_t room;

    if (out == NULL || out_size == 0) {
        return;
    }
    room = out_size - 1 - *used;
    if (len > room) {
        len = room;
    }
    memcpy(out + *used, text, len);
    *used += len;
    out[*used] = '\0';
}

/** Append one byte; @p p is still advanced by the caller (sink-only walks). */
static void csv_put_char(char *out, size_t out_size, size_t *used, char ch)
{
    if (out == NULL || out_size == 0 || *used + 1 >= out_size) {
        return;
    }
    out[(*used)++] = ch;
    out[*used] = '\0';
}

/** Report an in-range reference to the optional dependency sink. */
static void csv_report_ref(const csv_ref_sink_t *sink, long row, long col,
                           int rows, int cols)
{
    if (sink != NULL && sink->fn != NULL && row >= 1 && row <= rows &&
        col >= 1 && col <= cols) {
        sink->fn(sink->ctx, row, col);
    }
}

/**
 * The ONE reference walker: substitutes R1C1 and A1 refs with grid numbers,
 * and optionally reports every referenced cell to @p sink. Range aggregates
 * report each cell they fold. @p out may be NULL for a dependency-only walk;
 * the sink is still called. The output is always NUL-terminated when written.
 */
static void csv_substitute_refs_ex(const char *expr, char **cells, int rows, int cols,
                                   char *out, size_t out_size,
                                   const csv_ref_sink_t *sink)
{
    size_t used = 0;
    const char *p = expr;

    if (out != NULL && out_size > 0) {
        out[0] = '\0';
    }
    if (expr == NULL || cells == NULL) {
        return;
    }
    while (*p != '\0') {
        if (isalpha((unsigned char)*p)) {
            double agg_value = 0.0;
            const char *agg_end = NULL;

            /* Range aggregates first: SUM/AVG/MIN/MAX/COUNT(A1:B2). */
            if (csv_parse_range_agg(p, cells, rows, cols, &agg_value,
                                    &agg_end, sink)) {
                char number[48];
                calc_format_number(agg_value, number, sizeof(number));
                csv_put_text(out, out_size, &used, number);
                p = agg_end;
                continue;
            }

            /* An aggregate name followed by '(' that is not a valid range is
             * a near-miss (SUM(A1), SUM(1)): copy FN(...) verbatim so calc
             * rejects it instead of us substituting refs inside it. */
            {
                size_t skip = 0;

                if (csv_agg_name(p, &skip) != CSV_AGG_NONE) {
                    const char *q = p + skip;   /* just past '(' */
                    int depth = 1;

                    while (*q != '\0' && depth > 0) {
                        if (*q == '(') {
                            depth++;
                        } else if (*q == ')') {
                            depth--;
                        }
                        q++;
                    }
                    while (p < q) {
                        csv_put_char(out, out_size, &used, *p++);
                    }
                    continue;
                }
            }

            /* Spreadsheet A1 form, with calc-token word boundaries above. */
            {
                const char *prev = (p > expr) ? p - 1 : NULL;
                const char *end = NULL;
                long row, col;

                if (csv_parse_a1_corner(p, prev, &row, &col, &end)) {
                    char number[48];
                    double value = 0.0;

                    /* A corner beginning a bare range passes through both
                     * endpoints (the aggregate path handles FN(range)). */
                    {
                        const char *q = csv_skip_spaces(end);

                        if (*q == ':') {
                            const char *r2 = q + 1;
                            long rr, cc;

                            if (csv_parse_cell_corner(&r2, &rr, &cc, q)) {
                                while (p < r2) {
                                    csv_put_char(out, out_size, &used, *p++);
                                }
                                continue;
                            }
                        }
                    }
                    if (cells[(row - 1) * cols + (col - 1)] != NULL) {
                        value = csv_cell_number(cells[(row - 1) * cols + (col - 1)]);
                    }
                    calc_format_number(value, number, sizeof(number));
                    csv_put_text(out, out_size, &used, number);
                    csv_report_ref(sink, row, col, rows, cols);
                    p = end;
                    continue;
                }
            }
        }
        if ((*p == 'R' || *p == 'r') && isdigit((unsigned char)*(p + 1))) {
            char *end = NULL;
            long row = strtol(p + 1, &end, 10);

            if ((*end == 'C' || *end == 'c') && isdigit((unsigned char)*(end + 1))) {
                char *end2 = NULL;
                long col = strtol(end + 1, &end2, 10);

                /* A corner beginning a range passes through verbatim: both
                 * endpoints go through the same parser as range aggregates. */
                {
                    const char *q = csv_skip_spaces(end2);

                    if (*q == ':') {
                        const char *r2 = q + 1;
                        long rr, cc;

                        if (csv_parse_cell_corner(&r2, &rr, &cc, q)) {
                            while (p < r2) {
                                csv_put_char(out, out_size, &used, *p++);
                            }
                            continue;
                        }
                    }
                }

                {
                    char number[48];
                    double value = 0.0;
                    if (row >= 1 && row <= rows && col >= 1 && col <= cols &&
                        cells[(row - 1) * cols + (col - 1)] != NULL) {
                        value = csv_cell_number(cells[(row - 1) * cols + (col - 1)]);
                    }
                    calc_format_number(value, number, sizeof(number));
                    csv_put_text(out, out_size, &used, number);
                    csv_report_ref(sink, row, col, rows, cols);
                    p = end2;
                    continue;
                }
            }
        }
        csv_put_char(out, out_size, &used, *p++);
    }
}

/** Public substitution entry: no dependency observer. */
void csv_substitute_refs(const char *expr, char **cells, int rows, int cols,
                         char *out, size_t out_size)
{
    csv_substitute_refs_ex(expr, cells, rows, cols, out, out_size, NULL);
}

/* ------------------------------------------------------------------------
 * BOUNDED RECALCULATION (pure, host-callable)
 * ------------------------------------------------------------------------ */

/** High bit of the per-cell state byte: resolved formula (including a string
 *  result that itself begins with '='). Low bits hold csv_cell_error_t. */
#define CSV_RECALC_DONE 0x80u
#define CSV_RECALC_CODE(value) ((value) & 0x7Fu)

/** Dependency observer: records propagated errors and unresolved formulas. */
typedef struct {
    char **cells;
    unsigned char *err;
    int rows;
    int cols;
    int code;
    bool pending;
} csv_err_ctx_t;

static void csv_err_ref(void *ctx, long row, long col)
{
    csv_err_ctx_t *state = (csv_err_ctx_t *)ctx;
    int index;

    if (row < 1 || row > state->rows || col < 1 || col > state->cols) {
        return;
    }
    index = (int)((row - 1) * state->cols + (col - 1));
    {
        int code = CSV_RECALC_CODE(state->err[index]);

        if (code != CSV_CELL_OK) {
            if (code == CSV_CELL_ERR_CYCLE) {
                state->code = CSV_CELL_ERR_CYCLE;
            } else if (state->code == CSV_CELL_OK) {
                state->code = CSV_CELL_ERR_VALUE;
            }
        } else if (state->cells[index] != NULL && state->cells[index][0] == '=') {
            /* A dependency still holding a formula: defer until a later pass. */
            state->pending = true;
        }
    }
}

/** Write the explicit error text into a cell buffer of CSV_CELL_BYTES. */
static void csv_write_cell_error(char *cell, int code)
{
    const char *text = (code == CSV_CELL_ERR_CYCLE)
                           ? CSV_CELL_ERR_CYCLE_TEXT
                           : CSV_CELL_ERR_VALUE_TEXT;

    snprintf(cell, CSV_CELL_BYTES, "%s", text);
}

size_t csv_recalc_scratch_bytes(int rows, int cols)
{
    size_t count;

    if (rows <= 0 || cols <= 0) {
        return 0;
    }
    count = (size_t)rows * (size_t)cols;
    if (count > (size_t)P4_CONFIG_CSV_ROWS_MAX * P4_CONFIG_CSV_MAX_COLS) {
        return 0;
    }
    return count;   /* one error byte per cell */
}

/** One bounded sweep. @return true when at least one cell was resolved. */
static bool csv_recalc_pass(char **cells, int rows, int cols, unsigned char *err)
{
    bool changed = false;
    int row, col;

    for (row = 1; row <= rows; row++) {
        for (col = 1; col <= cols; col++) {
            int index = (row - 1) * cols + (col - 1);
            char *cell = cells[index];
            char expr[P4_CONFIG_TEXT_LINE_BYTES];
            char substituted[P4_CONFIG_TEXT_LINE_BYTES];
            calc_value_t value;
            const char *calc_error = NULL;
            csv_err_ctx_t state;
            csv_ref_sink_t sink;

            if (cell == NULL || cell[0] != '=' || err[index] != CSV_CELL_OK) {
                continue;
            }
            snprintf(expr, sizeof(expr), "%s", cell + 1);
            memset(&state, 0, sizeof(state));
            state.cells = cells;
            state.err = err;
            state.rows = rows;
            state.cols = cols;
            sink.ctx = &state;
            sink.fn = csv_err_ref;
            csv_substitute_refs_ex(expr, cells, rows, cols, substituted,
                                   sizeof(substituted), &sink);

            if (state.code != CSV_CELL_OK) {
                err[index] = (unsigned char)state.code;
                csv_write_cell_error(cell, state.code);
                changed = true;
                continue;
            }
            if (state.pending) {
                continue;
            }
            if (!calc_evaluate(substituted, &value, &calc_error)) {
                err[index] = CSV_CELL_ERR_VALUE;
                csv_write_cell_error(cell, CSV_CELL_ERR_VALUE);
                changed = true;
                continue;
            }
            {
                char number[64];
                if (value.is_string) {
                    snprintf(number, sizeof(number), "%s", value.str);
                } else {
                    calc_format_number(value.num, number, sizeof(number));
                }
                snprintf(cell, CSV_CELL_BYTES, "%s", number);
            }
            /* Done bit survives even when the result text starts with '='. */
            err[index] = CSV_RECALC_DONE;
            changed = true;
        }
    }
    return changed;
}

int csv_sheet_recalc(char **cells, int rows, int cols, int *errors_out,
                     void *scratch)
{
    unsigned char *err = (unsigned char *)scratch;
    size_t count;
    int pass;
    int i;
    int failures = 0;
    bool changed = false;

    if (cells == NULL || rows <= 0 || cols <= 0 || scratch == NULL) {
        return -1;
    }
    count = (size_t)rows * (size_t)cols;
    if (count > (size_t)P4_CONFIG_CSV_ROWS_MAX * P4_CONFIG_CSV_MAX_COLS) {
        return -1;
    }
    memset(err, 0, count);

    /* A non-cyclic dependency chain always makes progress on some pass.
     * Stagnation with formula cells left is therefore a reference cycle;
     * overrunning the pass bound is reported as a bounded pass failure. */
    for (pass = 0; pass < P4_CONFIG_CSV_PASSES; pass++) {
        changed = csv_recalc_pass(cells, rows, cols, err);
        if (!changed) {
            break;
        }
    }
    if (changed) {
        /* One bounded confirmation pass distinguishes a cycle from a chain
         * that merely needed more than the configured number of passes. */
        changed = csv_recalc_pass(cells, rows, cols, err);
    }
    for (i = 0; i < (int)count; i++) {
        int code = CSV_RECALC_CODE(err[i]);

        if (cells[i] != NULL && cells[i][0] == '=' && err[i] == CSV_CELL_OK) {
            code = changed ? CSV_CELL_ERR_VALUE : CSV_CELL_ERR_CYCLE;
            err[i] = (unsigned char)code;
            csv_write_cell_error(cells[i], code);
        }
        if (code != CSV_CELL_OK) {
            failures++;
        }
    }
    if (errors_out != NULL) {
        for (i = 0; i < (int)count; i++) {
            errors_out[i] = (int)CSV_RECALC_CODE(err[i]);
        }
    }
    return failures;
}

#ifndef P4_CSV_PURE_CORE
/* ========================================================================
 * VERB LAYER, CONTINUED (firmware only)
 * ======================================================================== */

/** Print one field with CSV quoting when it needs it. */
static void csv_emit_quoted(const char *text)
{
    char *quoted;
    size_t need = csv_format_field(text, NULL, 0);
    if (need == 0) {
        return;
    }
    quoted = csv_alloc(need);
    if (quoted == NULL) {
        shell_transcript_appendf("%s", text != NULL ? text : "");
        return;
    }
    csv_format_field(text, quoted, need);
    shell_transcript_appendf("%s", quoted);
    heap_caps_free(quoted);
}

static void csv_grid_free(char **texts, int rows, int cols)
{
    int i;
    if (texts != NULL) {
        for (i = 0; i < rows * cols; i++) {
            heap_caps_free(texts[i]);
        }
        heap_caps_free(texts);
    }
}

static int csv_cmd_eval(const char *file_arg, const csv_opts_t *opts)
{
    char resolved[P4_CONFIG_SD_PATH_BYTES];
    shell_sd_session_t session;
    FILE *file = NULL;
    char *line = NULL;
    char *scratch = NULL;
    csv_field_t *fields = NULL;
    char **texts = NULL;
    unsigned char *state = NULL;
    int rows = 0;
    int cols = 0;
    int rc = 1;
    int r, c;

    if (opts->has_var) {
        /* The 24-slot environment table cannot hold a sheet; cell stores
         * single values instead (csv cell ... /v:NAME). */
        shell_command_csv_usage();
        return 2;
    }
    line = csv_alloc(P4_CONFIG_TEXT_LINE_BYTES);
    scratch = csv_alloc((size_t)P4_CONFIG_CSV_MAX_COLS * P4_CONFIG_CSV_FIELD_BYTES);
    fields = csv_alloc((size_t)P4_CONFIG_CSV_MAX_COLS * sizeof(csv_field_t));
    texts = csv_alloc((size_t)P4_CONFIG_CSV_ROWS_MAX * P4_CONFIG_CSV_MAX_COLS * sizeof(char *));
    state = csv_alloc(csv_recalc_scratch_bytes(P4_CONFIG_CSV_ROWS_MAX,
                                               P4_CONFIG_CSV_MAX_COLS));
    if (line == NULL || scratch == NULL || fields == NULL || texts == NULL || state == NULL) {
        shell_print_error("csv: out of memory");
        goto done;
    }
    memset(texts, 0, (size_t)P4_CONFIG_CSV_ROWS_MAX * P4_CONFIG_CSV_MAX_COLS * sizeof(char *));
    file = csv_open_source(file_arg, resolved, sizeof(resolved), &session, "csv");
    if (file == NULL) {
        rc = 2;
        goto done;
    }
    /* Load the grid (first row sets the width; ragged rows pad with ""). */
    while (rows < P4_CONFIG_CSV_ROWS_MAX &&
           csv_next_row(file, line, P4_CONFIG_TEXT_LINE_BYTES)) {
        int n = csv_split_line(line, scratch,
                               (size_t)P4_CONFIG_CSV_MAX_COLS * P4_CONFIG_CSV_FIELD_BYTES,
                               fields, P4_CONFIG_CSV_MAX_COLS);
        if (n == 0) {
            continue;
        }
        if (rows == 0) {
            cols = n;
            if (cols > P4_CONFIG_CSV_MAX_COLS) {
                cols = P4_CONFIG_CSV_MAX_COLS;
            }
        }
        for (c = 0; c < cols; c++) {
            char *text = csv_alloc(CSV_CELL_BYTES);
            if (text == NULL) {
                goto close;
            }
            text[0] = '\0';
            if (c < n && fields[c].len > 0) {
                if (fields[c].len >= CSV_CELL_BYTES) {
                    shell_print_error("csv: row %d col %d exceeds %d bytes",
                                      rows + 1, c + 1, CSV_CELL_BYTES - 1);
                    heap_caps_free(text);
                    goto close;
                }
                memcpy(text, scratch + fields[c].off, fields[c].len);
                text[fields[c].len] = '\0';
            }
            texts[rows * cols + c] = text;
        }
        rows++;
    }
close:
    fclose(file);
    shell_sd_end(&session, "csv");
    file = NULL;
    if (rows == 0 || cols == 0) {
        shell_print_error("csv: no data rows in %s", resolved);
        goto done;
    }
    /* The verb is a thin front door over the ONE bounded recalc core; the
     * host spreadsheet gate drives that same function on the same sources. */
    (void)csv_sheet_recalc(texts, rows, cols, NULL, state);
    for (r = 0; r < rows; r++) {
        for (c = 0; c < cols; c++) {
            const char *text = texts[r * cols + c];
            if (text != NULL && (strcmp(text, CSV_CELL_ERR_CYCLE_TEXT) == 0 ||
                                 strcmp(text, CSV_CELL_ERR_VALUE_TEXT) == 0)) {
                shell_print_warning("csv: R%dC%d %s", r + 1, c + 1, text);
            }
        }
    }
    if (!opts->bare) {
        /* Aligned table: measure each column first (capped for sanity). */
        int *widths = csv_alloc((size_t)cols * sizeof(int));
        if (widths == NULL) {
            goto done;
        }
        for (c = 0; c < cols; c++) {
            widths[c] = 1;
            for (r = 0; r < rows; r++) {
                const char *text = texts[r * cols + c];
                int len = (text != NULL) ? (int)strlen(text) : 0;
                if (len > 40) {
                    len = 40;
                }
                if (len > widths[c]) {
                    widths[c] = len;
                }
            }
        }
        for (r = 0; r < rows; r++) {
            for (c = 0; c < cols; c++) {
                const char *text = texts[r * cols + c];
                shell_transcript_appendf("%-*s%s", widths[c], text != NULL ? text : "",
                                         (c + 1 < cols) ? " | " : "\n");
            }
        }
        heap_caps_free(widths);
    } else {
        for (r = 0; r < rows; r++) {
            for (c = 0; c < cols; c++) {
                const char *text = texts[r * cols + c];
                csv_emit_quoted(text != NULL ? text : "");
                if (c + 1 < cols) {
                    shell_transcript_append_text(",");
                }
            }
            shell_transcript_append_text("\n");
        }
    }
    rc = 0;
done:
    if (file != NULL) {
        fclose(file);
        shell_sd_end(&session, "csv");
    }
    csv_grid_free(texts, (rows > 0) ? rows : P4_CONFIG_CSV_ROWS_MAX,
                  (cols > 0) ? cols : P4_CONFIG_CSV_MAX_COLS);
    heap_caps_free(line);
    heap_caps_free(scratch);
    heap_caps_free(fields);
    heap_caps_free(state);
    return rc;
}

int shell_command_csv(int argc, char **argv)
{
    const char *sub = NULL;
    const char *file = NULL;
    long row = 0;
    long col = 0;
    int numbers_seen = 0;
    csv_opts_t opts;
    int parse_rc;

    parse_rc = csv_parse_args(argc, argv, &sub, &file, &row, &col, &opts, &numbers_seen);
    if (parse_rc != 0) {
        /* `set` carries free-form value words that the shared parser
         * rejects; it validates its own tail instead. */
        if (argc >= 2 && strcasecmp(argv[1], "set") == 0) {
            return csv_cmd_set(argc, argv);
        }
        return parse_rc;
    }
    if (strcasecmp(sub, "rows") == 0) {
        return csv_cmd_rows(file, &opts);
    }
    if (strcasecmp(sub, "cols") == 0) {
        return csv_cmd_cols(file, &opts);
    }
    if (strcasecmp(sub, "cell") == 0 || strcasecmp(sub, "get") == 0) {
        return csv_cmd_cell(file, row, col, numbers_seen, &opts);
    }
    if (strcasecmp(sub, "set") == 0) {
        /* `set` takes free-form value words; csv_parse_args would reject
         * them as excess numbers, so it parses its own tail. */
        return csv_cmd_set(argc, argv);
    }
    if (strcasecmp(sub, "eval") == 0) {
        return csv_cmd_eval(file, &opts);
    }
    shell_command_csv_usage();
    return 2;
}

#endif /* P4_CSV_PURE_CORE */
