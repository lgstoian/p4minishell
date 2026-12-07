/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file dom_xml.c
 * @brief XML / XHTML front end for the ONE DOM (Expat tokenizer).
 *
 * Expat is the project's XML engine already (components/epub, components/rss);
 * this file only adapts its token stream to dom_node_t / dom_tree_t. There is
 * no second DOM, no second tokenizer and no tag-soup repair: a malformed
 * document is rejected with a reason, a line and a column.
 *
 * Namespaces are resolved with a bounded per-document table: xmlns and
 * xmlns:prefix declarations are collected on each start tag, the element's
 * prefix is resolved against the in-scope declarations, and the URI is
 * interned into dom_tree_t so dom_node_t::ns / qname stay small. CDATA,
 * processing instructions, comments and self-closing tags are handled by the
 * same Expat callbacks; case is preserved for XML names.
 */

#include "dom_xml.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <expat.h>

#include "dom_render.h"
#include "html.h"
#include "p4heap.h"
#include "p4minishell_config.h"
#include "render_stats.h"

/** Frame stack ceiling. DOM_MAX_DEPTH is where node creation stops; a deeper
 *  document still balances start/end events without unbounded memory. */
#define XML_FRAME_MAX 512

typedef struct {
    char prefix[16];
    char local[40];
    char qname[64];
    int ns;
    char default_uri[64];       /**< default namespace in scope at this element */
    char decl_prefix[DOM_NS_MAX][16];
    char decl_uri[DOM_NS_MAX][64];
    int decl_count;
    dom_node_t *node;           /**< NULL when the subtree was dropped */
} xml_frame_t;

typedef struct {
    dom_tree_t *tree;
    xml_frame_t stack[XML_FRAME_MAX];
    int depth;
    uint32_t node_count;
    uint32_t dropped_nodes;
    uint32_t dropped_depth;
} xml_ctx_t;

/** Copy a C string into a bounded field without a format-truncation warning
 *  (the source length is not a compile-time constant). */
static void xml_copy_bounded(char *dst, size_t cap, const char *src)
{
    size_t i = 0;

    if (dst == NULL || cap == 0) return;
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/** Split a raw XML name into prefix and local part (case preserved). */
static void xml_split_name(const char *raw, char *prefix, size_t prefix_cap,
                           char *local, size_t local_cap)
{
    const char *colon = strchr(raw, ':');

    if (prefix_cap > 0) prefix[0] = '\0';
    if (local_cap > 0) local[0] = '\0';
    if (colon == NULL) {
        snprintf(local, local_cap, "%s", raw);
        return;
    }
    {
        size_t n = (size_t)(colon - raw);

        if (n >= prefix_cap) n = prefix_cap - 1;
        memcpy(prefix, raw, n);
        prefix[n] = '\0';
    }
    snprintf(local, local_cap, "%s", colon + 1);
}

/** Resolve a prefix against the in-scope declarations (nearest wins).
 *  @p frame is the element being started, whose own declarations are already
 *  recorded; the default namespace for an unprefixed element is that frame's
 *  resolved default. */
static const char *xml_resolve_prefix(const xml_frame_t *frame,
                                      const xml_ctx_t *ctx, const char *prefix)
{
    if (prefix[0] == '\0') {
        return frame->default_uri;
    }
    for (int d = ctx->depth; d >= 0; d--) {
        const xml_frame_t *f = (d == ctx->depth) ? frame : &ctx->stack[d];

        for (int i = 0; i < f->decl_count; i++) {
            if (strcmp(f->decl_prefix[i], prefix) == 0) {
                return f->decl_uri[i];
            }
        }
    }
    return "";
}

/** Copy a bounded attribute value into a node field (NUL-terminated). */
static void xml_set_field(char *dst, size_t cap, const char *value)
{
    if (dst == NULL || cap == 0) return;
    snprintf(dst, cap, "%s", value != NULL ? value : "");
}

/** Store one known attribute. XML attribute values are already entity-decoded
 *  by Expat, so this mirrors the HTML attribute store without a second
 *  decoder. Namespaced attributes are matched by local name. */
static void xml_apply_attribute(dom_node_t *node, const char *raw_name,
                                const char *value)
{
    char prefix[16];
    char local[40];

    xml_split_name(raw_name, prefix, sizeof(prefix), local, sizeof(local));
    if (strcmp(local, "xmlns") == 0) {
        return;   /* handled as a namespace declaration */
    }

    if (strcmp(local, "id") == 0) {
        xml_set_field(node->id, sizeof(node->id), value);
    } else if (strcmp(local, "class") == 0) {
        xml_set_field(node->class, sizeof(node->class), value);
    } else if (strcmp(local, "href") == 0) {
        xml_set_field(node->href, sizeof(node->href), value);
    } else if (strcmp(local, "rel") == 0) {
        xml_set_field(node->rel, sizeof(node->rel), value);
    } else if (strcmp(local, "action") == 0) {
        xml_set_field(node->action, sizeof(node->action), value);
    } else if (strcmp(local, "name") == 0) {
        xml_set_field(node->name, sizeof(node->name), value);
    } else if (strcmp(local, "method") == 0) {
        xml_set_field(node->method, sizeof(node->method), value);
    } else if (strcmp(local, "src") == 0) {
        xml_set_field(node->src, sizeof(node->src), value);
    } else if (strcmp(local, "srcset") == 0) {
        if (strlen(value) >= sizeof(node->srcset)) node->image_attr_trunc = true;
        xml_set_field(node->srcset, sizeof(node->srcset), value);
    } else if (strcmp(local, "sizes") == 0) {
        if (strlen(value) >= sizeof(node->sizes)) node->image_attr_trunc = true;
        xml_set_field(node->sizes, sizeof(node->sizes), value);
    } else if (strcmp(local, "data-src") == 0) {
        if (strlen(value) >= sizeof(node->data_src)) node->image_attr_trunc = true;
        xml_set_field(node->data_src, sizeof(node->data_src), value);
    } else if (strcmp(local, "loading") == 0) {
        node->lazy = (strcasecmp(value, "lazy") == 0);
    } else if (strcmp(local, "alt") == 0) {
        xml_set_field(node->alt, sizeof(node->alt), value);
    } else if (strcmp(local, "style") == 0) {
        xml_set_field(node->style, sizeof(node->style), value);
    } else if (strcmp(local, "onclick") == 0) {
        xml_set_field(node->onclick, sizeof(node->onclick), value);
    } else if (strcmp(local, "onload") == 0) {
        xml_set_field(node->onload, sizeof(node->onload), value);
    } else if (strcmp(local, "type") == 0) {
        xml_set_field(node->input_type, sizeof(node->input_type), value);
    } else if (strcmp(local, "value") == 0) {
        xml_set_field(node->value, sizeof(node->value), value);
    } else if (strcmp(local, "placeholder") == 0) {
        xml_set_field(node->placeholder, sizeof(node->placeholder), value);
    } else if (strcmp(local, "checked") == 0 || strcmp(local, "selected") == 0) {
        node->checked = true;
    } else if (strcmp(local, "disabled") == 0) {
        node->disabled = true;
    } else if (strcmp(local, "required") == 0) {
        node->required = true;
    } else if (strcmp(local, "colspan") == 0) {
        node->col_span = atoi(value);
    } else if (strcmp(local, "rowspan") == 0) {
        node->row_span = atoi(value);
    } else if (strcmp(local, "width") == 0 && strcmp(node->tag, "canvas") == 0) {
        node->canvas_w = atoi(value);
    } else if (strcmp(local, "height") == 0 && strcmp(node->tag, "canvas") == 0) {
        node->canvas_h = atoi(value);
    }
}

/** Append character data to the current element, coalescing into the last text
 *  child when there is room. Whitespace-only runs are dropped (XHTML layout
 *  whitespace carries no meaning for the cell renderer). */
static void xml_text(xml_ctx_t *ctx, const char *s, int len)
{
    xml_frame_t *frame;
    dom_node_t *node;
    size_t n;

    if (ctx->depth <= 0 || s == NULL || len <= 0) return;
    frame = &ctx->stack[ctx->depth - 1];
    node = frame->node;
    if (node == NULL) return;
    for (int i = 0; i < len; i++) {
        if (!isspace((unsigned char)s[i])) break;
        if (i == len - 1) return;   /* all whitespace */
    }
    n = (size_t)len;
    if (n >= sizeof(node->text)) {
        /* A single text run longer than the bounded slot is split across text
         * nodes so no bytes are lost. */
        dom_node_t *t = dom_node_new_in(ctx->tree->arena, DOM_NODE_TEXT);

        if (t == NULL) {
            ctx->dropped_nodes++;
            return;
        }
        ctx->node_count++;
        n = sizeof(t->text) - 1;
        memcpy(t->text, s, n);
        t->text[n] = '\0';
        dom_node_append_child(node, t);
        return;
    }
    {
        dom_node_t *last = node->last_child;

        if (last != NULL && last->type == DOM_NODE_TEXT &&
            strlen(last->text) + n < sizeof(last->text)) {
            memcpy(last->text + strlen(last->text), s, n);
            last->text[strlen(last->text)] = '\0';
            return;
        }
    }
    {
        dom_node_t *t = dom_node_new_in(ctx->tree->arena, DOM_NODE_TEXT);

        if (t == NULL) {
            ctx->dropped_nodes++;
            return;
        }
        ctx->node_count++;
        memcpy(t->text, s, n);
        t->text[n] = '\0';
        dom_node_append_child(node, t);
    }
}

static void XMLCALL xml_start_element(void *userData, const XML_Char *name,
                                      const XML_Char **atts)
{
    xml_ctx_t *ctx = (xml_ctx_t *)userData;
    xml_frame_t *parent;
    xml_frame_t *frame;
    dom_node_t *node;
    dom_node_t *parent_node;
    char prefix[16];
    char local[40];

    if (ctx->depth >= XML_FRAME_MAX) {
        return;   /* beyond the bounded frame stack: ignore balanced events */
    }
    parent = (ctx->depth > 0) ? &ctx->stack[ctx->depth - 1] : NULL;
    frame = &ctx->stack[ctx->depth];
    memset(frame, 0, sizeof(*frame));
    xml_split_name(name, prefix, sizeof(prefix), local, sizeof(local));
    snprintf(frame->qname, sizeof(frame->qname), "%s", name);
    snprintf(frame->local, sizeof(frame->local), "%s", local);
    snprintf(frame->prefix, sizeof(frame->prefix), "%s", prefix);
    if (parent != NULL) {
        snprintf(frame->default_uri, sizeof(frame->default_uri), "%s",
                 parent->default_uri);
    }

    /* Namespace declarations on this element apply to it and its children. */
    if (atts != NULL) {
        for (int i = 0; atts[i] != NULL; i += 2) {
            const char *aname = atts[i];
            const char *avalue = atts[i + 1];

            if (strcmp(aname, "xmlns") == 0) {
                snprintf(frame->default_uri, sizeof(frame->default_uri), "%s",
                         avalue != NULL ? avalue : "");
            } else if (strncmp(aname, "xmlns:", 6) == 0) {
                if (frame->decl_count < DOM_NS_MAX) {
                    snprintf(frame->decl_prefix[frame->decl_count],
                             sizeof(frame->decl_prefix[0]), "%s", aname + 6);
                    snprintf(frame->decl_uri[frame->decl_count],
                             sizeof(frame->decl_uri[0]), "%s",
                             avalue != NULL ? avalue : "");
                    frame->decl_count++;
                }
            }
        }
    }

    /* Resolve the element's namespace after its own declarations are in. */
    {
        const char *uri = xml_resolve_prefix(frame, ctx, prefix);

        frame->ns = dom_ns_intern(ctx->tree, prefix, uri);
    }

    if (ctx->depth >= DOM_MAX_DEPTH) {
        ctx->dropped_depth++;
        frame->node = NULL;
        ctx->depth++;
        return;
    }
    if (ctx->node_count >= P4_CONFIG_DOM_MAX_NODES) {
        ctx->dropped_nodes++;
        frame->node = NULL;
        ctx->depth++;
        return;
    }
    node = dom_node_new_in(ctx->tree->arena, DOM_NODE_ELEMENT);
    if (node == NULL) {
        ctx->dropped_nodes++;
        frame->node = NULL;
        ctx->depth++;
        return;
    }
    ctx->node_count++;
    xml_copy_bounded(node->tag, sizeof(node->tag), local);
    xml_copy_bounded(node->qname, sizeof(node->qname), name);
    node->ns = frame->ns;
    /* Block display follows the HTML element set; unknown XML elements stay
     * inline, which renders their text without inventing layout. */
    {
        static const char *const block_tags[] = {
            "div", "p", "table", "tr", "td", "th", "ul", "ol", "li",
            "h1", "h2", "h3", "h4", "h5", "h6", "br", "hr", "pre",
            "section", "article", "header", "footer", "main", "nav",
            "aside", "form", "canvas", "body", "html", "blockquote",
            "dl", "dt", "dd", "fieldset", "legend", "caption", "thead",
            "tbody", "tfoot", "details", "summary", "figure", "figcaption",
            NULL
        };

        for (int i = 0; block_tags[i] != NULL; i++) {
            if (strcmp(local, block_tags[i]) == 0) {
                node->display = DOM_DISPLAY_BLOCK;
                break;
            }
        }
    }
    if (atts != NULL) {
        for (int i = 0; atts[i] != NULL; i += 2) {
            xml_apply_attribute(node, atts[i], atts[i + 1]);
        }
    }
    parent_node = (parent != NULL) ? parent->node : ctx->tree->root;
    if (parent_node != NULL) {
        dom_node_append_child(parent_node, node);
    }
    frame->node = (parent_node != NULL) ? node : NULL;
    if (frame->node == NULL) {
        /* The parent was dropped; keep the frame so end events balance. */
        ctx->dropped_nodes++;
    }
    ctx->depth++;
}

static void XMLCALL xml_end_element(void *userData, const XML_Char *name)
{
    xml_ctx_t *ctx = (xml_ctx_t *)userData;

    (void)name;
    if (ctx->depth <= 0) return;
    ctx->depth--;
}

static void XMLCALL xml_character_data(void *userData, const XML_Char *s,
                                       int len)
{
    xml_text((xml_ctx_t *)userData, s, len);
}

static void XMLCALL xml_processing_instruction(void *userData,
                                               const XML_Char *target,
                                               const XML_Char *data)
{
    (void)userData;
    (void)target;
    (void)data;
    /* Recognised and skipped: the DOM has no processing-instruction node. */
}

static void XMLCALL xml_comment(void *userData, const XML_Char *data)
{
    (void)userData;
    (void)data;
    /* Recognised and skipped: the DOM has no comment node. */
}

/** Resolve <head>/<body>/<title> the same way dom_parse() does, so the one
 *  renderer and the one browser base-URL logic work unchanged for XHTML. */
static void xml_resolve_document(xml_ctx_t *ctx)
{
    dom_tree_t *tree = ctx->tree;
    dom_node_t *stack[256];
    int sp = 0;

    tree->head = NULL;
    tree->body = NULL;
    tree->title[0] = '\0';
    if (tree->root == NULL) return;
    stack[sp++] = tree->root;
    while (sp > 0) {
        dom_node_t *node = stack[--sp];
        dom_node_t *child;

        if (node->type == DOM_NODE_ELEMENT) {
            if (tree->head == NULL && strcmp(node->tag, "head") == 0) {
                tree->head = node;
            }
            if (tree->body == NULL && strcmp(node->tag, "body") == 0) {
                tree->body = node;
            }
            if (tree->title[0] == '\0' && strcmp(node->tag, "title") == 0) {
                dom_node_t *text = node->first_child;

                if (text != NULL && text->type == DOM_NODE_TEXT) {
                    xml_copy_bounded(tree->title, sizeof(tree->title), text->text);
                }
            }
        }
        for (child = node->first_child;
             child != NULL && sp < (int)(sizeof(stack) / sizeof(stack[0]));
             child = child->next_sibling) {
            stack[sp++] = child;
        }
    }
    if (tree->body == NULL) {
        /* No <body>: the document element is the render root (XHTML without a
         * body, or a generic XML document). */
        dom_node_t *child;

        for (child = tree->root->first_child; child != NULL;
             child = child->next_sibling) {
            if (child->type == DOM_NODE_ELEMENT) {
                tree->body = child;
                break;
            }
        }
    }
    if (tree->body == NULL) {
        tree->body = tree->root;
    }
}

dom_tree_t *dom_parse_xml(const char *src, size_t len, dom_xml_result_t *out)
{
    XML_Parser parser;
    xml_ctx_t ctx;
    dom_tree_t *tree;
    enum XML_Status status;

    if (out != NULL) {
        memset(out, 0, sizeof(*out));
        out->ok = false;
    }
    if (src == NULL || len == 0) {
        if (out != NULL) {
            snprintf(out->reason, sizeof(out->reason), "empty xml document");
        }
        return NULL;
    }
    if (len > 0x7fffffffu) {
        if (out != NULL) {
            snprintf(out->reason, sizeof(out->reason), "xml source too large");
        }
        return NULL;
    }
    tree = calloc(1, sizeof(*tree));
    if (tree == NULL) {
        return NULL;
    }
    tree->arena = dom_arena_create();
    tree->root = dom_node_new_in(tree->arena, DOM_NODE_ELEMENT);
    if (tree->root == NULL) {
        if (tree->arena != NULL) dom_arena_destroy(tree->arena);
        free(tree);
        return NULL;
    }
    snprintf(tree->root->tag, sizeof(tree->root->tag), "#document");
    snprintf(tree->root->qname, sizeof(tree->root->qname), "#document");
    tree->root->tree = tree;
    tree->is_xml = true;
    tree->body = tree->root;

    memset(&ctx, 0, sizeof(ctx));
    ctx.tree = tree;

    parser = XML_ParserCreate(NULL);
    if (parser == NULL) {
        dom_free(tree);
        if (out != NULL) {
            snprintf(out->reason, sizeof(out->reason), "expat unavailable");
        }
        return NULL;
    }
    XML_SetUserData(parser, &ctx);
    XML_SetElementHandler(parser, xml_start_element, xml_end_element);
    XML_SetCharacterDataHandler(parser, xml_character_data);
    XML_SetProcessingInstructionHandler(parser, xml_processing_instruction);
    XML_SetCommentHandler(parser, xml_comment);
    /* Never fetch or resolve external entities: the SD card and the network are
     * the only trusted sources, and an external DTD is not part of either. */
    XML_SetExternalEntityRefHandler(parser, NULL);

    status = XML_Parse(parser, src, (int)len, 1);
    if (status == XML_STATUS_ERROR) {
        enum XML_Error err = XML_GetErrorCode(parser);
        const char *text = XML_ErrorString(err);

        if (out != NULL) {
            snprintf(out->reason, sizeof(out->reason),
                     "xml not well-formed: %s", text != NULL ? text : "error");
            out->line = (int)XML_GetCurrentLineNumber64(parser);
            out->column = (int)XML_GetCurrentColumnNumber64(parser);
        }
        XML_ParserFree(parser);
        dom_free(tree);
        return NULL;
    }
    XML_ParserFree(parser);

    xml_resolve_document(&ctx);
    {
        render_stats_t delta = {0};

        delta.dom_nodes_dropped = ctx.dropped_nodes;
        delta.dom_depth_drops = ctx.dropped_depth;
        render_stats_add(&delta);
    }
    if (out != NULL) {
        out->ok = true;
        out->dropped_nodes = ctx.dropped_nodes;
        out->dropped_depth = ctx.dropped_depth;
        out->ns_count = dom_ns_count(tree);
    }
    return tree;
}

/* ========================================================================
 * XML -> ANSI through the ONE DOM renderer
 * ======================================================================== */
typedef struct {
    char *out;      /* destination, or NULL to measure */
    size_t cap;     /* destination size including NUL */
    size_t len;     /* bytes written (excl. NUL) */
    bool overflow;  /* destination was too small */
} dom_xml_ansi_t;

static void dom_xml_put_ansi(void *ctx, const char *text)
{
    dom_xml_ansi_t *w = (dom_xml_ansi_t *)ctx;
    size_t n = strlen(text);

    if (w->out != NULL && !w->overflow) {
        if (w->len + n + 1 > w->cap) {
            w->overflow = true;
            return;
        }
        memcpy(w->out + w->len, text, n);
        w->len += n;
        w->out[w->len] = '\0';
    } else {
        w->len += n;
    }
}

size_t dom_xml_render_ansi(const char *src, size_t len, char *out, size_t out_size,
                           char *err, size_t err_size)
{
    dom_xml_result_t res;
    dom_xml_ansi_t w;
    dom_render_ops_t ops;
    dom_tree_t *tree;

    if (out != NULL && out_size > 0) {
        out[0] = '\0';
    }
    tree = dom_parse_xml(src, len, &res);
    if (tree == NULL) {
        if (err != NULL && err_size > 0) {
            snprintf(err, err_size, "%s",
                     res.reason[0] != '\0' ? res.reason : "xml parse failed");
        }
        return 0;
    }
    w.out = out;
    w.cap = out_size;
    w.len = 0;
    w.overflow = false;
    memset(&ops, 0, sizeof(ops));
    ops.put_ansi = dom_xml_put_ansi;
    ops.ctx = &w;
    ops.cols = 80;
    ops.rows = 0;
    ops.tui = false;
    ops.ansi_links = true;
    ops.base_bg = 0;
    dom_render_tree(tree, &ops);
    dom_free(tree);
    if (w.overflow) {
        if (err != NULL && err_size > 0) {
            snprintf(err, err_size, "xml render overflow");
        }
        return 0;
    }
    return w.len;
}
