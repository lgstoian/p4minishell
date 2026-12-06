/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file dom_xml.h
 * @brief The one XML / XHTML parser, built on the project's Expat engine.
 *
 * HTML keeps its forgiving, behaviour-identical parser (dom_parse). This
 * parser is the honest XML half of the same DOM: one tokenizer (Expat, already
 * the engine components/epub and components/rss stream with), one DOM
 * (dom_node_t / dom_tree_t), one renderer (dom_render.c). It performs NO
 * tag-soup repair: malformed input is rejected with a specific reason, line and
 * column, and a caller renders an error page instead of guessing.
 *
 * Supported: namespaces (xmlns / xmlns:prefix, resolved through a bounded
 * table), CDATA sections, processing instructions and comments (recognised and
 * skipped), self-closing tags, case-sensitive names, the predefined XML
 * entities, numeric character references and internal general entities.
 * External entities/DTDs are never fetched.
 */
#ifndef P4MINISHELL_DOM_XML_H
#define P4MINISHELL_DOM_XML_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dom.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Diagnostics for one XML parse. @p ok is false only for malformed input. */
typedef struct {
    bool ok;                 /**< true when the document was well-formed */
    char reason[128];        /**< specific failure ("xml not well-formed: ...") */
    int line;                /**< 1-based line of the failure (0 when n/a) */
    int column;              /**< 0-based column of the failure (0 when n/a) */
    uint32_t dropped_nodes;  /**< nodes refused by the node/byte budget */
    uint32_t dropped_depth;  /**< subtrees skipped by the depth cap */
    int ns_count;            /**< namespaces interned into the tree */
} dom_xml_result_t;

/**
 * Parse an XML or XHTML document into the ONE DOM.
 *
 * @param src  document bytes (need not be NUL-terminated)
 * @param len  byte length
 * @param out  diagnostics (may be NULL)
 * @return the tree, or NULL when @p src is NULL, empty, over the byte budget,
 *         or malformed. A NULL return with @p out->ok == false is a
 *         well-formedness failure; NULL with @p out->ok == true is OOM.
 */
dom_tree_t *dom_parse_xml(const char *src, size_t len, dom_xml_result_t *out);

/**
 * Parse XML/XHTML and render it to an ANSI buffer through the ONE DOM renderer
 * (dom_render_tree's put_ansi sink). No second reader, no tag-soup repair.
 *
 * @return bytes written excluding the NUL, or 0 on a parse failure or an
 *         overflow (with @p err set when provided).
 */
size_t dom_xml_render_ansi(const char *src, size_t len, char *out, size_t out_size,
                           char *err, size_t err_size);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_DOM_XML_H */
