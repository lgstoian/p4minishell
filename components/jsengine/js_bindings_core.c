/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file js_bindings_core.c
 * @brief Hardware-free binding tier: async timers and the performance clock.
 *
 * @module jsengine
 * @layer leaf
 * @domain app
 * @provides setTimeout/setInterval/clear*, timers.pending/run, performance.now
 * @status stable
 * @test test/main/test_js_canvas.c, tools/host_js_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 *
 * This translation unit is the pure half of js_bindings.c. It reaches only the
 * one QuickJS runtime and the bounded timer queue in jsengine.c; no shell,
 * storage, display, network or GPIO symbol is referenced. Firmware links it
 * alongside the hardware tier through jsengine_init(); a host gate links it
 * through jsengine_init_core() and exercises the exact same JS surface.
 */

#include "quickjs.h"
#include "jsengine.h"

#include <stdint.h>

static JSValue js_set_timeout(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
    const char *name = NULL;
    int32_t delay = 0;

    (void)this_val;
    if (argc < 2) return JS_NewInt32(ctx, 0);
    if (argc >= 3) {
        name = JS_ToCString(ctx, argv[2]);
    }
    (void)JS_ToInt32(ctx, &delay, argv[1]);
    if (delay < 0) delay = 0;
    {
        uint32_t id = jsengine_timer_add_named(ctx, &argv[0], (uint32_t)delay,
                                                false, name);

        if (name != NULL) JS_FreeCString(ctx, name);
        return JS_NewInt32(ctx, (int32_t)id);
    }
}

static JSValue js_set_interval(JSContext *ctx, JSValueConst this_val,
                               int argc, JSValueConst *argv)
{
    const char *name = NULL;
    int32_t delay = 0;

    (void)this_val;
    if (argc < 2) return JS_NewInt32(ctx, 0);
    if (argc >= 3) {
        name = JS_ToCString(ctx, argv[2]);
    }
    (void)JS_ToInt32(ctx, &delay, argv[1]);
    if (delay < 1) delay = 1;
    {
        uint32_t id = jsengine_timer_add_named(ctx, &argv[0], (uint32_t)delay,
                                                true, name);

        if (name != NULL) JS_FreeCString(ctx, name);
        return JS_NewInt32(ctx, (int32_t)id);
    }
}

static JSValue js_clear_timeout(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    int32_t id = 0;

    (void)this_val;
    if (argc >= 1) (void)JS_ToInt32(ctx, &id, argv[0]);
    return JS_NewBool(ctx, jsengine_timer_cancel((uint32_t)id));
}

static JSValue js_timers_pending(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    (void)ctx; (void)this_val; (void)argc; (void)argv;
    return JS_NewInt32(ctx, jsengine_timers_pending());
}

static JSValue js_timers_run(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv)
{
    int64_t now = jsengine_now_ms();

    (void)this_val;
    if (argc >= 1) {
        double provided = 0.0;

        if (JS_ToFloat64(ctx, &provided, argv[0]) == 0) now = (int64_t)provided;
    }
    return JS_NewInt32(ctx, jsengine_timers_run_due(now));
}

static JSValue js_performance_now(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    (void)this_val; (void)argc; (void)argv;
    /* Microsecond precision on the ONE clock core. The value stays a
     * monotonically increasing count of milliseconds since boot; the fractional
     * part is the microsecond remainder, so existing ms comparisons hold. */
    return JS_NewFloat64(ctx, (double)jsengine_now_us() / 1000.0);
}

static JSValue js_frame(JSContext *ctx, JSValueConst this_val,
                        int argc, JSValueConst *argv)
{
    (void)this_val;
    if (argc < 1) return JS_NewInt32(ctx, 0);
    return JS_NewInt32(ctx, (int32_t)jsengine_frame_add(ctx, &argv[0]));
}

void js_bindings_register_core(JSContext *ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);

    /* Web-style async timers on the SAME runtime. An optional third argument
     * gives the timer a diagnostic name; existing two-argument scripts are
     * unaffected. `timers.run()` is a deterministic pump for host gates. */
    JS_SetPropertyStr(ctx, global, "setTimeout",
                      JS_NewCFunction(ctx, js_set_timeout, "setTimeout", 2));
    JS_SetPropertyStr(ctx, global, "setInterval",
                      JS_NewCFunction(ctx, js_set_interval, "setInterval", 2));
    JS_SetPropertyStr(ctx, global, "clearTimeout",
                      JS_NewCFunction(ctx, js_clear_timeout, "clearTimeout", 1));
    JS_SetPropertyStr(ctx, global, "clearInterval",
                      JS_NewCFunction(ctx, js_clear_timeout, "clearInterval", 1));
    {
        JSValue timers = JS_NewObject(ctx);

        JS_SetPropertyStr(ctx, timers, "pending",
                          JS_NewCFunction(ctx, js_timers_pending, "pending", 0));
        JS_SetPropertyStr(ctx, timers, "run",
                          JS_NewCFunction(ctx, js_timers_run, "run", 0));
        JS_SetPropertyStr(ctx, global, "timers", timers);
    }
    {
        JSValue performance = JS_NewObject(ctx);

        JS_SetPropertyStr(ctx, performance, "now",
                          JS_NewCFunction(ctx, js_performance_now, "now", 0));
        JS_SetPropertyStr(ctx, global, "performance", performance);
    }
    /* A bounded animation driver on the SAME timer queue as setTimeout (a
     * repeating 16 ms callback). frame.cancel(id) uses the existing cancel
     * path; timers.run() semantics are unchanged. */
    {
        JSValue frame = JS_NewCFunction(ctx, js_frame, "frame", 1);

        JS_SetPropertyStr(ctx, frame, "cancel",
                          JS_NewCFunction(ctx, js_clear_timeout, "cancel", 1));
        JS_SetPropertyStr(ctx, global, "frame", frame);
    }
    JS_FreeValue(ctx, global);
}
