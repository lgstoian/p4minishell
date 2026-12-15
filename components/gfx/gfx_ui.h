/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file gfx_ui.h
 * @module gfx
 * @layer leaf
 * @domain ui
 * @provides shared cell-surface GUI primitives (panels, buttons, fields,
 *           checks, switches, sliders, progress, tabs, badges)
 * @status stable
 * @test test/main/test_gfx.c
 * @hard-rule ai-context.md#module-layering-rules
 * @brief One cell-grid widget painter for the browser DOM sink and TUI apps.
 *
 * The browser, the HTML reader and the batch `draw`/`ui` verbs all paint the
 * same logical cell grid. Putting the small widget vocabulary here keeps one
 * set of shapes, alignment rules and focus/disabled conventions instead of a
 * browser copy and an app copy. The painter is header-only, pure, bounded and
 * LVGL-free: callers supply the `put_cell` sink (plus an optional `fill_bg`
 * rectangle sink for surfaces that can show cell backgrounds).
 */
#ifndef P4MINISHELL_GFX_UI_H
#define P4MINISHELL_GFX_UI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ansi.h"
#include "ansi_palette.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int x, y, w, h;   /* 1-based inclusive cell rectangle. */
} gfx_ui_rect_t;

typedef void (*gfx_ui_put_cell_fn)(void *ctx, int col, int row,
                                   const char *utf8, uint8_t fg, uint8_t bg,
                                   uint8_t attr);
typedef void (*gfx_ui_fill_bg_fn)(void *ctx, int col, int row, int w, int h,
                                  uint8_t bg, uint8_t alpha);

typedef struct {
    void *ctx;
    gfx_ui_put_cell_fn put_cell;
    gfx_ui_fill_bg_fn fill_bg;   /* optional rectangle background sink */
    gfx_ui_rect_t clip;          /* 1-based inclusive canvas clip */
} gfx_ui_canvas_t;

static inline gfx_ui_rect_t gfx_ui_rect(int x, int y, int w, int h)
{
    gfx_ui_rect_t r;

    r.x = x;
    r.y = y;
    r.w = w > 0 ? w : 0;
    r.h = h > 0 ? h : 0;
    return r;
}

static inline void gfx_ui_canvas_init(gfx_ui_canvas_t *cv, void *ctx,
                                      gfx_ui_put_cell_fn put_cell,
                                      gfx_ui_fill_bg_fn fill_bg,
                                      gfx_ui_rect_t clip)
{
    if (cv == NULL) return;
    cv->ctx = ctx;
    cv->put_cell = put_cell;
    cv->fill_bg = fill_bg;
    cv->clip = clip;
}

static inline bool gfx_ui_in_clip(const gfx_ui_canvas_t *cv, int col, int row)
{
    if (cv == NULL || cv->put_cell == NULL) return false;
    if (cv->clip.w <= 0 || cv->clip.h <= 0) return true;
    return col >= cv->clip.x && col < cv->clip.x + cv->clip.w &&
           row >= cv->clip.y && row < cv->clip.y + cv->clip.h;
}

static inline void gfx_ui_put(gfx_ui_canvas_t *cv, int col, int row,
                              const char *utf8, uint8_t fg, uint8_t bg,
                              uint8_t attr)
{
    if (!gfx_ui_in_clip(cv, col, row)) return;
    cv->put_cell(cv->ctx, col, row, utf8 != NULL ? utf8 : " ", fg, bg, attr);
}

static inline void gfx_ui_bg(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                             uint8_t bg, uint8_t alpha)
{
    if (cv == NULL || cv->fill_bg == NULL || bg == 16 || alpha == 0 ||
        r.w <= 0 || r.h <= 0) {
        return;
    }
    cv->fill_bg(cv->ctx, r.x, r.y, r.w, r.h, bg, alpha);
}

static inline int gfx_ui_utf8_len(unsigned char c)
{
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

/** Number of cells a UTF-8 string occupies (each codepoint is one cell). */
static inline int gfx_ui_text_cells(const char *text)
{
    int cells = 0;

    if (text == NULL) return 0;
    for (const unsigned char *p = (const unsigned char *)text; *p != 0; ) {
        int n = gfx_ui_utf8_len(*p);

        if (n < 1) n = 1;
        p += n;
        cells++;
    }
    return cells;
}

/** Fill a rectangle with one glyph/color pair. */
static inline void gfx_ui_fill(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                               const char *glyph, uint8_t fg, uint8_t bg)
{
    const char *ch = (glyph != NULL && glyph[0] != '\0') ? glyph : " ";

    for (int row = r.y; row < r.y + r.h; row++) {
        for (int col = r.x; col < r.x + r.w; col++) {
            gfx_ui_put(cv, col, row, ch, fg, bg, 0);
        }
    }
}

/** Draw bounded UTF-8 text aligned inside a rectangle. 0=left,1=center,2=right. */
static inline void gfx_ui_text(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                               const char *text, uint8_t fg, uint8_t bg,
                               int align, uint8_t attr)
{
    int cells;
    int start;
    int col;
    int width = r.w;

    if (text == NULL || width <= 0 || r.h <= 0) return;
    cells = gfx_ui_text_cells(text);
    if (align == 1) start = r.x + (width - cells) / 2;
    else if (align == 2) start = r.x + width - cells;
    else start = r.x;
    if (start < r.x) start = r.x;
    col = start;
    {
        const unsigned char *p = (const unsigned char *)text;

        while (*p != 0 && col < r.x + width) {
            int n = gfx_ui_utf8_len(*p);
            char tmp[5];

            if (n > 4) n = 4;
            for (int i = 0; i < n && p[i] != 0; i++) tmp[i] = (char)p[i];
            tmp[n] = '\0';
            gfx_ui_put(cv, col, r.y, tmp, fg, bg, attr);
            col++;
            p += n;
        }
    }
}

/** Box style: 0 single, 1 double, 2 rounded. */
static inline void gfx_ui_box(gfx_ui_canvas_t *cv, gfx_ui_rect_t r, int style,
                              uint8_t fg, uint8_t bg, const char *title)
{
    const char *tl = SH_BOX_TL, *tr = SH_BOX_TR;
    const char *bl = SH_BOX_BL, *br = SH_BOX_BR;
    const char *hch = SH_BOX_H, *vch = SH_BOX_V;

    if (style == 1) {
        tl = SH_BOX_TL2; tr = SH_BOX_TR2; bl = SH_BOX_BL2; br = SH_BOX_BR2;
        hch = SH_BOX_H2; vch = SH_BOX_V2;
    } else if (style == 2) {
        tl = SH_BOX_TLR; tr = SH_BOX_TRR; bl = SH_BOX_BLR; br = SH_BOX_BRR;
    }
    if (r.w <= 0 || r.h <= 0) return;
    gfx_ui_bg(cv, r, bg, 255);
    for (int row = r.y; row < r.y + r.h; row++) {
        for (int col = r.x; col < r.x + r.w; col++) {
            gfx_ui_put(cv, col, row, " ", fg, bg, 0);
        }
    }
    if (r.w < 2 || r.h < 2) {
        gfx_ui_text(cv, r, title, fg, bg, 0, 0);
        return;
    }
    for (int col = r.x; col < r.x + r.w; col++) {
        const char *tc = (col == r.x) ? tl : (col == r.x + r.w - 1 ? tr : hch);
        const char *bc = (col == r.x) ? bl : (col == r.x + r.w - 1 ? br : hch);

        gfx_ui_put(cv, col, r.y, tc, fg, bg, 0);
        gfx_ui_put(cv, col, r.y + r.h - 1, bc, fg, bg, 0);
    }
    for (int row = r.y + 1; row < r.y + r.h - 1; row++) {
        gfx_ui_put(cv, r.x, row, vch, fg, bg, 0);
        gfx_ui_put(cv, r.x + r.w - 1, row, vch, fg, bg, 0);
    }
    if (title != NULL && title[0] != '\0' && r.w > 4) {
        gfx_ui_rect_t tr_r = gfx_ui_rect(r.x + 1, r.y, r.w - 2, 1);

        gfx_ui_text(cv, tr_r, title, fg, bg, 1, 0);
    }
}

/** Compact one-line button (`[ label ]`) or a boxed button when h >= 3. */
static inline void gfx_ui_button(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                                 const char *label, uint8_t fg, uint8_t bg,
                                 bool focused, bool disabled)
{
    const char *txt = (label != NULL) ? label : "";

    if (disabled) fg = 8;
    else if (focused) fg = (fg < 8) ? (uint8_t)(fg + 8) : 15;
    if (r.h >= 3 && r.w >= 4) {
        gfx_ui_box(cv, r, focused ? 1 : 0, fg, bg, NULL);
        gfx_ui_rect_t inner = gfx_ui_rect(r.x + 1, r.y + r.h / 2, r.w - 2, 1);

        gfx_ui_text(cv, inner, txt, fg, bg, 1, focused ? 1 : 0);
        return;
    }
    if (r.w <= 0) return;
    gfx_ui_bg(cv, r, bg, 255);
    for (int col = r.x; col < r.x + r.w; col++) {
        gfx_ui_put(cv, col, r.y, " ", fg, bg, 0);
    }
    if (r.w >= 2) {
        gfx_ui_put(cv, r.x, r.y, "[", fg, bg, 0);
        gfx_ui_put(cv, r.x + r.w - 1, r.y, "]", fg, bg, 0);
    }
    gfx_ui_rect_t inner = gfx_ui_rect(r.x + 1, r.y, r.w > 2 ? r.w - 2 : 1, 1);

    gfx_ui_text(cv, inner, txt, fg, bg, 1, focused ? 1 : 0);
}

/** Text field/input box with placeholder + optional focus cursor. */
static inline void gfx_ui_field(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                                const char *value, const char *placeholder,
                                bool focused, bool disabled, uint8_t fg,
                                uint8_t bg)
{
    const char *txt = (value != NULL) ? value : "";
    bool has_value = txt[0] != '\0';
    uint8_t tfg = disabled ? 8 : fg;

    if (!has_value && placeholder != NULL && placeholder[0] != '\0') {
        txt = placeholder;
        tfg = disabled ? 8 : 8;
    }
    if (focused && !disabled) tfg = (tfg < 8) ? (uint8_t)(tfg + 8) : 15;
    if (r.h >= 3 && r.w >= 4) {
        gfx_ui_box(cv, r, focused ? 1 : 0, tfg, bg, NULL);
        gfx_ui_rect_t inner = gfx_ui_rect(r.x + 2, r.y + 1, r.w - 4, 1);

        gfx_ui_text(cv, inner, txt, tfg, bg, 0, 0);
        if (focused && gfx_ui_text_cells(txt) < inner.w) {
            gfx_ui_put(cv, r.x + 2 + gfx_ui_text_cells(txt), r.y + 1, "_",
                       tfg, bg, 0);
        }
        return;
    }
    if (r.w <= 0) return;
    gfx_ui_bg(cv, r, bg, 255);
    for (int col = r.x; col < r.x + r.w; col++) {
        gfx_ui_put(cv, col, r.y, " ", tfg, bg, 0);
    }
    if (r.w >= 2) {
        gfx_ui_put(cv, r.x, r.y, "[", tfg, bg, 0);
        gfx_ui_put(cv, r.x + r.w - 1, r.y, "]", tfg, bg, 0);
    }
    gfx_ui_rect_t inner = gfx_ui_rect(r.x + 1, r.y, r.w > 2 ? r.w - 2 : 1, 1);

    if (focused && !disabled && gfx_ui_text_cells(txt) < inner.w) {
        /* Keep a visible tail cursor inside the field. */
        char buf[128];
        size_t n = strlen(txt);

        if (n + 2 > sizeof(buf)) n = sizeof(buf) - 2;
        memcpy(buf, txt, n);
        buf[n] = '_';
        buf[n + 1] = '\0';
        gfx_ui_text(cv, inner, buf, tfg, bg, 0, 0);
    } else {
        gfx_ui_text(cv, inner, txt, tfg, bg, 0, 0);
    }
}

static inline void gfx_ui_check(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                                const char *label, bool checked, bool focused,
                                bool disabled, uint8_t fg, uint8_t bg)
{
    uint8_t c = disabled ? 8 : (focused ? 15 : fg);
    gfx_ui_rect_t box = gfx_ui_rect(r.x, r.y, 3, 1);

    if (r.w <= 0) return;
    gfx_ui_text(cv, box, checked ? "[x]" : "[ ]", c, bg, 0, focused ? 1 : 0);
    if (r.w > 4) {
        gfx_ui_rect_t lr = gfx_ui_rect(r.x + 4, r.y, r.w - 4, 1);
        gfx_ui_text(cv, lr, label, c, bg, 0, focused ? 1 : 0);
    }
}

static inline void gfx_ui_radio(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                                const char *label, bool selected, bool focused,
                                bool disabled, uint8_t fg, uint8_t bg)
{
    uint8_t c = disabled ? 8 : (focused ? 15 : fg);
    gfx_ui_rect_t box = gfx_ui_rect(r.x, r.y, 3, 1);

    if (r.w <= 0) return;
    gfx_ui_text(cv, box, selected ? "(*)": "( )", c, bg, 0, focused ? 1 : 0);
    if (r.w > 4) {
        gfx_ui_rect_t lr = gfx_ui_rect(r.x + 4, r.y, r.w - 4, 1);
        gfx_ui_text(cv, lr, label, c, bg, 0, focused ? 1 : 0);
    }
}

static inline void gfx_ui_switch(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                                 const char *label, bool on, bool focused,
                                 bool disabled, uint8_t fg, uint8_t bg)
{
    uint8_t c = disabled ? 8 : (focused ? 15 : fg);
    const char *state = on ? "[ ON  ]" : "[ OFF ]";
    int sw = 7;

    if (r.w <= 0) return;
    gfx_ui_text(cv, gfx_ui_rect(r.x, r.y, sw, 1), state, c, bg, 0,
                focused ? 1 : 0);
    if (label != NULL && r.w > sw) {
        gfx_ui_text(cv, gfx_ui_rect(r.x + sw + 1, r.y, r.w - sw - 1, 1),
                    label, c, bg, 0, focused ? 1 : 0);
    }
}

static inline void gfx_ui_slider(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                                 const char *label, int value, int min, int max,
                                 bool focused, bool disabled, uint8_t fg,
                                 uint8_t bg)
{
    char bar[128];
    int inner;
    int pos;
    int pct;
    int len;
    int label_w = 0;
    uint8_t c = disabled ? 8 : (focused ? 15 : fg);

    if (r.w <= 0) return;
    if (label != NULL && label[0] != '\0') {
        label_w = gfx_ui_text_cells(label) + 1;
        if (label_w > r.w - 4) label_w = 0;
        if (label_w > 0) {
            gfx_ui_text(cv, gfx_ui_rect(r.x, r.y, label_w - 1, 1), label,
                        c, bg, 0, 0);
        }
    }
    inner = r.w - label_w;
    if (inner < 3) return;
    if (inner > (int)sizeof(bar) - 3) inner = (int)sizeof(bar) - 3;
    if (max <= min) max = min + 1;
    if (value < min) value = min;
    if (value > max) value = max;
    pct = (value - min) * 100 / (max - min);
    pos = ((inner - 2) * pct + 50) / 100;
    len = 0;
    bar[len++] = '[';
    for (int i = 0; i < inner - 2; i++) {
        bar[len++] = (i == pos) ? 'o' : (i < pos ? '=' : '-');
    }
    bar[len++] = ']';
    bar[len] = '\0';
    gfx_ui_text(cv, gfx_ui_rect(r.x + label_w, r.y, inner, 1), bar, c, bg,
                0, focused ? 1 : 0);
}

static inline void gfx_ui_progress(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                                   const char *label, int value, int min, int max,
                                   uint8_t fg, uint8_t bg)
{
    char bar[128];
    int inner;
    int filled;
    int len = 0;
    int pct;
    int label_w = 0;

    if (r.w <= 0) return;
    if (label != NULL && label[0] != '\0') {
        label_w = gfx_ui_text_cells(label) + 1;
        if (label_w > r.w - 4) label_w = 0;
        if (label_w > 0) {
            gfx_ui_text(cv, gfx_ui_rect(r.x, r.y, label_w - 1, 1), label,
                        fg, bg, 0, 0);
        }
    }
    inner = r.w - label_w;
    if (inner < 3) return;
    if (inner > (int)sizeof(bar) - 3) inner = (int)sizeof(bar) - 3;
    if (max <= min) max = min + 1;
    if (value < min) value = min;
    if (value > max) value = max;
    pct = (value - min) * 100 / (max - min);
    filled = ((inner - 2) * pct) / 100;
    bar[len++] = '[';
    for (int i = 0; i < inner - 2; i++) bar[len++] = (i < filled) ? '#' : '.';
    bar[len++] = ']';
    bar[len] = '\0';
    gfx_ui_text(cv, gfx_ui_rect(r.x + label_w, r.y, inner, 1), bar, fg, bg,
                0, 0);
}

static inline void gfx_ui_badge(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                                const char *text, uint8_t fg, uint8_t bg,
                                bool filled)
{
    if (r.w <= 0) return;
    if (filled) {
        gfx_ui_bg(cv, r, bg, 255);
        for (int col = r.x; col < r.x + r.w; col++) {
            gfx_ui_put(cv, col, r.y, " ", fg, bg, 1);
        }
        gfx_ui_text(cv, r, text, fg, bg, 1, 1);
    } else {
        gfx_ui_text(cv, r, text, fg, bg, 1, 1);
    }
}

/** Segmented tabs rendered in one row, e.g. labels="One|Two|Three". */
static inline void gfx_ui_tabs(gfx_ui_canvas_t *cv, gfx_ui_rect_t r,
                               const char *labels, int active, bool focused,
                               uint8_t fg, uint8_t bg)
{
    const char *p = labels != NULL ? labels : "";
    int index = 0;
    int col = r.x;

    if (r.w <= 0 || r.h <= 0) return;
    while (*p != '\0' && col < r.x + r.w) {
        const char *start = p;
        int len;
        int end;
        char item[64];

        while (*p != '\0' && *p != '|') p++;
        len = (int)(p - start);
        if (len > (int)sizeof(item) - 1) len = (int)sizeof(item) - 1;
        memcpy(item, start, (size_t)len);
        item[len] = '\0';
        end = col + gfx_ui_text_cells(item) + 2;
        if (end > r.x + r.w) break;
        if (index == active) {
            gfx_ui_text(cv, gfx_ui_rect(col, r.y, end - col, 1), "[", fg, bg,
                        0, 1);
            gfx_ui_text(cv, gfx_ui_rect(col + 1, r.y, end - col - 2, 1), item,
                        fg, bg, 1, 1);
            gfx_ui_text(cv, gfx_ui_rect(end - 1, r.y, 1, 1), "]", fg, bg, 0, 1);
        } else {
            gfx_ui_text(cv, gfx_ui_rect(col, r.y, end - col, 1), item,
                        focused ? fg : (uint8_t)8, bg, 1, 0);
        }
        col = end + 1;
        index++;
        if (*p == '|') p++;
    }
}

#endif /* P4MINISHELL_GFX_UI_H */
