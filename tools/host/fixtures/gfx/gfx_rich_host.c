/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file gfx_rich_host.c
 * @module gfx
 * @layer leaf
 * @domain ui
 * @provides host proof of the v1.7 rich-gfx pure APIs
 * @status stable
 * @test tools/gfx_toolkit_test.py
 * @hard-rule ai-context.md#image-support-rules
 * @brief Compiles the REAL components/gfx/gfx.c with tiny allocator stubs so
 * the assertions exercise shipped code, never a Python model. No IDF, no
 * display, no board (harness.md sect 0). The gate skips this harness when no
 * C compiler is on PATH; it never claims hardware sign-off.
 */

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void heap_caps_free(void *p) { free(p); }
void *p4heap_alloc_psram(size_t n) { return malloc(n); }
void *p4heap_realloc_psram(void *p, size_t n) { return realloc(p, n); }

#include "../../../../components/gfx/gfx.c"

/* gfx_font.c is not linked here; no text verb is called, but gfx.c references
 * the table, so give the linker a zeroed definition. */
const uint8_t gfx_font8x8[GFX_FONT_GLYPHS][GFX_FONT_H] = {{0}};

/** The one DOS palette, as RGB888 words (matches ansi_cga_color()). */
static const uint32_t cga[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA,
    0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
    0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

/* Host definition of the one CGA provider gfx.c links against. The firmware
 * symbol comes from components/ansi/ansi.c; this harness uses the same values. */
uint32_t ansi_cga_color(uint8_t index)
{
    return index < 16 ? cga[index] : 0u;
}

int main(void)
{
    gfx_surface_t src = {0};
    gfx_surface_t near = {0};
    gfx_surface_t smooth = {0};
    uint16_t gray = gfx_rgb_to_565(0x808080);
    uint16_t red = gfx_rgb_to_565(0xFF0000);
    uint16_t blue = gfx_rgb_to_565(0x0000FF);
    uint16_t green = gfx_rgb_to_565(0x00FF00);
    uint16_t white = gfx_rgb_to_565(0xFFFFFF);
    int seen[16] = {0};
    int distinct = 0;
    int diff = 0;

    /* 1. Ordered dither: deterministic, in range, multiple DOS indices. */
    for (int i = 0; i < 16; i++) {
        uint8_t a = gfx_dither_to_dos(gray, i, 0, cga);
        uint8_t b = gfx_dither_to_dos(gray, i, 0, cga);
        assert(a == b);
        assert(a < 16);
        if (!seen[a]++) distinct++;
    }
    assert(distinct > 1);
    assert(gfx_dither_to_dos(gray, 0, 0, cga) ==
           gfx_dither_to_dos(gray, 4, 4, cga)); /* 4x4 phase repeats */
    memset(seen, 0, sizeof(seen));
    distinct = 0;
    for (int i = 0; i < 24; i++) {
        uint16_t c = gfx_blend_565(gfx_rgb_to_565(0x08152B),
                                   gfx_rgb_to_565(0xF2B47A),
                                   (unsigned)(i * 256 / 23));
        uint8_t d = gfx_dither_to_dos(c, 8, i, cga);
        if (!seen[d]++) distinct++;
    }
    assert(distinct > 2);
    {
        uint8_t cells[4 * 4];

        assert(gfx_surface_alloc(&src, 4, 4));
        for (int y = 0; y < 4; y++) {
            for (int x = 0; x < 4; x++) gfx_surface_pixel(&src, x, y, gray);
        }
        gfx_surface_to_dos_cells(&src, 0, 0, 4, 4, cga, cells);
        for (int i = 0; i < 16; i++) {
            assert(cells[i] == gfx_dither_to_dos(gray, i % 4, i / 4, cga));
        }
        gfx_surface_free(&src);
    }

    /* 2. Bilinear sampler: exact at pixel centres, blended between corners. */
    assert(gfx_surface_alloc(&src, 2, 2));
    src.px[0] = red; src.px[1] = blue;
    src.px[2] = green; src.px[3] = white;
    assert(gfx_surface_sample_bilinear(&src, 0, 0) == red);
    assert(gfx_surface_sample_bilinear(&src, 512, 0) == blue);
    {
        uint16_t mid = gfx_surface_sample_bilinear(&src, 128, 128);

        assert(mid != red && mid != blue && mid != green && mid != white);
    }

    /* 3. Smooth scale differs from nearest neighbour; caps are bounded. */
    assert(gfx_surface_alloc(&near, 4, 4));
    assert(gfx_surface_alloc(&smooth, 4, 4));
    gfx_surface_blit_scaled(&near, &src, 0, 0, 4, 4, false, 0);
    gfx_surface_blit_scaled_smooth(&smooth, &src, 0, 0, 4, 4, false, 0);
    for (int i = 0; i < 16; i++) {
        if (near.px[i] != smooth.px[i]) diff++;
    }
    assert(diff > 0);
    {
        uint16_t before = smooth.px[0];

        gfx_surface_blit_scaled_smooth(&smooth, &src, 0, 0,
                                       GFX_MAX_W + 1, 1, false, 0);
        assert(smooth.px[0] == before);  /* oversized target is a no-op */
    }
    gfx_surface_free(&near);
    gfx_surface_free(&smooth);
    gfx_surface_free(&src);

    /* 4. Q10 alpha: endpoint-exact, per-channel bounded, finer than Q8. */
    assert(gfx_blend_565_q10(0x1234, 0xABCD, 0) == 0x1234);
    assert(gfx_blend_565_q10(0x1234, 0xABCD, 1024) == 0xABCD);
    assert(gfx_blend_565_q10(0x1234, 0xABCD, 5000) == 0xABCD);
    for (unsigned c = 0; c <= 1024; c += 37) {
        uint16_t v = gfx_blend_565_q10(0xF800, 0x001F, c);

        assert(((v >> 11) & 0x1F) <= 0x1F);
        assert(((v >> 5) & 0x3F) <= 0x3F);
        assert((v & 0x1F) <= 0x1F);
    }
    {
        int first_q8 = 0;
        int first_q10 = 0;

        for (unsigned c = 1; c <= 256; c++) {
            if (gfx_blend_565(red, blue, c) != red) {
                first_q8 = (int)c;
                break;
            }
        }
        for (unsigned c = 1; c <= 1024; c++) {
            if (gfx_blend_565_q10(red, blue, c) != red) {
                first_q10 = (int)c;
                break;
            }
        }
        assert(first_q8 > 0 && first_q10 > 0);
        assert(first_q10 * 256 < first_q8 * 1024); /* finer normalized step */
    }
    assert(gfx_surface_alloc(&src, 2, 2));
    src.px[0] = red; src.px[1] = red; src.px[2] = red; src.px[3] = red;
    assert(gfx_surface_alloc(&smooth, 4, 4));
    gfx_surface_clear(&smooth, white);
    gfx_surface_composite_q10(&smooth, &src, 3, 3, 512);
    assert(gfx_surface_get(&smooth, 0, 0) == white);
    assert(gfx_surface_get(&smooth, 3, 3) != white);
    gfx_surface_free(&smooth);
    gfx_surface_free(&src);

    /* 5. Multi-stop gradient: endpoints exact, middle is greenish, clipped. */
    assert(gfx_surface_alloc(&src, 8, 8));
    {
        uint32_t colors[3] = {0x000000, 0x00FF00, 0x0000FF};
        uint16_t stops[3] = {0, 128, 256};
        uint16_t mid;

        gfx_surface_gradient_stops(&src, 0, 0, 8, 8, colors, stops, 3, false);
        assert(gfx_surface_get(&src, 0, 4) == gfx_rgb_to_565(0x000000));
        assert(gfx_surface_get(&src, 7, 4) == gfx_rgb_to_565(0x0000FF));
        mid = gfx_surface_get(&src, 4, 4);
        assert(((mid >> 5) & 0x3F) > ((mid >> 11) & 0x1F));
        assert(((mid >> 5) & 0x3F) > (mid & 0x1F));
    }
    gfx_surface_free(&src);

    printf("gfx_rich_host: all pure rich-gfx assertions passed\n");
    return 0;
}
