/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file strutil.h
 * @module strutil
 * @layer leaf
 * @domain core
 * @provides shared compare/arg split, bounded append, UTF-8 decode, hex parse
 * @status stable
 * @test test/main/test_himem.c
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Shared string helpers (case-insensitive compare, argument split,
 * hexdump row formatting).
 *
 * Leaf component with no IDF dependencies so any module (including the USB
 * leaf) can share one implementation instead of carrying its own copy.
 */

#ifndef STRUTIL_H
#define STRUTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Case-insensitive equality; false when either pointer is NULL. */
bool strutil_text_equals_ignore_case(const char *left, const char *right);

/** Whitespace-split @p text in place into @p argv (up to @p max_args).
 *  Returns the token count. */
int strutil_split_args(char *text, char **argv, int max_args);

/** Bytes per formatted hexdump row (matches the hexview modal surface). */
#define STRUTIL_HEX_ROW_BYTES 16

/** Format one hexdump row: `%08X  ` + 16 `%02X ` groups (blank-padded when
 *  short) + ` |` + printable ASCII (`.` for the rest) + `|`. @p base_addr is
 *  the address printed for @p data[0]; @p len (0..16) is the valid count.
 *  Returns the bytes written excluding NUL, or -1 when @p out is too small.
 *  Pure, unit-tested; shared by the hexview modal and the `debug` verbs so
 *  both render byte-identical rows. */
int strutil_format_hex_row(char *out, size_t out_size, uint32_t base_addr,
                           const uint8_t *data, size_t len);

/** Incremental CRC-32 (IEEE 802.3, reflected poly 0xEDB88320). Matches the
 *  value zlib's crc32() reports for the same bytes: start the accumulator
 *  at 0xFFFFFFFF and invert the result when done. The single firmware CRC
 *  (serial framing, `crc32`/`asset` verbs, `himem crc`) — callers share
 *  this, never a second copy. NULL data with nonzero len folds nothing. */
uint32_t strutil_crc32_update(uint32_t crc, const uint8_t *data, size_t len);

/** Append a formatted fragment to a bounded buffer without ever writing past
 *  its end. @p used is the current content length (bytes before the NUL).
 *  Returns the new content length; snprintf's would-be length is never added,
 *  so a truncated append clamps to @p size and cannot push the cursor out of
 *  bounds. Returns 0 when @p buf is NULL or @p size is 0, and keeps returning
 *  @p size once the buffer is full. This is the ONE bounded append idiom that
 *  replaces every `used += snprintf(...)` site (a truncated snprintf return
 *  would otherwise advance the cursor past the buffer). */
size_t strutil_appendf(char *buf, size_t size, size_t used, const char *fmt, ...);

/** Decode one UTF-8 codepoint from @p s (no more than @p avail bytes).
 *  Returns the bytes consumed (1..4) and writes the codepoint to @p cp_out
 *  when it is non-NULL; returns 0 on a NUL, a bad lead/continuation byte, a
 *  truncated sequence, an overlong encoding, a surrogate or a value above
 *  U+10FFFF. This is the ONE decoder shared by markdown, the editor, the shell
 *  and emoji; local wrappers only adapt the error semantics. */
size_t strutil_utf8_decode(const char *s, size_t avail, unsigned long *cp_out);

/** Value of one hex digit (0-15), or -1 when @p c is not 0-9/a-f/A-F. */
int strutil_hex_nibble(char c);

/** Parse exactly @p digits hex digits (no sign, prefix or whitespace) into
 *  @p out. Returns false on a non-hex character, a NULL argument or a digit
 *  count outside 1..8; the callers that need an exact-length or trailing
 *  separator check do that themselves. */
bool strutil_parse_hex32(const char *text, size_t digits, uint32_t *out);

#ifdef __cplusplus
}
#endif

#endif /* STRUTIL_H */
