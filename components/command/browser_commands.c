/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file browser_commands.c
 * @status stable
 * @test test/main/test_browser.c, test/main/test_browser_cache.c
 * @brief Thin `browser` / `html` verb front door over the ONE browser engine.
 *
 * Every subcommand delegates to components/browser (browser_engine.h /
 * browser_app.h): page state, history, bookmarks, links, forms, images,
 * scripts, snapshots, the parser selection and the render path all live there.
 * The `webapp` facade delegates here, so there is no second renderer, DOM,
 * event model or command dispatcher. The 12-line open verdict is formatted by
 * browser_verdict.h, shared with the engine.
 */

#include "p4minishell_config.h"
#include "command.h"
#include "shell.h"
#include "batch.h"
#include "browser.h"
#include "browser_engine.h"
#include "browser_app.h"
#include "browser_verdict.h"
#include "jsengine.h"
#include "modal.h"
#include "modal_surf.h"
#include "tui.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

/** command_init() calls this; the engine owns the caches and the link hook. */
void browser_init(void)
{
    /* Install the host seams so the engine (which sits below the command
     * layer) reaches the shell dispatcher and the ONE shared gfx canvas
     * without a direct command-layer dependency. */
    static const browser_host_ops_t host_ops = {
        .run_command = shell_execute_command_core,
        .run_command_async = shell_execute_command_async,
        .canvas_is_open = gfx_canvas_is_open,
        .canvas_surface = gfx_canvas_surface,
    };
    browser_engine_set_host_ops(&host_ops);
    browser_engine_init();
}

/* Compatibility front door: the renderer moved into the engine in v1.7
 * (browser_engine_render_html). Keep the documented command.h entry point so
 * existing batch scripts and tests reach the ONE implementation. */
int browser_render_html(const char *html, const char *base_url)
{
    return browser_engine_render_html(html, base_url);
}

/* `browser key pageup|pagedown` and the blocking html surface share the SAME
 * key handler: the verb feeds the exact HID keycode the surface handles, so a
 * script verifies the same scroll path a real keyboard drives. */
static bool html_surface_key(void *ctx_ptr, uint8_t key_code, uint8_t modifiers,
                             char ascii);

static int browser_audio_pcm_args(int argc, char **argv)
{
    int samples[64];
    int count = 0;
    unsigned rate = (argc >= 4) ? (unsigned)strtoul(argv[3], NULL, 10) : 0;
    int rc;

    for (int i = 4; i < argc && count < (int)(sizeof(samples) / sizeof(samples[0])); i++) {
        samples[count++] = atoi(argv[i]);
    }
    rc = browser_engine_audio_pcm(rate, samples, count);
    batch_set_errorlevel((uint8_t)rc);
    return rc;
}

int shell_command_browser(int argc, char **argv) {
    if (argc == 3 && shell_text_equals_ignore_case(argv[1], "key")) {
        uint8_t code;
        int before;
        bool handled;

        if (shell_text_equals_ignore_case(argv[2], "pageup")) {
            code = (uint8_t)MODAL_KEY_PAGE_UP;
        } else if (shell_text_equals_ignore_case(argv[2], "pagedown")) {
            code = (uint8_t)MODAL_KEY_PAGE_DOWN;
        } else {
            shell_print_usage("Usage: browser key pageup|pagedown");
            batch_set_errorlevel(2);
            return 2;
        }
        before = tui_viewport_get_offset();
        handled = html_surface_key(NULL, code, 0u, '\0');
        shell_transcript_appendf(
            "browser key: %s handled=%d offset %d -> %d page_rows=%d\n",
            argv[2], handled ? 1 : 0, before, tui_viewport_get_offset(),
            tui_viewport_get_page_rows());
        batch_set_errorlevel(handled ? 0 : 1);
        return handled ? 0 : 1;
    }
    if (argc >= 2 && shell_text_equals_ignore_case(argv[1], "app")) {
        int errorlevel = 0;
        const char *url = (argc >= 3) ? argv[2] : NULL;
        esp_err_t err = browser_app_run(url, &errorlevel);

        batch_set_errorlevel(err == ESP_OK ? (uint8_t)errorlevel : 1);
        return err == ESP_OK ? errorlevel : 1;
    }
    if (argc >= 2 && shell_text_equals_ignore_case(argv[1], "vga")) {
        if (argc < 3) {
            return browser_engine_vga_status();
        }
        if (shell_text_equals_ignore_case(argv[2], "on")) {
            int rc = browser_engine_vga_set(true);
            batch_set_errorlevel((uint8_t)rc);
            return rc;
        }
        if (shell_text_equals_ignore_case(argv[2], "off")) {
            int rc = browser_engine_vga_set(false);
            browser_engine_vga_detach();
            batch_set_errorlevel((uint8_t)rc);
            return rc;
        }
        shell_print_usage("Usage: browser vga on|off");
        return 2;
    }
    if (argc >= 4 && shell_text_equals_ignore_case(argv[1], "canvas") &&
        shell_text_equals_ignore_case(argv[2], "vga")) {
        int rc = browser_engine_canvas_vga(argv[3]);
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    if (argc >= 3 && shell_text_equals_ignore_case(argv[1], "audio") &&
        shell_text_equals_ignore_case(argv[2], "pcm")) {
        return browser_audio_pcm_args(argc, argv);
    }
    if (argc >= 3 && shell_text_equals_ignore_case(argv[1], "gamepad")) {
        int rc = browser_engine_gamepad((unsigned)strtoul(argv[2], NULL, 10));
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    if (argc >= 4 && shell_text_equals_ignore_case(argv[1], "snapshot")) {
        unsigned slot = (unsigned)strtoul(argv[3], NULL, 10);
        int rc;

        if (shell_text_equals_ignore_case(argv[2], "save")) {
            rc = browser_engine_snapshot_save(slot);
        } else if (shell_text_equals_ignore_case(argv[2], "load")) {
            rc = browser_engine_snapshot_load(slot);
        } else {
            shell_print_usage("Usage: browser snapshot save|load <slot>");
            return 2;
        }
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    if (argc >= 3 && shell_text_equals_ignore_case(argv[1], "live") &&
        shell_text_equals_ignore_case(argv[2], "stream")) {
        if (argc < 4) {
            shell_print_usage("Usage: browser live stream <url> [cap]");
            return 2;
        }
        {
            size_t cap = (argc >= 5) ? (size_t)strtoul(argv[4], NULL, 10) : 0;
            int rc = browser_engine_live_stream(argv[3], cap);

            batch_set_errorlevel((uint8_t)rc);
            return rc;
        }
    }
    if (argc >= 3 && shell_text_equals_ignore_case(argv[1], "live")) {
        int rc = browser_engine_live(argv[2]);
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    if (argc >= 2 && shell_text_equals_ignore_case(argv[1], "links")) {
        int rc = browser_engine_links();
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    if (argc >= 3 && shell_text_equals_ignore_case(argv[1], "link")) {
        int rc = browser_engine_link(atoi(argv[2]));
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    if (argc >= 3 && shell_text_equals_ignore_case(argv[1], "form")) {
        int rc = browser_engine_submit_form(argv[2]);
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    if (argc >= 2 && shell_text_equals_ignore_case(argv[1], "tab")) {
        if (argc >= 3 && shell_text_equals_ignore_case(argv[2], "new")) {
            int tab = browser_engine_tab_new();
            if (tab < 0) {
                shell_print_error("browser tab: table is full");
                batch_set_errorlevel(1);
                return 1;
            }
            shell_transcript_appendf("browser tab: new %d\n", tab + 1);
            return 0;
        }
        if (argc >= 4 && shell_text_equals_ignore_case(argv[2], "select")) {
            int rc = browser_engine_tab_select(atoi(argv[3]) - 1);
            batch_set_errorlevel((uint8_t)rc);
            return rc;
        }
        if (argc >= 4 && shell_text_equals_ignore_case(argv[2], "close")) {
            int rc = browser_engine_tab_close(atoi(argv[3]) - 1);
            if (rc < 0) {
                batch_set_errorlevel(1);
                return 1;
            }
            return 0;
        }
        browser_engine_tab_list();
        return 0;
    }

    if (argc < 2) {
        shell_print_usage("browser <url|file> | browser app [url] | browser live <url> | browser live stream <url> [cap] | browser back | browser forward | browser swipe <back|forward> | browser key <pageup|pagedown> | browser links | browser link <n> | browser js <id> | browser form <id> | browser css | browser vga <on|off> | browser canvas vga <id> | browser audio pcm <rate> <samples...> | browser gamepad <index> | browser snapshot save|load <slot> | browser bookmark [add|del|list] | browser tab [new|select|close|list]");
        return 2;
    }
    if (strcmp(argv[1], "css") == 0) {
        return browser_engine_css_dump();
    }
    if (strcmp(argv[1], "cache") == 0) {
        if (argc >= 3 && strcmp(argv[2], "clear") == 0) {
            return browser_engine_cache_clear();
        }
        return browser_engine_cache_status();
    }
    if (strcmp(argv[1], "back") == 0) {
        int rc = browser_engine_back();
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    if (strcmp(argv[1], "forward") == 0) {
        int rc = browser_engine_forward();
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    if (strcmp(argv[1], "swipe") == 0) {
        int rc = browser_engine_swipe(argc >= 3 ? argv[2] : "back");
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    if (strcmp(argv[1], "js") == 0) {
        int rc = browser_engine_js(argc >= 3 ? argv[2] : NULL);
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    if (strcmp(argv[1], "bookmark") == 0) {
        if (argc < 3 || strcmp(argv[2], "list") == 0) {
            return browser_engine_bookmark_list();
        }
        if (strcmp(argv[2], "add") == 0) {
            if (argc < 5) {
                shell_print_usage("browser bookmark add <name> <url>");
                return 2;
            }
            return browser_engine_bookmark_add(argv[3], argv[4]);
        }
        if (strcmp(argv[2], "del") == 0) {
            if (argc < 4) {
                shell_print_usage("browser bookmark del <name>");
                return 2;
            }
            return browser_engine_bookmark_del(argv[3]);
        }
        shell_print_usage("browser bookmark [add|del|list]");
        return 2;
    }
    {
        int rc = browser_engine_open(argv[1]);
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
}

/* `html [/no] <file|url>` - the batch/native entry point to the page engine.
 * At most one renderer: this is the same parse/CSS/JS/render path `browser`
 * uses. Blocking by default (Esc/q closes); `/no` keeps the page up like
 * `browser`, for scripts that continue immediately. */
typedef struct {
    const char *target;
    EventGroupHandle_t eg;
} html_ctx_t;

static void html_request_close(html_ctx_t *ctx)
{
    if (ctx != NULL && ctx->eg != NULL) {
        xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSE_REQUEST);
    }
}

static bool html_surface_open(void *ctx_ptr, EventGroupHandle_t eg)
{
    html_ctx_t *ctx = (html_ctx_t *)ctx_ptr;

    ctx->eg = eg;
    return browser_engine_open(ctx->target) == 0;
}

static void html_surface_service(void *ctx_ptr, EventBits_t bits)
{
    (void)ctx_ptr;
    (void)bits;
}

static void html_surface_close(void *ctx_ptr)
{
    html_ctx_t *ctx = (html_ctx_t *)ctx_ptr;

    tui_deinit();   /* restore the shell transcript */
    if (ctx != NULL && ctx->eg != NULL) {
        xEventGroupSetBits(ctx->eg, MODAL_EVENT_CLOSED);
    }
}

static void html_surface_reflow(void *ctx_ptr)
{
    (void)ctx_ptr;
    browser_engine_repaint();
}

static bool html_surface_key(void *ctx_ptr, uint8_t key_code, uint8_t modifiers,
                             char ascii)
{
    html_ctx_t *ctx = (html_ctx_t *)ctx_ptr;

    (void)modifiers;
    if (key_code == 0x29 || ascii == 'q' || ascii == 'Q') {   /* Esc / q */
        html_request_close(ctx);
        return true;
    }
    if (key_code == 0x52) {   /* Up */
        tui_viewport_scroll_by(-1);
        browser_engine_repaint();
        return true;
    }
    if (key_code == 0x51) {   /* Down */
        tui_viewport_scroll_by(1);
        browser_engine_repaint();
        return true;
    }
    /* PageUp/PageDown scroll by one visible page. Same viewport, same present
     * path as Up/Down - no second scroll state or input surface. */
    if (key_code == MODAL_KEY_PAGE_UP) {
        tui_viewport_scroll_by(-tui_viewport_get_page_rows());
        browser_engine_repaint();
        return true;
    }
    if (key_code == MODAL_KEY_PAGE_DOWN) {
        tui_viewport_scroll_by(tui_viewport_get_page_rows());
        browser_engine_repaint();
        return true;
    }
    return false;
}

static bool html_surface_serial(void *ctx_ptr, const char *line)
{
    html_ctx_t *ctx = (html_ctx_t *)ctx_ptr;

    if (line == NULL) {
        return true;
    }
    while (*line == ' ' || *line == '\t') line++;
    if (*line == '\0' || strcmp(line, "q") == 0 || strcmp(line, "Q") == 0 ||
        strcmp(line, "quit") == 0 || strcmp(line, "close") == 0) {
        html_request_close(ctx);
        return true;
    }
    if (strcmp(line, "down") == 0) {
        tui_viewport_scroll_by(1);
        browser_engine_repaint();
        return true;
    }
    if (strcmp(line, "up") == 0) {
        tui_viewport_scroll_by(-1);
        browser_engine_repaint();
        return true;
    }
    return false;
}

static const modal_surface_t s_html_surface = {
    .name = "html",
    .open = html_surface_open,
    .service = html_surface_service,
    .close = html_surface_close,
    .handle_usb_key = html_surface_key,
    .handle_serial_line = html_surface_serial,
    .reflow = html_surface_reflow,
    .abort_cancels = true,
};

int browser_html_show(const char *target)
{
    html_ctx_t ctx = { .target = target, .eg = NULL };
    int errorlevel = 0;

    if (target == NULL || target[0] == '\0') {
        return 1;
    }
    if (modal_surface_run(&s_html_surface, &ctx, &errorlevel) != ESP_OK) {
        return 1;
    }
    return errorlevel;
}

int shell_command_html(int argc, char **argv)
{
    bool nonblocking = false;
    const char *target = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "/no") == 0) {
            nonblocking = true;
        } else if (target == NULL) {
            target = argv[i];
        }
    }
    if (target == NULL || target[0] == '/') {
        shell_print_usage("Usage: html [/no] <file|url>  (Esc closes; /no keeps the page up)");
        return 2;
    }
    if (nonblocking) {
        int rc = browser_engine_open(target);
        batch_set_errorlevel((uint8_t)rc);
        return rc;
    }
    return browser_html_show(target);
}
