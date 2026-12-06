/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file js_dom.c
 * @brief DOM/console/Event JS bindings over the one DOM tree and QuickJS runtime.
 *
 * @module jsengine
 * @layer leaf
 * @domain app
 * @provides document.*, console.*, Event, one DOM dispatch hook
 * @status stable
 * @test test/main/test_js_canvas.c, tools/host_js_gate.py
 * @hard-rule ai-context.md#module-layering-rules
 */
#include "quickjs.h"
#include "jsengine.h"
#include "js_canvas.h"
#include "js_canvas_js.h"
#include "p4minishell_config.h"
#include "dom.h"
#include "dom_xml.h"
#include "css.h"
#include "shell.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <ctype.h>

/* The browser binds the page's DOM here for the duration of <script>
 * execution (jsengine_set_dom_tree). There is no second DOM registry. */
extern dom_tree_t *g_dom_tree;

static JSClassID s_dom_node_class_id;

/** Document-level listeners live here (one registry, cleared on page load). */
#define JS_DOM_DOC_LISTENERS 8
typedef struct {
    char event[24];
    JSContext *ctx;
    JSValue callback;
    bool active;
} js_doc_listener_t;

static js_doc_listener_t s_doc_listeners[JS_DOM_DOC_LISTENERS];

static void js_dom_node_finalizer(JSRuntime *rt, JSValue val)
{
    (void)rt;
    (void)val;
}

static JSClassDef s_dom_node_class = {
    "DOMNode",
    .finalizer = js_dom_node_finalizer,
};

static dom_node_t *js_node_of(JSContext *ctx, JSValueConst val)
{
    (void)ctx;
    return (dom_node_t *)JS_GetOpaque(val, s_dom_node_class_id);
}

static void node_clear_children(dom_node_t *node)
{
    while (node->first_child != NULL) {
        dom_node_t *ch = node->first_child;
        dom_node_remove_child(node, ch);
        dom_node_free(ch);
    }
}

static void node_set_text(dom_node_t *node, const char *text)
{
    dom_node_t *t;

    node_clear_children(node);
    t = dom_node_new(DOM_NODE_TEXT);
    if (t != NULL) {
        snprintf(t->text, sizeof(t->text), "%s", text);
        dom_node_append_child(node, t);
    }
}

static void node_set_html(dom_node_t *node, const char *html)
{
    dom_tree_t *t;
    dom_node_t *src;

    node_clear_children(node);
    /* An XML/XHTML page mutates with the strict parser; an HTML page keeps the
     * forgiving one. Same selection the browser's open path uses. */
    if (node->tree != NULL && dom_tree_is_xml(node->tree)) {
        dom_xml_result_t result;

        t = dom_parse_xml(html, strlen(html), &result);
    } else {
        t = dom_parse(html);
    }
    if (t == NULL) return;
    src = (t->body != NULL) ? t->body : t->root;
    while (src->first_child != NULL) {
        dom_node_t *ch = src->first_child;
        dom_node_remove_child(src, ch);
        dom_node_append_child(node, ch);
    }
    dom_free(t);
}

static void node_text_append(const dom_node_t *node, char *out, size_t out_size)
{
    size_t pos = strlen(out);

    for (const dom_node_t *ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
        if (ch->type == DOM_NODE_TEXT) {
            size_t len = strlen(ch->text);
            if (pos + len + 1 >= out_size) len = out_size - pos - 1;
            memcpy(out + pos, ch->text, len);
            pos += len;
            out[pos] = '\0';
        } else {
            node_text_append(ch, out, out_size);
            pos = strlen(out);
        }
    }
}

static JSValue js_node_get_text(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);
    char buf[2048];

    (void)argc;
    (void)argv;
    if (node == NULL) return JS_NewString(ctx, "");
    buf[0] = '\0';
    node_text_append(node, buf, sizeof(buf));
    return JS_NewString(ctx, buf);
}

static JSValue js_node_set_text(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);
    const char *text;

    if (node == NULL || argc < 1) return JS_UNDEFINED;
    text = JS_ToCString(ctx, argv[0]);
    if (text != NULL) {
        node_set_text(node, text);
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

static JSValue js_node_set_html(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);
    const char *text;

    if (node == NULL || argc < 1) return JS_UNDEFINED;
    text = JS_ToCString(ctx, argv[0]);
    if (text != NULL) {
        node_set_html(node, text);
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

static JSValue js_node_get_style(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);

    (void)argc;
    (void)argv;
    return JS_NewString(ctx, node != NULL ? node->style : "");
}

static JSValue js_node_set_style(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);
    const char *text;

    if (node == NULL || argc < 1) return JS_UNDEFINED;
    text = JS_ToCString(ctx, argv[0]);
    if (text != NULL) {
        snprintf(node->style, sizeof(node->style), "%s", text);
        dom_mark_style_dirty();
        css_propagate_mutation(node);   /* re-resolves inline + cached rules */
        css_apply_inline_text(node, node->style);  /* also works with no cache */
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

static JSValue js_node_set_attr(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);
    const char *name;
    const char *value;

    if (node == NULL || argc < 2) return JS_UNDEFINED;
    name = JS_ToCString(ctx, argv[0]);
    value = JS_ToCString(ctx, argv[1]);
    if (name != NULL && value != NULL) {
        dom_set_attribute(node, name, value);
    }
    if (name != NULL) JS_FreeCString(ctx, name);
    if (value != NULL) JS_FreeCString(ctx, value);
    return JS_UNDEFINED;
}

static JSValue js_node_get_attr(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);
    const char *name;
    const char *value = "";

    if (node == NULL || argc < 1) return JS_NewString(ctx, "");
    name = JS_ToCString(ctx, argv[0]);
    if (name != NULL) {
        value = dom_get_attribute(node, name);
        JS_FreeCString(ctx, name);
    }
    return JS_NewString(ctx, value != NULL ? value : "");
}

/* addEventListener('click'|'load', fn): QuickJS's JS_ToCString on a function
 * yields its source, which the browser evaluates on dispatch. */
static JSValue js_node_add_listener(JSContext *ctx, JSValueConst this_val,
                                    int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);
    const char *event;
    const char *handler;

    if (node == NULL || argc < 2) return JS_UNDEFINED;
    event = JS_ToCString(ctx, argv[0]);
    handler = JS_ToCString(ctx, argv[1]);
    if (event != NULL && handler != NULL) {
        if (strcmp(event, "click") == 0) {
            snprintf(node->onclick, sizeof(node->onclick), "%s", handler);
        } else if (strcmp(event, "load") == 0) {
            snprintf(node->onload, sizeof(node->onload), "%s", handler);
        } else if (strcmp(event, "input") == 0 || strcmp(event, "change") == 0 ||
                   strcmp(event, "submit") == 0) {
            /* The cell DOM stores one interaction handler per node; document
             * listeners keep their own registry for the full event set. */
            snprintf(node->onclick, sizeof(node->onclick), "%s", handler);
        }
    }
    if (event != NULL) JS_FreeCString(ctx, event);
    if (handler != NULL) JS_FreeCString(ctx, handler);
    return JS_UNDEFINED;
}

/** canvas.getContext('2d'): the canvas bitmap lives in the js_canvas registry
 *  keyed by this DOM node, so repeated calls return the same backing store. */
static JSValue js_node_get_context(JSContext *ctx, JSValueConst this_val,
                                   int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);
    const char *kind;
    js_canvas_t *canvas;
    int width;
    int height;

    if (node == NULL || strcmp(node->tag, "canvas") != 0 || argc < 1) {
        return JS_NULL;
    }
    kind = JS_ToCString(ctx, argv[0]);
    if (kind == NULL) {
        return JS_NULL;
    }
    if (strcmp(kind, "2d") != 0) {
        JS_FreeCString(ctx, kind);
        return JS_NULL;   /* no WebGL on this hardware */
    }
    JS_FreeCString(ctx, kind);

    width = node->canvas_w > 0 ? node->canvas_w : 300;   /* HTML defaults */
    height = node->canvas_h > 0 ? node->canvas_h : 150;
    canvas = js_canvas_for_node(node, width, height);
    return js_canvas_wrap_context(ctx, canvas);
}

static JSValue js_node_get_width(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);

    (void)argc;
    (void)argv;

    return JS_NewInt32(ctx, node != NULL && node->canvas_w > 0
                            ? node->canvas_w : 300);
}

static JSValue js_node_set_width(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);
    int32_t value = 300;
    js_canvas_t *canvas;

    if (argc >= 1) (void)JS_ToInt32(ctx, &value, argv[0]);
    if (node == NULL) return JS_UNDEFINED;
    if (value < 1) value = 1;
    if (value > JS_CANVAS_MAX_W) value = JS_CANVAS_MAX_W;
    node->canvas_w = value;
    canvas = js_canvas_find_node(node);
    if (canvas != NULL) {
        (void)js_canvas_resize(canvas, node->canvas_w,
                               node->canvas_h > 0 ? node->canvas_h : 150);
    }
    return JS_UNDEFINED;
}

static JSValue js_node_get_height(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);

    (void)argc;
    (void)argv;

    return JS_NewInt32(ctx, node != NULL && node->canvas_h > 0
                            ? node->canvas_h : 150);
}

static JSValue js_node_set_height(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);
    int32_t value = 150;
    js_canvas_t *canvas;

    if (argc >= 1) (void)JS_ToInt32(ctx, &value, argv[0]);
    if (node == NULL) return JS_UNDEFINED;
    if (value < 1) value = 1;
    if (value > JS_CANVAS_MAX_H) value = JS_CANVAS_MAX_H;
    node->canvas_h = value;
    canvas = js_canvas_find_node(node);
    if (canvas != NULL) {
        (void)js_canvas_resize(canvas, node->canvas_w > 0 ? node->canvas_w : 300,
                               node->canvas_h);
    }
    return JS_UNDEFINED;
}

/** node.dispatchEvent(new Event('click')) and node.click() go through the
 *  ONE dom_dispatch_event hook, so the browser and any batch caller agree. */
static JSValue js_node_dispatch_event(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);

    if (node == NULL || argc < 1 || !JS_IsObject(argv[0])) return JS_FALSE;
    /* Read the type into a bounded C buffer (JS strings are transient). */
    {
        JSValue prop = JS_GetPropertyStr(ctx, argv[0], "type");
        const char *text = JS_ToCString(ctx, prop);

        if (text != NULL) {
            char event[32];

            snprintf(event, sizeof(event), "%s", text);
            dom_dispatch_event(node, event);
            JS_FreeCString(ctx, text);
        }
        JS_FreeValue(ctx, prop);
    }
    return JS_TRUE;
}

static JSValue js_node_click(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);

    (void)argc;
    (void)argv;
    if (node == NULL) return JS_FALSE;
    dom_dispatch_event(node, "click");
    return JS_TRUE;
}

static JSValue js_node_get_tag_name(JSContext *ctx, JSValueConst this_val,
                                    int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);

    (void)argc;
    (void)argv;
    return JS_NewString(ctx, node != NULL ? dom_node_qname(node) : "");
}

static JSValue js_node_get_local_name(JSContext *ctx, JSValueConst this_val,
                                      int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);

    (void)argc;
    (void)argv;
    return JS_NewString(ctx, (node != NULL && node->type == DOM_NODE_ELEMENT)
                                 ? node->tag : "");
}

static JSValue js_node_get_ns(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);

    (void)argc;
    (void)argv;
    if (node == NULL || node->tree == NULL) return JS_NewString(ctx, "");
    return JS_NewString(ctx, dom_ns_uri(node->tree, node->ns));
}

static JSValue js_node_get_prefix(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    dom_node_t *node = js_node_of(ctx, this_val);
    const char *qname;
    const char *colon;
    static char prefix[32];

    (void)argc;
    (void)argv;
    prefix[0] = '\0';
    if (node == NULL) return JS_NewString(ctx, "");
    qname = dom_node_qname(node);
    colon = strchr(qname, ':');
    if (colon != NULL) {
        size_t n = (size_t)(colon - qname);

        if (n >= sizeof(prefix)) n = sizeof(prefix) - 1;
        memcpy(prefix, qname, n);
        prefix[n] = '\0';
    }
    return JS_NewString(ctx, prefix);
}

static JSValue js_dom_node_obj(JSContext *ctx, dom_node_t *node)
{
    JSValue obj = JS_NewObjectClass(ctx, (int)s_dom_node_class_id);
    JSAtom atom;

    if (JS_IsException(obj)) return obj;
    JS_SetOpaque(obj, node);
    JS_SetPropertyStr(ctx, obj, "setAttribute",
                      JS_NewCFunction(ctx, js_node_set_attr, "setAttribute", 2));
    JS_SetPropertyStr(ctx, obj, "getAttribute",
                      JS_NewCFunction(ctx, js_node_get_attr, "getAttribute", 1));
    JS_SetPropertyStr(ctx, obj, "addEventListener",
                      JS_NewCFunction(ctx, js_node_add_listener, "addEventListener", 2));
    JS_SetPropertyStr(ctx, obj, "dispatchEvent",
                      JS_NewCFunction(ctx, js_node_dispatch_event, "dispatchEvent", 1));
    JS_SetPropertyStr(ctx, obj, "click",
                      JS_NewCFunction(ctx, js_node_click, "click", 0));
    JS_SetPropertyStr(ctx, obj, "getContext",
                      JS_NewCFunction(ctx, js_node_get_context, "getContext", 1));

    if (node != NULL && strcmp(node->tag, "canvas") == 0) {
        atom = JS_NewAtom(ctx, "width");
        JS_DefinePropertyGetSet(ctx, obj, atom,
                                JS_NewCFunction(ctx, js_node_get_width, "width", 0),
                                JS_NewCFunction(ctx, js_node_set_width, "width", 1),
                                JS_PROP_CONFIGURABLE);
        JS_FreeAtom(ctx, atom);
        atom = JS_NewAtom(ctx, "height");
        JS_DefinePropertyGetSet(ctx, obj, atom,
                                JS_NewCFunction(ctx, js_node_get_height, "height", 0),
                                JS_NewCFunction(ctx, js_node_set_height, "height", 1),
                                JS_PROP_CONFIGURABLE);
        JS_FreeAtom(ctx, atom);
    }

    atom = JS_NewAtom(ctx, "textContent");
    JS_DefinePropertyGetSet(ctx, obj, atom,
                            JS_NewCFunction(ctx, js_node_get_text, "textContent", 0),
                            JS_NewCFunction(ctx, js_node_set_text, "textContent", 1),
                            JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);

    atom = JS_NewAtom(ctx, "innerHTML");
    JS_DefinePropertyGetSet(ctx, obj, atom,
                            JS_NewCFunction(ctx, js_node_get_text, "innerHTML", 0),
                            JS_NewCFunction(ctx, js_node_set_html, "innerHTML", 1),
                            JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);

    atom = JS_NewAtom(ctx, "style");
    JS_DefinePropertyGetSet(ctx, obj, atom,
                            JS_NewCFunction(ctx, js_node_get_style, "style", 0),
                            JS_NewCFunction(ctx, js_node_set_style, "style", 1),
                            JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);

    atom = JS_NewAtom(ctx, "tagName");
    JS_DefinePropertyGetSet(ctx, obj, atom,
                            JS_NewCFunction(ctx, js_node_get_tag_name, "tagName", 0),
                            JS_UNDEFINED, JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);
    atom = JS_NewAtom(ctx, "localName");
    JS_DefinePropertyGetSet(ctx, obj, atom,
                            JS_NewCFunction(ctx, js_node_get_local_name, "localName", 0),
                            JS_UNDEFINED, JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);
    atom = JS_NewAtom(ctx, "namespaceURI");
    JS_DefinePropertyGetSet(ctx, obj, atom,
                            JS_NewCFunction(ctx, js_node_get_ns, "namespaceURI", 0),
                            JS_UNDEFINED, JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);
    atom = JS_NewAtom(ctx, "prefix");
    JS_DefinePropertyGetSet(ctx, obj, atom,
                            JS_NewCFunction(ctx, js_node_get_prefix, "prefix", 0),
                            JS_UNDEFINED, JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);
    return obj;
}

static JSValue js_document_getElementById(JSContext *ctx, JSValueConst this_val,
                                          int argc, JSValueConst *argv);

/* ---- Document wrapper and DOMParser --------------------------------- *
 * DOMParser.parseFromString(text, mimeType) builds a tree with the SAME ONE
 * parser selected by the MIME type: an XML flavour goes to dom_parse_xml()
 * (strict, no tag-soup repair), anything else to the forgiving dom_parse().
 * A malformed XML document returns a document object marked ok=false with the
 * parser reason; it never throws into the page. */

static JSClassID s_dom_doc_class_id;

static void js_dom_doc_finalizer(JSRuntime *rt, JSValue val)
{
    dom_tree_t *tree = (dom_tree_t *)JS_GetOpaque(val, s_dom_doc_class_id);

    (void)rt;
    if (tree != NULL) {
        dom_free(tree);
    }
}

static JSClassDef s_dom_doc_class = {
    "DOMDocument",
    .finalizer = js_dom_doc_finalizer,
};

/** The tree behind a document object: the opaque for a DOMParser document, or
 *  the page's global tree for the global `document` object. */
static dom_tree_t *js_doc_tree_of(JSValueConst this_val)
{
    extern dom_tree_t *g_dom_tree;
    dom_tree_t *tree = (dom_tree_t *)JS_GetOpaque(this_val, s_dom_doc_class_id);

    return tree != NULL ? tree : g_dom_tree;
}

static JSValue js_doc_get_element(JSContext *ctx, JSValueConst this_val,
                                  int argc, JSValueConst *argv)
{
    dom_tree_t *tree = js_doc_tree_of(this_val);

    (void)argc;
    (void)argv;
    if (tree == NULL || tree->root == NULL) return JS_NULL;
    return js_dom_node_obj(ctx, tree->root);
}

static JSValue js_doc_get_body(JSContext *ctx, JSValueConst this_val,
                               int argc, JSValueConst *argv)
{
    dom_tree_t *tree = js_doc_tree_of(this_val);

    (void)argc;
    (void)argv;
    if (tree == NULL || tree->body == NULL) return JS_NULL;
    return js_dom_node_obj(ctx, tree->body);
}

static JSValue js_doc_create_element(JSContext *ctx, JSValueConst this_val,
                                     int argc, JSValueConst *argv)
{
    dom_tree_t *tree = js_doc_tree_of(this_val);
    const char *tag;
    dom_node_t *node;

    (void)argc;
    if (argc < 1 || tree == NULL) return JS_NULL;
    tag = JS_ToCString(ctx, argv[0]);
    if (tag == NULL) return JS_NULL;
    node = dom_node_new(DOM_NODE_ELEMENT);
    if (node != NULL) {
        size_t i;

        for (i = 0; tag[i] != '\0' && i < sizeof(node->tag) - 1; i++) {
            node->tag[i] = (char)tolower((unsigned char)tag[i]);
        }
        node->tag[i] = '\0';
        snprintf(node->qname, sizeof(node->qname), "%s", node->tag);
        node->tree = tree;
    }
    JS_FreeCString(ctx, tag);
    if (node == NULL) return JS_NULL;
    return js_dom_node_obj(ctx, node);
}

static JSValue js_doc_create_element_ns(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv)
{
    dom_tree_t *tree = js_doc_tree_of(this_val);
    const char *ns;
    const char *qname;
    dom_node_t *node;
    char prefix[32];
    char local[48];
    const char *colon;

    (void)argc;
    if (argc < 2 || tree == NULL) return JS_NULL;
    ns = JS_ToCString(ctx, argv[0]);
    qname = JS_ToCString(ctx, argv[1]);
    if (ns == NULL || qname == NULL) {
        if (ns != NULL) JS_FreeCString(ctx, ns);
        if (qname != NULL) JS_FreeCString(ctx, qname);
        return JS_NULL;
    }
    colon = strchr(qname, ':');
    if (colon != NULL) {
        size_t n = (size_t)(colon - qname);

        if (n >= sizeof(prefix)) n = sizeof(prefix) - 1;
        memcpy(prefix, qname, n);
        prefix[n] = '\0';
        snprintf(local, sizeof(local), "%s", colon + 1);
    } else {
        prefix[0] = '\0';
        snprintf(local, sizeof(local), "%s", qname);
    }
    node = dom_node_new(DOM_NODE_ELEMENT);
    if (node != NULL) {
        /* Bound the copies: the DOM fields are fixed-size (tag 32, qname 64)
         * and a longer name is truncated, never overflowed. */
        snprintf(node->tag, sizeof(node->tag), "%.31s", local);
        snprintf(node->qname, sizeof(node->qname), "%.63s", qname);
        node->ns = dom_ns_intern(tree, prefix, ns);
        node->tree = tree;
    }
    JS_FreeCString(ctx, ns);
    JS_FreeCString(ctx, qname);
    if (node == NULL) return JS_NULL;
    return js_dom_node_obj(ctx, node);
}

/** Collect elements whose local name matches @p tag (case-insensitive for the
 *  HTML parser; "*" matches every element). Iterative, bounded by a heap stack
 *  so a deep tree cannot overflow the worker stack. */
static void js_collect_by_tag(dom_tree_t *tree, const char *tag, bool ns_query,
                              const char *local, JSContext *ctx, JSValue arr)
{
    dom_node_t **stack;
    int sp = 0;
    int count = 0;

    if (tree == NULL || tree->root == NULL || tag == NULL) return;
    stack = malloc(2048 * sizeof(*stack));
    if (stack == NULL) return;
    stack[sp++] = tree->root;
    while (sp > 0 && count < 512) {
        dom_node_t *node = stack[--sp];
        dom_node_t *child;

        if (node->type == DOM_NODE_ELEMENT) {
            bool hit;

            if (ns_query) {
                const char *uri = node->tree != NULL
                                      ? dom_ns_uri(node->tree, node->ns) : "";

                hit = (node->ns == 0) ? (uri[0] == '\0')
                                      : (strcmp(uri, tag) == 0);
                if (hit && local[0] != '*') {
                    hit = strcmp(node->tag, local) == 0;
                }
            } else if (tag[0] == '*') {
                hit = true;
            } else {
                hit = strcasecmp(node->tag, tag) == 0;
            }
            if (hit) {
                JSValue wrapped = js_dom_node_obj(ctx, node);

                if (!JS_IsException(wrapped)) {
                    JS_SetPropertyInt64(ctx, arr, count++, wrapped);
                } else {
                    JS_FreeValue(ctx, wrapped);
                }
            }
        }
        for (child = node->first_child;
             child != NULL && sp < 2048;
             child = child->next_sibling) {
            stack[sp++] = child;
        }
    }
    free(stack);
}

static JSValue js_doc_get_by_tag(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    dom_tree_t *tree = js_doc_tree_of(this_val);
    const char *tag;
    JSValue arr;

    (void)argc;
    if (argc < 1) return JS_NewArray(ctx);
    tag = JS_ToCString(ctx, argv[0]);
    if (tag == NULL) return JS_NewArray(ctx);
    arr = JS_NewArray(ctx);
    js_collect_by_tag(tree, tag, false, "", ctx, arr);
    JS_FreeCString(ctx, tag);
    return arr;
}

static JSValue js_doc_get_by_tag_ns(JSContext *ctx, JSValueConst this_val,
                                    int argc, JSValueConst *argv)
{
    dom_tree_t *tree = js_doc_tree_of(this_val);
    const char *ns;
    const char *local;
    char uri[80];
    JSValue arr;

    (void)argc;
    if (argc < 2) return JS_NewArray(ctx);
    ns = JS_ToCString(ctx, argv[0]);
    local = JS_ToCString(ctx, argv[1]);
    if (ns == NULL || local == NULL) {
        if (ns != NULL) JS_FreeCString(ctx, ns);
        if (local != NULL) JS_FreeCString(ctx, local);
        return JS_NewArray(ctx);
    }
    snprintf(uri, sizeof(uri), "%s", ns);
    arr = JS_NewArray(ctx);
    js_collect_by_tag(tree, uri, true, local, ctx, arr);
    JS_FreeCString(ctx, ns);
    JS_FreeCString(ctx, local);
    return arr;
}

static JSValue js_dom_doc_obj(JSContext *ctx, dom_tree_t *tree)
{
    JSValue obj = JS_NewObjectClass(ctx, (int)s_dom_doc_class_id);
    JSAtom atom;

    if (JS_IsException(obj)) return obj;
    JS_SetOpaque(obj, tree);
    atom = JS_NewAtom(ctx, "documentElement");
    JS_DefinePropertyGetSet(ctx, obj, atom,
                            JS_NewCFunction(ctx, js_doc_get_element, "documentElement", 0),
                            JS_UNDEFINED, JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);
    atom = JS_NewAtom(ctx, "body");
    JS_DefinePropertyGetSet(ctx, obj, atom,
                            JS_NewCFunction(ctx, js_doc_get_body, "body", 0),
                            JS_UNDEFINED, JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);
    JS_SetPropertyStr(ctx, obj, "getElementById",
                      JS_NewCFunction(ctx, js_document_getElementById, "getElementById", 1));
    JS_SetPropertyStr(ctx, obj, "createElement",
                      JS_NewCFunction(ctx, js_doc_create_element, "createElement", 1));
    JS_SetPropertyStr(ctx, obj, "createElementNS",
                      JS_NewCFunction(ctx, js_doc_create_element_ns, "createElementNS", 2));
    JS_SetPropertyStr(ctx, obj, "getElementsByTagName",
                      JS_NewCFunction(ctx, js_doc_get_by_tag, "getElementsByTagName", 1));
    JS_SetPropertyStr(ctx, obj, "getElementsByTagNameNS",
                      JS_NewCFunction(ctx, js_doc_get_by_tag_ns, "getElementsByTagNameNS", 2));
    JS_SetPropertyStr(ctx, obj, "ok", JS_TRUE);
    JS_SetPropertyStr(ctx, obj, "reason", JS_NewString(ctx, ""));
    return obj;
}

static JSValue js_dom_parser_parse(JSContext *ctx, JSValueConst this_val,
                                   int argc, JSValueConst *argv)
{
    const char *text;
    const char *mime = NULL;
    dom_tree_t *tree = NULL;
    JSValue doc;
    bool xml = false;

    (void)this_val;
    if (argc < 1) return JS_NULL;
    text = JS_ToCString(ctx, argv[0]);
    if (argc >= 2) {
        mime = JS_ToCString(ctx, argv[1]);
    }
    if (mime != NULL) {
        char lower[64];

        snprintf(lower, sizeof(lower), "%s", mime);
        for (size_t i = 0; lower[i] != '\0'; i++) {
            lower[i] = (char)tolower((unsigned char)lower[i]);
        }
        if (strstr(lower, "xml") != NULL) {
            xml = true;
        }
    }
    if (text != NULL) {
        if (xml) {
            dom_xml_result_t result;

            tree = dom_parse_xml(text, strlen(text), &result);
            if (tree == NULL) {
                doc = js_dom_doc_obj(ctx, NULL);
                JS_SetPropertyStr(ctx, doc, "ok", JS_FALSE);
                JS_SetPropertyStr(ctx, doc, "reason",
                                  JS_NewString(ctx, result.reason[0] != '\0'
                                                       ? result.reason
                                                       : "xml not well-formed"));
                JS_FreeCString(ctx, text);
                if (mime != NULL) JS_FreeCString(ctx, mime);
                return doc;
            }
        } else {
            tree = dom_parse(text);
        }
    }
    JS_FreeCString(ctx, text);
    if (mime != NULL) JS_FreeCString(ctx, mime);
    doc = js_dom_doc_obj(ctx, tree);
    if (tree == NULL) {
        JS_SetPropertyStr(ctx, doc, "ok", JS_FALSE);
        JS_SetPropertyStr(ctx, doc, "reason", JS_NewString(ctx, "parse failed"));
    }
    return doc;
}

static JSValue js_dom_parser_ctor(JSContext *ctx, JSValueConst new_target,
                                  int argc, JSValueConst *argv)
{
    JSValue obj = JS_NewObject(ctx);

    (void)new_target;
    (void)argc;
    (void)argv;
    if (JS_IsException(obj)) return obj;
    JS_SetPropertyStr(ctx, obj, "parseFromString",
                      JS_NewCFunction(ctx, js_dom_parser_parse, "parseFromString", 2));
    return obj;
}

static JSValue js_document_getElementById(JSContext *ctx, JSValueConst this_val,
                                          int argc, JSValueConst *argv)
{
    extern dom_tree_t *g_dom_tree;
    dom_tree_t *tree = (dom_tree_t *)JS_GetOpaque(this_val, s_dom_doc_class_id);
    const char *id;
    dom_node_t *node;

    (void)this_val;
    if (argc < 1) return JS_NULL;
    if (tree == NULL) {
        tree = g_dom_tree;   /* the page's global `document` object */
    }
    id = JS_ToCString(ctx, argv[0]);
    if (id == NULL) return JS_NULL;
    node = tree ? dom_find_by_id(tree, id) : NULL;
    JS_FreeCString(ctx, id);
    if (node == NULL) return JS_NULL;
    return js_dom_node_obj(ctx, node);
}

static JSValue js_document_body(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    extern dom_tree_t *g_dom_tree;

    (void)this_val;
    (void)argc;
    (void)argv;
    if (g_dom_tree == NULL || g_dom_tree->body == NULL) return JS_NULL;
    return js_dom_node_obj(ctx, g_dom_tree->body);
}

static JSValue js_document_write(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    extern dom_tree_t *g_dom_tree;
    const char *text;

    (void)this_val;
    if (argc < 1 || g_dom_tree == NULL || g_dom_tree->body == NULL) {
        return JS_UNDEFINED;
    }
    text = JS_ToCString(ctx, argv[0]);
    if (text != NULL) {
        dom_node_t *t = dom_node_new(DOM_NODE_TEXT);
        if (t != NULL) {
            snprintf(t->text, sizeof(t->text), "%s", text);
            dom_node_append_child(g_dom_tree->body, t);
        }
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

static JSValue js_document_title(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    extern dom_tree_t *g_dom_tree;

    (void)this_val;
    (void)argc;
    (void)argv;
    return JS_NewString(ctx, (g_dom_tree != NULL && g_dom_tree->title[0])
                                 ? g_dom_tree->title : "");
}

static JSValue js_document_set_title(JSContext *ctx, JSValueConst this_val,
                                     int argc, JSValueConst *argv)
{
    extern dom_tree_t *g_dom_tree;
    const char *text;

    (void)this_val;
    if (argc < 1 || g_dom_tree == NULL) return JS_UNDEFINED;
    text = JS_ToCString(ctx, argv[0]);
    if (text != NULL) {
        snprintf(g_dom_tree->title, sizeof(g_dom_tree->title), "%s", text);
        JS_FreeCString(ctx, text);
    }
    return JS_UNDEFINED;
}

static JSValue js_console_log(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv)
{
    (void)this_val;
    shell_transcript_appendf("[console] ");
    for (int i = 0; i < argc; i++) {
        const char *text = JS_ToCString(ctx, argv[i]);

        if (text != NULL) {
            shell_transcript_appendf("%s%s", i > 0 ? " " : "", text);
            JS_FreeCString(ctx, text);
        }
    }
    shell_transcript_appendf("\n");
    return JS_UNDEFINED;
}

/* ---- console levels: diagnostics go to the transcript, never the page --- */

static JSValue js_noop_event(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv)
{
    (void)ctx; (void)this_val; (void)argc; (void)argv;
    return JS_UNDEFINED;
}

static JSValue js_console_level(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv, const char *prefix)
{
    (void)this_val;
    shell_transcript_appendf("%s", prefix);
    for (int i = 0; i < argc; i++) {
        const char *text = JS_ToCString(ctx, argv[i]);

        if (text != NULL) {
            shell_transcript_appendf("%s%s", i > 0 ? " " : "", text);
            JS_FreeCString(ctx, text);
        }
    }
    shell_transcript_appendf("\n");
    return JS_UNDEFINED;
}

static JSValue js_console_warn(JSContext *ctx, JSValueConst this_val,
                                int argc, JSValueConst *argv)
{
    return js_console_level(ctx, this_val, argc, argv, "[warn] ");
}

static JSValue js_console_error(JSContext *ctx, JSValueConst this_val,
                                 int argc, JSValueConst *argv)
{
    return js_console_level(ctx, this_val, argc, argv, "[error] ");
}

/* ---- Event dispatch: document + node listeners on the one runtime ------ */

static JSValue js_event_object(JSContext *ctx, const char *type,
                               const char *target_id)
{
    JSValue object = JS_NewObject(ctx);

    JS_SetPropertyStr(ctx, object, "type", JS_NewString(ctx, type != NULL ? type : ""));
    {
        JSValue target = JS_NewObject(ctx);

        JS_SetPropertyStr(ctx, target, "id", JS_NewString(ctx, target_id != NULL ? target_id : ""));
        JS_SetPropertyStr(ctx, object, "target", target);
    }
    JS_SetPropertyStr(ctx, object, "preventDefault",
                      JS_NewCFunction(ctx, js_noop_event, "preventDefault", 0));
    JS_SetPropertyStr(ctx, object, "stopPropagation",
                      JS_NewCFunction(ctx, js_noop_event, "stopPropagation", 0));
    return object;
}

static void js_doc_dispatch(JSContext *ctx, const char *event,
                            dom_node_t *node)
{
    for (int i = 0; i < JS_DOM_DOC_LISTENERS; i++) {
        js_doc_listener_t *listener = &s_doc_listeners[i];
        JSValue evt;
        JSValue result;

        if (!listener->active || listener->ctx != ctx ||
            strcmp(listener->event, event) != 0) {
            continue;
        }
        evt = js_event_object(ctx, event, node != NULL ? node->id : "");
        result = JS_Call(ctx, listener->callback, JS_UNDEFINED, 1, &evt);
        JS_FreeValue(ctx, evt);
        if (JS_IsException(result)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
        }
        JS_FreeValue(ctx, result);
    }
}

void js_dom_clear_page_state(void)
{
    for (int i = 0; i < JS_DOM_DOC_LISTENERS; i++) {
        if (s_doc_listeners[i].active) {
            JS_FreeValue(s_doc_listeners[i].ctx, s_doc_listeners[i].callback);
        }
        memset(&s_doc_listeners[i], 0, sizeof(s_doc_listeners[i]));
    }
}

/** The one DOM event hook, registered by js_dom_bindings_register(). */
static void js_dom_event_hook(void *ctx, dom_node_t *node, const char *event,
                              const char *handler)
{
    JSContext *js = (JSContext *)ctx;
    char result[128];

    if (js == NULL || event == NULL) return;
    /* dom_dispatch_event now calls the ONE hook once per event, passing the
     * inline handler when present. Run it, then give document listeners their
     * single bubbling dispatch on the same call. */
    if (handler != NULL && handler[0] != '\0') {
        (void)jsengine_eval_event(handler, event, node != NULL ? node->id : "",
                                  result, sizeof(result));
    }
    js_doc_dispatch(js, event, node);
}

static JSValue js_document_add_listener(JSContext *ctx, JSValueConst this_val,
                                        int argc, JSValueConst *argv)
{
    const char *event;

    (void)this_val;
    if (argc < 2 || !JS_IsFunction(ctx, argv[1])) return JS_UNDEFINED;
    event = JS_ToCString(ctx, argv[0]);
    if (event == NULL) return JS_UNDEFINED;
    for (int i = 0; i < JS_DOM_DOC_LISTENERS; i++) {
        js_doc_listener_t *listener = &s_doc_listeners[i];

        if (listener->active && listener->ctx == ctx &&
            strcmp(listener->event, event) == 0) {
            JS_FreeValue(ctx, listener->callback);
            listener->callback = JS_DupValue(ctx, argv[1]);
            JS_FreeCString(ctx, event);
            return JS_UNDEFINED;
        }
        if (!listener->active) {
            snprintf(listener->event, sizeof(listener->event), "%s", event);
            listener->ctx = ctx;
            listener->callback = JS_DupValue(ctx, argv[1]);
            listener->active = true;
            break;
        }
    }
    JS_FreeCString(ctx, event);
    return JS_UNDEFINED;
}

static JSValue js_document_dispatch_event(JSContext *ctx, JSValueConst this_val,
                                          int argc, JSValueConst *argv)
{
    (void)this_val;
    if (argc < 1 || !JS_IsObject(argv[0])) return JS_FALSE;
    {
        JSValue prop = JS_GetPropertyStr(ctx, argv[0], "type");
        const char *text = JS_ToCString(ctx, prop);

        if (text != NULL) {
            char event[32];

            snprintf(event, sizeof(event), "%s", text);
            js_doc_dispatch(ctx, event, g_dom_tree != NULL ? g_dom_tree->body : NULL);
            JS_FreeCString(ctx, text);
        }
        JS_FreeValue(ctx, prop);
    }
    return JS_TRUE;
}

static JSValue js_make_event(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv)
{
    char type[32] = { 0 };

    (void)this_val;
    if (argc >= 1) {
        const char *text = JS_ToCString(ctx, argv[0]);

        if (text != NULL) {
            snprintf(type, sizeof(type), "%s", text);
            JS_FreeCString(ctx, text);
        }
    }
    return js_event_object(ctx, type, "");
}

void js_dom_bindings_register(JSContext *ctx, struct dom_tree *tree)
{
    JSValue global;
    JSValue document;
    JSAtom atom;

    (void)tree;
    if (s_dom_node_class_id == 0) {
        JS_NewClassID(&s_dom_node_class_id);
    }
    if (!JS_IsRegisteredClass(JS_GetRuntime(ctx), s_dom_node_class_id)) {
        JS_NewClass(JS_GetRuntime(ctx), s_dom_node_class_id, &s_dom_node_class);
    }
    if (s_dom_doc_class_id == 0) {
        JS_NewClassID(&s_dom_doc_class_id);
    }
    if (!JS_IsRegisteredClass(JS_GetRuntime(ctx), s_dom_doc_class_id)) {
        JS_NewClass(JS_GetRuntime(ctx), s_dom_doc_class_id, &s_dom_doc_class);
    }

    global = JS_GetGlobalObject(ctx);
    document = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, document, "getElementById",
                      JS_NewCFunction(ctx, js_document_getElementById, "getElementById", 1));
    JS_SetPropertyStr(ctx, document, "createElement",
                      JS_NewCFunction(ctx, js_doc_create_element, "createElement", 1));
    JS_SetPropertyStr(ctx, document, "createElementNS",
                      JS_NewCFunction(ctx, js_doc_create_element_ns, "createElementNS", 2));
    JS_SetPropertyStr(ctx, document, "getElementsByTagName",
                      JS_NewCFunction(ctx, js_doc_get_by_tag, "getElementsByTagName", 1));
    JS_SetPropertyStr(ctx, document, "getElementsByTagNameNS",
                      JS_NewCFunction(ctx, js_doc_get_by_tag_ns, "getElementsByTagNameNS", 2));
    JS_SetPropertyStr(ctx, document, "write",
                      JS_NewCFunction(ctx, js_document_write, "write", 1));
    JS_SetPropertyStr(ctx, document, "addEventListener",
                      JS_NewCFunction(ctx, js_document_add_listener, "addEventListener", 2));
    JS_SetPropertyStr(ctx, document, "dispatchEvent",
                      JS_NewCFunction(ctx, js_document_dispatch_event, "dispatchEvent", 1));
    atom = JS_NewAtom(ctx, "body");
    JS_DefinePropertyGetSet(ctx, document, atom,
                            JS_NewCFunction(ctx, js_document_body, "body", 0),
                            JS_UNDEFINED, JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);
    atom = JS_NewAtom(ctx, "title");
    JS_DefinePropertyGetSet(ctx, document, atom,
                            JS_NewCFunction(ctx, js_document_title, "title", 0),
                            JS_NewCFunction(ctx, js_document_set_title, "title", 1),
                            JS_PROP_CONFIGURABLE);
    JS_FreeAtom(ctx, atom);
    JS_SetPropertyStr(ctx, global, "document", document);

    {
        JSValue console = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, console, "log",
                          JS_NewCFunction(ctx, js_console_log, "log", 1));
        JS_SetPropertyStr(ctx, console, "warn",
                          JS_NewCFunction(ctx, js_console_warn, "warn", 1));
        JS_SetPropertyStr(ctx, console, "error",
                          JS_NewCFunction(ctx, js_console_error, "error", 1));
        JS_SetPropertyStr(ctx, console, "info",
                          JS_NewCFunction(ctx, js_console_log, "info", 1));
        JS_SetPropertyStr(ctx, global, "console", console);
    }
    JS_SetPropertyStr(ctx, global, "Event",
                      JS_NewCFunction(ctx, js_make_event, "Event", 1));
    JS_SetPropertyStr(ctx, global, "DOMParser",
                      JS_NewCFunction(ctx, js_dom_parser_ctor, "DOMParser", 0));
    /* `fetch` is installed by the hardware tier (Promise-based transport) or
     * by the host gate's fixture-backed hook, never here. A synchronous DOM
     * fetch used to shadow the Promise one and lose `.then()`. */
    /* The DOM dispatches through this one hook; QuickJS stays private to
     * jsengine/js_dom, and no other component learns about JS values. */
    dom_set_event_hook(js_dom_event_hook, ctx);
    js_dom_clear_page_state();
    JS_FreeValue(ctx, global);
}
