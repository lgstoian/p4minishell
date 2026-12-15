/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file dom.h
 * @brief The one DOM tree and node attribute store for HTML pages.
 *
 * Attributes are parsed into these bounded node fields; responsive image
 * candidates (srcset/sizes/data-src/loading) live here and are selected by
 * the pure helpers in dom_image.h. Bounded-drop counters are reported by
 * render_stats.h. No second parser or renderer is introduced.
 */
#ifndef P4MINISHELL_DOM_H
#define P4MINISHELL_DOM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dom_arena.h"
#include "css_color.h"

typedef enum {
    DOM_NODE_ELEMENT,
    DOM_NODE_TEXT,
} dom_node_type_t;

typedef enum {
    DOM_DISPLAY_BLOCK,
    DOM_DISPLAY_INLINE,
    DOM_DISPLAY_NONE,
    DOM_DISPLAY_GRID,    /* CSS grid subset, mapped to the 80-column cell grid */
    DOM_DISPLAY_FLEX,    /* inline flow subset */
} dom_display_t;

/** Bounded namespace table size (prefix + URI pairs). A page that declares
 *  more namespaces than this keeps parsing; the surplus namespaces resolve to
 *  id 0 and the drop is reported. Proposed config macro:
 *  P4_CONFIG_DOM_NS_MAX. */
#ifndef P4_CONFIG_DOM_NS_MAX
#define P4_CONFIG_DOM_NS_MAX 16
#endif
#define DOM_NS_MAX P4_CONFIG_DOM_NS_MAX

/** Maximum element nesting the parser accepts before a subtree is dropped.
 *  Parsing is recursive, so an unbounded document would otherwise consume the
 *  whole command-worker stack. Shared by the HTML and XML parsers. */
#define DOM_MAX_DEPTH 64

typedef struct dom_node {
    dom_node_type_t type;
    char tag[32];       /**< local name; HTML lowercases it, XML keeps case */
    char qname[64];     /**< qualified name exactly as written ("svg:rect").
                             HTML sets it equal to the lowercased local name so
                             every renderer/CSS/JS comparison is unchanged. */
    int ns;             /**< namespace id into dom_tree_t::ns (0 = none) */
    char id[64];
    char class[128];
    char href[512];
    /* Link/form metadata used by the browser verdict and the DOM attribute
     * API. Bounded raw values, no second attribute store. */
    char rel[24];
    char action[512];
    char name[64];
    char method[16];
    char src[512];
    /* Responsive image attributes. Raw values stay in these bounded slots;
     * choosing among srcset candidates is the pure function in dom_image.h,
     * so no decoder (and no second one) is ever involved in selection. */
    char srcset[256];
    char sizes[128];
    char data_src[256];
    bool lazy;            /* loading="lazy" (deferred by the caller) */
    bool image_attr_trunc; /* a raw image attribute exceeded its bounded slot */
    char alt[256];
    char text[1024];
    char style[256];      /* raw style="..." attribute (inline CSS, applied last) */
    char bg_src[512];     /* CSS background-image URL ("" = none) */
    int canvas_w;         /* <canvas width> attribute (0 = spec default) */
    int canvas_h;         /* <canvas height> attribute (0 = spec default) */
    char onclick[512];    /* inline click handler (JS) */
    char onload[512];     /* inline load handler (JS) */
    dom_display_t display;
    uint8_t fg;
    uint8_t bg;
    uint8_t fg_alpha;     /* 0-255; 255 opaque. Honoured when the node sets fg. */
    uint8_t bg_alpha;     /* 0-255; 0 = `transparent`. Honoured when bg_set. */
    uint8_t opacity;      /* CSS `opacity`, multiplies the whole subtree. */
    bool bg_set;         /* an explicit CSS background colour (not inherited) */
    uint8_t align;        /* 0 left, 1 center, 2 right */
    uint8_t font_scale;   /* 1 normal, 2 heading/large */
    bool bold;
    bool italic;
    bool underline;
    bool border;          /* draw a box border around the block */
    int margin_top;
    int margin_bottom;
    int margin_left;
    int margin_right;
    int padding_top;
    int padding_bottom;
    int padding_left;
    int padding_right;
    /* CSS box/flex/grid subset (cell units; 0 = auto). Percentage widths are
     * stored separately so a child resolves against its parent's box. */
    int width;
    int height;
    uint8_t width_pct;
    uint8_t height_pct;
    int gap;
    uint8_t flex_dir;       /* 0 row, 1 column */
    bool flex_wrap;
    int flex_grow;
    uint8_t justify;        /* 0 start, 1 center, 2 end, 3 space-between, 4 space-around */
    uint8_t align_items;    /* 0 start, 1 center, 2 end, 3 stretch */
    uint8_t border_style;   /* 1 single, 2 double */
    uint8_t border_fg;      /* 16 = inherit statement foreground */
    bool nowrap;            /* white-space: nowrap */
    /* Additive HTML5 form/table/visual state. All values are bounded and the
     * visual ones still quantise through css_color_to_dos() (one palette). */
    char input_type[24];  /* <input type>, <button type> (`type` is the node enum) */
    char value[256];      /* form control value */
    char placeholder[128];
    bool checked;
    bool disabled;
    bool required;
    int col_span;
    int row_span;
    uint8_t border_radius;
    bool shadow_set;
    uint8_t shadow_dos;
    int shadow_x;
    int shadow_y;
    uint8_t shadow_alpha;
    bool gradient_set;
    css_gradient_t gradient;
    uint8_t grid_columns; /* computed responsive column count (>=1) */
    struct dom_node *parent;
    struct dom_node *first_child;
    struct dom_node *last_child;
    struct dom_node *next_sibling;
    struct dom_node *prev_sibling;
    struct dom_tree *tree;       /**< owning tree (for namespace URI lookups) */
    dom_arena_t *arena;      /**< non-NULL when the node came from an arena; such a
                                  node is released by unlinking, not by free(). */
} dom_node_t;

typedef struct dom_tree {
    dom_node_t *root;
    dom_node_t *head;
    dom_node_t *body;
    char title[256];
    dom_arena_t *arena;      /**< the arena the parsed nodes came from, or NULL */
    /* XML namespace table. id 0 always means "no namespace"; ids 1.. are
     * prefix/URI pairs declared by the document. HTML keeps ns_count == 0. */
    char ns_prefix[DOM_NS_MAX][16];
    char ns_uri[DOM_NS_MAX][64];
    int ns_count;
    bool is_xml;             /**< true when dom_parse_xml() built this tree */
    /* Computed-style cache bookkeeping. No second style store: the resolved
     * values live in dom_node_t. These four fields only say which stylesheet
     * version / DOM mutation epoch those values came from. */
    const void *style_rules; /**< css_ruleset_t* of the last css_compute_styles */
    uint32_t style_rules_version;
    uint32_t style_epoch;
    bool style_computed;
} dom_tree_t;

dom_node_t *dom_node_new(dom_node_type_t type);

/** Same as dom_node_new(), but the node comes from @p arena when it has one and
 *  falls back to a plain calloc() when the arena is exhausted. Arena-owned
 *  nodes are released by dom_arena_destroy(), not by dom_node_free(). */
dom_node_t *dom_node_new_in(dom_arena_t *arena, dom_node_type_t type);
void dom_node_free(dom_node_t *node);
void dom_node_append_child(dom_node_t *parent, dom_node_t *child);
void dom_node_remove_child(dom_node_t *parent, dom_node_t *child);

dom_tree_t *dom_parse(const char *html);
void dom_free(dom_tree_t *tree);

/** True when @p tree was built by the XML parser (dom_parse_xml). */
bool dom_tree_is_xml(const dom_tree_t *tree);

/** Namespace id for @p uri, interning it when new. @return the id, or 0 when
 *  the table is full (the caller records a bounded drop; 0 == no namespace). */
int dom_ns_intern(dom_tree_t *tree, const char *prefix, const char *uri);

/** URI for a namespace id ("" for 0 / unknown). */
const char *dom_ns_uri(const dom_tree_t *tree, int id);

/** Prefix for a namespace id ("" for 0 / unknown). */
const char *dom_ns_prefix(const dom_tree_t *tree, int id);

/** Number of interned namespaces (0..DOM_NS_MAX). */
int dom_ns_count(const dom_tree_t *tree);

/** Qualified name of @p node (falls back to the local name). */
const char *dom_node_qname(const dom_node_t *node);

/** Total DOM node bytes currently accounted for @p arena (arena bytes plus the
 *  globally accounted per-node fallback). Pure read; used by host gates to prove
 *  the configured byte budget is enforced. */
size_t dom_budget_used(const dom_arena_t *arena);

dom_node_t *dom_find_by_id(dom_tree_t *tree, const char *id);
dom_node_t *dom_find_by_tag(dom_tree_t *tree, const char *tag);
dom_node_t *dom_find_first_by_tag(dom_tree_t *tree, const char *tag);

const char *dom_get_attribute(const dom_node_t *node, const char *name);
void dom_set_attribute(dom_node_t *node, const char *name, const char *value);

/** Monotonic DOM mutation epoch. css_compute_styles() snapshots it and skips
 *  redundant recomputation when neither the stylesheet nor the DOM changed. */
uint32_t dom_style_epoch(void);
/** Mark the computed styles stale (used by the JS style setter and mutations
 *  that add/remove nodes). */
void dom_mark_style_dirty(void);
/** Reset only the computed-style fields of @p node to their element defaults;
 *  attributes and text survive. Used before re-resolving the cascade. */
void dom_node_reset_style(dom_node_t *node);

const char *dom_get_text(const dom_node_t *node);
void dom_set_text(dom_node_t *node, const char *text);

void dom_set_style(dom_node_t *node, const char *property, const char *value);
const char *dom_get_style(const dom_node_t *node, const char *property);

void dom_add_event_listener(dom_node_t *node, const char *event, const char *handler);
void dom_dispatch_event(dom_node_t *node, const char *event);

/** True when @p node's class list contains @p name (space/tab separated). */
bool dom_node_has_class(const dom_node_t *node, const char *name);

/** Inverted dependency: the JS engine registers one event hook so the DOM can
 *  dispatch click/load/input/change handlers without depending on QuickJS. */
typedef void (*dom_event_hook_t)(void *ctx, dom_node_t *node, const char *event,
                                 const char *handler);
void dom_set_event_hook(dom_event_hook_t hook, void *ctx);

#endif
