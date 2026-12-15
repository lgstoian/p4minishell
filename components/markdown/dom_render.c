/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file dom_render.c
 * @brief The single DOM layout renderer (TUI page and ANSI).
 *
 * Block/inline layout over the parsed DOM: headings, paragraphs, lists,
 * tables, pre, blockquotes, rules, links, images, and inline emphasis. Styles
 * come from the computed CSS (fg/bg/bold/italic/underline/align/font-scale);
 * the renderer never parses HTML or CSS itself and never touches SD/network
 * (the caller supplies the image loader), so the markdown leaf stays a leaf.
 */

#include "dom_render.h"

#include "ansi.h" /* ansi_image_glyph / ANSI_IMAGE_RAMP_* */
#include "gfx_ui.h" /* shared cell widgets: controls, boxes, buttons, fields */
#include "css_color.h"
#include "p4minishell_config.h"
#include "p4heap.h"
#include "render_stats.h"
#include "strutil.h" /* strutil_appendf: the ONE bounded append */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t fg;
    uint8_t bg;
    uint8_t fg_alpha;   /* colour alpha of the current colour (255 opaque) */
    uint8_t bg_alpha;   /* background alpha (0 = transparent, no rect) */
    uint8_t opacity;    /* cumulative CSS `opacity` of the ancestors + self */
    bool bold;
    bool italic;
    bool underline;
    uint8_t align;
    uint8_t font_scale;
    bool gradient_set;
    css_gradient_t gradient;
    bool shadow_set;
    uint8_t shadow_dos;
    uint8_t shadow_alpha;
    int shadow_x;
    int shadow_y;
    uint8_t border_radius;
    bool border;
    uint8_t border_style;
    uint8_t border_fg;
    bool nowrap;
} style_t;

/** One coalesced background run: a rectangle of one colour. */
typedef struct {
    int start;
    int len;
    int y0;
    uint8_t color;
    uint8_t alpha;
} bg_run_t;

typedef struct {
    const dom_render_ops_t *ops;
    int row;
    int col;
    int indent;
    int depth;              /* nested block depth (render_block recursion) */
    int list_depth;         /* nested ul/ol depth, set by render_list only */
    bool done;
    bool row_has_content;   /* a cell/link/background touched the current row */
    int blank_run;          /* consecutive newline()s on a row nothing touched */
    uint32_t blank_collapsed; /* rows folded away by the blank collapse */
    dom_node_t *reader_heading; /* <main> H1 kept outside the content container */
    int cols;               /* live column limit (sub-boxes narrow this) */
    int box_left;           /* 1-based left column of the current box */
    int box_width;          /* width of the current box (background paint) */
} render_ctx_t;

/** Deepest block nesting the renderer follows before flattening the rest to
 *  text. Real pages nest a few dozen <div>s; a malformed or hostile document
 *  can nest thousands, and a per-level recursion would exhaust the shell
 *  worker's 28 KB stack (the live Wikipedia page did). 32 levels is far more
 *  than any readable layout needs and keeps the stack bounded. */
#define DOM_RENDER_MAX_DEPTH 32

/** Tables are buffered before column alignment. The cap is generous (16x8,
 *  128 B per cell) but the scratch is ~31 KB, so it is allocated from PSRAM
 *  (with a plain-malloc fallback) rather than carried on the command worker's
 *  stack. A refused allocation is counted, never rendered from a half-zeroed
 *  buffer. */
#define DOM_TABLE_MAX_ROWS 16
#define DOM_TABLE_MAX_COLS 8
#define DOM_TABLE_CELL_BYTES 128

/** Deepest nested list whose markers are laid out separately. Beyond it the
 *  subtree is flattened to text and the drop is counted. */
#define DOM_LIST_MAX_DEPTH 4

/** Bounded <textarea> viewport: four rows of at most 72 content columns. */
#define DOM_TEXTAREA_MAX_ROWS 4
#define DOM_TEXTAREA_MAX_COLS 72

/** Register one tappable region. The command spelling comes from the optional
 *  dom_render_ops_t::link_command seam; when it is NULL the historical
 *  `browser <href>` / `browser js <id>` strings are kept, so the ANSI reader
 *  and every existing surface stay byte-identical. */
static void render_link_command(render_ctx_t *c, int x, int y, int w, int h,
                                const char *target, int kind)
{
    char cmd[600];
    const char *out = NULL;

    if (c->ops->put_link == NULL || target == NULL || target[0] == '\0') {
        return;
    }
    if (c->ops->link_command != NULL) {
        out = c->ops->link_command(c->ops->ctx, target, kind);
    }
    if (out == NULL) {
        if (kind == DOM_LINK_JS) {
            snprintf(cmd, sizeof(cmd), "browser js %s", target);
        } else {
            snprintf(cmd, sizeof(cmd), "browser %s", target);
        }
        out = cmd;
    }
    c->ops->put_link(c->ops->ctx, x, y, w, h, out);
    if (y == c->row) {
        /* A link region counts as content: an overlay-only row is still a
         * row the page laid out, not a collapsible blank. */
        c->row_has_content = true;
    }
}

typedef struct {
    char cells[DOM_TABLE_MAX_ROWS][DOM_TABLE_MAX_COLS][DOM_TABLE_CELL_BYTES];
    style_t cell_styles[DOM_TABLE_MAX_ROWS][DOM_TABLE_MAX_COLS];
    uint8_t aligns[DOM_TABLE_MAX_ROWS][DOM_TABLE_MAX_COLS];
    uint16_t spans[DOM_TABLE_MAX_ROWS][DOM_TABLE_MAX_COLS];
    uint16_t row_spans[DOM_TABLE_MAX_ROWS][DOM_TABLE_MAX_COLS];
    bool header[DOM_TABLE_MAX_ROWS];
    bool covered[DOM_TABLE_MAX_ROWS][DOM_TABLE_MAX_COLS];
    int widths[DOM_TABLE_MAX_COLS];
} dom_table_scratch_t;

/** Record a renderer degradation through the shared bounded-drop store. */
static void render_record_drop(uint32_t depth, uint32_t rows, uint32_t cells,
                               uint32_t bytes, uint32_t alloc_failed)
{
    render_stats_t delta = {0};

    delta.render_depth_drops = depth;
    delta.table_rows_dropped = rows;
    delta.table_cells_dropped = cells;
    delta.table_cell_bytes_dropped = bytes;
    delta.table_alloc_failures = alloc_failed;
    render_stats_add(&delta);
}

static size_t utf8_seq_len(const char *p)
{
    unsigned char c = (unsigned char)*p;
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

/** Decode the same 1..4 byte sequence utf8_seq_len() measured. */
/** Display width of one whitespace-delimited word in CELLS, not bytes.
 *  A CP437 box run uses three UTF-8 bytes per glyph; byte-based wrapping
 *  would fold an 80-cell frame after ~26 cells and print codepoint garbage
 *  on the next row. Only the wrap decision changes - emit_text still walks
 *  one codepoint at a time and never duplicates a decoder. */
static int utf8_word_cells(const char *p)
{
    int cells = 0;

    while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n') {
        p += utf8_seq_len(p);
        cells++;
    }
    return cells;
}

static uint32_t utf8_codepoint(const char *p, size_t n)
{
    uint32_t cp;
    size_t i;

    if (n == 1) return (unsigned char)p[0];
    if (n < 2 || n > 4) return 0;
    cp = (uint32_t)((unsigned char)p[0] & (0x7F >> n));
    for (i = 1; i < n; i++) {
        if (((unsigned char)p[i] & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (uint32_t)((unsigned char)p[i] & 0x3F);
    }
    return cp;
}

/**
 * Presentation fallback for the typographic codepoints the shipped 12x20 cell
 * font does not cover. This is applied at the ONE text sink (emit_text ->
 * emit_utf8) that feeds both the TUI cell and ANSI surfaces, so a page shows
 * an ASCII stand-in instead of an empty box on either surface. The DOM and
 * html_entity_decode() still hold the real codepoint: only drawing falls
 * back, the same rule the emoji adapter uses for glyphs outside the font.
 * No second colour/emoji/glyph map and no font change is involved.
 */
static const char *dom_presentation(uint32_t cp)
{
    static const struct {
        uint32_t cp;
        const char *text;
    } STAND_INS[] = {
        { 0x00A2, "c" },        /* ¢  cent */
        { 0x00A3, "GBP" },      /* £  pound */
        { 0x00A5, "JPY" },      /* ¥  yen */
        { 0x00A7, "S" },        /* §  section */
        { 0x00A9, "(c)" },      /* ©  copyright */
        { 0x00AB, "<<" },       /* «  left guillemet */
        { 0x00AC, "!" },        /* ¬  not */
        { 0x00AD, "" },         /* ­  soft hyphen: no cell */
        { 0x00AE, "(r)" },      /* ®  registered */
        { 0x00B0, "deg" },      /* °  degree */
        { 0x00B1, "+/-" },      /* ±  plus/minus */
        { 0x00B5, "u" },        /* µ  micro */
        { 0x00B6, "P" },        /* ¶  pilcrow */
        { 0x00B7, "." },        /* ·  middle dot */
        { 0x00BB, ">>" },       /* »  right guillemet */
        { 0x00BC, "1/4" },      /* ¼  one quarter */
        { 0x00BD, "1/2" },      /* ½  one half */
        { 0x00BE, "3/4" },      /* ¾  three quarters */
        { 0x00D7, "x" },        /* ×  multiplication */
        { 0x00F7, "/" },        /* ÷  division */
        { 0x2013, "-" },        /* –  en dash */
        { 0x2014, "--" },       /* —  em dash */
        { 0x2018, "'" },        /* ‘  left single quote */
        { 0x2019, "'" },        /* ’  right single quote */
        { 0x201A, "'" },        /* ‚  single low quote (C1) */
        { 0x201C, "\"" },       /* “  left double quote */
        { 0x201D, "\"" },       /* ”  right double quote */
        { 0x201E, "\"" },       /* „  double low quote (C1) */
        { 0x2020, "+" },        /* †  dagger (C1) */
        { 0x2021, "+" },        /* ‡  double dagger (C1) */
        { 0x2022, "*" },        /* •  bullet */
        { 0x2026, "..." },      /* …  ellipsis */
        { 0x2030, "%" },        /* ‰  per mille (C1) */
        { 0x2039, "<" },        /* ‹  single left angle (C1) */
        { 0x203A, ">" },        /* ›  single right angle (C1) */
        { 0x20AC, "EUR" },      /* €  euro */
        { 0x2122, "(tm)" },     /* ™  trademark */
        { 0xFFFD, "?" },        /* replacement: clamp, not a tofu box */
    };

    for (size_t i = 0; i < sizeof(STAND_INS) / sizeof(STAND_INS[0]); i++) {
        if (STAND_INS[i].cp == cp) return STAND_INS[i].text;
    }
    /* Anything else outside the shipped font's cmap would reach the cell sink
     * as raw UTF-8 bytes (a tofu box or codepoint garbage on the device). The
     * TUI font carries ASCII 0x20..0x7F, Latin-1 0xA0..0xFF (accented letters
     * like e-acute/ntilde/uuml), box drawing 0x2500..0x257F, geometric shapes
     * 0x25A0..0x25FF and symbols 0x2600..0x26FF (see tools/gen_tui_font.py
     * RANGES); those pass through. The typographic punctuation in STAND_INS
     * above keeps its ASCII stand-ins first. This is presentation only - the
     * DOM still holds the real codepoint. */
    if (cp >= 0x80 && !((cp >= 0xA0 && cp <= 0xFF) ||
                        (cp >= 0x2500 && cp <= 0x257F) ||
                        (cp >= 0x25A0 && cp <= 0x25FF) ||
                        (cp >= 0x2600 && cp <= 0x26FF))) {
        return "?";
    }
    return NULL;
}

bool dom_image_sample_rgb565(const uint16_t *src, int src_w, int src_h,
                             uint8_t *dst, int dst_w, int dst_h)
{
    if (src == NULL || dst == NULL || src_w < 1 || src_h < 1 ||
        dst_w < 1 || dst_h < 1) {
        return false;
    }
    for (int cy = 0; cy < dst_h; cy++) {
        int sy = (int)((int64_t)cy * src_h / dst_h);

        if (sy >= src_h) sy = src_h - 1;
        for (int cx = 0; cx < dst_w; cx++) {
            int sx = (int)((int64_t)cx * src_w / dst_w);
            uint16_t px;
            uint32_t rgb;
            int level;

            if (sx >= src_w) sx = src_w - 1;
            px = src[(size_t)sy * (size_t)src_w + (size_t)sx];
            /* The ONE RGB565 -> level/RGB step (ansi.h), shared with the live
             * TUI sampler in tui_frame.h: same normalisation, same ramp, same
             * palette, so a DOM image can never render darker than live. */
            level = ansi_image_level_rgb565(px, &rgb);
            dst[(size_t)cy * (size_t)dst_w + (size_t)cx] =
                (uint8_t)((ansi_cga_nearest(rgb) << 4) | level);
        }
    }
    return true;
}

/** Sample one cell of an already-packed image grid. This is the cell-level
 *  half of the same sampler: the RGB565 -> packed step above runs once at
 *  load time, and layout only picks cells from that grid. */
static uint8_t dom_image_cell(const dom_image_t *img, int cx, int cy,
                              int dst_w, int dst_h)
{
    int sx = (int)((int64_t)cx * img->width / dst_w);
    int sy = (int)((int64_t)cy * img->height / dst_h);

    if (sx >= img->width) sx = img->width - 1;
    if (sy >= img->height) sy = img->height - 1;
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    return img->pixels[(size_t)sy * (size_t)img->width + (size_t)sx];
}

/** CSS background-image repeats from the origin (the browser's floor(x/size)
 *  modulo rule for a positive origin), so a backdrop tile wraps instead of
 *  stretching. Same packed cell grid, same one sampler. */
static uint8_t dom_image_cell_tiled(const dom_image_t *img, int cx, int cy)
{
    int sx = cx % img->width;
    int sy = cy % img->height;

    if (sx < 0) sx += img->width;
    if (sy < 0) sy += img->height;
    return img->pixels[(size_t)sy * (size_t)img->width + (size_t)sx];
}

/** Report one image outcome through the optional sink, with a safe default
 *  for a missing native size (a cache hit stores only the packed cells). */
static void dom_report_image(const render_ctx_t *c, const char *kind,
                             const char *src, dom_image_state_t state,
                             const dom_image_t *img, int fit_w, int fit_h,
                             const char *alt)
{
    dom_image_report_t report;

    if (c->ops->report_image == NULL) return;
    memset(&report, 0, sizeof(report));
    report.kind = kind;
    report.src = (src != NULL && src[0] != '\0') ? src : "-";
    report.state = state;
    /* The caller's sink knows the pre-fit native size (it decoded the image);
     * here the best available answer is the packed grid it handed us. */
    report.native_w = img != NULL ? img->width : 0;
    report.native_h = img != NULL ? img->height : 0;
    report.fit_w = fit_w;
    report.fit_h = fit_h;
    report.alt = (alt != NULL && alt[0] != '\0') ? alt : "-";
    c->ops->report_image(c->ops->ctx, &report);
}

static bool is_skip_tag(const char *tag)
{
    return strcmp(tag, "script") == 0 || strcmp(tag, "style") == 0 ||
           strcmp(tag, "head") == 0 || strcmp(tag, "title") == 0 ||
           strcmp(tag, "meta") == 0 || strcmp(tag, "link") == 0 ||
           strcmp(tag, "noscript") == 0;
}

/** MediaWiki edit links / empty-element placeholders add no article content. */
static bool render_skip_node(const dom_node_t *node)
{
    if (node == NULL) return true;
    if (node->type == DOM_NODE_ELEMENT && node->display == DOM_DISPLAY_NONE) {
        return true;
    }
    if (node->type == DOM_NODE_ELEMENT && is_skip_tag(node->tag)) {
        return true;
    }
    return node->type == DOM_NODE_ELEMENT &&
           (dom_node_has_class(node, "mw-editsection") ||
            dom_node_has_class(node, "mw-empty-elt"));
}

static bool is_block_tag(const char *tag)
{
    static const char *tags[] = {
        "address", "article", "aside", "blockquote", "body", "canvas", "div", "dl",
        "dt", "dd", "fieldset", "figcaption", "figure", "footer", "form",
        "h1", "h2", "h3", "h4", "h5", "h6", "header", "hr", "li", "main",
        "nav", "ol", "p", "pre", "section", "table", "tbody", "td",
        "textarea", "tfoot", "th", "thead", "tr", "ul", "br", NULL
    };
    for (int i = 0; tags[i] != NULL; i++) {
        if (strcmp(tag, tags[i]) == 0) return true;
    }
    return false;
}

static style_t style_merge(const dom_node_t *node, const style_t *parent)
{
    style_t s = *parent;

    if (node == NULL || node->type != DOM_NODE_ELEMENT) return s;
    if (node->fg != 16 || node->fg_alpha == 0) {
        s.fg = node->fg;
        s.fg_alpha = node->fg_alpha;
    }
    if (node->bg_set) {
        s.bg = node->bg;
        s.bg_alpha = node->bg_alpha;
    }
    /* `opacity` multiplies the whole subtree (CSS Compositing and Blending);
     * it applies even to a node that replaces the inherited colour. */
    s.opacity = (uint8_t)(((uint32_t)s.opacity * node->opacity) / 255u);
    if (node->bold) s.bold = true;
    if (node->italic) s.italic = true;
    if (node->underline) s.underline = true;
    if (node->align != 0) s.align = node->align;
    if (node->font_scale > s.font_scale) s.font_scale = node->font_scale;
    /* Visual paint is per-box (not inherited), like CSS background/box-shadow. */
    if (node->gradient_set) {
        s.gradient_set = true;
        s.gradient = node->gradient;
    }
    if (node->shadow_set) {
        s.shadow_set = true;
        s.shadow_dos = node->shadow_dos;
        s.shadow_alpha = node->shadow_alpha;
        s.shadow_x = node->shadow_x;
        s.shadow_y = node->shadow_y;
    }
    s.border_radius = node->border_radius;
    s.border = node->border;
    s.border_style = node->border_style;
    s.border_fg = node->border_fg;
    s.nowrap = node->nowrap || s.nowrap;
    return s;
}

static void ansi_sgr(char *buf, size_t n, const style_t *s)
{
    size_t pos = 0;

    pos = strutil_appendf(buf, n, pos, "\x1b[0m");
    if (s->bold) pos = strutil_appendf(buf, n, pos, "\x1b[1m");
    if (s->italic) pos = strutil_appendf(buf, n, pos, "\x1b[3m");
    if (s->underline) pos = strutil_appendf(buf, n, pos, "\x1b[4m");
    if (s->fg < 8) pos = strutil_appendf(buf, n, pos, "\x1b[3%dm", s->fg);
    else if (s->fg < 16) pos = strutil_appendf(buf, n, pos, "\x1b[9%dm", s->fg - 8);
    if (s->bg < 8) pos = strutil_appendf(buf, n, pos, "\x1b[4%dm", s->bg);
    else if (s->bg < 16) pos = strutil_appendf(buf, n, pos, "\x1b[10%dm", s->bg - 8);
}

static void newline(render_ctx_t *c)
{
    if (c->done) return;
    if (c->ops->tui) {
        if (!c->row_has_content) {
            /* Text-browser blank collapse: a row that no cell, link,
             * background or image touched does not advance the page budget
             * past the first blank. The Vector 2022 skin's nav chrome spent
             * the whole 200-row TUI page budget on blank spacer rows, so the
             * article body never reached the budget (measured 2026-12-12,
             * live ESP32 article: last chrome row 181, article never
             * rendered). At most one blank row survives between two content
             * rows - the classic terminal-browser behavior. */
            if (c->blank_run >= 1) {
                c->blank_collapsed++;
                c->col = c->indent + 1;
                return;
            }
            c->blank_run++;
        } else {
            c->blank_run = 0;
        }
        c->row++;
        c->col = c->indent + 1;
        c->row_has_content = false;
        if (c->row > c->ops->rows) c->done = true;
    } else {
        if (c->ops->put_ansi) c->ops->put_ansi(c->ops->ctx, "\n");
        c->row++;
        c->col = c->indent + 1;
    }
}

static void emit_utf8(render_ctx_t *c, const char *seq, size_t len,
                      const style_t *st)
{
    char tmp[8];
    uint8_t attr;
    uint8_t fg;
    uint8_t alpha;

    if (c->done) return;
    if (len == 0 || len >= sizeof(tmp)) return;
    memcpy(tmp, seq, len);
    tmp[len] = '\0';
    /* A cell holds one opaque DOS colour, so translucent text is composited
     * over the effective background here, once, for every surface. The ANSI
     * sink gets the same nearest colour; TUI cells and ANSI output therefore
     * agree on what `rgba()` text looks like. */
    fg = st->fg;
    alpha = (uint8_t)(((uint32_t)st->fg_alpha * st->opacity) / 255u);
    if (alpha < 255) {
        uint8_t over = (st->bg < 16) ? st->bg : c->ops->base_bg;
        css_rgba_t blended = css_color_blend(
            css_color_from_dos(fg < 16 ? fg : c->ops->base_bg),
            css_color_from_dos(over & 15), alpha);

        fg = ansi_cga_nearest(((uint32_t)blended.r << 16) |
                              ((uint32_t)blended.g << 8) | blended.b);
    }
    attr = (uint8_t)((st->bold ? 1u : 0u) | (st->italic ? 4u : 0u) |
                     (st->underline ? 8u : 0u));
    if (c->ops->tui && c->ops->put_cell != NULL) {
        c->ops->put_cell(c->ops->ctx, c->col, c->row, tmp,
                         fg, st->bg, attr);
        c->col++;
        c->row_has_content = true;
    } else if (c->ops->put_ansi != NULL) {
        char buf[64];
        size_t n = 0;
        style_t painted = *st;

        painted.fg = fg;
        ansi_sgr(buf, sizeof(buf), &painted);
        n = strlen(buf);
        if (n + len < sizeof(buf)) {
            memcpy(buf + n, tmp, len);
            buf[n + len] = '\0';
            c->ops->put_ansi(c->ops->ctx, buf);
        }
        c->col++;
    }
}

static void emit_text(render_ctx_t *c, const char *text, const style_t *st)
{
    const char *p = text;

    if (text == NULL) return;
    while (*p != '\0' && !c->done) {
        if (*p == '\n') {
            newline(c);
            p++;
            continue;
        }
        if (*p == ' ' || *p == '\t') {
            /* HTML collapses white space, and a space at the start of a line
             * is not displayed: the parser keeps run-edge spaces so inline
             * elements stay separated, and this drops the ones that land at a
             * line start (or after a wrap). */
            if (c->col > c->indent + 1 && c->col <= c->cols) {
                emit_utf8(c, " ", 1, st);
            }
            p++;
            continue;
        }
        {
            const char *start = p;
            size_t bytes;
            if (!st->nowrap && c->col > 1 &&
                c->col + utf8_word_cells(p) - 1 > c->cols) {
                newline(c);
            }
            while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n') p++;
            bytes = (size_t)(p - start);
            while (start < p && !c->done) {
                size_t n = utf8_seq_len(start);
                if (start + n > p) n = (size_t)(p - start);
                /* Emoji: one opts-in callback decides, so the markdown leaf
                 * never owns an emoji table (the caller's core answers). */
                if (n >= 3 && (c->ops->put_emoji != NULL ||
                               c->ops->emoji_fallback != NULL)) {
                    char emoji_buf[5] = { 0 };
                    int emoji_cells = 0;

                    if (c->ops->put_emoji != NULL &&
                        c->ops->put_emoji(c->ops->ctx, c->col, c->row, start,
                                          n, &emoji_cells)) {
                        c->col += emoji_cells;
                        c->row_has_content = true;
                        start += n;
                        continue;
                    }
                    if (c->ops->emoji_fallback != NULL) {
                        const char *replacement =
                            c->ops->emoji_fallback(c->ops->ctx, start, n,
                                                   emoji_buf);

                        if (replacement != NULL) {
                            emit_utf8(c, replacement, strlen(replacement), st);
                            start += n;
                            continue;
                        }
                    }
                }
                {
                    const char *stand_in =
                        dom_presentation(utf8_codepoint(start, n));

                    if (stand_in != NULL) {
                        emit_utf8(c, stand_in, strlen(stand_in), st);
                        start += n;
                        continue;
                    }
                }
                emit_utf8(c, start, n, st);
                start += n;
            }
            (void)bytes;
        }
    }
}

/* Concatenate a node's text descendants into @p out (spaces between runs). */
static void node_plain_text_append(const dom_node_t *node, char *out, size_t out_size,
                                   size_t *pos, bool *wrote, int depth)
{
    if (node == NULL || depth > 64) {
        return;
    }
    for (const dom_node_t *ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
        if (ch->type == DOM_NODE_TEXT) {
            size_t len = strlen(ch->text);

            if (len == 0) {
                continue;
            }
            if (*wrote && *pos + 1 < out_size && out[*pos - 1] != ' ') {
                out[(*pos)++] = ' ';
            }
            if (*pos + len + 1 >= out_size) {
                len = out_size - *pos - 1;
            }
            memcpy(out + *pos, ch->text, len);
            *pos += len;
            out[*pos] = '\0';
            *wrote = true;
        } else if (!render_skip_node(ch)) {
            /* Same buffer, no per-level 1 KB temporary: a deeply nested page
             * pushed this helper over the shell worker's stack. */
            node_plain_text_append(ch, out, out_size, pos, wrote, depth + 1);
        }
    }
}

static void node_plain_text(const dom_node_t *node, char *out, size_t out_size)
{
    size_t pos = 0;
    bool wrote = false;

    if (out == NULL || out_size == 0) return;
    out[0] = '\0';
    node_plain_text_append(node, out, out_size, &pos, &wrote, 0);
}

typedef struct {
    size_t len;
    char last;
    bool wrote;
} text_len_t;

static void node_plain_text_measure(const dom_node_t *node, text_len_t *acc, int depth)
{
    if (node == NULL || depth > 64) {
        return;
    }
    for (const dom_node_t *ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
        if (ch->type == DOM_NODE_TEXT) {
            size_t len = strlen(ch->text);

            if (len == 0) {
                continue;
            }
            if (acc->wrote && acc->last != ' ') {
                acc->len++;
            }
            acc->len += len;
            acc->last = ch->text[len - 1];
            acc->wrote = true;
        } else if (!render_skip_node(ch)) {
            node_plain_text_measure(ch, acc, depth + 1);
        }
    }
}

/** Length of node_plain_text()'s result without materializing it: the centering
 *  branches only need the width, and a 1 KB stack buffer per nested block was
 *  what overflowed the shell worker on a real Wikipedia page. */
static size_t node_plain_text_len(const dom_node_t *node)
{
    text_len_t acc = { 0, '\0', false };

    node_plain_text_measure(node, &acc, 0);
    return acc.len;
}

/** Deepest inline nesting the renderer recurses through.
 *
 * `render_inline_node` frames are ~670 bytes, and real markup nests spans,
 * fonts and anchors deeply (a news discussion page overflowed the command
 * worker's stack here). Past the cap the subtree's text is emitted flat.
 */
#define DOM_RENDER_INLINE_MAX_DEPTH 24

static void render_inline_node(render_ctx_t *c, dom_node_t *node, style_t st,
                               int depth);
static void render_flat_text(render_ctx_t *c, dom_node_t *node, style_t st,
                              int budget);
static void render_children(render_ctx_t *c, dom_node_t *node, style_t st, int indent);

/** Fit a packed image to the live page budget. TUI cells are ~2:1, so the
 *  cell height is img_h/(img_w*2); a tall image is then narrowed to keep that
 *  ratio. Shared by the drawing path and the outcome report. */
static void dom_image_fit(const dom_image_t *img, int avail_w, int avail_h,
                          int max_w, int *out_w, int *out_h)
{
    if (max_w > 0 && avail_w > max_w) avail_w = max_w;
    if (avail_w < 4) avail_w = 4;
    if (avail_h < 2) avail_h = 2;
    *out_w = avail_w;
    *out_h = (avail_w * img->height) / (img->width * 2);
    if (*out_h < 2) *out_h = 2;
    if (*out_h > avail_h) {
        *out_h = avail_h;
        *out_w = (avail_h * img->width * 2) / img->height;
        if (*out_w > avail_w) *out_w = avail_w;
        if (*out_w < 4) *out_w = 4;
    }
}

static bool render_packed_image(render_ctx_t *c, const style_t *st,
                               const dom_image_t *img, int max_cell_w)
{
    int avail_w = c->cols - c->col - 2;
    int avail_h = c->ops->rows - c->row - 2;
    int cell_w;
    int cell_h;
    int x, y;
    int saved_indent = c->indent;

    /* Fit to the LIVE page budget rather than dropping an oversized image:
     * a large photo is scaled down, never silently replaced by alt text. */
    if (avail_h < 2) return false;   /* no rows left at all: honest fallback */
    dom_image_fit(img, avail_w, avail_h, max_cell_w, &cell_w, &cell_h);
    /* A centered image shifts the whole box (border included) so it sits in
     * the page's content column instead of hugging the left edge. The indent
     * makes newline() restart each row at the box's left cell. */
    if (c->ops->tui && st->align == 1) {
        c->indent = (c->cols - (cell_w + 2)) / 2;
        if (c->indent < 0) c->indent = 0;
        c->col = c->indent + 1;
    }
    /* ASCII border/cells: the TUI font's box/block glyphs are full-width,
     * which breaks the 80-column grid; ASCII is monospace. */
    emit_text(c, "+", st);
    for (x = 0; x < cell_w && !c->done; x++) emit_text(c, "-", st);
    emit_text(c, "+", st);
    newline(c);
    for (y = 0; y < cell_h && !c->done; y++) {
        emit_text(c, "|", st);
        for (x = 0; x < cell_w; x++) {
            uint8_t packed = dom_image_cell(img, x, y, cell_w, cell_h);
            style_t cell = *st;
            uint8_t fg = (uint8_t)(packed >> 4);
            /* CSS opacity on an image box composites its sampled DOS colour
             * over the page background via the ONE colour blend helper. */
            if (st->opacity < 255) {
                css_rgba_t over = css_color_from_dos((uint8_t)(c->ops->base_bg & 15));
                css_rgba_t blended = css_color_blend(css_color_from_dos(fg),
                                                     over, st->opacity);

                fg = css_color_to_dos(&blended);
            }
            /* The TUI label renders only the foreground colour and LVGL
             * treats a literal '#' as the recolor delimiter, so the ramp
             * MUST NOT contain '#' (see ansi_image_glyph). */
            {
                char glyph[2];

                glyph[0] = ansi_image_glyph(packed & 0x0F);
                glyph[1] = '\0';
                cell.fg = fg;
                cell.bg = 16;
                emit_text(c, glyph, &cell);
            }
        }
        emit_text(c, "|", st);
        newline(c);
    }
    emit_text(c, "+", st);
    for (x = 0; x < cell_w && !c->done; x++) emit_text(c, "-", st);
    emit_text(c, "+", st);
    newline(c);
    c->indent = saved_indent;
    return true;
}

/** Deepest block nesting at which an image may be fetched INLINE, when the
 * caller has no flat prefetch pass. The browser supplies prefetch_images and
 * warms its decoded cache before layout, so its deep infobox/figure images do
 * not pay a TLS fetch on the worker's 28 KB stack during recursion. */
#define DOM_RENDER_IMAGE_FETCH_DEPTH 8

static void render_image(render_ctx_t *c, dom_node_t *node, const style_t *st)
{
    dom_image_t img;

    memset(&img, 0, sizeof(img));
    if ((c->ops->prefetch_images != NULL ||
         c->depth <= DOM_RENDER_IMAGE_FETCH_DEPTH) &&
        c->ops->load_image != NULL && node->src[0] != '\0' &&
        c->ops->load_image(c->ops->ctx, node->src, &img) &&
        img.pixels != NULL && img.width > 0 && img.height > 0) {
        int fit_w;
        int fit_h;
        bool drawn;

        dom_image_fit(&img, c->cols - c->col - 2,
                      c->ops->rows - c->row - 2, 32, &fit_w, &fit_h);
        drawn = render_packed_image(c, st, &img, 32);
        free(img.pixels);
        if (drawn) {
            dom_report_image(c, "img", node->src,
                             fit_w < img.width || fit_h < img.height
                                 ? DOM_IMAGE_RESIZED : DOM_IMAGE_OK,
                             &img, fit_w, fit_h, node->alt);
            return;
        }
    }
    {
        char alt[300];

        /* A decode failure is visible, not a silent gap: the alt text is the
         * documented fallback and is reported before it is drawn. */
        dom_report_image(c, "img", node->src, DOM_IMAGE_MISSING, &img,
                         0, 0, node->alt);
        snprintf(alt, sizeof(alt), "[%s]", node->alt[0] ? node->alt : "image");
        emit_text(c, alt, st);
    }
}

/** <canvas>: the browser supplies the bitmap (load_canvas); a no-JS surface
 *  (editor preview, print-to-HTML, EPUB) leaves the callback unset and gets
 *  the element's fallback content, exactly as the HTML spec requires. */
static void render_canvas(render_ctx_t *c, dom_node_t *node, const style_t *st)
{
    dom_image_t img;

    memset(&img, 0, sizeof(img));
    if (c->ops->load_canvas != NULL &&
        c->ops->load_canvas(c->ops->ctx, node, &img) &&
        img.pixels != NULL && img.width > 0 && img.height > 0) {
        int fit_w;
        int fit_h;
        bool drawn;

        dom_image_fit(&img, c->cols - c->col - 2,
                      c->ops->rows - c->row - 2, 60, &fit_w, &fit_h);
        drawn = render_packed_image(c, st, &img, 60);
        free(img.pixels);
        if (drawn) {
            dom_report_image(c, "canvas", node->id,
                             fit_w < img.width || fit_h < img.height
                                 ? DOM_IMAGE_RESIZED : DOM_IMAGE_OK,
                             &img, fit_w, fit_h, NULL);
            return;
        }
    }
    dom_report_image(c, "canvas", node->id, DOM_IMAGE_FALLBACK, &img,
                     0, 0, NULL);
    render_children(c, node, *st, c->indent);
}

/* ---- Shared cell-GUI adapter over the current renderer cursor -------------
 * Controls are painted with components/gfx/gfx_ui.h, the same cell widgets
 * the batch `draw`/`ui` verbs use. The rest of inline flow (links, emphasis,
 * images) stays on the renderer's existing cursor/wrap path. */
typedef struct {
    render_ctx_t *c;
} dom_ui_sink_t;

static void dom_ui_put_cell(void *ctx, int col, int row, const char *utf8,
                            uint8_t fg, uint8_t bg, uint8_t attr)
{
    dom_ui_sink_t *sink = (dom_ui_sink_t *)ctx;
    render_ctx_t *c;

    if (sink == NULL || sink->c == NULL || sink->c->ops->put_cell == NULL) return;
    c = sink->c;
    if (col < 1 || col > c->cols || row < 1 || row > c->ops->rows) return;
    c->ops->put_cell(c->ops->ctx, col, row, utf8, fg, bg, attr);
    if (row == c->row) c->row_has_content = true;
}

static bool dom_ui_available(const render_ctx_t *c)
{
    return c != NULL && c->ops->tui && c->ops->put_cell != NULL;
}

static bool dom_ui_begin(render_ctx_t *c, int width, gfx_ui_canvas_t *cv,
                         dom_ui_sink_t *sink)
{
    if (width < 1) width = 1;
    if (c->col + width - 1 > c->cols) newline(c);
    if (c->done || c->row > c->ops->rows) return false;
    if (width > c->cols) width = c->cols;
    sink->c = c;
    {
        gfx_ui_rect_t clip = gfx_ui_rect(1, 1, c->cols, c->ops->rows);
        gfx_ui_canvas_init(cv, sink, dom_ui_put_cell, NULL, clip);
    }
    return true;
}

static void render_inline_node(render_ctx_t *c, dom_node_t *node, style_t st,
                               int depth)
{
    if (depth > DOM_RENDER_INLINE_MAX_DEPTH) {
        /* Too deep to lay out: keep the words, drop the styling. */
        render_record_drop(1, 0, 0, 0, 0);
        render_flat_text(c, node, st, 64);
        return;
    }
    if (node == NULL || c->done) return;
    if (node->type == DOM_NODE_TEXT) {
        emit_text(c, node->text, &st);
        return;
    }
    if (render_skip_node(node)) return;
    st = style_merge(node, &st);
    if (strcmp(node->tag, "br") == 0) {
        newline(c);
        return;
    }
    if (strcmp(node->tag, "img") == 0) {
        render_image(c, node, &st);
        return;
    }
    if (strcmp(node->tag, "input") == 0) {
        char label[300];
        bool toggle = strcmp(node->input_type, "checkbox") == 0;
        bool radio = strcmp(node->input_type, "radio") == 0;
        bool range = strcmp(node->input_type, "range") == 0;
        uint8_t fg = node->disabled ? 8 : st.fg;

        if (dom_ui_available(c)) {
            int x = c->col;
            int width;
            gfx_ui_canvas_t cv;
            dom_ui_sink_t sink;

            if (toggle || radio) width = 3;
            else if (range) width = 14;
            else {
                const char *txt = node->value[0] != '\0' ? node->value :
                                  (node->placeholder[0] != '\0' ? node->placeholder :
                                   (node->input_type[0] ? node->input_type : "text"));
                int n = gfx_ui_text_cells(txt) + 2;
                width = n < 3 ? 3 : n;
            }
            if (!dom_ui_begin(c, width, &cv, &sink)) return;
            {
                gfx_ui_rect_t r = gfx_ui_rect(c->col, c->row, width, 1);

                if (toggle) {
                    gfx_ui_check(&cv, r, NULL, node->checked, false,
                                 node->disabled, fg, st.bg);
                } else if (radio) {
                    /* Inline single-glyph radio keeps the historical [x]/[ ]
                     * cell width; labeled radios use gfx_ui_radio() below. */
                    gfx_ui_check(&cv, r, NULL, node->checked, false,
                                 node->disabled, fg, st.bg);
                } else if (range) {
                    gfx_ui_slider(&cv, r, NULL, atoi(node->value), 0, 100,
                                  false, node->disabled, fg, st.bg);
                } else {
                    const char *txt = node->value[0] != '\0' ? node->value :
                                      (node->placeholder[0] != '\0' ? node->placeholder :
                                       (node->input_type[0] ? node->input_type : "text"));
                    gfx_ui_field(&cv, r, txt, NULL, false, node->disabled, fg,
                                 st.bg);
                }
            }
            render_link_command(c, x, c->row, width, 1, node->id, DOM_LINK_JS);
            c->col += width;
            return;
        }
        if (toggle || radio) {
            snprintf(label, sizeof(label), "[%c]", node->checked ? 'x' : ' ');
        } else if (node->value[0] != '\0') {
            snprintf(label, sizeof(label), "[%s]", node->value);
        } else if (node->placeholder[0] != '\0') {
            snprintf(label, sizeof(label), "[%s]", node->placeholder);
        } else {
            snprintf(label, sizeof(label), "[%s]", node->input_type[0] ? node->input_type : "text");
        }
        if (node->disabled) st.fg = 8;
        emit_text(c, label, &st);
        render_link_command(c, c->col - (int)strlen(label), c->row,
                            (int)strlen(label), 1, node->id, DOM_LINK_JS);
        return;
    }
    if (strcmp(node->tag, "select") == 0) {
        dom_node_t *chosen = NULL;
        char label[300];

        for (dom_node_t *ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
            if (ch->type == DOM_NODE_ELEMENT && strcmp(ch->tag, "option") == 0) {
                if (ch->checked) { chosen = ch; break; }
                if (chosen == NULL) chosen = ch;
            }
        }
        node_plain_text(chosen != NULL ? chosen : node, label, sizeof(label));
        if (dom_ui_available(c)) {
            int width = gfx_ui_text_cells(label) + 2;
            gfx_ui_canvas_t cv;
            dom_ui_sink_t sink;

            if (width < 3) width = 3;
            if (!dom_ui_begin(c, width, &cv, &sink)) return;
            gfx_ui_field(&cv, gfx_ui_rect(c->col, c->row, width, 1), label,
                         NULL, false, node->disabled,
                         node->disabled ? (uint8_t)8 : st.fg, st.bg);
            c->col += width;
            return;
        }
        emit_text(c, "[", &st);
        emit_text(c, label, &st);
        emit_text(c, "]", &st);
        return;
    }
    if (strcmp(node->tag, "progress") == 0 || strcmp(node->tag, "meter") == 0) {
        int percent = atoi(node->value);
        int filled;

        if (percent < 0) percent = 0;
        if (percent > 100) percent = 100;
        if (dom_ui_available(c)) {
            gfx_ui_canvas_t cv;
            dom_ui_sink_t sink;

            if (!dom_ui_begin(c, 12, &cv, &sink)) return;
            gfx_ui_progress(&cv, gfx_ui_rect(c->col, c->row, 12, 1), NULL,
                            percent, 0, 100, st.fg, st.bg);
            c->col += 12;
            return;
        }
        filled = (percent * 10) / 100;
        emit_text(c, "[", &st);
        for (int i = 0; i < 10; i++) emit_text(c, i < filled ? "#" : "-", &st);
        emit_text(c, "]", &st);
        return;
    }
    if (strcmp(node->tag, "button") == 0) {
        int start_col = c->col;
        int start_row = c->row;
        bool plain = node->first_child != NULL &&
                     (node->first_child->next_sibling == NULL) &&
                     node->first_child->type == DOM_NODE_TEXT;

        if (dom_ui_available(c) && plain) {
            char label[256];
            int width;
            gfx_ui_canvas_t cv;
            dom_ui_sink_t sink;

            node_plain_text(node, label, sizeof(label));
            width = gfx_ui_text_cells(label) + 4;
            if (width < 4) width = 4;
            if (!dom_ui_begin(c, width, &cv, &sink)) return;
            gfx_ui_button(&cv, gfx_ui_rect(c->col, c->row, width, 1), label,
                          node->disabled ? (uint8_t)8 : st.fg, st.bg, false,
                          node->disabled);
            render_link_command(c, c->col, c->row, width, 1, node->id,
                                DOM_LINK_JS);
            c->col += width;
            return;
        }
        emit_text(c, "[ ", &st);
        for (dom_node_t *ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
            render_inline_node(c, ch, st, depth + 1);
        }
        emit_text(c, " ]", &st);
        if (c->row == start_row && c->col > start_col) {
            render_link_command(c, start_col, start_row, c->col - start_col, 1,
                                node->id, DOM_LINK_JS);
        }
        return;
    }
    if (strcmp(node->tag, "a") == 0 && node->href[0] != '\0') {
        int start_col = c->col;
        int start_row = c->row;
        st.fg = 11;
        st.underline = true;
        for (dom_node_t *ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
            render_inline_node(c, ch, st, depth + 1);
        }
        if (c->row == start_row && c->col > start_col) {
            render_link_command(c, start_col, start_row, c->col - start_col, 1,
                                node->href, DOM_LINK_HREF);
        }
        if (c->ops->ansi_links) {
            char suffix[540];
            snprintf(suffix, sizeof(suffix), " (%s)", node->href);
            emit_text(c, suffix, &st);
        }
        return;
    }
    if (strcmp(node->tag, "strong") == 0 || strcmp(node->tag, "b") == 0) {
        st.bold = true;
    } else if (strcmp(node->tag, "em") == 0 || strcmp(node->tag, "i") == 0) {
        st.italic = true;
    } else if (strcmp(node->tag, "u") == 0 || strcmp(node->tag, "ins") == 0) {
        st.underline = true;
    } else if (strcmp(node->tag, "del") == 0 || strcmp(node->tag, "s") == 0) {
        st.underline = true;
        st.fg = 8;
    } else if (strcmp(node->tag, "code") == 0 || strcmp(node->tag, "kbd") == 0 ||
               strcmp(node->tag, "samp") == 0) {
        st.fg = 14;
        st.bg = 8;
    } else if (strcmp(node->tag, "mark") == 0) {
        if (st.bg == 16) st.bg = 14;
        st.fg = 0;
    } else if (strcmp(node->tag, "small") == 0) {
        st.fg = 8;
    }
    for (dom_node_t *ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
        render_inline_node(c, ch, st, depth + 1);
    }
}

static void render_block(render_ctx_t *c, dom_node_t *node, style_t st, int indent);
static void render_list(render_ctx_t *c, dom_node_t *node, style_t st,
                        int indent, bool ordered, int depth);

static void render_flat_text(render_ctx_t *c, dom_node_t *node, style_t st, int budget)
{
    if (node == NULL || c->done || budget <= 0) {
        return;
    }
    if (node->type == DOM_NODE_TEXT) {
        emit_text(c, node->text, &st);
        return;
    }
    if (render_skip_node(node)) {
        return;
    }
    for (dom_node_t *ch = node->first_child; ch != NULL && !c->done;
         ch = ch->next_sibling) {
        render_flat_text(c, ch, st, budget - 1);
    }
}

static void render_children(render_ctx_t *c, dom_node_t *node, style_t st, int indent)
{
    for (dom_node_t *ch = node->first_child; ch != NULL && !c->done; ch = ch->next_sibling) {
        if (ch->type == DOM_NODE_TEXT) {
            emit_text(c, ch->text, &st);
            continue;
        }
        if (render_skip_node(ch)) continue;
        if (is_block_tag(ch->tag)) {
            if (c->depth >= DOM_RENDER_MAX_DEPTH) {
                /* Documented degradation: beyond the cap the subtree's text is
                 * emitted inline instead of laid out as nested blocks. No
                 * crash, no unbounded stack, no content silently dropped. */
                render_record_drop(1, 0, 0, 0, 0);
                render_flat_text(c, ch, st, 64);
            } else {
                c->depth++;
                render_block(c, ch, st, indent);
                c->depth--;
            }
        } else {
            render_inline_node(c, ch, st, 0);   /* inline child of a block */
        }
    }
}

static void render_table(render_ctx_t *c, dom_node_t *node, style_t st, int indent)
{
    dom_table_scratch_t *t;
    int rows = 0;
    int cols = 0;
    dom_node_t *row;
    int total = 0;
    int start;
    uint32_t rows_dropped = 0;
    uint32_t cells_dropped = 0;
    uint32_t bytes_dropped = 0;

    t = (dom_table_scratch_t *)p4heap_calloc_psram(1, sizeof(*t));
    if (t == NULL) t = (dom_table_scratch_t *)p4heap_calloc_any(1, sizeof(*t));
    if (t == NULL) {
        render_record_drop(0, 0, 0, 0, 1);
        return;
    }

    /* One occupancy grid for both directions: a colspan marks columns in the
     * current row, a rowspan marks them in the rows it covers. Placing each
     * cell in the first free column honours the already-parsed row_span
     * instead of letting a following <td> overwrite the spanned slot. */
    for (row = node->first_child; row != NULL; row = row->next_sibling) {
        dom_node_t *tr = row;
        int next_col = 0;

        if (tr->type != DOM_NODE_ELEMENT) continue;
        if (strcmp(tr->tag, "thead") == 0 || strcmp(tr->tag, "tbody") == 0 ||
            strcmp(tr->tag, "tfoot") == 0) {
            tr = tr->first_child;
        }
        if (tr == NULL || strcmp(tr->tag, "tr") != 0) continue;
        if (rows >= DOM_TABLE_MAX_ROWS) {
            rows_dropped++;
            continue;
        }
        for (dom_node_t *td = tr->first_child; td != NULL; td = td->next_sibling) {
            int ci;
            int span;
            int rspan;
            size_t plain_len;
            size_t cell_len;

            if (td->type != DOM_NODE_ELEMENT) continue;
            if (strcmp(td->tag, "td") != 0 && strcmp(td->tag, "th") != 0) continue;
            ci = next_col;
            while (ci < DOM_TABLE_MAX_COLS && t->covered[rows][ci]) ci++;
            if (ci >= DOM_TABLE_MAX_COLS) {
                cells_dropped++;
                continue;
            }
            span = td->col_span > 1 ? td->col_span : 1;
            if (span > DOM_TABLE_MAX_COLS - ci) {
                cells_dropped += (uint32_t)(span - (DOM_TABLE_MAX_COLS - ci));
                span = DOM_TABLE_MAX_COLS - ci;
            }
            rspan = td->row_span > 1 ? td->row_span : 1;
            if (rspan > DOM_TABLE_MAX_ROWS - rows) {
                rows_dropped += (uint32_t)(rspan - (DOM_TABLE_MAX_ROWS - rows));
                rspan = DOM_TABLE_MAX_ROWS - rows;
            }
            plain_len = node_plain_text_len(td);
            if (plain_len >= DOM_TABLE_CELL_BYTES) {
                bytes_dropped += (uint32_t)(plain_len - (DOM_TABLE_CELL_BYTES - 1));
            }
            node_plain_text(td, t->cells[rows][ci], sizeof(t->cells[rows][ci]));
            t->cell_styles[rows][ci] = style_merge(td, &st);
            t->aligns[rows][ci] = t->cell_styles[rows][ci].align;
            t->spans[rows][ci] = (uint16_t)span;
            t->row_spans[rows][ci] = (uint16_t)rspan;
            /* The owning cell stays uncovered in its own row so it is drawn;
             * only the extra colspan columns are consumed. Rows below are
             * fully covered because the rowspan owns those slots. */
            for (int s = 1; s < span; s++) {
                t->covered[rows][ci + s] = true;
                /* A spanned column has no text of its own; give it a floor so
                 * responsive sizing can still distribute the combined width. */
                if (t->widths[ci + s] < 4) t->widths[ci + s] = 4;
            }
            for (int r = rows + 1; r < rows + rspan; r++) {
                for (int s = 0; s < span; s++) {
                    t->covered[r][ci + s] = true;
                }
            }
            if (strcmp(td->tag, "th") == 0) t->header[rows] = true;
            cell_len = strlen(t->cells[rows][ci]);
            if (cell_len > (size_t)t->widths[ci]) t->widths[ci] = (int)cell_len;
            next_col = ci + span;
        }
        if (next_col > cols) cols = next_col;
        rows++;
    }
    if (rows_dropped > 0 || cells_dropped > 0 || bytes_dropped > 0) {
        render_record_drop(0, rows_dropped, cells_dropped, bytes_dropped, 0);
    }
    if (rows == 0 || cols == 0) {
        p4heap_free(t);
        return;
    }

    /* Total grid width of the table body (cells + 2-space gutters). */
    for (int x = 0; x < cols; x++) {
        total += t->widths[x];
        if (x + 1 < cols) total += 2;
    }
    /* Responsive mapping: a wide table is squeezed into the live page width,
     * never truncated mid-cell. This is the same one renderer on every
     * surface, so narrow TUI panels and 80-column dumps agree. */
    {
        int budget = c->cols - 2;
        int inner;
        long sum = 0;

        if (budget < cols * 4) budget = cols * 4;
        inner = budget - 2 * (cols - 1);
        if (inner < cols * 4) inner = cols * 4;
        for (int x = 0; x < cols; x++) sum += t->widths[x];
        if (sum > 0 && total > budget) {
            for (int x = 0; x < cols; x++) {
                int scaled = (int)((long)t->widths[x] * inner / sum);

                t->widths[x] = scaled < 4 ? 4 : scaled;
            }
            total = 0;
            for (int x = 0; x < cols; x++) {
                total += t->widths[x];
                if (x + 1 < cols) total += 2;
            }
        }
    }
    /* Center the table when the element's CSS text-align is center. Every row
     * (and the header rule) must restart at this column: newline() resets c->col
     * to the indent, so setting it once would center only the first row. */
    start = indent + 1;
    if (st.align == 1) {
        start = 1 + (c->cols - total) / 2;
        if (start < 1) start = 1;
    }

    for (int r = 0; r < rows && !c->done; r++) {
        c->col = start;
        for (int x = 0; x < cols; x++) {
            char padded[DOM_TABLE_CELL_BYTES];
            int len;
            int pad;
            int left;
            int right;

            if (t->covered[r][x]) continue;   /* consumed by colspan/rowspan */
            len = (int)strlen(t->cells[r][x]);
            if (len > (int)sizeof(padded) - 1) len = (int)sizeof(padded) - 1;
            {
                int span = t->spans[r][x] > 0 ? t->spans[r][x] : 1;
                int width = t->widths[x];

                for (int s = 1; s < span && x + s < cols; s++) {
                    width += 2 + t->widths[x + s];
                }
                pad = width - len;
            }
            if (pad < 0) pad = 0;
            if (pad > (int)sizeof(padded) - 1 - len) {
                pad = (int)sizeof(padded) - 1 - len;
            }
            left = t->aligns[r][x] == 2 ? pad : (t->aligns[r][x] == 1 ? pad / 2 : 0);
            right = pad - left;
            memset(padded, ' ', (size_t)left);
            memcpy(padded + left, t->cells[r][x], (size_t)len);
            memset(padded + left + len, ' ', (size_t)right);
            padded[left + len + right] = '\0';
            emit_text(c, padded, &t->cell_styles[r][x]);
            if (x + 1 < cols && !t->covered[r][x + 1]) {
                emit_text(c, "  ", &st);
            }
        }
        newline(c);
        if (t->header[r]) {
            c->col = start;
            for (int k = 0; k < total && !c->done; k++) {
                emit_text(c, "-", &st);
            }
            newline(c);
        }
    }
    p4heap_free(t);
}

static void render_pre(render_ctx_t *c, dom_node_t *node, style_t st, int indent)
{
    style_t code = st;
    const char *p;
    int saved = c->indent;

    code.fg = 15;
    code.bg = 8;
    c->indent = indent + 2;
    c->col = c->indent + 1;
    for (p = node->first_child && node->first_child->type == DOM_NODE_TEXT
                 ? node->first_child->text : ""; *p != '\0' && !c->done; ) {
        if (*p == '\n') {
            newline(c);
            p++;
            continue;
        }
        {
            size_t n = utf8_seq_len(p);
            if (c->col <= c->cols) emit_utf8(c, p, n, &code);
            p += n;
        }
    }
    c->indent = saved;
    newline(c);
}

static void render_list(render_ctx_t *c, dom_node_t *node, style_t st,
                        int indent, bool ordered, int depth)
{
    int index = 1;
    int saved = c->indent;
    int saved_depth = c->list_depth;

    if (depth >= DOM_LIST_MAX_DEPTH) {
        /* Explicit bounded fallback: past four list levels the nodes are
         * flattened to text instead of growing markers and indentation
         * indefinitely (a hostile page used to nest hundreds). */
        render_record_drop(1, 0, 0, 0, 0);
        render_flat_text(c, node, st, 64);
        return;
    }
    c->list_depth = depth + 1;
    for (dom_node_t *li = node->first_child; li != NULL && !c->done; li = li->next_sibling) {
        char marker[16];
        style_t ls;

        if (li->type != DOM_NODE_ELEMENT) continue;
        /* Browsers tolerate a list nested directly in a list without an <li>;
         * handle that here so its markers still deepen by one level. */
        if (strcmp(li->tag, "ul") == 0 || strcmp(li->tag, "ol") == 0) {
            render_list(c, li, st, indent + 2,
                        strcmp(li->tag, "ol") == 0, depth + 1);
            continue;
        }
        if (strcmp(li->tag, "li") != 0) continue;
        newline(c);
        c->indent = indent;
        c->col = indent + 1;
        if (ordered) {
            if (depth == 0) {
                snprintf(marker, sizeof(marker), "%d. ", index++);
            } else if (depth == 1) {
                snprintf(marker, sizeof(marker), "%c. ",
                         (char)('a' + ((index - 1) % 26)));
                index++;
            } else {
                snprintf(marker, sizeof(marker), "%d) ", index++);
            }
        } else {
            /* Depths 0/1 keep the classic dash so 80-column dumps stay
             * byte-identical; deeper levels get their own markers. */
            static const char *const bullets[] = {"- ", "- ", "o ", "* "};

            snprintf(marker, sizeof(marker), "%s",
                     bullets[depth < 4 ? depth : 3]);
        }
        emit_text(c, marker, &st);
        ls = style_merge(li, &st);
        render_children(c, li, ls, indent + 2);
    }
    c->list_depth = saved_depth;
    c->indent = saved;
}

/** Sample the shared linear-gradient at a cell position. The angle is mapped
 *  onto the cell grid (horizontal for 90/270, vertical for 0/180); any other
 *  angle uses the horizontal axis, which is the closest a cell grid can show. */
static css_rgba_t box_gradient_at(const css_gradient_t *gradient, int col,
                                  int row, int cols, int rows)
{
    uint8_t t;

    if (gradient->angle == 270 || gradient->angle == 0) {
        int total = (gradient->angle == 270) ? cols : rows;
        int axis = (gradient->angle == 270) ? col : row;
        int pos = (gradient->angle == 270) ? (cols - axis) : (rows - axis);
        t = (uint8_t)((uint32_t)pos * 255u / (uint32_t)(total > 1 ? total - 1 : 1));
    } else if (gradient->angle == 180) {
        t = (uint8_t)((uint32_t)row * 255u / (uint32_t)(rows > 1 ? rows - 1 : 1));
    } else {
        t = (uint8_t)((uint32_t)col * 255u / (uint32_t)(cols > 1 ? cols - 1 : 1));
    }
    return css_gradient_sample(gradient, t);
}

/** Paint one CSS box through the ONE fill_bg sink: optional box-shadow (a
 *  composited offset rectangle), a gradient sampled into <=16 strips, a solid
 *  background, and four cut corners for the border-radius subset. */
static void render_box_paint(render_ctx_t *c, const dom_node_t *node,
                             const style_t *st, int row0, int row1)
{
    int height = row1 - row0 + 1;

    if (c->ops->fill_bg == NULL || height < 1 || st->opacity == 0) return;
    /* A painted box makes its rows content rows: a background-only row is
     * layout the page asked for, never a collapsible blank. */
    c->row_has_content = true;
    if (st->shadow_set && st->shadow_alpha > 0 && st->shadow_dos < 16) {
        uint8_t alpha = (uint8_t)(((uint32_t)st->shadow_alpha * st->opacity) / 255u);

        if (alpha > 0) {
            css_rgba_t composited = css_color_composite(
                css_color_from_dos(st->shadow_dos),
                css_color_from_dos((uint8_t)(c->ops->base_bg & 15)));

            c->ops->fill_bg(c->ops->ctx, c->box_left + st->shadow_x,
                            row0 + st->shadow_y, c->box_width, height,
                            css_color_to_dos(&composited), alpha);
        }
    }
    if (st->gradient_set) {
        int strips = c->cols < 16 ? c->cols : 16;
        int step = strips > 0 ? (c->cols + strips - 1) / strips : 1;

        if (step < 1) step = 1;
        for (int ox = 0; ox < c->box_width; ox += step) {
            int col = c->box_left + ox;
            css_rgba_t sample = box_gradient_at(&st->gradient, ox, 0,
                                                 c->box_width, height);
            uint8_t alpha = (uint8_t)(((uint32_t)sample.a * st->opacity) / 255u);
            uint8_t dos = css_color_to_dos(&sample);

            if (alpha > 0 && dos < 16) {
                int w = ox + step <= c->box_width ? step : c->box_width - ox;

                c->ops->fill_bg(c->ops->ctx, col, row0, w, height, dos, alpha);
            }
        }
    } else if (node != NULL && node->bg_set && st->bg != 16 && st->bg_alpha > 0) {
        uint8_t alpha = (uint8_t)(((uint32_t)st->bg_alpha * st->opacity) / 255u);

        if (alpha > 0) {
            c->ops->fill_bg(c->ops->ctx, c->box_left, row0, c->box_width,
                            height, st->bg, alpha);
        }
    }
    if (st->border_radius > 0 && c->box_width > 2) {
        uint8_t cut = (uint8_t)(c->ops->base_bg & 15);
        int r = st->border_radius;

        if (r > c->box_width / 2) r = c->box_width / 2;
        if (r > 0) {
            c->ops->fill_bg(c->ops->ctx, c->box_left, row0, r, 1, cut, 255);
            c->ops->fill_bg(c->ops->ctx, c->box_left + c->box_width - r, row0,
                            r, 1, cut, 255);
            c->ops->fill_bg(c->ops->ctx, c->box_left, row1, r, 1, cut, 255);
            c->ops->fill_bg(c->ops->ctx, c->box_left + c->box_width - r, row1,
                            r, 1, cut, 255);
        }
    }
}

/** CSS grid/flex subset: lay out element children into at most
 *  @p columns tracks. The track count is responsive - a narrow page shows
 *  fewer columns - and each cell keeps its own computed style. */
static void render_grid(render_ctx_t *c, dom_node_t *node, style_t st,
                        int indent, int columns, bool flex)
{
    int used = 0;
    int index = 0;
    int width;

    if (columns < 1) columns = 1;
    if (flex) columns = 1;
    width = c->cols / columns;
    if (width < 8) width = 8;
    newline(c);
    for (dom_node_t *ch = node->first_child; ch != NULL && !c->done;
         ch = ch->next_sibling) {
        if (ch->type != DOM_NODE_ELEMENT || render_skip_node(ch)) {
            continue;
        }
        if (!flex) {
            if (index > 0 && index % columns == 0) newline(c);
            if (index % columns > 0) {
                c->col = 1 + (index % columns) * width;
            }
        } else if (index > 0) {
            emit_text(c, " ", &st);
        }
        {
            style_t child = style_merge(ch, &st);

            render_children(c, ch, child, indent);
        }
        used++;
        index++;
    }
    (void)used;
    newline(c);
}

/** <textarea> as a bounded box: a border, up to four wrapped content rows and
 *  one tap region. Its value is the existing DOM value field (or the element's
 *  text when no value attribute was given), so form state stays in the one
 *  DOM and the inline input/select/button path is unchanged. */
static void render_textarea(render_ctx_t *c, dom_node_t *node, style_t st,
                            int indent)
{
    const char *text = node->value[0] != '\0'
                           ? node->value
                           : (node->first_child != NULL &&
                              node->first_child->type == DOM_NODE_TEXT
                                  ? node->first_child->text : "");
    size_t len = strlen(text);
    size_t pos = 0;
    int width = c->cols - indent - 4;
    int col0 = indent + 1;
    int row0;
    int rows = 0;
    char line[DOM_TEXTAREA_MAX_COLS + 1];

    if (width < 8) width = 8;
    if (width > DOM_TEXTAREA_MAX_COLS) width = DOM_TEXTAREA_MAX_COLS;
    if (node->disabled) st.fg = 8;

    newline(c);
    row0 = c->row;
    c->col = col0;
    emit_text(c, "+", &st);
    for (int i = 0; i < width; i++) emit_text(c, "-", &st);
    emit_text(c, "+", &st);
    newline(c);

    if (len == 0) {
        c->col = col0;
        emit_text(c, "|", &st);
        for (int i = 0; i < width; i++) emit_text(c, " ", &st);
        emit_text(c, "|", &st);
        newline(c);
        rows = 1;
    }
    while (pos < len && rows < DOM_TEXTAREA_MAX_ROWS && !c->done) {
        const char *start = text + pos;
        const char *eol = strchr(start, '\n');
        size_t line_len = eol != NULL ? (size_t)(eol - start) : strlen(start);
        size_t off = 0;

        do {
            size_t take = line_len - off;

            if (take > (size_t)width) take = (size_t)width;
            c->col = col0;
            emit_text(c, "|", &st);
            memcpy(line, start + off, take);
            line[take] = '\0';
            emit_text(c, line, &st);
            for (size_t k = take; k < (size_t)width; k++) emit_text(c, " ", &st);
            emit_text(c, "|", &st);
            newline(c);
            off += take;
            rows++;
        } while (off < line_len && rows < DOM_TEXTAREA_MAX_ROWS && !c->done);
        pos = eol != NULL ? (size_t)(eol - text) + 1 : len;
    }
    c->col = col0;
    emit_text(c, "+", &st);
    for (int i = 0; i < width; i++) emit_text(c, "-", &st);
    emit_text(c, "+", &st);
    newline(c);
    render_link_command(c, col0, row0, width + 2, rows + 2, node->id,
                        DOM_LINK_JS);
}

/* ---- CSS box / flex / grid flow for block children ------------------------
 * Inline-only grid containers keep the historical inline render_grid path so
 * existing pages remain byte-stable. Containers with block children, explicit
 * gaps, wrapping or widths use a bounded 2D cell layout: children are rendered
 * into independent column slots with their own clip/indent and the row cursor
 * advances to the tallest cell. That makes real <div>/<section> flex and grid
 * pages line up instead of collapsing into a single vertical text stream. */
static bool child_is_block_box(const dom_node_t *ch)
{
    if (ch == NULL || ch->type != DOM_NODE_ELEMENT || render_skip_node(ch)) {
        return false;
    }
    if (is_block_tag(ch->tag)) return true;
    return ch->display == DOM_DISPLAY_BLOCK ||
           ch->display == DOM_DISPLAY_GRID ||
           ch->display == DOM_DISPLAY_FLEX;
}

static bool node_wants_box_flow(const dom_node_t *node)
{
    if (node == NULL) return false;
    /* Flex row/column containers use the 2D box flow (the old inline
     * render_grid collapsed every flex container into one column). Grid keeps
     * the historical inline path for plain fixture grids unless the page asks
     * for explicit gap/alignment/box declarations. */
    if (node->display == DOM_DISPLAY_GRID) {
        return node->gap > 0 || node->justify != 0 || node->align_items != 0 ||
               node->flex_dir != 0 || node->flex_wrap;
    }
    return node->display == DOM_DISPLAY_FLEX;
}

typedef struct {
    int row, col, indent, cols, depth, box_left, box_width, blank_run;
    bool row_has_content;
} dom_flow_save_t;

static void dom_flow_save(const render_ctx_t *c, dom_flow_save_t *s)
{
    s->row = c->row; s->col = c->col; s->indent = c->indent;
    s->cols = c->cols; s->depth = c->depth;
    s->box_left = c->box_left; s->box_width = c->box_width;
    s->blank_run = c->blank_run; s->row_has_content = c->row_has_content;
}

static void dom_flow_restore(render_ctx_t *c, const dom_flow_save_t *s)
{
    c->row = s->row; c->col = s->col; c->indent = s->indent;
    c->cols = s->cols; c->depth = s->depth;
    c->box_left = s->box_left; c->box_width = s->box_width;
    c->blank_run = s->blank_run; c->row_has_content = s->row_has_content;
}

/** Render one child into a fixed cell slot starting at row_top. Returns the
 *  next row after the child's content (exclusive). */
static int render_child_in_box(render_ctx_t *c, dom_node_t *ch, style_t st,
                               int left, int width, int row_top)
{
    dom_flow_save_t save;
    int next;

    if (width < 1) width = 1;
    dom_flow_save(c, &save);
    c->row = row_top > 1 ? row_top - 1 : 0;
    c->col = left;
    c->indent = left - 1;
    c->cols = left + width - 1;
    c->box_left = left;
    c->box_width = width;
    c->row_has_content = true;
    c->blank_run = 0;
    if (child_is_block_box(ch)) {
        if (c->depth >= DOM_RENDER_MAX_DEPTH) {
            render_record_drop(1, 0, 0, 0, 0);
            render_flat_text(c, ch, style_merge(ch, &st), 64);
            if (c->row <= row_top) c->row = row_top + 1;
        } else {
            c->depth++;
            render_block(c, ch, st, left - 1);
            c->depth--;
        }
    } else {
        style_t child = style_merge(ch, &st);
        render_inline_node(c, ch, child, 0);
        if (c->row <= row_top) c->row = row_top + 1;
    }
    next = c->row;
    dom_flow_restore(c, &save);
    return next;
}

static bool render_box_flow_layout(render_ctx_t *c, dom_node_t *node,
                                   style_t st, int columns)
{
    dom_node_t *kids[32];
    int n = 0;
    int gap = node->gap;
    int avail = c->cols - c->indent;
    int cols;
    int cell_w;
    int i = 0;
    bool grid = node->display == DOM_DISPLAY_GRID;
    bool col_flex = node->display == DOM_DISPLAY_FLEX && node->flex_dir == 1;
    bool wrap_rows;

    for (dom_node_t *ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
        if (ch->type == DOM_NODE_TEXT) {
            /* Non-whitespace direct text is an anonymous flex/grid item. The
             * 2D slot layout only handles element items, so let the normal
             * inline flow render this container instead of dropping text. */
            const char *tp = ch->text;
            if (tp != NULL) {
                while (*tp == ' ' || *tp == '\t' || *tp == '\n' || *tp == '\r') tp++;
                if (*tp != '\0') return false;
            }
            continue;
        }
        if (ch->type == DOM_NODE_ELEMENT && !render_skip_node(ch)) {
            if (n >= 32) return false;   /* keep all children: use normal flow */
            kids[n++] = ch;
        }
    }
    if (n == 0) return false;
    if (avail < 4) avail = 4;
    if (gap < 0) gap = 0;
    if (gap > 32) gap = 32;
    if (grid) {
        cols = columns > 0 ? columns : 2;
    } else if (col_flex) {
        cols = 1;
    } else if (node->flex_wrap) {
        cols = n;
        while (cols > 1 && (avail + gap) / (cols + gap) < 12) cols--;
    } else {
        cols = n;
    }
    if (cols > n) cols = n;
    if (cols < 1) cols = 1;
    if (grid && cols > 12) cols = 12;
    if (cols * 4 + gap * (cols - 1) > avail) {
        cols = (avail + gap) / (4 + gap);
        if (cols < 1) cols = 1;
    }
    cell_w = (avail - gap * (cols - 1)) / cols;
    if (cell_w < 3) cell_w = 3;
    /* Grid and wrapped flex flow rows; a single-row flex shares one row. */
    wrap_rows = grid || col_flex || node->flex_wrap || (int)cols >= n;
    if (!grid && !col_flex && !node->flex_wrap) wrap_rows = true;
    (void)wrap_rows;
    while (i < n && !c->done) {
        int row_items = n - i;
        int row_width;
        int row_left;
        int max_next = c->row;

        if (grid || col_flex || node->flex_wrap) {
            if (row_items > cols) row_items = cols;
        }
        row_width = row_items * cell_w + gap * (row_items - 1);
        row_left = c->indent + 1;
        if (row_items < cols && grid) {
            /* CSS default grid packs tracks from the start; justify moves the
             * partial last row only when explicitly requested. */
        }
        if (node->justify == 1) row_left += (avail - row_width) / 2;
        else if (node->justify == 2 || node->justify == 3) row_left += avail - row_width;
        if (row_left < c->indent + 1) row_left = c->indent + 1;
        for (int j = 0; j < row_items; j++) {
            dom_node_t *ch = kids[i + j];
            int left = row_left + j * (cell_w + gap);
            int next;

            if (left + cell_w - 1 > c->cols) {
                left = c->cols - cell_w + 1;
                if (left < c->indent + 1) left = c->indent + 1;
            }
            next = render_child_in_box(c, ch, st, left, cell_w, c->row);
            if (next > max_next) max_next = next;
        }
        i += row_items;
        if (i < n) {
            c->row = max_next + gap;
        } else {
            c->row = max_next;
        }
        if (c->row > c->ops->rows) c->done = true;
    }
    c->col = c->indent + 1;
    c->row_has_content = false;
    c->blank_run = 0;
    return true;
}

static void render_border_chars(render_ctx_t *c, int row, int left, int width,
                                bool top, bool double_line, uint8_t fg,
                                uint8_t bg)
{
    if (!dom_ui_available(c) || width < 2) return;
    for (int x = 0; x < width; x++) {
        const char *glyph;
        bool corner = (x == 0 || x == width - 1);
        if (!corner) {
            if (top) glyph = double_line ? SH_BOX_H2 : SH_BOX_H;
            else glyph = double_line ? SH_BOX_H2 : SH_BOX_H;
        } else if (top) {
            if (double_line) glyph = (x == 0) ? SH_BOX_TL2 : SH_BOX_TR2;
            else glyph = (x == 0) ? SH_BOX_TL : SH_BOX_TR;
        } else {
            if (double_line) glyph = (x == 0) ? SH_BOX_BL2 : SH_BOX_BR2;
            else glyph = (x == 0) ? SH_BOX_BL : SH_BOX_BR;
        }
        c->ops->put_cell(c->ops->ctx, left + x, row, glyph, fg, bg, 0);
    }
    c->row_has_content = true;
}

static void render_border_sides(render_ctx_t *c, int top, int bottom, int left,
                                int width, bool double_line, uint8_t fg,
                                uint8_t bg)
{
    if (!dom_ui_available(c) || width < 2) return;
    for (int row = top + 1; row < bottom; row++) {
        c->ops->put_cell(c->ops->ctx, left, row,
                         double_line ? SH_BOX_V2 : SH_BOX_V, fg, bg, 0);
        c->ops->put_cell(c->ops->ctx, left + width - 1, row,
                         double_line ? SH_BOX_V2 : SH_BOX_V, fg, bg, 0);
    }
}

static void render_block(render_ctx_t *c, dom_node_t *node, style_t st, int indent)
{
    if (node == NULL || c->done) return;
    if (render_skip_node(node)) return;
    st = style_merge(node, &st);

    if (node->tag[0] == 'h' && node->tag[1] >= '1' && node->tag[1] <= '6' &&
        node->tag[2] == '\0') {
        static const uint8_t head_color[6] = {15, 14, 11, 13, 12, 10};
        int level = node->tag[1] - '1';
        int len;
        int start = 1;

        st.bold = true;
        if (st.fg == 16) st.fg = head_color[level];
        if (st.font_scale < 2) st.font_scale = 2;
        len = (int)node_plain_text_len(node);
        newline(c);
        if (st.align == 1) {
            start = 1 + (c->cols - len) / 2;
            if (start < 1) start = 1;
            c->col = start;
        }
        render_children(c, node, st, indent);
        newline(c);
        if (level == 0 && len > 0) {
            /* An ASCII rule under the title gives the h1 a visual hierarchy
             * the fixed-size TUI font cannot express by point size. */
            c->col = start;
            for (int i = 0; i < len && !c->done; i++) {
                emit_text(c, "=", &st);
            }
            newline(c);
        }
        return;
    }
    if (strcmp(node->tag, "p") == 0 || strcmp(node->tag, "div") == 0 ||
        strcmp(node->tag, "section") == 0 || strcmp(node->tag, "article") == 0 ||
        strcmp(node->tag, "header") == 0 || strcmp(node->tag, "footer") == 0 ||
        strcmp(node->tag, "main") == 0 || strcmp(node->tag, "nav") == 0 ||
        strcmp(node->tag, "aside") == 0 || strcmp(node->tag, "form") == 0 ||
        strcmp(node->tag, "details") == 0 || strcmp(node->tag, "summary") == 0 ||
        strcmp(node->tag, "dialog") == 0 || strcmp(node->tag, "caption") == 0 ||
        strcmp(node->tag, "legend") == 0 || strcmp(node->tag, "figure") == 0 ||
        strcmp(node->tag, "figcaption") == 0 || strcmp(node->tag, "fieldset") == 0 ||
        strcmp(node->tag, "address") == 0 || strcmp(node->tag, "dl") == 0) {
        bool tui_cells = dom_ui_available(c);
        int saved_indent = c->indent;
        int saved_cols = c->cols;
        int saved_box_left = c->box_left;
        int saved_box_width = c->box_width;
        int avail = c->cols - indent;
        int box_w = avail;
        int box_left = indent + 1;
        int pad_l = node->padding_left;
        int pad_r = node->padding_right;
        bool bordered = st.border && tui_cells && (node->border_style != 0);
        int inner_left;
        int inner_w;
        int box_top;

        if (avail < 4) avail = 4;
        if (node->width > 0) box_w = node->width;
        else if (node->width_pct > 0) box_w = avail * node->width_pct / 100;
        if (box_w > avail) box_w = avail;
        if (box_w < 2) box_w = 2;
        if ((node->width > 0 || node->width_pct > 0) && tui_cells) {
            if (st.align == 1) box_left += (avail - box_w) / 2;
            else if (st.align == 2) box_left += avail - box_w;
            if (box_left < indent + 1) box_left = indent + 1;
        }
        if (bordered && box_w < 3) bordered = false;
        if (bordered) { pad_l += 1; pad_r += 1; }
        if (pad_l < 0) pad_l = 0;
        if (pad_r < 0) pad_r = 0;
        if (pad_l + pad_r + 1 > box_w) {
            pad_l = bordered ? 1 : 0;
            pad_r = bordered ? 1 : 0;
        }
        inner_left = box_left + pad_l;
        inner_w = box_w - pad_l - pad_r;
        if (inner_w < 1) inner_w = 1;
        c->indent = inner_left - 1;
        c->cols = inner_left + inner_w - 1;
        c->box_left = box_left;
        c->box_width = box_w;
        /* A grid/flex container with block content uses the 2D box flow;
         * inline-only legacy grids keep render_grid for byte-stable pages. */
        bool use_flow = tui_cells && node_wants_box_flow(node) &&
                        (node->display == DOM_DISPLAY_GRID || node->display == DOM_DISPLAY_FLEX);
        if (!use_flow && (node->display == DOM_DISPLAY_GRID || node->display == DOM_DISPLAY_FLEX)) {
            int columns = node->grid_columns > 0 ? node->grid_columns : 2;
            int max_columns = c->cols / 8;

            if (max_columns < 1) max_columns = 1;
            if (columns > max_columns) columns = max_columns;
            render_grid(c, node, st, indent, columns,
                        node->display == DOM_DISPLAY_FLEX);
            return;
        }
        newline(c);
        box_top = c->row;
        if (bordered) {
            uint8_t bfg = st.border_fg != 16 ? st.border_fg : st.fg;
            uint8_t bbg = st.bg;
            render_border_chars(c, box_top, box_left, box_w, true,
                                st.border_style == 2, bfg, bbg);
            c->row++;
            if (c->row > c->ops->rows) c->done = true;
            c->col = inner_left;
            c->row_has_content = false;
        }
        for (int pad = 0; pad < node->padding_top && !c->done; pad++) {
            newline(c);
        }
        {
            int bg_row = bordered ? box_top : c->row;

            if (use_flow) {
                int columns = node->display == DOM_DISPLAY_GRID
                                  ? (node->grid_columns > 0 ? node->grid_columns : 2) : 0;
                if (node->display == DOM_DISPLAY_GRID && columns > c->cols / 4) {
                    columns = c->cols / 4;
                    if (columns < 1) columns = 1;
                }
                if (!render_box_flow_layout(c, node, st, columns)) {
                    render_children(c, node, st, inner_left - 1);
                }
            } else {
                if (st.align == 1) {
                    int len = (int)node_plain_text_len(node);
                    int start = inner_left + (inner_w - len) / 2;

                    if (start < inner_left) start = inner_left;
                    c->col = start;
                }
                render_children(c, node, st, inner_left - 1);
            }
            for (int pad = 0; pad < node->padding_bottom && !c->done; pad++) {
                newline(c);
            }
            if (bordered) {
                if (c->row == box_top || c->col > inner_left) {
                    newline(c);
                }
                int box_bottom = c->row;
                {
                    uint8_t bfg = st.border_fg != 16 ? st.border_fg : st.fg;
                    uint8_t bbg = st.bg;
                    render_border_chars(c, box_bottom, box_left, box_w, false,
                                        st.border_style == 2, bfg, bbg);
                    render_border_sides(c, box_top, box_bottom, box_left, box_w,
                                        st.border_style == 2, bfg, bbg);
                }
                render_box_paint(c, node, &st, box_top, box_bottom);
                c->row++;
                if (c->row > c->ops->rows) c->done = true;
                c->col = saved_indent + 1;
            } else {
                /* One box-paint path for solid colours, gradients, box-shadow
                 * opacity composition and the border-radius corner subset. */
                render_box_paint(c, node, &st, bg_row, c->row);
                newline(c);
            }
        }
        c->indent = saved_indent;
        c->cols = saved_cols;
        c->box_left = saved_box_left;
        c->box_width = saved_box_width;
        if (!c->done) {
            c->col = saved_indent + 1;
            c->row_has_content = false;
            c->blank_run = 0;
        }
        return;
    }
    if (strcmp(node->tag, "ul") == 0 || strcmp(node->tag, "ol") == 0) {
        newline(c);
        render_list(c, node, st, indent + 2,
                    strcmp(node->tag, "ol") == 0, c->list_depth);
        newline(c);
        return;
    }
    if (strcmp(node->tag, "textarea") == 0) {
        render_textarea(c, node, st, indent);
        return;
    }
    if (strcmp(node->tag, "table") == 0) {
        newline(c);
        render_table(c, node, st, indent);
        newline(c);
        return;
    }
    if (strcmp(node->tag, "pre") == 0) {
        newline(c);
        render_pre(c, node, st, indent);
        return;
    }
    if (strcmp(node->tag, "blockquote") == 0) {
        style_t quote = st;
        int saved = c->indent;
        newline(c);
        c->indent = indent + 2;
        c->col = c->indent + 1;
        quote.fg = 8;
        emit_text(c, "| ", &quote);
        render_children(c, node, quote, indent + 2);
        newline(c);
        c->indent = saved;
        return;
    }
    if (strcmp(node->tag, "hr") == 0) {
        newline(c);
        for (int x = 1; x < c->cols && !c->done; x++) {
            emit_text(c, "-", &st);
        }
        newline(c);
        return;
    }
    if (strcmp(node->tag, "br") == 0) {
        newline(c);
        return;
    }
    if (strcmp(node->tag, "canvas") == 0) {
        render_canvas(c, node, &st);
        newline(c);
        return;
    }
    if (strcmp(node->tag, "img") == 0) {
        render_image(c, node, &st);
        newline(c);
        return;
    }
    if (strcmp(node->tag, "li") == 0 || strcmp(node->tag, "tr") == 0 ||
        strcmp(node->tag, "td") == 0 || strcmp(node->tag, "th") == 0) {
        render_children(c, node, st, indent);
        return;
    }
    /* Unknown block: render its children as a block. */
    newline(c);
    render_children(c, node, st, indent);
    newline(c);
}

/** Find the first <main> element (reader focus). Mobile Wikipedia wraps the
 *  article in <main id="content"> and puts its navigation chrome before it;
 *  on an 80x25 page that chrome otherwise fills the whole viewport and the
 *  article is never reached. A page without <main> renders its body. */
static dom_node_t *dom_find_main(dom_node_t *node, int depth)
{
    if (node == NULL || depth > 64) {
        return NULL;
    }
    if (node->type == DOM_NODE_ELEMENT && strcmp(node->tag, "main") == 0) {
        return node;
    }
    for (dom_node_t *ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
        dom_node_t *found = dom_find_main(ch, depth + 1);

        if (found != NULL) {
            return found;
        }
    }
    return NULL;
}

/** True when @p node is a recognised primary-content container inside
 *  <main>. MediaWiki wraps the article in #mw-content-text / .mw-parser-output,
 *  while most CMS themes use <article>, .entry-content, .post-content or
 *  .article-body. Focusing on that container keeps the page toolbar, language
 *  dropdowns and sidebar menus out of the small DOS viewport (v1.7.3 live
 *  Wikipedia showed only the Vector chrome on the first screen). */
static bool dom_is_reader_content(const dom_node_t *node)
{
    if (node == NULL || node->type != DOM_NODE_ELEMENT) {
        return false;
    }
    if (strcmp(node->tag, "article") == 0 ||
        strcmp(node->id, "mw-content-text") == 0) {
        return true;
    }
    return dom_node_has_class(node, "mw-parser-output") ||
           dom_node_has_class(node, "entry-content") ||
           dom_node_has_class(node, "post-content") ||
           dom_node_has_class(node, "article-body") ||
           dom_node_has_class(node, "markdown-body");
}

static dom_node_t *dom_find_reader_content(dom_node_t *node, int depth)
{
    if (node == NULL || depth > 64) {
        return NULL;
    }
    if (node->type == DOM_NODE_ELEMENT && dom_is_reader_content(node)) {
        return node;
    }
    for (dom_node_t *ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
        dom_node_t *found = dom_find_reader_content(ch, depth + 1);

        if (found != NULL) {
            return found;
        }
    }
    return NULL;
}

static dom_node_t *dom_find_h1(dom_node_t *node, int depth)
{
    if (node == NULL || depth > 64) {
        return NULL;
    }
    if (node->type == DOM_NODE_ELEMENT && strcmp(node->tag, "h1") == 0) {
        return node;
    }
    for (dom_node_t *ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
        dom_node_t *found = dom_find_h1(ch, depth + 1);

        if (found != NULL) {
            return found;
        }
    }
    return NULL;
}

static bool dom_node_contains(const dom_node_t *root, const dom_node_t *node)
{
    for (const dom_node_t *p = node; p != NULL; p = p->parent) {
        if (p == root) {
            return true;
        }
    }
    return false;
}

void dom_render_tree(dom_tree_t *tree, const dom_render_ops_t *ops)
{
    render_ctx_t ctx;
    style_t st;
    dom_node_t *root;

    if (tree == NULL || ops == NULL || tree->body == NULL) return;
    memset(&ctx, 0, sizeof(ctx));
    memset(&st, 0, sizeof(st));
    st.fg = 16;
    st.bg = 16;
    st.fg_alpha = 255;
    st.bg_alpha = 255;
    st.opacity = 255;
    st.font_scale = 1;
    ctx.ops = ops;
    ctx.row = 1;
    ctx.col = 1;
    ctx.indent = 0;
    ctx.cols = ops->cols;
    ctx.box_left = 1;
    ctx.box_width = ops->cols;
    ctx.depth = 0;
    ctx.list_depth = 0;
    ctx.done = false;
    root = tree->body;
    {
        dom_node_t *main_node = dom_find_main(tree->body, 0);

        if (main_node != NULL && main_node->first_child != NULL) {
            root = main_node;
            {
                dom_node_t *content = dom_find_reader_content(main_node, 0);

                if (content != NULL && content != main_node &&
                    content->first_child != NULL) {
                    dom_node_t *heading = dom_find_h1(main_node, 0);

                    root = content;
                    if (heading != NULL && !dom_node_contains(content, heading)) {
                        /* The article title sits in the page header outside the
                         * body container; keep it as the lead H1. */
                        ctx.reader_heading = heading;
                    }
                }
            }
        }
    }
    /* Warm image caches FLAT, before the recursive layout walk. Wikipedia's
     * infobox and figure images sit 10+ levels deep in tables; the old renderer
     * either skipped them (depth cap) or ran a TLS fetch on the command worker's
     * 28 KB stack right there. The browser's pre-pass resolves and decodes them
     * in a bounded loop, so render_image below only takes cache hits. */
    if (ops->prefetch_images != NULL) {
        ops->prefetch_images(ops->ctx, tree);
    }
    /* Paint the page background from the body's CSS background-color. The
     * cells the layout writes later keep their own colors. */
    if (ops->tui && ops->put_cell != NULL && tree->body->bg != 16) {
        for (int r = 1; r <= ops->rows; r++) {
            for (int c = 1; c <= ops->cols; c++) {
                ops->put_cell(ops->ctx, c, r, " ", 16, tree->body->bg, 0);
            }
        }
    }
    /* CSS background-image on the page (body/main): tile the image's colours
     * behind the content. Text cells keep their own background, so the image
     * reads as the page backdrop around the text rather than fighting it. */
    if (ops->fill_bg != NULL && ops->load_background != NULL) {
        const char *bg_src = tree->body->bg_src[0] != '\0'
                                 ? tree->body->bg_src
                                 : root->bg_src;

        if (bg_src[0] != '\0') {
            dom_image_t bg;

            memset(&bg, 0, sizeof(bg));
            if (ops->load_background(ops->ctx, bg_src, &bg) &&
                bg.pixels != NULL && bg.width > 0 && bg.height > 0) {
                /* Tile the image as coalesced rectangles. One rectangle per
                 * cell exhausted the backdrop pool after a few rows (and was
                 * needlessly slow), so equal runs are merged horizontally AND
                 * vertically: a solid CSS background becomes ONE rectangle
                 * covering the whole page, a striped one a rectangle per band.
                 * Detailed photographic backgrounds stop at the documented
                 * pool cap instead of covering the page with thousands of
                 * objects. */
                uint8_t page_alpha = (uint8_t)(((uint32_t)tree->body->opacity *
                    (tree->body->bg_alpha > 0 ? tree->body->bg_alpha : 255)) / 255u);
                size_t slots = (size_t)ops->cols + 1u;
                bg_run_t *runs =
                    p4heap_alloc_psram(slots * sizeof(bg_run_t) * 2u);
                bg_run_t *cur = runs;
                bg_run_t *prev = (runs != NULL) ? runs + slots : NULL;
                int prev_n = 0;

                /* PSRAM, not the stack: a render frame lives on the caller's
                 * task and two 80-run tables overflowed the unit-test task. */
                for (int r = 0; runs != NULL && r < ops->rows; r++) {
                    int cur_n = 0;

                    for (int c = 0; c < ops->cols; ) {
                        uint8_t packed = dom_image_cell_tiled(&bg, c, r);
                        /* A backdrop rectangle must keep the decoded DOS hue.
                         * The low nibble is the inline glyph ramp's luminance;
                         * re-quantising a ramp-attenuated blend (as RC2 did)
                         * turned a solid #ff5555 tile into DOS grey 8, because
                         * nearest-CGA prefers grey to a dark red. The ramp
                         * shades glyphs, not the page backdrop: only explicit
                         * CSS opacity attenuates the fill. */
                        uint8_t color = (uint8_t)(packed >> 4);
                        int start = c;

                        while (c < ops->cols &&
                               (uint8_t)(dom_image_cell_tiled(&bg, c, r) >> 4) == color) {
                            c++;
                        }
                        cur[cur_n].start = start;
                        cur[cur_n].len = c - start;
                        cur[cur_n].y0 = r;
                        cur[cur_n].color = color;
                        cur[cur_n].alpha = color != 16 ? page_alpha : 0;
                        cur_n++;
                    }
                    /* Close the runs that did not continue into this row. */
                    for (int i = 0; i < prev_n; i++) {
                        bool same = i < cur_n &&
                                    cur[i].start == prev[i].start &&
                                    cur[i].len == prev[i].len &&
                                    cur[i].color == prev[i].color &&
                                    cur[i].alpha == prev[i].alpha;

                        if (same) {
                            cur[i].y0 = prev[i].y0;
                            continue;
                        }
                        if (prev[i].alpha > 0) {
                            ops->fill_bg(ops->ctx, prev[i].start + 1,
                                         prev[i].y0 + 1, prev[i].len,
                                         r - prev[i].y0, prev[i].color,
                                         prev[i].alpha);
                        }
                    }
                    memcpy(prev, cur, (size_t)cur_n * sizeof(cur[0]));
                    prev_n = cur_n;
                }
                for (int i = 0; i < prev_n; i++) {
                    if (prev[i].alpha > 0) {
                        ops->fill_bg(ops->ctx, prev[i].start + 1,
                                     prev[i].y0 + 1, prev[i].len,
                                     ops->rows - prev[i].y0, prev[i].color,
                                     prev[i].alpha);
                    }
                }
                dom_report_image(&ctx, "background", bg_src,
                                 runs == NULL ? DOM_IMAGE_MISSING
                                 : DOM_IMAGE_OK,
                                 &bg, bg.width, bg.height, NULL);
                p4heap_free(runs);
                free(bg.pixels);
            } else {
                dom_report_image(&ctx, "background", bg_src, DOM_IMAGE_MISSING,
                                 &bg, 0, 0, NULL);
            }
        }
    }
    if (ctx.reader_heading != NULL) {
        render_block(&ctx, ctx.reader_heading, st, 0);
    }
    render_children(&ctx, root, st, 0);
    /* Paint the body background after the content so blank cells (including
     * the gaps inside paragraphs) carry the colour, not only the margins.
     * fill_bg never overwrites a glyph, so the text stays intact. */
    if (ops->fill_bg != NULL && tree->body->bg != 16 &&
        tree->body->bg_alpha > 0 && tree->body->opacity > 0) {
        uint8_t alpha = tree->body->bg_alpha;

        ops->fill_bg(ops->ctx, 1, 1, ops->cols, ops->rows, tree->body->bg,
                     (uint8_t)(((uint32_t)alpha * tree->body->opacity) / 255u));
    }
    if (ctx.blank_collapsed != 0) {
        render_stats_t delta = {0};

        delta.blank_rows_collapsed = ctx.blank_collapsed;
        render_stats_add(&delta);
    }
}
