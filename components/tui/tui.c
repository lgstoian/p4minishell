/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file tui.c
 * @brief TUI cell buffer implementation.
 */

#include "tui.h"
#include "tui_frame.h"
#include "tui_page_shot_internal.h"
#include "windows.h"
#include "selection.h"
#include "ansi.h"
#include "ansi_palette.h"
#include "emoji_core.h"
#include "emoji.h"
#include "p4minishell_config.h"
#include "shell.h"
#include "header.h"
#include "tui_fonts.h"
#include "esp_heap_caps.h"
#include "p4heap.h"
#include "esp_timer.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#define TUI_TAG "tui"

static tui_cell_t *s_cells = NULL; /* ROWS*COLS: the frame's working grid */
static tui_cell_t *s_front_cells = NULL; /* ROWS*COLS: last presented to LVGL */
/* ONE double-buffered cell frame. Every draw primitive mutates s_cells (the
 * working grid); tui_flush diffs it against s_front_cells, emits one recolor
 * markup buffer through tui_frame_render_full(), calls lv_label_set_text()
 * ONCE, then commits working -> presented. No second window manager, no
 * per-widget LVGL objects. */
static tui_frame_t s_frame;
static int s_rows = P4_CONFIG_TUI_ROWS;
static int s_cols = P4_CONFIG_TUI_COLS;
static int s_cur_row = 1;
static int s_cur_col = 1;
static int s_saved_row = 1;
static int s_saved_col = 1;
static bool s_cursor_visible = true;
static bool s_active = false;
static bool s_alt_saved = false;
static tui_cell_t *s_alt_cells = NULL;
static int s_alt_cur_row = 1;
static int s_alt_cur_col = 1;
static uint8_t s_def_fg = 16;
static uint8_t s_def_bg = 16;
/* Opt-in translucency of the whole TUI surface (APPINFO `alpha=`). 255 is
 * opaque; the shell page behind shows through when smaller. */
static uint8_t s_bg_alpha = 255;
static lv_obj_t *s_tui_label = NULL;
static lv_obj_t *s_tui_container = NULL;
/* Currently bound cell font (NULL until the first layout pass or when
 * inactive). Reported by `tui status` / `tui selftest` so a wrong-font
 * report is diagnosable on sight. */
static const tui_font_cell_t *s_bound_cell = NULL;

/* CSS background rectangles behind the cell label (browser page renderer).
 * Cell coordinates are 1-based; the label is transparent, so a rectangle shows
 * through the glyph gaps and spaces without touching the text. */
#define TUI_MAX_BG_RECTS 64
typedef struct {
    int col;
    int row;
    int w;
    int h;
    uint8_t bg;
    uint8_t alpha;   /* 0-255; 255 opaque, 0 never stored */
    lv_obj_t *obj;
} tui_bg_rect_t;
static tui_bg_rect_t s_bg_rects[TUI_MAX_BG_RECTS];
static int s_bg_rect_count;
static void tui_bg_clear(void);
static void tui_bg_relayout(void);
static void tui_title_hide(void);
/* Title-on-border overlay: the grid label markup carries foreground only,
 * so a title with an explicit background (bg < 16) gets a same-font overlay
 * label positioned over its cells. Tracked at draw time; any later write
 * inside the rect (or clear/scroll/deinit/modal) hides it so it can never
 * go stale and paint a ghost. Only armed when a title bg is set. */
static lv_obj_t *s_title_label = NULL;
static int s_title_col = 0;
static int s_title_row = 0;
static int s_title_len = 0;
static uint8_t s_title_fg = 7;
static uint8_t s_title_bg = 16;
static bool s_title_visible = false;

/* Frame pacing for TUI apps: each tui_flush is a present (the batch apps
 * flush once per drawn frame via `draw refresh`). Shared pure stats core
 * from components/gfx; formatted by `tui stats`. */
static gfx_frame_stats_t s_tui_stats;

static tui_cell_t *s_page = NULL;
static int s_page_rows = 0;
static int s_scroll_offset = 0;
static tui_link_t s_links[TUI_MAX_LINKS];
static int s_link_count = 0;
static char s_address_bar[256] = {0};
static char s_status_bar[256] = {0};

/* ==== Page-shot view (the model in tui_page_shot.c owns the blob) ==== */

/**
 * Publish where the live page's bytes are, or report that no page is up.
 *
 * The snapshot model (tui_page_shot.c) owns the blob layout, the size
 * arithmetic and the shape validation; it never touches the page buffer, the
 * link table or the address bar itself. This callback is the whole seam: the
 * live storage stays here, in the LVGL-coupled TU, and goes away with the page
 * on tui_viewport_init()/tui_deinit(), at which point capture returns NULL.
 */
static bool tui_page_shot_view_acquire(void *ctx, tui_page_shot_view_t *out)
{
    (void)ctx;
    if (s_page == NULL || s_page_rows <= 0) {
        return false;   /* no page is up: nothing to snapshot */
    }
    out->cols = s_cols;
    out->rows = s_page_rows;
    out->cells = s_page;
    out->links = s_links;
    out->link_count = &s_link_count;
    out->address = s_address_bar;
    out->address_size = sizeof(s_address_bar);
    return true;
}

static const tui_page_shot_view_ops_t s_page_shot_view = {
    .acquire = tui_page_shot_view_acquire,
};

/* Box-glyph spec table for `tui selftest` and the unit tests: macro bytes
 * plus the codepoint each MUST decode to. The expected column is the
 * independent spec (CP437 doubles); the bytes column follows the macros, so
 * a scrambled macro fails here instead of on screen. */
typedef struct {
    const char *bytes;
    uint32_t cp;
    const char *name;
} tui_box_spec_t;

static const tui_box_spec_t s_box_spec[] = {
    { SH_BOX_H, 0x2500, "H" }, { SH_BOX_V, 0x2502, "V" },
    { SH_BOX_TL, 0x250C, "TL" }, { SH_BOX_TR, 0x2510, "TR" },
    { SH_BOX_BL, 0x2514, "BL" }, { SH_BOX_BR, 0x2518, "BR" },
    { SH_BOX_T, 0x252C, "T" }, { SH_BOX_B, 0x2534, "B" },
    { SH_BOX_L, 0x251C, "L" }, { SH_BOX_R, 0x2524, "R" },
    { SH_BOX_X, 0x253C, "X" },
    { SH_BOX_H2, 0x2550, "H2" }, { SH_BOX_V2, 0x2551, "V2" },
    { SH_BOX_TL2, 0x2554, "TL2" }, { SH_BOX_TR2, 0x2557, "TR2" },
    { SH_BOX_BL2, 0x255A, "BL2" }, { SH_BOX_BR2, 0x255D, "BR2" },
    { SH_BOX_T2, 0x2566, "T2" }, { SH_BOX_B2, 0x2569, "B2" },
    { SH_BOX_L2, 0x2560, "L2" }, { SH_BOX_R2, 0x2563, "R2" },
    { SH_BOX_X2, 0x256C, "X2" },
    { SH_BOX_TLR, 0x250F, "TLR" }, { SH_BOX_TRR, 0x2513, "TRR" },
    { SH_BOX_BLR, 0x2517, "BLR" }, { SH_BOX_BRR, 0x251B, "BRR" },
    { SH_BOX_HL, 0x2501, "HL" }, { SH_BOX_VL, 0x2503, "VL" },
};

#define TUI_BOX_SPEC_COUNT ((int)(sizeof(s_box_spec) / sizeof(s_box_spec[0])))

/** Count codepoints in a NUL-terminated string (glyph-aware centering).
 *  Uses the shared shell decoder: no local twin. */
static int tui_codepoint_len(const char *s)
{
    int count = 0;
    size_t avail;
    size_t off = 0;

    if (s == NULL) {
        return 0;
    }
    avail = strlen(s);
    while (off < avail) {
        uint32_t cp = 0;
        size_t len = 0;

        if (!shell_utf8_decode(s + off, avail - off, &cp, &len) || len == 0) {
            break;
        }
        off += len;
        count++;
    }
    return count;
}

void tui_frame_stats_reset(void)
{
    gfx_frame_stats_reset(&s_tui_stats);
    gfx_frame_stats_set_target_fps(&s_tui_stats, P4_CONFIG_TUI_TARGET_FPS);
}

void tui_frame_stats_set_target_fps(uint32_t fps)
{
    gfx_frame_stats_set_target_fps(&s_tui_stats, fps);
}

const gfx_frame_stats_t *tui_frame_stats_get(void)
{
    return &s_tui_stats;
}

static inline tui_cell_t *cell_at(int row, int col)
{
    if (row < 1) row = 1;
    if (row > s_rows) row = s_rows;
    if (col < 1) col = 1;
    if (col > s_cols) col = s_cols;
    return &s_cells[(row - 1) * s_cols + (col - 1)];
}

static void tui_alloc_cells(void)
{
    size_t total = (size_t)s_rows * (size_t)s_cols;
    size_t bytes = total * sizeof(tui_cell_t);

    s_cells = p4heap_alloc_psram(bytes);
    if (!s_cells) return;
    memset(s_cells, 0, bytes);
    s_front_cells = p4heap_alloc_psram(bytes);
    if (!s_front_cells) {
        heap_caps_free(s_cells);
        s_cells = NULL;
        return;
    }
    memset(s_front_cells, 0, bytes);
    tui_frame_bind(&s_frame, s_cols, s_rows, s_front_cells, s_cells);
}

/* ==== Logical grid geometry ====
 * The target logical grid is 100x30 (modern DOS-compatible). A landscape panel
 * that can hold 100 columns with the 12x20 cell gets 100x30; narrower/portrait
 * panels fall back to the familiar >=80-column / >=25-row app floor and then
 * to the largest usable aspect grid. */

/** Smallest column count the narrow (below-DOS-width) fallback may choose. */
#define TUI_GRID_MIN_COLS 40
/** Smallest row count any layout must keep (the documented DOS grid rows). */
#define TUI_GRID_MIN_ROWS 24

/**
 * Pick the logical grid for a @p w x @p h viewport.
 *
 * The preferred grid is 100 columns by 30 rows with the largest committed cell
 * that fits. If a panel cannot hold 100 columns (portrait JC1060 48x38, Tab5
 * portrait app slot 88x97) the >=80-column / >=25-row app floor wins; only a tiny
 * panel falls through to the generic >=40-column / >=24-row aspect grid.
 * This keeps classic 80x25-authored app geometry compatible while giving
 * landscape panels substantially more cells.
 *
 * Pure: no LVGL, no allocation, so `tui status` and the host tests can query
 * any viewport.
 */
static int tui_grid_pick(int w, int h, int *cols_out, int *rows_out)
{
    int cols = P4_CONFIG_TUI_COLS;
    int rows = P4_CONFIG_TUI_ROWS;
    int pick = tui_font_cell_count - 1;   /* smallest cell = fallback */

    if (w > 0 && h > 0 && tui_font_cell_count > 0) {
        bool found = false;

        /* 1) Preferred 100x30 target when a committed cell fits it (12x20 on
         *    the Tab5 landscape 1264x608/1264x664). */
        for (int i = 0; i < tui_font_cell_count; i++) {
            const tui_font_cell_t *c = &tui_font_cells[i];
            int ncols = w / c->cell_w;
            int nrows = h / c->cell_h;

            if (ncols < P4_CONFIG_TUI_COLS || nrows < P4_CONFIG_TUI_ROWS) {
                continue;
            }
            cols = P4_CONFIG_TUI_COLS;
            rows = nrows;
            pick = i;
            found = true;
            break;   /* table is ordered largest cell first */
        }

        /* 2) Narrow panel: keep the familiar 80-column / 25-row app floor
         *    before falling back to the generic pane minimum. This is the
         *    Tab5 portrait path (704x1168 -> 88x97; 720x1168 -> 90x97); landscape reaches step 1. */
        if (!found) {
            for (int i = 0; i < tui_font_cell_count; i++) {
                const tui_font_cell_t *c = &tui_font_cells[i];
                int ncols = w / c->cell_w;
                int nrows = h / c->cell_h;

                if (ncols < P4_CONFIG_TUI_COLS * 8 / 10 ||
                    nrows < TUI_GRID_MIN_ROWS + 1) {
                    continue;
                }
                cols = ncols;
                rows = nrows;
                pick = i;
                found = true;
                break;
            }
        }

        /* 3) Last usable aspect grid: the largest cell that gives a pane grid
         *    of at least 40 columns and 24 rows (e.g. the 48x38 JC1060
         *    portrait app surface). */
        if (!found) {
            for (int i = 0; i < tui_font_cell_count; i++) {
                const tui_font_cell_t *c = &tui_font_cells[i];
                int ncols = w / c->cell_w;
                int nrows = h / c->cell_h;

                if (ncols < TUI_GRID_MIN_COLS || nrows < TUI_GRID_MIN_ROWS) {
                    continue;
                }
                cols = ncols;
                rows = nrows;
                pick = i;
                found = true;
                break;
            }
        }

        if (!found) {
            /* Too small for a contract grid: use the smallest cell. */
            const tui_font_cell_t *c = &tui_font_cells[pick];

            cols = w / c->cell_w;
            rows = h / c->cell_h;
            if (cols > P4_CONFIG_TUI_COLS) cols = P4_CONFIG_TUI_COLS;
            if (cols < 1) cols = 1;
            if (rows < 1) rows = 1;
        }
    }
    if (cols_out != NULL) *cols_out = cols;
    if (rows_out != NULL) *rows_out = rows;
    return pick;
}

void tui_grid_resolve(int w, int h, int *cols_out, int *rows_out,
                      int *cell_w_out, int *cell_h_out)
{
    int pick = tui_grid_pick(w, h, cols_out, rows_out);

    if (cell_w_out != NULL) *cell_w_out = tui_font_cells[pick].cell_w;
    if (cell_h_out != NULL) *cell_h_out = tui_font_cells[pick].cell_h;
}

void tui_app_grid(int *cols_out, int *rows_out, int *cell_w_out,
                  int *cell_h_out)
{
    int cols = P4_CONFIG_TUI_COLS;
    int rows = P4_CONFIG_TUI_ROWS;
    int cell_w = 0;
    int cell_h = 0;

    /* The grid the next app surface resolves to: the app viewport with the
     * header and the input row reclaimed (TUI mode hides the keyboard and the
     * header/input row are not part of an app surface). */
    window_rect_t app = windows_get_app_viewport();
    int app_h = windows_get_display_height()
        - windows_get_rect(WINDOW_REGION_HEADER).height
        - windows_get_rect(WINDOW_REGION_INPUT_ROW).height;
    int live_cols = P4_CONFIG_TUI_COLS;
    int live_rows = P4_CONFIG_TUI_ROWS;
    int live_cw = 0;
    int live_ch = 0;

    if (tui_font_cell_count > 0) {
        tui_grid_resolve(app.width, app_h, &live_cols, &live_rows,
                         &live_cw, &live_ch);
    }

    if (s_active && s_bound_cell != NULL) {
        /* A surface is up (a sub-app launched from a running app): report the
         * grid it is drawing into, not a re-resolution of the region.
         *
         * Unless the panel was rotated since it was fitted: then the bound
         * pitch no longer matches the live viewport, and handing the stale
         * grid to the next app makes it lay an 80x97 portrait page out on an
         * 80x25 landscape grid (the frame came out at the wrong origin and
         * size). The live resolution wins in that case. */
        bool stale = (live_cw > 0 && live_ch > 0 &&
                      (live_cw != s_bound_cell->cell_w ||
                       live_ch != s_bound_cell->cell_h));
        if (!stale) {
            cols = s_cols;
            rows = s_rows;
            cell_w = s_bound_cell->cell_w;
            cell_h = s_bound_cell->cell_h;
        } else {
            cols = live_cols;
            rows = live_rows;
            cell_w = live_cw;
            cell_h = live_ch;
        }
    } else if (tui_font_cell_count > 0) {
        cols = live_cols;
        rows = live_rows;
        cell_w = live_cw;
        cell_h = live_ch;
    }
    if (cols_out != NULL) *cols_out = cols;
    if (rows_out != NULL) *rows_out = rows;
    if (cell_w_out != NULL) *cell_w_out = cell_w;
    if (cell_h_out != NULL) *cell_h_out = cell_h;
}

int tui_get_cols(void)
{
    return s_cols;
}

int tui_get_rows(void)
{
    return s_rows;
}

static void tui_bg_clear(void)
{
    for (int i = 0; i < s_bg_rect_count; i++) {
        if (s_bg_rects[i].obj != NULL) {
            lv_obj_del(s_bg_rects[i].obj);
        }
        s_bg_rects[i].obj = NULL;
    }
    s_bg_rect_count = 0;
}

/** Re-place the background rectangles after a font/viewport change. Runs with
 *  the LVGL lock held (from tui_apply_layout or tui_page_bg_rect). */
static void tui_bg_relayout(void)
{
    lv_coord_t cw;
    lv_coord_t ch;
    lv_coord_t ox;
    lv_coord_t oy;

    if (s_tui_container == NULL || s_tui_label == NULL || s_bound_cell == NULL) {
        return;
    }
    cw = s_bound_cell->cell_w;
    ch = s_bound_cell->cell_h;
    ox = lv_obj_get_x(s_tui_label);
    oy = lv_obj_get_y(s_tui_label);
    for (int i = 0; i < s_bg_rect_count; i++) {
        tui_bg_rect_t *rect = &s_bg_rects[i];

        if (rect->obj == NULL) {
            continue;
        }
        lv_obj_set_pos(rect->obj, ox + (rect->col - 1) * cw,
                       oy + (rect->row - 1) * ch);
        lv_obj_set_size(rect->obj, rect->w * cw, rect->h * ch);
        lv_obj_move_background(rect->obj);
    }
}

void tui_page_bg_rect(int col, int row, int w, int h, uint8_t bg,
                      uint8_t alpha)
{
    tui_bg_rect_t *rect;
    lv_obj_t *obj;

    /* alpha 0 is CSS `transparent`: draw nothing, so the surface behind the
     * page shows through instead of a black box. */
    if (!s_active || s_tui_container == NULL || bg == 16 || alpha == 0 ||
        w <= 0 || h <= 0) {
        return;
    }
    if (s_bg_rect_count >= TUI_MAX_BG_RECTS) {
        return;   /* documented cap; the largest page backgrounds win */
    }
    if (!lvgl_port_lock(0)) {
        return;
    }
    obj = lv_obj_create(s_tui_container);
    if (obj != NULL) {
        lv_obj_remove_style_all(obj);
        lv_obj_set_style_bg_color(obj, lv_color_hex(tui_dos_color_rgb(bg)), 0);
        lv_obj_set_style_bg_opa(obj, (lv_opa_t)alpha, 0);
        lv_obj_set_style_radius(obj, 0, 0);
        lv_obj_set_style_border_width(obj, 0, 0);
        lv_obj_set_style_pad_all(obj, 0, 0);
        lv_obj_set_scrollable(obj, false);
        lv_obj_set_clickable(obj, false);
        rect = &s_bg_rects[s_bg_rect_count++];
        rect->col = col;
        rect->row = row;
        rect->w = w;
        rect->h = h;
        rect->bg = bg;
        rect->alpha = alpha;
        rect->obj = obj;
        tui_bg_relayout();
    }
    lvgl_port_unlock();
}

/**
 * Map the live logical grid onto the live transcript region.
 *
 * Picks the largest committed cell font that fits (so the grid never wraps or
 * clips), sizes the label to the exact grid, and centers it. Registered as the
 * window manager's app-surface layout callback, so it re-runs on keyboard
 * visibility, fullscreen and rotation changes. Must run under the LVGL port
 * lock.
 */
/* ==== Interaction overlay: scroll, drag selection, copy ====
 *
 * The TUI page lives in a single LVGL label, so it cannot use LVGL's own text
 * selection and its container scroll is disabled in tui_mode. One transparent
 * overlay over the grid captures pointer input and implements both:
 *   - vertical drag / wheel  -> tui_viewport_scroll_by() (page rows)
 *   - long-press then drag   -> cell selection (highlight + copy)
 *   - tap inside a selection -> copy it to the shell clipboard
 * A tall invisible spacer gives the overlay a scroll range so LVGL emits
 * SCROLL for both touch and wheel; the overlay's own position never moves.
 *
 * The selection itself (range model, copy-from-provider, highlight paint) is
 * the shared core in components/selection - the same one the transcript and
 * the modal pagers use. This file only supplies the page-cell provider and the
 * grid geometry.
 */
static lv_obj_t *s_touch;
static lv_obj_t *s_sel_layer;

static bool s_selecting;
static sel_range_t s_sel;
static void (*s_link_cb)(const char *url);
static lv_coord_t s_last_scroll;
static lv_coord_t s_press_x;
static lv_coord_t s_press_y;
static int s_press_acc;
static bool s_ignore_scroll;

/* App switching: the ONE gesture -> handler seam and the transient switcher
 * frame. The handler is registered by main (modal_session_cycle); the view is
 * registered by modal. No tui -> modal build dependency, no second gesture
 * engine and no second frame renderer. */
static bool (*s_app_switch_handler)(int step) = NULL;
static tui_cell_t *s_switcher_snapshot = NULL;  /* frame before the overlay */
static tui_cell_t *s_switcher_overlay = NULL;   /* frame the overlay drew */
static bool s_switcher_live = false;
static bool s_in_switcher_render = false;

bool tui_selection_copy(void);
void tui_selection_clear(void);

static void tui_sel_rects_clear(void)
{
    if (s_sel_layer != NULL) {
        lv_obj_clean(s_sel_layer);
    }
}

static void tui_sel_rects_draw(void)
{
    sel_bounds_t bounds;

    if (!s_selecting || s_sel_layer == NULL || s_bound_cell == NULL) {
        return;
    }
    sel_range_bounds(&s_sel, &bounds);
    sel_paint_cells(s_sel_layer, 0, 0, s_bound_cell->cell_w,
                    s_bound_cell->cell_h, s_cols, &bounds);
}

/** Point (screen coords) -> 1-based cell in the grid. */
static void tui_point_to_cell(lv_point_t p, int *row, int *col)
{
    lv_area_t a;

    *row = 1;
    *col = 1;
    if (s_touch == NULL || s_bound_cell == NULL) {
        return;
    }
    lv_obj_get_coords(s_touch, &a);
    *col = (p.x - a.x1) / s_bound_cell->cell_w + 1;
    *row = (p.y - a.y1) / s_bound_cell->cell_h + 1;
    if (*col < 1) *col = 1;
    if (*col > s_cols) *col = s_cols;
    if (*row < 1) *row = 1;
    if (*row > s_rows) *row = s_rows;
}

static void tui_touch_scroll_rows(int rows)
{
    if (rows == 0) {
        return;
    }
    tui_viewport_scroll_by(rows);
    tui_page_render();
    tui_flush();
}

void tui_set_app_switch_handler(bool (*handler)(int step))
{
    s_app_switch_handler = handler;
}

/** The overlay only writes its 80x25 box region. If every cell in that region
 *  still matches what we drew, no app frame has replaced it and the region is
 *  safe to restore; otherwise the app has already drawn there and wins. */
static bool tui_switcher_untouched(void)
{
    int last_col = s_cols < 71 ? s_cols : 71;
    int last_row = s_rows < 21 ? s_rows : 21;
    int row;
    int col;

    if (s_switcher_overlay == NULL) {
        return false;
    }
    for (row = 3; row <= last_row; row++) {
        for (col = 8; col <= last_col; col++) {
            size_t at = (size_t)(row - 1) * s_cols + (size_t)(col - 1);

            if (!tui_frame_cell_eq(&s_cells[at], &s_switcher_overlay[at])) {
                return false;
            }
        }
    }
    return true;
}

void tui_app_switcher_render(const char *const *names, int count, int focus)
{
    if (!tui_frame_valid(&s_frame)) {
        return;
    }
    if (!s_switcher_live && s_cells != NULL) {
        size_t bytes = (size_t)s_rows * s_cols * sizeof(tui_cell_t);

        if (s_switcher_snapshot == NULL) {
            s_switcher_snapshot = p4heap_alloc_psram(bytes);
        }
        if (s_switcher_overlay == NULL) {
            s_switcher_overlay = p4heap_alloc_psram(bytes);
        }
        if (s_switcher_snapshot != NULL && s_switcher_overlay != NULL) {
            memcpy(s_switcher_snapshot, s_cells, bytes);
            s_switcher_live = true;
        }
    }
    /* One frame, one flush: the overlay is drawn by the same cell renderer
     * as every other TUI surface, never by a second LVGL object. The guard
     * stops tui_flush() from immediately restoring the snapshot. */
    s_in_switcher_render = true;
    tui_frame_draw_app_switcher(&s_frame, names, count, focus);
    if (s_switcher_live) {
        memcpy(s_switcher_overlay, s_cells,
               (size_t)s_rows * s_cols * sizeof(tui_cell_t));
    }
    tui_flush();
    s_in_switcher_render = false;
}

static void tui_touch_event_cb(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t p = { 0, 0 };
    int row, col;

    if (indev != NULL) {
        lv_indev_get_point(indev, &p);
    }

    switch (code) {
    case LV_EVENT_PRESSED:
        s_press_x = p.x;
        s_press_y = p.y;
        s_press_acc = 0;
        s_last_scroll = 0;
        s_ignore_scroll = false;
        break;
    case LV_EVENT_SCROLL:
        /* Wheel (no press). Touch drags are handled in PRESSING so the page
         * moves exactly with the finger; the overlay's own scroll is only a
         * wheel source. */
        if (s_selecting || s_ignore_scroll) {
            break;
        }
        {
            lv_coord_t sy = lv_obj_get_scroll_y(s_touch);
            int step = (s_bound_cell != NULL) ? s_bound_cell->cell_h : 16;
            int rows = (step > 0) ? (int)((sy - s_last_scroll) / step) : 0;

            if (rows > 8) rows = 8;
            if (rows < -8) rows = -8;
            if (rows != 0) {
                s_last_scroll += rows * step;
                tui_touch_scroll_rows(rows);
            }
            if (sy > 400 || sy < -400) {
                lv_obj_scroll_to_y(s_touch, 0, LV_ANIM_OFF);
                s_last_scroll = 0;
            }
        }
        break;
    case LV_EVENT_LONG_PRESSED:
        tui_point_to_cell(p, &row, &col);
        sel_range_init(&s_sel, row, col);
        s_selecting = true;
        lv_obj_set_scrollable(s_touch, false);
        tui_sel_rects_draw();
        break;
    case LV_EVENT_PRESSING:
        if (s_selecting) {
            tui_point_to_cell(p, &row, &col);
            if (row != s_sel.fr || col != s_sel.fc) {
                sel_range_focus(&s_sel, row, col);
                tui_sel_rects_draw();
            }
            break;
        }
        {
            int step = (s_bound_cell != NULL) ? s_bound_cell->cell_h : 16;
            int dy = p.y - s_press_y;

            s_press_y = p.y;
            s_press_acc += dy;
            if (step > 0 && (s_press_acc >= step || s_press_acc <= -step)) {
                int rows = s_press_acc / step;

                s_press_acc -= rows * step;
                tui_touch_scroll_rows(rows);
            }
        }
        break;
    case LV_EVENT_RELEASED:
        if (s_selecting) {
            lv_obj_set_scrollable(s_touch, true);
        }
        /* Bottom-left edge swipe: the SAME handler keyboard Alt+Tab calls.
         * The pure predicate lives beside the one frame renderer, so this is
         * an extension of the existing press/move/release path, not a second
         * gesture engine. A selection drag or a scroll never reaches it. */
        if (!s_selecting && s_app_switch_handler != NULL &&
            tui_edge_swipe_bottom_left(s_press_x, s_press_y, p.x, p.y,
                                       (int)windows_get_display_width(),
                                       (int)windows_get_display_height())) {
            s_app_switch_handler(1);
            s_ignore_scroll = true;
            break;
        }
        s_ignore_scroll = true;   /* ignore the elastic snap-back */
        break;
    case LV_EVENT_CLICKED:
        if (s_selecting) {
            sel_bounds_t bounds;

            sel_range_bounds(&s_sel, &bounds);
            tui_point_to_cell(p, &row, &col);
            if (sel_bounds_contains(&bounds, row, col)) {
                (void)tui_selection_copy();
            } else {
                tui_selection_clear();
            }
            break;
        }
        {
            /* A tap on a link region opens it. Page rows are scrolled, so the
             * hit test uses the same absolute row the renderer registered. */
            const char *url = NULL;

            tui_point_to_cell(p, &row, &col);
            if (s_link_cb != NULL &&
                tui_link_hit_test(col, s_scroll_offset + row, &url) &&
                url != NULL) {
                s_link_cb(url);
            }
        }
        break;
    default:
        break;
    }
}

/** Largest committed cell whose grid @p cols x @p rows fits the rect. */
static const tui_font_cell_t *tui_fit_font(lv_coord_t cw, lv_coord_t ch)
{
    const tui_font_cell_t *best = NULL;

    for (int i = 0; i < tui_font_cell_count; i++) {
        const tui_font_cell_t *c = &tui_font_cells[i];

        if ((int64_t)c->cell_w * s_cols > cw || (int64_t)c->cell_h * s_rows > ch) {
            continue;
        }
        if (best == NULL ||
            (int64_t)c->cell_w * c->cell_h > (int64_t)best->cell_w * best->cell_h) {
            best = c;
        }
    }
    if (best == NULL) {
        best = &tui_font_cells[tui_font_cell_count - 1]; /* smallest fallback */
    }
    return best;
}

/**
 * Allocate a @p new_cols x @p new_rows cell buffer and copy the overlapping
 * top-left region out of @p old (row-major, @p old_cols cells per row), so a
 * reflow (rotation, fullscreen) keeps what the app already drew.
 */
static tui_cell_t *tui_grid_alloc_copy(const tui_cell_t *old, int old_cols,
                                       int old_rows, int new_cols, int new_rows)
{
    size_t bytes = (size_t)new_cols * (size_t)new_rows * sizeof(tui_cell_t);
    tui_cell_t *buf = p4heap_alloc_psram(bytes);

    if (buf == NULL) {
        return NULL;
    }
    memset(buf, 0, bytes);
    if (old != NULL && old_cols > 0 && old_rows > 0) {
        int cols = old_cols < new_cols ? old_cols : new_cols;
        int rows = old_rows < new_rows ? old_rows : new_rows;

        for (int r = 0; r < rows; r++) {
            memcpy(&buf[(size_t)r * new_cols],
                   &old[(size_t)r * old_cols],
                   (size_t)cols * sizeof(tui_cell_t));
        }
    }
    return buf;
}

/**
 * Re-commit the live grid to @p cols x @p rows. Every grid-sized buffer (the
 * cell buffer, the alt-screen copy and the 2000-row page) moves together, so
 * no later reader can index one with another's stride. Returns false (and
 * leaves the live grid untouched) when a buffer cannot be allocated.
 */
static bool tui_grid_commit(int cols, int rows)
{
    tui_cell_t *cells;
    tui_cell_t *front = NULL;
    tui_cell_t *alt = NULL;
    tui_cell_t *page = NULL;

    if (cols <= 0 || rows <= 0 || (cols == s_cols && rows == s_rows)) {
        return true;
    }
    cells = tui_grid_alloc_copy(s_cells, s_cols, s_rows, cols, rows);
    if (cells == NULL) {
        return false;
    }
    front = tui_grid_alloc_copy(s_front_cells, s_cols, s_rows, cols, rows);
    if (front == NULL) {
        heap_caps_free(cells);
        return false;
    }
    if (s_alt_cells != NULL) {
        alt = tui_grid_alloc_copy(s_alt_cells, s_cols, s_rows, cols, rows);
        if (alt == NULL) {
            heap_caps_free(cells);
            heap_caps_free(front);
            return false;
        }
    }
    if (s_page != NULL && s_page_rows > 0) {
        page = tui_grid_alloc_copy(s_page, s_cols, s_page_rows, cols, s_page_rows);
        if (page == NULL) {
            heap_caps_free(cells);
            heap_caps_free(front);
            heap_caps_free(alt);
            return false;
        }
    }
    if (s_cells != NULL) heap_caps_free(s_cells);
    if (s_front_cells != NULL) heap_caps_free(s_front_cells);
    if (s_alt_cells != NULL) heap_caps_free(s_alt_cells);
    if (s_page != NULL) heap_caps_free(s_page);
    s_cells = cells;
    s_front_cells = front;
    s_alt_cells = alt;
    s_page = page;
    s_cols = cols;
    s_rows = rows;
    tui_frame_bind(&s_frame, cols, rows, s_front_cells, s_cells);
    if (s_cur_row > s_rows) s_cur_row = s_rows;
    if (s_saved_row > s_rows) s_saved_row = s_rows;
    if (s_cur_col > s_cols) s_cur_col = s_cols;
    if (s_saved_col > s_cols) s_saved_col = s_cols;
    if (s_scroll_offset > s_page_rows - s_rows) {
        s_scroll_offset = s_page_rows - s_rows;
        if (s_scroll_offset < 0) s_scroll_offset = 0;
    }
    /* Grid coordinates changed: a stale title overlay or selection box would
     * paint at the old pitch, so retire both. */
    tui_title_hide();
    s_selecting = false;
    return true;
}

static void tui_apply_layout(void)
{
    lv_coord_t cw;
    lv_coord_t ch;
    const tui_font_cell_t *best = NULL;
    lv_coord_t gw;
    lv_coord_t gh;
    int grid_cols;
    int grid_rows;
    bool grid_changed = false;

    if (s_tui_label == NULL || s_tui_container == NULL || s_cols <= 0 || s_rows <= 0) {
        return;
    }
    cw = lv_obj_get_content_width(s_tui_container);
    ch = lv_obj_get_content_height(s_tui_container);
    if (cw <= 0 || ch <= 0) {
        window_rect_t vp = windows_get_app_viewport();
        cw = vp.width;
        ch = vp.height;
    }
    /* Reflow the logical grid to the visible rect before binding the font: an
     * 80-column grid on a 720 px portrait panel would force 8 px cells and use
     * a third of the height. Landscape keeps the documented 80-column grid
     * (tui_grid_pick clamps the count). */
    (void)tui_grid_pick(cw, ch, &grid_cols, &grid_rows);
    if (grid_cols != s_cols || grid_rows != s_rows) {
        if (!tui_grid_commit(grid_cols, grid_rows)) {
            /* Keep the previous grid when the new buffers cannot be
             * allocated; the font fit below still honours it. */
        } else {
            grid_changed = true;
        }
    }
    best = tui_fit_font(cw, ch);
    s_bound_cell = best;
    gw = (lv_coord_t)(best->cell_w * s_cols);
    gh = (lv_coord_t)(best->cell_h * s_rows);
    lv_obj_set_style_text_font(s_tui_label, best->font, 0);
    lv_obj_set_style_text_letter_space(s_tui_label, 0, 0);
    lv_obj_set_style_text_line_space(s_tui_label, 0, 0);
    lv_obj_set_size(s_tui_label, gw, gh);
    lv_obj_set_pos(s_tui_label, (cw - gw) / 2, (ch - gh) / 2);
    if (s_sel_layer != NULL) {
        lv_obj_set_pos(s_sel_layer, (cw - gw) / 2, (ch - gh) / 2);
        lv_obj_set_size(s_sel_layer, gw, gh);
    }
    if (s_touch != NULL) {
        lv_obj_set_pos(s_touch, (cw - gw) / 2, (ch - gh) / 2);
        lv_obj_set_size(s_touch, gw, gh);
        lv_obj_move_foreground(s_touch);
        tui_sel_rects_draw();
    }
    lv_obj_update_layout(s_tui_label);
    tui_bg_relayout();
    if (grid_changed) {
        /* A rotation (or a fullscreen toggle) changed the logical grid and/or
         * the cell pitch. The page model is kept - only its rendering changes
         * - so re-render it at the new pitch and repaint the whole surface.
         *
         * Resizing the label only invalidates its new area, so the glass kept
         * the previous orientation's rows and the app looked cut in half.
         * Invalidating the container and the screen after the reflow forces
         * one coherent repaint at the new pitch. */
        tui_title_hide();
        s_selecting = false;
        s_scroll_offset = 0;
        if (s_active && s_page != NULL) {
            tui_page_render();
        }
        if (s_tui_container != NULL) {
            lv_obj_invalidate(s_tui_container);
        }
        if (s_tui_label != NULL) {
            lv_obj_invalidate(s_tui_label);
        }
        if (s_active) {
            tui_flush();
        }
    }
    ESP_LOGD(TUI_TAG, "tui layout: cell %dx%d grid %dx%d in %dx%d",
             best->cell_w, best->cell_h, (int)gw, (int)gh, (int)cw, (int)ch);
}

bool tui_init(void)
{
    if (s_active) return true;
    if (s_active) {
        /* The flag survived without widgets (a teardown that did not finish).
         * Rebuild instead of handing the app a surface that cannot draw. */
        s_active = false;
    }
    /* Hand the snapshot model the live-page accessor (see the seam above). */
    tui_page_shot_set_view(&s_page_shot_view, NULL);
    /* Keep the committed grid: it tracks the panel aspect, and any live page
     * buffer was sized with it (the statics start at the configured 80x25 and
     * the first tui_apply_layout reflows to the panel). */
    tui_alloc_cells();
    if (!s_cells) return false;
    s_cur_row = 1;
    s_cur_col = 1;
    s_saved_row = 1;
    s_saved_col = 1;
    s_def_fg = 16;
    s_def_bg = 16;

    /* Enter windows TUI mode (create container/label). */
    lvgl_port_lock(0);
    lv_obj_t *surf = windows_enter_tui_mode();
    if (!surf) {
        lvgl_port_unlock();
        heap_caps_free(s_cells);
        heap_caps_free(s_front_cells);
        s_cells = NULL;
        s_front_cells = NULL;
        memset(&s_frame, 0, sizeof(s_frame));
        return false;
    }
    s_tui_container = surf;
    lv_obj_set_style_bg_opa(surf, (lv_opa_t)s_bg_alpha, 0);
    s_tui_label = lv_label_create(surf);
    lv_obj_set_style_bg_opa(s_tui_label, LV_OPA_TRANSP, 0);
    lv_label_set_recolor(s_tui_label, true);
    /* CLIP, never WRAP: each grid row must stay exactly one visual line. The
     * cell is chosen to fit, so nothing overflows; WRAP was what split an
     * 80-column row and produced the doubled border (V5). */
    lv_label_set_long_mode(s_tui_label, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_pad_all(s_tui_label, 0, 0);
    s_sel_layer = lv_obj_create(surf);
    if (s_sel_layer != NULL) {
        lv_obj_remove_style_all(s_sel_layer);
        lv_obj_set_ignore_layout(s_sel_layer, true);
        lv_obj_set_scrollable(s_sel_layer, false);
        lv_obj_set_clickable(s_sel_layer, false);
    }
    s_touch = lv_obj_create(surf);
    if (s_touch != NULL) {
        lv_obj_remove_style_all(s_touch);
        lv_obj_set_ignore_layout(s_touch, true);
        lv_obj_set_clickable(s_touch, true);
        lv_obj_set_scrollable(s_touch, true);
        lv_obj_set_scroll_elastic(s_touch, true);
        lv_obj_set_scroll_dir(s_touch, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(s_touch, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_bg_opa(s_touch, LV_OPA_TRANSP, 0);
        {
            lv_obj_t *spacer = lv_obj_create(s_touch);

            if (spacer != NULL) {
                lv_obj_remove_style_all(spacer);
                lv_obj_set_size(spacer, 1, 200000);
                lv_obj_set_scrollable(spacer, false);
                lv_obj_set_clickable(spacer, false);
            }
        }
        lv_obj_add_event_cb(s_touch, tui_touch_event_cb, LV_EVENT_ALL, NULL);
        lv_obj_move_foreground(s_touch);
    }
    tui_apply_layout();
    /* Re-map the grid when the viewport changes (keyboard, fullscreen). */
    windows_set_surface_layout_cb(tui_apply_layout);
    lvgl_port_unlock();
    s_active = true;
    tui_frame_stats_reset();
    tui_clear();
    tui_flush();
    return true;
}

/** Re-resolve the TUI label font after a `font set/size` switch. */
void tui_refresh_fonts(void)
{
    if (!s_active || s_tui_label == NULL) {
        return;
    }
    if (!lvgl_port_lock(0)) {
        return;
    }
    tui_apply_layout();
    lvgl_port_unlock();
}

/* Serial-mirror alternate screen (defined with the mirror below): enters while
 * a fullscreen app owns the screen so the transcript cannot paint over it. */
static void tui_mirror_altscreen_set(bool enter);

void tui_deinit(void)
{
    if (!s_active) return;
    if (s_switcher_snapshot != NULL) {
        heap_caps_free(s_switcher_snapshot);
        s_switcher_snapshot = NULL;
    }
    if (s_switcher_overlay != NULL) {
        heap_caps_free(s_switcher_overlay);
        s_switcher_overlay = NULL;
    }
    s_switcher_live = false;
    lvgl_port_lock(0);
    windows_set_surface_layout_cb(NULL);
    tui_bg_clear();   /* delete background rectangles before their container */
    if (s_tui_label) { lv_obj_del(s_tui_label); s_tui_label = NULL; }
    if (s_title_label) { lv_obj_del(s_title_label); s_title_label = NULL; }
    s_title_visible = false;
    s_bg_rect_count = 0;   /* the container delete frees the rectangle objects */
    windows_exit_tui_mode();
    /* The shell is back, so its header and input row must be back too. An app
     * that enabled fullscreen and exited on a path that skips its own
     * `draw fullscreen off` (a quit inside the key loop, a Stop, a reset of the
     * page) otherwise left a prompt with no input row at all. Restoring the
     * value captured at entry kept the mistake alive once it had happened (the
     * next app inherited "fullscreen"), so always clear it here. */
    windows_set_fullscreen(false);
    s_tui_container = NULL;
    s_bound_cell = NULL;
    s_touch = NULL;
    s_sel_layer = NULL;
    s_selecting = false;
    s_last_scroll = 0;
    s_press_x = 0;
    s_press_y = 0;
    s_press_acc = 0;
    s_ignore_scroll = true;
    lvgl_port_unlock();
    /* An app can exit without restoring fullscreen: never leave the serial
     * terminal on the mirror's alternate screen. */
    tui_mirror_altscreen_set(false);
    if (s_cells) {
        heap_caps_free(s_cells);
        s_cells = NULL;
    }
    if (s_front_cells) {
        heap_caps_free(s_front_cells);
        s_front_cells = NULL;
    }
    memset(&s_frame, 0, sizeof(s_frame));
    if (s_alt_cells) {
        heap_caps_free(s_alt_cells);
        s_alt_cells = NULL;
    }
    if (s_page) {
        heap_caps_free(s_page);
        s_page = NULL;
    }
    s_page_rows = 0;
    s_active = false;
}

bool tui_is_active(void) { return s_active; }

bool tui_surface_needs_refit(void)
{
    window_rect_t app;
    int app_h;
    int live_cols = 0, live_rows = 0, live_cw = 0, live_ch = 0;

    if (!s_active) {
        return false;
    }
    if (s_bound_cell == NULL) {
        /* Active without a bound font: the surface cannot draw correctly. */
        return true;
    }
    app = windows_get_app_viewport();
    app_h = windows_get_display_height()
        - windows_get_rect(WINDOW_REGION_HEADER).height
        - windows_get_rect(WINDOW_REGION_INPUT_ROW).height;
    if (tui_font_cell_count <= 0) {
        return false;
    }
    tui_grid_resolve(app.width, app_h, &live_cols, &live_rows, &live_cw, &live_ch);
    (void)live_cols;
    (void)live_rows;
    return (live_cw > 0 && live_ch > 0 &&
            (live_cw != s_bound_cell->cell_w || live_ch != s_bound_cell->cell_h));
}

void tui_new_app_session(void)
{
    if (!s_active) {
        return;
    }
    /* A fresh app frame supersedes a transient switcher overlay: drop its
     * snapshot rather than restoring stale cells over the new app's frame. */
    if (s_switcher_snapshot != NULL) {
        heap_caps_free(s_switcher_snapshot);
        s_switcher_snapshot = NULL;
    }
    if (s_switcher_overlay != NULL) {
        heap_caps_free(s_switcher_overlay);
        s_switcher_overlay = NULL;
    }
    s_switcher_live = false;
    /* A newly launched app owns the whole screen. Clear the page it inherits:
     * the surface is reused (destroying and recreating it flashes), so without
     * this the previous app's cells stay where the new one does not draw - and
     * after a rotation the page mixed two layouts (portrait panes at the
     * landscape pitch). */
    /* Both stores: the visible grid *and* the page model the snapshot and the
     * page shot render from. Clearing only the grid left the previous app's
     * rows in the page, so the next app's snapshot composited two layouts.
     *
     * The page height is reset too: a previous app (a browser page, a menu
     * list) can grow the page to hundreds of rows, and a fixed-layout app that
     * offsets by the page height then draws its frame at the wrong origin -
     * the "right pane floating over the title bar" look after a rotation. */
    tui_viewport_init(P4_CONFIG_TUI_PAGE_ROWS);
    if (lvgl_port_lock(0)) {
        /* Fit the surface *before* the app draws its first cell. A reflow that
         * lands between the app's two pane draws is what put the second pane at
         * the previous orientation's origin (the split frame). */
        tui_apply_layout();
        tui_clear();
        tui_flush();
        lvgl_port_unlock();
    } else {
        tui_flush();
    }
}

bool tui_ready(void)
{
    /* lvgl_port_lock() asserts when lvgl_port_init() has not run; the headless
     * unit-test app renders into the page buffer without a display. */
    return lv_display_get_default() != NULL;
}

static void tui_cell_set(tui_cell_t *cell, const char *utf8, uint8_t fg, uint8_t bg)
{
    if (!cell || !utf8) return;
    /* Any write inside an armed title band hides the overlay: the band text
     * below stays authoritative, so the overlay can never paint a ghost.
     * Bounds-checked (a resize may have orphaned the rect: hide, don't index). */
    if (s_title_visible && s_cells != NULL && cell >= s_cells) {
        if (s_title_row < 1 || s_title_row > s_rows ||
            s_title_col < 1 || s_title_col > s_cols || s_title_len <= 0) {
            s_title_visible = false;
        } else {
            tui_cell_t *first = &s_cells[(s_title_row - 1) * s_cols + (s_title_col - 1)];
            tui_cell_t *last = first + s_title_len;
            tui_cell_t *end = s_cells + (size_t)s_rows * (size_t)s_cols;
            if (last > end) {
                s_title_visible = false;
            } else if (cell >= first && cell < last) {
                s_title_visible = false;
            }
        }
    }
    strncpy(cell->utf8, utf8, sizeof(cell->utf8) - 1);
    cell->utf8[sizeof(cell->utf8) - 1] = '\0';
    cell->fg = fg;
    cell->bg = bg;
    cell->attr = 0;
}

/** Hide the title overlay (keeps the object for reuse). No LVGL lock here:
 *  callers either hold it (flush) or only flip the flag (draw paths; the
 *  hidden flag itself is applied at flush). */
static void tui_title_hide(void)
{
    s_title_visible = false;
}

/* Loop-task side sync for the title overlay (definition after tui_flush). */
static void tui_title_sync(void);

void tui_clear(void)
{
    if (!s_cells) return;
    tui_title_hide();
    for (int r = 1; r <= s_rows; r++) {
        for (int c = 1; c <= s_cols; c++) {
            tui_cell_t *cell = cell_at(r, c);
            tui_cell_set(cell, " ", s_def_fg, s_def_bg);
        }
    }
    s_cur_row = 1;
    s_cur_col = 1;
}

void tui_clear_line(int mode)
{
    if (!s_cells) return;
    if (mode == 2) { /* entire line */
        for (int c = 1; c <= s_cols; c++) {
            tui_cell_t *cell = cell_at(s_cur_row, c);
            tui_cell_set(cell, " ", s_def_fg, s_def_bg);
        }
    } else if (mode == 0) { /* from cursor to end */
        for (int c = s_cur_col; c <= s_cols; c++) {
            tui_cell_t *cell = cell_at(s_cur_row, c);
            tui_cell_set(cell, " ", s_def_fg, s_def_bg);
        }
    } else if (mode == 1) { /* from start to cursor */
        for (int c = 1; c <= s_cur_col; c++) {
            tui_cell_t *cell = cell_at(s_cur_row, c);
            tui_cell_set(cell, " ", s_def_fg, s_def_bg);
        }
    }
}

void tui_scroll_up(void)
{
    if (!s_cells) return;
    /* The title band does not track scrolling: hide the overlay (the cells
     * below still render the text, just without its background). */
    tui_title_hide();
    size_t row_bytes = (size_t)s_cols * sizeof(tui_cell_t);
    memmove(s_cells, s_cells + s_cols, row_bytes * (size_t)(s_rows - 1));
    for (int c = 1; c <= s_cols; c++) {
        tui_cell_set(cell_at(s_rows, c), " ", s_def_fg, s_def_bg);
    }
    if (s_cur_row > 1) s_cur_row--;
    if (s_cur_row < 1) s_cur_row = 1;
    if (s_cur_row > s_rows) s_cur_row = s_rows;
}

void tui_set_cursor(int row, int col)
{
    if (row < 1) row = 1;
    if (row > s_rows) row = s_rows;
    if (col < 1) col = 1;
    if (col > s_cols) col = s_cols;
    s_cur_row = row;
    s_cur_col = col;
}

void tui_get_cursor(int *row_out, int *col_out)
{
    if (row_out) *row_out = s_cur_row;
    if (col_out) *col_out = s_cur_col;
}

void tui_save_cursor(void) { s_saved_row = s_cur_row; s_saved_col = s_cur_col; }
void tui_restore_cursor(void) { s_cur_row = s_saved_row; s_cur_col = s_saved_col; }
void tui_set_cursor_visible(bool visible) { s_cursor_visible = visible; }

void tui_putc(char ch)
{
    if (!s_cells) return;
    if (ch == '\n') {
        s_cur_row++;
        s_cur_col = 1;
        if (s_cur_row > s_rows) s_cur_row = s_rows;
        return;
    }
    if (ch == '\r') { s_cur_col = 1; return; }
    tui_cell_t *cell = cell_at(s_cur_row, s_cur_col);
    char tmp[2] = {ch, '\0'};
    tui_cell_set(cell, tmp, s_def_fg, s_def_bg);
    s_cur_col++;
    if (s_cur_col > s_cols) {
        s_cur_col = 1;
        s_cur_row++;
        if (s_cur_row > s_rows) s_cur_row = s_rows;
    }
}

void tui_print_at(int col, int row, const char *text, uint8_t fg, uint8_t bg)
{
    if (!s_cells || !text) return;
    if (row < 1) row = 1;
    if (row > s_rows) row = s_rows;
    if (col < 1) col = 1;
    if (col > s_cols) return;
    int r = row, c = col;
    for (const char *p = text; *p; ) {
        uint32_t cp = 0;
        size_t len = shell_utf8_decode(p, strlen(p), &cp, NULL);
        char tmp[5] = {0};

        if (len == 0) len = 1;
        if (c > s_cols) { c = 1; r++; if (r > s_rows) break; }
        if (emoji_is_modifier(cp)) {   /* ZWJ / skin tone: draw nothing */
            p += len;
            continue;
        }
        if (emoji_is_codepoint(cp)) {
            int cells = 1;
            const gfx_surface_t *img = emoji_pack_image(cp, &cells);

            if (img != NULL) {
                /* A pack glyph is a cell-ramp image: same decoder and same
                 * ANSI glyph ramp as every other image, no new renderer. */
                if (cells < 1) cells = 1;
                if (c + cells - 1 > s_cols) { c = 1; r++; if (r > s_rows) break; }
                tui_draw_image(c, r, cells, 1, img);
                c += cells;
                p += len;
                continue;
            }
            if (emoji_fallback_utf8(cp, tmp) == 0) {
                memcpy(tmp, p, len);
                tmp[len] = '\0';
            }
        } else {
            memcpy(tmp, p, len);
            tmp[len] = '\0';
        }
        tui_cell_set(cell_at(r, c), tmp, fg, bg);
        p += len;
        c++;
    }
}

void tui_draw_box(int x, int y, int w, int h, const char *style, uint8_t fg, uint8_t bg, const char *title)
{
    if (!s_cells) return;
    if (w < 3) w = 3;
    if (h < 3) h = 3;
    if (x < 1) x = 1;
    if (y < 1) y = 1;
    if (x + w - 1 > s_cols) w = s_cols - x + 1;
    if (y + h - 1 > s_rows) h = s_rows - y + 1;

    const char *tl = SH_BOX_TL, *tr = SH_BOX_TR, *bl = SH_BOX_BL, *br = SH_BOX_BR, *hch = SH_BOX_H, *vch = SH_BOX_V;
    if (style && strcasecmp(style, "double") == 0) {
        tl = SH_BOX_TL2; tr = SH_BOX_TR2; bl = SH_BOX_BL2; br = SH_BOX_BR2; hch = SH_BOX_H2; vch = SH_BOX_V2;
    } else if (style && strcasecmp(style, "rounded") == 0) {
        tl = SH_BOX_TLR; tr = SH_BOX_TRR; bl = SH_BOX_BLR; br = SH_BOX_BRR;
    }

    /* Top/bottom */
    for (int c = x; c < x + w; c++) {
        tui_cell_t *top = cell_at(y, c);
        tui_cell_t *bot = cell_at(y + h - 1, c);
        const char *ch = hch;
        if (c == x) ch = tl;
        else if (c == x + w - 1) ch = tr;
        tui_cell_set(top, ch, fg, bg);
        const char *bch = hch;
        if (c == x) bch = bl;
        else if (c == x + w - 1) bch = br;
        tui_cell_set(bot, bch, fg, bg);
    }
    /* Sides */
    for (int r = y + 1; r < y + h - 1; r++) {
        tui_cell_t *left = cell_at(r, x);
        tui_cell_t *right = cell_at(r, x + w - 1);
        tui_cell_set(left, vch, fg, bg);
        tui_cell_set(right, vch, fg, bg);
    }
    /* Title centered on top border (glyph-aware: strlen counts bytes, so
     * multibyte titles used character columns and could split a UTF-8
     * sequence across the seam cells). Overlong titles truncate by whole
     * glyphs to the inner width. */
    if (title && title[0]) {
        int tlen = tui_codepoint_len(title);
        int tx = x + (w - tlen - 2) / 2;
        if (tx < x + 1) tx = x + 1;
        tui_print_at(tx, y, " ", fg, bg);
        if (tlen > w - 2 && w > 2) {
            size_t avail = strlen(title);
            size_t off = 0;
            int kept = 0;
            char *clipped = malloc(avail + 1);

            if (clipped != NULL) {
                while (off < avail && kept < w - 2) {
                    uint32_t cp = 0;
                    size_t len = 0;

                    if (!shell_utf8_decode(title + off, avail - off, &cp, &len) ||
                        len == 0) {
                        break;
                    }
                    memcpy(clipped + off, title + off, len);
                    off += len;
                    kept++;
                }
                clipped[off] = '\0';
                tui_print_at(tx + 1, y, clipped, fg, bg);
                free(clipped);
            } else {
                tui_print_at(tx + 1, y, title, fg, bg);
            }
        } else {
            tui_print_at(tx + 1, y, title, fg, bg);
        }
        tui_print_at(tx + 1 + (tlen > w - 2 && w > 2 ? w - 2 : tlen), y, " ", fg, bg);
        /* Arm the bg overlay band (leading space + title + trailing space)
         * when the caller set an explicit background; the grid label cannot
         * render it. Default bg renders inline as before. */
        if (bg < 16) {
            s_title_col = tx;
            s_title_row = y;
            s_title_len = (tlen > w - 2 && w > 2 ? w - 2 : tlen) + 2;
            s_title_fg = fg;
            s_title_bg = bg;
            s_title_visible = true;
        } else {
            s_title_visible = false;
        }
    } else {
        s_title_visible = false;
    }
    /* Clear interior */
    for (int r = y + 1; r < y + h - 1; r++) {
        for (int c = x + 1; c < x + w - 1; c++) {
            tui_cell_t *cell = cell_at(r, c);
            tui_cell_set(cell, " ", fg, bg);
        }
    }
}

void tui_draw_line(int x1, int y1, int x2, int y2, const char *style, uint8_t fg, uint8_t bg)
{
    if (!s_cells) return;
    const char *hch = SH_BOX_H;
    const char *vch = SH_BOX_V;
    if (style && strcasecmp(style, "double") == 0) {
        hch = SH_BOX_H2; vch = SH_BOX_V2;
    } else if (style && strcasecmp(style, "heavy") == 0) {
        hch = SH_BOX_HL; vch = SH_BOX_VL;
    }
    if (y1 == y2) { /* horizontal */
        int y = y1;
        int x_start = x1 < x2 ? x1 : x2;
        int x_end = x1 < x2 ? x2 : x1;
        for (int c = x_start; c <= x_end; c++) {
            tui_cell_t *cell = cell_at(y, c);
            tui_cell_set(cell, hch, fg, bg);
        }
    } else if (x1 == x2) { /* vertical */
        int x = x1;
        int y_start = y1 < y2 ? y1 : y2;
        int y_end = y1 < y2 ? y2 : y1;
        for (int r = y_start; r <= y_end; r++) {
            tui_cell_t *cell = cell_at(r, x);
            tui_cell_set(cell, vch, fg, bg);
        }
    }
}

void tui_fill(int x, int y, int w, int h, char ch, uint8_t fg, uint8_t bg)
{
    if (!s_cells) return;
    char tmp[2] = {ch, '\0'};
    for (int r = y; r < y + h && r <= s_rows; r++) {
        for (int c = x; c < x + w && c <= s_cols; c++) {
            tui_cell_t *cell = cell_at(r, c);
            tui_cell_set(cell, tmp, fg, bg);
        }
    }
}

void tui_set_background_alpha(uint8_t alpha)
{
    s_bg_alpha = alpha;
    if (s_tui_container != NULL && lvgl_port_lock(0)) {
        lv_obj_set_style_bg_opa(s_tui_container, (lv_opa_t)alpha, 0);
        lvgl_port_unlock();
    }
}

uint8_t tui_get_background_alpha(void) { return s_bg_alpha; }

void tui_set_default_color(uint8_t fg, uint8_t bg) { s_def_fg = fg; s_def_bg = bg; }
void tui_get_default_color(uint8_t *fg_out, uint8_t *bg_out) { if (fg_out) *fg_out = s_def_fg; if (bg_out) *bg_out = s_def_bg; }

uint32_t tui_dos_color_rgb(uint8_t index)
{
    /* One classic CGA/DOS table for the whole firmware (ansi_cga_color);
     * the shell's own themeable ANSI palette is a different thing. */
    return ansi_cga_color(index);
}

uint8_t tui_rgb_to_dos(uint32_t rgb)
{
    return ansi_cga_nearest(rgb);
}

/* The ONE image-to-cell sampler now lives in tui_frame.h (pure, shared with
 * the host render gate and sprite cells). Every grid/page blit still funnels
 * through this wrapper, so there is exactly one glyph ramp and one palette
 * quantiser for images. */
static void tui_sample_image(int x, int y, int w, int h,
                             const gfx_surface_t *img,
                             tui_pixel_sink_t sink, void *ctx)
{
    tui_sample_image_cells(x, y, w, h, img, sink, ctx);
}

static void tui_grid_pixel(void *ctx, int col, int row, char glyph, uint8_t fg)
{
    char ch[2];

    (void)ctx;
    if (s_cells == NULL || col < 1 || col > s_cols || row < 1 || row > s_rows) {
        return;
    }
    ch[0] = glyph;
    ch[1] = '\0';
    tui_print_at(col, row, ch, fg, 16);
}

void tui_draw_image(int x, int y, int w, int h, const gfx_surface_t *img)
{
    /* The TUI label renders only the foreground colour (LVGL recolor has no
     * per-span background), so a pixel is drawn as an ASCII glyph chosen from
     * the shared image ramp (components/ansi: it excludes the recolor
     * delimiter '#'), coloured with the nearest DOS palette entry as fg. */
    if (s_cells == NULL) return;
    tui_sample_image(x, y, w, h, img, tui_grid_pixel, NULL);
}

static void tui_page_pixel(void *ctx, int col, int row, char glyph, uint8_t fg)
{
    char ch[2];

    (void)ctx;
    ch[0] = glyph;
    ch[1] = '\0';
    tui_page_set_cell(col, row, ch, fg, 16, 0);
}

void tui_page_draw_image(int col, int row, int w, int h,
                         const gfx_surface_t *img)
{
    if (s_page == NULL) return;
    tui_sample_image(col, row, w, h, img, tui_page_pixel, NULL);
}

void tui_draw_bar(int x, int y, int w, int pct, char fill_ch, char empty_ch,
                  uint8_t fg, uint8_t bg)
{
    char tmp[2];
    int inner;
    int filled;
    int i;

    if (!s_cells) return;
    if (w < 3) w = 3;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (x < 1) x = 1;
    if (y < 1) y = 1;
    if (y > s_rows) return;
    if (x + w - 1 > s_cols) w = s_cols - x + 1;
    if (w < 3) return;

    inner = w - 2;
    filled = (inner * pct + 50) / 100;

    tui_cell_set(cell_at(y, x), "[", fg, bg);
    for (i = 0; i < inner; i++) {
        tmp[0] = (i < filled) ? fill_ch : empty_ch;
        tmp[1] = '\0';
        tui_cell_set(cell_at(y, x + 1 + i), tmp, fg, bg);
    }
    tui_cell_set(cell_at(y, x + w - 1), "]", fg, bg);
}

int tui_table_total_width(int ncols, const int *widths)
{
    int total = 1; /* leading border */
    int i;

    if (ncols < 1 || widths == NULL) return 0;
    for (i = 0; i < ncols; i++) {
        int w = widths[i] < 1 ? 1 : widths[i];
        total += w + 3; /* pad + content + pad + border */
    }
    return total;
}

/** Write one table border row: left/mid/right junctions joined by fills. */
static void tui_table_border(int row, int x, int total_w, const int *stops,
                             int nstops, const char *left, const char *mid,
                             const char *right, const char *fill,
                             uint8_t fg, uint8_t bg)
{
    int c;
    int s = 0;

    tui_cell_set(cell_at(row, x), left, fg, bg);
    for (c = 1; c < total_w - 1; c++) {
        if (s < nstops && x + c == stops[s]) {
            tui_cell_set(cell_at(row, x + c), mid, fg, bg);
            s++;
        } else {
            tui_cell_set(cell_at(row, x + c), fill, fg, bg);
        }
    }
    tui_cell_set(cell_at(row, x + total_w - 1), right, fg, bg);
}

/** Copy at most max_bytes of src without splitting a UTF-8 sequence. */
static size_t tui_utf8_trunc(const char *src, size_t max_bytes)
{
    size_t len = strlen(src);

    if (len <= max_bytes) return len;
    len = max_bytes;
    while (len > 0 && ((unsigned char)src[len] & 0xC0) == 0x80) len--;
    return len;
}

void tui_draw_table(int x, int y, int ncols, const int *widths, int nrows,
                    const char *const *cells, bool header,
                    uint8_t fg, uint8_t bg)
{
    tui_draw_table_ex(x, y, ncols, widths, nrows, cells, header, fg, bg,
                      0, 0u);
}

int tui_table_parse_cursor(const char *s, int n_data_rows)
{
    long v;
    char *end = NULL;

    if (s == NULL || n_data_rows < 1) return 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '\0') return 0;
    v = strtol(s, &end, 10);
    if (end == s) return 0;
    while (*end == ' ' || *end == '\t') end++;
    if (*end != '\0') return 0;
    if (v < 1 || v > n_data_rows) return 0;
    return (int)v;
}

uint32_t tui_table_parse_sel(const char *s, int n_data_rows)
{
    uint32_t mask = 0u;

    if (s == NULL || n_data_rows < 1) return 0u;
    while (*s != '\0') {
        long v;
        char *end = NULL;

        while (*s == ' ' || *s == '\t' || *s == ',') s++;
        if (*s == '\0') break;
        v = strtol(s, &end, 10);
        if (end == s) break; /* malformed tail: keep bits parsed so far */
        if (v >= 1 && v <= n_data_rows && v <= 32) {
            mask |= (1u << (v - 1));
        }
        s = end;
    }
    return mask;
}

void tui_draw_table_ex(int x, int y, int ncols, const int *widths, int nrows,
                       const char *const *cells, bool header,
                       uint8_t fg, uint8_t bg, int cursor_data_row,
                       uint32_t sel_mask)
{
    /* Column border x-stops (absolute grid coords) for the T-junctions.
     * One extra slot: stops[ncols] is written for a full-width table. */
    int stops[P4_CONFIG_TUI_COLS + 2];
    int total_w;
    int r;
    int c;

    if (!s_cells || cells == NULL) return;
    if (ncols < 1 || nrows < 1 || widths == NULL) return;
    if (ncols > P4_CONFIG_TUI_COLS) ncols = P4_CONFIG_TUI_COLS;
    if (x < 1) x = 1;
    if (y < 1) y = 1;
    total_w = tui_table_total_width(ncols, widths);
    if (x + total_w - 1 > s_cols) return; /* table either fits or it doesn't */

    stops[0] = x;
    for (c = 0; c < ncols; c++) {
        int w = widths[c] < 1 ? 1 : widths[c];
        stops[c + 1] = stops[c] + w + 3;
    }

    tui_table_border(y, x, total_w, &stops[1], ncols - 1,
                     SH_BOX_TL, SH_BOX_T, SH_BOX_TR, SH_BOX_H, fg, bg);
    for (r = 0; r < nrows; r++) {
        int row = y + 1 + r * 2;
        int sep_row = row + 1;
        int data_row_no = header ? r : r + 1;

        if (row > s_rows) break;
        /* Cursor row renders bright-white bold content; selected rows
         * render bold. Borders keep base colors so the grid stays
         * readable. (Per-span LVGL backgrounds don't exist, so a true
         * inverse bar isn't expressible — see command.md.) */
        bool is_cursor = (cursor_data_row >= 1 && data_row_no == cursor_data_row);
        bool is_sel = (data_row_no >= 1 && data_row_no <= 32 &&
                       (sel_mask & (1u << (data_row_no - 1))) != 0u);
        uint8_t rfg = is_cursor ? 15 : fg;
        uint8_t rbg = bg;
        bool rbold = is_sel || is_cursor;
        tui_cell_set(cell_at(row, x), SH_BOX_V, fg, bg);
        for (c = 0; c < ncols; c++) {
            int w = widths[c] < 1 ? 1 : widths[c];
            const char *text = cells[r * ncols + c];
            char buf[P4_CONFIG_TUI_COLS + 1];
            size_t copy;

            if (text == NULL) text = "";
            copy = tui_utf8_trunc(text, (size_t)w);
            if (copy > sizeof(buf) - 1) copy = sizeof(buf) - 1;
            memcpy(buf, text, copy);
            buf[copy] = '\0';
            tui_cell_set(cell_at(row, stops[c] + 1), " ", rfg, rbg);
            {
                /* One cell per codepoint (never split UTF-8 across cells). */
                const char *p = buf;
                int col = stops[c] + 2;

                while (*p != '\0' && col < stops[c] + 2 + w) {
                    char tmp[5] = {0};
                    int len = 1;
                    unsigned char ch = (unsigned char)*p;
                    tui_cell_t *cell;

                    if ((ch & 0xE0) == 0xC0) len = 2;
                    else if ((ch & 0xF0) == 0xE0) len = 3;
                    else if ((ch & 0xF8) == 0xF0) len = 4;
                    if ((int)strlen(p) < len) len = 1;
                    memcpy(tmp, p, (size_t)len);
                    cell = cell_at(row, col);
                    tui_cell_set(cell, tmp, rfg, rbg);
                    if ((header && r == 0) || rbold) cell->attr |= 1; /* bold header/selection */
                    p += len;
                    col++;
                }
                for (; col < stops[c] + 2 + w; col++) {
                    tui_cell_set(cell_at(row, col), " ", rfg, rbg);
                }
            }
            tui_cell_set(cell_at(row, stops[c] + 2 + w), " ", rfg, rbg);
            tui_cell_set(cell_at(row, stops[c] + 3 + w), SH_BOX_V, fg, bg);
        }
        /* Separator under every row: header gets the same single rule. */
        if (sep_row > s_rows) break;
        if (r == nrows - 1) {
            tui_table_border(sep_row, x, total_w, &stops[1], ncols - 1,
                             SH_BOX_BL, SH_BOX_B, SH_BOX_BR, SH_BOX_H, fg, bg);
        } else {
            tui_table_border(sep_row, x, total_w, &stops[1], ncols - 1,
                             SH_BOX_L, SH_BOX_X, SH_BOX_R, SH_BOX_H, fg, bg);
        }
    }
}

void tui_alt_enter(void)
{
    if (s_alt_saved) return;
    size_t total = (size_t)s_rows * s_cols * sizeof(tui_cell_t);
    s_alt_cells = p4heap_alloc_psram(total);
    if (s_alt_cells && s_cells) {
        memcpy(s_alt_cells, s_cells, total);
        s_alt_cur_row = s_cur_row;
        s_alt_cur_col = s_cur_col;
        s_alt_saved = true;
        tui_clear();
        tui_flush();
    }
}

void tui_alt_leave(void)
{
    if (!s_alt_saved || !s_alt_cells || !s_cells) return;
    size_t total = (size_t)s_rows * s_cols * sizeof(tui_cell_t);
    memcpy(s_cells, s_alt_cells, total);
    s_cur_row = s_alt_cur_row;
    s_cur_col = s_alt_cur_col;
    heap_caps_free(s_alt_cells);
    s_alt_cells = NULL;
    s_alt_saved = false;
    tui_flush();
}

/* ---- serial mirror ------------------------------------------------------
 * The TUI draws into the LVGL surface, so a serial-only session saw nothing
 * of it. Mirror each presented frame to the UART console as ANSI: the same
 * live cell grid, rewritten row by row in place (cursor addressing), so an
 * animation costs its dirty rows. There is no second renderer: the cells come
 * from the one frame buffer and the colours from the one DOS palette. The
 * mirror stays silent while a binary transfer owns the stream.
 */
static bool s_serial_mirror = (P4_CONFIG_TUI_SERIAL_MIRROR != 0);
/* True while the serial console is on the terminal's alternate screen. A
 * fullscreen app owns the screen, so the ordinary transcript (batch `set`
 * echoes, app markers, other tasks' logs) must not paint over the mirrored
 * frame; it accumulates on the main screen and reappears on exit, matching the
 * display where the transcript sits behind the app. */
static bool s_mirror_altscreen;
/* One-shot: the next mirror pass repaints every row (the alternate screen
 * starts blank after entering it). */
static bool s_mirror_repaint_all;

static void tui_mirror_altscreen_set(bool enter)
{
    if (enter) {
        if (s_serial_mirror && !s_mirror_altscreen) {
            shell_uart_console_write_text("\x1b[?1049h\x1b[H");
            s_mirror_altscreen = true;
        }
    } else if (s_mirror_altscreen) {
        shell_uart_console_write_text("\x1b[?1049l");
        s_mirror_altscreen = false;
    }
}

void tui_set_serial_mirror(bool enabled)
{
    if (enabled && !s_serial_mirror) {
        s_serial_mirror = true;
        if (tui_is_fullscreen()) {
            /* The app already owns the screen: join it on the alternate
             * screen instead of clearing the transcript away. */
            tui_mirror_altscreen_set(true);
        } else {
            /* Start from a known screen so stale terminal content cannot mix
             * with the mirrored grid. */
            shell_uart_console_write_text("\x1b[2J\x1b[H");
        }
    } else if (!enabled) {
        tui_mirror_altscreen_set(false);
        s_serial_mirror = false;
    }
}

bool tui_get_serial_mirror(void)
{
    return s_serial_mirror;
}

static void tui_mirror_rows(const tui_dirty_t *dirty)
{
    size_t cap;
    char *line;

    if (!s_serial_mirror || shell_uart_console_rx_is_suspended() ||
        dirty == NULL || (!dirty->any && !s_mirror_repaint_all)) {
        return;
    }
    bool repaint_all = s_mirror_repaint_all;

    s_mirror_repaint_all = false;
    /* Worst case per cell: two 19-byte true-colour SGRs + a 3-byte glyph. */
    cap = (size_t)s_cols * 48u + 64u;
    line = p4heap_alloc_psram(cap);
    if (line == NULL) {
        return;
    }
    for (int row = (repaint_all ? 1 : dirty->min_row);
         row <= (repaint_all ? s_rows : dirty->max_row) && row <= s_rows; row++) {
        size_t pos = 0;
        int last_fg = -1;
        int last_bg = -1;

        if (row < 1) {
            continue;
        }
        pos += (size_t)snprintf(line + pos, cap - pos, "\x1b[%d;1H\x1b[0m", row);
        for (int col = 1; col <= s_cols && pos + 48 < cap; col++) {
            const tui_cell_t *cell = tui_frame_cell(&s_frame, col, row);
            size_t l;

            if (cell == NULL) {
                break;
            }
            if ((int)cell->fg != last_fg || (int)cell->bg != last_bg) {
                uint32_t fg = tui_dos_color_rgb(cell->fg);
                uint32_t bg = tui_dos_color_rgb(cell->bg);

                pos += (size_t)snprintf(line + pos, cap - pos,
                                        "\x1b[38;2;%u;%u;%um\x1b[48;2;%u;%u;%um",
                                        (unsigned)((fg >> 16) & 0xFF), (unsigned)((fg >> 8) & 0xFF),
                                        (unsigned)(fg & 0xFF),
                                        (unsigned)((bg >> 16) & 0xFF), (unsigned)((bg >> 8) & 0xFF),
                                        (unsigned)(bg & 0xFF));
                last_fg = cell->fg;
                last_bg = cell->bg;
                if (pos + 8 >= cap) {
                    break;
                }
            }
            l = strlen(cell->utf8);
            if (l > sizeof(cell->utf8) - 1) {
                l = sizeof(cell->utf8) - 1;
            }
            if (pos + l + 8 >= cap) {
                break;
            }
            memcpy(line + pos, cell->utf8, l);
            pos += l;
        }
        (void)snprintf(line + pos, cap - pos, "\x1b[0m\x1b[K");
        shell_uart_console_write_text(line);
    }
    p4heap_free(line);
}

void tui_flush(void)
{
    size_t cap;
    char *buf;
    tui_dirty_t dirty;

    if (!s_cells || !s_tui_label || !tui_frame_valid(&s_frame)) return;
    /* The app switcher is transient: only its box region was overwritten, so
     * the next REAL app frame restores that region from the pre-overlay copy
     * (and only if the app has not already drawn there). Cells outside the
     * box were never touched by the overlay and are left alone. */
    if (s_switcher_live && !s_in_switcher_render && tui_switcher_untouched()) {
        int last_col = s_cols < 71 ? s_cols : 71;
        int last_row = s_rows < 21 ? s_rows : 21;

        for (int row = 3; row <= last_row; row++) {
            for (int col = 8; col <= last_col; col++) {
                size_t at = (size_t)(row - 1) * s_cols + (size_t)(col - 1);

                s_cells[at] = s_switcher_snapshot[at];
            }
        }
    }
    if (s_switcher_live && !s_in_switcher_render) {
        s_switcher_live = false;
        if (s_switcher_snapshot != NULL) {
            heap_caps_free(s_switcher_snapshot);
            s_switcher_snapshot = NULL;
        }
        if (s_switcher_overlay != NULL) {
            heap_caps_free(s_switcher_overlay);
            s_switcher_overlay = NULL;
        }
    }
    /* Double buffer: diff presented vs working FIRST. A clean frame costs no
     * markup rebuild and no LVGL text set - one present is simply skipped. */
    dirty = tui_frame_diff(&s_frame);
    if (!dirty.any) {
        gfx_frame_stats_sample(&s_tui_stats, (uint64_t)esp_timer_get_time());
        return;
    }
    cap = tui_frame_markup_cap(&s_frame);
    buf = p4heap_alloc_psram(cap);
    if (!buf) return;
    /* ONE cell renderer produces the whole label payload. tui_flush remains
     * the only LVGL path: exactly one lv_label_set_text per presented frame. */
    (void)tui_frame_render_full(&s_frame, buf, cap);
    lvgl_port_lock(0);
    lv_label_set_text(s_tui_label, buf);
    tui_title_sync();
    lvgl_port_unlock();
    heap_caps_free(buf);
    tui_frame_commit(&s_frame);
    tui_mirror_rows(&dirty);
    /* Present point for the TUI frame-pacing stats (`tui stats`). */
    gfx_frame_stats_sample(&s_tui_stats, (uint64_t)esp_timer_get_time());
}

/* Live-frame bridge: the pure renderer/seam lives in tui_frame.h, the live
 * storage stays here. Reported by the new `tui frame` verb. */
const tui_frame_t *tui_live_frame(void)
{
    return &s_frame;
}

tui_dirty_t tui_live_frame_dirty(void)
{
    return tui_frame_diff(&s_frame);
}

void tui_draw_sprite(int x, int y, int w, int h, const gfx_surface_t *img)
{
    if (!tui_frame_valid(&s_frame)) return;
    tui_frame_draw_sprite(&s_frame, x, y, w, h, img);
}

void tui_print_rgb(int col, int row, const char *text,
                   uint32_t fg_rgb, uint32_t bg_rgb, bool has_bg)
{
    if (text == NULL || !tui_frame_valid(&s_frame)) return;
    for (const char *p = text; *p != '\0'; p++) {
        char ch[2];

        ch[0] = *p;
        ch[1] = '\0';
        tui_frame_set_rgb(&s_frame, col++, row, ch, fg_rgb, bg_rgb, has_bg, 0);
    }
}

/* Sync the title-bg overlay with the armed band. Runs with the LVGL lock
 * held (from tui_flush). Reads the band text back from the cells so the
 * overlay can never disagree with the grid, positions it over the exact
 * cells with the same font metrics, and hides it whenever anything is
 * off (no bound font, stale rect, default bg). */
static void tui_title_sync(void)
{
    char text[512];
    size_t tpos = 0;
    int c;
    int cell_w;
    int cell_h;
    lv_coord_t gx;
    lv_coord_t gy;
    uint32_t fg_rgb;
    uint32_t bg_rgb;

    if (!s_title_visible || s_bound_cell == NULL ||
        s_title_row < 1 || s_title_row > s_rows ||
        s_title_col < 1 || s_title_col > s_cols || s_title_len <= 0) {
        if (s_title_label != NULL) {
            lv_obj_set_hidden(s_title_label, true);
        }
        return;
    }
    if (s_title_col + s_title_len - 1 > s_cols) {
        s_title_visible = false;
        if (s_title_label != NULL) {
            lv_obj_set_hidden(s_title_label, true);
        }
        return;
    }
    cell_w = s_bound_cell->cell_w;
    cell_h = s_bound_cell->cell_h;
    if (cell_w <= 0 || cell_h <= 0) {
        return;
    }
    for (c = 0; c < s_title_len; c++) {
        tui_cell_t *cell = cell_at(s_title_row, s_title_col + c);
        size_t n = strlen(cell->utf8);

        if (tpos + n + 1 >= sizeof(text)) {
            break;
        }
        memcpy(text + tpos, cell->utf8, n);
        tpos += n;
    }
    text[tpos] = '\0';
    if (s_title_label == NULL) {
        s_title_label = lv_label_create(s_tui_container);
        if (s_title_label == NULL) {
            return;
        }
        lv_obj_set_style_pad_all(s_title_label, 0, 0);
        lv_obj_set_style_border_width(s_title_label, 0, 0);
    }
    fg_rgb = (s_title_fg < 16) ? ansi_get_palette_color((ansi_color_index_t)s_title_fg)
                               : ansi_get_default_fg();
    bg_rgb = (s_title_bg < 16) ? ansi_get_palette_color((ansi_color_index_t)s_title_bg)
                               : ansi_get_default_bg();
    if (fg_rgb == 0 && s_title_fg != 0) {
        fg_rgb = ansi_get_palette_color(ANSI_COLOR_WHITE);
    }
    if (bg_rgb == 0 && s_title_bg != 0) {
        bg_rgb = ansi_get_palette_color(ANSI_COLOR_BLACK);
    }
    gx = lv_obj_get_x(s_tui_label);
    gy = lv_obj_get_y(s_tui_label);
    lv_obj_set_style_text_font(s_title_label, s_bound_cell->font, 0);
    lv_obj_set_style_text_letter_space(s_title_label, 0, 0);
    lv_obj_set_style_text_line_space(s_title_label, 0, 0);
    lv_obj_set_style_text_color(s_title_label, lv_color_hex(fg_rgb), 0);
    lv_obj_set_style_bg_color(s_title_label, lv_color_hex(bg_rgb), 0);
    lv_obj_set_style_bg_opa(s_title_label, LV_OPA_COVER, 0);
    lv_label_set_text(s_title_label, text);
    lv_obj_set_size(s_title_label, (lv_coord_t)(s_title_len * cell_w),
                    (lv_coord_t)cell_h);
    lv_obj_set_pos(s_title_label, (lv_coord_t)(gx + (s_title_col - 1) * cell_w),
                    (lv_coord_t)(gy + (s_title_row - 1) * cell_h));
    lv_obj_set_hidden(s_title_label, false);
}

void tui_refresh_surface(void)
{
    if (!s_active) return;
    lvgl_port_lock(0);
    windows_refresh_tui_surface();
    lvgl_port_unlock();
    tui_flush();
}

void tui_hide_for_modal(void)
{
    if (!s_active || !s_tui_label) return;
    lvgl_port_lock(0);
    lv_obj_set_hidden(s_tui_label, true);
    if (s_title_label != NULL) {
        lv_obj_set_hidden(s_title_label, true);
    }
    lvgl_port_unlock();
}

void tui_show_after_modal(void)
{
    if (!s_active || !s_tui_label) return;
    lvgl_port_lock(0);
    lv_obj_set_hidden(s_tui_label, false);
    if (s_title_label != NULL && s_title_visible) {
        lv_obj_set_hidden(s_title_label, false);
    }
    lvgl_port_unlock();
    tui_flush();
}

void tui_enter_fullscreen(void)
{
    lvgl_port_lock(0);
    windows_set_fullscreen(true);
    if (!s_active) {
        lvgl_port_unlock();
        tui_init();
        lvgl_port_lock(0);
        windows_set_fullscreen(true);
    }
    windows_refresh_tui_surface();
    lvgl_port_unlock();
    /* The alternate screen starts blank, so the next flush must repaint every
     * row, not just the dirty ones. */
    s_mirror_repaint_all = true;
    tui_mirror_altscreen_set(true);
    tui_flush();
}

void tui_exit_fullscreen(void)
{
    lvgl_port_lock(0);
    windows_set_fullscreen(false);
    lvgl_port_unlock();
    if (s_active) tui_flush();
    /* Restore the transcript screen only after the last mirrored frame: the
     * final flush must not land on the user's scrollback. */
    tui_mirror_altscreen_set(false);
}

bool tui_is_fullscreen(void)
{
    return windows_is_fullscreen();
}

/* ========================================================================
 * Self-test (pure, headless-safe): palette spec, glyph coverage, metrics.
 * `tui selftest` reports these; the unit tests drive the same helpers.
 * ======================================================================== */

void tui_bound_cell_info(int *cell_w_out, int *cell_h_out, int *index_out)
{
    if (cell_w_out != NULL) {
        *cell_w_out = (s_bound_cell != NULL) ? s_bound_cell->cell_w : 0;
    }
    if (cell_h_out != NULL) {
        *cell_h_out = (s_bound_cell != NULL) ? s_bound_cell->cell_h : 0;
    }
    if (index_out != NULL) {
        *index_out = (s_bound_cell != NULL)
            ? (int)(s_bound_cell - tui_font_cells) : -1;
    }
}

int tui_selftest_palette(const char **fail_name_out)
{
    int fails = 0;
    int i;
    int j;

    if (fail_name_out != NULL) {
        *fail_name_out = NULL;
    }
    for (i = 0; i < TUI_BOX_SPEC_COUNT; i++) {
        uint32_t cp = 0;
        size_t len = 0;
        size_t raw;

        /* Decodes to exactly one codepoint, and it is the specified one. */
        if (!shell_utf8_decode(s_box_spec[i].bytes, strlen(s_box_spec[i].bytes),
                               &cp, &len) ||
            cp != s_box_spec[i].cp) {
            fails++;
            if (fail_name_out != NULL && *fail_name_out == NULL) {
                *fail_name_out = s_box_spec[i].name;
            }
            continue;
        }
        raw = strlen(s_box_spec[i].bytes);
        if (len == 0 || len != raw) {
            fails++;
            if (fail_name_out != NULL && *fail_name_out == NULL) {
                *fail_name_out = s_box_spec[i].name;
            }
            continue;
        }
        /* No two macros may share a byte sequence (the X2==T2 class). */
        for (j = 0; j < i; j++) {
            if (strcmp(s_box_spec[i].bytes, s_box_spec[j].bytes) == 0) {
                fails++;
                if (fail_name_out != NULL && *fail_name_out == NULL) {
                    *fail_name_out = s_box_spec[i].name;
                }
                break;
            }
        }
    }
    return fails;
}

int tui_selftest_coverage(const char **fail_name_out)
{
    int fails = 0;
    int f;
    int i;

    if (fail_name_out != NULL) {
        *fail_name_out = NULL;
    }
    for (f = 0; f < tui_font_cell_count; f++) {
        const lv_font_t *font = tui_font_cells[f].font;
        /* lv_font_get_glyph_dsc reports advance in whole pixels (the 1/16
         * table units are rounded down), so a full-cell glyph advances
         * exactly one cell width. */
        int expect_adv = tui_font_cells[f].cell_w;

        if (font == NULL) {
            fails++;
            continue;
        }
        for (i = 0; i < TUI_BOX_SPEC_COUNT; i++) {
            lv_font_glyph_dsc_t dsc;
            uint32_t cp = s_box_spec[i].cp;

            /* Only box-drawing codepoints need full-cell glyphs. */
            if (cp < 0x2500 || cp > 0x257F) {
                continue;
            }
            memset(&dsc, 0, sizeof(dsc));
            if (!lv_font_get_glyph_dsc(font, &dsc, cp, 0) ||
                dsc.resolved_font != font ||
                dsc.adv_w != (uint16_t)expect_adv) {
                fails++;
                if (fail_name_out != NULL && *fail_name_out == NULL) {
                    *fail_name_out = s_box_spec[i].name;
                }
            }
        }
    }
    return fails;
}

int tui_selftest_metrics(const char **fail_name_out)
{
    int fails = 0;
    int f;

    if (fail_name_out != NULL) {
        *fail_name_out = NULL;
    }
    for (f = 0; f < tui_font_cell_count; f++) {
        const lv_font_t *font = tui_font_cells[f].font;

        if (font == NULL || font->line_height != tui_font_cells[f].cell_h) {
            fails++;
            if (fail_name_out != NULL && *fail_name_out == NULL) {
                *fail_name_out = "metrics";
            }
        }
    }
    return fails;
}

int tui_selftest_check(const char **fail_name_out)
{
    const char *name = NULL;
    int fails;

    fails = tui_selftest_palette(&name);
    if (fails == 0) {
        fails += tui_selftest_coverage(&name);
    }
    if (fails == 0) {
        fails += tui_selftest_metrics(&name);
    }
    if (fail_name_out != NULL) {
        *fail_name_out = name;
    }
    return fails;
}

void tui_viewport_init(int page_rows)
{
    if (page_rows <= 0) page_rows = P4_CONFIG_TUI_PAGE_ROWS;
    /* The page buffer is this TU's storage; the snapshot model only sees it
     * through the accessor. Registered here too because the browser drives the
     * viewport without necessarily entering TUI mode. */
    tui_page_shot_set_view(&s_page_shot_view, NULL);
    s_page_rows = page_rows;
    /* Free any previous page first: the browser re-inits per load, so an
     * unconditional alloc would leak a full page (80x200 cells) every fetch. */
    if (s_page != NULL) {
        heap_caps_free(s_page);
        s_page = NULL;
    }
    size_t bytes = (size_t)s_cols * (size_t)s_page_rows * sizeof(tui_cell_t);
    s_page = p4heap_alloc_psram(bytes);
    if (s_page) memset(s_page, 0, bytes);
    s_scroll_offset = 0;
    s_link_count = 0;
    memset(s_links, 0, sizeof(s_links));
    s_address_bar[0] = '\0';
    s_status_bar[0] = '\0';
}

void tui_viewport_scroll_to(int row)
{
    if (s_page_rows <= 0) return;
    if (row < 0) row = 0;
    int max_offset = s_page_rows - s_rows;
    if (max_offset < 0) max_offset = 0;
    if (row > max_offset) row = max_offset;
    s_scroll_offset = row;
}

void tui_viewport_scroll_by(int delta)
{
    tui_viewport_scroll_to(s_scroll_offset + delta);
}

int tui_viewport_get_offset(void)
{
    return s_scroll_offset;
}

int tui_viewport_get_page_rows(void)
{
    return s_page_rows;
}

/* ==== Page snapshots (the browser back/forward cache) ====
 * The blob model (layout, alignment, shape validation, allocation) lives in
 * tui_page_shot.c, which is hardware-free: it reads and writes this TU's page
 * only through the page-shot view accessor above. Nothing about the snapshot
 * format is implemented here any more. */

void tui_page_set_cell(int col, int row, const char *utf8, uint8_t fg, uint8_t bg, uint8_t attr)
{
    if (!s_page || col < 1 || col > s_cols || row < 1 || row > s_page_rows) return;
    tui_cell_t *cell = &s_page[(row - 1) * s_cols + (col - 1)];
    tui_cell_set(cell, utf8, fg, bg);
    cell->attr = attr;
}

bool tui_page_get_cell(int col, int row, char *utf8_out, size_t out_size,
                       uint8_t *fg_out, uint8_t *bg_out, uint8_t *attr_out)
{
    if (utf8_out == NULL || out_size == 0) {
        return false;
    }
    utf8_out[0] = '\0';
    if (!s_page || col < 1 || col > s_cols || row < 1 || row > s_page_rows) {
        return false;
    }
    const tui_cell_t *cell = &s_page[(row - 1) * s_cols + (col - 1)];
    snprintf(utf8_out, out_size, "%s", cell->utf8);
    if (fg_out) *fg_out = cell->fg;
    if (bg_out) *bg_out = cell->bg;
    if (attr_out) *attr_out = cell->attr;
    return true;
}

void tui_page_clear(void)
{
    if (!s_page) return;
    if (s_active && lvgl_port_lock(0)) {
        tui_bg_clear();
        lvgl_port_unlock();
    }
    memset(s_page, 0, (size_t)s_cols * (size_t)s_page_rows * sizeof(tui_cell_t));
    s_scroll_offset = 0;
    s_link_count = 0;
    memset(s_links, 0, sizeof(s_links));
}
/** Page-cell provider for the shared selection core: one rune of the live page
 *  at screen cell (row, col). Out-of-page cells answer blank, exactly as the
 *  old inline copy did. */
static bool tui_selection_cell(void *ctx, int row, int col,
                               char *out, size_t out_size)
{
    uint8_t fg = 0;
    uint8_t bg = 0;
    uint8_t attr = 0;

    (void)ctx;
    if (out == NULL || out_size < 2) {
        return false;
    }
    if (!tui_page_get_cell(col, s_scroll_offset + row, out, out_size,
                           &fg, &bg, &attr)) {
        return false;
    }
    if (out[0] == '\0') {
        out[0] = ' ';
        out[1] = '\0';
    }
    return true;
}

bool tui_selection_copy(void)
{
    sel_bounds_t bounds;

    if (!s_selecting || s_tui_label == NULL) {
        return false;
    }
    sel_range_bounds(&s_sel, &bounds);
    if (!sel_copy_cells(tui_selection_cell, NULL, &bounds)) {
        tui_selection_clear();
        return false;
    }
    tui_selection_clear();
    return true;
}

void tui_selection_clear(void)
{
    s_selecting = false;
    tui_sel_rects_clear();
}

void tui_page_render(void)
{
    if (!s_page || !s_cells) return;
    for (int r = 1; r <= s_rows; r++) {
        int page_row = s_scroll_offset + r;
        if (page_row < 1 || page_row > s_page_rows) {
            for (int c = 1; c <= s_cols; c++) {
                tui_cell_t *cell = cell_at(r, c);
                tui_cell_set(cell, " ", s_def_fg, s_def_bg);
            }
            continue;
        }
        for (int c = 1; c <= s_cols; c++) {
            tui_cell_t *src = &s_page[(page_row - 1) * s_cols + (c - 1)];
            tui_cell_t *dst = cell_at(r, c);
            *dst = *src;
        }
    }
}

void tui_set_link_callback(void (*callback)(const char *url))
{
    s_link_cb = callback;
}

void tui_link_register(int x, int y, int w, int h, const char *url)
{
    if (s_link_count >= TUI_MAX_LINKS || !url) return;
    tui_link_t *link = &s_links[s_link_count++];
    link->x = x;
    link->y = y;
    link->w = w;
    link->h = h;
    strncpy(link->url, url, TUI_URL_MAX - 1);
    link->url[TUI_URL_MAX - 1] = '\0';
}

bool tui_link_hit_test(int x, int y, const char **url_out)
{
    for (int i = 0; i < s_link_count; i++) {
        tui_link_t *link = &s_links[i];
        if (x >= link->x && x < link->x + link->w &&
            y >= link->y && y < link->y + link->h) {
            if (url_out) *url_out = link->url;
            return true;
        }
    }
    return false;
}

int tui_link_count(void)
{
    return s_link_count;
}

const char *tui_link_command_at(int index)
{
    if (index < 0 || index >= s_link_count) {
        return NULL;
    }
    return s_links[index].url;
}

void tui_link_clear(void)
{
    s_link_count = 0;
    memset(s_links, 0, sizeof(s_links));
}

/** Paint one full-width bar row: one UTF-8 codepoint per terminal cell. */
static void tui_bar_render_row(int row, const char *text)
{
    int max_cols;
    int col = 1;

    if (!s_cells) return;
    for (int c = 1; c <= s_cols; c++) {
        tui_cell_set(cell_at(row, c), " ", 16, 16);
    }
    if (text == NULL || s_cols <= 2) return;
    max_cols = s_cols - 2;
    for (const char *p = text; *p != '\0' && col <= max_cols; ) {
        char tmp[5] = {0};
        size_t len = 0;

        if (!shell_utf8_decode(p, strlen(p), NULL, &len) ||
            len == 0 || len >= sizeof(tmp)) {
            len = 1;
        }
        memcpy(tmp, p, len);
        tmp[len] = '\0';
        tui_cell_set(cell_at(row, col), tmp, 16, 16);
        p += len;
        col++;
    }
}

void tui_address_bar_set(const char *text)
{
    if (text) {
        strncpy(s_address_bar, text, sizeof(s_address_bar) - 1);
        s_address_bar[sizeof(s_address_bar) - 1] = '\0';
    }
}

void tui_address_bar_render(void)
{
    tui_bar_render_row(1, s_address_bar);
}

void tui_status_bar_set(const char *text)
{
    if (text) {
        strncpy(s_status_bar, text, sizeof(s_status_bar) - 1);
        s_status_bar[sizeof(s_status_bar) - 1] = '\0';
    }
}

void tui_status_bar_render(void)
{
    tui_bar_render_row(s_rows, s_status_bar);
}
