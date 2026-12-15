/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file browser_engine.c
 * @brief The browser engine: page state, history, bookmarks, links, forms,
 *        images, scripts, snapshots and the open/render/navigate core.
 *
 * One engine, one parser, one renderer, one event model. The `browser` verb
 * (components/command/browser_commands.c) and the browser modal app
 * (components/browser/browser_app.c) are thin front doors over this API, and
 * the batch `webapp` facade delegates to those. There is no second renderer,
 * DOM, JS runtime, palette, sampler, history store or link registry here.
 *
 * XML / XHTML: the open path selects dom_parse_xml() for an XML media type or
 * a .xml/.xhtml/.xht URL. Malformed input is never repaired: it becomes an
 * honest error page plus the `xml_not_well_formed` verdict reason. HTML keeps
 * the forgiving dom_parse() path unchanged.
 */

#include "browser_engine.h"

#include "p4minishell_config.h"
#include "shell.h"
#include "jsengine.h"
#include "js_canvas.h"
#include "dom.h"
#include "dom_xml.h"
#include "dom_render.h"
#include "dom_image.h"
#include "css.h"
#include "html.h"
#include "networking.h"
#include "tui.h"
#include "storage.h"
#include "p4heap.h"
#include "gfx.h"
#include "ansi.h"          /* ansi_cga_nearest: the ONE DOS/CGA nearest-colour */
#include "applib_time.h"   /* app_now_us: the one microsecond clock */
#include "applib_state.h"  /* app_save_slot_put/get: bounded webapp snapshots */
#include "applib_gamepad.h"/* app_gamepad_state: the ONE HID-decoded gamepad slot */
#include "tui_pane.h"      /* tui_raw_input_subscribe: the ONE raw event path */
#include "audio.h"         /* audio_mix_stream_handle: the one mixer */
#include "audio_engine.h"  /* audio_mix_stream_pcm: the one PCM feed */
#include "imgdec.h"
#include "emoji_core.h"
#include "emoji.h"
#include "imagefile.h"
#include "modal.h"
#include "modal_surf.h"   /* MODAL_KEY_PAGE_UP / MODAL_KEY_PAGE_DOWN */
#include "browser.h"
#include "browser_verdict.h"
#include "clock.h"
#include "strutil.h"      /* strutil_appendf: the ONE bounded append */
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* Persisted under the SD root. ALL SD I/O goes through components/storage (a
 * guarded session + atomic temp+rename); `sd:/` is the storage path alias, not
 * a VFS mount, so a raw fopen() on it would silently fail. */
#define BROWSER_HIST_FILE  "sd:/BROWSER.HIST"
#define BROWSER_BOOK_FILE  "sd:/BROWSER.BOOK"
#define BROWSER_URL_LEN    P4_CONFIG_BROWSER_URL_BYTES
#define BROWSER_NAME_LEN   64
#define BROWSER_HIST_TEXT_BYTES \
    ((size_t)P4_CONFIG_BROWSER_HISTORY_MAX * (BROWSER_URL_LEN + 1) + 1)
#define BROWSER_BOOK_TEXT_BYTES \
    ((size_t)P4_CONFIG_BROWSER_BOOKMARK_MAX * (BROWSER_NAME_LEN + BROWSER_URL_LEN + 2) + 1)


/* Bulk tables live in PSRAM, allocated on first use, NOT in .bss: internal
 * SRAM is the scarce boot resource (see ai-context.md). */
static char (*s_history)[BROWSER_URL_LEN] = NULL;
static int s_history_count = 0;
static int s_history_pos = 0;
static bool s_history_loaded = false;

typedef struct {
    char name[BROWSER_NAME_LEN];
    char url[BROWSER_URL_LEN];
} browser_bookmark_t;

static browser_bookmark_t *s_bookmarks = NULL;
static int s_bookmark_count = 0;

/* Lazily allocate the history and bookmark tables (PSRAM-first, internal
 * fallback). Return false on OOM so callers degrade instead of faulting. */
static bool browser_history_ensure(void) {
    if (s_history == NULL) {
        s_history = p4heap_calloc_any(P4_CONFIG_BROWSER_HISTORY_MAX, BROWSER_URL_LEN);
    }
    return s_history != NULL;
}

static bool browser_bookmarks_ensure(void) {
    if (s_bookmarks == NULL) {
        s_bookmarks = p4heap_calloc_any(P4_CONFIG_BROWSER_BOOKMARK_MAX, sizeof(*s_bookmarks));
    }
    return s_bookmarks != NULL;
}

/* ---- History persistence ---- */

/* Read a whole SD text file through the guarded session into a heap buffer.
 * @p max_bytes bounds the file: anything larger is refused instead of being
 * silently truncated (a half-parsed page or a half-loaded history would be a
 * false success). Returns a NUL-terminated buffer (caller frees) or NULL when
 * unavailable, too large, or out of memory. */
static char *browser_read_text_file(const char *path, size_t max_bytes)
{
    char resolved[P4_CONFIG_SD_PATH_BYTES];
    shell_sd_session_t session;
    FILE *f;
    char *buf;
    size_t cap = 512;
    size_t len = 0;
    int c;

    if (max_bytes < 2) {
        return NULL;
    }
    if (cap > max_bytes) {
        cap = max_bytes;
    }
    if (shell_fs_resolve_path(path, resolved, sizeof(resolved)) != ESP_OK) {
        return NULL;
    }
    if (shell_sd_begin(&session) != ESP_OK) {
        return NULL;
    }
    f = fopen(resolved, "r");
    if (f == NULL) {
        shell_sd_end(&session, "browser");
        return NULL;
    }
    buf = malloc(cap);
    if (buf == NULL) {
        fclose(f);
        shell_sd_end(&session, "browser");
        return NULL;
    }
    while ((c = fgetc(f)) != EOF) {
        if (len + 1 >= cap) {
            size_t ncap = cap * 2;
            char *grown;

            if (ncap > max_bytes) {
                ncap = max_bytes;
            }
            if (ncap <= cap) {
                /* The file is larger than the caller's budget: refuse it
                 * rather than returning a truncated document. */
                free(buf);
                fclose(f);
                shell_sd_end(&session, "browser");
                return NULL;
            }
            grown = realloc(buf, ncap);
            if (grown == NULL) {
                free(buf);
                fclose(f);
                shell_sd_end(&session, "browser");
                return NULL;
            }
            buf = grown;
            cap = ncap;
        }
        buf[len++] = (char)c;
    }
    buf[len] = '\0';
    fclose(f);
    shell_sd_end(&session, "browser");
    return buf;
}

/* ---- Chunked large page / live-body streaming ----
 *
 * Whole-file reads (browser_read_text_file above) stay for small history and
 * bookmark files. Large HTML and image files are streamed through the ONE
 * storage core's chunk handle instead: storage_chunk_open/read_at/close never
 * allocates a hidden buffer, opens one guarded SD session per call and refuses
 * an over-cap file with an explicit verdict. There is no second filesystem,
 * no fopen() on `sd:/` and no silent truncation. */
#define BROWSER_CHUNK_STEP 4096u

/** Stream a page from @p path through chunked reads into a heap buffer.
 *  @p cap is the caller's byte cap (over cap returns NULL with a transcript
 *  verdict); @p out_n receives the size on success. The buffer is NUL-terminated
 *  so it can go straight to the ONE HTML parser. */
static char *browser_chunked_read(const char *path, size_t cap, size_t *out_n)
{
    storage_chunk_t chunk;
    char *buf;
    size_t len = 0;
    size_t used = 0;

    if (out_n != NULL) *out_n = 0;
    if (cap < 2 || path == NULL) return NULL;
    if (storage_chunk_open(path, &chunk) != ESP_OK) return NULL;
    if ((size_t)chunk.size > cap) {
        shell_transcript_appendf(
            "browser.chunk=fail:reason=over_cap path=%s bytes=%u cap=%u\n",
            path, (unsigned)chunk.size, (unsigned)cap);
        storage_chunk_close(&chunk);
        return NULL;
    }
    used = (size_t)chunk.size + 1u;
    buf = malloc(used);
    if (buf == NULL) {
        storage_chunk_close(&chunk);
        return NULL;
    }
    while (len < (size_t)chunk.size) {
        size_t want = (size_t)chunk.size - len;

        if (want > BROWSER_CHUNK_STEP) want = BROWSER_CHUNK_STEP;
        if (storage_chunk_read_at(&chunk, (uint32_t)len, buf + len, want) != ESP_OK) {
            free(buf);
            storage_chunk_close(&chunk);
            return NULL;
        }
        len += want;
    }
    buf[len] = '\0';
    storage_chunk_close(&chunk);
    if (out_n != NULL) *out_n = len;
    return buf;
}

/** Stream a fetched live body into a bounded cache file through the ONE
 *  storage core's chunk writer. Returns the bytes written or 0 on refusal;
 *  every refusal is a verdict line, never a silent success. */
static size_t browser_live_cache_body(const char *path, const uint8_t *body,
                                      size_t bytes)
{
    storage_chunk_t chunk;
    char *text;
    size_t written = 0;

    if (body == NULL || bytes == 0) return 0;
    if (bytes > STORAGE_CHUNK_MAX_BYTES) {
        shell_transcript_appendf(
            "browser.live.cache=fail:reason=over_cap bytes=%u cap=%u\n",
            (unsigned)bytes, (unsigned)STORAGE_CHUNK_MAX_BYTES);
        return 0;
    }
    /* A chunk handle captures the file size at open and never grows a file.
     * Seed the cache at its final size through storage's ONE atomic text write
     * core first, then stream the bytes through the chunk writer. */
    text = malloc(bytes + 1u);
    if (text == NULL) return 0;
    memcpy(text, body, bytes);
    text[bytes] = '\0';
    if (storage_write_text_file(path, text) != ESP_OK) {
        free(text);
        shell_transcript_appendf(
            "browser.live.cache=fail:reason=write_error path=%s\n", path);
        return 0;
    }
    free(text);
    if (storage_chunk_open(path, &chunk) != ESP_OK) {
        shell_transcript_appendf(
            "browser.live.cache=fail:reason=open_error path=%s\n", path);
        return 0;
    }
    while (written < bytes) {
        size_t want = bytes - written;

        if (want > BROWSER_CHUNK_STEP) want = BROWSER_CHUNK_STEP;
        if (storage_chunk_write_at(&chunk, (uint32_t)written,
                                   body + written, want) != ESP_OK) {
            break;
        }
        written += want;
    }
    storage_chunk_close(&chunk);
    shell_transcript_appendf(
        "browser.live.cache=%s path=%s bytes=%u cap=%u\n",
        written == bytes ? "ok" : "fail:reason=short_write", path,
        (unsigned)written, (unsigned)STORAGE_CHUNK_MAX_BYTES);
    return written;
}

static void browser_history_load(void) {
    if (!browser_history_ensure()) return;
    if (s_history_loaded) return;
    s_history_loaded = true;

    char *text = browser_read_text_file(BROWSER_HIST_FILE, BROWSER_HIST_TEXT_BYTES);
    if (text == NULL) return;

    char *line = text;
    while (s_history_count < P4_CONFIG_BROWSER_HISTORY_MAX) {
        char *nl = strchr(line, '\n');
        if (nl != NULL) {
            *nl = '\0';
        }
        size_t len = strlen(line);
        while (len > 0 && line[len - 1] == '\r') {
            line[--len] = '\0';
        }
        if (len > 0) {
            strncpy(s_history[s_history_count], line, BROWSER_URL_LEN - 1);
            s_history[s_history_count][BROWSER_URL_LEN - 1] = '\0';
            s_history_count++;
        }
        if (nl == NULL) {
            break;
        }
        line = nl + 1;
    }
    free(text);
    s_history_pos = s_history_count > 0 ? s_history_count - 1 : 0;
}

static void browser_history_save(void) {
    if (s_history == NULL) return;
    size_t cap = (size_t)P4_CONFIG_BROWSER_HISTORY_MAX * (BROWSER_URL_LEN + 1) + 1;
    char *text = malloc(cap);
    if (text == NULL) return;
    size_t pos = 0;
    for (int i = 0; i < s_history_count && pos < cap; i++) {
        pos = strutil_appendf(text, cap, pos, "%s\n", s_history[i]);
    }
    (void)storage_write_text_file(BROWSER_HIST_FILE, text);
    free(text);
}

static void browser_push_history(const char *url) {
    if (!browser_history_ensure()) return;
    browser_history_load();
    /* Don't add duplicate of current entry. */
    if (s_history_count > 0 && strcmp(s_history[s_history_pos], url) == 0) {
        return;
    }
    if (s_history_count < P4_CONFIG_BROWSER_HISTORY_MAX) {
        strncpy(s_history[s_history_count], url, BROWSER_URL_LEN - 1);
        s_history[s_history_count][BROWSER_URL_LEN - 1] = '\0';
        s_history_count++;
        s_history_pos = s_history_count - 1;
    } else {
        memmove(s_history[0], s_history[1], (P4_CONFIG_BROWSER_HISTORY_MAX - 1) * BROWSER_URL_LEN);
        strncpy(s_history[P4_CONFIG_BROWSER_HISTORY_MAX - 1], url, BROWSER_URL_LEN - 1);
        s_history[P4_CONFIG_BROWSER_HISTORY_MAX - 1][BROWSER_URL_LEN - 1] = '\0';
        s_history_pos = P4_CONFIG_BROWSER_HISTORY_MAX - 1;
    }
    browser_history_save();
}

static const char *browser_back(void) {
    if (!browser_history_ensure()) return NULL;
    browser_history_load();
    if (s_history_pos > 0) s_history_pos--;
    return s_history[s_history_pos];
}

static const char *browser_forward(void) {
    if (!browser_history_ensure()) return NULL;
    browser_history_load();
    if (s_history_pos < s_history_count - 1) s_history_pos++;
    return s_history[s_history_pos];
}

/* ---- Bookmark persistence ---- */

static void browser_bookmarks_load(void) {
    if (!browser_bookmarks_ensure()) return;
    /* The chapter is re-read on every `browser bookmark ...` command: reset the
     * mirror first or each call would append a duplicate copy of the file. */
    s_bookmark_count = 0;

    char *text = browser_read_text_file(BROWSER_BOOK_FILE, BROWSER_BOOK_TEXT_BYTES);
    if (text == NULL) return;

    char *line = text;
    while (s_bookmark_count < P4_CONFIG_BROWSER_BOOKMARK_MAX) {
        char *nl = strchr(line, '\n');
        if (nl != NULL) {
            *nl = '\0';
        }
        char *sep = strchr(line, '|');
        if (sep != NULL) {
            *sep = '\0';
            char *name = line;
            char *url = sep + 1;
            size_t nl_name = strlen(name);
            while (nl_name > 0 && name[nl_name - 1] == '\r') {
                name[--nl_name] = '\0';
            }
            size_t nl_url = strlen(url);
            while (nl_url > 0 && url[nl_url - 1] == '\r') {
                url[--nl_url] = '\0';
            }
            if (nl_name > 0 && nl_url > 0 &&
                strlen(name) < BROWSER_NAME_LEN && strlen(url) < BROWSER_URL_LEN) {
                strncpy(s_bookmarks[s_bookmark_count].name, name, BROWSER_NAME_LEN - 1);
                s_bookmarks[s_bookmark_count].name[BROWSER_NAME_LEN - 1] = '\0';
                strncpy(s_bookmarks[s_bookmark_count].url, url, BROWSER_URL_LEN - 1);
                s_bookmarks[s_bookmark_count].url[BROWSER_URL_LEN - 1] = '\0';
                s_bookmark_count++;
            }
        }
        if (nl == NULL) {
            break;
        }
        line = nl + 1;
    }
    free(text);
}

static void browser_bookmarks_save(void) {
    if (s_bookmarks == NULL) return;
    size_t per = (size_t)BROWSER_NAME_LEN + BROWSER_URL_LEN + 2;
    size_t cap = (size_t)P4_CONFIG_BROWSER_BOOKMARK_MAX * per + 1;
    char *text = malloc(cap);
    if (text == NULL) return;
    size_t pos = 0;
    for (int i = 0; i < s_bookmark_count && pos < cap; i++) {
        pos = strutil_appendf(text, cap, pos, "%s|%s\n",
                              s_bookmarks[i].name, s_bookmarks[i].url);
    }
    (void)storage_write_text_file(BROWSER_BOOK_FILE, text);
    free(text);
}

static int browser_bookmark_add(const char *name, const char *url) {
    if (!browser_bookmarks_ensure()) return -1;
    for (int i = 0; i < s_bookmark_count; i++) {
        if (strcmp(s_bookmarks[i].name, name) == 0) {
            strncpy(s_bookmarks[i].url, url, BROWSER_URL_LEN - 1);
            s_bookmarks[i].url[BROWSER_URL_LEN - 1] = '\0';
            browser_bookmarks_save();
            return 0;
        }
    }
    if (s_bookmark_count >= P4_CONFIG_BROWSER_BOOKMARK_MAX) return -1;
    strncpy(s_bookmarks[s_bookmark_count].name, name, BROWSER_NAME_LEN - 1);
    s_bookmarks[s_bookmark_count].name[BROWSER_NAME_LEN - 1] = '\0';
    strncpy(s_bookmarks[s_bookmark_count].url, url, BROWSER_URL_LEN - 1);
    s_bookmarks[s_bookmark_count].url[BROWSER_URL_LEN - 1] = '\0';
    s_bookmark_count++;
    browser_bookmarks_save();
    return 0;
}

static int browser_bookmark_del(const char *name) {
    if (!browser_bookmarks_ensure()) return -1;
    for (int i = 0; i < s_bookmark_count; i++) {
        if (strcmp(s_bookmarks[i].name, name) == 0) {
            memmove(&s_bookmarks[i], &s_bookmarks[i + 1],
                    (s_bookmark_count - i - 1) * sizeof(browser_bookmark_t));
            s_bookmark_count--;
            browser_bookmarks_save();
            return 0;
        }
    }
    return -1;
}

/* ---- Page state (kept alive for in-page JS event dispatch) ---- */
typedef struct browser_html_hints_s browser_html_hints_t;
static dom_tree_t *s_page_tree = NULL;
static css_ruleset_t *s_page_rules = NULL;
static browser_html_hints_t *s_page_hints = NULL;
static char s_page_base[BROWSER_URL_LEN];
static size_t s_js_budget = 0;
/* Content rows the page renderer lays out into. The verb/shell path uses the
 * full TUI page; the browser modal app narrows it to its content band so the
 * address bar and status row stay app-drawn. */
static int s_view_rows = P4_CONFIG_TUI_PAGE_ROWS;

/* Verdict state for the current open. All of it is transient, derived from the
 * one renderer / one transport, and never a second copy of page state. */
static int s_renderable_cells = 0;
static uint8_t s_open_caps = 0;
/* Set while rendering a synthesized error page so it never enters the page
 * cache: a later open of the same URL must retry the network. */
static bool s_suppress_cache = false;
static int s_images_total = 0;
static int s_images_ok = 0;
static int s_images_resized = 0;
static int s_images_missing = 0;
static int s_images_fallback = 0;
static int s_last_status = 0;
static char s_last_mime[32] = "-";
static char s_last_charset[32] = "-";
/* Specific XML well-formedness failure for the current open ("" when none). */
static char s_last_xml_reason[128];

/* ---- Optional 320x200 / 256-colour image presentation ----
 *
 * The text grid is unchanged: every cell, link region and status line still
 * comes from the ONE DOM/CSS/TUI renderer. VGA mode only adds a second
 * *presentation* of decoded bitmaps into the core track's 256-colour canvas.
 * There is no second quantiser: images, CSS backgrounds and <canvas> snapshots
 * all hand their decoded RGB565 surface to gfx_vga_blit_rgb565(), which owns the
 * one RGB565 -> palette-index mapping. The default cell path never calls any of
 * this, so all existing host baselines stay byte-identical. */
#define BROWSER_VGA_W P4_CONFIG_VGA_W
#define BROWSER_VGA_H P4_CONFIG_VGA_H

static bool s_vga_enabled = false;
static bool s_vga_ready = false;
static uint32_t s_vga_blits = 0;

/* ---- Host seams -------------------------------------------------------
 *
 * The command layer installs these at init; the engine (which sits below
 * components/command) reaches the shell dispatcher and the ONE shared gfx
 * canvas only through them. Before install every accessor reports the honest
 * "unavailable" verdict. */
static browser_host_ops_t s_host_ops;

void browser_engine_set_host_ops(const browser_host_ops_t *ops)
{
    s_host_ops = (ops != NULL) ? *ops : (browser_host_ops_t){0};
}

static bool browser_canvas_is_open(void)
{
    return (s_host_ops.canvas_is_open != NULL) ? s_host_ops.canvas_is_open() : false;
}

static gfx_surface_t *browser_canvas_surface(void)
{
    return (s_host_ops.canvas_surface != NULL) ? s_host_ops.canvas_surface() : NULL;
}

/** The browser never owns a second canvas: it borrows the ONE shared gfx
 *  surface the `gfx` verbs allocate. Without an open canvas there is no indexed
 *  presentation and the command says so instead of inventing one. */
static gfx_surface_t *browser_vga_canvas(void)
{
    if (!browser_canvas_is_open()) return NULL;
    return browser_canvas_surface();
}

/** Idempotently convert the shared canvas to indexed mode. gfx_vga_init()
 *  seeds the ONE 256-entry palette (CGA slots + xterm cube), so there is no
 *  browser-local quantiser and no browser-local palette. */
static void browser_vga_ensure(void)
{
    gfx_surface_t *s = browser_vga_canvas();

    if (s == NULL) {
        s_vga_ready = false;   /* the shared canvas was closed or detached */
        return;
    }
    if (s->vga_mode) {
        s_vga_ready = true;
        return;
    }
    if (gfx_vga_init(s)) {
        s_vga_ready = true;
        gfx_vga_refresh(s);
    }
}

/** The ONE VGA blit entry point: every decoded bitmap â€” <img>, CSS background
 *  and <canvas> snapshot â€” is quantised by gfx_vga_blit_rgb565 over the same
 *  surface/palette. Images are tiled deterministically into the 320x200 canvas.
 */
static void browser_vga_blit_surface(const gfx_surface_t *src)
{
    gfx_surface_t *dst;
    int tile;

    if (!s_vga_enabled || src == NULL || src->px == NULL ||
        src->w < 1 || src->h < 1) {
        return;
    }
    browser_vga_ensure();
    dst = browser_vga_canvas();
    if (!s_vga_ready || dst == NULL) return;
    tile = (int)(s_vga_blits % 16u);
    gfx_vga_blit_rgb565(dst, src, (tile % 4) * 80, (tile / 4) * 50);
    s_vga_blits++;
}

/** Wrap an already-quantised RGB565 buffer (the canvas snapshot path) in a
 *  borrowed surface so it takes the exact same blit path as a decoded <img>. */
static void browser_vga_blit_pixels(const uint16_t *px, int w, int h)
{
    gfx_surface_t borrowed;

    if (px == NULL || w < 1 || h < 1) return;
    memset(&borrowed, 0, sizeof(borrowed));
    borrowed.px = (uint16_t *)px;
    borrowed.w = w;
    borrowed.h = h;
    browser_vga_blit_surface(&borrowed);
}

static void browser_vga_set(bool on)
{
    s_vga_enabled = on;
    if (on) {
        browser_vga_ensure();
    }
    if (s_vga_ready) {
        gfx_surface_t *s = browser_vga_canvas();

        if (s != NULL) gfx_vga_refresh(s);
    }
}

/* ---- Full-frame indexed canvas presentation (320x200 x 256) ----
 *
 * The cell path above is untouched: text, links, CSS colours and the address/
 * status bars still render into the ONE 80x25 TUI frame. This additive path
 * paints an opened <canvas> as a single 320x200 palette-index frame on the ONE
 * shared gfx canvas. It reuses the blessed gfx contract: gfx_vga_vram_mut() is
 * the only mutable index accessor (and the honest "indexed canvas is open"
 * probe), gfx_vga_column() is the only index writer, gfx_vga_dirty() declares
 * the rectangle, and gfx_present_vsync_subscribe() hooks the ONE panel vsync
 * owner. Per-pixel colour uses the ONE DOS/CGA nearest-colour core
 * (ansi_cga_nearest); there is no second quantiser, palette, surface or task.
 */
static bool s_vga_full_subscribed = false;
static gfx_surface_t *s_vga_full_surface = NULL;
static uint32_t s_vga_full_presents = 0;

/** Vsync callback on the ONE panel vsync owner. The owner expands VRAM through
 *  the one palette into the panel framebuffer; we only expand the shadow px and
 *  close the dirty rectangle after each presented frame. */
static void browser_vga_full_vsync(void *ctx)
{
    gfx_surface_t *s = (gfx_surface_t *)ctx;

    if (s == NULL || !s->vga_mode) return;
    gfx_vga_refresh(s);
    gfx_vga_dirty_clear(s);
    s_vga_full_presents++;
}

/** Paint the canvas registered under DOM id @p id as one indexed frame.
 *  @return 0 on success, 1 on an honest refusal, 2 on a usage error. */
static int browser_canvas_vga_full(const char *id)
{
    dom_node_t *node;
    js_canvas_t *canvas;
    gfx_surface_t *s;
    const uint8_t *rgba;
    uint8_t *vram;
    uint8_t col[BROWSER_VGA_H];
    int w;
    int h;
    int x;
    int y;
    size_t stride;

    if (id == NULL || id[0] == '\0') {
        shell_print_usage("Usage: browser canvas vga <canvas-id>");
        return 2;
    }
    if (!browser_canvas_is_open() || (s = browser_canvas_surface()) == NULL) {
        shell_print_error(
            "browser canvas vga: no indexed canvas; run 'gfx vga init' first");
        shell_transcript_appendf(
            "browser.canvas.vga=fail:reason=no_indexed_canvas id=%s\n", id);
        return 1;
    }
    node = (s_page_tree != NULL) ? dom_find_by_id(s_page_tree, id) : NULL;
    canvas = (node != NULL) ? js_canvas_find_node(node) : NULL;
    if (canvas == NULL) {
        shell_print_error("browser canvas vga: no canvas '%s' on the loaded page", id);
        shell_transcript_appendf(
            "browser.canvas.vga=fail:reason=no_canvas_with_id id=%s\n", id);
        return 1;
    }
    /* The blessed accessor is the probe: NULL means the shared canvas is not
     * in indexed mode, so refuse instead of inventing a second VRAM buffer. */
    vram = gfx_vga_vram_mut(s);
    if (vram == NULL) {
        shell_print_error("browser canvas vga: shared canvas is not indexed");
        shell_transcript_appendf(
            "browser.canvas.vga=fail:reason=not_indexed id=%s\n", id);
        return 1;
    }
    (void)vram;   /* the column writer below is the only index mutator we use */

    rgba = js_canvas_pixels(canvas);
    w = js_canvas_width(canvas);
    h = js_canvas_height(canvas);
    if (rgba == NULL || w < 1 || h < 1) {
        shell_transcript_appendf(
            "browser.canvas.vga=fail:reason=empty_canvas id=%s\n", id);
        return 1;
    }
    stride = (size_t)w * 4u;
    if (w > BROWSER_VGA_W) w = BROWSER_VGA_W;
    if (h > BROWSER_VGA_H) h = BROWSER_VGA_H;
    /* Clear the whole frame through the one indexed fill path first, then
     * write each column of canvas bytes through the one column writer. */
    gfx_vga_fill(s, 0, 0, BROWSER_VGA_W, BROWSER_VGA_H, 0);
    for (x = 0; x < w; x++) {
        for (y = 0; y < h; y++) {
            const uint8_t *p = rgba + (size_t)y * stride + (size_t)x * 4u;
            uint32_t rgb = ((uint32_t)p[0] << 16) |
                           ((uint32_t)p[1] << 8) | (uint32_t)p[2];

            col[y] = ansi_cga_nearest(rgb);   /* one DOS/CGA nearest-colour */
        }
        gfx_vga_column(s, x, 0, h, NULL, col, 1);  /* one indexed write path */
    }
    gfx_vga_dirty(s, 0, 0, w, h);
    if (!s_vga_full_subscribed) {
        s_vga_full_surface = s;
        s_vga_full_subscribed = gfx_present_vsync_subscribe(
            browser_vga_full_vsync, (void *)s);
    }
    /* Batch callers need a visible frame without waiting for the next vsync. */
    browser_vga_full_vsync(s);
    shell_transcript_appendf(
        "browser.canvas.vga=ok id=%s canvas=%dx%d frame=%dx%d palette=256 "
        "vsync=%d presents=%u\n", id, w, h, BROWSER_VGA_W, BROWSER_VGA_H,
        s_vga_full_subscribed ? 1 : 0, (unsigned)s_vga_full_presents);
    return 0;
}

/** Drop our subscription when the shared canvas closes or VGA is turned off;
 *  never unsubscribe somebody else's hook (the owner matches cb+ctx exactly). */
static void browser_vga_full_detach(void)
{
    if (!s_vga_full_subscribed) return;
    gfx_present_vsync_unsubscribe(browser_vga_full_vsync,
                                  (void *)s_vga_full_surface);
    s_vga_full_subscribed = false;
    s_vga_full_surface = NULL;
}

/* Request URL -> effective URL aliases. The page cache is keyed by the
 * effective URL, while history keeps the URL the user typed; without this
 * small bounded map a back/forward step would re-fetch a redirect chain. */
#define BROWSER_ALIAS_MAX 4
typedef struct {
    char request[BROWSER_URL_LEN];
    char effective[BROWSER_URL_LEN];
} browser_alias_t;
static browser_alias_t *s_aliases = NULL;

static browser_alias_t *browser_aliases_ensure(void)
{
    if (s_aliases == NULL) {
        s_aliases = p4heap_calloc_any(BROWSER_ALIAS_MAX, sizeof(*s_aliases));
    }
    return s_aliases;
}

static void browser_alias_record(const char *request, const char *effective)
{
    browser_alias_t *table = browser_aliases_ensure();
    int slot = -1;

    if (table == NULL || request == NULL || effective == NULL) return;
    for (int i = 0; i < BROWSER_ALIAS_MAX; i++) {
        if (strcmp(table[i].request, request) == 0) { slot = i; break; }
    }
    if (slot < 0) {
        static int s_alias_rr = 0;
        slot = s_alias_rr++ % BROWSER_ALIAS_MAX;
    }
    snprintf(table[slot].request, BROWSER_URL_LEN, "%s", request);
    snprintf(table[slot].effective, BROWSER_URL_LEN, "%s", effective);
    /* A direct hit needs no alias entry. */
    if (strcmp(table[slot].request, table[slot].effective) == 0) {
        table[slot].request[0] = '\0';
    }
}

static bool browser_alias_lookup(const char *request, char *out, size_t size)
{
    browser_alias_t *table = s_aliases;

    if (table == NULL || request == NULL || out == NULL || size == 0) return false;
    for (int i = 0; i < BROWSER_ALIAS_MAX; i++) {
        if (table[i].request[0] != '\0' && strcmp(table[i].request, request) == 0) {
            snprintf(out, size, "%s", table[i].effective);
            return true;
        }
    }
    return false;
}

/* Image outcomes from the last render, kept as formatted lines so the
 * `webapp images` facade can report them without a second renderer or a second
 * copy of the state vocabulary. Fixed table, no heap: page state is transient. */
#define BROWSER_IMAGE_REPORTS_MAX 12

/* The report lines are bulk transient state: allocate them lazily from PSRAM
 * instead of reserving several KiB of static DIRAM for a path that may never
 * render an image. With no allocation the verb reports no lines. */
static char (*s_image_reports)[320];

static char (*image_reports_ensure(void))[320]
{
    if (s_image_reports == NULL) {
        s_image_reports = p4heap_calloc_any(BROWSER_IMAGE_REPORTS_MAX,
                                           sizeof(*s_image_reports));
    }
    return s_image_reports;
}

static int s_image_report_count = 0;
/* The loader records the pre-fit size immediately before the renderer reports
 * the same image, so no extra field is added to dom_image_t (the browser cache
 * copies exactly width*height bytes). */
static int s_last_native_w = 0;
static int s_last_native_h = 0;

static const char *browser_image_state_name(dom_image_state_t state)
{
    switch (state) {
    case DOM_IMAGE_OK: return "ok";
    case DOM_IMAGE_RESIZED: return "resized";
    case DOM_IMAGE_MISSING: return "missing";
    case DOM_IMAGE_FALLBACK: return "fallback";
    default: return "unknown";
    }
}

static void browser_report_image(void *ctx, const dom_image_report_t *report)
{
    const char *state;
    int native_w;
    int native_h;

    (void)ctx;
    if (report == NULL) return;
    if (image_reports_ensure() == NULL) return;
    if (s_image_report_count >= BROWSER_IMAGE_REPORTS_MAX) {
        s_open_caps |= BROWSER_CAP_IMAGE_COUNT;
        return;
    }
    state = browser_image_state_name(report->state);
    native_w = s_last_native_w > 0 ? s_last_native_w : report->native_w;
    native_h = s_last_native_h > 0 ? s_last_native_h : report->native_h;
    /* Fitting is decided by the ONE renderer; restate it with the loader's
     * native geometry so `resized` is never reported as a plain `ok`. */
    if (report->state == DOM_IMAGE_OK &&
        (native_w > report->fit_w || native_h > report->fit_h)) {
        state = "resized";
    }
    s_images_total++;
    if (strcmp(state, "ok") == 0) s_images_ok++;
    else if (strcmp(state, "resized") == 0) s_images_resized++;
    else if (strcmp(state, "missing") == 0) s_images_missing++;
    else if (strcmp(state, "fallback") == 0) s_images_fallback++;
    snprintf(s_image_reports[s_image_report_count],
             sizeof(s_image_reports[s_image_report_count]),
             "webapp.image kind=%s src=%s state=%s native=%dx%d fit=%dx%d alt=%s",
             report->kind != NULL ? report->kind : "-",
             report->src != NULL ? report->src : "-", state,
             native_w, native_h, report->fit_w, report->fit_h,
             report->alt != NULL ? report->alt : "-");
    s_image_report_count++;
}

int browser_engine_image_report_count(void) { return s_image_report_count; }

const char *browser_engine_image_report_line(int index)
{
    if (s_image_reports == NULL || index < 0 ||
        index >= s_image_report_count) return NULL;
    return s_image_reports[index];
}

static void browser_image_reports_reset(void)
{
    s_image_report_count = 0;
    s_images_total = 0;
    s_images_ok = 0;
    s_images_resized = 0;
    s_images_missing = 0;
    s_images_fallback = 0;
    s_last_native_w = 0;
    s_last_native_h = 0;
    if (s_image_reports != NULL) {
        memset(s_image_reports, 0,
               BROWSER_IMAGE_REPORTS_MAX * sizeof(*s_image_reports));
    }
}

static void browser_page_release(void)
{
    if (s_page_tree != NULL) {
        /* Canvas bitmaps are keyed by DOM node pointers: drop them before the
         * nodes are freed so a later page cannot inherit a stale bitmap. */
        js_canvas_clear_registry();
        dom_free(s_page_tree);
        s_page_tree = NULL;
    }
    if (s_page_rules != NULL) {
        p4heap_free(s_page_rules);
        s_page_rules = NULL;
    }
    css_style_cache_clear();    /* the cached ruleset pointer is now dangling */
    s_page_base[0] = '\0';
}

static void browser_put_cell(void *ctx, int col, int row, const char *utf8,
                             uint8_t fg, uint8_t bg, uint8_t attr)
{
    (void)ctx;
    (void)col;
    (void)row;
    (void)fg;
    (void)bg;
    (void)attr;
    if (s_renderable_cells < INT32_MAX) s_renderable_cells++;
    /* The TUI page is an opaque cell surface: its untagged cells (16) inherit
     * the LVGL label's dark default theme colour (#212121) instead of the DOS
     * default, which made unstyled live pages (Wikipedia without the external
     * Vector CSS) nearly unreadable on the dark panel. Resolve defaults to a
     * concrete DOS foreground/background once, at the browser cell sink. */
    if (fg == 16) fg = 7;
    if (bg == 16) bg = 0;
    tui_page_set_cell(col, row, utf8, fg, bg, attr);
}

static void browser_put_link(void *ctx, int x, int y, int w, int h, const char *url)
{
    (void)ctx;
    tui_link_register(x, y, w, h, url);
}

/* The browser never owns a pixel-to-cell mapper: dom_image_sample_rgb565() is
 * the DOM path's pure equivalent of the one TUI cell sampler, and it shares the
 * same luminance ramp and DOS palette as draw img / emoji packs. */

/** Resolve one image reference against the effective page URL. The one code
 *  path is shared by the loader and by the responsive-candidate prefetch, so
 *  an alias always maps the exact same target string the loader would use. */
static bool browser_resolve_image_target(const char *src, const char *base,
                                         char *target, size_t size)
{
    if (src == NULL || target == NULL || size == 0) return false;
    if (src[0] == '/' && src[1] == '/') {
        /* Protocol-relative reference from an https page: the live Wikipedia
         * markup uses this for upload.wikimedia.org images. */
        return snprintf(target, size, "https:%s", src) < (int)size;
    }
    if (strncmp(src, "http://", 7) == 0 || strncmp(src, "https://", 8) == 0 ||
        strncmp(src, "sd:", 3) == 0 || src[0] == '/') {
        return snprintf(target, size, "%s", src) < (int)size;
    }
    {
        const char *slash = base != NULL ? strrchr(base, '/') : NULL;
        int written;

        if (slash != NULL) {
            written = snprintf(target, size, "%.*s/%s",
                               (int)(slash - base), base, src);
        } else {
            written = snprintf(target, size, "%s/%s",
                               base != NULL ? base : "sd:/", src);
        }
        return written >= 0 && written < (int)size;
    }
}

/* Image loader for the renderer: resolve the src against the page URL, fetch
 * (HTTP) or read (SD), decode through the ONE image path (BMP in gfx, PNG and
 * JPEG in imgdec), and map to DOS cells. Returns false so the renderer falls
 * back to alt text. */
static bool browser_load_image(void *ctx, const char *src, dom_image_t *out)
{
    const char *base = (const char *)ctx;
    /* Keep this frame small: it is live across the TLS fetch, the image
     * decode and newlib's vsnprintf, and the worker stack is a verified
     * 28 KB ceiling (a bigger one starves the C6/SDMMC DMA buffers). */
    char target[P4_CONFIG_BROWSER_URL_BYTES + 8];
    uint8_t *data = NULL;
    size_t len = 0;
    uint8_t *pixels;
    int w;
    int h;

    if (src == NULL || out == NULL || !P4_CONFIG_BROWSER_IMAGES) return false;
    memset(out, 0, sizeof(*out));
    if (!browser_resolve_image_target(src, base, target, sizeof(target))) {
        return false;   /* a truncated URL would fetch the wrong object */
    }
    /* The prefetch pass resolved the responsive candidate for this written
     * source through dom_image_best_src(). Translate it so the renderer's
     * load_image(src) call and the prefetch share ONE cache entry. */
    {
        char effective[P4_CONFIG_BROWSER_URL_BYTES + 8];

        if (browser_image_alias_get(target, effective, sizeof(effective))) {
            snprintf(target, sizeof(target), "%s", effective);
        }
    }
    /* The decoded-cell cache makes a re-render or a back/forward skip BOTH the
     * fetch and the decode; the grid geometry is fixed by the config, so the
     * resolved URL is a complete key. */
    if (browser_image_cache_is_bad(target)) {
        return false;   /* known-undecodable: keep the alt text, no re-fetch */
    }
    {
        dom_image_t cached;

        if (browser_image_cache_get(target, &cached)) {
            *out = cached;
            s_last_native_w = cached.width;
            s_last_native_h = cached.height;
            return true;
        }
    }

    {
        /* Start at P4_CONFIG_BROWSER_IMAGE_MAX_BYTES (the documented base
         * image budget) and ask the probe for the larger image ceiling. When
         * PSRAM headroom is unavailable the probe returns the base cap; a
         * larger image is never admitted without a successful probe. */
        size_t cap = browser_image_fetch_cap(P4_CONFIG_IMAGE_MAX_BYTES);

        if (strncmp(target, "http://", 7) == 0 ||
            strncmp(target, "https://", 8) == 0) {
            networking_http_result_t result;

            memset(&result, 0, sizeof(result));
            if (networking_http_get_bounded(target, cap, &result) != ESP_OK) {
                return false;
            }
            data = result.body;
            len = result.body_size;
            if (len > cap) {
                free(data);
                return false;
            }
        } else {
            /* Same bounded SD read the page loader uses (one storage chunk
             * path); a missing/oversized image fails to alt text. */
            data = (uint8_t *)browser_chunked_read(target, cap, &len);
            if (data == NULL) {
                return false;
            }
        }
    }
    if (data == NULL || len == 0) {
        free(data);
        browser_image_cache_mark_bad(target);
        return false;
    }
    {
        gfx_surface_t surface;
        int native_w = 0;
        int native_h = 0;

        if (!imagefile_probe_mem(data, len, &native_w, &native_h)) {
            free(data);
            browser_image_cache_mark_bad(target);
            return false;
        }
        /* Fit the native size to the TUI image budget. ALL supported images
         * render (no size filter): a page background or a photo is a feature,
         * not noise to be dropped. */
        w = native_w > 0 ? native_w : 1;
        h = native_h > 0 ? native_h : 1;
        if (w > P4_CONFIG_BROWSER_IMAGE_MAX_WIDTH) {
            h = h * P4_CONFIG_BROWSER_IMAGE_MAX_WIDTH / w;
            w = P4_CONFIG_BROWSER_IMAGE_MAX_WIDTH;
        }
        if (h > P4_CONFIG_BROWSER_IMAGE_MAX_HEIGHT) {
            w = w * P4_CONFIG_BROWSER_IMAGE_MAX_HEIGHT / h;
            h = P4_CONFIG_BROWSER_IMAGE_MAX_HEIGHT;
        }
        if (w < 1) w = 1;
        if (h < 1) h = 1;

        pixels = malloc((size_t)w * (size_t)h);
        if (pixels == NULL) {
            free(data);
            return false;
        }
        /* One decoder for every format (BMP via gfx, PNG/JPEG via imgdec). */
        if (!imagefile_decode_mem(data, len, w, h, &surface)) {
            free(pixels);
            free(data);
            browser_image_cache_mark_bad(target);
            return false;
        }
        /* Optional VGA presentation: the SAME decoded RGB565 surface goes to
         * the 256-colour canvas through the one gfx_vga quantiser. The default
         * cell path below is untouched when VGA mode is off. */
        if (s_vga_enabled) {
            browser_vga_blit_surface(&surface);
        }
        /* ONE sampler for the decoded RGB565 surface; no second ramp/palette. */
        if (!dom_image_sample_rgb565(surface.px, surface.w, surface.h,
                                     pixels, w, h)) {
            free(pixels);
            gfx_surface_free(&surface);
            free(data);
            return false;
        }
        s_last_native_w = native_w > 0 ? native_w : w;
        s_last_native_h = native_h > 0 ? native_h : h;
        gfx_surface_free(&surface);
    }
    free(data);
    out->width = w;
    out->height = h;
    out->pixels = pixels;
    browser_image_cache_put(target, out);
    return true;
}

/* Build the command line for a tappable region, resolving a relative href
 * against the current page (the shell would otherwise resolve it against its
 * own working directory). `dom_render` registers "browser <href>" for a link
 * and "browser js <id>" for a JS button. */
static bool browser_link_command(const char *command, char *out, size_t size)
{
    char target[P4_CONFIG_BROWSER_URL_BYTES + 8];
    const char *href;

    if (command == NULL || command[0] == '\0' || out == NULL || size == 0) {
        return false;
    }
    if (strncmp(command, "browser ", 8) != 0) {
        snprintf(out, size, "%s", command);
        return true;
    }
    href = command + 8;
    if (strncmp(href, "js ", 3) == 0) {
        snprintf(out, size, "%s", command);
        return true;
    }
    if (href[0] == '#' || strncasecmp(href, "javascript:", 11) == 0 ||
        strncasecmp(href, "mailto:", 7) == 0) {
        return false;
    }
    if (href[0] == '/' && href[1] == '/') {
        /* Protocol-relative link from an https page: same rule as images. */
        snprintf(target, sizeof(target), "https:%s", href);
    } else if (href[0] == '/' &&
               (strncmp(s_page_base, "https://", 8) == 0 ||
                strncmp(s_page_base, "http://", 7) == 0)) {
        /* Root-relative link ("browser links" emits many of these on
         * Wikipedia). Resolve against the page's scheme+authority; treating it
         * as a local SD path made every in-article link fail to open. */
        const char *sep = strstr(s_page_base, "://");
        const char *host = sep != NULL ? sep + 3 : s_page_base;
        const char *end = strchr(host, '/');

        if (end != NULL) {
            snprintf(target, sizeof(target), "%.*s%s",
                     (int)(end - s_page_base), s_page_base, href);
        } else {
            snprintf(target, sizeof(target), "%s%s", s_page_base, href);
        }
    } else if (strstr(href, "://") != NULL || strncmp(href, "sd:", 3) == 0 ||
               strncasecmp(href, "usb", 3) == 0 || href[0] == '/') {
        snprintf(target, sizeof(target), "%s", href);
    } else {
        const char *base = s_page_base;
        const char *slash = (base[0] != '\0') ? strrchr(base, '/') : NULL;

        if (slash != NULL) {
            snprintf(target, sizeof(target), "%.*s/%s", (int)(slash - base),
                     base, href);
        } else {
            snprintf(target, sizeof(target), "%s/%s",
                     base[0] != '\0' ? base : "sd:/", href);
        }
    }
    if (strchr(target, '"') != NULL) {
        return false;   /* a quote would split the command line */
    }
    snprintf(out, size, "browser \"%s\"", target);
    return true;
}

/** Touch path: runs on the LVGL task, so it only *requests* the command (the
 *  worker owns the fetch and the render). */
static void browser_link_run(const char *command)
{
    char line[P4_CONFIG_BROWSER_URL_BYTES + 32];

    if (browser_link_command(command, line, sizeof(line))) {
        if (s_host_ops.run_command_async != NULL) {
            s_host_ops.run_command_async(line);
        }
    }
}

static void browser_run_scripts(dom_node_t *node)
{
    for (dom_node_t *ch = node != NULL ? node->first_child : NULL;
         ch != NULL; ch = ch->next_sibling) {
        if (ch->type != DOM_NODE_ELEMENT) continue;
        if (strcmp(ch->tag, "script") == 0) {
            const char *code = (ch->first_child != NULL &&
                                ch->first_child->type == DOM_NODE_TEXT)
                                   ? ch->first_child->text : NULL;
            if (code != NULL && code[0] != '\0') {
                size_t len = strlen(code);
                if (len <= s_js_budget) {
                    char result[128];
                    s_js_budget -= len;
                    (void)jsengine_eval(code, result, sizeof(result));
                }
            }
        } else {
            browser_run_scripts(ch);
        }
    }
}

static void browser_run_onload(dom_node_t *node)
{
    for (dom_node_t *ch = node != NULL ? node->first_child : NULL;
         ch != NULL; ch = ch->next_sibling) {
        if (ch->type != DOM_NODE_ELEMENT) continue;
        if (ch->onload[0] != '\0') {
            char result[128];
            (void)jsengine_eval(ch->onload, result, sizeof(result));
        }
        browser_run_onload(ch);
    }
}

/** <canvas>: snapshot the RGBA bitmap the page's scripts drew and map it to
 *  the same packed cell image `<img>` produces, so both go through the one
 *  renderer. A canvas with no context returns false and the renderer shows the
 *  element's fallback content. */
static bool browser_load_canvas(void *ctx, dom_node_t *node, dom_image_t *out)
{
    js_canvas_t *canvas = js_canvas_find_node(node);
    int max_w = P4_CONFIG_BROWSER_IMAGE_MAX_WIDTH;
    int max_h = P4_CONFIG_BROWSER_IMAGE_MAX_HEIGHT;
    uint8_t *rgba;
    int w = 0;
    int h = 0;

    (void)ctx;
    if (canvas == NULL || out == NULL) {
        return false;
    }
    rgba = malloc((size_t)max_w * (size_t)max_h * 4u);
    if (rgba == NULL) {
        return false;
    }
    if (!js_canvas_snapshot_rgba(canvas, max_w, max_h, rgba, &w, &h) ||
        w <= 0 || h <= 0) {
        free(rgba);
        return false;
    }
    {
        uint16_t *rgb565 = malloc((size_t)w * (size_t)h * sizeof(uint16_t));

        if (rgb565 == NULL) {
            free(rgba);
            return false;
        }
        for (int i = 0; i < w * h; i++) {
            const uint8_t *src = rgba + (size_t)i * 4u;

            rgb565[i] = (uint16_t)(((uint16_t)(src[0] >> 3) << 11) |
                                   ((uint16_t)(src[1] >> 2) << 5) |
                                   (uint16_t)(src[2] >> 3));
        }
        /* Canvas snapshots use the SAME one quantiser as <img> and backgrounds. */
        if (s_vga_enabled) {
            browser_vga_blit_pixels(rgb565, w, h);
        }
        out->pixels = malloc((size_t)w * (size_t)h);
        if (out->pixels == NULL ||
            !dom_image_sample_rgb565(rgb565, w, h, out->pixels, w, h)) {
            free(out->pixels);
            out->pixels = NULL;
            free(rgb565);
            free(rgba);
            return false;
        }
        for (int i = 0; i < w * h; i++) {
            if (rgba[(size_t)i * 4u + 3u] < 64) {
                out->pixels[i] = 0;   /* transparent / empty cell */
            }
        }
        free(rgb565);
    }
    out->width = w;
    out->height = h;
    s_last_native_w = w;
    s_last_native_h = h;
    free(rgba);
    return true;
}

/** CSS background fill: a real LVGL rectangle behind the cell label, so the
 *  text (including spaces) is untouched and the colour shows through. */
/* Emoji: the browser is the only layer that may see both the page grid and
 * the emoji core (markdown cannot require emoji: storage already requires
 * markdown). Pack images blit cells; everything else falls back to the retro
 * DOS glyph, so a page never shows tofu. */
static bool browser_put_emoji(void *ctx, int col, int row, const char *seq,
                              size_t len, int *cells_out)
{
    uint32_t cp = 0;
    int cells = 1;
    const gfx_surface_t *img;

    (void)ctx;
    (void)len;
    if (emoji_utf8_decode(seq, &cp) == 0) {
        return false;
    }
    if (emoji_is_modifier(cp)) {
        *cells_out = 0;
        return true;   /* ZWJ / skin tone: consume, draw nothing */
    }
    img = emoji_pack_image(cp, &cells);
    if (img == NULL) {
        return false;
    }
    tui_page_draw_image(col, row, cells, 1, img);
    *cells_out = cells;
    return true;
}

static const char *browser_emoji_fallback(void *ctx, const char *seq,
                                          size_t len, char buf[5])
{
    uint32_t cp = 0;

    (void)ctx;
    (void)len;
    if (emoji_utf8_decode(seq, &cp) == 0) {
        return NULL;
    }
    if (emoji_is_modifier(cp)) {
        buf[0] = '\0';
        return buf;   /* draw nothing */
    }
    if (!emoji_is_codepoint(cp)) {
        return NULL;
    }
    if (emoji_fallback_utf8(cp, buf) == 0) {
        return NULL;
    }
    return buf;
}

static void browser_fill_bg(void *ctx, int col, int row, int w, int h,
                            uint8_t bg, uint8_t alpha)
{
    int rows = tui_get_rows();
    int off = tui_viewport_get_offset();

    (void)ctx;
    if (w <= 0 || h <= 0 || rows <= 0) return;
    /* Page background fills span the whole logical page (body {background}).
     * They are screen chrome, not document rows: keep them covering the live
     * viewport after a scroll instead of creating a 2000-row LVGL object. */
    if (row <= 1 && h >= tui_viewport_get_page_rows()) {
        tui_page_bg_rect(col, 1, w, rows, bg, alpha);
        return;
    }
    /* Box backgrounds are stored in page coordinates; convert to the visible
     * screen rows before handing them to the LVGL rectangle layer. */
    row -= off;
    if (row + h - 1 < 1 || row > rows) return;
    if (row < 1) {
        h += row - 1;
        row = 1;
    }
    if (row + h - 1 > rows) h = rows - row + 1;
    if (h > 0) tui_page_bg_rect(col, row, w, h, bg, alpha);
}

static void browser_page_present(void)
{
    tui_page_render();
    tui_address_bar_render();
    tui_status_bar_set(" links ");
    tui_status_bar_render();
    tui_flush();
    /* The canvas is an additive presentation: flushing it never rewrites a
     * text cell, a link region or the address/status bars. */
    if (s_vga_enabled && s_vga_ready) {
        gfx_surface_t *canvas = browser_vga_canvas();

        if (canvas != NULL) gfx_vga_refresh(canvas);
    }
}

/* Warm the decoded-image cache in a bounded FLAT walk. Wikipedia puts its
 * infobox and figure images 10+ levels deep in tables; fetching them from the
 * recursive renderer either hit the old depth cap (alt text instead of a
 * picture) or ran TLS on the command worker's 28 KB stack. Here the fetch is a
 * loop with a heap stack, so render_image only ever sees cache hits. */
#define BROWSER_PREFETCH_MAX 32
#define BROWSER_PREFETCH_STACK 512

/** Select and warm ONE responsive image reference. dom_image_best_src() is the
 *  pure selector over the parsed DOM (srcset/sizes/<picture>/lazy); this helper
 *  only connects its answer to the one loader/cache. */
static void browser_prefetch_ref(void *ctx, dom_node_t *node)
{
    char written[P4_CONFIG_BROWSER_URL_BYTES + 8];
    char chosen[512];
    char written_target[P4_CONFIG_BROWSER_URL_BYTES + 8];
    char chosen_target[P4_CONFIG_BROWSER_URL_BYTES + 8];
    const dom_node_t *pick = node;
    dom_image_t img;
    const char *source;
    int budget = P4_CONFIG_BROWSER_IMAGE_MAX_WIDTH;

    if (node == NULL) return;
    if (node->parent != NULL && strcmp(node->parent->tag, "picture") == 0) {
        pick = node->parent;   /* let the pure selector see the <source>s */
    }
    if (!dom_image_best_src(pick, budget, chosen, sizeof(chosen)) ||
        chosen[0] == '\0') {
        return;
    }
    source = node->src[0] != '\0' ? node->src : chosen;
    snprintf(written, sizeof(written), "%s", source);
    /* A lazy <img> has no src; resolve data-src into src so the recursive
     * renderer sees the chosen candidate instead of falling straight to alt. */
    if (node->src[0] == '\0') {
        snprintf(node->src, sizeof(node->src), "%s", chosen);
    }
    if (browser_resolve_image_target(written, (const char *)ctx,
                                     written_target, sizeof(written_target)) &&
        browser_resolve_image_target(chosen, (const char *)ctx,
                                     chosen_target, sizeof(chosen_target)) &&
        strcmp(written_target, chosen_target) != 0) {
        (void)browser_image_alias_set(written_target, chosen_target);
    }
    memset(&img, 0, sizeof(img));
    if (browser_load_image(ctx, source, &img)) {
        free(img.pixels);
    }
}

static void browser_prefetch_images(void *ctx, const dom_tree_t *tree)
{
    dom_node_t **stack;
    int top = 0;
    int fetched = 0;

    if (tree == NULL || tree->body == NULL) return;
    stack = p4heap_calloc_any(BROWSER_PREFETCH_STACK, sizeof(*stack));
    if (stack == NULL) return;
    stack[top++] = tree->body;
    while (top > 0 && fetched < BROWSER_PREFETCH_MAX) {
        dom_node_t *node = stack[--top];
        dom_node_t *child;

        if (node == NULL) continue;
        if (node->src[0] != '\0' || node->data_src[0] != '\0' ||
            node->srcset[0] != '\0') {
            if (shell_text_equals_ignore_case(node->tag, "img") ||
                shell_text_equals_ignore_case(node->tag, "picture") ||
                shell_text_equals_ignore_case(node->tag, "source")) {
                browser_prefetch_ref(ctx, node);
                fetched++;
            }
        }
        if (node->bg_src[0] != '\0') {
            dom_image_t img;

            memset(&img, 0, sizeof(img));
            if (browser_load_image(ctx, node->bg_src, &img)) {
                free(img.pixels);
            }
            fetched++;
        }
        for (child = node->first_child;
             child != NULL && top < BROWSER_PREFETCH_STACK;
             child = child->next_sibling) {
            stack[top++] = child;
        }
    }
    if (top > 0 && fetched >= BROWSER_PREFETCH_MAX) {
        s_open_caps |= BROWSER_CAP_IMAGE_COUNT;
    }
    p4heap_free(stack);
}

static void browser_page_render(void)
{
    dom_render_ops_t ops;

    if (s_page_tree == NULL) return;
    if (!tui_is_active() && tui_ready()) {
        (void)tui_init();
    }
    /* A page always owns the full logical page buffer.  s_view_rows is the
     * visible browser-app band (address/status rows excluded); using it here
     * made the page buffer only 23 rows tall on landscape and every scroll
     * rewound to offset 0, so inline images below the first screen were
     * unreachable.  Keep the full buffer and preserve the current scroll
     * offset across repaint. */
    if (tui_viewport_get_page_rows() != P4_CONFIG_TUI_PAGE_ROWS) {
        tui_viewport_init(P4_CONFIG_TUI_PAGE_ROWS);
    }
    s_renderable_cells = 0;   /* count the ONE renderer's emitted cells */
    /* tui_page_clear() resets the viewport offset because the page cells are
     * gone; a scroll-triggered repaint must restore it after the clear or
     * PageDown is a no-op forever. */
    {
        int scroll_offset = tui_viewport_get_offset();

        tui_page_clear();
        tui_viewport_scroll_to(scroll_offset);
    }
    tui_link_clear();
    browser_image_reports_reset();
    tui_address_bar_set(s_page_base);
    memset(&ops, 0, sizeof(ops));
    ops.put_cell = browser_put_cell;
    ops.put_link = browser_put_link;
    ops.load_image = browser_load_image;
    ops.prefetch_images = browser_prefetch_images;
    ops.load_canvas = browser_load_canvas;
    ops.fill_bg = browser_fill_bg;
    ops.put_emoji = browser_put_emoji;
    ops.emoji_fallback = browser_emoji_fallback;
    ops.report_image = browser_report_image;
    ops.load_background = browser_load_image;
    ops.ctx = s_page_base;
    /* One source of truth: the page wraps to the live logical grid, which the
     * TUI reflowed for this panel (80 columns wherever a committed cell fits
     * that width, with the extra height becoming rows on a portrait panel). */
    ops.cols = tui_get_cols();
    ops.rows = tui_viewport_get_page_rows();
    ops.tui = true;
    {
        uint8_t base_fg = 16;
        uint8_t base_bg = 0;

        tui_get_default_color(&base_fg, &base_bg);
        ops.base_bg = (uint8_t)(base_bg & 15);
    }
    ops.base_url = s_page_base;
    dom_render_tree(s_page_tree, &ops);
    browser_page_present();
}

/* ---- Bounded URL resolution and attribute hints ----
 *
 * One DOM parser, one renderer. dom_parse() stores rel/action/method/name and
 * decodes entities through the ONE html_read.c table; the hint collector below
 * walks that parsed DOM instead of scanning raw source a second time.
 */

/** Resolve a relative reference against a page base. Protocol-relative,
 *  root-relative and absolute references follow the same rules as the image
 *  and link resolvers, so the whole page agrees on one base. */
static void browser_resolve_ref(const char *base, const char *ref,
                                char *out, size_t size)
{
    if (out == NULL || size == 0) return;
    out[0] = '\0';
    if (ref == NULL || ref[0] == '\0' || ref[0] == '#' ||
        strncasecmp(ref, "javascript:", 11) == 0 ||
        strncasecmp(ref, "mailto:", 7) == 0) {
        return;
    }
    if (ref[0] == '/' && ref[1] == '/') {
        const char *scheme = (base != NULL && strncmp(base, "http://", 7) == 0)
                                 ? "http:" : "https:";
        (void)snprintf(out, size, "%s%s", scheme, ref);
        return;
    }
    if (strstr(ref, "://") != NULL || strncmp(ref, "sd:", 3) == 0 ||
        strncasecmp(ref, "usb", 3) == 0) {
        (void)snprintf(out, size, "%s", ref);
        return;
    }
    if (ref[0] == '/' && base != NULL &&
        (strncmp(base, "http://", 7) == 0 || strncmp(base, "https://", 8) == 0)) {
        const char *sep = strstr(base, "://");
        const char *host = sep != NULL ? sep + 3 : base;
        const char *end = strchr(host, '/');

        if (end != NULL) {
            (void)snprintf(out, size, "%.*s%s", (int)(end - base), base, ref);
        } else {
            (void)snprintf(out, size, "%s%s", base, ref);
        }
        return;
    }
    if (base != NULL && base[0] != '\0') {
        const char *slash = strrchr(base, '/');

        if (slash != NULL) {
            (void)snprintf(out, size, "%.*s/%s", (int)(slash - base), base, ref);
        } else {
            (void)snprintf(out, size, "%s/%s", base, ref);
        }
    } else {
        (void)snprintf(out, size, "sd:/%s", ref);
    }
}

static bool browser_is_http_url(const char *url)
{
    return url != NULL &&
           (strncmp(url, "http://", 7) == 0 || strncmp(url, "https://", 8) == 0);
}

/** Bounded case-insensitive substring test (no strcasestr dependency). */
static bool browser_contains_ci(const char *hay, const char *needle)
{
    size_t n;

    if (hay == NULL || needle == NULL || needle[0] == '\0') return false;
    n = strlen(needle);
    for (const char *p = hay; *p != '\0'; p++) {
        size_t i = 0;

        while (i < n && p[i] != '\0' &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == n) return true;
    }
    return false;
}

/* The former raw-attribute helpers (browser_attr_value/browser_decode_copy)
 * were deleted in v1.7: dom_parse() now stores rel/action/method/name and
 * decodes entities with the ONE shared html_read.c table. The browser reads
 * the parsed DOM only - no second source scan, no second decoder. */

#define BROWSER_HINT_MAX 4

/** Stylesheet link URLs and form actions/methods gathered from the ONE parsed
 *  DOM (no second raw-source scan). Fixed table allocated in PSRAM by caller. */
struct browser_html_hints_s {
    char css_urls[BROWSER_HINT_MAX][BROWSER_URL_LEN];
    int css_count;
    char form_ids[BROWSER_HINT_MAX][BROWSER_NAME_LEN];
    char form_actions[BROWSER_HINT_MAX][BROWSER_URL_LEN];
    char form_methods[BROWSER_HINT_MAX][8];
    int form_count;
};

/** Bounded walk of the SAME parsed DOM: no raw-source scan, no second parser.
 *  dom_parse() now stores rel/action/method/name, so the browser only reads
 *  what the one parser already decided. */
static void browser_collect_hints(const dom_tree_t *tree, browser_html_hints_t *hints)
{
    dom_node_t *stack[128];
    int top = 0;
    int visited = 0;

    if (tree == NULL || tree->root == NULL || hints == NULL) return;
    stack[top++] = tree->root;
    while (top > 0 && visited < 2048) {
        dom_node_t *node = stack[--top];
        dom_node_t *child;

        if (node == NULL) continue;
        visited++;
        if (node->type == DOM_NODE_ELEMENT) {
            if (strcmp(node->tag, "link") == 0 &&
                hints->css_count < BROWSER_HINT_MAX) {
                if (node->href[0] != '\0' &&
                    (browser_contains_ci(node->rel, "stylesheet") ||
                     browser_contains_ci(node->href, ".css"))) {
                    snprintf(hints->css_urls[hints->css_count],
                             BROWSER_URL_LEN, "%s", node->href);
                    hints->css_count++;
                }
            } else if (strcmp(node->tag, "form") == 0 &&
                       hints->form_count < BROWSER_HINT_MAX && node->id[0] != '\0') {
                snprintf(hints->form_ids[hints->form_count],
                         BROWSER_NAME_LEN, "%s", node->id);
                snprintf(hints->form_actions[hints->form_count],
                         BROWSER_URL_LEN, "%s", node->action);
                snprintf(hints->form_methods[hints->form_count],
                         sizeof(hints->form_methods[0]), "%.*s",
                         (int)sizeof(hints->form_methods[0]) - 1,
                         node->method);
                hints->form_count++;
            }
        }
        for (child = node->first_child;
             child != NULL && top < (int)(sizeof(stack) / sizeof(stack[0]));
             child = child->next_sibling) {
            stack[top++] = child;
        }
    }
}

/** Bounded external asset fetch through the existing HTTP helper. Stylesheets
 *  land in the one ruleset (CSS_MAX_RULES), scripts in the one JS budget; both
 *  report explicit failures instead of silently dropping the resource. */
static void browser_fetch_assets(dom_tree_t *tree, const char *base,
                                 css_ruleset_t *rules, uint8_t *caps,
                                 const browser_html_hints_t *hints)
{
    if (hints != NULL && rules != NULL) {
        for (int i = 0; i < hints->css_count; i++) {
            char url[BROWSER_URL_LEN];
            networking_http_result_t res;

            browser_resolve_ref(base, hints->css_urls[i], url, sizeof(url));
            if (!browser_is_http_url(url)) {
                shell_print_error("browser: stylesheet '%s' has no http(s) URL", url);
                continue;
            }
            memset(&res, 0, sizeof(res));
            if (networking_http_get_bounded(url, 65537, &res) != ESP_OK ||
                res.body_size == 0 || res.body_size >= 65537) {
                shell_print_error("browser: failed to fetch stylesheet %s (HTTP %d)",
                                  url, res.http_status);
                networking_http_result_free(&res);
                continue;
            }
            res.body[res.body_size] = '\0';
            if (rules->count >= CSS_MAX_RULES) {
                *caps |= BROWSER_CAP_CSS_RULE;
                shell_print_error("browser: CSS rule cap (%d) reached before %s",
                                  CSS_MAX_RULES, url);
            } else {
                css_parse_block((const char *)res.body, rules);
                if (rules->count >= CSS_MAX_RULES) {
                    *caps |= BROWSER_CAP_CSS_RULE;
                }
            }
            networking_http_result_free(&res);
        }
    }
    if (!P4_CONFIG_BROWSER_JS || tree == NULL) return;
    {
        dom_node_t *stack[128];
        int top = 0;
        int visited = 0;

        jsengine_set_dom_tree(tree);
        stack[top++] = tree->root;
        while (top > 0 && visited < 2048) {
            dom_node_t *node = stack[--top];
            dom_node_t *child;

            if (node == NULL) continue;
            visited++;
            if (node->type == DOM_NODE_ELEMENT &&
                strcmp(node->tag, "script") == 0 && node->src[0] != '\0') {
                char url[BROWSER_URL_LEN];
                networking_http_result_t res;
                size_t budget = 0;

                browser_resolve_ref(base, node->src, url, sizeof(url));
                if (!browser_is_http_url(url)) {
                    shell_print_error("browser: external script '%s' has no http(s) URL", url);
                    continue;
                }
                memset(&res, 0, sizeof(res));
                if (networking_http_get_bounded(url, P4_CONFIG_BROWSER_JS_MAX_BYTES + 1,
                                                &res) != ESP_OK || res.body_size == 0) {
                    shell_print_error("browser: failed to fetch script %s (HTTP %d)",
                                      url, res.http_status);
                    networking_http_result_free(&res);
                    continue;
                }
                budget = res.body_size;
                if (budget > s_js_budget) {
                    *caps |= BROWSER_CAP_JS_BUDGET;
                    shell_print_error("browser: JS budget (%u bytes) exceeded by %s (%u bytes)",
                                      (unsigned)P4_CONFIG_BROWSER_JS_MAX_BYTES, url,
                                      (unsigned)budget);
                    networking_http_result_free(&res);
                    continue;
                }
                if (res.body_size < P4_CONFIG_BROWSER_JS_MAX_BYTES + 1) {
                    char result[128];

                    res.body[res.body_size] = '\0';
                    s_js_budget -= budget;
                    (void)jsengine_eval((const char *)res.body, result, sizeof(result));
                }
                networking_http_result_free(&res);
            }
            for (child = node->first_child;
                 child != NULL && top < (int)(sizeof(stack) / sizeof(stack[0]));
                 child = child->next_sibling) {
                stack[top++] = child;
            }
        }
        jsengine_set_dom_tree(NULL);
    }
}

static int browser_render_document(const char *src, size_t len,
                                   const char *base_url, bool xml);

/** True when a MIME type is one of the XML flavours the engine parses with
 *  Expat. This reuses the ONE media decision (browser_verdict.h) rather than
 *  introducing a second matcher. */
static bool browser_mime_is_xml(const char *mime)
{
    browser_media_t media = browser_media_decide(mime);

    return media.ok &&
           (browser_token_is(media.mime, "application/xhtml+xml") ||
            browser_token_is(media.mime, "application/xml") ||
            browser_token_is(media.mime, "text/xml"));
}

/** True when a URL/path extension routes to the XML parser. */
static bool browser_url_is_xml(const char *url)
{
    const char *dot;

    if (url == NULL) return false;
    dot = strrchr(url, '.');
    if (dot == NULL) return false;
    return strcasecmp(dot, ".xml") == 0 || strcasecmp(dot, ".xhtml") == 0 ||
           strcasecmp(dot, ".xht") == 0;
}

/** Synthesize an honest XML error page. The server/document bytes are not
 *  rendered (they are not well-formed); a bounded DOS-styled page explains the
 *  failure and carries the specific parser reason. */
static void browser_render_xml_error(const char *base_url,
                                     const dom_xml_result_t *result)
{
    char html[1100];
    char saved[128];
    const char *reason = (result != NULL && result->reason[0] != '\0')
                             ? result->reason : "xml not well-formed";

    /* The recursive HTML render clears s_last_xml_reason; keep the specific
     * XML failure so the open verdict can report it. */
    snprintf(saved, sizeof(saved), "%s", s_last_xml_reason);
    (void)snprintf(html, sizeof(html),
        "<!doctype html><html><head><meta charset=\"utf-8\">"
        "<title>XML error</title></head><body>"
        "<h1>XML document could not be parsed</h1>"
        "<p><b>browser: %s</b></p>"
        "<p>The document was not well-formed and was not repaired. "
        "Reason: %s</p>"
        "<p>Location: %s</p></body></html>",
        BROWSER_REASON_XML_NOT_WELL_FORMED,
        reason,
        base_url != NULL ? base_url : "-");
    s_suppress_cache = true;
    (void)browser_render_document(html, strlen(html), base_url, false);
    s_suppress_cache = false;
    snprintf(s_last_xml_reason, sizeof(s_last_xml_reason), "%s", saved);
}

/** Render an HTML source (forgiving parser chosen by the base URL). */
int browser_engine_render_html(const char *html, const char *base_url)
{
    if (html == NULL) return 1;
    return browser_render_document(html, strlen(html), base_url,
                                   browser_url_is_xml(base_url));
}

/** Render a fetched/loaded source with an explicit media type. This is the ONE
 *  open-path entry: XML flavours and .xml/.xhtml/.xht URLs use the strict
 *  parser, everything else the forgiving HTML parser. */
int browser_engine_render_source(const char *src, size_t len,
                                 const char *base_url, const char *mime)
{
    bool xml = browser_mime_is_xml(mime) || browser_url_is_xml(base_url);

    return browser_render_document(src, len, base_url, xml);
}

/** Render one parsed source document. @p xml selects the strict XML parser;
 *  anything else keeps the forgiving HTML parser. Both build the SAME DOM and
 *  go through the SAME renderer, so there is no second page engine. */
static int browser_render_document(const char *src, size_t len,
                                   const char *base_url, bool xml)
{
    dom_tree_t *tree;
    css_ruleset_t *rules;
    char page_base[BROWSER_URL_LEN];
    browser_html_hints_t *hints = NULL;

    if (src == NULL) {
        return 1;
    }
    browser_cache_init();
    if (s_page_hints != NULL) {
        p4heap_free(s_page_hints);
        s_page_hints = NULL;
    }
    if (P4_CONFIG_BROWSER_JS) s_js_budget = P4_CONFIG_BROWSER_JS_MAX_BYTES;
    s_last_xml_reason[0] = '\0';
    if (xml) {
        dom_xml_result_t result;

        tree = dom_parse_xml(src, len, &result);
        if (tree == NULL) {
            /* Honest failure: never tag-soup repair. Record the specific
             * reason and render a bounded error page instead of a blank. */
            snprintf(s_last_xml_reason, sizeof(s_last_xml_reason), "%s",
                     result.reason[0] != '\0' ? result.reason
                                              : "xml not well-formed");
            browser_render_xml_error(base_url, &result);
            return 3;
        }
    } else {
        tree = dom_parse(src);
    }
    if (tree == NULL) {
        return 1;
    }
    snprintf(page_base, sizeof(page_base), "%s", base_url != NULL ? base_url : "");
    /* <base href> wins over the transport URL as the page base: every link,
     * image, stylesheet and script resolves against it. */
    {
        dom_node_t *base_node = dom_find_first_by_tag(tree, "base");

        if (base_node != NULL && base_node->href[0] != '\0') {
            char resolved[BROWSER_URL_LEN];

            browser_resolve_ref(page_base, base_node->href, resolved, sizeof(resolved));
            if (resolved[0] != '\0') {
                snprintf(page_base, sizeof(page_base), "%s", resolved);
            }
        }
    }
    hints = p4heap_calloc_psram(1, sizeof(*hints));
    if (hints == NULL) hints = p4heap_calloc_any(1, sizeof(*hints));
    if (hints != NULL) browser_collect_hints(tree, hints);
    s_page_hints = hints;   /* kept for the explicit `browser form <id>` verb */

    /* The ruleset is ~28 KB (64 rules x 448 B). It used to be a stack local,
     * which alone forced the command worker to reserve 32 KB of internal RAM
     * and starved C6 hosted bring-up. PSRAM-first keeps the stack small; if
     * every pool refuses, render without styles rather than fail the page. */
    rules = p4heap_calloc_psram(1, sizeof(*rules));
    if (rules == NULL) {
        rules = p4heap_calloc_any(1, sizeof(*rules));
    }
    if (rules != NULL) {
        dom_node_t *child = tree->head ? tree->head->first_child : NULL;

        while (child != NULL) {
            if (strcmp(child->tag, "style") == 0) {
                const char *css_text = dom_get_text(child);

                css_parse_block(css_text, rules);
                if (rules->count >= CSS_MAX_RULES) s_open_caps |= BROWSER_CAP_CSS_RULE;
            }
            child = child->next_sibling;
        }
        browser_fetch_assets(tree, page_base, rules, &s_open_caps, hints);
        css_compute_styles(tree, rules);
    }
    browser_page_release();
    s_page_tree = tree;
    s_page_rules = rules;
    snprintf(s_page_base, sizeof(s_page_base), "%s", page_base);
    if (P4_CONFIG_BROWSER_JS) {
        char result[128];

        jsengine_set_dom_tree(tree);
        browser_run_scripts(tree->root);
        browser_run_onload(tree->root);
        (void)jsengine_eval("if (typeof onload === 'function') onload();",
                            result, sizeof(result));
        (void)jsengine_eval("if (typeof window !== 'undefined' && typeof window.onload === 'function') window.onload();",
                            result, sizeof(result));
        jsengine_set_dom_tree(NULL);
        /* In-page JS may have changed class/id/style. The cache epoch makes
         * this a no-op when nothing style-related was mutated. */
        if (rules != NULL) {
            css_compute_styles(tree, rules);
        }
    }
    browser_page_render();
    /* A zero-cell page is a failure, never a green blank screen. */
    if (s_renderable_cells <= 0) {
        return 2;
    }
    /* Remember the rendered page so back/forward restores it from PSRAM by
     * memcpy instead of re-fetching, re-parsing and re-rendering. The key is
     * the effective URL (after <base> and redirects), not the request URL. */
    if (!s_suppress_cache) {
        browser_page_cache_put(page_base);
    }
    return 0;
}

/* Split optional Basic-auth userinfo out of a URL. `http://user:pass@host/p`
 * yields clean="http://host/p" + user/pass; a URL without userinfo is copied
 * verbatim. Standard URL form, so no extra switch is needed and the existing
 * networking_http_get_ex() auth path is reused. */
static void browser_split_userinfo(const char *url, char *clean, size_t clean_size,
                                   char *user, size_t user_size,
                                   char *pass, size_t pass_size)
{
    const char *scheme;
    const char *authority;
    const char *authority_end;
    const char *at = NULL;
    const char *colon = NULL;
    const char *p;

    user[0] = '\0';
    pass[0] = '\0';
    if (url == NULL) {
        clean[0] = '\0';
        return;
    }
    scheme = strstr(url, "://");
    authority = scheme ? scheme + 3 : url;
    authority_end = authority;
    while (*authority_end != '\0' && *authority_end != '/') {
        authority_end++;
    }
    for (p = authority; p < authority_end; p++) {
        if (*p == '@') {
            at = p;
            break;
        }
    }
    if (at == NULL) {
        snprintf(clean, clean_size, "%s", url);
        return;
    }
    for (p = authority; p < at; p++) {
        if (*p == ':') {
            colon = p;
            break;
        }
    }
    {
        size_t ulen = (size_t)((colon != NULL ? colon : at) - authority);
        if (ulen >= user_size) ulen = user_size - 1;
        memcpy(user, authority, ulen);
        user[ulen] = '\0';
    }
    if (colon != NULL) {
        size_t plen = (size_t)(at - (colon + 1));
        if (plen >= pass_size) plen = pass_size - 1;
        memcpy(pass, colon + 1, plen);
        pass[plen] = '\0';
    }
    if (scheme != NULL) {
        size_t pre = (size_t)(authority - url);
        snprintf(clean, clean_size, "%.*s%s", (int)pre, url, at + 1);
    } else {
        snprintf(clean, clean_size, "%s", at + 1);
    }
}

/* Offline page: render an SD HTML file directly. Useful for local docs and for
 * the deterministic website showcase (no AP or httpd needed). */
static int browser_load_file(const char *path) {
    /* Large pages stream through the ONE storage chunk core (up to the chunk
     * cap); the old whole-file reader stays for the small-config files. */
    char *html = browser_chunked_read(path, STORAGE_CHUNK_MAX_BYTES, NULL);
    if (html == NULL) {
        html = browser_read_text_file(path, P4_CONFIG_HTTP_MAX_BODY_BYTES);
    }
    if (html == NULL) {
        shell_print_error("Failed to read %s (missing, unreadable, or over the %u byte page cap)",
                          path, (unsigned)STORAGE_CHUNK_MAX_BYTES);
        return 1;
    }
    if (html[0] == '\0') {
        free(html);
        shell_print_error("Empty file");
        return 1;
    }
    int render_rc = browser_engine_render_html(html, path);

    free(html);
    if (render_rc == 2) {
        shell_print_error("no renderable content");
        return 2;
    }
    if (render_rc == 3) {
        shell_print_error("XML: %s", s_last_xml_reason);
        return 3;
    }
    if (render_rc != 0) {
        shell_print_error("Failed to parse HTML");
        return 1;
    }
    browser_push_history(path);
    return 0;
}

/* TLS certificate validation needs a sane wall clock: a board that has just
 * booted (or one without an RTC battery) reads 1970 and every HTTPS handshake
 * fails with an opaque "certificate expired/not yet valid" error. The shell's
 * clock task normally starts SNTP after Wi-Fi associates; this bounded wait
 * covers the race where the browser is the first networked command. */
static bool browser_ensure_tls_clock(void)
{
    if (time_is_set()) {
        return true;
    }
    time_start_sntp();
    for (int i = 0; i < 50; i++) {
        if (time_is_set()) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return time_is_set();
}

/* ---- Open verdict plumbing ---- */

static void browser_verdict_sink(void *ctx, const char *line)
{
    (void)ctx;
    shell_transcript_appendf("%s\n", line);
}

static void browser_report_from_render(browser_open_report_t *report)
{
    report->caps = s_open_caps;
    report->renderable = s_renderable_cells;
    report->images = s_images_total;
    report->images_ok = s_images_ok;
    report->images_resized = s_images_resized;
    report->images_missing = s_images_missing;
    report->images_fallback = s_images_fallback;
}

static int browser_open_finish(browser_open_report_t *report, TickType_t start,
                               int rc)
{
    report->ms = (uint32_t)pdTICKS_TO_MS(xTaskGetTickCount() - start);
    if (report->effective_url == NULL) report->effective_url = report->request_url;
    browser_verdict_emit(report, browser_verdict_sink, NULL);
    return rc;
}

static void browser_open_fail(browser_open_report_t *report, const char *reason)
{
    if (reason != NULL && report->reason != NULL) {
        (void)snprintf((char *)report->reason, 128, "%s", reason);
    }
    report->ok = false;
}

static const char *browser_status_text(int status)
{
    switch (status) {
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 408: return "Request Timeout";
    case 410: return "Gone";
    case 414: return "URI Too Long";
    case 429: return "Too Many Requests";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    case 504: return "Gateway Timeout";
    default:  return "Error";
    }
}

/** A bounded, synthesized error page under a clear banner. The server body is
 *  deliberately NOT rendered: untrusted bytes of an unexpected type. */
static void browser_render_http_error(int status, const char *request_url,
                                      const char *reason)
{
    char html[1100];

    (void)snprintf(html, sizeof(html),
        "<!doctype html><html><head><meta charset=\"utf-8\">"
        "<title>HTTP %d</title></head><body>"
        "<h1>HTTP %d %s</h1><p><b>browser: request failed</b></p>"
        "<p>Requested: %s</p><p>Reason: %s</p></body></html>",
        status, status, browser_status_text(status),
        request_url != NULL ? request_url : "-",
        reason != NULL ? reason : "-");
    s_suppress_cache = true;
    (void)browser_engine_render_html(html, request_url);
    s_suppress_cache = false;
}

int browser_engine_open(const char *url) {
    char clean[512];
    char user[64];
    char pass[128];
    char scheme_url[512];
    char reason[128];
    char effective[BROWSER_URL_LEN];
    const char *auth_user = NULL;
    const char *auth_pass = NULL;
    networking_http_result_t result;
    networking_http_header_t headers[3];
    browser_open_report_t report;
    browser_media_t media;
    char *converted = NULL;
    const char *html_text;
    size_t html_len = 0;
    TickType_t start = xTaskGetTickCount();
    int rc = 1;
    int render_rc = 1;

    memset(&report, 0, sizeof(report));
    memset(reason, 0, sizeof(reason));
    report.request_url = url != NULL ? url : "-";
    report.effective_url = url != NULL ? url : "-";
    report.cap = P4_CONFIG_HTTP_MAX_BODY_BYTES;
    report.mime = "-";
    report.charset = "-";
    report.reason = reason;
    s_open_caps = 0;

    if (url == NULL || url[0] == '\0') {
        browser_open_fail(&report, "no url");
        shell_print_error("No URL");
        return browser_open_finish(&report, start, 1);
    }
    if (strlen(url) >= BROWSER_URL_LEN) {
        (void)snprintf(reason, sizeof(reason), "url longer than %d bytes",
                       BROWSER_URL_LEN - 1);
        shell_print_error("URL is longer than %d bytes", BROWSER_URL_LEN - 1);
        return browser_open_finish(&report, start, 1);
    }
    if (url[0] == '/' && url[1] == '/') {
        /* Protocol-relative link from an https page: treat it as https, the
         * same rule the image loader applies. */
        if (snprintf(scheme_url, sizeof(scheme_url), "https:%s", url) >=
            (int)sizeof(scheme_url)) {
            browser_open_fail(&report, "url too long");
            shell_print_error("URL is too long");
            return browser_open_finish(&report, start, 1);
        }
        url = scheme_url;
    }
    report.request_url = url;
    report.effective_url = url;

    /* A cached page restores instantly - no fetch, parse or render. The page
     * cache is keyed by the effective URL; a bounded alias map remembers which
     * effective URL a request URL resolved to. */
    if (!tui_is_active() && tui_ready()) {
        (void)tui_init();
    }
    /* Every open starts at the top of a full logical page. s_view_rows is
     * only the visible browser-app band; using it as the page buffer made
     * PageDown a no-op and hid inline images below the first screen. */
    tui_viewport_init(P4_CONFIG_TUI_PAGE_ROWS);
    {
        char cache_key[BROWSER_URL_LEN];

        if (browser_alias_lookup(url, cache_key, sizeof(cache_key))) {
            (void)snprintf(effective, sizeof(effective), "%s", cache_key);
        } else {
            (void)snprintf(effective, sizeof(effective), "%s", url);
        }
        if (browser_page_cache_get(effective)) {
            browser_page_present();
            report.effective_url = effective;
            report.status = s_last_status;
            report.mime = s_last_mime;
            report.charset = s_last_charset;
            report.ok = true;
            browser_report_from_render(&report);
            return browser_open_finish(&report, start, 0);
        }
    }

    /* Anything that is not http(s) is an SD path: render it locally. */
    if (!browser_is_http_url(url)) {
        int file_rc = browser_load_file(url);

        report.status = 0;
        if (file_rc == 0) {
            report.ok = true;
            (void)snprintf(s_last_mime, sizeof(s_last_mime), "-");
            (void)snprintf(s_last_charset, sizeof(s_last_charset), "-");
        } else if (file_rc == 2) {
            browser_open_fail(&report, "no renderable content");
        } else if (file_rc == 3) {
            browser_open_fail(&report, BROWSER_REASON_XML_NOT_WELL_FORMED);
        } else {
            browser_open_fail(&report, "file read failed");
        }
        browser_report_from_render(&report);
        return browser_open_finish(&report, start, file_rc == 0 ? 0 : 1);
    }
    if (strncmp(url, "https://", 8) == 0 && !browser_ensure_tls_clock()) {
        browser_open_fail(&report, "tls clock unavailable");
        shell_print_error("TLS needs a valid clock; run 'sntp sync' or set 'date' first");
        return browser_open_finish(&report, start, 1);
    }

    memset(&result, 0, sizeof(result));
    browser_split_userinfo(url, clean, sizeof(clean),
                           user, sizeof(user), pass, sizeof(pass));
    if (user[0] != '\0') {
        auth_user = user;
        auth_pass = pass;
    }
    /* One request path: tell the server we want plain HTML, no compressed
     * bytes. A server that compresses anyway is rejected below. */
    headers[0].name = "Accept";
    headers[0].value = "text/html,application/xhtml+xml;q=0.9,*/*;q=0.1";
    headers[1].name = "Accept-Language";
    headers[1].value = "en-US,en;q=0.9";
    headers[2].name = "Accept-Encoding";
    headers[2].value = "identity";

    esp_err_t err = networking_http_get_ex(clean, headers, 3, auth_user, auth_pass,
                                           NULL, &result);
    report.status = result.http_status;
    report.bytes = result.body_size;
    report.redirects = result.redirects;
    if (err != ESP_OK) {
        if (networking_http_is_redirect_limit(err)) {
            browser_open_fail(&report, "redirect limit exceeded");
        } else if (result.content_length > P4_CONFIG_HTTP_MAX_BODY_BYTES) {
            (void)snprintf(reason, sizeof(reason), "page exceeds body cap (%u bytes)",
                           (unsigned)result.content_length);
            report.caps |= BROWSER_CAP_BODY;
        } else if (result.http_status >= 400 && result.http_status < 600) {
            (void)snprintf(reason, sizeof(reason), "http %d", result.http_status);
            browser_render_http_error(result.http_status, url, reason);
        } else {
            const char *name = esp_err_to_name(err);

            /* Explicit TLS/404/charset verdicts instead of one opaque error:
             * a certificate or handshake failure is never reported as a blank
             * success, and the reason is stable enough for a script to match. */
            if (browser_contains_ci(name, "CERT") ||
                browser_contains_ci(name, "TLS") ||
                browser_contains_ci(name, "MBEDTLS") ||
                browser_contains_ci(name, "HANDSHAKE")) {
                (void)snprintf(reason, sizeof(reason), "tls failure (%s)", name);
            } else if (result.http_status == 404) {
                (void)snprintf(reason, sizeof(reason), "http 404 not found");
            } else {
                (void)snprintf(reason, sizeof(reason), "fetch failed (%s)", name);
            }
        }
        shell_print_error("%s", reason);
        browser_report_from_render(&report);
        networking_http_result_free(&result);
        return browser_open_finish(&report, start, 1);
    }
    if (result.http_status >= 400) {
        (void)snprintf(reason, sizeof(reason), "http %d", result.http_status);
        browser_render_http_error(result.http_status, url, reason);
        shell_print_error("%s", reason);
        browser_report_from_render(&report);
        networking_http_result_free(&result);
        return browser_open_finish(&report, start, 1);
    }
    if (result.content_encoding[0] != '\0' &&
        !browser_contains_ci(result.content_encoding, "identity")) {
        (void)snprintf(reason, sizeof(reason), "compressed response (%s)",
                       result.content_encoding);
        shell_print_error("%s", reason);
        browser_report_from_render(&report);
        networking_http_result_free(&result);
        return browser_open_finish(&report, start, 1);
    }
    if (result.body_size == 0) {
        browser_open_fail(&report, "empty response");
        shell_print_error("Empty response");
        networking_http_result_free(&result);
        return browser_open_finish(&report, start, 1);
    }
    if (result.body_size >= P4_CONFIG_HTTP_MAX_BODY_BYTES) {
        /* A body that fills the cap cannot be proven complete; there is no
         * spare byte for a NUL either, so refuse instead of parsing garbage. */
        report.caps |= BROWSER_CAP_BODY;
        (void)snprintf(reason, sizeof(reason), "page fills body cap");
        shell_print_error("%s", reason);
        browser_report_from_render(&report);
        networking_http_result_free(&result);
        return browser_open_finish(&report, start, 1);
    }
    result.body[result.body_size] = '\0';
    /* Scheme downgrade is reported explicitly: an https request that ends on
     * plain http loses transport security and must never look like success. */
    if (strncmp(url, "https://", 8) == 0 &&
        strncmp(result.effective_url, "http://", 7) == 0) {
        browser_open_fail(&report, "scheme downgrade https -> http");
        (void)snprintf(reason, sizeof(reason), "scheme downgrade https -> http");
        shell_print_error("%s", reason);
        browser_report_from_render(&report);
        networking_http_result_free(&result);
        return browser_open_finish(&report, start, 1);
    }
    media = browser_media_decide(result.content_type);
    if (!media.ok) {
        (void)snprintf(reason, sizeof(reason), "%s", media.reason);
        shell_print_error("%s", reason);
        browser_render_http_error(415, url, reason);
        browser_report_from_render(&report);
        networking_http_result_free(&result);
        return browser_open_finish(&report, start, 1);
    }
    report.mime = media.mime;
    report.charset = media.charset;

    if (browser_token_is(media.charset, "utf-8")) {
        html_text = (const char *)result.body;
        html_len = result.body_size;
    } else {
        size_t need = browser_charset_to_utf8(media.charset, result.body,
                                              result.body_size, NULL, 0);

        if (need == 0 || need > P4_CONFIG_HTTP_MAX_BODY_BYTES + 1) {
            browser_open_fail(&report, "charset conversion failed");
            shell_print_error("%s", reason);
            browser_report_from_render(&report);
            networking_http_result_free(&result);
            return browser_open_finish(&report, start, 1);
        }
        converted = p4heap_alloc_psram(need);
        if (converted == NULL) converted = malloc(need);
        if (converted == NULL ||
            browser_charset_to_utf8(media.charset, result.body, result.body_size,
                                    converted, need) != need) {
            free(converted);
            browser_open_fail(&report, "charset conversion failed");
            shell_print_error("%s", reason);
            browser_report_from_render(&report);
            networking_http_result_free(&result);
            return browser_open_finish(&report, start, 1);
        }
        html_text = converted;
        html_len = need - 1;
    }

    (void)snprintf(effective, sizeof(effective), "%s",
                   result.effective_url[0] != '\0' ? result.effective_url : clean);
    report.effective_url = effective;
    render_rc = browser_engine_render_source(html_text, html_len, effective,
                                             media.mime);
    free(converted);
    if (render_rc == 2) {
        browser_open_fail(&report, "no renderable content");
    } else if (render_rc == 3) {
        browser_open_fail(&report, BROWSER_REASON_XML_NOT_WELL_FORMED);
        shell_print_error("XML: %s", s_last_xml_reason);
    } else if (render_rc != 0) {
        browser_open_fail(&report, "parse failed");
        shell_print_error("Failed to parse HTML");
    } else {
        report.ok = true;
        (void)snprintf(s_last_mime, sizeof(s_last_mime), "%s", media.mime);
        (void)snprintf(s_last_charset, sizeof(s_last_charset), "%s", media.charset);
        s_last_status = result.http_status;
        browser_alias_record(url, effective);
    }
    networking_http_result_free(&result);
    browser_report_from_render(&report);
    if (render_rc == 0) {
        /* Keep the userinfo in history so back/forward can re-authenticate the
         * same target (the SD card is already the credential trust boundary:
         * WIFI.KNOWN / NET.INI live there too). The original URL, never the
         * effective one, is what history stores. */
        browser_push_history(url);
        rc = 0;
    }
    return browser_open_finish(&report, start, rc);
}

/* `browser links` / `browser link <n>`: the same link registry the touch
 * overlay uses, exposed to serial scripts (and testable on hardware). */
static int browser_list_links(void)
{
    int count = tui_link_count();

    if (count == 0) {
        shell_print_muted("browser: no links on this page");
        return 0;
    }
    for (int i = 0; i < count; i++) {
        shell_print_muted("%2d  %s", i, tui_link_command_at(i));
    }
    return 0;
}

static int browser_follow_link(int index)
{
    const char *command = tui_link_command_at(index);
    char line[P4_CONFIG_BROWSER_URL_BYTES + 32];

    if (command == NULL) {
        shell_print_error("browser: no link %d (see 'browser links')", index);
        return 1;
    }
    if (!browser_link_command(command, line, sizeof(line))) {
        shell_print_error("browser: link %d has no navigable target", index);
        return 1;
    }
    /* Synchronous: a script asks for the page and reads it on the next line. */
    return (s_host_ops.run_command != NULL && s_host_ops.run_command(line)) ? 0 : 1;
}

/** Batch-facing event dispatch on the already-rendered page. No second DOM
 *  registry and no second JS runtime: the node is looked up in s_page_tree and
 *  dom_dispatch_event() invokes the registered engine hook. */
int browser_engine_dispatch_event(const char *id, const char *event)
{
    dom_node_t *node;

    if (id == NULL || event == NULL || s_page_tree == NULL) return 1;
    node = dom_find_by_id(s_page_tree, id);
    if (node == NULL) return 1;
    jsengine_set_dom_tree(s_page_tree);
    dom_dispatch_event(node, event);
    jsengine_set_dom_tree(NULL);
    browser_page_render();
    return 0;
}

int browser_engine_tick_timers(void)
{
    int fired;

    if (s_page_tree == NULL) return 0;
    jsengine_set_dom_tree(s_page_tree);
    fired = jsengine_timers_run_due(jsengine_now_ms());
    jsengine_set_dom_tree(NULL);
    if (fired > 0) browser_page_render();
    return fired;
}

/** `browser form <id>`: explicit POST through the existing bounded form helper.
 *  Nothing submits on load. Action/method and field names come from the ONE
 *  parsed DOM (dom_parse stores action/method/name); id is the fallback only. */
int browser_engine_submit_form(const char *id)
{
    dom_node_t *form;
    char action[BROWSER_URL_LEN];
    char method[8];
    networking_form_field_t fields[P4_CONFIG_HTTP_FORM_FIELDS_MAX];
    networking_http_result_t result;
    size_t count = 0;
    int rc = 1;

    if (id == NULL || id[0] == '\0' || s_page_tree == NULL) {
        shell_print_error("browser form: no page or form id");
        return 1;
    }
    form = dom_find_by_id(s_page_tree, id);
    if (form == NULL || form->type != DOM_NODE_ELEMENT) {
        shell_print_error("browser form: no form '%s'", id);
        return 1;
    }
    (void)snprintf(action, sizeof(action), "%s", form->action);
    (void)snprintf(method, sizeof(method), "%.*s",
                   (int)sizeof(method) - 1, form->method);
    if (method[0] != '\0' && strcasecmp(method, "post") != 0) {
        shell_print_error("browser form: method '%s' is not supported (POST only)", method);
        return 1;
    }
    if (action[0] == '\0') {
        (void)snprintf(action, sizeof(action), "%s", s_page_base);
    }
    {
        char target[BROWSER_URL_LEN];

        browser_resolve_ref(s_page_base, action, target, sizeof(target));
        if (!browser_is_http_url(target)) {
            shell_print_error("browser form: action '%s' has no http(s) URL", target);
            return 1;
        }
        (void)snprintf(action, sizeof(action), "%s", target);
    }
    /* Bounded walk: one DOM, no second dispatcher. `name=` (now parsed) wins;
     * id is only a fallback for legacy pages; checked controls only when checked. */
    {
        dom_node_t *stack[128];
        int top = 0;
        int visited = 0;

        stack[top++] = form;
        while (top > 0 && visited < 2048 && count < P4_CONFIG_HTTP_FORM_FIELDS_MAX) {
            dom_node_t *node = stack[--top];
            dom_node_t *child;

            if (node == NULL) continue;
            visited++;
            if (node != form && node->type == DOM_NODE_ELEMENT &&
                node->id[0] != '\0' && !node->disabled &&
                (strcmp(node->tag, "input") == 0 ||
                 strcmp(node->tag, "textarea") == 0 ||
                 strcmp(node->tag, "select") == 0 ||
                 strcmp(node->tag, "button") == 0)) {
                if (strcmp(node->input_type, "checkbox") == 0 ||
                    strcmp(node->input_type, "radio") == 0) {
                    if (!node->checked) goto next_children;
                }
                fields[count].name = node->name[0] != '\0' ? node->name : node->id;
                fields[count].value = node->value;
                count++;
            }
next_children:
            for (child = node->first_child;
                 child != NULL && top < (int)(sizeof(stack) / sizeof(stack[0]));
                 child = child->next_sibling) {
                stack[top++] = child;
            }
        }
    }
    memset(&result, 0, sizeof(result));
    if (networking_http_post_form(action, fields, count, &result) != ESP_OK) {
        shell_print_error("browser form: POST %s failed (HTTP %d)",
                          action, result.http_status);
        networking_http_result_free(&result);
        return 1;
    }
    shell_transcript_appendf("browser form: POST %s -> HTTP %d, %u bytes, %u field(s)\n",
                             action, result.http_status,
                             (unsigned)result.body_size, (unsigned)count);
    if (result.body_size > 0) {
        char page_base[BROWSER_URL_LEN];

        (void)snprintf(page_base, sizeof(page_base), "%s",
                       result.effective_url[0] != '\0' ? result.effective_url : action);
        rc = browser_engine_render_html((const char *)result.body, page_base) == 0 ? 0 : 1;
    } else {
        rc = 0;
    }
    networking_http_result_free(&result);
    return rc;
}

/* `browser live <url>` is the explicit opt-in for a real network fetch on a
 * P4_WIFI_LIVE board. Every refusal carries a concrete reason from the ONE
 * transport verdict set; there is no silent offline substitute. */
static int browser_live_load(const char *url)
{
    int rc;

    if (url == NULL || url[0] == '\0') {
        shell_print_usage("Usage: browser live <url>");
        return 2;
    }
    if (!P4_CONFIG_BROWSER_LIVE) {
        /* The named opt-in (documented as P4_WIFI_LIVE) is a real config
         * switch, not an undefined macro that refuses on every board. */
        shell_print_error("browser live: disabled by P4_CONFIG_BROWSER_LIVE");
        shell_transcript_appendf(
            "browser.open.verdict=fail:reason=live_not_enabled "
            "request=%s\n", url);
        return 1;
    }
    if (!networking_wifi_is_connected()) {
        shell_print_error("browser live: Wi-Fi is not connected");
        shell_transcript_appendf(
            "browser.open.verdict=fail:reason=wifi_not_connected request=%s\n",
            url);
        return 1;
    }
    /* A live opt-in always refetches: a page-cache hit would hide a changed
     * remote page and make the verdict meaningless. */
    browser_page_cache_clear();
    rc = browser_engine_open(url);
    if (rc != 0) {
        shell_transcript_appendf(
            "browser.open.verdict=fail:reason=live_fetch_rejected request=%s\n",
            url);
    }
    return rc;
}

/* `browser live stream <url> [cap]` streams a fetched body into the ONE
 * storage chunk cache with an explicit bytes/cap verdict. It reuses the ONE
 * HTTP client; there is no second transfer or filesystem. */
static int browser_live_stream(const char *url, size_t cap)
{
    networking_http_result_t result;
    esp_err_t err;
    size_t written;
    int rc = 1;

    if (url == NULL || url[0] == '\0') {
        shell_print_usage("Usage: browser live stream <url> [cap]");
        return 2;
    }
    if (cap == 0 || cap > STORAGE_CHUNK_MAX_BYTES) cap = STORAGE_CHUNK_MAX_BYTES;
    memset(&result, 0, sizeof(result));
    err = networking_http_get_bounded(url, cap, &result);
    if (err != ESP_OK || result.body == NULL) {
        shell_transcript_appendf(
            "browser.live.stream=fail:reason=fetch_requested err=%s url=%s\n",
            esp_err_to_name(err), url);
        networking_http_result_free(&result);
        return 1;
    }
    written = browser_live_cache_body("sd:/BROWSER.LIVE", result.body,
                                      result.body_size);
    rc = (written == result.body_size) ? 0 : 1;
    shell_transcript_appendf(
        "browser.live.stream=%s url=%s bytes=%u cap=%u\n",
        rc == 0 ? "ok" : "fail:reason=over_cap", url,
        (unsigned)result.body_size, (unsigned)cap);
    networking_http_result_free(&result);
    return rc;
}

/* ---- Raw input + gamepad diagnostic on the ONE event path ----
 * The browser subscribes to the same TUI raw input multiplexer the modal and
 * gamepad transports use. It never polls a second HID stack or opens a second
 * event loop; the callback only increments a bounded counter so a script can
 * prove the ONE path delivered a raw event. */
static volatile uint32_t s_browser_raw_events = 0;
static bool s_browser_raw_subscribed = false;

static void browser_raw_input_cb(const tui_raw_input_event_t *event, void *ctx)
{
    (void)event; (void)ctx;
    if (s_browser_raw_events < 0xFFFFFFFFu) s_browser_raw_events++;
}

void browser_engine_init(void)
{
    tui_set_link_callback(browser_link_run);
    if (!s_browser_raw_subscribed) {
        s_browser_raw_subscribed = tui_raw_input_subscribe(browser_raw_input_cb, NULL);
    }
}

/** Gamepad diagnostic. Reads the ONE HID-decoded slot; a disconnected/fake
 *  device is reported honestly (connected=0) rather than fabricated. */
static int browser_gamepad_diag(unsigned index)
{
    app_gamepad_t gp;
    esp_err_t err;

    memset(&gp, 0, sizeof(gp));
    err = app_gamepad_state(index, &gp);
    if (err != ESP_OK) {
        shell_transcript_appendf(
            "browser.gamepad=fail:reason=bad_index index=%u err=%s\n",
            index, esp_err_to_name(err));
        return 1;
    }
    shell_transcript_appendf(
        "browser.gamepad index=%u connected=%d axis=[%d,%d,%d,%d] "
        "buttons=0x%04x raw_events=%u\n", index, gp.connected ? 1 : 0,
        (int)gp.axis[0], (int)gp.axis[1], (int)gp.axis[2], (int)gp.axis[3],
        (unsigned)gp.buttons, (unsigned)s_browser_raw_events);
    return 0;
}

/* ---- Bounded webapp state snapshots (bigger than a settings INI) ----
 * Small settings stay in app_ini_*; a whole page/viewport snapshot goes into
 * the bounded versioned save slots. The payload carries a CRC-32 computed by
 * the ONE CRC core (storage_crc32_update) and an explicit format version, so a
 * corrupt or stale snapshot is a verdict, never a silent load. */
#define WEBAPP_SNAPSHOT_VERSION 1u
#define WEBAPP_SNAPSHOT_MAGIC   0x50415753u  /* 'PWAS' */
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t len;
    uint32_t crc;
    char url[BROWSER_URL_LEN];
    uint16_t row;
    uint16_t col;
    uint8_t links;
} webapp_snapshot_t;

static int browser_snapshot_save(unsigned slot)
{
    webapp_snapshot_t snap;
    esp_err_t err;

    if (slot >= APP_SAVE_SLOT_COUNT) {
        shell_print_error("snapshot save: slot must be 0..%u",
                          (unsigned)APP_SAVE_SLOT_COUNT - 1u);
        return 2;
    }
    memset(&snap, 0, sizeof(snap));
    snap.magic = WEBAPP_SNAPSHOT_MAGIC;
    snap.version = WEBAPP_SNAPSHOT_VERSION;
    snprintf(snap.url, sizeof(snap.url), "%s", s_page_base);
    snap.row = (uint16_t)tui_viewport_get_offset();
    snap.col = 0;
    snap.links = (uint8_t)((s_page_tree != NULL) ? 1u : 0u);
    snap.len = sizeof(snap);
    snap.crc = storage_crc32_update(0, (const uint8_t *)&snap + sizeof(uint32_t) * 4u,
                                   sizeof(snap) - sizeof(uint32_t) * 4u);
    err = app_save_slot_put(slot, &snap, sizeof(snap), snap.version);
    if (err != ESP_OK) {
        shell_transcript_appendf(
            "webapp.snapshot=fail:reason=save_error slot=%u err=%s\n",
            slot, esp_err_to_name(err));
        return 1;
    }
    shell_transcript_appendf(
        "webapp.snapshot=ok op=save slot=%u version=%u bytes=%u crc=%08x\n",
        slot, (unsigned)snap.version, (unsigned)sizeof(snap), (unsigned)snap.crc);
    return 0;
}

static int browser_snapshot_load(unsigned slot)
{
    webapp_snapshot_t snap;
    size_t n = 0;
    uint32_t version = 0;
    uint32_t crc;
    esp_err_t err;

    if (slot >= APP_SAVE_SLOT_COUNT) {
        shell_print_error("snapshot load: slot must be 0..%u",
                          (unsigned)APP_SAVE_SLOT_COUNT - 1u);
        return 2;
    }
    memset(&snap, 0, sizeof(snap));
    err = app_save_slot_get(slot, &snap, sizeof(snap), &n, &version);
    if (err != ESP_OK) {
        shell_transcript_appendf(
            "webapp.snapshot=fail:reason=load_error slot=%u err=%s\n",
            slot, esp_err_to_name(err));
        return 1;
    }
    if (n != sizeof(snap) || version != WEBAPP_SNAPSHOT_VERSION ||
        snap.magic != WEBAPP_SNAPSHOT_MAGIC || snap.version != version ||
        snap.len != sizeof(snap)) {
        shell_transcript_appendf(
            "webapp.snapshot=fail:reason=stale_or_bad slot=%u version=%u\n",
            slot, (unsigned)version);
        return 1;
    }
    crc = storage_crc32_update(0, (const uint8_t *)&snap + sizeof(uint32_t) * 4u,
                               sizeof(snap) - sizeof(uint32_t) * 4u);
    if (crc != snap.crc) {
        shell_transcript_appendf(
            "webapp.snapshot=fail:reason=crc_mismatch slot=%u version=%u\n",
            slot, (unsigned)version);
        return 1;
    }
    shell_transcript_appendf(
        "webapp.snapshot=ok op=load slot=%u version=%u bytes=%u crc=%08x "
        "url=%s row=%u\n", slot, (unsigned)version, (unsigned)n,
        (unsigned)crc, snap.url, (unsigned)snap.row);
    return 0;
}

/* ========================================================================
 * PUBLIC ENGINE API
 * ========================================================================
 * The command verb and the browser modal app are thin front doors over these
 * functions. Every entry point reuses the ONE page state, renderer and event
 * path above; none adds a parallel surface. */

void browser_engine_set_view_rows(int rows)
{
    if (rows < 1 || rows > P4_CONFIG_TUI_PAGE_ROWS) {
        s_view_rows = P4_CONFIG_TUI_PAGE_ROWS;
    } else {
        s_view_rows = rows;
    }
}

int browser_engine_view_rows(void)
{
    return s_view_rows;
}

const char *browser_engine_current_url(void)
{
    return s_page_base;
}

void browser_engine_repaint(void)
{
    if (s_page_tree != NULL) {
        browser_page_render();
    }
}

bool browser_engine_has_page(void)
{
    return s_page_tree != NULL;
}

int browser_engine_back(void)
{
    const char *url = browser_back();

    if (url != NULL && url[0] != '\0') {
        return browser_engine_open(url);
    }
    shell_print_error("No history");
    return 1;
}

int browser_engine_forward(void)
{
    const char *url = browser_forward();

    if (url != NULL && url[0] != '\0') {
        return browser_engine_open(url);
    }
    shell_print_error("No history");
    return 1;
}

int browser_engine_swipe(const char *dir)
{
    const char *url;

    if (dir == NULL) {
        shell_print_usage("browser swipe <back|forward>");
        return 2;
    }
    if (strcmp(dir, "back") == 0) {
        url = browser_back();
    } else if (strcmp(dir, "forward") == 0) {
        url = browser_forward();
    } else {
        shell_print_usage("browser swipe <back|forward>");
        return 2;
    }
    if (url != NULL && url[0] != '\0') {
        return browser_engine_open(url);
    }
    shell_print_error("No history");
    return 1;
}

int browser_engine_links(void)
{
    return browser_list_links();
}

int browser_engine_link(int index)
{
    return browser_follow_link(index);
}

int browser_engine_js(const char *id)
{
    dom_node_t *node;
    char result[128];

    if (id == NULL || id[0] == '\0') {
        shell_print_usage("browser js <element-id>");
        return 2;
    }
    if (s_page_tree == NULL) {
        shell_print_error("No page loaded");
        return 1;
    }
    node = dom_find_by_id(s_page_tree, id);
    if (node == NULL) {
        shell_print_error("No element '%s'", id);
        return 1;
    }
    if (node->onclick[0] == '\0') {
        shell_print_error("Element '%s' has no click handler", id);
        return 1;
    }
    jsengine_set_dom_tree(s_page_tree);
    (void)jsengine_eval(node->onclick, result, sizeof(result));
    (void)jsengine_eval("if (typeof onload === 'function') onload();",
                        result, sizeof(result));
    jsengine_set_dom_tree(NULL);
    browser_page_render();
    return 0;
}

int browser_engine_bookmark_list(void)
{
    browser_bookmarks_load();
    if (s_bookmark_count == 0) {
        shell_transcript_appendf("No bookmarks\n");
        return 0;
    }
    for (int i = 0; i < s_bookmark_count; i++) {
        shell_transcript_appendf("  %-16s %s\n", s_bookmarks[i].name,
                                 s_bookmarks[i].url);
    }
    return 0;
}

int browser_engine_history_count(void)
{
    browser_history_load();
    return s_history_count;
}

const char *browser_engine_history_at(int index)
{
    if (index < 0 || index >= s_history_count) {
        return NULL;
    }
    return s_history[index];
}

int browser_engine_bookmark_count(void)
{
    browser_bookmarks_load();
    return s_bookmark_count;
}

const char *browser_engine_bookmark_name_at(int index)
{
    if (index < 0 || index >= s_bookmark_count) {
        return NULL;
    }
    return s_bookmarks[index].name;
}

const char *browser_engine_bookmark_url_at(int index)
{
    if (index < 0 || index >= s_bookmark_count) {
        return NULL;
    }
    return s_bookmarks[index].url;
}

int browser_engine_bookmark_add(const char *name, const char *url)
{
    if (name == NULL || url == NULL || strlen(name) >= BROWSER_NAME_LEN ||
        strlen(url) >= BROWSER_URL_LEN) {
        return 1;
    }
    if (browser_bookmark_add(name, url) == 0) {
        shell_print_ok("bookmark: added %s", name);
        return 0;
    }
    shell_print_error("bookmark: table is full");
    return 1;
}

int browser_engine_bookmark_del(const char *name)
{
    if (name == NULL) return 1;
    if (browser_bookmark_del(name) == 0) {
        shell_print_ok("bookmark: removed %s", name);
        return 0;
    }
    shell_print_error("bookmark: not found");
    return 1;
}

int browser_engine_vga_set(bool on)
{
    browser_vga_set(on);
    if (on && !s_vga_ready) {
        shell_print_error(
            "browser vga: no indexed canvas; run 'gfx vga init' first "
            "(one shared gfx surface)");
        return 1;
    }
    if (on) {
        shell_print_ok("browser vga: on (256-colour images; 80x25 text unchanged)");
    } else {
        shell_print_ok("browser vga: off (DOS cell path only)");
    }
    if (s_page_tree != NULL) {
        browser_page_render();
    }
    return 0;
}

int browser_engine_vga_status(void)
{
    shell_transcript_appendf(
        "browser vga: %s ready=%d blits=%u canvas=%dx%d\n",
        s_vga_enabled ? "on" : "off", s_vga_ready ? 1 : 0,
        (unsigned)s_vga_blits, BROWSER_VGA_W, BROWSER_VGA_H);
    return 0;
}

int browser_engine_vga_detach(void)
{
    browser_vga_full_detach();
    return 0;
}

int browser_engine_canvas_vga(const char *id)
{
    return browser_canvas_vga_full(id);
}

int browser_engine_audio_pcm(unsigned rate, const int *samples, int count)
{
    char code[512];
    size_t pos = 0;
    char result[128];
    bool ok;

    if (samples == NULL || count < 0) {
        return 1;
    }
    pos = strutil_appendf(code, sizeof(code), pos, "audio.pcm(%u,[", rate);
    for (int i = 0; i < count && pos + 24 < sizeof(code); i++) {
        pos = strutil_appendf(code, sizeof(code), pos, "%s%d",
                              i > 0 ? "," : "", samples[i]);
    }
    (void)strutil_appendf(code, sizeof(code), pos, "])");
    ok = jsengine_eval(code, result, sizeof(result));
    shell_transcript_appendf("browser.audio.pcm=%s rate=%u samples=%d\n",
                             ok ? "ok" : "fail", rate, count);
    return ok ? 0 : 1;
}

int browser_engine_gamepad(unsigned index)
{
    return browser_gamepad_diag(index);
}

int browser_engine_snapshot_save(unsigned slot)
{
    return browser_snapshot_save(slot);
}

int browser_engine_snapshot_load(unsigned slot)
{
    return browser_snapshot_load(slot);
}

int browser_engine_live(const char *url)
{
    return browser_live_load(url);
}

int browser_engine_live_stream(const char *url, size_t cap)
{
    return browser_live_stream(url, cap);
}

int browser_engine_cache_clear(void)
{
    browser_image_cache_clear();
    browser_page_cache_clear();
    shell_print_ok("browser: caches cleared");
    return 0;
}

int browser_engine_cache_status(void)
{
    shell_transcript_appendf(
        "browser cache: %d image(s) %u bytes; %d page(s) %u bytes\n",
        browser_image_cache_count(), (unsigned)browser_image_cache_bytes(),
        browser_page_cache_count(), (unsigned)browser_page_cache_bytes());
    return 0;
}

int browser_engine_css_dump(void)
{
    shell_transcript_appendf("css: rules=%d tree=%p\n",
                             s_page_rules != NULL ? s_page_rules->count : -1,
                             (void *)s_page_tree);
    if (s_page_rules != NULL) {
        for (int i = 0; i < s_page_rules->count && i < 24; i++) {
            const css_rule_t *r = &s_page_rules->rules[i];

            shell_transcript_appendf(
                "  %s { %s: %s } spec=%d.%d.%d imp=%d order=%d\n",
                r->selector, r->property, r->value,
                css_specificity_id(r), css_specificity_class(r),
                css_specificity_type(r), r->important ? 1 : 0, r->order);
        }
    }
    if (s_page_tree != NULL && s_page_tree->body != NULL) {
        dom_node_t *h1 = dom_find_first_by_tag(s_page_tree, "h1");
        dom_node_t *th = dom_find_first_by_tag(s_page_tree, "th");

        shell_transcript_appendf("body fg=%u bg=%u bg_src='%s'\n",
                                 (unsigned)s_page_tree->body->fg,
                                 (unsigned)s_page_tree->body->bg,
                                 s_page_tree->body->bg_src);
        if (h1 != NULL) {
            shell_transcript_appendf("h1 fg=%u bold=%d\n",
                                     (unsigned)h1->fg, h1->bold);
        }
        if (h1 != NULL && s_page_rules != NULL) {
            const css_rule_t *best = NULL;

            for (int i = 0; i < s_page_rules->count; i++) {
                const css_rule_t *r = &s_page_rules->rules[i];

                if (strcmp(r->property, "color") != 0 ||
                    !css_selector_matches(r->selector, h1)) {
                    continue;
                }
                if (best == NULL || css_rule_compare(r, best) > 0) {
                    best = r;
                }
            }
            if (best != NULL) {
                shell_transcript_appendf(
                    "h1 color winner: %s (spec=%d.%d.%d imp=%d order=%d)\n",
                    best->selector, css_specificity_id(best),
                    css_specificity_class(best), css_specificity_type(best),
                    best->important ? 1 : 0, best->order);
            }
        }
        if (th != NULL) {
            shell_transcript_appendf("th fg=%u bg=%u\n",
                                     (unsigned)th->fg, (unsigned)th->bg);
        }
    }
    return 0;
}

/* ---- Session tabs -----------------------------------------------------
 * A bounded tab table owned by the ONE engine, so the verb (`browser tab`)
 * and the modal app share it. Selecting a tab reopens its URL; the existing
 * page cache makes that a memcpy instead of a refetch. Local bound until
 * P4_CONFIG_BROWSER_TAB_MAX. */
#ifndef P4_CONFIG_BROWSER_TAB_MAX
#define P4_CONFIG_BROWSER_TAB_MAX 8
#endif
#define BROWSER_ENGINE_TAB_MAX P4_CONFIG_BROWSER_TAB_MAX

static char (*s_tabs)[P4_CONFIG_BROWSER_URL_BYTES];
static int s_tab_active;
static int s_tab_count;

static bool browser_tabs_ensure(void)
{
    if (s_tabs == NULL) {
        s_tabs = p4heap_calloc_any(BROWSER_ENGINE_TAB_MAX, BROWSER_URL_LEN);
    }
    return s_tabs != NULL;
}

int browser_engine_tab_new(void)
{
    if (!browser_tabs_ensure()) {
        return -1;
    }
    if (s_tab_count >= BROWSER_ENGINE_TAB_MAX) {
        return -1;
    }
    s_tab_active = s_tab_count;
    s_tabs[s_tab_count][0] = '\0';
    s_tab_count++;
    return s_tab_active;
}

int browser_engine_tab_select(int index)
{
    const char *url;

    if (index < 0 || index >= s_tab_count) {
        return -1;
    }
    s_tab_active = index;
    url = s_tabs[index];
    if (url != NULL && url[0] != '\0') {
        return browser_engine_open(url);
    }
    return 0;
}

int browser_engine_tab_close(int index)
{
    if (index < 0 || index >= s_tab_count) {
        return -1;
    }
    for (int i = index; i < s_tab_count - 1; i++) {
        /* Shift whole fixed-size cells. snprintf() would be undefined here
         * (the compiler cannot prove s_tabs[i] and s_tabs[i+1] do not
         * overlap, and -Werror=restrict makes that fatal). */
        memmove(s_tabs[i], s_tabs[i + 1], BROWSER_URL_LEN);
    }
    s_tab_count--;
    s_tabs[s_tab_count][0] = '\0';
    if (s_tab_active >= s_tab_count) {
        s_tab_active = s_tab_count - 1;
    }
    return s_tab_active;
}

int browser_engine_tab_list(void)
{
    if (!browser_tabs_ensure() || s_tab_count == 0) {
        shell_transcript_appendf("No tabs\n");
        return 0;
    }
    for (int i = 0; i < s_tab_count; i++) {
        shell_transcript_appendf("  %s%d  %s\n", i == s_tab_active ? ">" : " ",
                                 i + 1, s_tabs[i]);
    }
    return 0;
}

int browser_engine_tab_count(void)
{
    return s_tab_count;
}

int browser_engine_tab_active(void)
{
    return s_tab_active;
}

const char *browser_engine_tab_url(int index)
{
    if (index < 0 || index >= s_tab_count) {
        return NULL;
    }
    return s_tabs[index];
}

int browser_engine_tab_set_url(int index, const char *url)
{
    if (index < 0 || index >= s_tab_count || url == NULL) {
        return -1;
    }
    snprintf(s_tabs[index], BROWSER_URL_LEN, "%s", url);
    return 0;
}


