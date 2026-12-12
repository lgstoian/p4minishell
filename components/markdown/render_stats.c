/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file render_stats.c
 * @brief The one counter store for bounded drops in the DOM/CSS/render path.
 *
 * Plain module-locals, no heap and no board dependency, so the host gates can
 * read the same figures the firmware reports. Each producer records only the
 * fields it owns; the consumer gets one coherent snapshot.
 */

#include "render_stats.h"

#include <string.h>

static render_stats_t s_render_stats;

void render_stats_reset(void)
{
    memset(&s_render_stats, 0, sizeof(s_render_stats));
}

void render_stats_get(render_stats_t *out)
{
    if (out != NULL) {
        *out = s_render_stats;
    }
}

void render_stats_add(const render_stats_t *delta)
{
    if (delta == NULL) return;
    s_render_stats.dom_nodes_dropped += delta->dom_nodes_dropped;
    s_render_stats.dom_depth_drops += delta->dom_depth_drops;
    s_render_stats.render_depth_drops += delta->render_depth_drops;
    s_render_stats.table_rows_dropped += delta->table_rows_dropped;
    s_render_stats.table_cells_dropped += delta->table_cells_dropped;
    s_render_stats.table_cell_bytes_dropped += delta->table_cell_bytes_dropped;
    s_render_stats.table_alloc_failures += delta->table_alloc_failures;
    s_render_stats.css_rules_dropped += delta->css_rules_dropped;
    s_render_stats.css_at_rules_skipped += delta->css_at_rules_skipped;
    s_render_stats.image_candidates_dropped += delta->image_candidates_dropped;
    s_render_stats.blank_rows_collapsed += delta->blank_rows_collapsed;
}
