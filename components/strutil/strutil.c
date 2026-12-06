/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file strutil.c
 * @brief Small shared string helpers used by several leaf modules.
 *
 * These were duplicated verbatim in networking/bluetooth/usb/c6ota; this leaf
 * (no IDF component dependencies) lets every one of them share one copy
 * without introducing a layering cycle.
 */

#include "strutil.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

bool strutil_text_equals_ignore_case(const char *left, const char *right)
{
    if (left == NULL || right == NULL) {
        return false;
    }

    while (*left != '\0' && *right != '\0') {
        if (tolower((unsigned char)*left) != tolower((unsigned char)*right)) {
            return false;
        }
        left++;
        right++;
    }

    return *left == '\0' && *right == '\0';
}

int strutil_split_args(char *text, char **argv, int max_args)
{
    int argc = 0;
    char *cursor = text;

    while (cursor != NULL && *cursor != '\0' && argc < max_args) {
        while (isspace((unsigned char)*cursor)) {
            cursor++;
        }

        if (*cursor == '\0') {
            break;
        }

        argv[argc++] = cursor;
        while (*cursor != '\0' && !isspace((unsigned char)*cursor)) {
            cursor++;
        }
        if (*cursor != '\0') {
            *cursor = '\0';
            cursor++;
        }
    }

    return argc;
}

int strutil_format_hex_row(char *out, size_t out_size, uint32_t base_addr,
                           const uint8_t *data, size_t len)
{
    /* 8 offset + 2 spaces + 16*3 hex + " |" + 16 ascii + "|\n" + NUL. */
    char scratch[10 + 16 * 3 + 2 + STRUTIL_HEX_ROW_BYTES + 2 + 1];
    size_t pos = 0;
    size_t index;
    int written;

    if (out == NULL || out_size == 0 || data == NULL) {
        return -1;
    }
    if (len > STRUTIL_HEX_ROW_BYTES) {
        len = STRUTIL_HEX_ROW_BYTES;
    }

    written = snprintf(scratch + pos, sizeof(scratch) - pos, "%08X  ",
                       (unsigned int)base_addr);
    if (written < 0) {
        return -1;
    }
    pos += (size_t)written;

    for (index = 0; index < STRUTIL_HEX_ROW_BYTES; index++) {
        if (index < len) {
            written = snprintf(scratch + pos, sizeof(scratch) - pos, "%02X ",
                               (unsigned int)data[index]);
        } else {
            written = snprintf(scratch + pos, sizeof(scratch) - pos, "   ");
        }
        if (written < 0) {
            return -1;
        }
        pos += (size_t)written;
    }

    written = snprintf(scratch + pos, sizeof(scratch) - pos, " |");
    if (written < 0) {
        return -1;
    }
    pos += (size_t)written;

    for (index = 0; index < len; index++) {
        /* data is uint8_t: 0x80-0xFF must stay unsigned. A signed char
         * would make these negative, so the 128..255 test below could never
         * be true and every extended byte would fall through to '.'. */
        unsigned char c = data[index];

        /* CP437 printable range: 0x20-0xFF except 0x7F DEL.
         * Control chars (0x00-0x1F, 0x7F) show as '.'. Written as a lower
         * bound plus a 0x7F exclusion because `c <= 255` on an unsigned char
         * is always true and trips -Wtype-limits. */
        if (c >= 32 && c != 127) {
            scratch[pos++] = (char)c;
        } else {
            scratch[pos++] = '.';
        }
    }
    scratch[pos++] = '|';
    scratch[pos++] = '\n';
    scratch[pos] = '\0';

    if (pos + 1 > out_size) {
        return -1;
    }
    for (index = 0; index <= pos; index++) {
        out[index] = scratch[index];
    }
    return (int)pos;
}

uint32_t strutil_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    if (data == NULL) {
        return crc;
    }
    while (len-- > 0) {
        crc ^= *data++;
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}

size_t strutil_appendf(char *buf, size_t size, size_t used, const char *fmt, ...)
{
    va_list args;
    int written;

    if (buf == NULL || fmt == NULL || size == 0) {
        return 0;
    }
    if (used >= size) {
        return size;
    }
    va_start(args, fmt);
    written = vsnprintf(buf + used, size - used, fmt, args);
    va_end(args);
    if (written < 0) {
        return used;
    }
    if ((size_t)written >= size - used) {
        /* Truncated: the NUL already sits at buf[size-1]. Report the buffer as
         * full so the next append is a no-op instead of an out-of-bounds write. */
        return size;
    }
    return used + (size_t)written;
}

size_t strutil_utf8_decode(const char *s, size_t avail, unsigned long *cp_out)
{
    unsigned char lead;
    size_t len;
    unsigned long cp;
    size_t i;

    if (s == NULL || avail == 0 || s[0] == '\0') {
        return 0;
    }
    lead = (unsigned char)s[0];
    if (lead < 0x80) {
        if (cp_out != NULL) {
            *cp_out = lead;
        }
        return 1;
    }
    if ((lead & 0xE0) == 0xC0) {
        len = 2;
        cp = lead & 0x1F;
    } else if ((lead & 0xF0) == 0xE0) {
        len = 3;
        cp = lead & 0x0F;
    } else if ((lead & 0xF8) == 0xF0) {
        len = 4;
        cp = lead & 0x07;
    } else {
        return 0;
    }
    if (len > avail) {
        return 0;
    }
    for (i = 1; i < len; i++) {
        unsigned char cont = (unsigned char)s[i];

        if ((cont & 0xC0) != 0x80) {
            return 0;
        }
        cp = (cp << 6) | (cont & 0x3F);
    }
    if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) ||
        (len == 4 && cp < 0x10000) || cp > 0x10FFFF ||
        (cp >= 0xD800 && cp <= 0xDFFF)) {
        return 0;
    }
    if (cp_out != NULL) {
        *cp_out = cp;
    }
    return len;
}

int strutil_hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

bool strutil_parse_hex32(const char *text, size_t digits, uint32_t *out)
{
    uint32_t value = 0;
    size_t i;

    if (text == NULL || out == NULL || digits == 0 || digits > 8) {
        return false;
    }
    for (i = 0; i < digits; i++) {
        int nibble = strutil_hex_nibble(text[i]);

        if (nibble < 0) {
            return false;
        }
        value = (value << 4) | (uint32_t)nibble;
    }
    *out = value;
    return true;
}
