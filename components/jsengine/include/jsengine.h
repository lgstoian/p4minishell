/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file jsengine.h
 * @module jsengine
 * @layer leaf
 * @domain app
 * @provides QuickJS engine + shell/TUI/FS/batch bindings
 * @status stable
 * @hard-rule ai-context.md#module-layering-rules
 * @test test/main/test_jsengine.c, test/main/test_js_canvas.c
 * @brief QuickJS engine + shell/TUI/FS/batch bindings.
 */
#ifndef JSENGINE_H
#define JSENGINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct JSContext JSContext;
struct dom_tree;

bool jsengine_init(void);
void jsengine_deinit(void);

/** Hardware-free initialisation tier: one QuickJS runtime with ONLY the pure
 *  bindings (async timers/performance clock via js_bindings_register_core,
 *  DOM/console/Canvas via js_dom_bindings_register, and the injected fetch
 *  hook). A host gate calls this instead of jsengine_init() so no hardware
 *  component is pulled into the image. jsengine_init() calls this tier first
 *  and then the hardware tier, so firmware keeps every binding it had. */
bool jsengine_init_core(void);
/** Allocator contract check (bugs.md V9): QuickJS writes up to
 *  js_malloc_usable_size(), so the reported size must be exactly the
 *  requested size. ESP-IDF's heap_caps_get_allocated_size() reports the
 *  rounded-up TLSF block, which made the parser's string buffer overwrite the
 *  poisoning tail canary and abort into the gdb stub. Returns false when the
 *  contract is broken, so a suite can fail loudly instead of corrupting PSRAM. */
bool jsengine_allocator_selfcheck(void);
/** The one QuickJS context, exposed so host glue can install a fixture-backed
 *  fetch on the SAME runtime. Never NULL after a successful init tier. */
JSContext *jsengine_context(void);
/** The DOM tree bound by jsengine_set_dom_tree(), exposed for host lookups. */
struct dom_tree *jsengine_dom_tree(void);

bool jsengine_eval(const char *code, char *result, size_t result_size);
bool jsengine_run_file(const char *path, char *result, size_t result_size);
bool jsengine_call(const char *path, const char *func,
                   const char *args_json, char *result, size_t result_size);

void jsengine_set_timeout_ms(uint32_t ms);
void jsengine_set_heap_limit(size_t bytes);

/** Bind the DOM the browser is currently rendering (or NULL to clear it).
 *  The document.* bindings read this pointer; the browser sets it around
 *  `<script>` execution so no second DOM registry exists. */
void jsengine_set_dom_tree(struct dom_tree *tree);

/** Pure binding tier: setTimeout/setInterval/clearTimeout/clearInterval,
 *  timers.pending/run and performance.now. No hardware component is touched. */
void js_bindings_register_core(JSContext *ctx);
/** Hardware binding tier: print/html/md/rss, tui, modal, batch, fs, sys, http,
 *  Promise-based fetch, gpio, audio, locale, errors and event. Firmware only. */
void js_bindings_register_hw(JSContext *ctx);
void js_dom_bindings_register(JSContext *ctx, struct dom_tree *tree);
void js_dom_clear_page_state(void);   /* drop document listeners on page load */

/* ---- Async timer queue on the ONE QuickJS runtime ----------------------- */
/** Register a callback (a JS function value) with a delay in milliseconds.
 *  @p repeat makes it an interval. Returns an id > 0, or 0 on failure. */
uint32_t jsengine_timer_add(JSContext *ctx, const void *callback,
                            uint32_t delay_ms, bool repeat);
/** Same as jsengine_timer_add() with an optional diagnostic name (the third
 *  argument of setTimeout/setInterval). Additive: firmware behaviour is
 *  unchanged when the name is omitted. */
uint32_t jsengine_timer_add_named(JSContext *ctx, const void *callback,
                                  uint32_t delay_ms, bool repeat,
                                  const char *name);
bool jsengine_timer_cancel(uint32_t id);
/** Run every callback due at or before @p now_ms. Uses a bounded queue, never
 *  spawns a task or a second runtime; a callback error is swallowed. */
int jsengine_timers_run_due(int64_t now_ms);
int jsengine_timers_pending(void);
/** Read-only observation of the bounded queue for deterministic host gates.
 *  @return the number of slots filled (active or recently fired), up to @p max. */
typedef struct {
    uint32_t id;
    char name[32];
    int fired;
    bool repeat;
    bool active;
} jsengine_timer_snapshot_t;
int jsengine_timers_snapshot(jsengine_timer_snapshot_t *out, int max);
void jsengine_timers_clear(void);
/** Override the monotonic clock (host deterministic gate). NULL restores the
 *  ESP timer. */
void jsengine_set_clock_fn(int64_t (*now_ms_fn)(void));
int64_t jsengine_now_ms(void);
/** Microsecond monotonic clock on the ONE esp_timer core. Firmware installs
 *  app_now_us() as the provider; a host gate installs a deterministic provider.
 *  performance.now() reads this clock, so pages get sub-millisecond precision
 *  without a second timer. NULL provider falls back to the esp_timer core. */
void jsengine_set_clock_us_fn(uint64_t (*now_us_fn)(void));
uint64_t jsengine_now_us(void);
/** Bounded requestAnimationFrame-style driver on the ONE timer queue: a
 *  repeating callback at the display cadence. Returns a cancel id > 0.
 *  frame(cb) / frame.cancel(id) are the matching JS bindings. */
uint32_t jsengine_frame_add(JSContext *ctx, const void *callback);

/** Evaluate a bounded event-handler source with an `event` object in scope.
 *  Used by the DOM dispatch hook; keeps handlers on the same runtime. */
bool jsengine_eval_event(const char *source, const char *event_type,
                         const char *target_id, char *result, size_t result_size);

#endif
