/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file vga_adapter.c
 * @brief The single opt-in decode -> quantise seam shared by app surfaces.
 *
 * One decoder (imagefile_decode_fit) and one quantiser (gfx_vga_blit_rgb565).
 * The intermediate RGB565 surface is freed before returning; the caller keeps
 * only the indexed canvas. No pixel loop, palette table or surface type is
 * duplicated here.
 */
#include "vga_adapter.h"

#include "gfx.h"
#include "imagefile.h"

bool vga_adapter_decode(const uint8_t *bytes, size_t len,
                        int max_w, int max_h, gfx_surface_t *out)
{
    /* Both are handed to gfx helpers that free every field they know about
     * (gfx_vga_init() starts by closing the passed surface), so the whole
     * struct must be zeroed - not just px/w/h - or uninitialised vga tail
     * pointers reach heap_caps_free(). */
    gfx_surface_t decoded = {0};
    gfx_surface_t canvas = {0};

    if (bytes == NULL || len < 4 || out == NULL || max_w < 1 || max_h < 1) {
        return false;
    }

    /* The ONE imagefile decoder, at the largest aspect-preserving size that
     * fits the indexed canvas. The native image is never materialised. */
    if (!imagefile_decode_fit(bytes, len, max_w, max_h, &decoded)) {
        return false;
    }
    if (decoded.px == NULL || decoded.w < 1 || decoded.h < 1) {
        gfx_surface_free(&decoded);
        return false;
    }

    /* ONE raster: the indexed canvas is the same gfx_surface_t shape with a
     * VRAM shadow attached by the core. gfx_vga_init allocates the 320x200
     * px buffer and seeds the default 256 palette; gfx_vga_blit_rgb565 is
     * the only quantiser used. */
    if (!gfx_vga_init(&canvas)) {
        gfx_surface_free(&decoded);
        return false;
    }
    gfx_vga_blit_rgb565(&canvas, &decoded, 0, 0);
    gfx_surface_free(&decoded);

    *out = canvas;
    return vga_adapter_is_indexed(out);
}

bool vga_adapter_is_indexed(const gfx_surface_t *s)
{
    return s != NULL && s->vga_mode && s->px != NULL &&
           s->vga_vram != NULL && s->w > 0 && s->h > 0;
}

void vga_adapter_refresh(gfx_surface_t *s)
{
    if (vga_adapter_is_indexed(s)) {
        gfx_vga_refresh(s);
    }
}

void vga_adapter_free(gfx_surface_t *s)
{
    if (s == NULL) {
        return;
    }
    gfx_vga_close(s);   /* frees VRAM and the RGB565 shadow together */
}
