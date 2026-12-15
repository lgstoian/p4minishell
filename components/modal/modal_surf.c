/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file modal_surf.c
 * @brief Native modal surfaces for batch apps: dialog, list, ask, filebrowser, viewer, hexview.
 *
 * All surfaces run on the shared modal runtime (modal.c) and take over the
 * transcript region via windows_enter_editor_mode(). The pixel rect follows
 * the live transcript region (rotation / keyboard) so every surface fills
 * exactly the same space as the shell.
 */

#include "modal_surf.h"
#include "modal.h"
#include "windows.h"
#include "selection.h"
#include "markdown.h"
#include "html.h"
#include "dom_xml.h"
#include "filetype.h"
#include "gfx.h"
#include "imgdec.h"
#include "vga_adapter.h"
#include "theme.h"
#include "shell.h"
#include "shell_debug.h"
#include "strutil.h"
#include "keyboard.h"
#include "storage.h"
#include "p4minishell_config.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "freertos/event_groups.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <dirent.h>
#include <sys/stat.h>
#include <strings.h>

#define SURF_TAG "modal_surf"

/* ---- Shared helpers ---- */

/* modal_parse_timeout_arg() / modal_parse_var_arg() live in modal_args.c: pure
 * option parsing shared with the batch verbs (`lock`/`wait`), kept out of this
 * LVGL-coupled file so the host lane can link them. */

static void surf_request_close(EventGroupHandle_t eg)
{
    if (eg) xEventGroupSetBits(eg, MODAL_EVENT_CLOSE_REQUEST);
}

static void surf_timeout_cb(TimerHandle_t timer)
{
    EventGroupHandle_t eg = (EventGroupHandle_t)pvTimerGetTimerID(timer);
    surf_request_close(eg);
}

/* Opt-in modal transparency (see modal_surf.h). The shell applies an app's
 * APPINFO values before the app runs and restores 255/0 afterwards, so no
 * surface needs its own copy of the setting. */
static uint8_t s_panel_alpha = 255;
static uint8_t s_scrim_alpha = 0;

/* The container/scrim of the surface that is currently open, so a runtime
 * rotation can resize them in place. Set by surf_create_container() and
 * validated through lv_obj_is_valid() (a close deletes them). */
static lv_obj_t *s_active_panel = NULL;
static lv_obj_t *s_active_scrim = NULL;

/**
 * Forget the active panel when its surface deletes it.
 *
 * surf_reflow() re-applies that panel after a rotation, so the pointer must
 * never outlive the object: a rotation landing between one surface's close
 * (which deletes the panel) and the next surface's open used to make reflow
 * test freed memory with lv_obj_is_valid(), faulting inside
 * lv_obj_is_in_widget_tree (the Tab5 `dialog` + rotate crash).
 */
static void surf_panel_closed(lv_obj_t *panel)
{
    if (panel != NULL && panel == s_active_panel) {
        s_active_panel = NULL;
        s_active_scrim = NULL;
    }
}

void modal_surf_set_alpha(uint8_t panel_alpha, uint8_t scrim_alpha)
{
    s_panel_alpha = panel_alpha;
    s_scrim_alpha = scrim_alpha;
}

void modal_surf_get_alpha(uint8_t *panel_alpha, uint8_t *scrim_alpha)
{
    if (panel_alpha) *panel_alpha = s_panel_alpha;
    if (scrim_alpha) *scrim_alpha = s_scrim_alpha;
}

static lv_obj_t *surf_create_container(lv_obj_t *parent)
{
    lv_obj_t *c;
    lv_coord_t surface_h;
    lv_coord_t surface_w;

    /* One modal seam for the trace model: every ready-made surface passes
     * through this helper, so a single trace line covers the layer. */
    shell_record_tracef("modal", "surface container opened");

    /* Every ready-made modal opens with the on-screen keyboard back in the
     * letters page, regardless of what page the shell left it on. (The editor
     * is deliberately not routed through this helper; it owns the Nav page.) */
    keyboard_set_mode(KEYBOARD_MODE_TEXT_LOWER);

    surface_w = lv_obj_get_content_width(parent);
    surface_h = lv_obj_get_content_height(parent);

    /* Backdrop scrim: a black rectangle exactly under the panel, at the same
     * content origin, so a translucent panel reveals a dimmed page rather than
     * the raw transcript. IGNORE_LAYOUT keeps the parent's flex untouched. */
    if (s_scrim_alpha > 0 && surface_w > 0 && surface_h > 0) {
        lv_obj_t *scrim = lv_obj_create(parent);

        if (scrim != NULL) {
            lv_obj_remove_style_all(scrim);
            lv_obj_set_size(scrim, surface_w, surface_h);
            lv_obj_set_pos(scrim, 0, 0);
            lv_obj_set_ignore_layout(scrim, true);
            lv_obj_set_scrollable(scrim, false);
            lv_obj_set_clickable(scrim, false);
            lv_obj_set_style_bg_color(scrim, lv_color_black(), 0);
            lv_obj_set_style_bg_opa(scrim, (lv_opa_t)s_scrim_alpha, 0);
            lv_obj_set_style_radius(scrim, 0, 0);
            lv_obj_set_style_border_width(scrim, 0, 0);
            lv_obj_set_style_pad_all(scrim, 0, 0);
            s_active_scrim = scrim;
        }
    }

    c = lv_obj_create(parent);
    lv_obj_set_width(c, LV_PCT(100));
    /* Bound the panel to the VISIBLE surface height. `LV_PCT(100)` resolves
     * against the parent's scrollable CONTENT height, which includes the whole
     * transcript; with a tall scrollback the panel became far taller than the
     * screen and `lv_obj_scroll_to_view` could only show a sliver of it, so the
     * panel appeared above the viewport (V1). Use the parent's CONTENT height
     * (minus its padding) so the panel fits exactly inside the transcript slot
     * and is not itself clipped. */
    surface_h = lv_obj_get_content_height(parent);
    lv_obj_set_height(c, surface_h > 0 ? surface_h : LV_PCT(100));
    lv_obj_set_style_pad_all(c, 8, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(theme_current()->bg_transcript), 0);
    lv_obj_set_style_bg_opa(c, (lv_opa_t)s_panel_alpha, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(theme_current()->modal_panel_border), 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_gap(c, 6, 0);
    /* The modal surface is the (scrollable) transcript container and the panel
     * is placed at its content origin. If the shell transcript was scrolled to
     * its newest output, that origin is above the viewport, so pin the
     * container to the panel (y = 0) instead of relying on
     * lv_obj_scroll_to_view, which does not settle reliably across the layout
     * passes that follow (V1). */
    lv_obj_update_layout(parent);
    lv_obj_scroll_to_y(parent, lv_obj_get_y(c), LV_ANIM_OFF);
    s_active_panel = c;
    return c;
}

/**
 * Re-apply the open surface's panel to the live transcript rect after a
 * rotation/resolution change. Runs on the command worker (the modal runtime's
 * reflow hook); takes the port lock. The panel was created by
 * surf_create_container(), which is the one sizing implementation.
 */
static void surf_reflow(void *ctx)
{
    lv_obj_t *parent;
    lv_coord_t w;
    lv_coord_t h;

    (void)ctx;
    if (s_active_panel == NULL || !lv_obj_is_valid(s_active_panel)) {
        s_active_panel = NULL;
        s_active_scrim = NULL;
        return;
    }
    if (!lvgl_port_lock(0)) {
        return;
    }
    parent = lv_obj_get_parent(s_active_panel);
    if (parent != NULL) {
        w = lv_obj_get_content_width(parent);
        h = lv_obj_get_content_height(parent);
        lv_obj_set_width(s_active_panel, LV_PCT(100));
        if (h > 0) {
            lv_obj_set_height(s_active_panel, h);
        }
        if (s_active_scrim != NULL && lv_obj_is_valid(s_active_scrim) && w > 0 && h > 0) {
            lv_obj_set_size(s_active_scrim, w, h);
            lv_obj_set_pos(s_active_scrim, 0, 0);
        }
        lv_obj_update_layout(parent);
        lv_obj_scroll_to_y(parent, lv_obj_get_y(s_active_panel), LV_ANIM_OFF);
    }
    lvgl_port_unlock();
}

static lv_obj_t *surf_create_title(lv_obj_t *parent, const char *title)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, title ? title : "");
    lv_obj_set_width(lbl, LV_PCT(100));
    lv_obj_set_style_text_color(lbl, lv_color_hex(theme_current()->modal_title), 0);
    /* UI role: titles are flex-laid-out, never cell-measured. */
    lv_obj_set_style_text_font(lbl, windows_get_ui_font(), 0);
    return lbl;
}

static lv_obj_t *surf_create_button(lv_obj_t *parent, const char *label)
{
    const theme_t *th = theme_current();
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, label ? label : "");
    /* Theme the button instead of LVGL's default green so the modal chrome
     * matches the active theme (V4). */
    lv_obj_set_style_bg_color(btn, lv_color_hex(th->text), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn, 0, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(th->modal_panel_border), 0);
    lv_obj_set_style_border_width(btn, 1, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(th->bg_transcript), 0);
    lv_obj_center(lbl);
    return btn;
}

/** Paint one list row with the active theme. Rows use the panel background
 * with a themed border; the selected row inverts to the accent colour so the
 * keyboard/joystick selection is always visible (V4). */
static void surf_style_item(lv_obj_t *btn, lv_obj_t *lbl, bool selected)
{
    const theme_t *th = theme_current();
    uint32_t bg = selected ? th->text : th->bg_input_row;
    uint32_t fg = selected ? th->bg_transcript : th->text_body;
    uint32_t bd = selected ? th->text : th->modal_panel_border;

    if (btn == NULL) {
        return;
    }
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(btn, lv_color_hex(bd), 0);
    lv_obj_set_style_border_width(btn, selected ? 2 : 1, 0);
    lv_obj_set_style_radius(btn, 0, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_text_color(btn, lv_color_hex(fg), 0);
    if (lbl != NULL) {
        lv_obj_set_style_text_color(lbl, lv_color_hex(fg), 0);
    }
}

/** Theme a modal list container (the inner scroll box shared by `list` and
 * `browse`): panel background, themed border, body text. */
static void surf_style_list_container(lv_obj_t *list)
{
    const theme_t *th = theme_current();

    if (list == NULL) {
        return;
    }
    lv_obj_set_style_bg_color(list, lv_color_hex(th->bg_transcript), 0);
    lv_obj_set_style_bg_opa(list, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(list, lv_color_hex(th->modal_panel_border), 0);
    lv_obj_set_style_border_width(list, 1, 0);
    lv_obj_set_style_radius(list, 0, 0);
    lv_obj_set_style_text_color(list, lv_color_hex(th->text_body), 0);
}

/** Themed display readout used by keypad/picker surfaces. */
static lv_obj_t *surf_create_display(lv_obj_t *parent, const char *text)
{
    const theme_t *th = theme_current();
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_t *lbl = lv_label_create(box);

    lv_obj_set_width(box, LV_PCT(100));
    lv_obj_set_height(box, LV_SIZE_CONTENT);
    lv_obj_set_scrollable(box, false);
    lv_obj_set_style_bg_color(box, lv_color_hex(th->bg_input_row), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(box, lv_color_hex(th->text), 0);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_radius(box, 0, 0);
    lv_obj_set_style_pad_hor(box, 10, 0);
    lv_obj_set_style_pad_ver(box, 8, 0);
    lv_label_set_text(lbl, text != NULL ? text : "");
    lv_obj_set_width(lbl, LV_PCT(100));
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(lbl, lv_color_hex(th->text), 0);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_RIGHT, 0);
    return box;
}

/** Muted status/hint line below a modal grid. */
static lv_obj_t *surf_create_status(lv_obj_t *parent, const char *text,
                                    uint32_t color)
{
    lv_obj_t *lbl = lv_label_create(parent);

    lv_label_set_text(lbl, text != NULL ? text : "");
    lv_obj_set_width(lbl, LV_PCT(100));
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(lbl, lv_color_hex(color), 0);
    return lbl;
}

/** Flex-wrap tile container shared by list menus and the picker keypad. The
 * buttons are direct children so index -> child lookup stays O(1). */
static lv_obj_t *surf_create_tile_grid(lv_obj_t *parent)
{
    const theme_t *th = theme_current();
    lv_obj_t *grid = lv_obj_create(parent);

    lv_obj_set_width(grid, LV_PCT(100));
    lv_obj_set_flex_grow(grid, 1);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_all(grid, 6, 0);
    lv_obj_set_style_pad_row(grid, 6, 0);
    lv_obj_set_style_pad_column(grid, 6, 0);
    lv_obj_set_style_bg_color(grid, lv_color_hex(th->bg_transcript), 0);
    lv_obj_set_style_bg_opa(grid, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(grid, lv_color_hex(th->modal_panel_border), 0);
    lv_obj_set_style_border_width(grid, 1, 0);
    lv_obj_set_style_radius(grid, 0, 0);
    lv_obj_set_style_text_color(grid, lv_color_hex(th->text_body), 0);
    return grid;
}

/** One equal-width tile button in a `cols`-column grid. */
static lv_obj_t *surf_create_tile(lv_obj_t *grid, const char *label, int index,
                                  int cols, bool numbered)
{
    char buf[220];
    int pct;
    lv_obj_t *btn;
    lv_obj_t *lbl;

    if (cols < 1) cols = 1;
    if (cols > 6) cols = 6;
    if (numbered) {
        snprintf(buf, sizeof(buf), "%d. %s", index + 1, label != NULL ? label : "");
    } else {
        snprintf(buf, sizeof(buf), "%s", label != NULL ? label : "");
    }
    pct = (cols > 1) ? (100 / cols) - 2 : 100;
    if (pct < 10) pct = 10;
    btn = lv_btn_create(grid);
    lbl = lv_label_create(btn);
    lv_obj_set_width(btn, LV_PCT(pct));
    lv_obj_set_height(btn, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(btn, 8, 0);
    lv_obj_set_style_pad_ver(btn, 10, 0);
    lv_label_set_text(lbl, buf);
    lv_obj_set_width(lbl, LV_PCT(100));
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    surf_style_item(btn, lbl, false);
    return btn;
}

/** Theme a modal text field (`ask`, `form`): input background, body text, and
 * a themed border instead of LVGL's default white field (V4). */
static void surf_style_textarea(lv_obj_t *ta)
{
    const theme_t *th = theme_current();

    if (ta == NULL) {
        return;
    }
    lv_obj_set_style_bg_color(ta, lv_color_hex(th->bg_input_row), 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(th->text_body), 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(th->modal_panel_border), 0);
    lv_obj_set_style_border_width(ta, 1, 0);
    lv_obj_set_style_radius(ta, 0, 0);
}

/* ========================================================================
 * TEXT SELECTION (the pager surfaces: viewer, hexview)
 * ========================================================================
 * Both pagers are an lv_textarea holding the whole document, so the text model
 * is the label's text and the geometry is LVGL's: lv_label_get_letter_on()
 * turns a touch point into a character index (wrap, alignment and font metrics
 * included) and the label's own text selection paints the highlight. Copying
 * goes through the shared selection core (components/selection), so a pager
 * selection lands in the same clipboard as a TUI page or transcript selection.
 *
 * Gesture, matching the other surfaces: long-press arms a character range,
 * dragging extends it (the pager does not scroll while selecting), the
 * highlight stays after the finger lifts, a tap inside copies it and a tap
 * outside clears it.
 */

typedef struct {
    lv_obj_t *ta;        /**< The textarea hosting the text (NULL = detached). */
    lv_obj_t *label;     /**< Its label: the text model and highlight owner. */
    sel_range_t range;   /**< Anchor/focus cell of the drag. */
    bool active;         /**< A selection exists (armed or committed). */
    bool suppress_click; /**< The next CLICKED ends the drag (not a tap). */
} surf_text_sel_t;

static surf_text_sel_t s_text_sel;

static void surf_text_sel_detach(void);
static void surf_row_sel_event_cb(lv_event_t *event);

/** The pager's text (LVGL owns it; stable while the surface is open). */
static const char *surf_text_sel_text(void)
{
    if (s_text_sel.label == NULL) {
        return NULL;
    }
    return lv_label_get_text(s_text_sel.label);
}

/** Character span [first, last) the current range covers. */
static bool surf_text_sel_span(int *first_out, int *last_out)
{
    const char *text = surf_text_sel_text();

    if (text == NULL || first_out == NULL || last_out == NULL) {
        return false;
    }
    /* Linear reading-order span: text has no columns to line up, so a drag
     * from mid-line 2 to the end of line 5 covers line 2's tail, every line
     * between, and line 5's head. */
    return sel_text_span_from_range(text, &s_text_sel.range, first_out,
                                    last_out);
}

static void surf_text_sel_paint(void)
{
    int first = 0;
    int last = 0;

    if (s_text_sel.label == NULL) {
        return;
    }
    if (!s_text_sel.active || !surf_text_sel_span(&first, &last)) {
        sel_paint_label_clear(s_text_sel.label);
        return;
    }
    sel_paint_label(s_text_sel.label, first, last);
}

/** Character index under a screen point (clamped to the text). */
static bool surf_text_sel_index_at(lv_point_t point, int *index_out)
{
    const char *text = surf_text_sel_text();
    lv_area_t area;
    lv_point_t rel;
    uint32_t index;
    int count;

    if (s_text_sel.label == NULL || text == NULL || index_out == NULL) {
        return false;
    }
    count = sel_char_count(text);
    if (count <= 0) {
        return false;
    }
    lv_obj_get_coords(s_text_sel.label, &area);
    rel.x = point.x - area.x1;
    rel.y = point.y - area.y1;
    index = lv_label_get_letter_on(s_text_sel.label, &rel, true);
    if (index >= (uint32_t)count) {
        index = (uint32_t)count - 1;   /* a point past the text clamps to the end */
    }
    *index_out = (int)index;
    return true;
}

/** Cell (row/column) under a screen point, for the shared range model. */
static bool surf_text_sel_cell_at(lv_point_t point, int *row_out, int *col_out)
{
    const char *text = surf_text_sel_text();
    int index = 0;

    if (text == NULL || !surf_text_sel_index_at(point, &index)) {
        return false;
    }
    return sel_index_to_row_col(text, index, row_out, col_out);
}

bool modal_surf_selection_copy(void)
{
    const char *text = surf_text_sel_text();
    int first = 0;
    int last = 0;

    if (!s_text_sel.active || text == NULL ||
        !surf_text_sel_span(&first, &last)) {
        return false;
    }
    if (!sel_copy_text_span(text, first, last)) {
        return false;
    }
    modal_surf_selection_clear();
    return true;
}

bool modal_surf_selection_clear(void)
{
    if (s_text_sel.label == NULL) {
        s_text_sel.active = false;
        s_text_sel.suppress_click = false;
        return false;
    }
    s_text_sel.active = false;
    s_text_sel.suppress_click = false;
    sel_paint_label_clear(s_text_sel.label);
    return true;
}

/** Tap at (@p x, @p y): copy a selection the tap lands in, clear one it does
 *  not. @return true when a selection consumed the tap. */
static bool surf_text_sel_tap(lv_coord_t x, lv_coord_t y)
{
    lv_point_t point = { x, y };
    const char *text = surf_text_sel_text();
    int index = 0;

    if (!s_text_sel.active || text == NULL) {
        return false;
    }
    if (!surf_text_sel_index_at(point, &index)) {
        return false;
    }
    if (sel_text_range_contains(text, &s_text_sel.range, index)) {
        return modal_surf_selection_copy();
    }
    modal_surf_selection_clear();
    return true;
}

static void surf_text_sel_event_cb(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t point = { 0, 0 };
    int row = 0;
    int col = 0;

    if (indev != NULL) {
        lv_indev_get_point(indev, &point);
    }

    switch (code) {
    case LV_EVENT_LONG_PRESSED:
        if (!surf_text_sel_cell_at(point, &row, &col)) {
            break;
        }
        sel_range_init(&s_text_sel.range, row, col);
        s_text_sel.active = true;
        s_text_sel.suppress_click = false;
        /* Selecting must not page/scroll the textarea for this gesture, nor
         * hand the drag to an ancestor's scroll (the transcript container
         * behind the modal panel). */
        if (s_text_sel.ta != NULL) {
            lv_obj_set_scrollable(s_text_sel.ta, false);
            lv_obj_set_scroll_chain_hor(s_text_sel.ta, false);
            lv_obj_set_scroll_chain_ver(s_text_sel.ta, false);
            lv_obj_set_press_lock(s_text_sel.ta, true);
        }
        surf_text_sel_paint();
        break;
    case LV_EVENT_PRESSING:
        if (!s_text_sel.active ||
            !surf_text_sel_cell_at(point, &row, &col)) {
            break;
        }
        if (row != s_text_sel.range.fr || col != s_text_sel.range.fc) {
            sel_range_focus(&s_text_sel.range, row, col);
            surf_text_sel_paint();
        }
        break;
    case LV_EVENT_RELEASED:
        if (s_text_sel.active) {
            /* The release that ends a drag also raises CLICKED (nothing
             * scrolled): that one closes the gesture, it is not a tap on the
             * selection, and the highlight stays up for the next tap. */
            s_text_sel.suppress_click = true;
        }
        if (s_text_sel.ta != NULL) {
            lv_obj_set_scrollable(s_text_sel.ta, true);
            lv_obj_set_scroll_chain_hor(s_text_sel.ta, true);
            lv_obj_set_scroll_chain_ver(s_text_sel.ta, true);
            lv_obj_set_press_lock(s_text_sel.ta, false);
        }
        break;
    case LV_EVENT_CLICKED:
        if (!s_text_sel.active) {
            break;
        }
        if (s_text_sel.suppress_click) {
            s_text_sel.suppress_click = false;
            lv_event_stop_processing(event);
            break;
        }
        if (surf_text_sel_tap(point.x, point.y)) {
            lv_event_stop_processing(event);
        }
        break;
    default:
        break;
    }
}

/** Arm text selection on a pager textarea (its label is the text model). */
static void surf_text_sel_attach(lv_obj_t *ta)
{
    lv_obj_t *label;

    if (ta == NULL) {
        return;
    }
    label = lv_obj_get_child(ta, 0);
    if (label == NULL || !lv_obj_check_type(label, &lv_label_class)) {
        return;
    }
    surf_text_sel_detach();
    s_text_sel.ta = ta;
    s_text_sel.label = label;
    s_text_sel.active = false;
    s_text_sel.suppress_click = false;
    lv_obj_add_event_cb(ta, surf_text_sel_event_cb, LV_EVENT_ALL, NULL);
}

/**
 * Arm row selection on a list row (the file browser): the row's label text
 * after its fixed 4-character marker ("[D] " for directories, four spaces for
 * files) is the selectable range, so a long press highlights the entry name
 * and a tap copies exactly that name. Rows are recreated when the directory
 * changes, so the surface clears this selection before cleaning its list.
 */
static void surf_row_sel_attach(lv_obj_t *row, lv_obj_t *label)
{
    if (row == NULL || label == NULL) {
        return;
    }
    lv_obj_set_user_data(row, label);
    lv_obj_add_event_cb(row, surf_row_sel_event_cb, LV_EVENT_ALL, NULL);
}

/** Fixed marker width of a file-browser row label ("[D] " or four spaces). */
#define SURF_ROW_PREFIX_CHARS   4

/** Long-press selects a list row's name; a tap inside copies it. */
static void surf_row_sel_event_cb(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);
    lv_obj_t *row = lv_event_get_current_target(event);
    lv_obj_t *label = (lv_obj_t *)lv_obj_get_user_data(row);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t point = { 0, 0 };
    const char *text;
    int count;

    if (indev != NULL) {
        lv_indev_get_point(indev, &point);
    }
    switch (code) {
    case LV_EVENT_LONG_PRESSED:
        text = (label != NULL) ? lv_label_get_text(label) : NULL;
        count = (text != NULL) ? sel_char_count(text) : 0;
        if (count <= SURF_ROW_PREFIX_CHARS) {
            break;
        }
        s_text_sel.ta = NULL;   /* row selection: nothing to scroll */
        s_text_sel.label = label;
        sel_range_init(&s_text_sel.range, 1, SURF_ROW_PREFIX_CHARS + 1);
        sel_range_focus(&s_text_sel.range, 1, count);
        s_text_sel.active = true;
        s_text_sel.suppress_click = false;
        surf_text_sel_paint();
        break;
    case LV_EVENT_RELEASED:
        if (s_text_sel.active) {
            s_text_sel.suppress_click = true;
        }
        break;
    case LV_EVENT_CLICKED:
        if (!s_text_sel.active || label == NULL || s_text_sel.label != label) {
            break;
        }
        if (s_text_sel.suppress_click) {
            s_text_sel.suppress_click = false;
            lv_event_stop_processing(event);
            break;
        }
        if (surf_text_sel_tap(point.x, point.y)) {
            lv_event_stop_processing(event);
        }
        break;
    default:
        break;
    }
}

/** Forget the pager textarea (the surface is closing). */
static void surf_text_sel_detach(void)
{
    s_text_sel.ta = NULL;
    s_text_sel.label = NULL;
    s_text_sel.active = false;
    s_text_sel.suppress_click = false;
}

/* ========================================================================
 * DIALOG
 * ======================================================================== */

typedef struct {
    EventGroupHandle_t eg;
    int result; /* 0 btn1, 1 btn2, -1 cancel */
    uint32_t timeout_ms;
    TimerHandle_t timer;
    lv_obj_t *panel;
    const char *title;
    const char *message;
    const char *button1;
    const char *button2;
} dialog_ctx_t;

static dialog_ctx_t *s_dialog_active = NULL;

static void dialog_btn1_cb(lv_event_t *e) { (void)e; if (s_dialog_active) { s_dialog_active->result = 0; surf_request_close(s_dialog_active->eg); } }
static void dialog_btn2_cb(lv_event_t *e) { (void)e; if (s_dialog_active) { s_dialog_active->result = 1; surf_request_close(s_dialog_active->eg); } }
static void dialog_cancel_cb(lv_event_t *e) { (void)e; if (s_dialog_active) { s_dialog_active->result = -1; surf_request_close(s_dialog_active->eg); } }

static bool dialog_surface_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    dialog_ctx_t *ctx = (dialog_ctx_t *)ctx_ptr;
    ctx->eg = eg;
    ctx->result = -1;
    s_dialog_active = ctx;
    lvgl_port_lock(0);
    lv_obj_t *surf = windows_enter_editor_mode();
    if (!surf) { lvgl_port_unlock(); s_dialog_active = NULL; return false; }
    ctx->panel = surf_create_container(surf);
    surf_create_title(ctx->panel, ctx->title ? ctx->title : "Dialog");
    lv_obj_t *msg = lv_label_create(ctx->panel);
    lv_label_set_text(msg, ctx->message ? ctx->message : "");
    lv_obj_set_width(msg, LV_PCT(100));
    lv_label_set_long_mode(msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(msg, lv_color_hex(theme_current()->modal_message), 0);
    lv_obj_t *row = lv_obj_create(ctx->panel);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_t *b1 = surf_create_button(row, ctx->button1 ? ctx->button1 : "OK");
    lv_obj_add_event_cb(b1, dialog_btn1_cb, LV_EVENT_CLICKED, NULL);
    if (ctx->button2) {
        lv_obj_t *b2 = surf_create_button(row, ctx->button2);
        lv_obj_add_event_cb(b2, dialog_btn2_cb, LV_EVENT_CLICKED, NULL);
    } else {
        lv_obj_t *b2 = surf_create_button(row, "Cancel");
        lv_obj_add_event_cb(b2, dialog_cancel_cb, LV_EVENT_CLICKED, NULL);
    }
    // Refresh under the port lock: update_layout races the render task
    // otherwise (watchdog in shell_cmd via layout loop, seen on hardware).
    windows_refresh_editor_surface();
    lvgl_port_unlock();
    if (ctx->timeout_ms > 0) {
        ctx->timer = xTimerCreate("dlg_tmr", pdMS_TO_TICKS(ctx->timeout_ms), pdFALSE, (void *)eg, surf_timeout_cb);
        if (ctx->timer) xTimerStart(ctx->timer, 0);
    }
    return true;
}

static void dialog_surface_close(void *ctx_ptr)
{
    dialog_ctx_t *ctx = (dialog_ctx_t *)ctx_ptr;
    if (ctx->timer) { xTimerStop(ctx->timer, 0); xTimerDelete(ctx->timer, 0); ctx->timer = NULL; }
    lvgl_port_lock(0);
    if (ctx->panel) { surf_panel_closed(ctx->panel); lv_obj_del(ctx->panel); ctx->panel = NULL; }
    windows_exit_editor_mode();
    lvgl_port_unlock();
    s_dialog_active = NULL;
    if (ctx->eg) xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSED);
}

static bool dialog_handle_usb_key(void *ctx_ptr, uint8_t key_code, uint8_t modifiers, char ascii)
{
    (void)modifiers; (void)ascii;
    dialog_ctx_t *ctx = (dialog_ctx_t *)ctx_ptr;
    if (key_code == 0x29) { ctx->result = -1; surf_request_close(ctx->eg); return true; } /* ESC */
    if (ascii == 'y' || ascii == 'Y' || key_code == 0x28) { ctx->result = 0; surf_request_close(ctx->eg); return true; } /* Enter/Y */
    if (ascii == 'n' || ascii == 'N') { ctx->result = ctx->button2 ? 1 : -1; surf_request_close(ctx->eg); return true; }
    return false;
}

static bool dialog_handle_serial_line(void *ctx_ptr, const char *line)
{
    dialog_ctx_t *ctx = (dialog_ctx_t *)ctx_ptr;
    if (!line) return false;
    ESP_LOGD("modal", "dialog serial line: '%s'", line);
    if (strcasecmp(line, "y") == 0 || strcasecmp(line, "yes") == 0 || strcasecmp(line, "1") == 0 || strcasecmp(line, "ok") == 0) { ctx->result = 0; surf_request_close(ctx->eg); return true; }
    if (strcasecmp(line, "n") == 0 || strcasecmp(line, "no") == 0 || strcasecmp(line, "2") == 0) { ctx->result = ctx->button2 ? 1 : -1; surf_request_close(ctx->eg); return true; }
    if (strcasecmp(line, "q") == 0 || strcasecmp(line, "quit") == 0 || strcasecmp(line, "") == 0) { ctx->result = -1; surf_request_close(ctx->eg); return true; }
    return false;
}

static const modal_surface_t dialog_surface = {
    .name = "dialog",
    .open = dialog_surface_open,
    .close = dialog_surface_close,
    .handle_usb_key = dialog_handle_usb_key,
    .handle_serial_line = dialog_handle_serial_line,
    .reflow = surf_reflow,
    .abort_cancels = true,
};

int modal_dialog_run(const char *title, const char *message,
                     const char *button1, const char *button2,
                     uint32_t timeout_ms)
{
    dialog_ctx_t ctx = {0};
    int errorlevel = 0;
    ctx.title = title;
    ctx.message = message;
    ctx.button1 = button1;
    ctx.button2 = button2;
    ctx.timeout_ms = timeout_ms;
    if (modal_surface_run(&dialog_surface, &ctx, &errorlevel) != ESP_OK) return -1;
    return ctx.result;
}

/* ========================================================================
 * LIST
 * ======================================================================== */

typedef struct {
    EventGroupHandle_t eg;
    int result; /* index or -1 */
    uint32_t timeout_ms;
    TimerHandle_t timer;
    lv_obj_t *panel;
    lv_obj_t *list;
    const char *title;
    const char **items;
    int count;
    int selected;
} list_ctx_t;

static list_ctx_t *s_list_active = NULL;

static void list_select_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_list_active && idx >= 0 && idx < s_list_active->count) {
        s_list_active->result = idx;
        s_list_active->selected = idx;
        surf_request_close(s_list_active->eg);
    }
}
static void list_cancel_cb(lv_event_t *e) { (void)e; if (s_list_active) { s_list_active->result = -1; surf_request_close(s_list_active->eg); } }

/** Repaint every row so the current `selected` index is visually distinct.
 * Runs under the LVGL port lock (open, and the USB Up/Down handlers). */
static void list_apply_selection(list_ctx_t *ctx)
{
    if (ctx == NULL || ctx->list == NULL) {
        return;
    }
    for (int i = 0; i < ctx->count; i++) {
        lv_obj_t *btn = lv_obj_get_child(ctx->list, i);
        if (btn != NULL) {
            surf_style_item(btn, lv_obj_get_child(btn, 0), i == ctx->selected);
        }
    }
}

static bool list_surface_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    list_ctx_t *ctx = (list_ctx_t *)ctx_ptr;
    ctx->eg = eg;
    ctx->result = -1;
    ctx->selected = 0;
    s_list_active = ctx;
    if (ctx->count <= 0 || ctx->items == NULL) return false;
    if (ctx->count > P4_CONFIG_TUI_LIST_MAX_ITEMS) ctx->count = P4_CONFIG_TUI_LIST_MAX_ITEMS;
    lvgl_port_lock(0);
    lv_obj_t *surf = windows_enter_editor_mode();
    if (!surf) { lvgl_port_unlock(); s_list_active = NULL; return false; }
    ctx->panel = surf_create_container(surf);
    surf_create_title(ctx->panel, ctx->title ? ctx->title : "Select");
    /* App menus are tile grids (two columns) instead of screen-wide rows. The
     * grid is the flexible child between title and footer. */
    ctx->list = surf_create_tile_grid(ctx->panel);
    for (int i = 0; i < ctx->count; i++) {
        lv_obj_t *btn = surf_create_tile(ctx->list,
                                         ctx->items[i] ? ctx->items[i] : "",
                                         i, 2, true);
        lv_obj_add_event_cb(btn, list_select_cb, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
    }
    list_apply_selection(ctx);
    surf_create_status(ctx->panel, "Tap a tile or press 1-9 - Esc cancels",
                       theme_current()->text_body);
    lv_obj_t *row = lv_obj_create(ctx->panel);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_t *b = surf_create_button(row, "Cancel");
    lv_obj_add_event_cb(b, list_cancel_cb, LV_EVENT_CLICKED, NULL);
    // Refresh under the port lock (see dialog open).
    windows_refresh_editor_surface();
    lvgl_port_unlock();
    if (ctx->timeout_ms > 0) {
        ctx->timer = xTimerCreate("lst_tmr", pdMS_TO_TICKS(ctx->timeout_ms), pdFALSE, (void *)eg, surf_timeout_cb);
        if (ctx->timer) xTimerStart(ctx->timer, 0);
    }
    return true;
}

static void list_surface_close(void *ctx_ptr)
{
    list_ctx_t *ctx = (list_ctx_t *)ctx_ptr;
    if (ctx->timer) { xTimerStop(ctx->timer, 0); xTimerDelete(ctx->timer, 0); ctx->timer = NULL; }
    lvgl_port_lock(0);
    if (ctx->panel) { surf_panel_closed(ctx->panel); lv_obj_del(ctx->panel); ctx->panel = NULL; }
    windows_exit_editor_mode();
    lvgl_port_unlock();
    s_list_active = NULL;
    if (ctx->eg) xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSED);
}

static bool list_handle_usb_key(void *ctx_ptr, uint8_t key_code, uint8_t modifiers, char ascii)
{
    (void)modifiers;
    list_ctx_t *ctx = (list_ctx_t *)ctx_ptr;
    if (key_code == 0x29) { ctx->result = -1; surf_request_close(ctx->eg); return true; }
    if (key_code == 0x28) { if (ctx->selected >= 0 && ctx->selected < ctx->count) { ctx->result = ctx->selected; } surf_request_close(ctx->eg); return true; }
    if (key_code == 0x52) { if (ctx->selected > 0) { ctx->selected--; list_apply_selection(ctx); } return true; } /* Up */
    if (key_code == 0x51) { if (ctx->selected < ctx->count - 1) { ctx->selected++; list_apply_selection(ctx); } return true; } /* Down */
    if (ascii >= '1' && ascii <= '9') { int idx = ascii - '1'; if (idx < ctx->count) { ctx->result = idx; surf_request_close(ctx->eg); return true; } }
    return false;
}

static bool list_handle_serial_line(void *ctx_ptr, const char *line)
{
    list_ctx_t *ctx = (list_ctx_t *)ctx_ptr;
    if (!line) return false;
    if (strcasecmp(line, "q") == 0 || strcasecmp(line, "quit") == 0 || strcasecmp(line, "cancel") == 0) { ctx->result = -1; surf_request_close(ctx->eg); return true; }
    char *end = NULL;
    long v = strtol(line, &end, 10);
    if (end != line && v >= 1 && v <= ctx->count) { ctx->result = (int)(v - 1); surf_request_close(ctx->eg); return true; }
    /* Try label match */
    for (int i = 0; i < ctx->count; i++) {
        if (ctx->items[i] && strcasecmp(line, ctx->items[i]) == 0) { ctx->result = i; surf_request_close(ctx->eg); return true; }
    }
    return false;
}

static const modal_surface_t list_surface = {
    .name = "list",
    .open = list_surface_open,
    .close = list_surface_close,
    .handle_usb_key = list_handle_usb_key,
    .handle_serial_line = list_handle_serial_line,
    .reflow = surf_reflow,
    .abort_cancels = true,
};

int modal_list_run(const char *title, const char **items, int count, uint32_t timeout_ms)
{
    list_ctx_t ctx = {0};
    int errorlevel = 0;
    ctx.title = title;
    ctx.items = items;
    ctx.count = count;
    ctx.timeout_ms = timeout_ms;
    if (count <= 0 || items == NULL) return -1;
    if (modal_surface_run(&list_surface, &ctx, &errorlevel) != ESP_OK) return -1;
    return ctx.result;
}

/* ========================================================================
 * ASK
 * ======================================================================== */

typedef struct {
    EventGroupHandle_t eg;
    int result; /* 0 ok, -1 cancel */
    uint32_t timeout_ms;
    TimerHandle_t timer;
    lv_obj_t *panel;
    lv_obj_t *ta;
    const char *prompt;
    const char *def;
    bool password;
    char *out;
    size_t out_size;
    bool serial_answered; /* serial line arrived first; close must not clobber it */
} ask_ctx_t;

static ask_ctx_t *s_ask_active = NULL;

static void ask_ok_cb(lv_event_t *e) { (void)e; if (s_ask_active) { s_ask_active->result = 0; surf_request_close(s_ask_active->eg); } }
static void ask_cancel_cb(lv_event_t *e) { (void)e; if (s_ask_active) { s_ask_active->result = -1; surf_request_close(s_ask_active->eg); } }

static bool ask_surface_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    ask_ctx_t *ctx = (ask_ctx_t *)ctx_ptr;
    ctx->eg = eg;
    ctx->result = -1;
    s_ask_active = ctx;
    lvgl_port_lock(0);
    lv_obj_t *surf = windows_enter_editor_mode();
    if (!surf) { lvgl_port_unlock(); s_ask_active = NULL; return false; }
    ctx->panel = surf_create_container(surf);
    surf_create_title(ctx->panel, "Input");
    lv_obj_t *prompt = lv_label_create(ctx->panel);
    lv_label_set_text(prompt, ctx->prompt ? ctx->prompt : "");
    lv_obj_set_width(prompt, LV_PCT(100));
    lv_label_set_long_mode(prompt, LV_LABEL_LONG_WRAP);
    ctx->ta = lv_textarea_create(ctx->panel);
    lv_obj_set_width(ctx->ta, LV_PCT(100));
    lv_textarea_set_one_line(ctx->ta, true);
    lv_textarea_set_password_mode(ctx->ta, ctx->password);
    surf_style_textarea(ctx->ta);
    if (ctx->prompt) lv_textarea_set_placeholder_text(ctx->ta, ctx->prompt);
    if (ctx->def) lv_textarea_set_text(ctx->ta, ctx->def);
    keyboard_bind_textarea(ctx->ta);
    lv_obj_t *row = lv_obj_create(ctx->panel);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_t *b1 = surf_create_button(row, "OK");
    lv_obj_add_event_cb(b1, ask_ok_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *b2 = surf_create_button(row, "Cancel");
    lv_obj_add_event_cb(b2, ask_cancel_cb, LV_EVENT_CLICKED, NULL);
    // Refresh under the port lock (see dialog open).
    windows_refresh_editor_surface();
    lvgl_port_unlock();
    if (ctx->timeout_ms > 0) {
        ctx->timer = xTimerCreate("ask_tmr", pdMS_TO_TICKS(ctx->timeout_ms), pdFALSE, (void *)eg, surf_timeout_cb);
        if (ctx->timer) xTimerStart(ctx->timer, 0);
    }
    return true;
}

static void ask_surface_close(void *ctx_ptr)
{
    ask_ctx_t *ctx = (ask_ctx_t *)ctx_ptr;
    if (ctx->timer) { xTimerStop(ctx->timer, 0); xTimerDelete(ctx->timer, 0); ctx->timer = NULL; }
    /* Unbind keyboard before deleting textarea to avoid event to deleted object */
    lvgl_port_lock(0);
    keyboard_bind_textarea(NULL);
    lvgl_port_unlock();
    /* Capture textarea text before destroying, unless a serial answer
     * already filled the output (the on-screen field is empty then and
     * would clobber the serial answer). */
    if (!ctx->serial_answered && ctx->ta && ctx->out && ctx->out_size) {
        lvgl_port_lock(0);
        const char *txt = lv_textarea_get_text(ctx->ta);
        if (txt) {
            strncpy(ctx->out, txt, ctx->out_size - 1);
            ctx->out[ctx->out_size - 1] = '\0';
        } else {
            ctx->out[0] = '\0';
        }
        lvgl_port_unlock();
    }
    lvgl_port_lock(0);
    if (ctx->panel) { surf_panel_closed(ctx->panel); lv_obj_del(ctx->panel); ctx->panel = NULL; ctx->ta = NULL; }
    windows_exit_editor_mode();
    lvgl_port_unlock();
    s_ask_active = NULL;
    if (ctx->eg) xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSED);
}

static bool ask_handle_usb_key(void *ctx_ptr, uint8_t key_code, uint8_t modifiers, char ascii)
{
    (void)ctx_ptr; (void)key_code; (void)modifiers; (void)ascii;
    ask_ctx_t *ctx = (ask_ctx_t *)ctx_ptr;
    if (key_code == 0x29) { ctx->result = -1; surf_request_close(ctx->eg); return true; }
    if (key_code == 0x28) { ctx->result = 0; surf_request_close(ctx->eg); return true; }
    return false;
}

static bool ask_handle_serial_line(void *ctx_ptr, const char *line)
{
    ask_ctx_t *ctx = (ask_ctx_t *)ctx_ptr;
    ESP_LOGD("modal", "ask serial line: '%s'", line ? line : "(null)");
    if (line == NULL) return false;
    /* Serial line is the answer itself; empty line is cancel if no default, else OK with empty */
    if (ctx->out && ctx->out_size) {
        strncpy(ctx->out, line, ctx->out_size - 1);
        ctx->out[ctx->out_size - 1] = '\0';
    }
    ctx->result = 0;
    ctx->serial_answered = true;
    surf_request_close(ctx->eg);
    return true;
}

static const modal_surface_t ask_surface = {
    .name = "ask",
    .open = ask_surface_open,
    .close = ask_surface_close,
    .handle_usb_key = ask_handle_usb_key,
    .handle_serial_line = ask_handle_serial_line,
    .reflow = surf_reflow,
    .abort_cancels = true,
};

int modal_ask_run(const char *prompt, const char *default_text, bool password,
                  uint32_t timeout_ms, char *result, size_t result_size)
{
    ask_ctx_t ctx = {0};
    int errorlevel = 0;
    if (!result || result_size == 0) return -1;
    result[0] = '\0';
    ctx.prompt = prompt;
    ctx.def = default_text;
    ctx.password = password;
    ctx.out = result;
    ctx.out_size = result_size;
    ctx.timeout_ms = timeout_ms;
    if (modal_surface_run(&ask_surface, &ctx, &errorlevel) != ESP_OK) return -1;
    if (ctx.result != 0) { result[0] = '\0'; return -1; }
    return 0;
}

/* ========================================================================
 * FILE BROWSER
 * ======================================================================== */

#define FB_MAX_ENTRIES  128
#define FB_MAX_PATH     320

typedef struct {
    EventGroupHandle_t eg;
    int result;
    uint32_t timeout_ms;
    TimerHandle_t timer;
    lv_obj_t *panel;
    lv_obj_t *path_label;
    lv_obj_t *list;
    const char *title;
    char current_path[FB_MAX_PATH];
    char selected_path[FB_MAX_PATH];
    char *entries[FB_MAX_ENTRIES];
    bool is_dir[FB_MAX_ENTRIES];
    int entry_count;
    int selected;
} fb_ctx_t;

static fb_ctx_t *s_fb_active = NULL;

static void fb_free_entries(fb_ctx_t *ctx)
{
    for (int i = 0; i < ctx->entry_count; i++) {
        if (ctx->entries[i]) { free(ctx->entries[i]); ctx->entries[i] = NULL; }
    }
    ctx->entry_count = 0;
}

static void fb_refresh_list(fb_ctx_t *ctx);

/** Highlight the current browse selection (V4). Runs under the port lock or on
 * the LVGL task (where the USB key handler runs). */
static void fb_apply_selection(fb_ctx_t *ctx)
{
    if (ctx == NULL || ctx->list == NULL) {
        return;
    }
    for (int i = 0; i < ctx->entry_count; i++) {
        lv_obj_t *btn = lv_obj_get_child(ctx->list, i);
        if (btn != NULL) {
            surf_style_item(btn, lv_obj_get_child(btn, 0), i == ctx->selected);
        }
    }
}

static void fb_entry_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (!s_fb_active || idx < 0 || idx >= s_fb_active->entry_count) return;
    fb_ctx_t *ctx = s_fb_active;
    ctx->selected = idx;
    const char *path = ctx->entries[idx];
    strncpy(ctx->selected_path, path, FB_MAX_PATH - 1);
    ctx->selected_path[FB_MAX_PATH - 1] = '\0';
    struct stat st;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        strncpy(ctx->current_path, path, FB_MAX_PATH - 1);
        ctx->current_path[FB_MAX_PATH - 1] = '\0';
        fb_refresh_list(ctx);
    } else {
        ctx->result = 0;
        surf_request_close(ctx->eg);
    }
}
static void fb_up_cb(lv_event_t *e) { (void)e; if (!s_fb_active) return; fb_ctx_t *ctx = s_fb_active; char *slash = strrchr(ctx->current_path, '/'); if (slash && slash != ctx->current_path) { *slash = '\0'; if (ctx->current_path[0] == '\0') strcpy(ctx->current_path, "/"); } else if (strcmp(ctx->current_path, "/sdcard") == 0) strcpy(ctx->current_path, "/"); else if (strcmp(ctx->current_path, "/") != 0) { char *s2 = strrchr(ctx->current_path, '/'); if (s2) { if (s2 == ctx->current_path) *(s2 + 1) = '\0'; else *s2 = '\0'; } } fb_refresh_list(ctx); }
static void fb_cancel_cb(lv_event_t *e) { (void)e; if (s_fb_active) { s_fb_active->result = -1; surf_request_close(s_fb_active->eg); } }
static void fb_select_cb(lv_event_t *e) { (void)e; if (!s_fb_active) return; fb_ctx_t *ctx = s_fb_active; if (ctx->selected >= 0 && ctx->selected < ctx->entry_count) { strncpy(ctx->selected_path, ctx->entries[ctx->selected], FB_MAX_PATH - 1); ctx->selected_path[FB_MAX_PATH - 1] = '\0'; ctx->result = 0; surf_request_close(ctx->eg); } }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
static void fb_refresh_list(fb_ctx_t *ctx)
{
    fb_free_entries(ctx);
    lvgl_port_lock(0);
    /* Rows are about to be recreated: a selection holding one of their labels
     * must not survive into the new list. */
    (void)modal_surf_selection_clear();
    if (ctx->list) lv_obj_clean(ctx->list);
    if (ctx->path_label) lv_label_set_text(ctx->path_label, ctx->current_path);
    lvgl_port_unlock();

    DIR *dir = opendir(ctx->current_path);
    if (!dir) return;
    struct dirent *ent;
    char *names[FB_MAX_ENTRIES] = {0};
    char *paths[FB_MAX_ENTRIES] = {0};
    bool isdir[FB_MAX_ENTRIES] = {0};
    int n = 0;
    while ((ent = readdir(dir)) != NULL && n < FB_MAX_ENTRIES) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (ent->d_name[0] == '.' ) continue; /* hidden */
        if (strlen(ctx->current_path) + 1 + strlen(ent->d_name) >= FB_MAX_PATH) continue;
        char full[FB_MAX_PATH];
        snprintf(full, sizeof(full), "%s/%s", ctx->current_path, ent->d_name);
        /* trim double slash */
        char *p = strstr(full, "//");
        if (p) memmove(p, p + 1, strlen(p));
        struct stat st;
        if (stat(full, &st) != 0) continue;
        names[n] = strdup(ent->d_name);
        paths[n] = strdup(full);
        isdir[n] = S_ISDIR(st.st_mode);
        if (!names[n] || !paths[n]) { free(names[n]); free(paths[n]); continue; }
        n++;
    }
    closedir(dir);

    /* Sort: dirs first, then alpha */
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            bool swap = false;
            if (isdir[j] && !isdir[i]) swap = true;
            else if (isdir[i] == isdir[j] && strcasecmp(names[i], names[j]) > 0) swap = true;
            if (swap) {
                char *tn = names[i]; names[i] = names[j]; names[j] = tn;
                char *tp = paths[i]; paths[i] = paths[j]; paths[j] = tp;
                bool td = isdir[i]; isdir[i] = isdir[j]; isdir[j] = td;
            }
        }
    }

    lvgl_port_lock(0);
    for (int i = 0; i < n && ctx->entry_count < FB_MAX_ENTRIES; i++) {
        char label[260];
        if (isdir[i]) snprintf(label, sizeof(label), "[D] %s", names[i]);
        else snprintf(label, sizeof(label), "    %s", names[i]);
        lv_obj_t *btn = lv_btn_create(ctx->list);
        lv_obj_set_width(btn, LV_PCT(100));
        lv_obj_t *lbl = lv_label_create(btn);
        lv_label_set_text(lbl, label);
        /* Long-press selects the entry name and a tap on the selection copies
         * it; registering first means that tap can consume the click before
         * the row's own "open this entry" handler runs. */
        surf_row_sel_attach(btn, lbl);
        lv_obj_add_event_cb(btn, fb_entry_cb, LV_EVENT_CLICKED, (void *)(intptr_t)ctx->entry_count);
        ctx->entries[ctx->entry_count] = paths[i];
        ctx->is_dir[ctx->entry_count] = isdir[i];
        ctx->entry_count++;
        free(names[i]);
        /* paths[i] ownership transferred to ctx->entries */
    }
    /* free remaining names where not transferred (should be none) */
    for (int i = ctx->entry_count; i < n; i++) { free(names[i]); free(paths[i]); }
    ctx->selected = 0;
    fb_apply_selection(ctx);
    lvgl_port_unlock();
}
#pragma GCC diagnostic pop

static bool fb_surface_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    fb_ctx_t *ctx = (fb_ctx_t *)ctx_ptr;
    ctx->eg = eg;
    ctx->result = -1;
    s_fb_active = ctx;
    if (ctx->current_path[0] == '\0') {
        strcpy(ctx->current_path, "/sdcard");
        struct stat st;
        if (stat(ctx->current_path, &st) != 0 || !S_ISDIR(st.st_mode)) strcpy(ctx->current_path, "/");
    }
    lvgl_port_lock(0);
    lv_obj_t *surf = windows_enter_editor_mode();
    if (!surf) { lvgl_port_unlock(); s_fb_active = NULL; return false; }
    ctx->panel = surf_create_container(surf);
    surf_create_title(ctx->panel, ctx->title ? ctx->title : "Browse");
    ctx->path_label = lv_label_create(ctx->panel);
    lv_obj_set_width(ctx->path_label, LV_PCT(100));
    lv_obj_set_style_text_color(ctx->path_label, lv_color_hex(theme_current()->text), 0);
    lv_label_set_text(ctx->path_label, ctx->current_path);
    ctx->list = lv_obj_create(ctx->panel);
    lv_obj_set_width(ctx->list, LV_PCT(100));
    lv_obj_set_flex_grow(ctx->list, 1);
    lv_obj_set_flex_flow(ctx->list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(ctx->list, 2, 0);
    surf_style_list_container(ctx->list);
    lv_obj_t *row = lv_obj_create(ctx->panel);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_t *b1 = surf_create_button(row, "Up");
    lv_obj_add_event_cb(b1, fb_up_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *b2 = surf_create_button(row, "Select");
    lv_obj_add_event_cb(b2, fb_select_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *b3 = surf_create_button(row, "Cancel");
    lv_obj_add_event_cb(b3, fb_cancel_cb, LV_EVENT_CLICKED, NULL);
    // Refresh under the port lock (see dialog open). fb_refresh_list takes
    // the lock itself and stays outside so it cannot nest needlessly.
    windows_refresh_editor_surface();
    lvgl_port_unlock();
    fb_refresh_list(ctx);
    if (ctx->timeout_ms > 0) {
        ctx->timer = xTimerCreate("fb_tmr", pdMS_TO_TICKS(ctx->timeout_ms), pdFALSE, (void *)eg, surf_timeout_cb);
        if (ctx->timer) xTimerStart(ctx->timer, 0);
    }
    return true;
}

static void fb_surface_close(void *ctx_ptr)
{
    fb_ctx_t *ctx = (fb_ctx_t *)ctx_ptr;
    if (ctx->timer) { xTimerStop(ctx->timer, 0); xTimerDelete(ctx->timer, 0); ctx->timer = NULL; }
    fb_free_entries(ctx);
    /* Drop any row selection before the list objects disappear. */
    surf_text_sel_detach();
    lvgl_port_lock(0);
    if (ctx->panel) { surf_panel_closed(ctx->panel); lv_obj_del(ctx->panel); ctx->panel = NULL; ctx->list = NULL; ctx->path_label = NULL; }
    windows_exit_editor_mode();
    lvgl_port_unlock();
    s_fb_active = NULL;
    if (ctx->eg) xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSED);
}

static bool fb_handle_usb_key(void *ctx_ptr, uint8_t key_code, uint8_t modifiers, char ascii)
{
    (void)modifiers; (void)ascii;
    fb_ctx_t *ctx = (fb_ctx_t *)ctx_ptr;
    if (key_code == 0x29) { ctx->result = -1; surf_request_close(ctx->eg); return true; }
    if (key_code == 0x2A) { /* Backspace -> up */ char *s = strrchr(ctx->current_path, '/'); if (s && s != ctx->current_path) { *s = '\0'; } fb_refresh_list(ctx); return true; }
    if (key_code == 0x52) { if (ctx->selected > 0) { ctx->selected--; fb_apply_selection(ctx); } return true; }
    if (key_code == 0x51) { if (ctx->selected < ctx->entry_count - 1) { ctx->selected++; fb_apply_selection(ctx); } return true; }
    if (key_code == 0x28) { if (ctx->selected >= 0 && ctx->selected < ctx->entry_count) { const char *p = ctx->entries[ctx->selected]; struct stat st; if (stat(p, &st)==0 && S_ISDIR(st.st_mode)) { strncpy(ctx->current_path, p, FB_MAX_PATH-1); ctx->current_path[FB_MAX_PATH-1]='\0'; fb_refresh_list(ctx);} else { strncpy(ctx->selected_path, p, FB_MAX_PATH-1); ctx->selected_path[FB_MAX_PATH-1]='\0'; ctx->result=0; surf_request_close(ctx->eg);} } return true; }
    return false;
}

static bool fb_handle_serial_line(void *ctx_ptr, const char *line)
{
    fb_ctx_t *ctx = (fb_ctx_t *)ctx_ptr;
    if (!line) return false;
    if (strcasecmp(line, "q")==0 || strcasecmp(line, "quit")==0 || strcasecmp(line, "cancel")==0) { ctx->result=-1; surf_request_close(ctx->eg); return true; }
    if (strcasecmp(line, "up")==0 || strcmp(line, "..")==0) { char *s=strrchr(ctx->current_path,'/'); if(s && s!=ctx->current_path) *s='\0'; fb_refresh_list(ctx); return true; }
    /* Try to match entry name */
    for (int i=0;i<ctx->entry_count;i++) {
        const char *base = strrchr(ctx->entries[i], '/');
        base = base ? base+1 : ctx->entries[i];
        if (strcasecmp(line, base)==0 || strcasecmp(line, ctx->entries[i])==0) {
            struct stat st; if (stat(ctx->entries[i],&st)==0 && S_ISDIR(st.st_mode)) { strncpy(ctx->current_path, ctx->entries[i], FB_MAX_PATH-1); ctx->current_path[FB_MAX_PATH-1]='\0'; fb_refresh_list(ctx); } else { strncpy(ctx->selected_path, ctx->entries[i], FB_MAX_PATH-1); ctx->selected_path[FB_MAX_PATH-1]='\0'; ctx->result=0; surf_request_close(ctx->eg); } return true;
        }
    }
    return false;
}

static const modal_surface_t fb_surface = {
    .name = "filebrowser",
    .open = fb_surface_open,
    .close = fb_surface_close,
    .handle_usb_key = fb_handle_usb_key,
    .handle_serial_line = fb_handle_serial_line,
    .reflow = surf_reflow,
    .abort_cancels = true,
};

int modal_filebrowser_run(const char *title, const char *start_path,
                          char *selected_path, size_t path_size,
                          uint32_t timeout_ms)
{
    fb_ctx_t ctx = {0};
    int el = 0;
    if (!selected_path || path_size==0) return -1;
    selected_path[0] = '\0';
    ctx.title = title;
    ctx.timeout_ms = timeout_ms;
    if (start_path && start_path[0]) {
        /* Resolve the shell's `sd:`/relative form to a real VFS path before
         * opendir(), otherwise `browse sd:/APPS` shows the label but lists
         * nothing (opendir("sd:/APPS") fails). */
        char resolved[FB_MAX_PATH];
        if (shell_fs_resolve_path(start_path, resolved, sizeof(resolved)) == ESP_OK &&
            resolved[0] != '\0') {
            strncpy(ctx.current_path, resolved, FB_MAX_PATH - 1);
        } else {
            strncpy(ctx.current_path, start_path, FB_MAX_PATH - 1);
        }
        ctx.current_path[FB_MAX_PATH - 1] = '\0';
    }
    if (modal_surface_run(&fb_surface, &ctx, &el) != ESP_OK) return -1;
    if (ctx.result != 0 || ctx.selected_path[0]=='\0') return -1;
    strncpy(selected_path, ctx.selected_path, path_size-1);
    selected_path[path_size-1]='\0';
    return 0;
}

/* ========================================================================
 * VIEWER
 * ======================================================================== */

typedef struct {
    EventGroupHandle_t eg;
    int result;
    uint32_t timeout_ms;
    TimerHandle_t timer;
    lv_obj_t *panel;
    lv_obj_t *ta;
    const char *title;
    const char *path;
    char *content;
    size_t content_size;
    bool raw;
    bool reading;                /* Rendered markdown: use the reading font */
} viewer_ctx_t;

static viewer_ctx_t *s_viewer_active = NULL;
static void viewer_close_btn_cb(lv_event_t *e) { (void)e; if (s_viewer_active) { s_viewer_active->result = 0; surf_request_close(s_viewer_active->eg); } }

static bool viewer_surface_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    viewer_ctx_t *ctx = (viewer_ctx_t *)ctx_ptr;
    ctx->eg = eg;
    ctx->result = 0;
    s_viewer_active = ctx;
    /* Load file */
    if (ctx->path && ctx->path[0]) {
        FILE *f = fopen(ctx->path, "rb");
        if (f) {
            bool clipped = false;
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (sz < 0) sz = 0;
            if ((size_t)sz > P4_CONFIG_TUI_VIEW_MAX_BYTES) {
                sz = P4_CONFIG_TUI_VIEW_MAX_BYTES;
                clipped = true;
            }
            ctx->content = malloc((size_t)sz + 1);
            if (ctx->content) {
                size_t r = fread(ctx->content, 1, (size_t)sz, f);
                ctx->content[r] = '\0';
                ctx->content_size = r;
                /* Ensure printable: replace NUL etc */
                for (size_t i=0;i<r;i++) if (ctx->content[i]=='\0') ctx->content[i]=' ';
            }
            fclose(f);
            if (clipped) {
                /* Say so in the transcript: a silently cut view looked like a
                 * complete file. */
                shell_print_warning("view: %s exceeds %u KB; showing the first %u KB",
                                    ctx->path,
                                    (unsigned)(P4_CONFIG_TUI_VIEW_MAX_BYTES / 1024),
                                    (unsigned)(P4_CONFIG_TUI_VIEW_MAX_BYTES / 1024));
            }
        }
        /* Form feeds (print exports) would render as a control glyph in the
         * textarea; show them as a visible page-break rule. */
        if (ctx->content != NULL &&
            memchr(ctx->content, '\f', ctx->content_size) != NULL) {
            size_t need = markdown_expand_form_feeds(ctx->content, NULL, 0);
            char *expanded = malloc(need + 1);
            if (expanded != NULL) {
                markdown_expand_form_feeds(ctx->content, expanded, need + 1);
                free(ctx->content);
                ctx->content = expanded;
                ctx->content_size = strlen(expanded);
            }
        }

        /* Markdown / HTML branch: render the document, then strip SGR for the
         * plain textarea (it cannot render escapes). Rendered-plain reads
         * cleanly (no markup noise, aligned tables). Type test is the
         * central registry (components/filetype), not a local list. */
        if (ctx->content != NULL && !ctx->raw) {
            filetype_t kind = filetype_of(ctx->path);
            bool is_md = filetype_is_markdown(kind);
            bool is_html = filetype_is_html(kind);
            bool is_xml = filetype_is_xml(kind);

            if (is_md || is_html || is_xml) {
                size_t cap = ctx->content_size * 2 + 64;
                char *rendered = malloc(cap);
                char *plain = malloc(cap);
                if (rendered != NULL && plain != NULL) {
                    if (is_xml) {
                        if (dom_xml_render_ansi(ctx->content, ctx->content_size, rendered, cap,
                                                NULL, 0) == 0) {
                            rendered[0] = '\0';
                        }
                    } else if (is_html) {
                        html_render_ansi(ctx->content, rendered, cap);
                    } else {
                        markdown_render_doc(ctx->content, rendered, cap);
                    }
                    /* Strip SGR into a SEPARATE buffer: markdown_strip_ansi()
                     * NUL-terminates dst before reading src, so an in-place call
                     * (src == dst) always yields an empty string. */
                    markdown_strip_ansi(rendered, plain, cap);
                    free(ctx->content);
                    ctx->content = plain;
                    ctx->content_size = strlen(plain);
                    ctx->reading = true;
                    free(rendered);
                } else {
                    free(rendered);
                    free(plain);
                }
            }
        }
        if (!ctx->content) {
            ctx->content = strdup("(cannot open file)");
            ctx->content_size = ctx->content ? strlen(ctx->content) : 0;
        }
    } else {
        ctx->content = strdup("(no file)");
        ctx->content_size = ctx->content ? strlen(ctx->content) : 0;
    }

    lvgl_port_lock(0);
    lv_obj_t *surf = windows_enter_editor_mode();
    if (!surf) {
        lvgl_port_unlock();
        free(ctx->content);   /* open failed: close() will not run */
        ctx->content = NULL;
        s_viewer_active = NULL;
        return false;
    }
    ctx->panel = surf_create_container(surf);
    surf_create_title(ctx->panel, ctx->title ? ctx->title : (ctx->path ? ctx->path : "Viewer"));
    ctx->ta = lv_textarea_create(ctx->panel);
    lv_obj_set_size(ctx->ta, LV_PCT(100), LV_PCT(100));
    lv_textarea_set_text(ctx->ta, ctx->content ? ctx->content : "");
    lv_obj_set_style_text_font(ctx->ta,
                               ctx->reading ? windows_get_reading_font()
                                            : windows_get_terminal_font(), 0);
    if (ctx->reading) {
        /* Reader line spacing (typography polish). */
        lv_obj_set_style_text_line_space(ctx->ta,
                                         P4_CONFIG_READING_LINE_SPACING, 0);
    }
    lv_textarea_set_cursor_click_pos(ctx->ta, false);
    /* Long-press + drag text selection on the pager body (same core as the
     * TUI page and the transcript). */
    surf_text_sel_attach(ctx->ta);
    lv_obj_t *row = lv_obj_create(ctx->panel);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_t *btn = surf_create_button(row, "Close");
    lv_obj_add_event_cb(btn, viewer_close_btn_cb, LV_EVENT_CLICKED, NULL);
    // Refresh under the port lock (see dialog open).
    windows_refresh_editor_surface();
    lvgl_port_unlock();
    if (ctx->timeout_ms > 0) {
        ctx->timer = xTimerCreate("vw_tmr", pdMS_TO_TICKS(ctx->timeout_ms), pdFALSE, (void *)eg, surf_timeout_cb);
        if (ctx->timer) xTimerStart(ctx->timer, 0);
    }
    return true;
}

static void viewer_surface_close(void *ctx_ptr)
{
    viewer_ctx_t *ctx = (viewer_ctx_t *)ctx_ptr;
    if (ctx->timer) { xTimerStop(ctx->timer,0); xTimerDelete(ctx->timer,0); ctx->timer=NULL; }
    if (ctx->content) { free(ctx->content); ctx->content=NULL; }
    surf_text_sel_detach();
    lvgl_port_lock(0);
    if (ctx->panel) { surf_panel_closed(ctx->panel); lv_obj_del(ctx->panel); ctx->panel=NULL; ctx->ta=NULL; }
    windows_exit_editor_mode();
    lvgl_port_unlock();
    s_viewer_active=NULL;
    if (ctx->eg) xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSED);
}

static bool viewer_handle_usb_key(void *ctx_ptr, uint8_t key_code, uint8_t modifiers, char ascii)
{
    (void)ctx_ptr; (void)modifiers; (void)ascii;
    viewer_ctx_t *ctx = (viewer_ctx_t *)ctx_ptr;
    if (key_code==0x29 || key_code==0x28 || ascii=='q' || ascii=='Q') { ctx->result=0; surf_request_close(ctx->eg); return true; }
    return false;
}
static bool viewer_handle_serial_line(void *ctx_ptr, const char *line)
{
    viewer_ctx_t *ctx = (viewer_ctx_t *)ctx_ptr;
    if (!line) return false;
    if (strcasecmp(line,"q")==0 || strcasecmp(line,"quit")==0 || strcasecmp(line,"close")==0 || strcmp(line,"")==0) { ctx->result=0; surf_request_close(ctx->eg); return true; }
    return false;
}

static const modal_surface_t viewer_surface = {
    .name = "viewer",
    .open = viewer_surface_open,
    .close = viewer_surface_close,
    .handle_usb_key = viewer_handle_usb_key,
    .handle_serial_line = viewer_handle_serial_line,
    .reflow = surf_reflow,
    .abort_cancels = true,
};

int modal_viewer_run(const char *title, const char *file_path, uint32_t timeout_ms)
{
    viewer_ctx_t ctx = {0};
    char resolved[FB_MAX_PATH];
    int el=0;
    ctx.title = title;
    /* The viewer opens ctx.path directly, so resolve the shell's `sd:`/relative
     * form to a real VFS path here (one place, every caller). */
    if (file_path != NULL &&
        shell_fs_resolve_path(file_path, resolved, sizeof(resolved)) == ESP_OK) {
        ctx.path = resolved;
    } else {
        ctx.path = file_path;
    }
    ctx.timeout_ms = timeout_ms;
    ctx.raw = false;
    if (modal_surface_run(&viewer_surface, &ctx, &el) != ESP_OK) return -1;
    return 0;
}

/** Viewer with explicit raw control (view --raw bypasses Markdown). */
int modal_viewer_run_raw(const char *title, const char *file_path, uint32_t timeout_ms, bool raw)
{
    viewer_ctx_t ctx = {0};
    char resolved[FB_MAX_PATH];
    int el=0;
    ctx.title = title;
    if (file_path != NULL &&
        shell_fs_resolve_path(file_path, resolved, sizeof(resolved)) == ESP_OK) {
        ctx.path = resolved;
    } else {
        ctx.path = file_path;
    }
    ctx.timeout_ms = timeout_ms;
    ctx.raw = raw;
    if (modal_surface_run(&viewer_surface, &ctx, &el) != ESP_OK) return -1;
    return 0;
}

/* ========================================================================
 * IMAGE VIEWER (BMP)
 * ======================================================================== */

typedef struct {
    EventGroupHandle_t eg;
    int result;
    uint32_t timeout_ms;
    TimerHandle_t timer;
    lv_obj_t *panel;
    const char *title;
    const char *path;
    bool fit;
    gfx_surface_t surface;
    bool surface_is_imgdec;   /**< true when surface.px came from imgdec_free() */
    uint8_t *file;
    bool vga;                 /**< opt-in indexed backdrop, off by default */
    gfx_surface_t vga_surface; /**< private indexed canvas (owned when vga) */
    lv_obj_t *vga_backdrop;   /**< LVGL canvas showing the indexed palette */
} image_ctx_t;

static image_ctx_t *s_image_active = NULL;

/** Free the viewer surface through the decoder that produced it (one owner). */
static void image_surface_free(image_ctx_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    if (ctx->surface_is_imgdec) {
        imgdec_image_t imd = { ctx->surface.px, ctx->surface.w, ctx->surface.h };
        imgdec_free(&imd);
    } else {
        gfx_surface_free(&ctx->surface);
    }
    ctx->surface.px = NULL;
    ctx->surface.w = 0;
    ctx->surface.h = 0;
    ctx->surface_is_imgdec = false;
}

static void image_close_btn_cb(lv_event_t *e)
{
    (void)e;
    if (s_image_active) {
        s_image_active->result = 0;
        surf_request_close(s_image_active->eg);
    }
}

static bool image_surface_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    image_ctx_t *ctx = (image_ctx_t *)ctx_ptr;
    gfx_bmp_info_t info;
    window_rect_t rect;
    FILE *f = NULL;
    long sz = 0;
    int tw;
    int th;
    int native_w = 0;
    int native_h = 0;
    lv_obj_t *surf;
    lv_obj_t *holder;
    lv_obj_t *canvas;
    lv_obj_t *row;
    lv_obj_t *btn;

    ctx->eg = eg;
    ctx->result = 0;
    s_image_active = ctx;

    if (ctx->path == NULL || ctx->path[0] == '\0') {
        s_image_active = NULL;
        return false;
    }

    /* Read the file into one bounded buffer (the same stager the gfx verb
     * uses); the pure decoder in components/gfx does the rest. */
    f = fopen(ctx->path, "rb");
    if (f == NULL) {
        s_image_active = NULL;
        return false;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (sz = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        s_image_active = NULL;
        return false;
    }
    if (sz < 4 || (uint64_t)sz > P4_CONFIG_IMAGE_MAX_BYTES) {
        fclose(f);
        s_image_active = NULL;
        return false;
    }
    ctx->file = malloc((size_t)sz);
    if (ctx->file == NULL) {
        fclose(f);
        s_image_active = NULL;
        return false;
    }
    if (fread(ctx->file, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f);
        free(ctx->file);
        ctx->file = NULL;
        s_image_active = NULL;
        return false;
    }
    fclose(f);

    if (ctx->vga) {
        /* Opt-in path: ONE imagefile decode and ONE quantiser, into a private
         * indexed canvas. The RGB565 decode below is skipped entirely. */
        if (!vga_adapter_decode(ctx->file, (size_t)sz,
                                P4_CONFIG_VGA_W, P4_CONFIG_VGA_H,
                                &ctx->vga_surface)) {
            free(ctx->file);
            ctx->file = NULL;
            s_image_active = NULL;
            return false;
        }
    } else {
    {
        imgdec_format_t fmt = imgdec_probe(ctx->file, (size_t)sz, &native_w, &native_h);
        bool is_compressed = (fmt == IMGDEC_FMT_PNG || fmt == IMGDEC_FMT_JPEG);
        int src_w;
        int src_h;

        if (!is_compressed) {
            if (!gfx_bmp_parse_header_ex(ctx->file, (size_t)sz, &info,
                                         GFX_IMAGE_MAX_W, GFX_IMAGE_MAX_H)) {
                free(ctx->file);
                ctx->file = NULL;
                s_image_active = NULL;
                return false;
            }
            src_w = info.w;
            src_h = info.h;
        } else {
            src_w = native_w;
            src_h = native_h;
        }

        /* Fit into the live transcript region, leaving room for the title and
         * the Close row. The source is decoded straight to that target, so a
         * large image never allocates its native buffer. */
        rect = windows_get_rect(WINDOW_REGION_TRANSCRIPT);
        {
            int avail_w = (rect.width > 32) ? (int)rect.width - 32 : (int)rect.width;
            int avail_h = (rect.height > 80) ? (int)rect.height - 80 : (int)rect.height;

            if (ctx->fit) {
                gfx_bmp_fit(src_w, src_h, avail_w, avail_h, &tw, &th);
            } else {
                tw = src_w;
                th = src_h;
            }
        }
        if (is_compressed) {
            imgdec_image_t imd;

            if (!imgdec_decode_scaled(ctx->file, (size_t)sz, tw, th, &imd)) {
                free(ctx->file);
                ctx->file = NULL;
                s_image_active = NULL;
                return false;
            }
            ctx->surface.px = imd.pixels;
            ctx->surface.w = imd.width;
            ctx->surface.h = imd.height;
            ctx->surface_is_imgdec = true;
        } else {
            if (!gfx_bmp_decode_scaled_565(ctx->file, (size_t)sz, &info, tw, th,
                                            &ctx->surface)) {
                free(ctx->file);
                ctx->file = NULL;
                s_image_active = NULL;
                return false;
            }
            ctx->surface_is_imgdec = false;
        }
    }
    }
    free(ctx->file);
    ctx->file = NULL;

    lvgl_port_lock(0);
    surf = windows_enter_editor_mode();
    if (surf == NULL) {
        lvgl_port_unlock();
        image_surface_free(ctx);
        if (ctx->vga) {
            vga_adapter_free(&ctx->vga_surface);
        }
        s_image_active = NULL;
        return false;
    }
    /* Opt-in indexed backdrop: the quantised canvas is presented behind the
     * DOS boxed frame, not as a second modal runtime or a second raster. */
    if (ctx->vga && vga_adapter_is_indexed(&ctx->vga_surface)) {
        ctx->vga_backdrop = lv_canvas_create(surf);
        if (ctx->vga_backdrop != NULL) {
            lv_canvas_set_buffer(ctx->vga_backdrop, ctx->vga_surface.px,
                                 ctx->vga_surface.w, ctx->vga_surface.h,
                                 LV_COLOR_FORMAT_RGB565);
            lv_obj_set_size(ctx->vga_backdrop, LV_PCT(100), LV_PCT(100));
            lv_obj_set_pos(ctx->vga_backdrop, 0, 0);
            lv_obj_set_ignore_layout(ctx->vga_backdrop, true);
            lv_obj_set_scrollable(ctx->vga_backdrop, false);
            lv_obj_set_clickable(ctx->vga_backdrop, false);
            lv_obj_set_style_border_width(ctx->vga_backdrop, 0, 0);
        }
    }
    ctx->panel = surf_create_container(surf);
    if (ctx->vga) {
        /* Leave the DOS frame narrower than the region so the indexed canvas
         * behind it is visible. Default (non-VGA) geometry is untouched. */
        lv_obj_set_width(ctx->panel, LV_PCT(85));
        lv_obj_center(ctx->panel);
    }
    surf_create_title(ctx->panel, ctx->title ? ctx->title : (ctx->path ? ctx->path : "Image"));

    holder = lv_obj_create(ctx->panel);
    lv_obj_set_size(holder, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_grow(holder, 1);
    lv_obj_set_style_bg_opa(holder, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(holder, 0, 0);
    lv_obj_set_style_pad_all(holder, 0, 0);
    lv_obj_set_scrollable(holder, false);
    canvas = lv_canvas_create(holder);
    if (ctx->vga && vga_adapter_is_indexed(&ctx->vga_surface)) {
        lv_canvas_set_buffer(canvas, ctx->vga_surface.px,
                             ctx->vga_surface.w, ctx->vga_surface.h,
                             LV_COLOR_FORMAT_RGB565);
    } else {
        lv_canvas_set_buffer(canvas, ctx->surface.px, ctx->surface.w,
                             ctx->surface.h, LV_COLOR_FORMAT_RGB565);
    }
    lv_obj_center(canvas);

    row = lv_obj_create(ctx->panel);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    btn = surf_create_button(row, "Close");
    lv_obj_add_event_cb(btn, image_close_btn_cb, LV_EVENT_CLICKED, NULL);
    windows_refresh_editor_surface();
    lvgl_port_unlock();
    if (ctx->timeout_ms > 0) {
        ctx->timer = xTimerCreate("img_tmr", pdMS_TO_TICKS(ctx->timeout_ms), pdFALSE,
                                  (void *)eg, surf_timeout_cb);
        if (ctx->timer) xTimerStart(ctx->timer, 0);
    }

    return true;
}

static void image_surface_close(void *ctx_ptr)
{
    image_ctx_t *ctx = (image_ctx_t *)ctx_ptr;

    if (ctx->timer) {
        xTimerStop(ctx->timer, 0);
        xTimerDelete(ctx->timer, 0);
        ctx->timer = NULL;
    }
    lvgl_port_lock(0);
    if (ctx->vga_backdrop != NULL) {
        lv_obj_del(ctx->vga_backdrop);
        ctx->vga_backdrop = NULL;
    }
    if (ctx->panel) {
        surf_panel_closed(ctx->panel); lv_obj_del(ctx->panel); /* deletes the canvas node first */
        ctx->panel = NULL;
    }
    windows_exit_editor_mode();
    lvgl_port_unlock();
    image_surface_free(ctx); /* safe now the canvas is gone */
    if (ctx->vga) {
        vga_adapter_free(&ctx->vga_surface);
    }
    if (ctx->file) {
        free(ctx->file);
        ctx->file = NULL;
    }
    s_image_active = NULL;
    if (ctx->eg) xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSED);
}

static bool image_handle_usb_key(void *ctx_ptr, uint8_t key_code, uint8_t modifiers, char ascii)
{
    image_ctx_t *ctx = (image_ctx_t *)ctx_ptr;

    (void)modifiers;
    if (key_code == 0x29 || key_code == 0x28 || ascii == 'q' || ascii == 'Q') {
        ctx->result = 0;
        surf_request_close(ctx->eg);
        return true;
    }
    return false;
}

static bool image_handle_serial_line(void *ctx_ptr, const char *line)
{
    image_ctx_t *ctx = (image_ctx_t *)ctx_ptr;

    if (line == NULL) {
        return false;
    }
    if (strcasecmp(line, "q") == 0 || strcasecmp(line, "quit") == 0 ||
        strcasecmp(line, "close") == 0 || strcmp(line, "") == 0) {
        ctx->result = 0;
        surf_request_close(ctx->eg);
        return true;
    }
    return false;
}

static const modal_surface_t image_surface = {
    .name = "imageview",
    .open = image_surface_open,
    .close = image_surface_close,
    .handle_usb_key = image_handle_usb_key,
    .handle_serial_line = image_handle_serial_line,
    .reflow = surf_reflow,
    .abort_cancels = true,
};

int modal_image_run_vga(const char *title, const char *file_path,
                        uint32_t timeout_ms, bool fit, bool vga)
{
    image_ctx_t ctx = {0};
    int el = 0;

    ctx.title = title;
    ctx.path = file_path;
    ctx.timeout_ms = timeout_ms;
    ctx.fit = fit;
    ctx.vga = vga;
    if (modal_surface_run(&image_surface, &ctx, &el) != ESP_OK) {
        return -1;
    }
    return 0;
}

int modal_image_run(const char *title, const char *file_path,
                    uint32_t timeout_ms, bool fit)
{
    return modal_image_run_vga(title, file_path, timeout_ms, fit, false);
}

/* ========================================================================
 * HEXVIEW
 * ======================================================================== */

typedef struct {
    EventGroupHandle_t eg;
    int result;
    uint32_t timeout_ms;
    TimerHandle_t timer;
    lv_obj_t *panel;
    lv_obj_t *ta;
    const char *title;
    const char *path;
    char *content;
    /* In-memory source (debug mem/disk dumps). When mem_bytes is not NULL
     * the file path is ignored and mem_base is the printed base address. */
    const uint8_t *mem_bytes;
    size_t mem_len;
    uint32_t mem_base;
} hex_ctx_t;

static hex_ctx_t *s_hex_active = NULL;
static void hex_close_btn_cb(lv_event_t *e) { (void)e; if (s_hex_active) { s_hex_active->result = 0; surf_request_close(s_hex_active->eg); } }

static bool hex_surface_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    hex_ctx_t *ctx = (hex_ctx_t *)ctx_ptr;
    ctx->eg = eg;
    ctx->result = 0;
    s_hex_active = ctx;
    /* Load binary and format hex dump */
    FILE *f = (ctx->mem_bytes == NULL) ? (ctx->path ? fopen(ctx->path, "rb") : NULL) : NULL;
    size_t max_bytes = P4_CONFIG_TUI_VIEW_MAX_BYTES;
    if (ctx->mem_bytes != NULL) {
        /* In-memory dump: same row formatter as the file path, with the
         * caller-supplied base address in the offset column. */
        size_t r = ctx->mem_len;
        size_t lines;
        size_t cap;
        if (r > max_bytes) {
            r = max_bytes;
        }
        lines = (r + 15) / 16;
        cap = lines * 80 + 32;
        if (r > 0) {
            ctx->content = malloc(cap);
        }
        if (ctx->content) {
            size_t pos = 0;
            size_t off;
            for (off = 0; off < r; off += 16) {
                size_t row = (r - off > 16) ? 16 : (r - off);
                int n = strutil_format_hex_row(ctx->content + pos, cap - pos,
                                               ctx->mem_base + (uint32_t)off,
                                               ctx->mem_bytes + off, row);
                if (n < 0) { pos = cap - 1; break; }
                pos += (size_t)n;
                if (pos >= cap - 1) { pos = cap - 1; break; }
            }
            ctx->content[pos] = '\0';
        }
        if (!ctx->content) ctx->content = strdup("(no data)");
    } else if (f) {
        bool clipped = false;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz < 0) sz = 0;
        if ((size_t)sz > max_bytes) {
            sz = (long)max_bytes;
            clipped = true;
        }
        uint8_t *buf = malloc((size_t)sz);
        size_t r = buf ? fread(buf, 1, (size_t)sz, f) : 0;
        fclose(f);
        if (buf && r>0) {
            /* Each line: 8 hex offset + 16 bytes hex + ascii -> ~80 chars.
             * Rows render through the shared strutil formatter so the modal
             * and the `debug` text dumps stay byte-identical. */
            size_t lines = (r + 15) / 16;
            size_t cap = lines * 80 + 32;
            ctx->content = malloc(cap);
            if (ctx->content) {
                size_t pos = 0;
                size_t off;
                for (off=0; off<r; off+=16) {
                    size_t row = (r - off > 16) ? 16 : (r - off);
                    int n = strutil_format_hex_row(ctx->content+pos, cap-pos,
                                                   (uint32_t)off, buf+off, row);
                    if (n<0) { pos = cap-1; break; }
                    pos += (size_t)n;
                    if (pos >= cap-1) { pos = cap-1; break; }
                }
                ctx->content[pos] = '\0';
            }
        }
        free(buf);
        if (!ctx->content) ctx->content = strdup("(cannot read file)");
        if (clipped) {
            shell_print_warning("hexview: %s exceeds %u KB; showing the first %u KB",
                                ctx->path ? ctx->path : "?",
                                (unsigned)(max_bytes / 1024),
                                (unsigned)(max_bytes / 1024));
        }
    } else {
        ctx->content = strdup("(cannot open file)");
    }

    lvgl_port_lock(0);
    lv_obj_t *surf = windows_enter_editor_mode();
    if (!surf) {
        lvgl_port_unlock();
        free(ctx->content);   /* open failed: close() will not run */
        ctx->content = NULL;
        s_hex_active = NULL;
        return false;
    }
    ctx->panel = surf_create_container(surf);
    surf_create_title(ctx->panel, ctx->title ? ctx->title : (ctx->path ? ctx->path : "Hexview"));
    ctx->ta = lv_textarea_create(ctx->panel);
    lv_obj_set_size(ctx->ta, LV_PCT(100), LV_PCT(100));
    lv_textarea_set_text(ctx->ta, ctx->content ? ctx->content : "");
    lv_obj_set_style_text_font(ctx->ta, windows_get_terminal_font(), 0);
    /* Hex rows are a fixed-width grid: the same character selection as the
     * text pager, on the same shared core. */
    surf_text_sel_attach(ctx->ta);
    lv_obj_t *row = lv_obj_create(ctx->panel);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_t *btn = surf_create_button(row, "Close");
    lv_obj_add_event_cb(btn, hex_close_btn_cb, LV_EVENT_CLICKED, NULL);
    // Refresh under the port lock (see dialog open).
    windows_refresh_editor_surface();
    lvgl_port_unlock();
    if (ctx->timeout_ms > 0) {
        ctx->timer = xTimerCreate("hx_tmr", pdMS_TO_TICKS(ctx->timeout_ms), pdFALSE, (void *)eg, surf_timeout_cb);
        if (ctx->timer) xTimerStart(ctx->timer, 0);
    }
    return true;
}

static void hex_surface_close(void *ctx_ptr)
{
    hex_ctx_t *ctx = (hex_ctx_t *)ctx_ptr;
    if (ctx->timer) { xTimerStop(ctx->timer,0); xTimerDelete(ctx->timer,0); ctx->timer=NULL; }
    if (ctx->content) { free(ctx->content); ctx->content=NULL; }
    surf_text_sel_detach();
    lvgl_port_lock(0);
    if (ctx->panel) { surf_panel_closed(ctx->panel); lv_obj_del(ctx->panel); ctx->panel=NULL; ctx->ta=NULL; }
    windows_exit_editor_mode();
    lvgl_port_unlock();
    s_hex_active=NULL;
    if (ctx->eg) xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSED);
}

static bool hex_handle_usb_key(void *ctx_ptr, uint8_t key_code, uint8_t modifiers, char ascii)
{
    (void)ctx_ptr; (void)modifiers; (void)ascii;
    hex_ctx_t *ctx = (hex_ctx_t *)ctx_ptr;
    if (key_code==0x29 || key_code==0x28 || ascii=='q' || ascii=='Q') { ctx->result=0; surf_request_close(ctx->eg); return true; }
    return false;
}
static bool hex_handle_serial_line(void *ctx_ptr, const char *line)
{
    hex_ctx_t *ctx = (hex_ctx_t *)ctx_ptr;
    if (!line) return false;
    if (strcasecmp(line,"q")==0 || strcasecmp(line,"quit")==0 || strcasecmp(line,"close")==0 || strcmp(line,"")==0) { ctx->result=0; surf_request_close(ctx->eg); return true; }
    return false;
}

static const modal_surface_t hex_surface = {
    .name = "hexview",
    .open = hex_surface_open,
    .close = hex_surface_close,
    .handle_usb_key = hex_handle_usb_key,
    .handle_serial_line = hex_handle_serial_line,
    .reflow = surf_reflow,
    .abort_cancels = true,
};

int modal_hexview_run(const char *title, const char *file_path, uint32_t timeout_ms)
{
    hex_ctx_t ctx = {0};
    char resolved[FB_MAX_PATH];
    int el=0;
    ctx.title = title;
    if (file_path != NULL &&
        shell_fs_resolve_path(file_path, resolved, sizeof(resolved)) == ESP_OK) {
        ctx.path = resolved;
    } else {
        ctx.path = file_path;
    }
    ctx.timeout_ms = timeout_ms;
    if (modal_surface_run(&hex_surface, &ctx, &el) != ESP_OK) return -1;
    return 0;
}

int modal_hexview_run_buf(const char *title, const uint8_t *bytes, size_t len,
                          uint32_t base_addr, uint32_t timeout_ms)
{
    hex_ctx_t ctx = {0};
    int el=0;
    ctx.title = title;
    ctx.path = NULL;
    ctx.mem_bytes = bytes;
    ctx.mem_len = len;
    ctx.mem_base = base_addr;
    ctx.timeout_ms = timeout_ms;
    if (bytes == NULL || len == 0) return -1;
    if (modal_surface_run(&hex_surface, &ctx, &el) != ESP_OK) return -1;
    return 0;
}

/* ========================================================================
 * FORM (multi-field editor for batch apps)
 * ======================================================================== */

typedef struct {
    EventGroupHandle_t eg;
    int result;
    uint32_t timeout_ms;
    TimerHandle_t timer;
    lv_obj_t *panel;
    const char *title;
    modal_form_field_t *fields;
    int count;
    lv_obj_t *widgets[MODAL_FORM_MAX_FIELDS];
    /* v1.5 form extension: focus walking + configurable button labels. */
    int focus;
    const char *accept_label;
    const char *cancel_label;
    int *out_focus;
} form_ctx_t;

static form_ctx_t *s_form_active = NULL;

static void form_ok_cb(lv_event_t *e)
{
    (void)e;
    if (s_form_active) { s_form_active->result = 0; surf_request_close(s_form_active->eg); }
}

static void form_cancel_cb(lv_event_t *e)
{
    (void)e;
    if (s_form_active) { s_form_active->result = -1; surf_request_close(s_form_active->eg); }
}

/** Split a `a|b|c` option list into a newline-joined roller string. */
static void form_options_to_roller(const char *options, char *out, size_t out_size)
{
    size_t used = 0;
    const char *p = options ? options : "";

    out[0] = '\0';
    while (*p != '\0' && used + 2 < out_size) {
        if (*p == '|') {
            out[used++] = '\n';
        } else {
            out[used++] = *p;
        }
        p++;
    }
    out[used] = '\0';
}

/** Highlight the focused field. Callers hold the LVGL port lock (open/close),
 *  except the USB handler, which runs on the single command worker. */
static void form_apply_focus(form_ctx_t *ctx)
{
    int i;

    if (ctx == NULL) {
        return;
    }
    for (i = 0; i < ctx->count && i < MODAL_FORM_MAX_FIELDS; i++) {
        lv_obj_t *w = ctx->widgets[i];
        if (w == NULL) {
            continue;
        }
        if (i == ctx->focus) {
            lv_obj_add_state(w, LV_STATE_FOCUSED);
        } else {
            lv_obj_clear_state(w, LV_STATE_FOCUSED);
        }
    }
}

static bool form_surface_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    form_ctx_t *ctx = (form_ctx_t *)ctx_ptr;
    int i;

    ctx->eg = eg;
    ctx->result = -1;
    ctx->focus = modal_focus_clamp(ctx->focus, ctx->count);
    s_form_active = ctx;
    lvgl_port_lock(0);
    lv_obj_t *surf = windows_enter_editor_mode();
    if (!surf) { lvgl_port_unlock(); s_form_active = NULL; return false; }
    ctx->panel = surf_create_container(surf);
    surf_create_title(ctx->panel, ctx->title ? ctx->title : "Form");

    for (i = 0; i < ctx->count && i < MODAL_FORM_MAX_FIELDS; i++) {
        modal_form_field_t *f = &ctx->fields[i];
        lv_obj_t *label = lv_label_create(ctx->panel);
        lv_label_set_text(label, f->label ? f->label : "");
        lv_obj_set_width(label, LV_PCT(100));

        switch (f->type) {
        case MODAL_FORM_PASSWORD:
        case MODAL_FORM_TEXT: {
            lv_obj_t *ta = lv_textarea_create(ctx->panel);
            lv_obj_set_width(ta, LV_PCT(100));
            lv_textarea_set_one_line(ta, true);
            lv_textarea_set_password_mode(ta, f->type == MODAL_FORM_PASSWORD);
            surf_style_textarea(ta);
            if (f->value && f->value[0] != '\0') {
                lv_textarea_set_text(ta, f->value);
            }
            ctx->widgets[i] = ta;
            break;
        }
        case MODAL_FORM_CHECK: {
            lv_obj_t *cb = lv_checkbox_create(ctx->panel);
            lv_checkbox_set_text(cb, "");
            lv_obj_set_style_text_color(cb, lv_color_hex(theme_current()->text_body), 0);
            if (f->value && (strcmp(f->value, "1") == 0 || strcasecmp(f->value, "on") == 0 ||
                             strcasecmp(f->value, "true") == 0 || strcasecmp(f->value, "yes") == 0)) {
                lv_obj_add_state(cb, LV_STATE_CHECKED);
            }
            ctx->widgets[i] = cb;
            break;
        }
        case MODAL_FORM_SELECT: {
            char opts[MODAL_FORM_OPTIONS_BYTES];
            const theme_t *th = theme_current();
            lv_obj_t *roller = lv_roller_create(ctx->panel);
            lv_obj_set_width(roller, LV_PCT(100));
            lv_obj_set_style_bg_color(roller, lv_color_hex(th->bg_input_row), LV_PART_MAIN);
            lv_obj_set_style_text_color(roller, lv_color_hex(th->text_body), LV_PART_MAIN);
            lv_obj_set_style_border_color(roller, lv_color_hex(th->modal_panel_border), LV_PART_MAIN);
            lv_obj_set_style_border_width(roller, 1, LV_PART_MAIN);
            lv_obj_set_style_radius(roller, 0, LV_PART_MAIN);
            lv_obj_set_style_bg_color(roller, lv_color_hex(th->text), LV_PART_SELECTED);
            lv_obj_set_style_text_color(roller, lv_color_hex(th->bg_transcript), LV_PART_SELECTED);
            form_options_to_roller(f->options, opts, sizeof(opts));
            lv_roller_set_options(roller, opts, LV_ROLLER_MODE_NORMAL);
            if (f->value && f->value[0] != '\0') {
                /* Prefill the roller with the stored value when it matches an
                 * option (options are '|'-separated in f->options). */
                int idx = 0;
                const char *p = f->options;
                while (p != NULL) {
                    const char *bar = strchr(p, '|');
                    size_t len = bar ? (size_t)(bar - p) : strlen(p);
                    if (len == strlen(f->value) &&
                        strncmp(p, f->value, len) == 0) {
                        lv_roller_set_selected(roller, (uint16_t)idx, LV_ANIM_OFF);
                        break;
                    }
                    idx++;
                    p = bar ? bar + 1 : NULL;
                }
            }
            ctx->widgets[i] = roller;
            break;
        }
        case MODAL_FORM_RANGE: {
            const theme_t *th = theme_current();
            lv_obj_t *slider = lv_slider_create(ctx->panel);
            lv_obj_set_width(slider, LV_PCT(100));
            lv_obj_set_style_bg_color(slider, lv_color_hex(th->bg_input_row), LV_PART_MAIN);
            lv_obj_set_style_bg_color(slider, lv_color_hex(th->text), LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(slider, lv_color_hex(th->text), LV_PART_KNOB);
            lv_slider_set_range(slider, f->min, f->max > f->min ? f->max : f->min + 1);
            if (f->value && f->value[0] != '\0') {
                lv_slider_set_value(slider, atoi(f->value), LV_ANIM_OFF);
            } else {
                lv_slider_set_value(slider, f->min, LV_ANIM_OFF);
            }
            ctx->widgets[i] = slider;
            break;
        }
        default:
            ctx->widgets[i] = NULL;
            break;
        }
    }

    lv_obj_t *row = lv_obj_create(ctx->panel);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_t *b1 = surf_create_button(row, ctx->accept_label ? ctx->accept_label : "OK");
    lv_obj_add_event_cb(b1, form_ok_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *b2 = surf_create_button(row, ctx->cancel_label ? ctx->cancel_label : "Cancel");
    lv_obj_add_event_cb(b2, form_cancel_cb, LV_EVENT_CLICKED, NULL);
    form_apply_focus(ctx);

    /* Bind the on-screen keyboard to the first editable field so the touch
     * keyboard can type into the form. */
    for (i = 0; i < ctx->count && i < MODAL_FORM_MAX_FIELDS; i++) {
        if ((ctx->fields[i].type == MODAL_FORM_TEXT ||
             ctx->fields[i].type == MODAL_FORM_PASSWORD) &&
            ctx->widgets[i] != NULL) {
            keyboard_bind_textarea((lv_obj_t *)ctx->widgets[i]);
            break;
        }
    }

    windows_refresh_editor_surface();
    lvgl_port_unlock();
    if (ctx->timeout_ms > 0) {
        ctx->timer = xTimerCreate("form_tmr", pdMS_TO_TICKS(ctx->timeout_ms), pdFALSE,
                                  (void *)eg, surf_timeout_cb);
        if (ctx->timer) xTimerStart(ctx->timer, 0);
    }

    return true;
}

static void form_surface_close(void *ctx_ptr)
{
    form_ctx_t *ctx = (form_ctx_t *)ctx_ptr;
    int i;

    if (ctx->timer) { xTimerStop(ctx->timer, 0); xTimerDelete(ctx->timer, 0); ctx->timer = NULL; }
    lvgl_port_lock(0);
    keyboard_bind_textarea(NULL);
    if (ctx->result == 0) {
        for (i = 0; i < ctx->count && i < MODAL_FORM_MAX_FIELDS; i++) {
            modal_form_field_t *f = &ctx->fields[i];
            lv_obj_t *w = ctx->widgets[i];
            if (w == NULL || f->value == NULL || f->value_size == 0) {
                continue;
            }
            switch (f->type) {
            case MODAL_FORM_TEXT:
            case MODAL_FORM_PASSWORD: {
                const char *txt = lv_textarea_get_text(w);
                snprintf(f->value, f->value_size, "%s", txt ? txt : "");
                break;
            }
            case MODAL_FORM_CHECK:
                snprintf(f->value, f->value_size, "%d",
                         lv_obj_has_state(w, LV_STATE_CHECKED) ? 1 : 0);
                break;
            case MODAL_FORM_SELECT: {
                char sel[64];
                lv_roller_get_selected_str(w, sel, sizeof(sel));
                snprintf(f->value, f->value_size, "%s", sel);
                break;
            }
            case MODAL_FORM_RANGE:
                snprintf(f->value, f->value_size, "%d", (int)lv_slider_get_value(w));
                break;
            default:
                break;
            }
        }
    }
    if (ctx->panel) { surf_panel_closed(ctx->panel); lv_obj_del(ctx->panel); ctx->panel = NULL; }
    windows_exit_editor_mode();
    lvgl_port_unlock();
    s_form_active = NULL;
    if (ctx->out_focus != NULL) {
        *ctx->out_focus = ctx->focus;
    }
    if (ctx->eg) xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSED);
}

static bool form_handle_usb_key(void *ctx_ptr, uint8_t key_code, uint8_t modifiers, char ascii)
{
    form_ctx_t *ctx = (form_ctx_t *)ctx_ptr;
    int next;
    uint8_t nav_key;

    (void)modifiers; (void)ascii;
    if (key_code == MODAL_KEY_ESC) { ctx->result = -1; surf_request_close(ctx->eg); return true; }
    if (key_code == MODAL_KEY_ENTER) { ctx->result = 0; surf_request_close(ctx->eg); return true; }
    /* Focus walking goes through the same descriptor hook the runtime reaches
     * via shell_command_ops_t.modal_handle_usb_key - no second input path. */
    nav_key = (key_code == 0x2bu) ? (uint8_t)MODAL_KEY_DOWN : key_code;  /* Tab */
    if (modal_focus_move(nav_key, ctx->count, ctx->focus, 1, &next)) {
        ctx->focus = next;
        form_apply_focus(ctx);
        return true;
    }
    return false;
}

static bool form_handle_serial_line(void *ctx_ptr, const char *line)
{
    form_ctx_t *ctx = (form_ctx_t *)ctx_ptr;

    if (line == NULL) return false;
    if (strcasecmp(line, "ok") == 0 || strcasecmp(line, "y") == 0) {
        ctx->result = 0;
        surf_request_close(ctx->eg);
        return true;
    }
    if (strcasecmp(line, "cancel") == 0 || strcasecmp(line, "q") == 0) {
        ctx->result = -1;
        surf_request_close(ctx->eg);
        return true;
    }
    return true;   /* consume; form editing is on-screen / USB */
}

static const modal_surface_t form_surface = {
    .name = "form",
    .open = form_surface_open,
    .close = form_surface_close,
    .handle_usb_key = form_handle_usb_key,
    .handle_serial_line = form_handle_serial_line,
    .reflow = surf_reflow,
    .abort_cancels = true,
};

int modal_form_run(const char *title, modal_form_field_t *fields, int count,
                   uint32_t timeout_ms)
{
    form_ctx_t ctx = {0};
    int errorlevel = 0;

    if (fields == NULL || count <= 0 || count > MODAL_FORM_MAX_FIELDS) {
        return -1;
    }
    ctx.title = title;
    ctx.fields = fields;
    ctx.count = count;
    ctx.timeout_ms = timeout_ms;
    if (modal_surface_run(&form_surface, &ctx, &errorlevel) != ESP_OK) {
        return -1;
    }
    return (ctx.result == 0) ? 0 : -1;
}

/* The extended form is the same surface behaviour behind a second ready-made
 * descriptor: configurable labels + focus output. Abort still cancels. */
static const modal_surface_t form_ex_surface = {
    .name = "form-ex",
    .open = form_surface_open,
    .close = form_surface_close,
    .handle_usb_key = form_handle_usb_key,
    .handle_serial_line = form_handle_serial_line,
    .reflow = surf_reflow,
    .abort_cancels = true,
};

int modal_form_run_ex(const char *title, modal_form_field_t *fields, int count,
                      const char *accept_label, const char *cancel_label,
                      uint32_t timeout_ms, int *out_focus)
{
    form_ctx_t ctx = {0};
    int errorlevel = 0;

    if (fields == NULL || count <= 0 || count > MODAL_FORM_MAX_FIELDS) {
        return -1;
    }
    ctx.title = title;
    ctx.fields = fields;
    ctx.count = count;
    ctx.accept_label = accept_label;
    ctx.cancel_label = cancel_label;
    ctx.out_focus = out_focus;
    ctx.timeout_ms = timeout_ms;
    if (modal_surface_run(&form_ex_surface, &ctx, &errorlevel) != ESP_OK) {
        return -1;
    }
    return (ctx.result == 0) ? 0 : -1;
}

/* ========================================================================
 * PICKER - scrollable list with focus navigation + async focus repaint
 * ======================================================================== */

typedef struct {
    EventGroupHandle_t eg;
    int result;
    int focus;
    int count;
    int cols;
    const char **items;
    const char *title;
    const char *display;
    const char *status;
    const char *hint;
    uint32_t timeout_ms;
    TimerHandle_t timer;
    lv_obj_t *panel;
    lv_obj_t *list;
} picker_ctx_t;

static picker_ctx_t *s_picker_active = NULL;

static void picker_select_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_picker_active != NULL && idx >= 0 && idx < s_picker_active->count) {
        s_picker_active->result = idx;
        s_picker_active->focus = idx;
        surf_request_close(s_picker_active->eg);
    }
}

/** Touch/console focus change: record the index and signal the worker. The
 *  repaint itself happens in picker_service(), i.e. on the one session loop. */
static void picker_focus_cb(lv_event_t *e)
{
    picker_ctx_t *ctx = s_picker_active;
    int idx;

    if (ctx == NULL) {
        return;
    }
    idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= ctx->count || idx == ctx->focus) {
        return;
    }
    ctx->focus = idx;
    xEventGroupSetBits(ctx->eg, MODAL_EVENT_FOCUS_CHANGED);
}

static void picker_apply_focus(picker_ctx_t *ctx)
{
    int i;

    if (ctx == NULL || ctx->list == NULL) {
        return;
    }
    for (i = 0; i < ctx->count; i++) {
        lv_obj_t *btn = lv_obj_get_child(ctx->list, i);
        if (btn != NULL) {
            surf_style_item(btn, lv_obj_get_child(btn, 0), i == ctx->focus);
        }
    }
    if (ctx->focus >= 0 && ctx->focus < ctx->count) {
        lv_obj_t *btn = lv_obj_get_child(ctx->list, ctx->focus);
        if (btn != NULL) {
            lv_obj_scroll_to_view(btn, LV_ANIM_OFF);
        }
    }
}

static bool picker_surface_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    picker_ctx_t *ctx = (picker_ctx_t *)ctx_ptr;
    int i;

    ctx->eg = eg;
    ctx->result = -1;
    ctx->focus = modal_focus_clamp(ctx->focus, ctx->count);
    s_picker_active = ctx;
    if (ctx->count <= 0 || ctx->items == NULL) {
        s_picker_active = NULL;
        return false;
    }
    lvgl_port_lock(0);
    lv_obj_t *surf = windows_enter_editor_mode();
    if (!surf) {
        lvgl_port_unlock();
        s_picker_active = NULL;
        return false;
    }
    ctx->panel = surf_create_container(surf);
    surf_create_title(ctx->panel, ctx->title ? ctx->title : "Select");
    if (ctx->display != NULL && ctx->display[0] != '\0') {
        surf_create_display(ctx->panel, ctx->display);
    }
    ctx->list = surf_create_tile_grid(ctx->panel);
    for (i = 0; i < ctx->count; i++) {
        lv_obj_t *btn = surf_create_tile(ctx->list,
                                         ctx->items[i] ? ctx->items[i] : "",
                                         i, ctx->cols, ctx->cols <= 1);
        lv_obj_add_event_cb(btn, picker_select_cb, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
        lv_obj_add_event_cb(btn, picker_focus_cb, LV_EVENT_FOCUSED,
                            (void *)(intptr_t)i);
    }
    picker_apply_focus(ctx);
    if (ctx->status != NULL && ctx->status[0] != '\0') {
        surf_create_status(ctx->panel, ctx->status, theme_current()->text);
    }
    surf_create_status(ctx->panel,
                       (ctx->hint != NULL && ctx->hint[0] != '\0')
                           ? ctx->hint
                           : (ctx->cols > 1
                                  ? "Arrows move - Enter select - Esc cancel"
                                  : "Up/Down move - Enter select - Esc cancel"),
                       theme_current()->text_body);
    windows_refresh_editor_surface();
    lvgl_port_unlock();
    if (ctx->timeout_ms > 0) {
        ctx->timer = xTimerCreate("pick_tmr", pdMS_TO_TICKS(ctx->timeout_ms),
                                  pdFALSE, (void *)eg, surf_timeout_cb);
        if (ctx->timer) xTimerStart(ctx->timer, 0);
    }
    return true;
}

static void picker_service(void *ctx_ptr, EventBits_t bits)
{
    picker_ctx_t *ctx = (picker_ctx_t *)ctx_ptr;

    if ((bits & MODAL_EVENT_FOCUS_CHANGED) == 0 || ctx == NULL) {
        return;
    }
    lvgl_port_lock(0);
    picker_apply_focus(ctx);
    lvgl_port_unlock();
}

static void picker_surface_close(void *ctx_ptr)
{
    picker_ctx_t *ctx = (picker_ctx_t *)ctx_ptr;

    if (ctx->timer) { xTimerStop(ctx->timer, 0); xTimerDelete(ctx->timer, 0); ctx->timer = NULL; }
    lvgl_port_lock(0);
    if (ctx->panel) { surf_panel_closed(ctx->panel); lv_obj_del(ctx->panel); ctx->panel = NULL; }
    windows_exit_editor_mode();
    lvgl_port_unlock();
    s_picker_active = NULL;
    if (ctx->eg) xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSED);
}

static bool picker_handle_usb_key(void *ctx_ptr, uint8_t key_code,
                                  uint8_t modifiers, char ascii)
{
    picker_ctx_t *ctx = (picker_ctx_t *)ctx_ptr;
    int next;

    (void)modifiers;
    if (key_code == MODAL_KEY_ESC) {
        ctx->result = -1;
        surf_request_close(ctx->eg);
        return true;
    }
    if (key_code == MODAL_KEY_ENTER) {
        if (ctx->focus >= 0 && ctx->focus < ctx->count) {
            ctx->result = ctx->focus;
        }
        surf_request_close(ctx->eg);
        return true;
    }
    if (modal_focus_move_grid(key_code, ctx->count, ctx->cols, ctx->focus,
                              &next)) {
        ctx->focus = next;
        lvgl_port_lock(0);
        picker_apply_focus(ctx);
        lvgl_port_unlock();
        return true;
    }
    if (ascii >= '1' && ascii <= '9') {
        int idx = ascii - '1';
        if (idx < ctx->count) {
            ctx->result = idx;
            surf_request_close(ctx->eg);
            return true;
        }
    }
    return false;
}

static bool picker_handle_serial_line(void *ctx_ptr, const char *line)
{
    picker_ctx_t *ctx = (picker_ctx_t *)ctx_ptr;
    char *end = NULL;
    long v;
    int i;

    if (line == NULL) {
        return false;
    }
    if (strcasecmp(line, "q") == 0 || strcasecmp(line, "quit") == 0 ||
        strcasecmp(line, "cancel") == 0) {
        ctx->result = -1;
        surf_request_close(ctx->eg);
        return true;
    }
    if (strcasecmp(line, "up") == 0 || strcasecmp(line, "down") == 0 ||
        strcasecmp(line, "left") == 0 || strcasecmp(line, "right") == 0 ||
        strcasecmp(line, "home") == 0 || strcasecmp(line, "end") == 0) {
        uint8_t key = strcasecmp(line, "up") == 0 ? MODAL_KEY_UP :
                      strcasecmp(line, "down") == 0 ? MODAL_KEY_DOWN :
                      strcasecmp(line, "left") == 0 ? MODAL_KEY_LEFT :
                      strcasecmp(line, "right") == 0 ? MODAL_KEY_RIGHT :
                      strcasecmp(line, "home") == 0 ? MODAL_KEY_HOME : MODAL_KEY_END;
        int next;

        if (modal_focus_move_grid(key, ctx->count, ctx->cols, ctx->focus,
                                  &next)) {
            ctx->focus = next;
            lvgl_port_lock(0);
            picker_apply_focus(ctx);
            lvgl_port_unlock();
        }
        return true;
    }
    v = strtol(line, &end, 10);
    if (end != line && v >= 1 && v <= ctx->count) {
        ctx->result = (int)(v - 1);
        surf_request_close(ctx->eg);
        return true;
    }
    for (i = 0; i < ctx->count; i++) {
        if (ctx->items[i] != NULL && strcasecmp(line, ctx->items[i]) == 0) {
            ctx->result = i;
            surf_request_close(ctx->eg);
            return true;
        }
    }
    return true;   /* consume; navigation is on-screen / USB / serial */
}

static const modal_surface_t picker_surface = {
    .name = "picker",
    .open = picker_surface_open,
    .service = picker_service,
    .close = picker_surface_close,
    .handle_usb_key = picker_handle_usb_key,
    .handle_serial_line = picker_handle_serial_line,
    .reflow = surf_reflow,
    .abort_cancels = true,
};

int modal_picker_run_ex(const char *title, const char **items, int count,
                        int initial, uint32_t timeout_ms,
                        const modal_picker_opts_t *opts, int *out_selected)
{
    picker_ctx_t ctx = {0};
    int errorlevel = 0;

    if (items == NULL || count <= 0) {
        return -1;
    }
    if (count > P4_CONFIG_TUI_LIST_MAX_ITEMS) {
        count = P4_CONFIG_TUI_LIST_MAX_ITEMS;
    }
    ctx.title = title;
    ctx.items = items;
    ctx.count = count;
    ctx.cols = (opts != NULL && opts->cols > 0) ? opts->cols : 2;
    if (ctx.cols > 6) ctx.cols = 6;
    if (ctx.cols > count) ctx.cols = count;
    ctx.display = opts != NULL ? opts->display : NULL;
    ctx.status = opts != NULL ? opts->status : NULL;
    ctx.hint = opts != NULL ? opts->hint : NULL;
    ctx.focus = modal_focus_clamp(initial, count);
    ctx.timeout_ms = timeout_ms;
    if (modal_surface_run(&picker_surface, &ctx, &errorlevel) != ESP_OK) {
        return -1;
    }
    if (out_selected != NULL) {
        *out_selected = ctx.result;
    }
    return ctx.result >= 0 ? 0 : -1;
}

int modal_picker_run(const char *title, const char **items, int count,
                     int initial, uint32_t timeout_ms, int *out_selected)
{
    return modal_picker_run_ex(title, items, count, initial, timeout_ms, NULL,
                                out_selected);
}

/* ========================================================================
 * PROGRESS - async-event surface (timer ticks / native publisher)
 * ======================================================================== */

typedef struct {
    EventGroupHandle_t eg;
    int result;
    const char *title;
    uint32_t done;
    uint32_t total;
    uint32_t tick_ms;
    uint32_t step;
    uint32_t timeout_ms;
    TimerHandle_t timer;
    TimerHandle_t tick_timer;
    lv_obj_t *panel;
    lv_obj_t *bar;
    lv_obj_t *pct;
    bool cancelled;
} progress_ctx_t;

static volatile progress_ctx_t *s_progress_active = NULL;

/* Only one progress surface is active on the one runtime, so a single
 * borrowed-label slot is sufficient (same lifetime rule as other ctx labels). */
static const char *s_progress_label = NULL;

static const char *progress_label_text(void)
{
    return s_progress_label != NULL ? s_progress_label : "Working...";
}

static void progress_set_label(const char *label)
{
    s_progress_label = label;
}

static void progress_tick_cb(TimerHandle_t timer)
{
    progress_ctx_t *ctx = (progress_ctx_t *)s_progress_active;

    (void)timer;
    if (ctx == NULL) {
        return;
    }
    if (ctx->step > 0 && ctx->done < ctx->total) {
        uint64_t next = (uint64_t)ctx->done + ctx->step;

        ctx->done = next >= ctx->total ? ctx->total : (uint32_t)next;
    }
    if (ctx->done >= ctx->total) {
        modal_runtime_signal(MODAL_EVENT_PROGRESS_DONE);
    } else {
        modal_runtime_signal(MODAL_EVENT_PROGRESS_TICK);
    }
}

static void progress_cancel_cb(lv_event_t *e)
{
    progress_ctx_t *ctx = (progress_ctx_t *)s_progress_active;

    (void)e;
    if (ctx != NULL) {
        ctx->cancelled = true;
        ctx->result = -1;
        surf_request_close(ctx->eg);
    }
}

static void progress_refresh(progress_ctx_t *ctx)
{
    char buf[32];
    uint8_t pct;

    if (ctx == NULL || ctx->bar == NULL) {
        return;
    }
    pct = modal_progress_percent(ctx->done, ctx->total);
    lv_bar_set_value(ctx->bar, pct, LV_ANIM_OFF);
    if (ctx->pct != NULL) {
        snprintf(buf, sizeof(buf), "%u%% (%lu/%lu)", (unsigned)pct,
                 (unsigned long)ctx->done, (unsigned long)ctx->total);
        lv_label_set_text(ctx->pct, buf);
    }
}

static bool progress_surface_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    progress_ctx_t *ctx = (progress_ctx_t *)ctx_ptr;
    const char *label = (const char *)ctx->title;
    lv_obj_t *msg;

    ctx->eg = eg;
    ctx->result = -1;
    if (ctx->total == 0) {
        ctx->total = 100;
    }
    if (ctx->done > ctx->total) {
        ctx->done = ctx->total;
    }
    s_progress_active = ctx;
    lvgl_port_lock(0);
    lv_obj_t *surf = windows_enter_editor_mode();
    if (!surf) {
        lvgl_port_unlock();
        s_progress_active = NULL;
        return false;
    }
    ctx->panel = surf_create_container(surf);
    surf_create_title(ctx->panel, label ? label : "Progress");
    msg = lv_label_create(ctx->panel);
    lv_label_set_text(msg, progress_label_text());
    lv_obj_set_width(msg, LV_PCT(100));
    ctx->bar = lv_bar_create(ctx->panel);
    lv_obj_set_width(ctx->bar, LV_PCT(100));
    lv_bar_set_range(ctx->bar, 0, 100);
    progress_refresh(ctx);
    ctx->pct = lv_label_create(ctx->panel);
    lv_obj_set_width(ctx->pct, LV_PCT(100));
    progress_refresh(ctx);
    lv_obj_t *row = lv_obj_create(ctx->panel);
    lv_obj_set_scrollable(row, false);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_t *btn = surf_create_button(row, "Cancel");
    lv_obj_add_event_cb(btn, progress_cancel_cb, LV_EVENT_CLICKED, NULL);
    windows_refresh_editor_surface();
    lvgl_port_unlock();
    if (ctx->timeout_ms > 0) {
        ctx->timer = xTimerCreate("prog_tmr", pdMS_TO_TICKS(ctx->timeout_ms),
                                  pdFALSE, (void *)eg, surf_timeout_cb);
        if (ctx->timer) xTimerStart(ctx->timer, 0);
    }
    if (ctx->tick_ms > 0) {
        ctx->tick_timer = xTimerCreate("prog_tick", pdMS_TO_TICKS(ctx->tick_ms),
                                       pdTRUE, NULL, progress_tick_cb);
        if (ctx->tick_timer) xTimerStart(ctx->tick_timer, 0);
    }
    return true;
}

static void progress_service(void *ctx_ptr, EventBits_t bits)
{
    progress_ctx_t *ctx = (progress_ctx_t *)ctx_ptr;

    if (ctx == NULL || (bits & (MODAL_EVENT_PROGRESS_TICK |
                                MODAL_EVENT_PROGRESS_DONE)) == 0) {
        return;
    }
    lvgl_port_lock(0);
    progress_refresh(ctx);
    lvgl_port_unlock();
    if ((bits & MODAL_EVENT_PROGRESS_DONE) != 0 && !ctx->cancelled) {
        ctx->result = 0;
        surf_request_close(ctx->eg);
    }
}

static void progress_surface_close(void *ctx_ptr)
{
    progress_ctx_t *ctx = (progress_ctx_t *)ctx_ptr;

    if (ctx->timer) { xTimerStop(ctx->timer, 0); xTimerDelete(ctx->timer, 0); ctx->timer = NULL; }
    if (ctx->tick_timer) { xTimerStop(ctx->tick_timer, 0); xTimerDelete(ctx->tick_timer, 0); ctx->tick_timer = NULL; }
    lvgl_port_lock(0);
    if (ctx->panel) { surf_panel_closed(ctx->panel); lv_obj_del(ctx->panel); ctx->panel = NULL; }
    windows_exit_editor_mode();
    lvgl_port_unlock();
    s_progress_active = NULL;
    if (ctx->eg) xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSED);
}

static bool progress_handle_usb_key(void *ctx_ptr, uint8_t key_code,
                                    uint8_t modifiers, char ascii)
{
    progress_ctx_t *ctx = (progress_ctx_t *)ctx_ptr;

    (void)modifiers; (void)ascii;
    if (key_code == MODAL_KEY_ESC) {
        ctx->cancelled = true;
        ctx->result = -1;
        surf_request_close(ctx->eg);
        return true;
    }
    if (key_code == MODAL_KEY_ENTER && ctx->done >= ctx->total) {
        ctx->result = 0;
        surf_request_close(ctx->eg);
        return true;
    }
    return true;   /* consume: a progress surface owns all input */
}

static bool progress_handle_serial_line(void *ctx_ptr, const char *line)
{
    progress_ctx_t *ctx = (progress_ctx_t *)ctx_ptr;
    char *end = NULL;
    long v;

    if (line == NULL) {
        return false;
    }
    if (strcasecmp(line, "q") == 0 || strcasecmp(line, "cancel") == 0) {
        ctx->cancelled = true;
        ctx->result = -1;
        surf_request_close(ctx->eg);
        return true;
    }
    v = strtol(line, &end, 10);
    if (end != line && v >= 0) {
        modal_progress_publish((uint32_t)v, ctx->total);
    }
    return true;
}

static const modal_surface_t progress_surface = {
    .name = "progress",
    .open = progress_surface_open,
    .service = progress_service,
    .close = progress_surface_close,
    .handle_usb_key = progress_handle_usb_key,
    .handle_serial_line = progress_handle_serial_line,
    .reflow = surf_reflow,
    .abort_cancels = true,
};

bool modal_progress_publish(uint32_t done, uint32_t total)
{
    progress_ctx_t *ctx = (progress_ctx_t *)s_progress_active;

    if (ctx == NULL) {
        return false;
    }
    if (total > 0) {
        ctx->total = total;
    }
    ctx->done = done > ctx->total ? ctx->total : done;
    if (ctx->done >= ctx->total) {
        modal_runtime_signal(MODAL_EVENT_PROGRESS_DONE);
    } else {
        modal_runtime_signal(MODAL_EVENT_PROGRESS_TICK);
    }
    return true;
}

int modal_progress_run(const char *title, const char *label, uint32_t total,
                       uint32_t tick_ms, uint32_t step, uint32_t timeout_ms)
{
    progress_ctx_t ctx = {0};
    int errorlevel = 0;

    ctx.title = title;
    ctx.total = total;
    ctx.tick_ms = tick_ms;
    ctx.step = step;
    ctx.timeout_ms = timeout_ms;
    progress_set_label(label);
    if (modal_surface_run(&progress_surface, &ctx, &errorlevel) != ESP_OK) {
        return -1;
    }
    return ctx.result == 0 ? 0 : -1;
}
