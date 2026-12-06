/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file imagefile_cells.h
 * @brief Thin adapter from the ONE image-to-cell sampler to DOS cell grids.
 *
 * `gfx_surface_to_dos_cells()` is the one RGB565 -> DOS-index sampler: it
 * routes every sampled pixel through `gfx_dither_to_dos()` (4x4 ordered
 * dithering over the ONE CGA palette). Callers that need DOM image cells
 * (dom_image_t packs `(dos_fg << 4) | ramp_level` in one byte) must not write
 * a second sampler or a second palette: include this header, call
 * imagefile_sample_rgb565_cells() with a sink, or use the ready-made grid
 * sink. The shade glyph comes from the one shared ANSI ramp, derived from the
 * same palette entry the dither chose, so there is still exactly one colour
 * model on every cell surface. The adapter is header-only, so no extra
 * translation unit is added.
 *
 * @module imagefile
 * @layer leaf
 * @domain ui
 * @provides one-sampler RGB565 -> ordered-dithered DOS cell grid adapter
 * @status stable
 * @test test/main/test_imgdec.c
 * @hard-rule ai-context.md#module-layering-rules
 */
#ifndef P4MINISHELL_IMAGEFILE_CELLS_H
#define P4MINISHELL_IMAGEFILE_CELLS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "imagefile.h"
#include "gfx.h"        /* the ONE dither sampler: gfx_surface_to_dos_cells */
#include "ansi.h"       /* the ONE palette + ramp: ansi_cga_color / ramp glyphs */

#ifdef __cplusplus
extern "C" {
#endif

/** One sampled DOS cell: 1-based col/row, DOS fg 0..15, ramp level 0..9. */
typedef void (*imagefile_cell_sink_t)(void *ctx, int col, int row,
                                      uint8_t dos_fg, uint8_t level);

/** Invert the one glyph ramp without reimplementing the colour mapping. */
static inline uint8_t imagefile_ramp_level(char glyph)
{
    const char *hit = strchr(ANSI_IMAGE_RAMP, glyph);
    int level = (hit != NULL) ? (int)(hit - ANSI_IMAGE_RAMP) : 0;

    if (level < 0) level = 0;
    if (level > ANSI_IMAGE_RAMP_LAST) level = ANSI_IMAGE_RAMP_LAST;
    return (uint8_t)level;
}

/** The ONE 16-entry DOS palette, read from ansi_cga_color() instead of being
 *  copied into this adapter. The dither core takes the array by value. */
static inline void imagefile_dos_palette(uint32_t palette[16])
{
    for (int i = 0; i < 16; i++) {
        palette[i] = ansi_cga_color((uint8_t)i);
    }
}

/** Shade glyph level for one DOS palette entry. The dither core has already
 *  chosen the index from the sampled RGB565; only the shade is derived here,
 *  through the ONE shared ramp, from the ONE palette entry. No second
 *  luminance sampler and no second colour model. */
static inline uint8_t imagefile_dos_ramp_level(uint8_t dos)
{
    uint32_t rgb = ansi_cga_color(dos);
    int r = (int)((rgb >> 16) & 0xFFu);
    int g = (int)((rgb >> 8) & 0xFFu);
    int b = (int)(rgb & 0xFFu);
    int lum = (r * 30 + g * 59 + b * 11) / 100;   /* weights sum to 100 */
    int level = lum * ANSI_IMAGE_RAMP_LAST / 255;

    if (level < 0) level = 0;
    if (level > ANSI_IMAGE_RAMP_LAST) level = ANSI_IMAGE_RAMP_LAST;
    return imagefile_ramp_level(ansi_image_glyph(level));
}

/**
 * Sample an RGB565 surface into a w x h cell region. Geometry is the one
 * nearest-neighbour cell mapping (the same rule the shared TUI sampler uses);
 * every sampled RGB565 value is routed through gfx_dither_to_dos() so the DOS
 * index is chosen by the ONE ordered-dither core and the ONE CGA palette, not
 * by a flat local nearest-colour fallback. Pure: no allocation, no display.
 * Cell coordinates are 1-based as before; clipping belongs to the sink.
 */
static inline void imagefile_sample_rgb565_cells(int x, int y, int w, int h,
                                                 const gfx_surface_t *img,
                                                 imagefile_cell_sink_t sink,
                                                 void *ctx)
{
    uint32_t palette[16];

    if (sink == NULL || img == NULL || img->px == NULL || w < 1 || h < 1) return;
    imagefile_dos_palette(palette);
    for (int cy = 0; cy < h; cy++) {
        int sy = (int)((int64_t)cy * img->h / h);

        if (sy >= img->h) sy = img->h - 1;
        for (int cx = 0; cx < w; cx++) {
            int sx = (int)((int64_t)cx * img->w / w);
            uint16_t px;
            uint8_t dos;

            if (sx >= img->w) sx = img->w - 1;
            px = gfx_surface_get(img, sx, sy);
            dos = gfx_dither_to_dos(px, x + cx, y + cy, palette);
            sink(ctx, x + cx, y + cy, dos, imagefile_dos_ramp_level(dos));
        }
    }
}

/** Caller-owned grid for the ready-made dom_image_t-compatible sink. */
typedef struct {
    uint8_t *pixels; /**< Row-major bytes, (dos_fg << 4) | level. */
    int grid_w;      /**< Grid width in cells. */
    int grid_h;      /**< Grid height in cells. */
    int origin_col;  /**< Sampler col mapped to grid column 0 (usually 1). */
    int origin_row;  /**< Sampler row mapped to grid row 0 (usually 1). */
} imagefile_cell_grid_t;

/** Sink writing dom_image_t's exact packed byte; out-of-grid cells are clipped. */
static inline void imagefile_grid_cell_sink(void *ctx, int col, int row,
                                            uint8_t dos_fg, uint8_t level)
{
    imagefile_cell_grid_t *g = (imagefile_cell_grid_t *)ctx;
    int cx;
    int cy;

    if (g == NULL || g->pixels == NULL) return;
    cx = col - g->origin_col;
    cy = row - g->origin_row;
    if (cx < 0 || cy < 0 || cx >= g->grid_w || cy >= g->grid_h) return;
    g->pixels[(size_t)cy * (size_t)g->grid_w + (size_t)cx] =
        (uint8_t)(((unsigned)dos_fg << 4) | ((unsigned)level & 0x0Fu));
}

#ifdef __cplusplus
}
#endif

#endif /* P4MINISHELL_IMAGEFILE_CELLS_H */
