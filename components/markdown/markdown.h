/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file markdown.h
 * @module markdown
 * @layer leaf
 * @domain app
 * @provides Markdown/HTML renderers, DOM, CSS, pure image selection, render-cap counters, print paginator
 * @status stable
 * @test test/main/test_markdown.c, test/main/test_html.c
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Markdown rendering for P4MiniShell (CommonMark-ish subset).
 *
 * Line mode (`markdown_render_line`) renders single blocks (headings,
 * lists, quotes, hr) plus flanking-safe inline spans on any line, so
 * `echo`/`type` output can be styled without ever corrupting plain text
 * (`2 * 3`, `foo_bar`, `*ptr` need no closer and pass through untouched).
 * Document mode (`markdown_render_doc`) adds fences and aligned tables.
 * Everything emits ANSI SGR consumed by the existing pipeline (spans track
 * bold/italic/underline/strike; serial terminals render natively).
 */

#ifndef P4MINISHELL_MARKDOWN_H
#define P4MINISHELL_MARKDOWN_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Session auto-render for echo/type (default on). `markdown on|off`. */
void markdown_set_auto(bool on);
bool markdown_get_auto(void);

/** Display width in cells (ASCII 1, CJK 2, combining 0, control 0). */
size_t markdown_display_width(const char *s);

/** Copy src to dst minus SGR escape sequences (NUL-terminated, bounded).
 * Used by plain-text surfaces (viewer) to show rendered Markdown without
 * markup noise. Returns bytes written excluding NUL. */
size_t markdown_strip_ansi(const char *src, char *dst, size_t dst_size);

/**
 * Render one line to ANSI. Always NUL-terminates (truncates safely, closing
 * any open SGR). Returns true when markup transformed the line.
 */
bool markdown_render_line(const char *line, char *out, size_t out_size);

/**
 * Render a full document (fences, tables, lists). Always NUL-terminates.
 * Returns bytes written excluding NUL.
 */
size_t markdown_render_doc(const char *md, char *out, size_t out_size);

/**
 * Serialize a full document to a self-contained HTML fragment (writerdeck
 * `markdown export ... html` body). Always NUL-terminates; truncates safely.
 * Returns bytes written excluding NUL. Kept for embedding; the export verb
 * wraps it in a full page (see below).
 */
size_t markdown_render_html(const char *md, char *out, size_t out_size);

/**
 * Serialize a full document to a standalone HTML page (writerdeck
 * `markdown export ... html`): `<!DOCTYPE html>` wrapper with embedded
 * reader CSS around the `markdown_render_html` body. The title is escaped
 * for `<title>`; a NULL/empty title falls back to "P4MiniShell".
 * Always NUL-terminates; truncates safely. Returns bytes written excl. NUL.
 */
size_t markdown_render_html_page(const char *md, const char *title,
                                 char *out, size_t out_size);

/** Same body as markdown_render_html(), but XHTML-safe: void elements are
 *  self-closed (`<hr/>`, `<img .../>`) so the fragment can be embedded in an
 *  EPUB chapter (XML, not HTML5). The EPUB writer wraps it. */
size_t markdown_render_html_xhtml(const char *md, char *out, size_t out_size);

/** File extension (no dot) of the HTML export MIME/type hint, for reference. */
#define MARKDOWN_HTML_EXT "html"

/**
 * Lay out plain text (already ANSI-stripped) as fixed-size pages for the
 * writerdeck `markdown export ... print` format. Each page is @p cols wide and
 * @p rows tall, with a title/`Page N` header and a form-feed between pages.
 * Long lines are word-wrapped. Always NUL-terminates; truncates safely.
 * Returns bytes written excluding NUL.
 */
size_t markdown_render_print(const char *text, const char *title,
                             int cols, int rows,
                             char *out, size_t out_size);

/**
 * Replace each form feed (`\f`, the print export's page separator) with a
 * visible `page break` rule so a `.prn` file reads correctly on screen
 * (viewer/`type`); the raw bytes are left alone on disk. Always
 * NUL-terminates @p dst when non-NULL. Pass @p dst NULL for a measure-only
 * call. Returns the byte count that should be written (excl. NUL); a value
 * >= @p dst_size means truncation.
 */
size_t markdown_expand_form_feeds(const char *src, char *dst, size_t dst_size);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_MARKDOWN_H */
