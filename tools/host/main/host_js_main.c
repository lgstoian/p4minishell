/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file host_js_main.c
 *  @brief Host gate harness: drives the REAL JS engine over a JS/DOM fixture.
 *
 *  Every line this program prints is derived from an engine seam
 *  (jsengine_eval, jsengine_eval_event, the timer queue, dom_dispatch_event,
 *  js_canvas_snapshot_rgba). There is no second interpreter, no fake DOM and
 *  no hardcoded success. It is a hardware-free pre-gate, never sign-off.
 */
#include "jsengine.h"
#include "js_canvas.h"
#include "dom.h"
#include "host_js_bridge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE_MAX 512
#define ID_MAX 96
#define TIMER_MAX 16
#define SNAPSHOT_W 64
#define SNAPSHOT_H 64

static int64_t s_now_ms = 0;

static int64_t host_clock_ms(void)
{
    return s_now_ms;
}

static void sanitize(char *text)
{
    for (char *p = text; *p; p++) {
        if (*p == '\n' || *p == '\r' || *p == '\t' || *p == '=') *p = '_';
    }
}

static bool eval_text(const char *expr, char *out, size_t out_size)
{
    bool ok = jsengine_eval(expr, out, out_size);

    if (!ok) snprintf(out, out_size, "ERROR");
    sanitize(out);
    return ok;
}

static char *read_fixture(const char *root, const char *name,
                          const char *extension)
{
    char path[512];
    FILE *file;
    long size;
    char *text;

    snprintf(path, sizeof(path), "%s/%s.%s", root, name, extension);
    file = fopen(path, "rb");
    if (file == NULL) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    size = ftell(file);
    if (size < 0 || size > 65536) {
        fclose(file);
        return NULL;
    }
    rewind(file);
    text = malloc((size_t)size + 1);
    if (text == NULL) {
        fclose(file);
        return NULL;
    }
    {
        size_t got = fread(text, 1, (size_t)size, file);

        text[got] = '\0';
    }
    fclose(file);
    return text;
}

int main(int argc, char **argv)
{
    const char *root;
    const char *name;
    char html_path[512];
    char script_value[LINE_MAX];
    char event_type[LINE_MAX];
    char event_node[LINE_MAX];
    char doc_hits[LINE_MAX];
    char node_hits[LINE_MAX];
    char dom_id[ID_MAX];
    char dom_text[LINE_MAX];
    char dom_title[LINE_MAX];
    char canvas_id[ID_MAX];
    char digest[16];
    char *script;
    char *html;
    dom_tree_t *tree;
    dom_node_t *event_target;
    dom_node_t *canvas_node;
    jsengine_timer_snapshot_t timers[TIMER_MAX];
    uint8_t snapshot[SNAPSHOT_W * SNAPSHOT_H * 4u];
    int timer_count;
    int snapshot_w = 0;
    int snapshot_h = 0;
    int rc = 1;

    if (argc < 3) {
        fprintf(stderr, "usage: host_js.elf <fixture-root> <fixture-name>\n");
        return 2;
    }
    root = argv[1];
    name = argv[2];

    jsengine_set_timeout_ms(0);          /* deterministic: no wall-clock timeout */
    s_now_ms = 0;
    jsengine_set_clock_fn(host_clock_ms);
    if (!jsengine_init_core()) {
        fprintf(stderr, "host_js: engine init failed\n");
        return 3;
    }
    host_js_install_fetch(jsengine_context(), root);
    host_js_console_clear();

    script = read_fixture(root, name, "js");
    html = read_fixture(root, name, "html");
    if (script == NULL || html == NULL) {
        fprintf(stderr, "host_js: missing fixture %s.js / %s.html\n", name, name);
        goto done;
    }

    snprintf(html_path, sizeof(html_path), "%s/%s.html", root, name);
    tree = dom_parse(html);
    if (tree == NULL) {
        fprintf(stderr, "host_js: cannot parse %s\n", html_path);
        goto done;
    }
    jsengine_set_dom_tree(tree);

    if (!jsengine_eval(script, script_value, sizeof(script_value))) {
        fprintf(stderr, "host_js: script error: %s\n", script_value);
        goto done;
    }
    sanitize(script_value);
    printf("webapp.js.script %s result=%s\n", name, script_value);

    /* Deterministic clock steps: timers due at 0, then 100, then 200 ms.
     * jsengine_timers_run_due also drains Promise jobs on the ONE runtime. */
    s_now_ms = 100;
    (void)jsengine_timers_run_due(s_now_ms);
    s_now_ms = 200;
    (void)jsengine_timers_run_due(s_now_ms);
    timer_count = jsengine_timers_snapshot(timers, TIMER_MAX);
    for (int i = 0; i < timer_count; i++) {
        printf("webapp.js.timer name=%s fired=%d pending=%d\n",
               timers[i].name, timers[i].fired, timers[i].active ? 1 : 0);
    }

    /* One DOM event through the real dom_dispatch_event hook. */
    (void)eval_text("P4_EVENT_TYPE", event_type, sizeof(event_type));
    (void)eval_text("P4_EVENT_NODE", event_node, sizeof(event_node));
    event_target = dom_find_by_id(tree, event_node);
    if (event_target != NULL) {
        dom_dispatch_event(event_target, event_type);
    }
    (void)eval_text("P4_DOC_HITS", doc_hits, sizeof(doc_hits));
    (void)eval_text("P4_NODE_HITS", node_hits, sizeof(node_hits));
    printf("webapp.js.event type=%s fired=%s hit=%s\n",
           event_type, doc_hits, node_hits);

    /* One DOM read through document.* bindings on the same tree. */
    (void)eval_text("P4_DOM_ID", dom_id, sizeof(dom_id));
    {
        char expression[LINE_MAX];

        snprintf(expression, sizeof(expression),
                 "document.getElementById('%s').textContent", dom_id);
        (void)eval_text(expression, dom_text, sizeof(dom_text));
        (void)eval_text("document.title", dom_title, sizeof(dom_title));
    }
    printf("webapp.js.dom text=%s title=%s\n", dom_text, dom_title);

    /* One canvas snapshot through the production rasterizer. */
    (void)eval_text("P4_CANVAS_ID", canvas_id, sizeof(canvas_id));
    canvas_node = dom_find_by_id(tree, canvas_id);
    if (canvas_node != NULL && js_canvas_find_node(canvas_node) != NULL &&
        js_canvas_snapshot_rgba(js_canvas_find_node(canvas_node),
                                SNAPSHOT_W, SNAPSHOT_H, snapshot,
                                &snapshot_w, &snapshot_h)) {
        host_js_digest_hex(snapshot, snapshot_w * snapshot_h * 4,
                           digest, sizeof(digest));
    } else {
        snprintf(digest, sizeof(digest), "NO_CANVAS");
    }
    printf("webapp.js.canvas digest=%s\n", digest);

    rc = 0;
    jsengine_set_dom_tree(NULL);
    dom_free(tree);
done:
    free(script);
    free(html);
    jsengine_deinit();
    return rc;
}
