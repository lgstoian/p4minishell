/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file host_spreadsheet_core.c
 * @brief Hardware-free harness for the real csv grid + calc evaluator.
 *
 * Compiled by tools/host_spreadsheet_gate.py together with the shipped
 * csv_commands.c (pure core), storage_csv.c and calc.c. It loads a real CSV
 * fixture from a host temp directory, exercises the bounded recalculation
 * core, reports its markers, and saves the computed grid through the ONE
 * RFC-4180 formatter. No second parser, evaluator or quoting code lives here.
 *
 * A pass is a pre-gate only: harness.md still governs hardware sign-off.
 */

#include "esp_err.h"
#include "csv_commands.h"
#include "storage_commands.h"
#include "calc.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ========================================================================
 * LINK-ONLY SERVICES THE FIRMWARE PROVIDES (never compiled into firmware)
 * ======================================================================== */

#define HOST_ENV_SLOTS 32

static char s_env_names[HOST_ENV_SLOTS][32];
static char s_env_values[HOST_ENV_SLOTS][P4_CONFIG_CALC_STR_BYTES];
static int s_env_count;

const char *shell_env_get(const char *name)
{
    int i;
    if (name == NULL) {
        return NULL;
    }
    for (i = 0; i < s_env_count; i++) {
        if (strcmp(s_env_names[i], name) == 0) {
            return s_env_values[i];
        }
    }
    return NULL;
}

esp_err_t shell_env_set(const char *name, const char *value)
{
    int i;
    if (name == NULL || value == NULL || name[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    for (i = 0; i < s_env_count; i++) {
        if (strcmp(s_env_names[i], name) == 0) {
            snprintf(s_env_values[i], sizeof(s_env_values[i]), "%s", value);
            return ESP_OK;
        }
    }
    if (s_env_count >= HOST_ENV_SLOTS) {
        return ESP_FAIL;
    }
    snprintf(s_env_names[s_env_count], sizeof(s_env_names[0]), "%s", name);
    snprintf(s_env_values[s_env_count], sizeof(s_env_values[0]), "%s", value);
    s_env_count++;
    return ESP_OK;
}

bool shell_env_name_is_array(const char *name)
{
    (void)name;
    return false;
}

char *shell_trim(char *text)
{
    size_t len;
    char *end;
    if (text == NULL) {
        return NULL;
    }
    while (*text == ' ' || *text == '\t') {
        text++;
    }
    len = strlen(text);
    end = text + len;
    while (end > text && (end[-1] == ' ' || end[-1] == '\t')) {
        *--end = '\0';
    }
    return text;
}

void shell_print_error(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    fputs("HOST-ERR ", stdout);
    vprintf(format, args);
    fputc('\n', stdout);
    va_end(args);
}

void shell_print_usage(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    fputc('\n', stdout);
    va_end(args);
}

void shell_transcript_append_text(const char *text)
{
    if (text != NULL) {
        fputs(text, stdout);
    }
}

void shell_transcript_appendf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
}

void shell_transcript_appendf_ansi(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
}

uint32_t esp_random(void)
{
    return 0x5EED1234u;   /* deterministic host RAN#; not a board claim */
}

/* ========================================================================
 * FIXTURE DRIVER
 * ======================================================================== */

#define HOST_GRID_BYTES \
    ((size_t)P4_CONFIG_CSV_ROWS_MAX * P4_CONFIG_CSV_MAX_COLS * CSV_CELL_BYTES)

static char **grid_alloc(void)
{
    char *storage = (char *)calloc(1, HOST_GRID_BYTES);
    char **cells = (char **)calloc((size_t)P4_CONFIG_CSV_ROWS_MAX *
                                   P4_CONFIG_CSV_MAX_COLS, sizeof(char *));
    int i;

    if (storage == NULL || cells == NULL) {
        free(storage);
        free(cells);
        return NULL;
    }
    for (i = 0; i < P4_CONFIG_CSV_ROWS_MAX * P4_CONFIG_CSV_MAX_COLS; i++) {
        cells[i] = storage + (size_t)i * CSV_CELL_BYTES;
    }
    return cells;
}

static void grid_free(char **cells)
{
    if (cells == NULL) {
        return;
    }
    free(cells[0]);
    free(cells);
}

/** Load a real CSV file through the ONE pure csv_split_line() parser. */
static bool grid_load(const char *path, char **cells, int *rows_out, int *cols_out)
{
    char line[P4_CONFIG_TEXT_LINE_BYTES];
    char *scratch = (char *)malloc((size_t)P4_CONFIG_CSV_MAX_COLS *
                                   P4_CONFIG_CSV_FIELD_BYTES);
    csv_field_t *fields = (csv_field_t *)malloc((size_t)P4_CONFIG_CSV_MAX_COLS *
                                                sizeof(csv_field_t));
    FILE *file = fopen(path, "r");
    int rows = 0;
    int cols = 0;
    bool ok = true;

    if (file == NULL || scratch == NULL || fields == NULL) {
        free(scratch);
        free(fields);
        if (file != NULL) {
            fclose(file);
        }
        return false;
    }
    while (rows < P4_CONFIG_CSV_ROWS_MAX &&
           fgets(line, (int)sizeof(line), file) != NULL) {
        int n;
        int c;
        if (line[0] == '\n' || line[0] == '\r') {
            continue;
        }
        n = csv_split_line(line, scratch, (size_t)P4_CONFIG_CSV_MAX_COLS *
                           P4_CONFIG_CSV_FIELD_BYTES, fields,
                           P4_CONFIG_CSV_MAX_COLS);
        if (n <= 0) {
            continue;
        }
        if (rows == 0) {
            cols = n;
        }
        for (c = 0; c < cols; c++) {
            char *cell = cells[rows * cols + c];
            cell[0] = '\0';
            if (c < n && fields[c].len > 0 && fields[c].len < CSV_CELL_BYTES) {
                memcpy(cell, scratch + fields[c].off, fields[c].len);
                cell[fields[c].len] = '\0';
            }
        }
        rows++;
    }
    fclose(file);
    free(scratch);
    free(fields);
    *rows_out = rows;
    *cols_out = cols;
    ok = (rows > 0 && cols > 0);
    return ok;
}

/** Emit one stable marker with up to a 3x6 sample of the real grid. */
static void print_grid(const char *marker, char **cells, int rows, int cols,
                       int errors)
{
    int r, c;
    printf("%s rows=%d cols=%d errors=%d", marker, rows, cols, errors);
    for (r = 1; r <= rows && r <= 3; r++) {
        for (c = 1; c <= cols && c <= 6; c++) {
            printf(" r%dc%d=%s", r, c, cells[(r - 1) * cols + (c - 1)]);
        }
    }
    printf("\n");
}

/** Deterministic clamped cursor walk: the same bounds the batch app uses. */
static void print_navigation(int rows, int cols)
{
    static const char *const keys[] = {"RIGHT", "DOWN", "LEFT", "UP"};
    int row = 1;
    int col = 1;
    int i;

    for (i = 0; i < 4; i++) {
        if (strcmp(keys[i], "RIGHT") == 0 && col < cols) {
            col++;
        } else if (strcmp(keys[i], "DOWN") == 0 && row < rows) {
            row++;
        } else if (strcmp(keys[i], "LEFT") == 0 && col > 1) {
            col--;
        } else if (strcmp(keys[i], "UP") == 0 && row > 1) {
            row--;
        }
        printf("[M-SHEET-NAV] key=%s row=%d col=%d\n", keys[i], row, col);
    }
}

/** Save the grid through the ONE RFC-4180 formatter. */
static bool grid_save(const char *path, char **cells, int rows, int cols)
{
    FILE *file = fopen(path, "w");
    int r, c;

    if (file == NULL) {
        return false;
    }
    for (r = 0; r < rows; r++) {
        for (c = 0; c < cols; c++) {
            const char *text = cells[r * cols + c];
            size_t need = csv_format_field(text, NULL, 0);
            char *quoted = (char *)malloc(need);
            if (quoted == NULL) {
                fclose(file);
                return false;
            }
            csv_format_field(text, quoted, need);
            fputs(quoted, file);
            free(quoted);
            if (c + 1 < cols) {
                fputc(',', file);
            }
        }
        fputc('\n', file);
    }
    {
        long bytes = ftell(file);
        if (bytes < 0 || fclose(file) != 0) {
            return false;
        }
        printf("[M-SHEET-SAVE] path=%s bytes=%ld\n", path, bytes);
    }
    return true;
}

int main(int argc, char **argv)
{
    char **cells;
    char **reloaded;
    unsigned char *state;
    int rows = 0;
    int cols = 0;
    int rr = 0;
    int rc = 0;
    int errors;
    int result = 1;

    if (argc < 3) {
        fprintf(stderr, "usage: host_spreadsheet_core <input.csv> <output.csv>\n");
        return 2;
    }
    cells = grid_alloc();
    reloaded = grid_alloc();
    state = (unsigned char *)malloc(csv_recalc_scratch_bytes(
        P4_CONFIG_CSV_ROWS_MAX, P4_CONFIG_CSV_MAX_COLS));
    if (cells == NULL || reloaded == NULL || state == NULL) {
        grid_free(cells);
        grid_free(reloaded);
        free(state);
        return 1;
    }
    printf("[M-SHEET-CORE] begin\n");
    if (!grid_load(argv[1], cells, &rows, &cols)) {
        printf("[M-SHEET-CORE] fail load\n");
        goto done;
    }
    print_grid("[M-SHEET-LOAD]", cells, rows, cols, 0);
    print_navigation(rows, cols);

    errors = csv_sheet_recalc(cells, rows, cols, NULL, state);
    print_grid("[M-SHEET-RECALC]", cells, rows, cols, errors);

    if (!grid_save(argv[2], cells, rows, cols)) {
        printf("[M-SHEET-CORE] fail save\n");
        goto done;
    }
    if (!grid_load(argv[2], reloaded, &rr, &rc) || rr != rows || rc != cols) {
        printf("[M-SHEET-CORE] fail roundtrip\n");
        goto done;
    }
    print_grid("[M-SHEET-ROUNDTRIP]", reloaded, rr, rc, 0);
    printf("[M-SHEET-CORE] end\n");
    result = 0;
done:
    grid_free(cells);
    grid_free(reloaded);
    free(state);
    return result;
}
