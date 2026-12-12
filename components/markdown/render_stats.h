/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file render_stats.h
 * @brief Bounded-drop counters for the one DOM/CSS/cell render path.
 *
 * The shared HTML/CSS engine keeps hard caps on nodes, nesting, table cells,
 * stylesheet rules and image candidates so a hostile page cannot exhaust the
 * command worker's stack or the PSRAM arena. Those caps used to drop content
 * without a trace. This module is the single bookkeeping surface: the one
 * parser, the one stylesheet engine and the one renderer each record a drop
 * when a cap is hit, and a caller (the browser verdict or a host gate) reads
 * the snapshot through render_stats_get(). No second parser, stylesheet
 * engine, colour model or cell renderer is involved.
 *
 * The counters are process-global and cumulative. A caller resets them at the
 * start of a page load and reads them after rendering, so the reported figures
 * describe exactly that page. Reads are plain struct copies: no allocation,
 * no I/O, no dependence on a board.
 */
#ifndef P4MINISHELL_RENDER_STATS_H
#define P4MINISHELL_RENDER_STATS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Snapshot of every bounded drop in the shared render path. */
typedef struct {
    uint32_t dom_nodes_dropped;        /**< nodes refused by P4_CONFIG_DOM_MAX_NODES */
    uint32_t dom_depth_drops;          /**< subtrees skipped by the parser depth cap */
    uint32_t render_depth_drops;       /**< block/inline subtrees flattened by render caps */
    uint32_t table_rows_dropped;       /**< <tr> rows past the table row cap */
    uint32_t table_cells_dropped;      /**< <td>/<th> cells past the table column cap */
    uint32_t table_cell_bytes_dropped; /**< cell text bytes past the per-cell cap */
    uint32_t table_alloc_failures;     /**< table scratch allocation refused */
    uint32_t css_rules_dropped;        /**< declarations refused by CSS_MAX_RULES */
    uint32_t css_at_rules_skipped;     /**< at-rule blocks flattened or ignored */
    uint32_t image_candidates_dropped; /**< srcset candidates refused by a bounded buffer */
    uint32_t blank_rows_collapsed;     /**< blank page rows folded by the collapse */
} render_stats_t;

/** Zero every counter. Call at the start of a page load. */
void render_stats_reset(void);

/** Pure accessor: copy the current counters into @p out (NULL-safe). */
void render_stats_get(render_stats_t *out);

/** Record the non-zero fields of @p delta. NULL-safe. */
void render_stats_add(const render_stats_t *delta);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_RENDER_STATS_H */
