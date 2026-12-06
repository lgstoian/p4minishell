/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file math_disp_render.c
 * @brief Natural Display rendering to ANSI (terminal) and LVGL (display).
 *
 * The ANSI path is pure and is the single renderer for text surfaces. The LVGL
 * path is hardware-coupled (it needs a real LVGL canvas); it refuses honestly
 * instead of drawing a fake glyph grid.
 */

#include "math_disp.h"
#include "p4minishell_config.h"
#include "esp_log.h"
#include <inttypes.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>

/* ========================================================================
 * ANSI escape sequences
 * ======================================================================== */

#define ANSI_RESET       "\x1b[0m"
#define ANSI_BOLD        "\x1b[1m"
#define ANSI_DIM         "\x1b[2m"
#define ANSI_UNDERLINE   "\x1b[4m"
#define ANSI_REVERSE     "\x1b[7m"
#define ANSI_FG_BLACK    "\x1b[30m"
#define ANSI_FG_RED      "\x1b[31m"
#define ANSI_FG_GREEN    "\x1b[32m"
#define ANSI_FG_YELLOW   "\x1b[33m"
#define ANSI_FG_BLUE     "\x1b[34m"
#define ANSI_FG_MAGENTA  "\x1b[35m"
#define ANSI_FG_CYAN     "\x1b[36m"
#define ANSI_FG_WHITE    "\x1b[37m"
#define ANSI_FG_BRIGHT_BLACK  "\x1b[90m"
#define ANSI_FG_BRIGHT_RED    "\x1b[91m"
#define ANSI_FG_BRIGHT_GREEN  "\x1b[92m"
#define ANSI_FG_BRIGHT_YELLOW "\x1b[93m"
#define ANSI_FG_BRIGHT_BLUE   "\x1b[94m"
#define ANSI_FG_BRIGHT_MAGENTA "\x1b[95m"
#define ANSI_FG_BRIGHT_CYAN   "\x1b[96m"
#define ANSI_FG_BRIGHT_WHITE  "\x1b[97m"

#define ANSI_BG_BLACK   "\x1b[40m"
#define ANSI_BG_RED     "\x1b[41m"
#define ANSI_BG_GREEN   "\x1b[42m"
#define ANSI_BG_YELLOW  "\x1b[43m"
#define ANSI_BG_BLUE    "\x1b[44m"
#define ANSI_BG_MAGENTA "\x1b[45m"
#define ANSI_BG_CYAN    "\x1b[46m"
#define ANSI_BG_WHITE   "\x1b[47m"

#define ANSI_CURSOR_HOME     "\x1b[H"
#define ANSI_CURSOR_UP(n)    "\x1b[" #n "A"
#define ANSI_CURSOR_DOWN(n)  "\x1b[" #n "B"
#define ANSI_CURSOR_RIGHT(n) "\x1b[" #n "C"
#define ANSI_CURSOR_LEFT(n)  "\x1b[" #n "D"
#define ANSI_CURSOR_POS(y,x) "\x1b[" #y ";" #x "H"

#define ANSI_SAVE_CURSOR   "\x1b[s"
#define ANSI_RESTORE_CURSOR "\x1b[u"
#define ANSI_CLEAR_LINE    "\x1b[2K"
#define ANSI_CLEAR_SCREEN  "\x1b[2J"

/* Unicode box-drawing characters for fractions/radicals */
#define CHAR_HLINE       "\xe2\x94\x80"  /* ─ */
#define CHAR_VLINE       "\xe2\x94\x82"  /* │ */
#define CHAR_UL_CORNER   "\xe2\x94\x8c"  /* ┌ */
#define CHAR_UR_CORNER   "\xe2\x94\x90"  /* ┐ */
#define CHAR_LL_CORNER   "\xe2\x94\x94"  /* └ */
#define CHAR_LR_CORNER   "\xe2\x94\x98"  /* ┘ */
#define CHAR_T_DOWN      "\xe2\x94\xac"  /* ┬ */
#define CHAR_T_UP        "\xe2\x94\xb4"  /* ┴ */
#define CHAR_T_RIGHT     "\xe2\x94\x9c"  /* ├ */
#define CHAR_T_LEFT      "\xe2\x94\xa4"  /* ┤ */
#define CHAR_CROSS       "\xe2\x94\xbc"  /* ┼ */
#define CHAR_SQRT_HOOK   "\xe2\x88\x9a"  /* √ */

/* Fallback ASCII for non-UTF8 terminals */
static const char *char_hline = CHAR_HLINE;
static const char *char_vline = CHAR_VLINE;
static const char *char_sqrt = CHAR_SQRT_HOOK;

/* ========================================================================
 * Render buffer
 * ======================================================================== */

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
} render_buf_t;

static void rb_init(render_buf_t *rb, char *out, size_t out_size)
{
    (void)out;
    (void)out_size;
    rb->buf = (char *)malloc(4096);
    rb->cap = rb->buf ? 4096 : 0;
    rb->len = 0;
    if (rb->buf) rb->buf[0] = '\0';
}

static void rb_free(render_buf_t *rb)
{
    free(rb->buf);
    rb->buf = NULL;
    rb->cap = 0;
}

static void rb_append(render_buf_t *rb, const char *s)
{
    size_t len;

    if (!rb->buf || rb->cap == 0 || !s) return;
    len = strlen(s);
    if (rb->len + len + 1 >= rb->cap) {
        size_t need = (rb->len + len + 1) * 2;
        char *grown = (char *)realloc(rb->buf, need);
        if (!grown) return;  /* keep the buffer valid, drop the tail */
        rb->buf = grown;
        rb->cap = need;
    }
    memcpy(rb->buf + rb->len, s, len);
    rb->len += len;
    rb->buf[rb->len] = '\0';
}

static void rb_appendf(render_buf_t *rb, const char *fmt, ...)
{
    char tmp[256];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (len > 0) rb_append(rb, tmp);
}

static void rb_flush(render_buf_t *rb, char *out, size_t out_size, size_t *out_len)
{
    if (!rb->buf || rb->len == 0 || !out || !out_len) return;
    if (*out_len + rb->len >= out_size) return;
    memcpy(out + *out_len, rb->buf, rb->len);
    *out_len += rb->len;
    rb->len = 0;
    rb->buf[0] = '\0';
}

static void rb_cursor_move(render_buf_t *rb, int row, int col)
{
    if (row < 0) row = 0;
    if (col < 0) col = 0;
    rb_appendf(rb, "\x1b[%d;%dH", row + 1, col + 1);
}

static void rb_hline(render_buf_t *rb, int row, int col, int width)
{
    rb_cursor_move(rb, row, col);
    for (int i = 0; i < width; i++) {
        rb_append(rb, char_hline);
    }
}

/* ========================================================================
 * Inline width / text helpers (ANSI cursor placement only)
 * ======================================================================== */

/** Function name for an inline function node; NULL when not a function. */
static const char *ansi_func_name(const math_disp_node_t *node)
{
    if (!node) return NULL;
    switch (node->type) {
        case MATH_DISP_NODE_SIN:   return "sin";
        case MATH_DISP_NODE_COS:   return "cos";
        case MATH_DISP_NODE_TAN:   return "tan";
        case MATH_DISP_NODE_ASIN:  return "asin";
        case MATH_DISP_NODE_ACOS:  return "acos";
        case MATH_DISP_NODE_ATAN:  return "atan";
        case MATH_DISP_NODE_LOG:   return "log";
        case MATH_DISP_NODE_LN:    return "ln";
        case MATH_DISP_NODE_EXP:   return "exp";
        case MATH_DISP_NODE_CBRT:  return "cbrt";
        case MATH_DISP_NODE_SUM:   return "sum";
        case MATH_DISP_NODE_PROD:  return "prod";
        case MATH_DISP_NODE_INTEGRAL:   return "int";
        case MATH_DISP_NODE_DERIVATIVE: return "d/dx";
        case MATH_DISP_NODE_LIMIT: return "lim";
        default: return NULL;
    }
}

/** Approximate displayed width, used only to place the next ANSI glyph.
 *  This is not a second layout engine: it reads the node's own layout when
 *  available and otherwise estimates from the literal text it will emit. */
static int ansi_inline_width(const math_disp_node_t *node)
{
    char buf[32];

    if (!node) return 0;
    if (node->layout.w > 0) return (int)node->layout.w;
    switch (node->type) {
        case MATH_DISP_NODE_NUMBER:
            if (node->value.type == MATH_DISP_VAL_INT64) {
                snprintf(buf, sizeof(buf), "%" PRId64, node->value.v.i64);
            } else if (node->value.type == MATH_DISP_VAL_DOUBLE) {
                snprintf(buf, sizeof(buf), "%.*g", 10, node->value.v.d);
            } else {
                buf[0] = '\0';
            }
            return (int)strlen(buf);
        case MATH_DISP_NODE_VARIABLE:
        case MATH_DISP_NODE_SYMBOL:
        case MATH_DISP_NODE_TEXT:
            return node->value.v.str ? (int)strlen(node->value.v.str) : 0;
        case MATH_DISP_NODE_NEGATE:
            return 1 + ansi_inline_width(node->children[0]);
        case MATH_DISP_NODE_ADD:
        case MATH_DISP_NODE_SUB:
        case MATH_DISP_NODE_MUL:
        case MATH_DISP_NODE_DIV:
            return ansi_inline_width(node->children[0]) + 3 +
                   ansi_inline_width(node->children[1]);
        case MATH_DISP_NODE_POW:
        case MATH_DISP_NODE_SUBSCRIPT:
            return ansi_inline_width(node->children[0]) + 1 +
                   ansi_inline_width(node->children[1]);
        case MATH_DISP_NODE_FRAC: {
            int a = ansi_inline_width(node->children[0]);
            int b = ansi_inline_width(node->children[1]);
            return (a > b ? a : b) + 2;
        }
        case MATH_DISP_NODE_SQRT:
            return ansi_inline_width(node->children[0]) + 3;
        case MATH_DISP_NODE_PAREN:
            return ansi_inline_width(node->children[0]) + 2;
        case MATH_DISP_NODE_ABS:
            return ansi_inline_width(node->children[0]) + 2;
        case MATH_DISP_NODE_FACTORIAL:
            return ansi_inline_width(node->children[0]) + 1;
        default: {
            const char *name = ansi_func_name(node);
            if (name) return (int)strlen(name) + 2 + ansi_inline_width(node->children[0]);
            return 1;
        }
    }
}

/** Render every supported node type through this one function. 2D shapes
 *  (fraction, radical, exponent) keep their box drawing; everything else is
 *  emitted inline with the same cursor-move + text protocol as before. */
static void render_node_ansi(math_disp_expr_t *expr, render_buf_t *rb,
                             math_disp_node_t *node, int base_row, int base_col)
{
    const char *name;

    (void)expr;
    if (!node || !rb) return;

    int row = base_row + node->layout.y;
    int col = base_col + node->layout.x;

    switch (node->type) {
        case MATH_DISP_NODE_NUMBER:
            if (node->value.type == MATH_DISP_VAL_INT64) {
                rb_cursor_move(rb, row, col);
                rb_appendf(rb, "%" PRId64, node->value.v.i64);
            } else if (node->value.type == MATH_DISP_VAL_DOUBLE) {
                char buf[32];
                snprintf(buf, sizeof(buf), "%.*g", 10, node->value.v.d);
                rb_cursor_move(rb, row, col);
                rb_append(rb, buf);
            }
            break;

        case MATH_DISP_NODE_VARIABLE:
        case MATH_DISP_NODE_SYMBOL:
        case MATH_DISP_NODE_TEXT:
            if (node->value.v.str) {
                rb_cursor_move(rb, row, col);
                rb_append(rb, node->value.v.str);
            }
            break;

        case MATH_DISP_NODE_NEGATE:
            if (node->children[0]) {
                rb_cursor_move(rb, row, col);
                rb_append(rb, "-");
                render_node_ansi(NULL, rb, node->children[0], row, col + 1);
            }
            break;

        case MATH_DISP_NODE_ADD:
        case MATH_DISP_NODE_SUB:
        case MATH_DISP_NODE_MUL:
        case MATH_DISP_NODE_DIV: {
            math_disp_node_t *left = node->children[0];
            math_disp_node_t *right = node->children[1];
            const char *op = node->type == MATH_DISP_NODE_ADD ? "+" :
                             node->type == MATH_DISP_NODE_SUB ? "-" :
                             node->type == MATH_DISP_NODE_MUL ? "*" : "/";
            int op_col;

            if (!left) break;
            render_node_ansi(NULL, rb, left, base_row, base_col);
            op_col = col + ansi_inline_width(left) + 1;
            rb_cursor_move(rb, (int)(base_row + left->layout.baseline), op_col);
            rb_append(rb, op);
            if (right) render_node_ansi(NULL, rb, right, base_row, op_col + 2);
            break;
        }

        case MATH_DISP_NODE_POW:
        case MATH_DISP_NODE_SUBSCRIPT: {
            math_disp_node_t *base = node->children[0];
            math_disp_node_t *script = node->children[1];
            int script_col;

            if (!base) break;
            render_node_ansi(NULL, rb, base, base_row, base_col);
            script_col = col + ansi_inline_width(base);
            rb_cursor_move(rb, row, script_col);
            rb_append(rb, node->type == MATH_DISP_NODE_POW ? "^" : "_");
            if (script) {
                int script_row = node->type == MATH_DISP_NODE_POW ? row - 1 : row + 1;
                render_node_ansi(NULL, rb, script,
                                 (int)(script_row - script->layout.y),
                                 script_col + 1 - script->layout.x);
            }
            break;
        }

        case MATH_DISP_NODE_FRAC: {
            math_disp_node_t *num = node->children[0];
            math_disp_node_t *den = node->children[1];
            int bar_row, bar_col, bar_w;

            if (!num || !den) break;
            bar_row = base_row + num->layout.h;
            bar_col = base_col + 1;
            bar_w = ansi_inline_width(num) > ansi_inline_width(den)
                        ? ansi_inline_width(num) : ansi_inline_width(den);

            rb_cursor_move(rb, base_row,
                           base_col + 1 + (ansi_inline_width(node) - ansi_inline_width(num)) / 2);
            render_node_ansi(NULL, rb, num, base_row,
                             base_col + 1 + (ansi_inline_width(node) - ansi_inline_width(num)) / 2);
            rb_hline(rb, bar_row, bar_col, bar_w);
            render_node_ansi(NULL, rb, den, bar_row + 1,
                             base_col + 1 + (ansi_inline_width(node) - ansi_inline_width(den)) / 2);
            break;
        }

        case MATH_DISP_NODE_SQRT: {
            math_disp_node_t *rad = node->children[0];
            int bar_w, rad_row;

            if (!rad) break;
            rad_row = base_row + 1;
            rb_cursor_move(rb, base_row, col);
            rb_append(rb, char_sqrt);
            rb_cursor_move(rb, rad_row, col);
            rb_append(rb, char_vline);
            bar_w = ansi_inline_width(rad) + 2;
            for (int i = 0; i < bar_w; i++) {
                rb_cursor_move(rb, base_row, col + 2 + i);
                rb_append(rb, char_hline);
            }
            render_node_ansi(NULL, rb, rad, rad_row, col + 2);
            for (int i = 0; i < bar_w; i++) {
                rb_cursor_move(rb, rad_row + rad->layout.h, col + 2 + i);
                rb_append(rb, char_hline);
            }
            break;
        }

        case MATH_DISP_NODE_PAREN:
            rb_cursor_move(rb, row, col);
            rb_append(rb, "(");
            if (node->children[0]) {
                render_node_ansi(NULL, rb, node->children[0], row, col + 1);
            }
            rb_cursor_move(rb, row, col + 1 + ansi_inline_width(node->children[0]));
            rb_append(rb, ")");
            break;

        case MATH_DISP_NODE_ABS:
            rb_cursor_move(rb, row, col);
            rb_append(rb, "|");
            if (node->children[0]) {
                render_node_ansi(NULL, rb, node->children[0], row, col + 1);
            }
            rb_cursor_move(rb, row, col + 1 + ansi_inline_width(node->children[0]));
            rb_append(rb, "|");
            break;

        case MATH_DISP_NODE_FACTORIAL:
            if (node->children[0]) {
                render_node_ansi(NULL, rb, node->children[0], base_row, base_col);
                rb_cursor_move(rb, row, col + ansi_inline_width(node->children[0]));
            }
            rb_append(rb, "!");
            break;

        case MATH_DISP_NODE_ROOT:
            rb_cursor_move(rb, row, col);
            rb_append(rb, "root(");
            if (node->children[0]) {
                render_node_ansi(NULL, rb, node->children[0], row, col + 5);
            }
            if (node->children[1]) {
                int ncol = col + 5 + ansi_inline_width(node->children[0]);
                rb_cursor_move(rb, row, ncol);
                rb_append(rb, ",");
                render_node_ansi(NULL, rb, node->children[1], row, ncol + 1);
            }
            rb_cursor_move(rb, row, col + ansi_inline_width(node) - 1);
            rb_append(rb, ")");
            break;

        case MATH_DISP_NODE_SEQUENCE:
        case MATH_DISP_NODE_MATRIX:
        case MATH_DISP_NODE_VECTOR: {
            int next_col = col;
            bool bracket = node->type != MATH_DISP_NODE_SEQUENCE;

            if (bracket) { rb_cursor_move(rb, row, next_col++); rb_append(rb, "["); }
            for (int i = 0; i < node->child_count && i < 8; i++) {
                if (i > 0) {
                    rb_cursor_move(rb, row, next_col++);
                    rb_append(rb, ",");
                }
                render_node_ansi(NULL, rb, node->children[i], row, next_col);
                next_col += ansi_inline_width(node->children[i]);
            }
            if (bracket) { rb_cursor_move(rb, row, next_col); rb_append(rb, "]"); }
            break;
        }

        default:
            name = ansi_func_name(node);
            if (name && node->children[0]) {
                rb_cursor_move(rb, row, col);
                rb_appendf(rb, "%s(", name);
                render_node_ansi(NULL, rb, node->children[0], row,
                                 col + (int)strlen(name) + 1);
                rb_cursor_move(rb, row,
                               col + (int)strlen(name) + 1 +
                               ansi_inline_width(node->children[0]));
                rb_append(rb, ")");
            } else {
                rb_cursor_move(rb, row, col);
                rb_append(rb, "?");
            }
            break;
    }
}

/* ========================================================================
 * Main ANSI render entry point
 * ======================================================================== */

void math_disp_render_ansi(const math_disp_expr_t *expr, char *out,
                           size_t out_size, size_t *out_len)
{
    render_buf_t rb;

    if (!expr || !out || out_size == 0 || !out_len) return;
    *out_len = 0;
    if (!expr->root) return;

    rb_init(&rb, out, out_size);
    rb_append(&rb, ANSI_CLEAR_SCREEN);
    rb_append(&rb, ANSI_CURSOR_HOME);
    render_node_ansi((math_disp_expr_t *)expr, &rb, expr->root, 0, 0);

    const math_disp_layout_t *layout = math_disp_get_layout(expr);
    if (layout) rb_cursor_move(&rb, layout->height + 1, 0);

    rb_flush(&rb, out, out_size, out_len);
    rb_free(&rb);
}

void math_disp_render_ansi_cursor(const math_disp_expr_t *expr, char *out, size_t out_size)
{
    size_t len = 0;
    render_buf_t rb;

    if (!expr || !out || out_size == 0) return;
    rb_init(&rb, out, out_size);
    const math_disp_layout_t *layout = math_disp_get_layout(expr);
    if (layout) rb_cursor_move(&rb, layout->cursor_y, layout->cursor_x);
    rb_flush(&rb, out, out_size, &len);
    rb_free(&rb);
}

/* ========================================================================
 * LVGL (hardware-coupled) - honest refusal
 * ======================================================================== */

#ifdef CONFIG_LVGL
void math_disp_render_lvgl(const math_disp_expr_t *expr, void *canvas,
                           int x, int y, int max_w, int max_h)
{
    /* LVGL canvas rendering needs a live display driver, a theme and a draw
     * buffer; none of that exists in the pure core or in the host gate. Draw
     * nothing and say so, rather than publishing a fake glyph grid. */
    (void)expr; (void)canvas; (void)x; (void)y; (void)max_w; (void)max_h;
    ESP_LOGE("math_disp",
             "math_disp_render_lvgl: LVGL canvas rendering is not implemented "
             "(hardware-coupled); use math render (ANSI) instead");
}
#endif
