/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file dom_image.h
 * @brief Pure responsive-image attribute selection over the one DOM.
 *
 * The DOM parser stores `srcset`, `sizes`, `data-src` and `loading="lazy"`
 * in bounded node slots; this header exposes the pure selection step. It reads
 * only DOM fields and caller buffers: no network, no filesystem, no allocation
 * and no decoder. The browser keeps its one image path and calls this function
 * to decide *which* URL to hand to that path; it never adds a second decoder.
 *
 * Candidate widths are CSS pixels. One 80-column cell is taken as 8 CSS px
 * (the same base css_length_px() uses for em/%), so an 80-cell budget targets
 * a 640 px asset. A `sizes` hint contributes its last comma group (the
 * no-condition fallback) as a vw/px/% length; media conditions are not
 * evaluated because the cell renderer has no viewport engine.
 */
#ifndef P4MINISHELL_DOM_IMAGE_H
#define P4MINISHELL_DOM_IMAGE_H

#include "dom.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Logical CSS pixels per 80-column cell (matches the shared 8 px em base). */
#define DOM_IMAGE_CELL_PX 8

/** Choose the best srcset candidate for @p budget_cells and copy its URL into
 *  @p out. Width descriptors win over density descriptors; with widths, the
 *  smallest one at or above the target is preferred, otherwise the largest.
 *  With densities, the one nearest 1x is preferred. No allocation, no decoder.
 *  @return true when a candidate was written (always NUL-terminated). */
bool dom_image_pick_srcset(const char *srcset, const char *sizes,
                           int budget_cells, char *out, size_t out_size);

/** Best URL for one <img>, <picture> or <source> node: picture <source>
 *  candidates first (only decodable `type` values), then the node's own
 *  srcset, then src / lazy data-src. Pure; @p out is caller-owned.
 *  @return @p out when a URL was written, NULL otherwise. */
const char *dom_image_best_src(const dom_node_t *img, int budget_cells,
                               char *out, size_t out_size);

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_DOM_IMAGE_H */
