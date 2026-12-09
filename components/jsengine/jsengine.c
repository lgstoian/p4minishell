/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file jsengine.c
 * @brief One QuickJS runtime, the pure/hardware binding tiers and the timer queue.
 *
 * @module jsengine
 * @layer leaf
 * @domain app
 * @provides QuickJS runtime lifecycle, eval, async timer queue, tier init
 * @status stable
 * @test test/main/test_js_canvas.c, tools/host_js_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 */
#include "jsengine.h"
#include "quickjs.h"
#include "js_canvas.h"
#include "p4minishell_config.h"
#if !defined(JSENGINE_HOST_LANE)
#include "shell.h"
#include "batch.h"
#include "storage.h"
#else
/* The host lane supplies only this one path seam in host_js_bridge.c; it does
 * not stage the shell/storage component headers or their VFS dependencies. */
#include <esp_err.h>
esp_err_t shell_fs_resolve_path(const char *input, char *output, size_t output_size);
#endif
#include <string.h>
#include <stdlib.h>
#include "esp_timer.h"
#include "esp_heap_caps.h"

static JSRuntime *s_rt = NULL;
static JSContext *s_ctx = NULL;
static uint32_t s_timeout_ms = 5000;
static int64_t s_start_time = 0;
static volatile bool s_interrupt_flag = false;

struct dom_tree *g_dom_tree = NULL;

void jsengine_set_dom_tree(struct dom_tree *tree)
{
    if (tree != NULL && g_dom_tree != tree) {
        /* Binding a new page: canvas bitmaps and document-level event
         * listeners belong to the previous page's nodes. Unbinding (NULL)
         * after <script> execution must NOT clear them - the renderer still
         * needs the bitmaps the scripts drew. */
        js_canvas_clear_registry();
        js_dom_clear_page_state();
    }
    g_dom_tree = tree;
}

/* The host lane has no PSRAM cap; it still compiles this production file but
 * selects libc allocation at build time. Both lanes share one allocator so the
 * host tier reproduces firmware behaviour exactly.
 *
 * QuickJS only enforces JS_SetMemoryLimit() when the allocator maintains
 * malloc_size/malloc_count (its default allocator does; see js_def_malloc in
 * quickjs.c). This allocator must do the same, otherwise the documented
 * P4_CONFIG_JS_HEAP_MAX_BYTES cap is not enforced and a page script can drive
 * PSRAM to exhaustion instead of throwing a bounded OOM.
 *
 * js_malloc_usable_size() must report bytes the engine may really write.
 * QuickJS treats it as writable slack: string_buffer_realloc() grows a string
 * buffer by that amount and stores into it. ESP-IDF's
 * heap_caps_get_allocated_size() returns the TLSF block size, which is rounded
 * up, so it over-reports by up to ~108 bytes (measured). Writing that slack
 * lands past the requested size and destroys the
 * CONFIG_HEAP_POISONING_COMPREHENSIVE tail canary that sits at the
 * requested-size boundary; the next realloc of the block then aborts with
 * "CORRUPT HEAP: Bad tail" (bugs.md V9 - a live page script with multibyte
 * UTF-8 crashed the parser's string buffer). The requested size is therefore
 * kept in a header and reported back exactly. */
#define JS_P4_MALLOC_OVERHEAD sizeof(void *)
#define JS_P4_SIZE_HDR (2 * sizeof(void *))

#if defined(JSENGINE_HOST_LANE)
#define JS_P4_ALLOC(size) malloc(size)
#define JS_P4_FREE(ptr) free(ptr)
#else
#define JS_P4_ALLOC(size) heap_caps_malloc((size), MALLOC_CAP_SPIRAM)
#define JS_P4_FREE(ptr) heap_caps_free(ptr)
#endif

static size_t js_p4_malloc_usable_size(const void *ptr)
{
    if (ptr == NULL) {
        return 0;
    }
    return *(const size_t *)((const uint8_t *)ptr - JS_P4_SIZE_HDR);
}

static void *js_psram_malloc(JSMallocState *s, size_t size)
{
    uint8_t *raw;

    if (size == 0) {
        size = 1; /* QuickJS treats a zero request as platform-dependent */
    }
    if (s->malloc_size + size > s->malloc_limit) {
        return NULL;
    }
    raw = JS_P4_ALLOC(size + JS_P4_SIZE_HDR);
    if (raw == NULL) {
        return NULL;
    }
    *(size_t *)raw = size;
    s->malloc_count++;
    s->malloc_size += size + JS_P4_MALLOC_OVERHEAD;
    return raw + JS_P4_SIZE_HDR;
}
static void js_psram_free(JSMallocState *s, void *ptr)
{
    if (ptr == NULL) {
        return;
    }
    s->malloc_count--;
    s->malloc_size -= js_p4_malloc_usable_size(ptr) + JS_P4_MALLOC_OVERHEAD;
    JS_P4_FREE((uint8_t *)ptr - JS_P4_SIZE_HDR);
}
static void *js_psram_realloc(JSMallocState *s, void *ptr, size_t size)
{
    size_t old_size;
    uint8_t *old_raw, *new_raw;

    if (ptr == NULL) {
        if (size == 0) {
            return NULL;
        }
        return js_psram_malloc(s, size);
    }
    old_size = js_p4_malloc_usable_size(ptr);
    if (size == 0) {
        s->malloc_count--;
        s->malloc_size -= old_size + JS_P4_MALLOC_OVERHEAD;
        JS_P4_FREE((uint8_t *)ptr - JS_P4_SIZE_HDR);
        return NULL;
    }
    if (s->malloc_size + size - old_size > s->malloc_limit) {
        return NULL;
    }
    /* Allocate/copy/free instead of heap_caps_realloc(): reallocating a SPIRAM
     * block in place has corrupted the heap (bugs.md V9). */
    old_raw = (uint8_t *)ptr - JS_P4_SIZE_HDR;
    new_raw = JS_P4_ALLOC(size + JS_P4_SIZE_HDR);
    if (new_raw == NULL) {
        return NULL;
    }
    memcpy(new_raw + JS_P4_SIZE_HDR, ptr, old_size < size ? old_size : size);
    *(size_t *)new_raw = size;
    JS_P4_FREE(old_raw);
    s->malloc_size += size - old_size;
    return new_raw + JS_P4_SIZE_HDR;
}
static size_t js_psram_malloc_usable_size(const void *ptr)
{
    return js_p4_malloc_usable_size(ptr);
}

bool jsengine_allocator_selfcheck(void)
{
    /* Sizes chosen to straddle the TLSF size classes: a rounded block reports
     * more than was asked for, which is exactly what broke QuickJS. */
    static const size_t sizes[] = {
        1, 7, 8, 9, 16, 32, 100, 255, 256, 400, 500, 520, 521, 600, 1000, 5000
    };
    JSMallocState state;

    for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        size_t want = sizes[i];
        uint8_t *p, *q;
        size_t k;

        memset(&state, 0, sizeof(state));
        state.malloc_limit = (size_t)-1;
        p = js_psram_malloc(&state, want);
        if (p == NULL) {
            return false;
        }
        if (js_psram_malloc_usable_size(p) != want) {
            js_psram_free(&state, p);
            return false;
        }
        /* The engine really does write to every byte it was told about. */
        memset(p, 0xa5, want);
        q = js_psram_realloc(&state, p, want * 2);
        if (q == NULL) {
            return false;
        }
        if (js_psram_malloc_usable_size(q) != want * 2) {
            js_psram_free(&state, q);
            return false;
        }
        for (k = 0; k < want; k++) {
            if (q[k] != 0xa5) {
                js_psram_free(&state, q);
                return false;
            }
        }
        js_psram_free(&state, q);
    }
    return true;
}

static int js_interrupt_handler(JSRuntime *rt, void *opaque)
{
    (void)rt;
    (void)opaque;
    if (s_interrupt_flag) {
        return 1;
    }
    if (s_timeout_ms > 0) {
        int64_t elapsed = (esp_timer_get_time() - s_start_time) / 1000;
        if (elapsed > (int64_t)s_timeout_ms) {
            return 1;
        }
    }
    return 0;
}

static void js_error_to_string(JSContext *ctx, char *result, size_t result_size)
{
    JSValue exc = JS_GetException(ctx);
    const char *str = JS_ToCString(ctx, exc);
    if (str) {
        snprintf(result, result_size, "Error: %s", str);
        JS_FreeCString(ctx, str);
    } else {
        snprintf(result, result_size, "Error: unknown");
    }
    JS_FreeValue(ctx, exc);
}

static bool js_eval_internal(const char *code, const char *filename,
                             char *result, size_t result_size)
{
    s_interrupt_flag = false;
    s_start_time = esp_timer_get_time();

    /* The runtime is created on the main task, but `js` executes on the
     * command worker task. QuickJS's stack-limit check compares against the
     * stack top captured at runtime creation; on a different task that
     * difference is meaningless, which made every eval throw an exception
     * whose string conversion failed ("Error: unknown"). Re-anchor it. */
    JS_UpdateStackTop(s_rt);

    JSValue val = JS_Eval(s_ctx, code, strlen(code), filename, JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(val)) {
        js_error_to_string(s_ctx, result, result_size);
        JS_FreeValue(s_ctx, val);
        return false;
    }

    if (JS_IsUndefined(val) || JS_IsNull(val)) {
        /* `print(...)` returns undefined; a trailing "undefined" line after
         * every script is noise, so an undefined result prints nothing. */
        result[0] = '\0';
    } else {
        const char *str = JS_ToCString(s_ctx, val);
        if (str) {
            snprintf(result, result_size, "%s", str);
            JS_FreeCString(s_ctx, str);
        } else {
            result[0] = '\0';
        }
    }
    JS_FreeValue(s_ctx, val);
    return true;
}

static char *read_file_to_heap(const char *path)
{
    /* Resolve through the shell path rules (cwd, `sd:/`, volume aliases).
     * A raw fopen() on the relative path failed whenever the VFS cwd was not
     * the shell's cwd, even though `dir` could see the file. */
    char resolved[P4_CONFIG_SD_PATH_BYTES];
    FILE *f;

    if (shell_fs_resolve_path(path, resolved, sizeof(resolved)) != ESP_OK) {
        return NULL;
    }
    f = fopen(resolved, "rb");
    if (!f) {
        return NULL;
    }

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (size <= 0 || size > P4_CONFIG_JS_FILE_MAX_BYTES) {
        fclose(f);
        return NULL;
    }

    char *buf = malloc(size + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }

    size_t read = fread(buf, 1, size, f);
    fclose(f);
    buf[read] = '\0';
    return buf;
}

static bool s_hw_registered = false;

JSContext *jsengine_context(void)
{
    return s_ctx;
}

struct dom_tree *jsengine_dom_tree(void)
{
    return g_dom_tree;
}

bool jsengine_init_core(void)
{
    if (s_rt) {
        return true;
    }

    /* Fail fast rather than let QuickJS write past a block it was told was
     * larger than it is (bugs.md V9). */
    if (!jsengine_allocator_selfcheck()) {
        return false;
    }

    JSMallocFunctions mf = {
        .js_malloc = js_psram_malloc,
        .js_free = js_psram_free,
        .js_realloc = js_psram_realloc,
        .js_malloc_usable_size = js_psram_malloc_usable_size,
    };
    s_rt = JS_NewRuntime2(&mf, NULL);
    if (!s_rt) {
        return false;
    }

    JS_SetRuntimeInfo(s_rt, "p4minishell");
    JS_SetMemoryLimit(s_rt, P4_CONFIG_JS_HEAP_MAX_BYTES);
    JS_SetMaxStackSize(s_rt, P4_CONFIG_JS_STACK_MAX_BYTES);
    JS_SetInterruptHandler(s_rt, js_interrupt_handler, NULL);
    JS_SetGCThreshold(s_rt, P4_CONFIG_JS_HEAP_MAX_BYTES / 2);

    s_ctx = JS_NewContext(s_rt);
    if (!s_ctx) {
        JS_FreeRuntime(s_rt);
        s_rt = NULL;
        return false;
    }

    js_bindings_register_core(s_ctx);
    js_dom_bindings_register(s_ctx, g_dom_tree);
    return true;
}

bool jsengine_init(void)
{
    if (s_rt != NULL && s_hw_registered) {
        return true;
    }
    if (!jsengine_init_core()) {
        return false;
    }
    if (!s_hw_registered) {
        js_bindings_register_hw(s_ctx);
        s_hw_registered = true;
    }
    return true;
}

void jsengine_deinit(void)
{
    s_hw_registered = false;
    jsengine_timers_clear();
    /* Document listeners and the canvas registry hold JS values; release them
     * before the context so JS_FreeRuntime sees an empty GC list. */
    js_dom_clear_page_state();
    js_canvas_clear_registry();
    if (s_ctx) {
        JS_FreeContext(s_ctx);
        s_ctx = NULL;
    }
    if (s_rt) {
        JS_FreeRuntime(s_rt);
        s_rt = NULL;
    }
}

bool jsengine_eval(const char *code, char *result, size_t result_size)
{
    if (!s_ctx || !code || !result || result_size == 0) {
        if (result != NULL && result_size > 0) {
            snprintf(result, result_size, "Error: JS engine unavailable");
        }
        return false;
    }
    return js_eval_internal(code, "<eval>", result, result_size);
}

bool jsengine_run_file(const char *path, char *result, size_t result_size)
{
    if (!s_ctx || !path || !result || result_size == 0) {
        if (result != NULL && result_size > 0) {
            snprintf(result, result_size, "Error: JS engine unavailable");
        }
        return false;
    }

    char *code = read_file_to_heap(path);
    if (!code) {
        snprintf(result, result_size, "Error: cannot read file %s", path);
        return false;
    }

    bool ok = js_eval_internal(code, path, result, result_size);
    free(code);
    return ok;
}

bool jsengine_call(const char *path, const char *func,
                   const char *args_json, char *result, size_t result_size)
{
    if (!s_ctx || !path || !func || !result || result_size == 0) {
        if (result != NULL && result_size > 0) {
            snprintf(result, result_size, "Error: JS engine unavailable");
        }
        return false;
    }

    char *code = read_file_to_heap(path);
    if (!code) {
        snprintf(result, result_size, "Error: cannot read file %s", path);
        return false;
    }

    /* The wrapper embeds the whole script, so a fixed 512-byte buffer
     * truncated any real file into a syntax error. Size it from the parts,
     * and escape the path before interpolating it into a JS string literal. */
    size_t esc_cap = strlen(path) * 2 + 1;
    char *esc_path = malloc(esc_cap);
    size_t need;
    char *wrapper;

    if (esc_path == NULL) {
        free(code);
        snprintf(result, result_size, "Error: out of memory");
        return false;
    }
    {
        size_t o = 0;

        for (const char *p = path; *p != '\0' && o + 3 < esc_cap; p++) {
            if (*p == '\\' || *p == '\'') {
                esc_path[o++] = '\\';
            }
            esc_path[o++] = *p;
        }
        esc_path[o] = '\0';
    }
    need = strlen(code) + strlen(esc_path) + strlen(func) * 2 +
           ((args_json != NULL) ? strlen(args_json) : 0) + 256;
    wrapper = malloc(need);
    if (wrapper == NULL) {
        free(esc_path);
        free(code);
        snprintf(result, result_size, "Error: out of memory");
        return false;
    }
    if (args_json && args_json[0]) {
        snprintf(wrapper, need,
                 "(function(){var module={exports:{}};(function(exports,require,module,__filename,__dirname){%s\n})({exports:module.exports},null,module,'%s','');return typeof %s!=='undefined'?%s(%s):null;})()",
                 code, esc_path, func, func, args_json);
    } else {
        snprintf(wrapper, need,
                 "(function(){var module={exports:{}};(function(exports,require,module,__filename,__dirname){%s\n})({exports:module.exports},null,module,'%s','');return typeof %s!=='undefined'?%s():null;})()",
                 code, esc_path, func, func);
    }

    bool ok = js_eval_internal(wrapper, path, result, result_size);
    free(wrapper);
    free(esc_path);
    free(code);
    return ok;
}

void jsengine_set_timeout_ms(uint32_t ms)
{
    s_timeout_ms = ms;
}

void jsengine_set_heap_limit(size_t bytes)
{
    if (s_rt) {
        JS_SetMemoryLimit(s_rt, bytes);
    }
}

/* ---- Async timers: one bounded queue on the one QuickJS context --------- */

#define JS_TIMER_MAX 16
#define JS_MICROTASK_MAX 32

/** Drain Promise reaction jobs on the ONE runtime. Browsers run a microtask
 *  checkpoint after each task; here the task is a due timer callback (or the
 *  explicit `timers.run()` pump), so Promise `.then()` handlers observe timer
 *  and event ordering on the same queue - no second scheduler. */
static void jsengine_run_microtasks(void)
{
    if (s_rt == NULL) return;
    for (int i = 0; i < JS_MICROTASK_MAX; i++) {
        JSContext *ctx = NULL;
        int rc = JS_ExecutePendingJob(s_rt, &ctx);

        if (rc <= 0) {
            if (rc < 0 && ctx != NULL) {
                JS_FreeValue(ctx, JS_GetException(ctx));
            }
            break;
        }
    }
}

typedef struct {
    uint32_t id;
    JSContext *ctx;
    JSValue callback;
    uint32_t delay_ms;
    int64_t due_ms;
    bool repeat;
    bool active;
    char name[32];
    int fired;
} js_timer_t;

static js_timer_t s_timers[JS_TIMER_MAX];
static uint32_t s_next_timer_id = 1;
static int64_t (*s_clock_fn)(void) = NULL;
static uint64_t (*s_clock_us_fn)(void) = NULL;

int64_t jsengine_now_ms(void)
{
    if (s_clock_fn != NULL) return s_clock_fn();
    return (int64_t)(esp_timer_get_time() / 1000);
}

void jsengine_set_clock_fn(int64_t (*now_ms_fn)(void))
{
    s_clock_fn = now_ms_fn;
}

uint64_t jsengine_now_us(void)
{
    if (s_clock_us_fn != NULL) return s_clock_us_fn();
    return esp_timer_get_time();
}

void jsengine_set_clock_us_fn(uint64_t (*now_us_fn)(void))
{
    s_clock_us_fn = now_us_fn;
}

uint32_t jsengine_frame_add(JSContext *ctx, const void *callback)
{
    /* The animation driver reuses the ONE bounded timer queue; a page cannot
     * spawn a second task, runtime or clock by asking for frames. */
    return jsengine_timer_add_named(ctx, callback, 16u, true, "frame");
}

uint32_t jsengine_timer_add(JSContext *ctx, const void *callback_value,
                            uint32_t delay_ms, bool repeat)
{
    return jsengine_timer_add_named(ctx, callback_value, delay_ms, repeat, NULL);
}

uint32_t jsengine_timer_add_named(JSContext *ctx, const void *callback_value,
                                  uint32_t delay_ms, bool repeat,
                                  const char *name)
{
    js_timer_t *slot = NULL;
    JSValueConst callback;

    if (ctx == NULL || callback_value == NULL) return 0;
    callback = *(const JSValue *)callback_value;
    if (!JS_IsFunction(ctx, callback)) return 0;
    for (int i = 0; i < JS_TIMER_MAX; i++) {
        if (!s_timers[i].active) { slot = &s_timers[i]; break; }
    }
    if (slot == NULL) return 0;
    if (delay_ms > 60000) delay_ms = 60000;
    memset(slot, 0, sizeof(*slot));
    slot->id = s_next_timer_id++;
    if (s_next_timer_id == 0) s_next_timer_id = 1;
    slot->ctx = ctx;
    slot->callback = JS_DupValue(ctx, callback);
    slot->delay_ms = delay_ms;
    slot->due_ms = jsengine_now_ms() + delay_ms;
    slot->repeat = repeat;
    slot->active = true;
    snprintf(slot->name, sizeof(slot->name), "%s", name != NULL ? name : "");
    return slot->id;
}

bool jsengine_timer_cancel(uint32_t id)
{
    if (id == 0) return false;
    for (int i = 0; i < JS_TIMER_MAX; i++) {
        if (s_timers[i].active && s_timers[i].id == id) {
            JS_FreeValue(s_timers[i].ctx, s_timers[i].callback);
            /* Keep the name/id for the host observation queue and drop only
             * the callback: a cancelled timer must be visible as fired=0,
             * pending=0 rather than vanishing from the report. */
            s_timers[i].callback = JS_UNDEFINED;
            s_timers[i].active = false;
            return true;
        }
    }
    return false;
}

int jsengine_timers_pending(void)
{
    int count = 0;

    for (int i = 0; i < JS_TIMER_MAX; i++) {
        if (s_timers[i].active) count++;
    }
    return count;
}

int jsengine_timers_snapshot(jsengine_timer_snapshot_t *out, int max)
{
    int count = 0;

    if (out == NULL || max <= 0) return 0;
    for (int i = 0; i < JS_TIMER_MAX && count < max; i++) {
        js_timer_t *slot = &s_timers[i];

        if (!slot->active && slot->fired == 0 && slot->name[0] == '\0') continue;
        out[count].id = slot->id;
        snprintf(out[count].name, sizeof(out[count].name), "%s", slot->name);
        out[count].fired = slot->fired;
        out[count].repeat = slot->repeat;
        out[count].active = slot->active;
        count++;
    }
    return count;
}

void jsengine_timers_clear(void)
{
    for (int i = 0; i < JS_TIMER_MAX; i++) {
        if (s_timers[i].active) {
            JS_FreeValue(s_timers[i].ctx, s_timers[i].callback);
        }
        memset(&s_timers[i], 0, sizeof(s_timers[i]));
    }
}

int jsengine_timers_run_due(int64_t now_ms)
{
    int fired = 0;

    for (int i = 0; i < JS_TIMER_MAX; i++) {
        js_timer_t *slot = &s_timers[i];
        JSContext *ctx;
        JSValue callback;
        JSValue held;
        JSValue this_val;
        JSValue result;
        uint32_t delay_ms;
        uint32_t id;
        bool repeat;

        if (!slot->active || slot->due_ms > now_ms) continue;
        ctx = slot->ctx;
        callback = slot->callback;
        delay_ms = slot->delay_ms;
        id = slot->id;
        repeat = slot->repeat;
        /* Detach before calling: callbacks may schedule or cancel timers.
         * A repeating timer keeps its slot and id so clearInterval(id) keeps
         * working after the first tick. */
        slot->callback = JS_UNDEFINED;
        held = repeat ? JS_DupValue(ctx, callback) : JS_UNDEFINED;
        /* The interrupt handler measures from s_start_time, which the last
         * eval set. Without re-anchoring, any callback firing more than the
         * timeout after that eval is aborted and its error swallowed. */
        s_interrupt_flag = false;
        s_start_time = esp_timer_get_time();
        this_val = JS_GetGlobalObject(ctx);
        result = JS_Call(ctx, callback, this_val, 0, NULL);
        JS_FreeValue(ctx, this_val);
        if (JS_IsException(result)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
        }
        JS_FreeValue(ctx, result);
        JS_FreeValue(ctx, callback);
        slot->fired++;
        fired++;
        if (repeat && slot->active && slot->id == id) {
            /* Re-arm on the ONE queue at the next whole interval. Using
             * now_ms as the anchor avoids a burst catch-up after a long wait. */
            slot->callback = held;
            slot->due_ms = now_ms + (int64_t)delay_ms;
        } else {
            JS_FreeValue(ctx, held);
            /* The callback may have cancelled itself and scheduled a new
             * timer, which can reuse this very slot. Only deactivate when the
             * slot still holds the timer we just ran, or the new one dies. */
            if (slot->id == id) {
                slot->active = false;
            }
        }
        jsengine_run_microtasks();  /* checkpoint after every task */
        if (fired >= JS_TIMER_MAX) break;   /* one bounded batch per pump */
    }
    if (fired == 0) {
        /* A script can queue Promise jobs without scheduling a timer. The
         * pump still has to drain them, or `.then()` never runs. */
        jsengine_run_microtasks();
    }
    return fired;
}

bool jsengine_eval_event(const char *source, const char *event_type,
                         const char *target_id, char *result, size_t result_size)
{
    char code[1400];

    if (source == NULL || result == NULL || result_size == 0) return false;
    {
        char safe_type[48] = { 0 };
        char safe_id[96] = { 0 };

        snprintf(safe_type, sizeof(safe_type), "%s", event_type != NULL ? event_type : "");
        snprintf(safe_id, sizeof(safe_id), "%s", target_id != NULL ? target_id : "");
        for (char *p = safe_type; *p; p++) if (*p == '\'' || *p == '\\') *p = '_';
        for (char *p = safe_id; *p; p++) if (*p == '\'' || *p == '\\') *p = '_';
        /* addEventListener stores the source of a JS function, so an inline
         * handler is an expression that must be CALLED with the event. A bare
         * statement string is executed as before (the legacy DOM path). */
        {
            const char *body = source;
            bool is_function = false;

            while (*body == ' ' || *body == '\t' || *body == '\n' || *body == '\r') body++;
            if (strncmp(body, "function", 8) == 0) is_function = true;
            if (is_function) {
                snprintf(code, sizeof(code),
                         "(function(event){(%s)(event);})({type:'%s',"
                         "target:{id:'%s'},preventDefault:function(){},"
                         "stopPropagation:function(){}});",
                         source, safe_type, safe_id);
            } else {
                snprintf(code, sizeof(code),
                         "(function(event){%s})({type:'%s',target:{id:'%s'},"
                         "preventDefault:function(){},stopPropagation:function(){}});",
                         source, safe_type, safe_id);
            }
        }
    }
    return js_eval_internal(code, "<event>", result, result_size);
}
