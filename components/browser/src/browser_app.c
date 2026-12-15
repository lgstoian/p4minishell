/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file browser_app.c
 * @brief The browser modal app: editor design language, ONE event model.
 *
 * The surface is modelled on the editor's modal_surface_t: `abort_cancels` is
 * false (a foreground break cannot wedge the worker) and closing asks for
 * confirmation while an address draft is dirty. The chrome is the shared DOS
 * presentation: address bar row 1 (`tui_address_bar_*`), page rows 2..24 via
 * `browser_engine_set_view_rows()`, status row 25 (`tui_status_bar_*`), and
 * CP437 box panels for links/history/bookmarks/tabs (`tui_draw_box`).
 *
 * Input never opens a private loop: USB/serial go through the modal hooks,
 * taps through `tui_tap_add` / `tui_widgets_route_tap`, and chords through
 * `tui_widgets_route_key` / `modal_chord_push`. All page work (fetch, parse,
 * render, history, bookmarks, forms, images, scripts, snapshots) is the ONE
 * browser engine's.
 */

#include "browser_app.h"

#include "p4minishell_config.h"
#include "browser_engine.h"
#include "modal.h"
#include "modal_surf.h"
#include "shell.h"
#include "tui.h"
#include "tui_pane.h"
#include "tui_modal.h"
#include "tui_widgets.h"

#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "lvgl.h"   /* LV_SYMBOL_* OSK labels */
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

/* Address draft bound (the engine's own URL bound is the hard limit). */
#define BROWSER_APP_ADDR_BYTES 256
#define BROWSER_APP_FALLBACK_ROWS 23   /* classic 25-row grid fallback */

typedef enum {
    BROWSER_PANEL_NONE = 0,
    BROWSER_PANEL_LINKS,
    BROWSER_PANEL_HISTORY,
    BROWSER_PANEL_BOOKMARKS,
    BROWSER_PANEL_TABS,
} browser_panel_t;

typedef struct {
    const char *initial_url;
    EventGroupHandle_t eg;      /**< Session event group handed by modal_surface_run. */
    browser_panel_t panel;
    bool address_mode;
    char address[BROWSER_APP_ADDR_BYTES];
    bool confirm_close;
    bool raw_subscribed;
    uint32_t taps;
} browser_app_ctx_t;

/** Page content rows: the live grid minus the address row (1) and the
 *  status row (last). Fixed 23 rows left the bottom of a tall portrait grid
 *  black and made the page run out of vertical room before the logo image;
 *  on the classic 80x25 landscape grid this still resolves to 23. */
static int browser_app_page_rows(void)
{
    int grid_rows = tui_get_rows();

    if (grid_rows > 3) {
        return grid_rows - 2;
    }
    return BROWSER_APP_FALLBACK_ROWS;
}

/** Overlay panel geometry derived from the live grid: the classic 80x25
 *  placement (x=57, y=2, 23x23) is reproduced exactly, while a narrow/tall
 *  portrait grid keeps the panel on-screen with the same right-hand inset. */
static void browser_app_panel_rect(int *out_x, int *out_y,
                                   int *out_w, int *out_h)
{
    int cols = tui_get_cols();
    int rows = tui_get_rows();
    int w;
    int h;

    if (cols < 8) cols = 80;
    if (rows < 6) rows = 25;
    w = 23;
    if (w > cols - 4) w = cols - 4;
    if (w < 3) w = 3;
    h = rows - 2;
    if (h > 23) h = 23;
    if (h < 3) h = 3;
    if (out_x != NULL) *out_x = cols - w;
    if (out_y != NULL) *out_y = 2;
    if (out_w != NULL) *out_w = w;
    if (out_h != NULL) *out_h = h;
}

static void browser_app_draw_panel(browser_app_ctx_t *ctx)
{
    char title[32];
    int rows = 0;
    int panel_x;
    int panel_y;
    int panel_w;
    int panel_h;

    if (ctx->panel == BROWSER_PANEL_NONE) {
        return;
    }
    browser_app_panel_rect(&panel_x, &panel_y, &panel_w, &panel_h);
    switch (ctx->panel) {
    case BROWSER_PANEL_LINKS:   snprintf(title, sizeof(title), " Links "); break;
    case BROWSER_PANEL_HISTORY: snprintf(title, sizeof(title), " History "); break;
    case BROWSER_PANEL_BOOKMARKS: snprintf(title, sizeof(title), " Bookmarks "); break;
    default:                    snprintf(title, sizeof(title), " Tabs "); break;
    }
    tui_draw_box(panel_x, panel_y, panel_w, panel_h, "single", 11, 0,
                 title);

    if (ctx->panel == BROWSER_PANEL_TABS) {
        int count = browser_engine_tab_count();
        int active = browser_engine_tab_active();

        for (int i = 0; i < count && rows < panel_h - 2; i++) {
            const char *url = browser_engine_tab_url(i);
            char line[64];

            if (url == NULL) continue;
            snprintf(line, sizeof(line), "%s%d %.24s",
                     i == active ? ">" : " ", i + 1, url);
            tui_print_at(panel_x + 2, panel_y + 1 + rows,
                         line, i == active ? 15 : 7, 0);
            rows++;
        }
        return;
    }
    if (ctx->panel == BROWSER_PANEL_HISTORY) {
        int count = browser_engine_history_count();

        for (int i = count - 1; i >= 0 && rows < panel_h - 2; i--) {
            const char *url = browser_engine_history_at(i);
            char line[P4_CONFIG_BROWSER_URL_BYTES];

            if (url == NULL) continue;
            snprintf(line, sizeof(line), "%.24s", url);
            tui_print_at(panel_x + 2, panel_y + 1 + rows,
                         line, 7, 0);
            rows++;
        }
        return;
    }
    if (ctx->panel == BROWSER_PANEL_BOOKMARKS) {
        int count = browser_engine_bookmark_count();

        for (int i = 0; i < count && rows < panel_h - 2; i++) {
            char line[64];
            const char *name = browser_engine_bookmark_name_at(i);

            if (name == NULL) continue;
            snprintf(line, sizeof(line), "%-12.12s", name);
            tui_print_at(panel_x + 2, panel_y + 1 + rows,
                         line, 7, 0);
            rows++;
        }
        return;
    }
    {
        int count = tui_link_count();

        for (int i = 0; i < count && rows < panel_h - 2; i++) {
            const char *command = tui_link_command_at(i);
            char line[64];

            if (command == NULL) continue;
            snprintf(line, sizeof(line), "%2d %.20s", i, command);
            tui_print_at(panel_x + 2, panel_y + 1 + rows,
                         line, 7, 0);
            rows++;
        }
    }
}

static void browser_app_draw_chrome(browser_app_ctx_t *ctx)
{
    char status[160];
    const char *url = browser_engine_current_url();

    if (ctx->address_mode) {
        char draft[BROWSER_APP_ADDR_BYTES + 4];

        snprintf(draft, sizeof(draft), "%s_", ctx->address);
        tui_address_bar_set(draft);
    } else {
        tui_address_bar_set(url != NULL ? url : "");
    }
    tui_address_bar_render();

    browser_app_draw_panel(ctx);

    if (ctx->confirm_close) {
        snprintf(status, sizeof(status), " Close browser? (y/n) ");
    } else if (ctx->address_mode) {
        snprintf(status, sizeof(status), " ENTER open  ESC cancel ");
    } else {
        snprintf(status, sizeof(status),
                 " %s | %d link(s) | tab %d | L links H hist B book T tabs O open ",
                 ctx->panel != BROWSER_PANEL_NONE ? "panel" : "page",
                 tui_link_count(), browser_engine_tab_active() + 1);
    }
    tui_status_bar_set(status);
    tui_status_bar_render();
}

static void browser_app_refresh(browser_app_ctx_t *ctx)
{
    browser_engine_repaint();
    browser_app_draw_chrome(ctx);
    tui_flush();
}

static void browser_app_open_url(browser_app_ctx_t *ctx, const char *url)
{
    int rc;

    if (url == NULL || url[0] == '\0') {
        return;
    }
    rc = browser_engine_open(url);
    (void)browser_engine_tab_set_url(browser_engine_tab_active(), url);
    if (rc == 0) {
        browser_app_refresh(ctx);
    }
}

static void browser_app_set_panel(browser_app_ctx_t *ctx, browser_panel_t panel)
{
    ctx->panel = (ctx->panel == panel) ? BROWSER_PANEL_NONE : panel;
    browser_app_refresh(ctx);
}

/** Ask for confirmation first; the second call (or 'y') closes. The close is
 *  signalled on the session event group directly (the same write
 *  modal_surf.c's surf_request_close makes): modal_runtime_signal would
 *  re-take the NON-recursive runtime mutex that handle_serial_line /
 *  handle_usb_key already hold while dispatching, deadlocking the console
 *  reader (V25). */
static void browser_app_request_close(browser_app_ctx_t *ctx)
{
    if (ctx->confirm_close) {
        ctx->confirm_close = false;
        if (ctx->eg != NULL) {
            xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSE_REQUEST);
        }
        return;
    }
    ctx->confirm_close = true;
    browser_app_draw_chrome(ctx);
    tui_flush();
}

static void browser_app_raw_input(const tui_raw_input_event_t *event, void *ctx_ptr)
{
    browser_app_ctx_t *ctx = (browser_app_ctx_t *)ctx_ptr;

    if (event == NULL || ctx == NULL) {
        return;
    }
    /* The ONE raw event path delivers the tap; the hotspot table maps it. The
     * raw subscription only counts deliveries so a script can prove the path. */
    if (event->kind == TUI_RAW_TOUCH && event->pressed && ctx->taps < 0xFFFFFFFFu) {
        ctx->taps++;
    }
}

static bool browser_app_key(void *ctx_ptr, uint8_t key_code, uint8_t modifiers,
                            char ascii)
{
    browser_app_ctx_t *ctx = (browser_app_ctx_t *)ctx_ptr;
    char stroke[24];

    if (ctx->confirm_close) {
        if (ascii == 'y' || ascii == 'Y') {
            ctx->confirm_close = false;
            if (ctx->eg != NULL) {
                xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSE_REQUEST);
            }
            return true;
        }
        if (ascii == 'n' || ascii == 'N' || key_code == 0x29) {
            ctx->confirm_close = false;
            browser_app_draw_chrome(ctx);
            tui_flush();
        }
        return true;
    }
    if (ctx->address_mode) {
        if (key_code == 0x29) {                       /* Esc cancels the draft */
            ctx->address_mode = false;
            ctx->address[0] = '\0';
            browser_app_draw_chrome(ctx);
            tui_flush();
            return true;
        }
        if (key_code == 0x28) {                       /* Enter opens */
            char url[P4_CONFIG_BROWSER_URL_BYTES];

            snprintf(url, sizeof(url), "%s", ctx->address);
            ctx->address_mode = false;
            ctx->address[0] = '\0';
            browser_app_open_url(ctx, url);
            return true;
        }
        if (key_code == 0x2A) {                       /* Backspace */
            size_t len = strlen(ctx->address);

            if (len > 0) ctx->address[len - 1] = '\0';
            browser_app_draw_chrome(ctx);
            tui_flush();
            return true;
        }
        if (ascii >= 0x20 && ascii < 0x7F &&
            strlen(ctx->address) + 1 < sizeof(ctx->address)) {
            size_t len = strlen(ctx->address);

            ctx->address[len] = ascii;
            ctx->address[len + 1] = '\0';
            browser_app_draw_chrome(ctx);
            tui_flush();
            return true;
        }
        return true;
    }

    /* Chords go through the ONE modal chord resolver; a resolved label is
     * handled here (there is no second dispatcher). */
    if (modifiers & 0x02) {
        snprintf(stroke, sizeof(stroke), "C-%c", ascii);
    } else {
        snprintf(stroke, sizeof(stroke), "%c", ascii);
    }
    {
        char label[64];

        if (tui_widgets_route_key(stroke, label, sizeof(label))) {
            if (strcmp(label, "browser.close") == 0) {
                browser_app_request_close(ctx);
                return true;
            }
            if (strcmp(label, "browser.links") == 0) {
                browser_app_set_panel(ctx, BROWSER_PANEL_LINKS);
                return true;
            }
        }
    }

    switch (key_code) {
    case 0x29:                                   /* Esc */
        browser_app_request_close(ctx);
        return true;
    case 0x52:                                   /* Up */
        tui_viewport_scroll_by(-1);
        browser_app_refresh(ctx);
        return true;
    case 0x51:                                   /* Down */
        tui_viewport_scroll_by(1);
        browser_app_refresh(ctx);
        return true;
    case MODAL_KEY_PAGE_UP:
        tui_viewport_scroll_by(-tui_viewport_get_page_rows());
        browser_app_refresh(ctx);
        return true;
    case MODAL_KEY_PAGE_DOWN:
        tui_viewport_scroll_by(tui_viewport_get_page_rows());
        browser_app_refresh(ctx);
        return true;
    default:
        break;
    }
    if (ascii == 'l' || ascii == 'L') {
        browser_app_set_panel(ctx, BROWSER_PANEL_LINKS);
        return true;
    }
    if (ascii == 'h' || ascii == 'H') {
        browser_app_set_panel(ctx, BROWSER_PANEL_HISTORY);
        return true;
    }
    if (ascii == 'b' || ascii == 'B') {
        browser_app_set_panel(ctx, BROWSER_PANEL_BOOKMARKS);
        return true;
    }
    if (ascii == 't' || ascii == 'T') {
        browser_app_set_panel(ctx, BROWSER_PANEL_TABS);
        return true;
    }
    if (ascii == 'o' || ascii == 'O') {
        ctx->address_mode = true;
        ctx->address[0] = '\0';
        browser_app_draw_chrome(ctx);
        tui_flush();
        return true;
    }
    if (ascii == 'n' || ascii == 'N') {
        int tab = browser_engine_tab_new();

        if (tab >= 0) {
            (void)browser_engine_tab_set_url(tab, "");
        }
        browser_app_refresh(ctx);
        return true;
    }
    return false;
}

static bool browser_app_serial(void *ctx_ptr, const char *line)
{
    browser_app_ctx_t *ctx = (browser_app_ctx_t *)ctx_ptr;

    if (line == NULL) {
        return true;
    }
    while (*line == ' ' || *line == '\t') line++;
    if (ctx->address_mode) {
        if (*line != '\0') {
            browser_app_open_url(ctx, line);
            ctx->address_mode = false;
        }
        return true;
    }
    if (strcmp(line, "\\q") == 0 || strcmp(line, "\\quit") == 0 ||
        strcmp(line, "q") == 0 || strcmp(line, "quit") == 0) {
        browser_app_request_close(ctx);
        return true;
    }
    if (strncmp(line, "\\go ", 4) == 0) {
        browser_app_open_url(ctx, line + 4);
        return true;
    }
    if (strcmp(line, "\\refresh") == 0) {
        browser_app_refresh(ctx);
        return true;
    }
    if (strcmp(line, "\\links") == 0) {
        browser_app_set_panel(ctx, BROWSER_PANEL_LINKS);
        return true;
    }
    if (strcmp(line, "\\back") == 0) {
        browser_engine_back();
        browser_app_refresh(ctx);
        return true;
    }
    if (strcmp(line, "\\forward") == 0) {
        browser_engine_forward();
        browser_app_refresh(ctx);
        return true;
    }
    return false;
}

/** OSK seam: while the address draft is open, the on-screen keyboard edits it.
 *  The labels are the same ones editor_view_handle_osk receives. */
static bool browser_app_osk(const char *text, void *ctx_ptr)
{
    browser_app_ctx_t *ctx = (browser_app_ctx_t *)ctx_ptr;
    size_t alen;

    if (!ctx->address_mode || text == NULL) {
        return false;   /* not editing: let the shell input line have it */
    }
    alen = strlen(ctx->address);
    if (strcmp(text, LV_SYMBOL_NEW_LINE) == 0 || strcmp(text, "Enter") == 0) {
        char url[P4_CONFIG_BROWSER_URL_BYTES];

        snprintf(url, sizeof(url), "%s", ctx->address);
        ctx->address_mode = false;
        ctx->address[0] = '\0';
        browser_app_open_url(ctx, url);
        return true;
    }
    if (strcmp(text, LV_SYMBOL_BACKSPACE) == 0 || strcmp(text, "Backspace") == 0) {
        if (alen > 0) {
            ctx->address[alen - 1] = '\0';
        }
        browser_app_draw_chrome(ctx);
        tui_flush();
        return true;
    }
    if (strcmp(text, LV_SYMBOL_CLOSE) == 0 || strcmp(text, "Esc") == 0 ||
        strcmp(text, "Cancel") == 0) {
        ctx->address_mode = false;
        ctx->address[0] = '\0';
        browser_app_draw_chrome(ctx);
        tui_flush();
        return true;
    }
    if (strcmp(text, "Space") == 0 || strcmp(text, " ") == 0) {
        if (alen + 2 <= sizeof(ctx->address)) {
            ctx->address[alen] = ' ';
            ctx->address[alen + 1] = '\0';
            browser_app_draw_chrome(ctx);
            tui_flush();
        }
        return true;
    }
    /* Any other printable run appends (a character or a symbol page key). */
    {
        size_t tlen = strlen(text);

        if (tlen > 0 && tlen < 0x80 && alen + tlen + 1 <= sizeof(ctx->address)) {
            memcpy(ctx->address + alen, text, tlen);
            ctx->address[alen + tlen] = '\0';
            browser_app_draw_chrome(ctx);
            tui_flush();
        }
        return true;
    }
}

static bool browser_app_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    browser_app_ctx_t *ctx = (browser_app_ctx_t *)ctx_ptr;

    ctx->eg = eg;   /* close requests are signalled directly (V25) */
    modal_register_osk_handler(browser_app_osk, ctx);
    browser_engine_init();
    if (!tui_is_active() && tui_ready()) {
        (void)tui_init();
    }
    browser_engine_set_view_rows(browser_app_page_rows());
    if (browser_engine_tab_count() == 0) {
        (void)browser_engine_tab_new();
    }
    if (ctx->initial_url != NULL && ctx->initial_url[0] != '\0') {
        browser_app_open_url(ctx, ctx->initial_url);
    } else {
        browser_app_draw_chrome(ctx);
        tui_flush();
    }
    if (!ctx->raw_subscribed) {
        ctx->raw_subscribed = tui_raw_input_subscribe(browser_app_raw_input, ctx);
    }
    return true;
}

static void browser_app_service(void *ctx_ptr, EventBits_t bits)
{
    browser_app_ctx_t *ctx = (browser_app_ctx_t *)ctx_ptr;

    if (bits & MODAL_EVENT_PROGRESS_TICK) {
        browser_app_refresh(ctx);
    }
}

static void browser_app_close(void *ctx_ptr)
{
    browser_app_ctx_t *ctx = (browser_app_ctx_t *)ctx_ptr;

    modal_register_osk_handler(NULL, NULL);
    if (ctx->raw_subscribed) {
        tui_raw_input_unsubscribe(browser_app_raw_input);
        ctx->raw_subscribed = false;
    }
    /* The app narrowed the engine's view rows to its 23 page rows (open);
     * restore the full-page default, or every later one-shot `browser <url>`
     * render would stop at the app's row count and register no links
     * (bugs.md V25-adjacent, found by the s20 link legs). */
    browser_engine_set_view_rows(0);
    tui_deinit();   /* restore the shell transcript */
}

static void browser_app_reflow(void *ctx_ptr)
{
    browser_app_ctx_t *ctx = (browser_app_ctx_t *)ctx_ptr;

    browser_engine_repaint();
    browser_app_draw_chrome(ctx);
    tui_flush();
}

static const modal_surface_t s_browser_app_surface = {
    .name = "browser",
    .open = browser_app_open,
    .service = browser_app_service,
    .close = browser_app_close,
    .handle_usb_key = browser_app_key,
    .handle_serial_line = browser_app_serial,
    .reflow = browser_app_reflow,
    .abort_cancels = false,     /* the editor pattern: never force-close */
};

esp_err_t browser_app_run(const char *url, int *errorlevel)
{
    browser_app_ctx_t ctx;
    esp_err_t err;

    memset(&ctx, 0, sizeof(ctx));
    ctx.initial_url = url;
    if (errorlevel != NULL) {
        *errorlevel = 0;
    }
    err = modal_surface_run(&s_browser_app_surface, &ctx, errorlevel);
    if (err != ESP_OK && errorlevel != NULL) {
        *errorlevel = 1;
    }
    return err;
}
