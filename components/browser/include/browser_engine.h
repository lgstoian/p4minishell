/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file browser_engine.h
 * @module browser
 * @layer ui
 * @domain ui
 * @provides the browser page/render/navigate engine shared by the verb and app
 * @status stable
 * @test test/main/test_browser_cache.c, tools/host_browser_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 * @brief Browser engine public API.
 *
 * ONE engine owns page state, history, bookmarks, links, forms, images,
 * scripts, snapshots and the open/render/navigate core. The `browser` verb
 * (components/command/browser_commands.c) and the browser modal app
 * (components/browser/browser_app.c) are thin front doors; the batch `webapp`
 * facade delegates to those. There is no second renderer, DOM, JS runtime,
 * palette, sampler, history store or link registry.
 *
 * XML / XHTML: browser_engine_render_source() selects dom_parse_xml() for an
 * XML media type or a .xml/.xhtml/.xht URL. Malformed input is never repaired;
 * it becomes an honest error page and the `xml_not_well_formed` verdict reason.
 */

#ifndef P4MINISHELL_BROWSER_ENGINE_H
#define P4MINISHELL_BROWSER_ENGINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx.h"   /* gfx_surface_t: the ONE shared canvas type */

#ifdef __cplusplus
extern "C" {
#endif

/** Create the engine's locks/caches. Safe to call once from command_init(). */
void browser_engine_init(void);

/* ---- Host seams (installed by the command layer) -----------------------
 *
 * The engine lives BELOW components/command, so it must never call the
 * command dispatcher or the `gfx` verb layer directly. The command layer
 * installs these four entry points once at init; the engine uses them for the
 * link-follow path and to borrow the ONE shared indexed canvas. All fields
 * may be NULL before install, in which case the engine reports the honest
 * "no canvas" / "no shell" verdict instead of inventing one. */

/** Run one command line; returns true when the shell recognised it. */
typedef bool (*browser_host_exec_fn)(char *command);
/** Queue one command line for asynchronous execution. */
typedef void (*browser_host_exec_async_fn)(char *command);

typedef struct {
    browser_host_exec_fn run_command;
    browser_host_exec_async_fn run_command_async;
    bool (*canvas_is_open)(void);
    gfx_surface_t *(*canvas_surface)(void);
} browser_host_ops_t;

/** Install the host seams (called from browser_init() in the command layer). */
void browser_engine_set_host_ops(const browser_host_ops_t *ops);

/* ---- Open / navigate (each returns the command errorlevel) ------------- */

/** Open a URL or SD path, fetch/read it, choose the parser, render it, emit
 *  the 12-line `browser.open.*` verdict and push history. */
int browser_engine_open(const char *url);

/** Render an already-loaded source. XML flavours (and .xml/.xhtml/.xht URLs)
 *  use the strict parser; anything else the forgiving HTML parser. */
int browser_engine_render_source(const char *src, size_t len,
                                 const char *base_url, const char *mime);

/** Render an HTML source (parser chosen by the base URL extension). */
int browser_engine_render_html(const char *html, const char *base_url);

int browser_engine_back(void);
int browser_engine_forward(void);
int browser_engine_swipe(const char *dir);

const char *browser_engine_current_url(void);
bool browser_engine_has_page(void);
void browser_engine_repaint(void);

/** Content rows for the page renderer (the app chrome narrows this band). */
void browser_engine_set_view_rows(int rows);
int browser_engine_view_rows(void);

/* ---- Links / events / forms ------------------------------------------- */

int browser_engine_links(void);
int browser_engine_link(int index);
int browser_engine_js(const char *id);
int browser_engine_dispatch_event(const char *id, const char *event);
int browser_engine_tick_timers(void);
int browser_engine_submit_form(const char *id);

/* ---- Images ------------------------------------------------------------ */

int browser_engine_image_report_count(void);
const char *browser_engine_image_report_line(int index);
/* ---- Presentation / diagnostics --------------------------------------- */

int browser_engine_vga_set(bool on);
int browser_engine_vga_status(void);
int browser_engine_vga_detach(void);
int browser_engine_canvas_vga(const char *id);
int browser_engine_audio_pcm(unsigned rate, const int *samples, int count);
int browser_engine_gamepad(unsigned index);

/* ---- Persisted state --------------------------------------------------- */

int browser_engine_snapshot_save(unsigned slot);
int browser_engine_snapshot_load(unsigned slot);
int browser_engine_bookmark_list(void);
int browser_engine_bookmark_add(const char *name, const char *url);
int browser_engine_bookmark_del(const char *name);
int browser_engine_history_count(void);
const char *browser_engine_history_at(int index);
int browser_engine_bookmark_count(void);
const char *browser_engine_bookmark_name_at(int index);
const char *browser_engine_bookmark_url_at(int index);

/* ---- Live fetch / caches / stylesheet diagnostic ----------------------- */

int browser_engine_live(const char *url);
int browser_engine_live_stream(const char *url, size_t cap);
int browser_engine_cache_clear(void);
int browser_engine_cache_status(void);
int browser_engine_css_dump(void);

/* ---- Session tabs (one table shared by the verb and the modal app) ----- */

int browser_engine_tab_new(void);
int browser_engine_tab_select(int index);
int browser_engine_tab_close(int index);
int browser_engine_tab_list(void);
int browser_engine_tab_count(void);
int browser_engine_tab_active(void);
const char *browser_engine_tab_url(int index);
int browser_engine_tab_set_url(int index, const char *url);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_BROWSER_ENGINE_H */
