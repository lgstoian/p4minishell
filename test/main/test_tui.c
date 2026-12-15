/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_tui.c
 * @brief Unit tests for headless-safe TUI state.
 *
 * Covers the LVGL-free accessors in components/tui/tui.c: the default
 * colour round-trip (DOS COLOR parity), cursor save/restore/get, and the
 * inactive/fullscreen defaults. Grid drawing and flushing need the LVGL
 * label and stay hardware-verified (see bugs.md).
 */

#include "unity.h"
#include "tui.h"
#include "tui_frame.h"
#include "tui_pane.h"
#include "tui_widgets.h"
#include "tui_modal.h"
#include "command.h"
#include "p4minishell_config.h"
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

void test_tui_default_color_roundtrip(void)
{
    uint8_t fg = 0;
    uint8_t bg = 0;

    tui_set_default_color(2, 4);
    tui_get_default_color(&fg, &bg);
    TEST_ASSERT_EQUAL_UINT8(2, fg);
    TEST_ASSERT_EQUAL_UINT8(4, bg);

    tui_set_default_color(16, 16);
    tui_get_default_color(&fg, &bg);
    TEST_ASSERT_EQUAL_UINT8(16, fg);
    TEST_ASSERT_EQUAL_UINT8(16, bg);
}

void test_tui_default_color_null_safe(void)
{
    uint8_t fg = 0;
    uint8_t bg = 0;

    /* NULL outputs are ignored, never dereferenced. */
    tui_set_default_color(7, 0);
    tui_get_default_color(NULL, NULL);
    tui_get_default_color(NULL, &bg);
    tui_get_default_color(&fg, NULL);
    tui_get_default_color(&fg, &bg);
    TEST_ASSERT_EQUAL_UINT8(7, fg);
    TEST_ASSERT_EQUAL_UINT8(0, bg);
}

void test_tui_cursor_save_restore(void)
{
    int row = 0;
    int col = 0;

    tui_save_cursor();
    tui_restore_cursor();
    tui_get_cursor(&row, &col);
    TEST_ASSERT_EQUAL_INT(1, row);
    TEST_ASSERT_EQUAL_INT(1, col);
}

void test_tui_inactive_by_default(void)
{
    TEST_ASSERT_FALSE(tui_is_active());
    TEST_ASSERT_FALSE(tui_is_fullscreen());
}

void test_tui_rgb_to_dos_exact(void)
{
    /* Primary CGA values map to themselves. */
    TEST_ASSERT_EQUAL_UINT8(0, tui_rgb_to_dos(0x000000));
    TEST_ASSERT_EQUAL_UINT8(4, tui_rgb_to_dos(0xAA0000));
    TEST_ASSERT_EQUAL_UINT8(2, tui_rgb_to_dos(0x00AA00));
    TEST_ASSERT_EQUAL_UINT8(1, tui_rgb_to_dos(0x0000AA));
    TEST_ASSERT_EQUAL_UINT8(7, tui_rgb_to_dos(0xAAAAAA));
    TEST_ASSERT_EQUAL_UINT8(15, tui_rgb_to_dos(0xFFFFFF));
    TEST_ASSERT_EQUAL_UINT8(12, tui_rgb_to_dos(0xFF5555));
    TEST_ASSERT_EQUAL_UINT8(14, tui_rgb_to_dos(0xFFFF55));
}

void test_tui_rgb_to_dos_nearest(void)
{
    /* Near-black / near-white snap to the right end of the palette. */
    TEST_ASSERT_EQUAL_UINT8(0, tui_rgb_to_dos(0x010101));
    TEST_ASSERT_EQUAL_UINT8(15, tui_rgb_to_dos(0xFEFEFE));
    /* Pure green is closer to CGA green (0x00AA00) than bright green. */
    TEST_ASSERT_EQUAL_UINT8(2, tui_rgb_to_dos(0x00FF00));
    /* Golden 0xFFCC00 snaps to bright yellow, not brown. */
    TEST_ASSERT_EQUAL_UINT8(14, tui_rgb_to_dos(0xFFCC00));
}

void test_tui_table_total_width(void)
{
    int widths2[] = {4, 6};

    /* sum + 3 per column + leading border: 4+6 + 6 + 1 = 17. */
    TEST_ASSERT_EQUAL_INT(17, tui_table_total_width(2, widths2));
    TEST_ASSERT_EQUAL_INT(0, tui_table_total_width(0, widths2));
    TEST_ASSERT_EQUAL_INT(0, tui_table_total_width(2, NULL));
}

void test_draw_hold_default_off(void)
{
    /* Verb behavior (on/off/usage/close-reset) is hardware-verified;
     * headless units only pin the default + linkage. */
    TEST_ASSERT_FALSE(draw_hold_active());
}

void test_tui_table_parse_cursor(void)
{
    /* 1-based data rows; 0/unset/malformed/out-of-range all read as none. */
    TEST_ASSERT_EQUAL_INT(3, tui_table_parse_cursor("3", 6));
    TEST_ASSERT_EQUAL_INT(1, tui_table_parse_cursor(" 1 ", 6));
    TEST_ASSERT_EQUAL_INT(0, tui_table_parse_cursor("0", 6));
    TEST_ASSERT_EQUAL_INT(0, tui_table_parse_cursor("7", 6));
    TEST_ASSERT_EQUAL_INT(0, tui_table_parse_cursor("", 6));
    TEST_ASSERT_EQUAL_INT(0, tui_table_parse_cursor("x", 6));
    TEST_ASSERT_EQUAL_INT(0, tui_table_parse_cursor("2x", 6));
    TEST_ASSERT_EQUAL_INT(0, tui_table_parse_cursor("-1", 6));
    TEST_ASSERT_EQUAL_INT(0, tui_table_parse_cursor("1", 0));
    TEST_ASSERT_EQUAL_INT(0, tui_table_parse_cursor(NULL, 6));
}

void test_tui_table_parse_sel(void)
{
    /* Bit i = data row i+1; bad tokens ignored, valid ones clipped. */
    TEST_ASSERT_EQUAL_UINT32(0x05u, tui_table_parse_sel("1,3", 6));
    TEST_ASSERT_EQUAL_UINT32(0x01u, tui_table_parse_sel("1", 6));
    TEST_ASSERT_EQUAL_UINT32(0x00u, tui_table_parse_sel("", 6));
    TEST_ASSERT_EQUAL_UINT32(0x00u, tui_table_parse_sel("x", 6));
    TEST_ASSERT_EQUAL_UINT32(0x02u, tui_table_parse_sel("2,x,9", 6));
    TEST_ASSERT_EQUAL_UINT32(0x20u, tui_table_parse_sel("6", 6));
    TEST_ASSERT_EQUAL_UINT32(0x00u, tui_table_parse_sel("7", 6));
    TEST_ASSERT_EQUAL_UINT32(0x00u, tui_table_parse_sel("1", 0));
    TEST_ASSERT_EQUAL_UINT32(0x00u, tui_table_parse_sel(NULL, 6));
}

void test_tui_scroll_up_inactive_safe(void)
{
    int row = 0;
    int col = 0;

    /* Scrolling with no allocated grid (VT100 pump not running) must be a
     * no-op: no crash, cursor and active state untouched. Live scrolling is
     * hardware-verified via `usb userial term`. */
    TEST_ASSERT_FALSE(tui_is_active());
    tui_scroll_up();
    TEST_ASSERT_FALSE(tui_is_active());
    tui_get_cursor(&row, &col);
    TEST_ASSERT_EQUAL_INT(1, row);
    TEST_ASSERT_EQUAL_INT(1, col);
}

void test_tui_selftest_palette_clean(void)
{
    const char *fail_name = "unset";

    /* Would have failed before the double-glyph fix (X2 duplicated T2's
     * bytes; T2/B2/L2/R2 decoded off-spec). NULL out-param is safe. */
    TEST_ASSERT_EQUAL_INT(0, tui_selftest_palette(&fail_name));
    TEST_ASSERT_NULL(fail_name);
    TEST_ASSERT_EQUAL_INT(0, tui_selftest_palette(NULL));
}

void test_tui_selftest_coverage_clean(void)
{
    const char *fail_name = "unset";

    /* Every box codepoint present in every committed cell font with matching
     * advance (no fallback substitution). Pure table reads, headless-safe. */
    TEST_ASSERT_EQUAL_INT(0, tui_selftest_coverage(&fail_name));
    TEST_ASSERT_NULL(fail_name);
    TEST_ASSERT_EQUAL_INT(0, tui_selftest_coverage(NULL));
}

void test_tui_selftest_metrics_clean(void)
{
    const char *fail_name = "unset";

    TEST_ASSERT_EQUAL_INT(0, tui_selftest_metrics(&fail_name));
    TEST_ASSERT_NULL(fail_name);
    TEST_ASSERT_EQUAL_INT(0, tui_selftest_metrics(NULL));
}

void test_tui_selftest_check_clean(void)
{
    const char *fail_name = "unset";

    TEST_ASSERT_EQUAL_INT(0, tui_selftest_check(&fail_name));
    TEST_ASSERT_NULL(fail_name);
    TEST_ASSERT_EQUAL_INT(0, tui_selftest_check(NULL));
}

void test_tui_bound_cell_inactive(void)
{
    int w = -1;
    int h = -1;
    int index = -2;

    /* Test app never enters TUI mode (black screen): unbound reads zeros. */
    TEST_ASSERT_FALSE(tui_is_active());
    tui_bound_cell_info(&w, &h, &index);
    TEST_ASSERT_EQUAL_INT(0, w);
    TEST_ASSERT_EQUAL_INT(0, h);
    TEST_ASSERT_EQUAL_INT(-1, index);
    tui_bound_cell_info(NULL, NULL, NULL);
}

/** The logical grid keeps the documented 80 columns on a portrait panel (so
 *  app frames authored for 80 columns never clip) and turns the extra height
 *  into rows of the largest cell that still fits 80 columns. */
void test_tui_grid_resolve_portrait(void)
{
    int cols = 0;
    int rows = 0;
    int cw = 0;
    int ch = 0;

    tui_grid_resolve(720, 1168, &cols, &rows, &cw, &ch);
    TEST_ASSERT_EQUAL_INT(90, cols);
    TEST_ASSERT_EQUAL_INT(8, cw);
    TEST_ASSERT_EQUAL_INT(12, ch);
    TEST_ASSERT_EQUAL_INT(1168 / 12, rows);
    TEST_ASSERT_TRUE((int64_t)cols * cw <= 720);
    TEST_ASSERT_TRUE((int64_t)rows * ch <= 1168);
    TEST_ASSERT_TRUE((int64_t)rows * ch >= (int64_t)1168 * 9 / 10);

    /* NULL outs are ignored (a caller may only want the grid). */
    tui_grid_resolve(720, 1168, NULL, NULL, NULL, NULL);
}

/** The reference landscape panel gets the preferred 100-column target with
 *  the largest committed cell that still fits 30 rows. */
void test_tui_grid_resolve_landscape(void)
{
    int cols = 0;
    int rows = 0;
    int cw = 0;
    int ch = 0;

    tui_grid_resolve(1024, 510, &cols, &rows, &cw, &ch);
    TEST_ASSERT_EQUAL_INT(100, cols);
    TEST_ASSERT_EQUAL_INT(31, rows);
    TEST_ASSERT_TRUE(cw * cols <= 1024);
    TEST_ASSERT_TRUE(ch * rows <= 510);
    /* 12x24 and 12x20 can't fit 30 rows, so 10x16 is the largest cell that
     * reaches the 100-column / 30-row target. */
    TEST_ASSERT_EQUAL_INT(10, cw);
    TEST_ASSERT_EQUAL_INT(16, ch);
}

/** A viewport too small for the contract grid still yields a usable one. */
void test_tui_grid_resolve_tiny(void)
{
    int cols = 0;
    int rows = 0;
    int cw = 0;
    int ch = 0;

    tui_grid_resolve(160, 120, &cols, &rows, &cw, &ch);
    TEST_ASSERT_TRUE(cols >= 1);
    TEST_ASSERT_TRUE(rows >= 1);
    TEST_ASSERT_TRUE(cw >= 8);
    TEST_ASSERT_TRUE(ch >= 8);
    TEST_ASSERT_TRUE(cw * cols <= 160);
    TEST_ASSERT_TRUE(ch * rows <= 120);
}

/** Page snapshots carry their own size: a truncated or corrupted blob is
 *  refused instead of being memcpy'd past its allocation. The browser page
 *  cache depends on this. */
void test_tui_page_shot_bounds(void)
{
    void *blob;
    tui_page_shot_t *hdr;
    uint32_t total;

    tui_viewport_init(P4_CONFIG_TUI_PAGE_ROWS);
    TEST_ASSERT_EQUAL_INT(P4_CONFIG_TUI_PAGE_ROWS, tui_viewport_get_page_rows());

    blob = tui_page_shot_capture();
    TEST_ASSERT_NOT_NULL(blob);
    hdr = (tui_page_shot_t *)blob;
    TEST_ASSERT_EQUAL_INT(P4_CONFIG_TUI_COLS, hdr->cols);
    TEST_ASSERT_EQUAL_INT(P4_CONFIG_TUI_PAGE_ROWS, hdr->rows);
    TEST_ASSERT_TRUE(hdr->total_bytes >= sizeof(*hdr));
    TEST_ASSERT_TRUE(tui_page_shot_restore(blob));

    total = hdr->total_bytes;

    /* No recorded size. */
    hdr->total_bytes = 0;
    TEST_ASSERT_FALSE(tui_page_shot_restore(blob));
    hdr->total_bytes = total;

    /* Link array starts past the end of the blob. */
    hdr->link_offset = total + 1u;
    TEST_ASSERT_FALSE(tui_page_shot_restore(blob));
    hdr->link_offset = (uint32_t)(((sizeof(tui_page_shot_t) +
                                   (size_t)hdr->cols * (size_t)hdr->rows * sizeof(tui_cell_t)) + 3u) &
                                  ~(size_t)3u);

    /* More links than the controller can hold. */
    hdr->link_count = TUI_MAX_LINKS + 1;
    TEST_ASSERT_FALSE(tui_page_shot_restore(blob));
    hdr->link_count = 0;

    /* A different grid is rejected (the cell stride would be wrong). */
    hdr->cols = P4_CONFIG_TUI_COLS + 1;
    TEST_ASSERT_FALSE(tui_page_shot_restore(blob));
    hdr->cols = P4_CONFIG_TUI_COLS;

    /* The repaired header is accepted again. */
    TEST_ASSERT_TRUE(tui_page_shot_restore(blob));

    /* An unterminated address field from a corrupt blob is bounded and
     * NUL-terminated on restore instead of reading past the field. */
    memset(hdr->address, 'Z', sizeof(hdr->address));
    TEST_ASSERT_TRUE(tui_page_shot_restore(blob));
    {
        void *again = tui_page_shot_capture();
        tui_page_shot_t *again_hdr = (tui_page_shot_t *)again;

        TEST_ASSERT_NOT_NULL(again);
        TEST_ASSERT_EQUAL_INT('Z', again_hdr->address[0]);
        TEST_ASSERT_EQUAL_INT('Z', again_hdr->address[sizeof(again_hdr->address) - 2]);
        TEST_ASSERT_EQUAL_INT('\0', again_hdr->address[sizeof(again_hdr->address) - 1]);
        tui_page_shot_release(again);
    }
    tui_page_shot_release(blob);
}

/* ========================================================================
 * WORKSPACE (tui_pane.c) headless tests
 * ================================================================ */

void test_ws_pane_add_close(void)
{
    tui_workspace_reset();
    TEST_ASSERT_EQUAL_INT(0, tui_pane_count());
    TEST_ASSERT_TRUE(tui_pane_add("LOG", 1, 2, 20, 10, "Log"));
    TEST_ASSERT_EQUAL_INT(1, tui_pane_count());
    TEST_ASSERT_TRUE(tui_pane_add("IN", 1, 13, 20, 10, "Input"));
    TEST_ASSERT_EQUAL_INT(2, tui_pane_count());
    TEST_ASSERT_EQUAL_INT(0, tui_pane_get_focus());
    TEST_ASSERT_TRUE(tui_pane_close("LOG"));
    TEST_ASSERT_EQUAL_INT(1, tui_pane_count());
    TEST_ASSERT_TRUE(tui_pane_close("IN"));
    TEST_ASSERT_EQUAL_INT(0, tui_pane_count());
}

void test_ws_pane_duplicate_rejected(void)
{
    tui_workspace_reset();
    TEST_ASSERT_TRUE(tui_pane_add("A", 1, 1, 10, 5, NULL));
    TEST_ASSERT_FALSE(tui_pane_add("A", 20, 1, 10, 5, NULL));
    TEST_ASSERT_EQUAL_INT(1, tui_pane_count());
}

void test_ws_pane_focus_cycle(void)
{
    tui_workspace_reset();
    tui_pane_add("A", 1, 1, 10, 5, NULL);
    tui_pane_add("B", 20, 1, 10, 5, NULL);
    TEST_ASSERT_EQUAL_INT(0, tui_pane_get_focus());
    TEST_ASSERT_TRUE(tui_pane_focus("B"));
    TEST_ASSERT_EQUAL_INT(1, tui_pane_get_focus());
    TEST_ASSERT_TRUE(tui_pane_cycle());
    TEST_ASSERT_EQUAL_INT(0, tui_pane_get_focus());
    TEST_ASSERT_TRUE(tui_pane_cycle());
    TEST_ASSERT_EQUAL_INT(1, tui_pane_get_focus());
}

void test_ws_pane_hide_skips_focus(void)
{
    tui_workspace_reset();
    tui_pane_add("A", 1, 1, 10, 5, NULL);
    tui_pane_add("B", 20, 1, 10, 5, NULL);
    tui_pane_focus("A");
    TEST_ASSERT_TRUE(tui_pane_hide("A", true));
    TEST_ASSERT_EQUAL_INT(1, tui_pane_get_focus());
    TEST_ASSERT_FALSE(tui_pane_focus("A"));
    TEST_ASSERT_TRUE(tui_pane_hide("A", false));
    TEST_ASSERT_TRUE(tui_pane_focus("A"));
}

void test_ws_pane_split(void)
{
    tui_workspace_reset();
    tui_pane_add("A", 1, 1, 20, 10, NULL);
    TEST_ASSERT_TRUE(tui_pane_split("A", true));
    TEST_ASSERT_EQUAL_INT(2, tui_pane_count());
    TEST_ASSERT_TRUE(tui_pane_split("A", false));
    TEST_ASSERT_EQUAL_INT(3, tui_pane_count());

    /* A failed split (table full) must leave the source pane's size intact:
     * after freeing one slot the same split still has the original height. */
    tui_workspace_reset();
    TEST_ASSERT_TRUE(tui_pane_add("A", 1, 1, 20, 10, NULL));
    for (int i = 1; i < P4_CONFIG_WS_PANE_MAX; i++) {
        char name[16];
        snprintf(name, sizeof(name), "P%d", i);
        TEST_ASSERT_TRUE(tui_pane_add(name, 1, 1, 4, 4, NULL));
    }
    TEST_ASSERT_EQUAL_INT(P4_CONFIG_WS_PANE_MAX, tui_pane_count());
    TEST_ASSERT_FALSE(tui_pane_split("A", true));
    TEST_ASSERT_EQUAL_INT(P4_CONFIG_WS_PANE_MAX, tui_pane_count());
    TEST_ASSERT_TRUE(tui_pane_close("P1"));
    TEST_ASSERT_TRUE(tui_pane_split("A", true));
    TEST_ASSERT_EQUAL_INT(P4_CONFIG_WS_PANE_MAX, tui_pane_count());
    tui_workspace_reset();
}

void test_ws_pane_append_clear(void)
{
    tui_workspace_reset();
    tui_pane_add("LOG", 1, 1, 20, 5, NULL);
    TEST_ASSERT_TRUE(tui_pane_append("LOG", "hello"));
    TEST_ASSERT_TRUE(tui_pane_append("LOG", "world"));
    TEST_ASSERT_TRUE(tui_pane_clear("LOG"));
    TEST_ASSERT_FALSE(tui_pane_append("NOPE", "x"));
}

void test_ws_widget_add_remove(void)
{
    tui_workspace_reset();
    TEST_ASSERT_FALSE(tui_widget_exists("W1"));
    TEST_ASSERT_TRUE(tui_widget_add("W1", "text", 1, 1, 10, 1, "Label"));
    TEST_ASSERT_TRUE(tui_widget_exists("W1"));
    TEST_ASSERT_TRUE(tui_widget_set_text("W1", "hello"));
    TEST_ASSERT_TRUE(tui_widget_remove("W1"));
    TEST_ASSERT_FALSE(tui_widget_exists("W1"));
}

void test_ws_widget_types(void)
{
    tui_workspace_reset();
    TEST_ASSERT_TRUE(tui_widget_add("T", "text", 1, 1, 10, 1, NULL));
    TEST_ASSERT_TRUE(tui_widget_add("G", "gauge", 1, 2, 10, 1, NULL));
    TEST_ASSERT_TRUE(tui_widget_set_value("G", 50));
    TEST_ASSERT_TRUE(tui_widget_set_max("G", 200));
    TEST_ASSERT_TRUE(tui_widget_add("B", "button", 1, 3, 10, 1, "Run"));
    TEST_ASSERT_TRUE(tui_widget_bind_label("B", "run_click"));
    TEST_ASSERT_TRUE(tui_widget_add("L", "list", 1, 4, 10, 2, NULL));
    TEST_ASSERT_TRUE(tui_widget_set_value("L", 2));
    TEST_ASSERT_TRUE(tui_widget_add("P", "panel", 1, 7, 20, 5, "Box"));
}

void test_ws_hud_add_remove(void)
{
    tui_workspace_reset();
    TEST_ASSERT_TRUE(tui_hud_add("batt", 0));
    TEST_ASSERT_TRUE(tui_hud_set_text("batt", "BAT 85%"));
    TEST_ASSERT_TRUE(tui_hud_add("clock", 1));
    TEST_ASSERT_TRUE(tui_hud_set_text("clock", "12:30"));
    TEST_ASSERT_TRUE(tui_hud_flash("batt", 3));
    TEST_ASSERT_TRUE(tui_hud_remove("batt"));
    TEST_ASSERT_FALSE(tui_hud_remove("batt"));
}

void test_ws_hud_refresh_cadence(void)
{
    tui_workspace_reset();
    TEST_ASSERT_EQUAL_UINT32(P4_CONFIG_WS_HUD_REFRESH_MS, tui_hud_get_refresh());
    tui_hud_set_refresh(1000);
    TEST_ASSERT_EQUAL_UINT32(1000, tui_hud_get_refresh());
    tui_hud_set_refresh(0);
    TEST_ASSERT_EQUAL_UINT32(0, tui_hud_get_refresh());
}

void test_ws_event_post_get_wait(void)
{
    tui_workspace_reset();
    TEST_ASSERT_EQUAL_INT(0, tui_event_count());
    TEST_ASSERT_TRUE(tui_event_post(TUI_EVENT_KEY, "F1"));
    TEST_ASSERT_TRUE(tui_event_post(TUI_EVENT_TAP, "run_click"));
    TEST_ASSERT_EQUAL_INT(2, tui_event_count());

    tui_event_type_t type;
    char payload[64];
    TEST_ASSERT_TRUE(tui_event_get(0, &type, payload, sizeof(payload)));
    TEST_ASSERT_EQUAL_INT(TUI_EVENT_KEY, type);
    TEST_ASSERT_EQUAL_STRING("F1", payload);
    TEST_ASSERT_TRUE(tui_event_get(1, &type, payload, sizeof(payload)));
    TEST_ASSERT_EQUAL_INT(TUI_EVENT_TAP, type);
    TEST_ASSERT_EQUAL_STRING("run_click", payload);

    TEST_ASSERT_EQUAL_INT(0, tui_event_wait(0));
    tui_event_clear();
    TEST_ASSERT_EQUAL_INT(0, tui_event_count());
    TEST_ASSERT_EQUAL_INT(-1, tui_event_wait(10));
}

void test_ws_key_bind_unbind(void)
{
    tui_workspace_reset();
    TEST_ASSERT_EQUAL_INT(0, tui_key_count());
    TEST_ASSERT_TRUE(tui_key_bind("F1", "help"));
    TEST_ASSERT_TRUE(tui_key_bind("CTRL+R", "reload"));
    TEST_ASSERT_EQUAL_INT(2, tui_key_count());
    TEST_ASSERT_EQUAL_STRING("help", tui_key_lookup("F1"));
    TEST_ASSERT_EQUAL_STRING("reload", tui_key_lookup("CTRL+R"));
    TEST_ASSERT_NULL(tui_key_lookup("F2"));
    TEST_ASSERT_TRUE(tui_key_unbind("F1"));
    TEST_ASSERT_EQUAL_INT(1, tui_key_count());
    TEST_ASSERT_NULL(tui_key_lookup("F1"));
}

void test_ws_key_mode(void)
{
    tui_workspace_reset();
    TEST_ASSERT_EQUAL_INT(0, tui_key_get_mode());
    tui_key_set_mode(1);
    TEST_ASSERT_EQUAL_INT(1, tui_key_get_mode());
    tui_key_set_mode(2);
    TEST_ASSERT_EQUAL_INT(2, tui_key_get_mode());
    tui_key_set_mode(0);
    TEST_ASSERT_EQUAL_INT(0, tui_key_get_mode());
}

void test_ws_tap_add_hit(void)
{
    tui_workspace_reset();
    TEST_ASSERT_EQUAL_INT(0, tui_tap_count());
    TEST_ASSERT_TRUE(tui_tap_add(2, 4, 6, 2, "run_click"));
    TEST_ASSERT_TRUE(tui_tap_add(10, 10, 5, 3, "other"));
    TEST_ASSERT_EQUAL_INT(2, tui_tap_count());
    TEST_ASSERT_EQUAL_STRING("run_click", tui_tap_hit(3, 5));
    TEST_ASSERT_EQUAL_STRING("other", tui_tap_hit(12, 11));
    TEST_ASSERT_NULL(tui_tap_hit(1, 1));
    TEST_ASSERT_EQUAL_INT(1, tui_tap_remove(2, 4));
    TEST_ASSERT_EQUAL_INT(1, tui_tap_count());
    tui_tap_clear();
    TEST_ASSERT_EQUAL_INT(0, tui_tap_count());
}

void test_ws_workspace_reset(void)
{
    tui_workspace_reset();
    tui_pane_add("A", 1, 1, 10, 5, NULL);
    tui_widget_add("W", "text", 1, 1, 10, 1, NULL);
    tui_hud_add("h", 0);
    tui_key_bind("F1", "help");
    tui_tap_add(1, 1, 5, 5, "x");
    tui_event_post(TUI_EVENT_KEY, "F1");
    TEST_ASSERT_EQUAL_INT(1, tui_pane_count());
    TEST_ASSERT_TRUE(tui_widget_exists("W"));
    TEST_ASSERT_EQUAL_INT(1, tui_key_count());
    TEST_ASSERT_EQUAL_INT(1, tui_tap_count());
    TEST_ASSERT_EQUAL_INT(1, tui_event_count());

    tui_workspace_reset();
    TEST_ASSERT_EQUAL_INT(0, tui_pane_count());
    TEST_ASSERT_FALSE(tui_widget_exists("W"));
    TEST_ASSERT_EQUAL_INT(0, tui_key_count());
    TEST_ASSERT_EQUAL_INT(0, tui_tap_count());
    TEST_ASSERT_EQUAL_INT(0, tui_event_count());
}

/* ========================================================================
 * MODAL LAYER (tui_modal.c) headless tests
 * ================================================================ */

static int test_exec_count = 0;
static int test_exec_label_cb(const char *label, void *context)
{
    (void)context;
    test_exec_count++;
    return 0;
}

static const char *test_env_get_cb(const char *name)
{
    (void)name;
    return NULL;
}

static int test_env_set_cb(const char *name, const char *value)
{
    (void)name;
    (void)value;
    return 0;
}

void test_modal_init_reset(void)
{
    char status[P4_CONFIG_MODAL_MAX_STATUS_BYTES];

    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    TEST_ASSERT_EQUAL_INT(0, modal_mode_count());
    TEST_ASSERT_EQUAL_INT(0, modal_cmd_count());
    TEST_ASSERT_EQUAL_INT(0, modal_macro_count());
    TEST_ASSERT_FALSE(modal_status_render(status, sizeof(status)));

    /* Per-mode statusline format is stored and rendered for the active type. */
    modal_set_status_render_callback(MODAL_FRAME_INSERT, "INS");
    TEST_ASSERT_TRUE(modal_mode_push("insert", MODAL_FRAME_INSERT, NULL));
    TEST_ASSERT_TRUE(modal_status_render(status, sizeof(status)));
    TEST_ASSERT_EQUAL_STRING("INS", status);
    TEST_ASSERT_TRUE(modal_mode_pop());
    modal_reset();
}

void test_modal_mode_push_pop(void)
{
    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    TEST_ASSERT_TRUE(modal_mode_push("normal", MODAL_FRAME_NORMAL, "BASE"));
    TEST_ASSERT_EQUAL_INT(1, modal_mode_count());
    TEST_ASSERT_TRUE(modal_mode_push("insert", MODAL_FRAME_INSERT, "INS"));
    TEST_ASSERT_EQUAL_INT(2, modal_mode_count());
    TEST_ASSERT_EQUAL_INT(1, modal_mode_top());
    TEST_ASSERT_EQUAL_INT(MODAL_FRAME_INSERT, modal_mode_get_type(0));
    TEST_ASSERT_TRUE(modal_mode_pop());
    TEST_ASSERT_EQUAL_INT(1, modal_mode_count());
    TEST_ASSERT_TRUE(modal_mode_pop());
    TEST_ASSERT_EQUAL_INT(0, modal_mode_count());
}

void test_modal_mode_switch(void)
{
    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    modal_mode_push("a", MODAL_FRAME_NORMAL, NULL);
    modal_mode_push("b", MODAL_FRAME_NORMAL, NULL);
    modal_mode_push("c", MODAL_FRAME_NORMAL, NULL);
    TEST_ASSERT_EQUAL_INT(3, modal_mode_count());
    modal_mode_switch("a");
    TEST_ASSERT_EQUAL_INT(1, modal_mode_count());
}

void test_modal_bind_unbind(void)
{
    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    TEST_ASSERT_TRUE(modal_bind("BASE", "j", "mv_down"));
    TEST_ASSERT_TRUE(modal_bind("BASE", "k", "mv_up"));
    TEST_ASSERT_TRUE(modal_bind("BASE", "gg", "goto_top"));
    TEST_ASSERT_EQUAL_INT(3, modal_bind_count("BASE"));
    TEST_ASSERT_TRUE(modal_unbind("BASE", "k"));
    TEST_ASSERT_EQUAL_INT(2, modal_bind_count("BASE"));
}

void test_modal_chord_pending(void)
{
    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    modal_map_create("TEST");
    modal_bind("TEST", "j", "down");
    modal_bind("TEST", "g g", "top");

    char label[32];
    /* Single-stroke match. */
    TEST_ASSERT_TRUE(modal_chord_push("j", label, sizeof(label)));
    TEST_ASSERT_EQUAL_STRING("down", label);

    /* Partial match (prefix). */
    modal_chord_push("g", label, sizeof(label));
    char pending[32];
    TEST_ASSERT_TRUE(modal_chord_pending(pending, sizeof(pending)));
    TEST_ASSERT_EQUAL_STRING("g", pending);

    /* Complete the chord. */
    TEST_ASSERT_TRUE(modal_chord_push("g", label, sizeof(label)));
    TEST_ASSERT_EQUAL_STRING("top", label);
}

void test_modal_cmd_def_run(void)
{
    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    TEST_ASSERT_TRUE(modal_cmd_def("save", "do_save", "write file"));
    TEST_ASSERT_TRUE(modal_cmd_def("quit", "do_quit", "exit"));
    TEST_ASSERT_EQUAL_INT(2, modal_cmd_count());
    TEST_ASSERT_EQUAL_STRING("do_save", modal_cmd_find("save"));
    TEST_ASSERT_EQUAL_STRING("write file", modal_cmd_get_doc("save"));
    test_exec_count = 0;
    modal_cmd_run("save");
    TEST_ASSERT_EQUAL_INT(1, test_exec_count);
    TEST_ASSERT_TRUE(modal_cmd_undef("quit"));
    TEST_ASSERT_EQUAL_INT(1, modal_cmd_count());
}

void test_modal_scope_save_restore(void)
{
    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    const char *vars[] = {"CURSOR", "SEL"};
    TEST_ASSERT_TRUE(modal_scope_save("insert", 2, vars));
    TEST_ASSERT_TRUE(modal_scope_restore("insert"));
    TEST_ASSERT_TRUE(modal_scope_clear("insert"));
    TEST_ASSERT_FALSE(modal_scope_restore("insert"));
}

void test_modal_guard_set_get(void)
{
    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    TEST_ASSERT_TRUE(modal_guard_set(MODAL_GUARD_LEAVE, MODAL_FRAME_INSERT, "check_dirty"));
    TEST_ASSERT_EQUAL_STRING("check_dirty", modal_guard_get(MODAL_GUARD_LEAVE, MODAL_FRAME_INSERT));
    TEST_ASSERT_TRUE(modal_guard_clear(MODAL_GUARD_LEAVE, MODAL_FRAME_INSERT));
    TEST_ASSERT_NULL(modal_guard_get(MODAL_GUARD_LEAVE, MODAL_FRAME_INSERT));
}

void test_modal_dialog_push_pop(void)
{
    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    TEST_ASSERT_TRUE(modal_dialog_push("confirm", "Discard?"));
    TEST_ASSERT_EQUAL_INT(1, modal_dialog_count());
    modal_dialog_set_result("1");
    TEST_ASSERT_EQUAL_STRING("1", modal_dialog_get_result());
    modal_dialog_pop();
    TEST_ASSERT_EQUAL_INT(0, modal_dialog_count());
}

void test_modal_macro_record_replay(void)
{
    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    TEST_ASSERT_TRUE(modal_macro_record("M1"));
    modal_macro_capture("down");
    modal_macro_capture("down");
    modal_macro_capture("top");
    TEST_ASSERT_EQUAL_INT(3, modal_macro_stop());
    test_exec_count = 0;
    modal_macro_replay("M1", 2);
    TEST_ASSERT_EQUAL_INT(6, test_exec_count);
}

void test_modal_repeat(void)
{
    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    TEST_ASSERT_EQUAL_INT(1, modal_get_repeat());
    modal_set_repeat(10);
    TEST_ASSERT_EQUAL_INT(10, modal_get_repeat());
    TEST_ASSERT_EQUAL_INT(1, modal_get_repeat()); /* consumed */
    modal_clear_repeat();
    TEST_ASSERT_EQUAL_INT(1, modal_get_repeat());
}

/* ========================================================================
 * CELL BUFFER / COMPONENT LAYER (pure parts)
 * ================================================================ */

void test_tui_frame_diff_and_commit(void)
{
    static tui_cell_t shown[2][3];
    static tui_cell_t next[2][3];
    tui_frame_t frame;
    tui_dirty_t d;

    memset(shown, 0, sizeof(shown));
    memset(next, 0, sizeof(next));
    tui_frame_bind(&frame, 3, 2, shown[0], next[0]);
    TEST_ASSERT_TRUE(tui_frame_valid(&frame));

    tui_frame_clear(&frame, 16, 16);
    d = tui_frame_diff(&frame);
    TEST_ASSERT_TRUE(d.any);
    TEST_ASSERT_EQUAL_INT(1, d.min_col);
    TEST_ASSERT_EQUAL_INT(1, d.min_row);
    TEST_ASSERT_EQUAL_INT(3, d.max_col);
    TEST_ASSERT_EQUAL_INT(2, d.max_row);

    tui_frame_commit(&frame);
    d = tui_frame_diff(&frame);
    TEST_ASSERT_FALSE(d.any);

    tui_frame_set(&frame, 2, 1, "X", 12, 16, 0);
    d = tui_frame_diff(&frame);
    TEST_ASSERT_TRUE(d.any);
    TEST_ASSERT_EQUAL_INT(2, d.min_col);
    TEST_ASSERT_EQUAL_INT(2, d.max_col);
    TEST_ASSERT_EQUAL_INT(1, d.min_row);
    TEST_ASSERT_EQUAL_INT(1, d.max_row);
}

void test_tui_frame_dirty_rect_helpers(void)
{
    tui_dirty_t a = tui_dirty_none();
    tui_dirty_t b = tui_dirty_none();
    tui_dirty_t u;

    TEST_ASSERT_FALSE(a.any);
    tui_dirty_add(&a, 4, 2);
    tui_dirty_add(&a, 2, 5);
    TEST_ASSERT_EQUAL_INT(2, a.min_col);
    TEST_ASSERT_EQUAL_INT(5, a.max_row);
    tui_dirty_add(&b, 0, 0);
    TEST_ASSERT_FALSE(b.any);
    tui_dirty_add(&b, 8, 1);
    u = tui_dirty_union(a, &b);
    TEST_ASSERT_TRUE(u.any);
    TEST_ASSERT_EQUAL_INT(2, u.min_col);
    TEST_ASSERT_EQUAL_INT(8, u.max_col);
    TEST_ASSERT_EQUAL_INT(1, u.min_row);
    TEST_ASSERT_EQUAL_INT(5, u.max_row);
}

void test_tui_frame_render_markup(void)
{
    static tui_cell_t shown[1][4];
    static tui_cell_t next[1][4];
    tui_frame_t frame;
    char out[512];

    memset(shown, 0, sizeof(shown));
    memset(next, 0, sizeof(next));
    tui_frame_bind(&frame, 4, 1, shown[0], next[0]);
    tui_frame_clear(&frame, 16, 16);
    tui_frame_set(&frame, 1, 1, "H", 7, 16, 0);
    tui_frame_set(&frame, 2, 1, "#", 7, 16, 0);
    tui_frame_set(&frame, 3, 1, "i", 6, 16, 1);
    TEST_ASSERT_TRUE(tui_frame_render_full(&frame, out, sizeof(out)) > 0);
    /* DOS 7 is CGA 0xAAAAAA; a '#' inside a coloured run must be escaped. */
    TEST_ASSERT_NOT_NULL(strstr(out, "#aaaaaa"));
    TEST_ASSERT_NOT_NULL(strstr(out, "##"));
    /* Bold on a stock colour renders bright (brown 6 -> yellow 14). */
    TEST_ASSERT_NOT_NULL(strstr(out, "#ffff55"));
}

void test_tui_frame_render_runs(void)
{
    static tui_cell_t shown[1][5];
    static tui_cell_t next[1][5];
    tui_frame_t frame;
    char out[256];

    memset(shown, 0, sizeof(shown));
    memset(next, 0, sizeof(next));
    tui_frame_bind(&frame, 5, 1, shown[0], next[0]);
    tui_frame_clear(&frame, 16, 16);
    tui_frame_set(&frame, 1, 1, "A", 7, 16, 0);
    tui_frame_set(&frame, 2, 1, "B", 7, 16, 0);
    tui_frame_set(&frame, 3, 1, "C", 7, 16, 0);
    tui_frame_set(&frame, 4, 1, "D", 12, 16, 0);
    tui_frame_set(&frame, 5, 1, "E", 12, 16, 0);
    TEST_ASSERT_TRUE(tui_frame_render_runs(&frame, 1, 1, out, sizeof(out)) > 0);
    TEST_ASSERT_EQUAL_STRING("001@1-3:7 4-5:12\n", out);
}

void test_tui_frame_color_palette(void)
{
    TEST_ASSERT_EQUAL_UINT8(4, tui_frame_rgb_to_dos(0xAA0000));
    TEST_ASSERT_EQUAL_UINT8(15, tui_frame_rgb_to_dos(0xFFFFFF));
    TEST_ASSERT_EQUAL_UINT32(0x000000, tui_256_rgb(16));
    TEST_ASSERT_EQUAL_UINT32(0xFFFFFF, tui_256_rgb(231));
    TEST_ASSERT_EQUAL_UINT8(0, tui_frame_256_to_dos(16));
    TEST_ASSERT_EQUAL_UINT8(15, tui_frame_256_to_dos(231));
    /* 24-bit input is quantised through the ONE palette; default stays 16. */
    {
        static tui_cell_t shown[1][2];
        static tui_cell_t next[1][2];
        tui_frame_t frame;

        memset(shown, 0, sizeof(shown));
        memset(next, 0, sizeof(next));
        tui_frame_bind(&frame, 2, 1, shown[0], next[0]);
        tui_frame_set_rgb(&frame, 1, 1, "R", 0xFF5555, 0, false, 0);
        TEST_ASSERT_EQUAL_UINT8(12, next[0][0].fg);
        TEST_ASSERT_EQUAL_UINT8(16, next[0][0].bg);
    }
}

void test_tui_layout_rects(void)
{
    tui_rect_t bounds = {1, 1, 20, 12};
    tui_rect_t r;

    TEST_ASSERT_TRUE(tui_layout_rect(TUI_LAYOUT_ROW, bounds, 2, 4, 0, 0, &r));
    TEST_ASSERT_EQUAL_INT(11, r.x);
    TEST_ASSERT_EQUAL_INT(1, r.y);
    TEST_ASSERT_EQUAL_INT(5, r.w);
    TEST_ASSERT_EQUAL_INT(12, r.h);

    TEST_ASSERT_TRUE(tui_layout_rect(TUI_LAYOUT_COLUMN, bounds, 1, 3, 0, 1, &r));
    TEST_ASSERT_EQUAL_INT(1, r.x);
    TEST_ASSERT_EQUAL_INT(5, r.y);
    TEST_ASSERT_EQUAL_INT(20, r.w);
    TEST_ASSERT_EQUAL_INT(3, r.h);

    TEST_ASSERT_TRUE(tui_layout_rect(TUI_LAYOUT_GRID, bounds, 5, 6, 3, 0, &r));
    TEST_ASSERT_EQUAL_INT(13, r.x);
    TEST_ASSERT_EQUAL_INT(7, r.y);
    TEST_ASSERT_FALSE(tui_layout_rect(TUI_LAYOUT_GRID, bounds, 6, 6, 3, 0, NULL));
    TEST_ASSERT_FALSE(tui_layout_rect(TUI_LAYOUT_ROW, bounds, 0, 0, 0, 0, &r));
}

void test_tui_scroll_clamp_and_focus_wrap(void)
{
    TEST_ASSERT_EQUAL_INT(0, tui_scroll_clamp(-5, 10, 100));
    TEST_ASSERT_EQUAL_INT(90, tui_scroll_clamp(999, 10, 100));
    TEST_ASSERT_EQUAL_INT(7, tui_scroll_step(5, 10, 100, 2));
    TEST_ASSERT_EQUAL_INT(3, tui_scroll_step(5, 10, 13, 99));
    TEST_ASSERT_EQUAL_INT(-1, tui_focus_wrap(-1, 0, 1));
    TEST_ASSERT_EQUAL_INT(0, tui_focus_wrap(-1, 3, 1));
    TEST_ASSERT_EQUAL_INT(2, tui_focus_wrap(0, 3, -1));
    TEST_ASSERT_EQUAL_INT(1, tui_focus_wrap(0, 3, 1));
}

void test_tui_widget_focus_and_scroll_regions(void)
{
    tui_workspace_reset();
    TEST_ASSERT_TRUE(tui_widget_add("F1", "button", 1, 1, 8, 1, "One"));
    TEST_ASSERT_TRUE(tui_widget_add("F2", "button", 10, 1, 8, 1, "Two"));
    TEST_ASSERT_TRUE(tui_widget_bind_label("F1", "run_one"));
    TEST_ASSERT_TRUE(tui_widget_bind_label("F2", "run_two"));
    TEST_ASSERT_EQUAL_STRING("run_one", tui_widget_get_label("F1"));
    TEST_ASSERT_NULL(tui_widget_get_label("missing"));
    TEST_ASSERT_TRUE(tui_widget_focus_add("F1"));
    TEST_ASSERT_TRUE(tui_widget_focus_add("F2"));
    TEST_ASSERT_TRUE(tui_widget_focus_add("F1")); /* idempotent */
    TEST_ASSERT_EQUAL_INT(2, tui_widget_focus_count());
    TEST_ASSERT_EQUAL_STRING("F1", tui_widget_focus_current());
    TEST_ASSERT_EQUAL_INT(1, tui_widget_focus_step(1));
    TEST_ASSERT_EQUAL_STRING("F2", tui_widget_focus_current());
    TEST_ASSERT_EQUAL_STRING("run_two", tui_widgets_activate_focused());

    TEST_ASSERT_TRUE(tui_scroll_region_add("LIST", 5, 40));
    TEST_ASSERT_EQUAL_INT(0, tui_scroll_region_get("LIST"));
    TEST_ASSERT_EQUAL_INT(35, tui_scroll_region_step("LIST", 999));
    TEST_ASSERT_EQUAL_INT(30, tui_scroll_region_step("LIST", -5));
    TEST_ASSERT_TRUE(tui_scroll_region_remove("LIST"));
    TEST_ASSERT_EQUAL_INT(-1, tui_scroll_region_get("LIST"));

    tui_workspace_reset();
    TEST_ASSERT_EQUAL_INT(0, tui_widget_focus_count());
    TEST_ASSERT_NULL(tui_widget_focus_current());
}

void test_tui_widgets_route_uses_modal_and_events(void)
{
    char label[32] = {0};

    modal_init(test_exec_label_cb, test_env_get_cb, test_env_set_cb, NULL);
    modal_reset();
    tui_workspace_reset();
    TEST_ASSERT_TRUE(modal_map_create("ROUTE") >= 0);
    TEST_ASSERT_TRUE(modal_bind("ROUTE", "j", "goto_next"));
    /* The modal layer resolves the chord; the workspace records the input. */
    TEST_ASSERT_TRUE(tui_widgets_route_key("j", label, sizeof(label)));
    TEST_ASSERT_EQUAL_STRING("goto_next", label);
    TEST_ASSERT_EQUAL_INT(1, tui_event_count());

    TEST_ASSERT_TRUE(tui_tap_add(2, 2, 4, 2, "tap_action"));
    TEST_ASSERT_TRUE(tui_widgets_route_tap(3, 3, label, sizeof(label)));
    TEST_ASSERT_EQUAL_STRING("tap_action", label);
    TEST_ASSERT_EQUAL_INT(2, tui_event_count());
    TEST_ASSERT_FALSE(tui_widgets_route_tap(50, 50, label, sizeof(label)));
}
