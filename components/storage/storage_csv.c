/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file storage_csv.c
 * @brief Pure RFC-4180-subset CSV line parser for the `csv` verbs.
 *
 * Comma separators, `"quoted"` fields (which may contain commas), and `""`
 * escapes inside quoted fields. The caller supplies a scratch buffer that
 * receives the dequoted fields back to back; each recorded field is an
 * offset/length pair into that scratch. No heap, no SD, no transcript, so
 * test/ exercises this file directly.
 *
 * When a field does not fit the remaining scratch its bytes are dropped but
 * the field is still counted, and parsing continues with the next field, so
 * the returned count is always the true width of the row.
 */

#include "storage_commands.h"
#include "p4minishell_config.h"

#include <stdlib.h>
#include <string.h>

#ifndef P4_CONFIG_CSV_MAX_COLS
#define P4_CONFIG_CSV_MAX_COLS 32
#endif

#ifndef P4_CONFIG_CSV_FIELD_BYTES
#define P4_CONFIG_CSV_FIELD_BYTES 256
#endif

int csv_split_line(const char *line, char *scratch, size_t scratch_size,
                   csv_field_t *fields, int max_fields)
{
    size_t used = 0;
    int count = 0;
    const char *p;

    if (line == NULL || scratch == NULL || scratch_size == 0 ||
        fields == NULL || max_fields <= 0) {
        return 0;
    }
    scratch[0] = '\0';
    /* An empty line carries no fields; anything else carries at least one. */
    if (line[0] == '\0' || line[0] == '\n' || line[0] == '\r') {
        return 0;
    }
    p = line;
    for (;;) {
        size_t field_start = used;
        size_t field_len = 0;
        bool quoted = (*p == '"');

        if (quoted) {
            p++;
            /* A quoted field may contain commas AND newlines; only the
             * closing quote ends it. This is what lets a browser CSV note
             * field span several physical lines. */
            while (*p != '\0') {
                if (*p == '"') {
                    if (*(p + 1) == '"') {
                        /* Doubled quote: one literal quote. */
                        if (used + 1 < scratch_size) {
                            scratch[used++] = '"';
                        }
                        field_len++;
                        p += 2;
                    } else {
                        /* Closing quote. */
                        p++;
                        break;
                    }
                } else {
                    if (used + 1 < scratch_size) {
                        scratch[used++] = *p;
                    }
                    field_len++;
                    p++;
                }
            }
            /* Skip to the comma or the line end (tolerates junk after the
             * closing quote instead of failing the whole row). */
            while (*p != '\0' && *p != ',' && *p != '\n' && *p != '\r') {
                p++;
            }
        } else {
            while (*p != '\0' && *p != ',' && *p != '\n' && *p != '\r') {
                if (used + 1 < scratch_size) {
                    scratch[used++] = *p;
                }
                field_len++;
                p++;
            }
        }
        /* Record only fields fully held by the scratch; every field is
         * still counted so the caller learns the true row width. */
        if (field_start + field_len < scratch_size && count < max_fields) {
            scratch[field_start + field_len] = '\0';
            fields[count].off = field_start;
            fields[count].len = field_len;
            used = field_start + field_len + 1;
        } else if (count < max_fields) {
            /* Partial field: rewind so the next field reuses the space. */
            used = field_start;
            if (used < scratch_size) {
                scratch[used] = '\0';
            }
        }
        count++;
        if (*p == '\0' || *p == '\n' || *p == '\r') {
            return count;
        }
        /* Skip the comma. A comma at the line end opens one trailing empty
         * field on the next pass. */
        p++;
        if (*p == '\0' || *p == '\n' || *p == '\r') {
            if (count < max_fields && used < scratch_size) {
                scratch[used] = '\0';
                fields[count].off = used;
                fields[count].len = 0;
            }
            count++;
            return count;
        }
    }
}

/* ========================================================================
 * SHARED RFC-4180 QUOTING / STREAMING / RECORD READER
 * ======================================================================== */

size_t csv_quote_field(const char *text, char *out, size_t out_size)
{
    bool needs_quotes;
    size_t need = 1;
    const char *p;

    if (text == NULL) text = "";
    needs_quotes = (strchr(text, ',') != NULL) || (strchr(text, '"') != NULL) ||
                   (strchr(text, '\n') != NULL) || (strchr(text, '\r') != NULL);
    for (p = text; *p != '\0'; p++) {
        need++;
        if (*p == '"') need++;
    }
    if (needs_quotes) need += 2;
    if (out == NULL || out_size == 0) return need;

    {
        size_t used = 0;
        if (needs_quotes) {
            if (used + 1 >= out_size) { out[0] = '\0'; return need; }
            out[used++] = '"';
        }
        for (p = text; *p != '\0'; p++) {
            if (*p == '"') {
                if (used + 2 >= out_size) break;
                out[used++] = '"';
                out[used++] = '"';
            } else {
                if (used + 1 >= out_size) break;
                out[used++] = *p;
            }
        }
        if (needs_quotes && used + 1 < out_size) out[used++] = '"';
        out[used] = '\0';
    }
    return need;
}

size_t csv_write_field(FILE *file, const char *text)
{
    char stack[512];
    char *buf = stack;
    size_t need, written;

    if (file == NULL) return 0;
    need = csv_quote_field(text, NULL, 0);
    if (need > sizeof(stack)) {
        buf = (char *)malloc(need);
        if (buf == NULL) return 0;
    }
    csv_quote_field(text, buf, need);
    written = strlen(buf);
    fputs(buf, file);
    if (buf != stack) free(buf);
    return written;
}

bool csv_read_record(FILE *file, char *row, size_t row_size, bool *capped)
{
    size_t used = 0;
    bool quote = false;
    bool any = false;
    bool overflow = false;

    if (file == NULL || row == NULL || row_size == 0) return false;
    if (capped != NULL) *capped = false;
    row[0] = '\0';

    for (;;) {
        int c = fgetc(file);
        if (c == EOF) break;
        any = true;
        if (c == '\r') {
            int n = fgetc(file);
            if (n != '\n' && n != EOF) ungetc(n, file);
            c = '\n';
        }
        if (c == '\n' && !quote) break;
        if (c == '"') quote = !quote;
        if (used + 1 < row_size) row[used++] = (char)c;
        else overflow = true;
    }
    row[used] = '\0';
    if (overflow && capped != NULL) *capped = true;
    return any || used > 0;
}

int csv_next_record(const char **cursor, const char *end,
                    char *scratch, size_t scratch_size,
                    char *fields[], int max_fields)
{
    const char *p;
    int nf = 0;
    size_t used = 0;

    if (cursor == NULL || *cursor == NULL || end == NULL || scratch == NULL ||
        scratch_size == 0 || fields == NULL || max_fields <= 0) {
        return 0;
    }
    p = *cursor;
    if (p >= end) { *cursor = p; return 0; }

    while (nf < max_fields && p < end) {
        size_t start = used;
        bool quoted = false;
        bool field_done = false;
        bool record_done = false;

        if (*p == '"') { quoted = true; p++; }
        while (p < end) {
            char c = *p;
            if (quoted) {
                if (c == '"') {
                    if (p + 1 < end && p[1] == '"') {
                        if (used + 1 < scratch_size) scratch[used++] = '"';
                        p += 2;
                        continue;
                    }
                    p++; /* closing quote */
                    while (p < end && *p != ',' && *p != '\n' && *p != '\r') p++;
                    if (p < end) {
                        if (*p == ',') { p++; field_done = true; }
                        else if (*p == '\n') { p++; record_done = true; }
                        else { p++; if (p < end && *p == '\n') p++; record_done = true; }
                    } else {
                        record_done = true;
                    }
                    break;
                }
                if (used + 1 < scratch_size) scratch[used++] = c;
                p++;
            } else {
                if (c == ',') { p++; field_done = true; break; }
                if (c == '\n') { p++; record_done = true; break; }
                if (c == '\r') { p++; if (p < end && *p == '\n') p++; record_done = true; break; }
                if (used + 1 < scratch_size) scratch[used++] = c;
                p++;
            }
        }
        if (used + 1 < scratch_size) scratch[used++] = '\0';
        else scratch[scratch_size - 1] = '\0';
        fields[nf++] = scratch + start;
        if (record_done) break;
        if (!field_done && p >= end) break;
    }

    /* Field cap reached mid-record: drain the rest of the record so the next
     * call starts at the following line, never mid-quoted-field. */
    if (nf >= max_fields && p < end) {
        bool q = false;
        while (p < end) {
            char c = *p++;
            if (c == '"') q = !q;
            else if (c == '\n' && !q) break;
            else if (c == '\r' && !q) { if (p < end && *p == '\n') p++; break; }
        }
    }
    *cursor = p;
    return nf;
}
