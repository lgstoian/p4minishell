/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file host_js_bridge.c
 *  @brief Host-only seams for the real JS engine: console capture, path
 *         resolution and a fixture-backed fetch. No fake success anywhere.
 */
#include "host_js_bridge.h"

#include <esp_err.h>
#include <esp_timer.h>
#include "jsengine.h"
#include "quickjs.h"
#include "p4minishell_config.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The IDF linux target has no esp_timer library; provide the real monotonic
 * clock in microseconds. Gate determinism comes from jsengine_set_clock_fn,
 * so this clock is only used for the (disabled) wall-clock timeout. */
int64_t esp_timer_get_time(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return (int64_t)now.tv_sec * 1000000LL + now.tv_nsec / 1000LL;
}

#define HOST_JS_CONSOLE_BYTES 4096
static char s_console[HOST_JS_CONSOLE_BYTES];

void host_js_console_clear(void)
{
    s_console[0] = '\0';
}

const char *host_js_console_text(void)
{
    return s_console;
}

void shell_transcript_appendf(const char *format, ...)
{
    va_list args;
    size_t used = strlen(s_console);
    int written;

    if (used + 1 >= sizeof(s_console)) return;
    va_start(args, format);
    written = vsnprintf(s_console + used, sizeof(s_console) - used, format, args);
    va_end(args);
    if (written < 0) {
        s_console[used] = '\0';
    }
}

/* The production jsengine.c resolves script paths through the shell VFS. A
 * host gate has no VFS: copy the input verbatim for fopen() and report the
 * real failure when the file is not there. */
esp_err_t shell_fs_resolve_path(const char *input, char *output, size_t output_size)
{
    if (input == NULL || output == NULL || output_size == 0) return ESP_ERR_INVALID_ARG;
    snprintf(output, output_size, "%s", input);
    return output[0] != '\0' ? ESP_OK : ESP_ERR_INVALID_ARG;
}

/* ---- fixture-backed fetch ------------------------------------------------ */

/** Read <root>/bodies/<name>.txt. Returns malloc'd NUL-terminated text or
 *  NULL; the caller rejects the Promise when the body is absent. */
static char *fetch_body(const char *root, const char *url, size_t *size)
{
    char path[512];
    const char *name = url;
    FILE *file;
    long length;
    char *body;

    if (url == NULL) return NULL;
    name = strstr(url, "/bodies/");
    if (name != NULL) {
        name += strlen("/bodies/");
    } else if (strncmp(url, "bodies/", 7) == 0) {
        name = url + 7;
    }
    if (name == NULL || name[0] == '\0' || strchr(name, '/') != NULL) return NULL;
    /* Fixture URLs name the body file directly (e.g. /bodies/hello.txt). */
    snprintf(path, sizeof(path), "%s/%s", root, url[0] == '/' ? url + 1 : url);
    file = fopen(path, "rb");
    if (file == NULL) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    length = ftell(file);
    if (length < 0 || length > 65536) {
        fclose(file);
        return NULL;
    }
    rewind(file);
    body = malloc((size_t)length + 1);
    if (body == NULL) {
        fclose(file);
        return NULL;
    }
    *size = fread(body, 1, (size_t)length, file);
    fclose(file);
    body[*size] = '\0';
    return body;
}

static JSValue host_fetch(JSContext *ctx, JSValueConst this_val,
                          int argc, JSValueConst *argv)
{
    JSValue resolving[2];
    JSValue promise;
    JSValue done;
    JSValue root_value;
    JSValue global_value;
    const char *root;
    const char *url;
    size_t size = 0;
    char *body;

    (void)this_val;
    promise = JS_NewPromiseCapability(ctx, resolving);
    if (JS_IsException(promise)) return promise;
    global_value = JS_GetGlobalObject(ctx);
    root_value = JS_GetPropertyStr(ctx, global_value, "__hostFixtureRoot");
    JS_FreeValue(ctx, global_value);
    root = JS_ToCString(ctx, root_value);
    JS_FreeValue(ctx, root_value);
    url = argc >= 1 ? JS_ToCString(ctx, argv[0]) : NULL;
    body = (root != NULL && url != NULL) ? fetch_body(root, url, &size) : NULL;
    if (body == NULL) {
        JSValue error = JS_NewString(ctx, "Error: fetch failed");
        done = JS_Call(ctx, resolving[1], JS_UNDEFINED, 1, &error);
        JS_FreeValue(ctx, error);
    } else {
        JSValue response = JS_NewObject(ctx);

        JS_SetPropertyStr(ctx, response, "body", JS_NewStringLen(ctx, body, size));
        JS_SetPropertyStr(ctx, response, "status", JS_NewInt32(ctx, 200));
        JS_SetPropertyStr(ctx, response, "ok", JS_TRUE);
        done = JS_Call(ctx, resolving[0], JS_UNDEFINED, 1, &response);
        JS_FreeValue(ctx, response);
        free(body);
    }
    if (JS_IsException(done)) {
        (void)JS_GetException(ctx);
    }
    JS_FreeValue(ctx, done);
    JS_FreeValue(ctx, resolving[0]);
    JS_FreeValue(ctx, resolving[1]);
    if (root != NULL) JS_FreeCString(ctx, root);
    if (url != NULL) JS_FreeCString(ctx, url);
    return promise;
}

void host_js_install_fetch(JSContext *ctx, const char *fixture_root)
{
    JSValue global = JS_GetGlobalObject(ctx);

    JS_SetPropertyStr(ctx, global, "__hostFixtureRoot",
                      JS_NewString(ctx, fixture_root));
    JS_SetPropertyStr(ctx, global, "fetch",
                      JS_NewCFunction(ctx, host_fetch, "fetch", 1));
    JS_FreeValue(ctx, global);
}

void host_js_digest_hex(const uint8_t *rgba, int bytes, char *out, size_t out_size)
{
    uint32_t hash = 2166136261u;

    if (out_size < 9) {
        if (out_size > 0) out[0] = '\0';
        return;
    }
    for (int i = 0; i < bytes; i++) {
        hash ^= rgba[i];
        hash *= 16777619u;
    }
    snprintf(out, out_size, "%08x", hash);
}
