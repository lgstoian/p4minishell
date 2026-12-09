/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file js_canvas_js.c
 * @brief QuickJS Canvas 2D binding (WHATWG HTML Living Standard 4.12.5 subset).
 *
 * The supported surface is deliberately small and documented: colours, alpha,
 * line width, save/restore, the affine transform, rectangles, one-or-more
 * subpaths with fill/stroke, arcs and bitmap text. Pixel access (ImageData,
 * drawImage), bounding-box clipping, line-dash storage and every gradient
 * type run on the ONE rasterizer; radial gradients and patterns reuse the
 * shared linear sampler rather than a second colour/paint path.
 *
 * @module jsengine
 * @layer leaf
 * @domain app
 * @provides CanvasRenderingContext2D bindings over the js_canvas core
 * @status stable
 * @test test/main/test_js_canvas.c
 * @hard-rule ai-context.md#module-layering-rules
 */

#include "js_canvas_js.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "js_canvas.h"

static JSClassID s_canvas_class_id;
static JSClassID s_gradient_class_id;

/** A JS-visible CanvasGradient object. The C gradient is the same type CSS
 *  uses, so there is still one colour/gradient parser and one DOS palette. */
typedef struct {
    js_canvas_gradient_t gradient;
} canvas_gradient_holder_t;

static void canvas_gradient_finalizer(JSRuntime *rt, JSValue val)
{
    canvas_gradient_holder_t *holder;

    (void)rt;
    holder = (canvas_gradient_holder_t *)JS_GetOpaque(val, s_gradient_class_id);
    free(holder);
}

static JSClassDef s_gradient_class = {
    "CanvasGradient",
    .finalizer = canvas_gradient_finalizer,
};

static void canvas_js_finalizer(JSRuntime *rt, JSValue val)
{
    (void)rt;
    (void)val;   /* the DOM registry owns the C canvas */
}

static JSClassDef s_canvas_class = {
    "CanvasRenderingContext2D",
    .finalizer = canvas_js_finalizer,
};

static js_canvas_t *canvas_of(JSContext *ctx, JSValueConst this_val)
{
    (void)ctx;
    return (js_canvas_t *)JS_GetOpaque(this_val, s_canvas_class_id);
}

static double arg_number(JSContext *ctx, int argc, JSValueConst *argv, int index)
{
    double value = 0.0;

    if (index < argc) {
        (void)JS_ToFloat64(ctx, &value, argv[index]);
    }
    return value;
}

static void canvas_format_color(char *buf, size_t size, js_canvas_rgba_t color)
{
    if (color.a == 255) {
        snprintf(buf, size, "#%02x%02x%02x", color.r, color.g, color.b);
    } else {
        snprintf(buf, size, "rgba(%u, %u, %u, %.3f)", color.r, color.g, color.b,
                 (double)color.a / 255.0);
    }
}

static JSValue canvas_get_fill_style(JSContext *ctx, JSValueConst this_val)
{
    char buf[40];

    canvas_format_color(buf, sizeof(buf), js_canvas_get_fill(canvas_of(ctx, this_val)));
    return JS_NewString(ctx, buf);
}

static JSValue canvas_set_fill_style(JSContext *ctx, JSValueConst this_val,
                                     JSValueConst val)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    const char *text;
    js_canvas_rgba_t color;

    if (canvas == NULL) {
        return JS_UNDEFINED;
    }
    if (JS_IsObject(val)) {
        canvas_gradient_holder_t *holder =
            (canvas_gradient_holder_t *)JS_GetOpaque(val, s_gradient_class_id);

        if (holder != NULL) {
            js_canvas_set_gradient(canvas, &holder->gradient);
            return JS_UNDEFINED;
        }
    }
    text = JS_ToCString(ctx, val);
    if (text != NULL) {
        js_canvas_gradient_t gradient;

        if (js_canvas_gradient_parse(text, &gradient)) {
            js_canvas_set_gradient(canvas, &gradient);
        } else if (js_canvas_parse_color(text, &color)) {
            js_canvas_clear_gradient(canvas);
            js_canvas_set_fill(canvas, color);
        }
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

static JSValue canvas_get_stroke_style(JSContext *ctx, JSValueConst this_val)
{
    char buf[40];

    canvas_format_color(buf, sizeof(buf), js_canvas_get_stroke(canvas_of(ctx, this_val)));
    return JS_NewString(ctx, buf);
}

static JSValue canvas_set_stroke_style(JSContext *ctx, JSValueConst this_val,
                                       JSValueConst val)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    const char *text;
    js_canvas_rgba_t color;

    if (canvas == NULL) {
        return JS_UNDEFINED;
    }
    text = JS_ToCString(ctx, val);
    if (text != NULL) {
        if (js_canvas_parse_color(text, &color)) {
            js_canvas_set_stroke(canvas, color);
        }
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

static JSValue canvas_get_global_alpha(JSContext *ctx, JSValueConst this_val)
{
    return JS_NewFloat64(ctx, (double)js_canvas_get_global_alpha(canvas_of(ctx, this_val)) / 255.0);
}

static JSValue canvas_set_global_alpha(JSContext *ctx, JSValueConst this_val,
                                       JSValueConst val)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    double alpha = 1.0;

    if (canvas == NULL) {
        return JS_UNDEFINED;
    }
    (void)JS_ToFloat64(ctx, &alpha, val);
    if (alpha < 0.0) alpha = 0.0;
    if (alpha > 1.0) alpha = 1.0;
    js_canvas_set_global_alpha(canvas, (uint8_t)(alpha * 255.0 + 0.5));
    return JS_UNDEFINED;
}

static JSValue canvas_get_line_width(JSContext *ctx, JSValueConst this_val)
{
    return JS_NewFloat64(ctx, (double)js_canvas_get_line_width(canvas_of(ctx, this_val)));
}

static JSValue canvas_set_line_width(JSContext *ctx, JSValueConst this_val,
                                     JSValueConst val)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);

    if (canvas != NULL) {
        js_canvas_set_line_width(canvas, (float)arg_number(ctx, 1, &val, 0));
    }
    return JS_UNDEFINED;
}

static JSValue canvas_get_font(JSContext *ctx, JSValueConst this_val)
{
    char buf[40];

    snprintf(buf, sizeof(buf), "%dpx sans-serif",
             js_canvas_get_font_scale(canvas_of(ctx, this_val)) * 8);
    return JS_NewString(ctx, buf);
}

static JSValue canvas_set_font(JSContext *ctx, JSValueConst this_val,
                               JSValueConst val)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    const char *text;
    int px = 10;

    if (canvas == NULL) {
        return JS_UNDEFINED;
    }
    text = JS_ToCString(ctx, val);
    if (text != NULL) {
        char *end = NULL;
        long value = strtol(text, &end, 10);

        if (end != text) {
            px = (int)value;
        }
        JS_FreeCString(ctx, text);
    }
    /* The bitmap face is 8 px; pick the integer scale nearest the requested
     * size (10 px -> 1, 16 px -> 2, ...). */
    {
        int scale = (px + 4) / 8;

        if (scale < 1) scale = 1;
        js_canvas_set_font_scale(canvas, scale);
    }
    return JS_UNDEFINED;
}

static JSValue canvas_get_text_align(JSContext *ctx, JSValueConst this_val)
{
    static const char *const names[] = { "left", "center", "right" };
    int align = js_canvas_get_text_align(canvas_of(ctx, this_val));

    if (align < 0 || align > 2) align = 0;
    return JS_NewString(ctx, names[align]);
}

static JSValue canvas_set_text_align(JSContext *ctx, JSValueConst this_val,
                                     JSValueConst val)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    const char *text;
    int align = 0;

    if (canvas == NULL) {
        return JS_UNDEFINED;
    }
    text = JS_ToCString(ctx, val);
    if (text != NULL) {
        if (strcmp(text, "center") == 0) align = 1;
        else if (strcmp(text, "right") == 0 || strcmp(text, "end") == 0) align = 2;
        js_canvas_set_text_align(canvas, align);
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

static JSValue canvas_get_text_baseline(JSContext *ctx, JSValueConst this_val)
{
    static const char *const names[] = { "alphabetic", "top", "middle", "bottom" };
    int baseline = js_canvas_get_text_baseline(canvas_of(ctx, this_val));

    if (baseline < 0 || baseline > 3) baseline = 0;
    return JS_NewString(ctx, names[baseline]);
}

static JSValue canvas_set_text_baseline(JSContext *ctx, JSValueConst this_val,
                                        JSValueConst val)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    const char *text;
    int baseline = 0;

    if (canvas == NULL) {
        return JS_UNDEFINED;
    }
    text = JS_ToCString(ctx, val);
    if (text != NULL) {
        if (strcmp(text, "top") == 0 || strcmp(text, "hanging") == 0) baseline = 1;
        else if (strcmp(text, "middle") == 0) baseline = 2;
        else if (strcmp(text, "bottom") == 0 || strcmp(text, "ideographic") == 0) baseline = 3;
        js_canvas_set_text_baseline(canvas, baseline);
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

static JSValue canvas_save(JSContext *ctx, JSValueConst this_val, int argc,
                           JSValueConst *argv)
{
    (void)ctx; (void)argc; (void)argv;
    js_canvas_save(canvas_of(ctx, this_val));
    return JS_UNDEFINED;
}

static JSValue canvas_restore(JSContext *ctx, JSValueConst this_val, int argc,
                              JSValueConst *argv)
{
    (void)ctx; (void)argc; (void)argv;
    js_canvas_restore(canvas_of(ctx, this_val));
    return JS_UNDEFINED;
}

static JSValue canvas_translate(JSContext *ctx, JSValueConst this_val, int argc,
                                JSValueConst *argv)
{
    js_canvas_translate(canvas_of(ctx, this_val),
                        (float)arg_number(ctx, argc, argv, 0),
                        (float)arg_number(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue canvas_scale(JSContext *ctx, JSValueConst this_val, int argc,
                            JSValueConst *argv)
{
    js_canvas_scale(canvas_of(ctx, this_val),
                    (float)arg_number(ctx, argc, argv, 0),
                    (float)arg_number(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue canvas_rotate(JSContext *ctx, JSValueConst this_val, int argc,
                             JSValueConst *argv)
{
    js_canvas_rotate(canvas_of(ctx, this_val),
                     (float)arg_number(ctx, argc, argv, 0));
    return JS_UNDEFINED;
}

static JSValue canvas_set_transform(JSContext *ctx, JSValueConst this_val,
                                    int argc, JSValueConst *argv)
{
    js_canvas_set_transform(canvas_of(ctx, this_val),
                            (float)arg_number(ctx, argc, argv, 0),
                            (float)arg_number(ctx, argc, argv, 1),
                            (float)arg_number(ctx, argc, argv, 2),
                            (float)arg_number(ctx, argc, argv, 3),
                            (float)arg_number(ctx, argc, argv, 4),
                            (float)arg_number(ctx, argc, argv, 5));
    return JS_UNDEFINED;
}

static JSValue canvas_reset_transform(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    js_canvas_reset_transform(canvas_of(ctx, this_val));
    return JS_UNDEFINED;
}

static JSValue canvas_fill_rect(JSContext *ctx, JSValueConst this_val, int argc,
                                JSValueConst *argv)
{
    js_canvas_fill_rect(canvas_of(ctx, this_val),
                        (float)arg_number(ctx, argc, argv, 0),
                        (float)arg_number(ctx, argc, argv, 1),
                        (float)arg_number(ctx, argc, argv, 2),
                        (float)arg_number(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue canvas_clear_rect(JSContext *ctx, JSValueConst this_val, int argc,
                                 JSValueConst *argv)
{
    js_canvas_clear_rect(canvas_of(ctx, this_val),
                         (float)arg_number(ctx, argc, argv, 0),
                         (float)arg_number(ctx, argc, argv, 1),
                         (float)arg_number(ctx, argc, argv, 2),
                         (float)arg_number(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue canvas_stroke_rect(JSContext *ctx, JSValueConst this_val, int argc,
                                  JSValueConst *argv)
{
    js_canvas_stroke_rect(canvas_of(ctx, this_val),
                          (float)arg_number(ctx, argc, argv, 0),
                          (float)arg_number(ctx, argc, argv, 1),
                          (float)arg_number(ctx, argc, argv, 2),
                          (float)arg_number(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue canvas_begin_path(JSContext *ctx, JSValueConst this_val, int argc,
                                 JSValueConst *argv)
{
    (void)argc; (void)argv;
    js_canvas_begin_path(canvas_of(ctx, this_val));
    return JS_UNDEFINED;
}

static JSValue canvas_move_to(JSContext *ctx, JSValueConst this_val, int argc,
                              JSValueConst *argv)
{
    js_canvas_move_to(canvas_of(ctx, this_val),
                      (float)arg_number(ctx, argc, argv, 0),
                      (float)arg_number(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue canvas_line_to(JSContext *ctx, JSValueConst this_val, int argc,
                              JSValueConst *argv)
{
    js_canvas_line_to(canvas_of(ctx, this_val),
                      (float)arg_number(ctx, argc, argv, 0),
                      (float)arg_number(ctx, argc, argv, 1));
    return JS_UNDEFINED;
}

static JSValue canvas_close_path(JSContext *ctx, JSValueConst this_val, int argc,
                                 JSValueConst *argv)
{
    (void)argc; (void)argv;
    js_canvas_close_path(canvas_of(ctx, this_val));
    return JS_UNDEFINED;
}

static JSValue canvas_rect(JSContext *ctx, JSValueConst this_val, int argc,
                           JSValueConst *argv)
{
    js_canvas_rect(canvas_of(ctx, this_val),
                   (float)arg_number(ctx, argc, argv, 0),
                   (float)arg_number(ctx, argc, argv, 1),
                   (float)arg_number(ctx, argc, argv, 2),
                   (float)arg_number(ctx, argc, argv, 3));
    return JS_UNDEFINED;
}

static JSValue canvas_arc(JSContext *ctx, JSValueConst this_val, int argc,
                          JSValueConst *argv)
{
    js_canvas_arc(canvas_of(ctx, this_val),
                  (float)arg_number(ctx, argc, argv, 0),
                  (float)arg_number(ctx, argc, argv, 1),
                  (float)arg_number(ctx, argc, argv, 2),
                  (float)arg_number(ctx, argc, argv, 3),
                  (float)arg_number(ctx, argc, argv, 4),
                  argc > 5 && JS_ToBool(ctx, argv[5]));
    return JS_UNDEFINED;
}

static JSValue canvas_fill(JSContext *ctx, JSValueConst this_val, int argc,
                           JSValueConst *argv)
{
    (void)argc; (void)argv;
    js_canvas_fill(canvas_of(ctx, this_val));
    return JS_UNDEFINED;
}

static JSValue canvas_stroke(JSContext *ctx, JSValueConst this_val, int argc,
                             JSValueConst *argv)
{
    (void)argc; (void)argv;
    js_canvas_stroke(canvas_of(ctx, this_val));
    return JS_UNDEFINED;
}

static JSValue canvas_fill_text(JSContext *ctx, JSValueConst this_val, int argc,
                                JSValueConst *argv)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    const char *text;
    int width = 0;

    if (canvas == NULL || argc < 1) {
        return JS_UNDEFINED;
    }
    text = JS_ToCString(ctx, argv[0]);
    if (text != NULL) {
        width = js_canvas_fill_text(canvas, text,
                                    (float)arg_number(ctx, argc, argv, 1),
                                    (float)arg_number(ctx, argc, argv, 2),
                                    false);
        JS_FreeCString(ctx, text);
    }
    (void)width;
    return JS_UNDEFINED;
}

static JSValue canvas_stroke_text(JSContext *ctx, JSValueConst this_val, int argc,
                                  JSValueConst *argv)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    const char *text;

    if (canvas == NULL || argc < 1) {
        return JS_UNDEFINED;
    }
    text = JS_ToCString(ctx, argv[0]);
    if (text != NULL) {
        (void)js_canvas_fill_text(canvas, text,
                                  (float)arg_number(ctx, argc, argv, 1),
                                  (float)arg_number(ctx, argc, argv, 2), true);
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

static JSValue canvas_measure_text(JSContext *ctx, JSValueConst this_val, int argc,
                                   JSValueConst *argv)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    JSValue result = JS_NewObject(ctx);
    const char *text;
    int width = 0;

    if (argc >= 1) {
        text = JS_ToCString(ctx, argv[0]);
        if (text != NULL) {
            width = js_canvas_measure_text(canvas, text);
            JS_FreeCString(ctx, text);
        }
    }
    JS_SetPropertyStr(ctx, result, "width", JS_NewInt32(ctx, width));
    return result;
}

/* ---- Additive Canvas 2D subset: gradients, rounded rects, shadows ------- */

static JSValue canvas_gradient_add_stop(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv)
{
    canvas_gradient_holder_t *holder =
        (canvas_gradient_holder_t *)JS_GetOpaque(this_val, s_gradient_class_id);
    const char *text;
    js_canvas_rgba_t color;
    double position = 0.0;

    if (holder == NULL || argc < 2 || holder->gradient.count >= CSS_GRADIENT_MAX_STOPS) {
        return JS_UNDEFINED;
    }
    (void)JS_ToFloat64(ctx, &position, argv[0]);
    if (position < 0.0) position = 0.0;
    if (position > 1.0) position = 1.0;
    text = JS_ToCString(ctx, argv[1]);
    if (text == NULL) return JS_UNDEFINED;
    if (js_canvas_parse_color(text, &color)) {
        int index = holder->gradient.count++;

        holder->gradient.stops[index] = color;
        holder->gradient.positions[index] = (uint8_t)(position * 255.0 + 0.5);
        /* Keep positions monotonic so sampling stays deterministic. */
        for (int i = 1; i < holder->gradient.count; i++) {
            if (holder->gradient.positions[i] < holder->gradient.positions[i - 1]) {
                holder->gradient.positions[i] = holder->gradient.positions[i - 1];
            }
        }
    }
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

/** The one CanvasGradient constructor. Every gradient type reuses the shared
 *  css_gradient_t sampler, so there is still one colour parser and one raster
 *  path; radial gradients and patterns select a direction and stop colours. */
static JSValue canvas_make_gradient(JSContext *ctx, int angle)
{
    canvas_gradient_holder_t *holder;
    JSValue object;

    if (s_gradient_class_id == 0) {
        JS_NewClassID(&s_gradient_class_id);
    }
    if (!JS_IsRegisteredClass(JS_GetRuntime(ctx), s_gradient_class_id)) {
        JS_NewClass(JS_GetRuntime(ctx), s_gradient_class_id, &s_gradient_class);
    }
    holder = calloc(1, sizeof(*holder));
    if (holder == NULL) return JS_NULL;
    holder->gradient.angle = (uint16_t)angle;
    object = JS_NewObjectClass(ctx, s_gradient_class_id);
    if (JS_IsException(object)) {
        free(holder);
        return JS_EXCEPTION;
    }
    JS_SetOpaque(object, holder);
    JS_SetPropertyStr(ctx, object, "addColorStop",
                      JS_NewCFunction(ctx, canvas_gradient_add_stop,
                                      "addColorStop", 2));
    return object;
}

static JSValue canvas_create_linear_gradient(JSContext *ctx, JSValueConst this_val,
                                             int argc, JSValueConst *argv)
{
    double x0 = arg_number(ctx, argc, argv, 0);
    double y0 = arg_number(ctx, argc, argv, 1);
    double x1 = arg_number(ctx, argc, argv, 2);
    double y1 = arg_number(ctx, argc, argv, 3);
    double dx = x1 - x0;
    double dy = y1 - y0;
    int angle;

    (void)this_val;
    /* CSS-like angle: 90 right, 180 down, 270 left, 0 up. The dominant axis
     * of the two endpoint coordinates decides the direction. */
    if (fabs(dx) >= fabs(dy)) {
        angle = dx >= 0.0 ? 90 : 270;
    } else {
        angle = dy >= 0.0 ? 180 : 0;
    }
    return canvas_make_gradient(ctx, angle);
}

static JSValue canvas_round_rect(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);

    if (canvas == NULL || argc < 4) return JS_UNDEFINED;
    js_canvas_fill_rounded_rect(canvas, arg_number(ctx, argc, argv, 0),
                                arg_number(ctx, argc, argv, 1),
                                arg_number(ctx, argc, argv, 2),
                                arg_number(ctx, argc, argv, 3),
                                arg_number(ctx, argc, argv, 4));
    return JS_UNDEFINED;
}

static JSValue canvas_get_shadow_color(JSContext *ctx, JSValueConst this_val)
{
    char buf[40];

    canvas_format_color(buf, sizeof(buf), js_canvas_get_shadow_color(canvas_of(ctx, this_val)));
    return JS_NewString(ctx, buf);
}

static JSValue canvas_set_shadow_color(JSContext *ctx, JSValueConst this_val,
                                       JSValueConst val)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    const char *text;
    js_canvas_rgba_t color;
    int dx = 0;
    int dy = 0;
    int blur = 0;

    if (canvas == NULL) return JS_UNDEFINED;
    text = JS_ToCString(ctx, val);
    if (text == NULL) return JS_UNDEFINED;
    if (js_canvas_parse_color(text, &color)) {
        dx = js_canvas_get_shadow_offset_x(canvas);
        dy = js_canvas_get_shadow_offset_y(canvas);
        blur = js_canvas_get_shadow_blur(canvas);
        js_canvas_set_shadow(canvas, color, (float)dx, (float)dy, (float)blur);
    }
    JS_FreeCString(ctx, text);
    return JS_UNDEFINED;
}

static JSValue canvas_get_shadow_offset_x(JSContext *ctx, JSValueConst this_val)
{
    return JS_NewInt32(ctx, js_canvas_get_shadow_offset_x(canvas_of(ctx, this_val)));
}

static JSValue canvas_set_shadow_offset_x(JSContext *ctx, JSValueConst this_val,
                                          JSValueConst val)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);

    if (canvas != NULL) {
        js_canvas_set_shadow_offset(canvas, (float)arg_number(ctx, 1, &val, 0),
                                    (float)js_canvas_get_shadow_offset_y(canvas));
    }
    return JS_UNDEFINED;
}

static JSValue canvas_get_shadow_offset_y(JSContext *ctx, JSValueConst this_val)
{
    return JS_NewInt32(ctx, js_canvas_get_shadow_offset_y(canvas_of(ctx, this_val)));
}

static JSValue canvas_set_shadow_offset_y(JSContext *ctx, JSValueConst this_val,
                                          JSValueConst val)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);

    if (canvas != NULL) {
        js_canvas_set_shadow_offset(canvas,
                                    (float)js_canvas_get_shadow_offset_x(canvas),
                                    (float)arg_number(ctx, 1, &val, 0));
    }
    return JS_UNDEFINED;
}

static JSValue canvas_get_shadow_blur(JSContext *ctx, JSValueConst this_val)
{
    return JS_NewInt32(ctx, js_canvas_get_shadow_blur(canvas_of(ctx, this_val)));
}

static JSValue canvas_set_shadow_blur(JSContext *ctx, JSValueConst this_val,
                                      JSValueConst val)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);

    if (canvas != NULL) js_canvas_set_shadow_blur(canvas, (float)arg_number(ctx, 1, &val, 0));
    return JS_UNDEFINED;
}

/* ---- ImageData, pixel access, patterns and the remaining 2D methods ---- */

static JSClassID s_image_data_class_id;

typedef struct {
    int width;
    int height;
    uint8_t *pixels;            /* ArrayBuffer bytes owned by the JS data view */
} image_data_t;

static void image_data_finalizer(JSRuntime *rt, JSValue val)
{
    image_data_t *holder =
        (image_data_t *)JS_GetOpaque(val, s_image_data_class_id);

    (void)rt;
    free(holder);   /* the typed array is owned by the JS object's data property */
}

static JSClassDef s_image_data_class = {
    "ImageData",
    .finalizer = image_data_finalizer,
};

static JSValue canvas_make_image_data(JSContext *ctx, int width, int height,
                                      const uint8_t *pixels)
{
    image_data_t *holder;
    JSValue object;
    JSValue buffer;
    JSValue args[1];

    if (width < 1 || height < 1) return JS_NULL;
    if (s_image_data_class_id == 0) JS_NewClassID(&s_image_data_class_id);
    if (!JS_IsRegisteredClass(JS_GetRuntime(ctx), s_image_data_class_id)) {
        JS_NewClass(JS_GetRuntime(ctx), s_image_data_class_id, &s_image_data_class);
    }
    holder = calloc(1, sizeof(*holder));
    if (holder == NULL) return JS_NULL;
    holder->width = width;
    holder->height = height;
    if (pixels != NULL) {
        buffer = JS_NewArrayBufferCopy(ctx, pixels, (size_t)width * (size_t)height * 4u);
    } else {
        uint8_t *zero = calloc((size_t)width * (size_t)height, 4u);

        if (zero == NULL) {
            free(holder);
            return JS_NULL;
        }
        buffer = JS_NewArrayBufferCopy(ctx, zero, (size_t)width * (size_t)height * 4u);
        free(zero);
    }
    args[0] = buffer;
    {
        JSValue view = JS_NewTypedArray(ctx, 1, args, JS_TYPED_ARRAY_UINT8C);
        size_t bytes = 0;

        holder->pixels = JS_GetArrayBuffer(ctx, &bytes, buffer);
        JS_FreeValue(ctx, buffer);      /* the view keeps the buffer alive */
        object = JS_NewObjectClass(ctx, s_image_data_class_id);
        if (JS_IsException(object) || holder->pixels == NULL) {
            JS_FreeValue(ctx, view);
            free(holder);
            return JS_IsException(object) ? object : JS_NULL;
        }
        JS_SetOpaque(object, holder);
        JS_SetPropertyStr(ctx, object, "width", JS_NewInt32(ctx, width));
        JS_SetPropertyStr(ctx, object, "height", JS_NewInt32(ctx, height));
        JS_SetPropertyStr(ctx, object, "data", view);   /* transfer ownership */
    }
    return object;
}

static image_data_t *image_data_of(JSContext *ctx, JSValueConst val)
{
    (void)ctx;
    if (s_image_data_class_id == 0) return NULL;
    return (image_data_t *)JS_GetOpaque(val, s_image_data_class_id);
}

static const uint8_t *image_data_pixels(JSContext *ctx, image_data_t *image,
                                        size_t *size)
{
    (void)ctx;
    if (image == NULL || image->pixels == NULL) return NULL;
    *size = (size_t)image->width * (size_t)image->height * 4u;
    return image->pixels;
}

static JSValue canvas_create_image_data(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv)
{
    int32_t width = 0;
    int32_t height = 0;

    (void)this_val;
    if (argc < 2) return JS_NULL;
    (void)JS_ToInt32(ctx, &width, argv[0]);
    (void)JS_ToInt32(ctx, &height, argv[1]);
    if (width < 1 || height < 1 || width > JS_CANVAS_MAX_W ||
        height > JS_CANVAS_MAX_H) {
        return JS_NULL;
    }
    return canvas_make_image_data(ctx, width, height, NULL);
}

static JSValue canvas_get_image_data(JSContext *ctx, JSValueConst this_val,
                                     int argc, JSValueConst *argv)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
    uint8_t *pixels;
    JSValue out;

    if (canvas == NULL || argc < 4) return JS_NULL;
    (void)JS_ToInt32(ctx, &x, argv[0]);
    (void)JS_ToInt32(ctx, &y, argv[1]);
    (void)JS_ToInt32(ctx, &w, argv[2]);
    (void)JS_ToInt32(ctx, &h, argv[3]);
    /* The rectangle is later clamped to the canvas, so the read can fill up to
     * canvas_w * canvas_h * 4 bytes. Bound w/h first: on 32-bit size_t the
     * product below wraps for large JS values and would allocate a few bytes. */
    if (w < 1 || h < 1 || w > JS_CANVAS_MAX_W || h > JS_CANVAS_MAX_H ||
        (size_t)w > SIZE_MAX / 4u / (size_t)h) {
        return JS_NULL;
    }
    pixels = malloc((size_t)w * (size_t)h * 4u);
    if (pixels == NULL) return JS_NULL;
    if (!js_canvas_read_rect_rgba(canvas, x, y, w, h, pixels)) {
        /* Clamp the rectangle to the bitmap before allocating the output. */
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (w > js_canvas_width(canvas) - x) w = js_canvas_width(canvas) - x;
        if (h > js_canvas_height(canvas) - y) h = js_canvas_height(canvas) - y;
        if (w < 1 || h < 1 || !js_canvas_read_rect_rgba(canvas, x, y, w, h, pixels)) {
            free(pixels);
            return JS_NULL;
        }
    }
    out = canvas_make_image_data(ctx, w, h, pixels);
    free(pixels);
    return out;
}

static JSValue canvas_put_image_data(JSContext *ctx, JSValueConst this_val,
                                     int argc, JSValueConst *argv)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    image_data_t *image;
    const uint8_t *pixels;
    size_t size = 0;
    int32_t dx = 0;
    int32_t dy = 0;

    if (canvas == NULL || argc < 3) return JS_UNDEFINED;
    image = image_data_of(ctx, argv[0]);
    pixels = image_data_pixels(ctx, image, &size);
    (void)JS_ToInt32(ctx, &dx, argv[1]);
    (void)JS_ToInt32(ctx, &dy, argv[2]);
    if (pixels != NULL && size >= (size_t)image->width * (size_t)image->height * 4u) {
        (void)js_canvas_put_rgba(canvas, pixels, image->width, image->height,
                                 (int)dx, (int)dy);
    }
    return JS_UNDEFINED;
}

static JSValue canvas_draw_image(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    js_canvas_t *canvas = canvas_of(ctx, this_val);
    image_data_t *image;
    const uint8_t *pixels;
    size_t size = 0;
    int32_t dx = 0;
    int32_t dy = 0;

    if (canvas == NULL || argc < 3) return JS_UNDEFINED;
    (void)JS_ToInt32(ctx, &dx, argv[1]);
    (void)JS_ToInt32(ctx, &dy, argv[2]);
    image = image_data_of(ctx, argv[0]);
    if (image != NULL) {
        pixels = image_data_pixels(ctx, image, &size);
        if (pixels != NULL &&
            size >= (size_t)image->width * (size_t)image->height * 4u) {
            (void)js_canvas_put_rgba(canvas, pixels, image->width, image->height,
                                     (int)dx, (int)dy);
        }
        return JS_UNDEFINED;
    }
    /* A canvas DOM node exposes getContext('2d'); use the same snapshot path
     * the browser uses, then composite through the same put_rgba blend. */
    {
        JSValue get_context = JS_GetPropertyStr(ctx, argv[0], "getContext");
        JSValue kind;
        JSValue source_context;
        js_canvas_t *source;

        if (!JS_IsFunction(ctx, get_context)) {
            JS_FreeValue(ctx, get_context);
            return JS_UNDEFINED;   /* honest no-op for an unknown source */
        }
        kind = JS_NewString(ctx, "2d");
        source_context = JS_Call(ctx, get_context, argv[0], 1, &kind);
        JS_FreeValue(ctx, kind);
        JS_FreeValue(ctx, get_context);
        source = canvas_of(ctx, source_context);
        if (source != NULL) {
            int w = js_canvas_width(source);
            int h = js_canvas_height(source);
            uint8_t *buf = malloc((size_t)w * (size_t)h * 4u);

            if (buf != NULL) {
                int ow = 0;
                int oh = 0;

                if (js_canvas_snapshot_rgba(source, w, h, buf, &ow, &oh)) {
                    (void)js_canvas_put_rgba(canvas, buf, ow, oh, (int)dx, (int)dy);
                }
                free(buf);
            }
        }
        if (!JS_IsException(source_context)) JS_FreeValue(ctx, source_context);
        else (void)JS_GetException(ctx);
    }
    return JS_UNDEFINED;
}

static JSValue canvas_clip(JSContext *ctx, JSValueConst this_val, int argc,
                           JSValueConst *argv)
{
    (void)ctx; (void)argc; (void)argv;
    js_canvas_clip_path(canvas_of(ctx, this_val));
    return JS_UNDEFINED;
}

static JSValue canvas_set_line_dash(JSContext *ctx, JSValueConst this_val,
                                    int argc, JSValueConst *argv)
{
    if (argc >= 1) {
        JS_SetPropertyStr(ctx, this_val, "_lineDash", JS_DupValue(ctx, argv[0]));
    }
    return JS_UNDEFINED;
}

static JSValue canvas_get_line_dash(JSContext *ctx, JSValueConst this_val,
                                    int argc, JSValueConst *argv)
{
    JSValue dash;

    (void)argc; (void)argv;
    dash = JS_GetPropertyStr(ctx, this_val, "_lineDash");
    if (JS_IsArray(ctx, dash)) return dash;
    JS_FreeValue(ctx, dash);
    return JS_NewArray(ctx);   /* solid lines by default */
}

static JSValue canvas_is_point_in_path(JSContext *ctx, JSValueConst this_val,
                                       int argc, JSValueConst *argv)
{
    return JS_NewBool(ctx, js_canvas_is_point_in_path(
        canvas_of(ctx, this_val), (float)arg_number(ctx, argc, argv, 0),
        (float)arg_number(ctx, argc, argv, 1)));
}

static JSValue canvas_create_radial_gradient(JSContext *ctx, JSValueConst this_val,
                                             int argc, JSValueConst *argv)
{
    /* The one rasterizer samples linear gradients only; a radial gradient is
     * approximated by a horizontal linear ramp over its outer circle. */
    (void)this_val; (void)argc; (void)argv;
    return canvas_make_gradient(ctx, 90);
}

static JSValue canvas_create_pattern(JSContext *ctx, JSValueConst this_val,
                                     int argc, JSValueConst *argv)
{
    const char *text;
    js_canvas_rgba_t color;

    (void)this_val;
    if (argc >= 1 && (text = JS_ToCString(ctx, argv[0])) != NULL) {
        if (js_canvas_parse_color(text, &color)) {
            JSValue gradient = canvas_make_gradient(ctx, 90);
            canvas_gradient_holder_t *holder =
                (canvas_gradient_holder_t *)JS_GetOpaque(gradient, s_gradient_class_id);

            if (holder != NULL) {
                holder->gradient.stops[0] = color;
                holder->gradient.positions[0] = 0;
                holder->gradient.stops[1] = color;
                holder->gradient.positions[1] = 255;
                holder->gradient.count = 2;
            }
            JS_FreeCString(ctx, text);
            return gradient;
        }
        JS_FreeCString(ctx, text);
    }
    /* No bitmap source or colour: an empty (transparent) paint object rather
     * than null, so a page calling createPattern keeps running. */
    return canvas_make_gradient(ctx, 90);
}

static const JSCFunctionListEntry s_canvas_funcs[] = {
    JS_CGETSET_DEF("fillStyle", canvas_get_fill_style, canvas_set_fill_style),
    JS_CGETSET_DEF("strokeStyle", canvas_get_stroke_style, canvas_set_stroke_style),
    JS_CGETSET_DEF("globalAlpha", canvas_get_global_alpha, canvas_set_global_alpha),
    JS_CGETSET_DEF("lineWidth", canvas_get_line_width, canvas_set_line_width),
    JS_CGETSET_DEF("font", canvas_get_font, canvas_set_font),
    JS_CGETSET_DEF("textAlign", canvas_get_text_align, canvas_set_text_align),
    JS_CGETSET_DEF("textBaseline", canvas_get_text_baseline, canvas_set_text_baseline),
    JS_CGETSET_DEF("shadowColor", canvas_get_shadow_color, canvas_set_shadow_color),
    JS_CGETSET_DEF("shadowOffsetX", canvas_get_shadow_offset_x, canvas_set_shadow_offset_x),
    JS_CGETSET_DEF("shadowOffsetY", canvas_get_shadow_offset_y, canvas_set_shadow_offset_y),
    JS_CGETSET_DEF("shadowBlur", canvas_get_shadow_blur, canvas_set_shadow_blur),
    JS_CFUNC_DEF("save", 0, canvas_save),
    JS_CFUNC_DEF("restore", 0, canvas_restore),
    JS_CFUNC_DEF("translate", 2, canvas_translate),
    JS_CFUNC_DEF("scale", 2, canvas_scale),
    JS_CFUNC_DEF("rotate", 1, canvas_rotate),
    JS_CFUNC_DEF("setTransform", 6, canvas_set_transform),
    JS_CFUNC_DEF("resetTransform", 0, canvas_reset_transform),
    JS_CFUNC_DEF("fillRect", 4, canvas_fill_rect),
    JS_CFUNC_DEF("clearRect", 4, canvas_clear_rect),
    JS_CFUNC_DEF("strokeRect", 4, canvas_stroke_rect),
    JS_CFUNC_DEF("roundRect", 4, canvas_round_rect),
    JS_CFUNC_DEF("beginPath", 0, canvas_begin_path),
    JS_CFUNC_DEF("moveTo", 2, canvas_move_to),
    JS_CFUNC_DEF("lineTo", 2, canvas_line_to),
    JS_CFUNC_DEF("closePath", 0, canvas_close_path),
    JS_CFUNC_DEF("rect", 4, canvas_rect),
    JS_CFUNC_DEF("arc", 6, canvas_arc),
    JS_CFUNC_DEF("fill", 0, canvas_fill),
    JS_CFUNC_DEF("stroke", 0, canvas_stroke),
    JS_CFUNC_DEF("fillText", 3, canvas_fill_text),
    JS_CFUNC_DEF("strokeText", 3, canvas_stroke_text),
    JS_CFUNC_DEF("measureText", 1, canvas_measure_text),
    JS_CFUNC_DEF("createLinearGradient", 4, canvas_create_linear_gradient),
    /* Pixel access and the remaining 2D methods now run on the ONE
     * rasterizer (documented subset: bbox clip, nearest-neighbour blits). */
    JS_CFUNC_DEF("drawImage", 3, canvas_draw_image),
    JS_CFUNC_DEF("createImageData", 2, canvas_create_image_data),
    JS_CFUNC_DEF("getImageData", 4, canvas_get_image_data),
    JS_CFUNC_DEF("putImageData", 3, canvas_put_image_data),
    JS_CFUNC_DEF("clip", 0, canvas_clip),
    JS_CFUNC_DEF("setLineDash", 1, canvas_set_line_dash),
    JS_CFUNC_DEF("getLineDash", 0, canvas_get_line_dash),
    JS_CFUNC_DEF("isPointInPath", 2, canvas_is_point_in_path),
    JS_CFUNC_DEF("createRadialGradient", 6, canvas_create_radial_gradient),
    JS_CFUNC_DEF("createPattern", 2, canvas_create_pattern),
};

JSValue js_canvas_wrap_context(JSContext *ctx, js_canvas_t *canvas)
{
    JSValue object;

    if (canvas == NULL) {
        return JS_NULL;
    }
    if (s_canvas_class_id == 0) {
        JS_NewClassID(&s_canvas_class_id);
    }
    if (!JS_IsRegisteredClass(JS_GetRuntime(ctx), s_canvas_class_id)) {
        JS_NewClass(JS_GetRuntime(ctx), s_canvas_class_id, &s_canvas_class);
    }
    object = JS_NewObjectClass(ctx, s_canvas_class_id);
    if (JS_IsException(object)) {
        return object;
    }
    JS_SetOpaque(object, canvas);
    JS_SetPropertyFunctionList(ctx, object, s_canvas_funcs,
                               sizeof(s_canvas_funcs) / sizeof(s_canvas_funcs[0]));
    return object;
}
