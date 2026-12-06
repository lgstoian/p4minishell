/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file dom_image.c
 * @brief Pure srcset/sizes/<picture> candidate selection (no decoder).
 *
 * One bounded scan of the raw srcset attribute, one deterministic comparison
 * against the page's cell budget. Candidates beyond the scan cap and URLs that
 * do not fit the caller's buffer are counted through render_stats, so a host
 * gate can report them instead of a candidate silently disappearing.
 */

#include "dom_image.h"
#include "render_stats.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/** Most real pages carry two or three candidates; a few dozen is generous. */
#define DOM_IMAGE_MAX_CANDIDATES 32

typedef struct {
    const char *url;
    size_t url_len;
    char kind;      /* 'w' width, 'x' density, 'h' height, '0' none */
    int value;      /* width/height in px, or density * 100 */
} dom_image_candidate_t;

static void dom_image_record_drops(uint32_t candidates)
{
    render_stats_t delta = {0};

    delta.image_candidates_dropped = candidates;
    render_stats_add(&delta);
}

/** Target width in CSS pixels. Only the last comma group of `sizes` (the
 *  no-condition fallback) is used; its final numeric token supplies vw, px
 *  or % length. Unsupported units and malformed text keep the cell budget. */
static int dom_image_target_px(const char *sizes, int budget_cells)
{
    int target;
    const char *group;
    const char *p;
    const char *num = NULL;

    target = budget_cells * DOM_IMAGE_CELL_PX;
    if (target < DOM_IMAGE_CELL_PX) target = DOM_IMAGE_CELL_PX;
    if (sizes == NULL || *sizes == '\0' || budget_cells <= 0) return target;

    group = sizes;
    for (p = sizes; *p != '\0'; p++) {
        if (*p == ',') group = p + 1;
    }
    for (p = group; *p != '\0'; p++) {
        if (isdigit((unsigned char)*p) || *p == '.') {
            if (num == NULL || !(isdigit((unsigned char)p[-1]) || p[-1] == '.')) {
                num = p;   /* start of the last numeric run, not its last digit */
            }
        }
    }
    if (num != NULL) {
        char *end = NULL;
        double n = strtod(num, &end);
        const char *unit = end;

        while (*unit == ' ' || *unit == '\t') unit++;
        if (n > 0.0 && n < 10000.0) {
            if (strncasecmp(unit, "vw", 2) == 0 || *unit == '%') {
                n = n * (double)target / 100.0;
            } else if (strncasecmp(unit, "px", 2) != 0) {
                n = 0.0;    /* em/rem/ch: no viewport model in the cell grid */
            }
            if (n > 0.0 && n < 100000.0) target = (int)(n + 0.5);
        }
    }
    if (target < DOM_IMAGE_CELL_PX) target = DOM_IMAGE_CELL_PX;
    return target;
}

/** True when the shared decoder set can handle a <source> MIME type. This is
 *  a string classification only; selection never opens or decodes a file. */
static bool dom_image_type_supported(const char *type)
{
    if (type == NULL || *type == '\0') return true;
    return strcasecmp(type, "image/bmp") == 0 ||
           strcasecmp(type, "image/x-ms-bmp") == 0 ||
           strcasecmp(type, "image/png") == 0 ||
           strcasecmp(type, "image/jpeg") == 0 ||
           strcasecmp(type, "image/jpg") == 0;
}

/** Parse one descriptor token (`320w`, `2x`, `200h`, or empty). */
static void dom_image_descriptor(const char *p, dom_image_candidate_t *c)
{
    char *end = NULL;
    double n;

    c->kind = '0';
    c->value = 0;
    if (p == NULL || *p == '\0' || *p == ',') return;
    n = strtod(p, &end);
    if (end == p || n <= 0.0 || n >= 100000.0) return;
    while (*end == ' ' || *end == '\t') end++;
    if (*end == 'w' || *end == 'W') {
        c->kind = 'w';
        c->value = (int)(n + 0.5);
    } else if (*end == 'x' || *end == 'X') {
        c->kind = 'x';
        c->value = (int)(n * 100.0 + 0.5);
    } else if (*end == 'h' || *end == 'H') {
        c->kind = 'h';
        c->value = (int)(n + 0.5);
    }
}

static bool dom_image_copy(const char *url, size_t len, char *out, size_t out_size)
{
    if (out == NULL || out_size == 0 || url == NULL || len == 0) return false;
    if (len >= out_size) {
        dom_image_record_drops(1);
        len = out_size - 1;
    }
    memcpy(out, url, len);
    out[len] = '\0';
    return true;
}

bool dom_image_pick_srcset(const char *srcset, const char *sizes,
                           int budget_cells, char *out, size_t out_size)
{
    dom_image_candidate_t candidates[DOM_IMAGE_MAX_CANDIDATES];
    const dom_image_candidate_t *best = NULL;
    const dom_image_candidate_t *above = NULL;
    const dom_image_candidate_t *below = NULL;
    const dom_image_candidate_t *density = NULL;
    const dom_image_candidate_t *fallback = NULL;
    const char *p;
    int n = 0;
    int target;

    if (out == NULL || out_size == 0 || srcset == NULL || *srcset == '\0') {
        return false;
    }
    target = dom_image_target_px(sizes, budget_cells);

    p = srcset;
    while (*p != '\0') {
        dom_image_candidate_t *c;

        while (*p != '\0' && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (*p == '\0') break;
        if (n >= DOM_IMAGE_MAX_CANDIDATES) {
            /* Count the current candidate and one per remaining comma, then
             * stop scanning: the bounded array is the one cap and must never
             * be overrun. */
            n++;
            for (const char *q = p; *q != '\0'; q++) {
                if (*q == ',') n++;
            }
            break;
        }
        c = &candidates[n++];
        c->url = p;
        while (*p != '\0' && !isspace((unsigned char)*p) && *p != ',') p++;
        c->url_len = (size_t)(p - c->url);
        while (*p != '\0' && isspace((unsigned char)*p)) p++;
        {
            const char *desc = p;

            while (*p != '\0' && *p != ',') p++;
            dom_image_descriptor(desc, c);
        }
        if (*p == ',') p++;
    }
    if (n > DOM_IMAGE_MAX_CANDIDATES) {
        dom_image_record_drops((uint32_t)(n - DOM_IMAGE_MAX_CANDIDATES));
        n = DOM_IMAGE_MAX_CANDIDATES;
    }
    if (n == 0) return false;

    /* Width descriptors win: the smallest width at or above the target, else
     * the largest width below it. Density descriptors come next (nearest 1x,
     * the cell grid has no DPR); plain URLs are the final fallback. */
    for (int i = 0; i < n; i++) {
        const dom_image_candidate_t *c = &candidates[i];
        int dist;

        if (c->url_len == 0) continue;
        if (c->kind == 'w' && c->value > 0) {
            if (c->value >= target) {
                if (above == NULL || c->value < above->value) above = c;
            } else if (below == NULL || c->value > below->value) {
                below = c;
            }
        } else if (c->kind == 'x' && c->value > 0) {
            dist = c->value > 100 ? c->value - 100 : 100 - c->value;
            if (density == NULL) {
                density = c;
            } else {
                int best_dist = density->value > 100 ? density->value - 100
                                                     : 100 - density->value;

                if (dist < best_dist) density = c;
            }
        } else if (fallback == NULL) {
            fallback = c;
        }
    }
    best = above != NULL ? above
         : (below != NULL ? below
         : (density != NULL ? density : fallback));
    if (best == NULL) return false;
    return dom_image_copy(best->url, best->url_len, out, out_size);
}

/** Try one <source> child's srcset. Shared by <picture> and by the img's
 *  preceding-sibling scan so there is one candidate path, not two. */
static bool dom_image_try_source(const dom_node_t *source, const char *sizes,
                                 int budget_cells, char *out, size_t out_size)
{
    if (source == NULL || source->type != DOM_NODE_ELEMENT ||
        strcmp(source->tag, "source") != 0) {
        return false;
    }
    if (!dom_image_type_supported(source->input_type)) return false;
    return dom_image_pick_srcset(source->srcset, sizes, budget_cells,
                                 out, out_size);
}

const char *dom_image_best_src(const dom_node_t *img, int budget_cells,
                               char *out, size_t out_size)
{
    const dom_node_t *node = img;
    const dom_node_t *ch;

    if (node == NULL || out == NULL || out_size == 0) return NULL;

    if (strcmp(node->tag, "picture") == 0) {
        for (ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
            if (dom_image_try_source(ch, node->sizes, budget_cells,
                                     out, out_size)) {
                return out;
            }
        }
        for (ch = node->first_child; ch != NULL; ch = ch->next_sibling) {
            if (ch->type == DOM_NODE_ELEMENT && strcmp(ch->tag, "img") == 0) {
                node = ch;
                break;
            }
        }
    } else if (node->parent != NULL &&
               strcmp(node->parent->tag, "picture") == 0) {
        for (ch = node->parent->first_child; ch != NULL && ch != node;
             ch = ch->next_sibling) {
            if (dom_image_try_source(ch, node->parent->sizes, budget_cells,
                                     out, out_size)) {
                return out;
            }
        }
    }

    if (dom_image_pick_srcset(node->srcset, node->sizes, budget_cells,
                              out, out_size)) {
        return out;
    }
    if (node->lazy && node->data_src[0] != '\0') {
        return dom_image_copy(node->data_src, strlen(node->data_src),
                              out, out_size) ? out : NULL;
    }
    if (node->src[0] != '\0') {
        return dom_image_copy(node->src, strlen(node->src), out, out_size)
                   ? out : NULL;
    }
    if (node->data_src[0] != '\0') {
        return dom_image_copy(node->data_src, strlen(node->data_src),
                              out, out_size) ? out : NULL;
    }
    return NULL;
}
