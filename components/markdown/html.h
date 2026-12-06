/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file html.h
 * @brief HTML reading: render an HTML document to ANSI SGR.
 *
 * The reader counterpart of the HTML serializer in markdown_html.c. It is a
 * bounded, single-pass subset reader for on-device display of `.html`/`.htm`
 * files (the viewer, `type`, and the editor preview) and is written for the
 * constructs the serializer emits plus the common hand-written ones:
 * headings, paragraphs, lists, blockquotes, pre/code, tables, emphasis,
 * links, images, and the usual named/numeric entities. `head`, `script`,
 * `style`, and comments are skipped.
 *
 * Output is ANSI SGR, so plain surfaces reuse markdown_strip_ansi() and no
 * second stripper is needed. Self-contained (no shell/batch deps; its own
 * bounded writer and UTF-8 encoder), matching the other document renderers.
 */

#ifndef P4MINISHELL_HTML_H
#define P4MINISHELL_HTML_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Render an HTML document to ANSI SGR.
 *
 * Block tags map to line structure (headings, paragraphs, nested
 * `ul`/`ol` items, blockquotes, `pre`, table rows, `hr`), inline tags to
 * SGR (bold/italic/underline/strike, dim code, cyan-underlined links), and
 * entities are decoded to UTF-8. `head`/`title`/`script`/`style` and
 * comments are skipped. Always NUL-terminates @p out when it is non-NULL.
 *
 * @param html      NUL-terminated source (may be NULL -> returns 0).
 * @param out       Destination, or NULL for a measure-only call.
 * @param out_size  Destination size including the NUL.
 * @return the number of bytes that should be written (excluding the NUL);
 *         a value >= out_size means the destination was truncated.
 */
size_t html_render_ansi(const char *html, char *out, size_t out_size);

/** Decode one HTML entity at @p p (points at '&'). On success writes the
 *  codepoint and the bytes consumed (including '&' and ';'). Shared with the
 *  DOM parser so there is one entity table. */
bool html_entity_decode(const char *p, const char *end, unsigned long *cp_out,
                        size_t *consumed_out);

/**
 * The ONE HTML5 C1 / Windows-1252 remap for byte @p b.
 *
 * Bytes 0x80..0x9F return the authoritative override from the one table in
 * html_read.c; undefined slots and every byte outside that range return
 * U+FFFD, exactly as the reader's numeric-reference path does. Pure, no
 * allocation. Consumers (the browser verdict, host gates) call this instead
 * of mirroring the table so there is literally one C1 mapping in the tree.
 */
unsigned long html_c1_remap_cp(unsigned char b);

/** UTF-8 encode @p cp into @p buf (max 4 bytes); returns the byte count. */
size_t html_utf8_encode(unsigned long cp, char *buf);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_HTML_H */
