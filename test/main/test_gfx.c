/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file test_gfx.c
 * @brief Unit tests for the headless raster core (components/gfx/gfx.c).
 *
 * Covers RGB565 conversion, alloc bounds, clipping, and line/rect/circle
 * geometry on small heap surfaces. Display glue (lv_canvas in
 * gfx_commands.c) stays hardware-verified via screenshots.
 */

#include "unity.h"
#include "gfx.h"
#include "p4minishell_config.h"
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

void test_gfx_rgb_to_565(void)
{
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_rgb_to_565(0x000000));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_rgb_to_565(0xFFFFFF));
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_rgb_to_565(0xFF0000));
    TEST_ASSERT_EQUAL_UINT16(0x07E0, gfx_rgb_to_565(0x00FF00));
    TEST_ASSERT_EQUAL_UINT16(0x001F, gfx_rgb_to_565(0x0000FF));
    /* Low bits truncate (565 precision). */
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_rgb_to_565(0x070307));
}

void test_gfx_alloc_bounds(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_FALSE(gfx_surface_alloc(NULL, 10, 10));
    TEST_ASSERT_FALSE(gfx_surface_alloc(&s, 0, 10));
    TEST_ASSERT_FALSE(gfx_surface_alloc(&s, 10, 0));
    TEST_ASSERT_FALSE(gfx_surface_alloc(&s, GFX_MAX_W + 1, 10));
    TEST_ASSERT_FALSE(gfx_surface_alloc(&s, 10, GFX_MAX_H + 1));
    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 10, 8));
    TEST_ASSERT_EQUAL_INT(10, s.w);
    TEST_ASSERT_EQUAL_INT(8, s.h);
    TEST_ASSERT_NOT_NULL(s.px);
    gfx_surface_free(&s);
    TEST_ASSERT_NULL(s.px);
    TEST_ASSERT_EQUAL_INT(0, s.w);
    gfx_surface_free(NULL); /* NULL-safe */
}

void test_gfx_pixel_clip(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 4, 4));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_pixel(&s, 1, 2, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 1, 2));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));
    /* Out-of-bounds writes are ignored, reads return 0. */
    gfx_surface_pixel(&s, -1, 0, 0xFFFF);
    gfx_surface_pixel(&s, 4, 0, 0xFFFF);
    gfx_surface_pixel(&s, 0, -1, 0xFFFF);
    gfx_surface_pixel(&s, 0, 4, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0, gfx_surface_get(&s, -1, 0));
    TEST_ASSERT_EQUAL_UINT16(0, gfx_surface_get(&s, 4, 4));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 1, 2));
    gfx_surface_pixel(NULL, 0, 0, 0xFFFF); /* NULL-safe */
    TEST_ASSERT_EQUAL_UINT16(0, gfx_surface_get(NULL, 0, 0));
    gfx_surface_free(&s);
}

void test_gfx_line_endpoints(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 8, 8));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_line(&s, 0, 0, 7, 7, 0xFFFF);
    /* Diagonal endpoints land; a midpoint lands (Bresenham). */
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 7, 7));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 3, 3));
    /* Horizontal + vertical. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_line(&s, 1, 5, 6, 5, 0xFFFF);
    gfx_surface_line(&s, 2, 1, 2, 6, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 1, 5));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 6, 5));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 2, 1));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 2, 6));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));
    gfx_surface_free(&s);
}

void test_gfx_rect_fill_and_border(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 8, 8));
    /* Outline: corners set, interior untouched. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_rect(&s, 1, 1, 4, 3, 0xFFFF, false);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 1, 1));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 4, 3));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 2, 2));
    /* Fill: interior set. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_rect(&s, 1, 1, 4, 3, 0xFFFF, true);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 2, 2));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));
    /* Degenerate sizes are ignored. */
    gfx_surface_rect(&s, 0, 0, 0, 5, 0xFFFF, true);
    gfx_surface_rect(&s, 0, 0, 5, 0, 0xFFFF, true);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));
    gfx_surface_free(&s);
}

void test_gfx_circle_outline_and_fill(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 16, 16));
    /* Outline r=3: cardinal points land, center stays clear. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_circle(&s, 8, 8, 3, 0xFFFF, false);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 11, 8));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 5, 8));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 8, 11));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 8, 5));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 8, 8));
    /* Fill: center painted. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_circle(&s, 8, 8, 3, 0xFFFF, true);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 8, 8));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 8, 9));
    /* r=0 plots one pixel; negative is ignored. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_circle(&s, 3, 3, 0, 0xFFFF, false);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 3, 3));
    gfx_surface_circle(&s, 3, 3, -2, 0xFFFF, true);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 4, 4));
    gfx_surface_free(&s);
}

/** Build a minimal 24-bit BI_RGB BMP in a stack buffer (header + rows).
 * w*h<=64 cells; rows padded to 4 bytes. Returns total bytes. */
static size_t test_bmp_build(uint8_t *buf, int w, int h, const uint8_t *bgr_top_down)
{
    uint32_t stride = ((uint32_t)w * 3u + 3u) & ~3u;
    uint32_t img = stride * (uint32_t)h;
    uint32_t total = 54 + img;
    int y;

    memset(buf, 0, total);
    buf[0] = 'B';
    buf[1] = 'M';
    buf[2] = (uint8_t)total;
    buf[3] = (uint8_t)(total >> 8);
    buf[10] = 54;
    buf[14] = 40;
    buf[18] = (uint8_t)w;
    buf[22] = (uint8_t)h;
    buf[26] = 1;
    buf[28] = 24;
    buf[34] = (uint8_t)img;
    buf[35] = (uint8_t)(img >> 8);
    /* Pixels bottom-up: file row 0 = caller's last row. */
    for (y = 0; y < h; y++) {
        memcpy(buf + 54 + (uint32_t)y * stride,
               bgr_top_down + (uint32_t)(h - 1 - y) * (uint32_t)w * 3u,
               (uint32_t)w * 3u);
    }
    return total;
}

void test_gfx_bmp_parse_ok(void)
{
    /* 4x2 red/green checker: BGR triples top-down. */
    uint8_t px[2 * 4 * 3] = {
        0,0,255, 0,255,0, 0,0,255, 0,255,0,
        0,255,0, 0,0,255, 0,255,0, 0,0,255,
    };
    uint8_t buf[54 + 2 * 12];
    gfx_bmp_info_t info;

    test_bmp_build(buf, 4, 2, px);
    TEST_ASSERT_TRUE(gfx_bmp_parse_header(buf, sizeof(buf), &info));
    TEST_ASSERT_EQUAL_INT(4, info.w);
    TEST_ASSERT_EQUAL_INT(2, info.h);
    TEST_ASSERT_EQUAL_UINT32(54, info.data_offset);
    TEST_ASSERT_EQUAL_UINT32(12, info.row_stride);
}

void test_gfx_bmp_parse_rejects(void)
{
    uint8_t px[4 * 3] = {0};
    uint8_t buf[54 + 4];
    uint8_t tmp[54 + 4];
    gfx_bmp_info_t info;

    test_bmp_build(buf, 1, 1, px);
    /* Truncated header. */
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(buf, 20, &info));
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(NULL, sizeof(buf), &info));
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(buf, sizeof(buf), NULL));
    /* Bad signature. */
    memcpy(tmp, buf, sizeof(tmp));
    tmp[0] = 'X';
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(tmp, sizeof(tmp), &info));
    /* 32 bpp. */
    memcpy(tmp, buf, sizeof(tmp));
    tmp[28] = 32;
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(tmp, sizeof(tmp), &info));
    /* RLE compression. */
    memcpy(tmp, buf, sizeof(tmp));
    tmp[30] = 1;
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(tmp, sizeof(tmp), &info));
    /* Negative height (top-down). */
    memcpy(tmp, buf, sizeof(tmp));
    tmp[22] = 0xFF;
    tmp[23] = 0xFF;
    tmp[24] = 0xFF;
    tmp[25] = 0xFF;
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(tmp, sizeof(tmp), &info));
    /* Zero width. */
    memcpy(tmp, buf, sizeof(tmp));
    tmp[18] = 0;
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(tmp, sizeof(tmp), &info));
    /* Width over the sprite cap. */
    memcpy(tmp, buf, sizeof(tmp));
    tmp[18] = (uint8_t)(GFX_SPR_MAX + 1);
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(tmp, sizeof(tmp), &info));
    /* Pixel data overruns the buffer. */
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(buf, sizeof(buf) - 1, &info));
}

void test_gfx_bmp_decode_565(void)
{
    /* 2x1: red then blue (BGR triples). */
    uint8_t px[2 * 3] = {0, 0, 255, 255, 0, 0};
    uint8_t buf[54 + 8];
    gfx_bmp_info_t info;
    gfx_surface_t s = {0};
    size_t n;

    n = test_bmp_build(buf, 2, 1, px);
    TEST_ASSERT_TRUE(gfx_bmp_parse_header(buf, n, &info));
    TEST_ASSERT_TRUE(gfx_bmp_decode_565(buf, n, &info, &s));
    TEST_ASSERT_EQUAL_INT(2, s.w);
    TEST_ASSERT_EQUAL_INT(1, s.h);
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x001F, gfx_surface_get(&s, 1, 0));
    gfx_surface_free(&s);
    /* NULL-safe. */
    TEST_ASSERT_FALSE(gfx_bmp_decode_565(NULL, n, &info, &s));
    TEST_ASSERT_FALSE(gfx_bmp_decode_565(buf, n, NULL, &s));
    TEST_ASSERT_FALSE(gfx_bmp_decode_565(buf, n, &info, NULL));
}

/** Build a BMP with selectable bpp/orientation (BGRA/BGR triples top-down). */
static size_t test_bmp_build_ex(uint8_t *buf, int w, int h, int bpp, bool top_down,
                                const uint8_t *pixels_top_down)
{
    int bytes = bpp / 8;
    uint32_t stride = ((uint32_t)w * (uint32_t)bytes + 3u) & ~3u;
    uint32_t img = stride * (uint32_t)h;
    uint32_t total = 54 + img;
    int32_t hh = top_down ? -h : h;
    int y;

    memset(buf, 0, total);
    buf[0] = 'B';
    buf[1] = 'M';
    buf[2] = (uint8_t)total;
    buf[3] = (uint8_t)(total >> 8);
    buf[10] = 54;
    buf[14] = 40;
    buf[18] = (uint8_t)w;
    buf[19] = (uint8_t)(w >> 8);
    buf[22] = (uint8_t)(hh & 0xFF);
    buf[23] = (uint8_t)((hh >> 8) & 0xFF);
    buf[24] = (uint8_t)((hh >> 16) & 0xFF);
    buf[25] = (uint8_t)((hh >> 24) & 0xFF);
    buf[26] = 1;
    buf[28] = (uint8_t)bpp;
    buf[29] = (uint8_t)(bpp >> 8);
    buf[34] = (uint8_t)img;
    buf[35] = (uint8_t)(img >> 8);
    for (y = 0; y < h; y++) {
        const uint8_t *src = top_down
                                 ? pixels_top_down + (uint32_t)y * (uint32_t)w * (uint32_t)bytes
                                 : pixels_top_down + (uint32_t)(h - 1 - y) * (uint32_t)w * (uint32_t)bytes;
        memcpy(buf + 54 + (uint32_t)y * stride, src, (uint32_t)w * (uint32_t)bytes);
    }
    return total;
}

void test_gfx_bmp_ex_32bit_top_down(void)
{
    /* 2x2 top-down BGRA: red, green / blue, white. */
    uint8_t px[2 * 2 * 4] = {
        0, 0, 255, 255, 0, 255, 0, 255,
        255, 0, 0, 255, 255, 255, 255, 255,
    };
    uint8_t buf[54 + 2 * 8];
    gfx_bmp_info_t info;
    gfx_surface_t s = {0};
    size_t n;

    n = test_bmp_build_ex(buf, 2, 2, 32, true, px);
    TEST_ASSERT_TRUE(gfx_bmp_parse_header_ex(buf, n, &info, GFX_IMAGE_MAX_W, GFX_IMAGE_MAX_H));
    TEST_ASSERT_EQUAL_INT(2, info.w);
    TEST_ASSERT_EQUAL_INT(2, info.h);
    TEST_ASSERT_EQUAL_UINT16(32, info.bpp);
    TEST_ASSERT_TRUE(info.top_down);
    /* The strict sprite wrapper still rejects 32-bit / top-down (and zeroes
     * info on rejection), so re-parse before decoding. */
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(buf, n, &info));
    TEST_ASSERT_TRUE(gfx_bmp_parse_header_ex(buf, n, &info, GFX_IMAGE_MAX_W, GFX_IMAGE_MAX_H));

    TEST_ASSERT_TRUE(gfx_bmp_decode_565(buf, n, &info, &s));
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x07E0, gfx_surface_get(&s, 1, 0));
    TEST_ASSERT_EQUAL_UINT16(0x001F, gfx_surface_get(&s, 0, 1));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 1, 1));
    gfx_surface_free(&s);
}

void test_gfx_bmp_ex_large_and_scaled(void)
{
    /* 70x2 24-bit bottom-up (> GFX_SPR_MAX in width, tiny in bytes): the sprite
     * wrapper rejects it by size, the general parser accepts it, and a scaled
     * decode samples it to any target. */
    uint8_t px[70 * 2 * 3];
    uint8_t buf[54 + 2 * 212];
    gfx_bmp_info_t info;
    gfx_surface_t s = {0};
    size_t n;

    memset(px, 0, sizeof(px));
    /* Left half red, right half blue (BGR). */
    for (int y = 0; y < 2; y++) {
        for (int x = 0; x < 70; x++) {
            uint8_t *p = px + ((size_t)y * 70 + (size_t)x) * 3;
            if (x < 35) { p[2] = 255; } else { p[0] = 255; }
        }
    }
    n = test_bmp_build_ex(buf, 70, 2, 24, false, px);
    TEST_ASSERT_TRUE(gfx_bmp_parse_header_ex(buf, n, &info, GFX_IMAGE_MAX_W, GFX_IMAGE_MAX_H));
    TEST_ASSERT_FALSE(gfx_bmp_parse_header(buf, n, &info)); /* width > GFX_SPR_MAX (zeroes info) */
    TEST_ASSERT_TRUE(gfx_bmp_parse_header_ex(buf, n, &info, GFX_IMAGE_MAX_W, GFX_IMAGE_MAX_H));

    TEST_ASSERT_TRUE(gfx_bmp_decode_scaled_565(buf, n, &info, 10, 2, &s));
    TEST_ASSERT_EQUAL_INT(10, s.w);
    TEST_ASSERT_EQUAL_INT(2, s.h);
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&s, 0, 0));  /* red half */
    TEST_ASSERT_EQUAL_UINT16(0x001F, gfx_surface_get(&s, 9, 1));  /* blue half */
    gfx_surface_free(&s);
}

void test_gfx_bmp_fit(void)
{
    int w;
    int h;

    gfx_bmp_fit(100, 50, 40, 40, &w, &h);
    TEST_ASSERT_EQUAL_INT(40, w);
    TEST_ASSERT_EQUAL_INT(20, h);

    gfx_bmp_fit(50, 100, 40, 40, &w, &h);
    TEST_ASSERT_EQUAL_INT(20, w);
    TEST_ASSERT_EQUAL_INT(40, h);

    /* Never upscales a source that already fits. */
    gfx_bmp_fit(10, 10, 40, 40, &w, &h);
    TEST_ASSERT_EQUAL_INT(10, w);
    TEST_ASSERT_EQUAL_INT(10, h);

    /* Degenerate input is clamped, never zero. */
    gfx_bmp_fit(0, 0, 40, 40, &w, &h);
    TEST_ASSERT_TRUE(w >= 1 && h >= 1);
}

void test_gfx_blit_scaled(void)
{
    gfx_surface_t dst = {0};
    gfx_surface_t src = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&dst, 4, 4));
    TEST_ASSERT_TRUE(gfx_surface_alloc(&src, 2, 2));
    gfx_surface_clear(&dst, 0x0000);
    gfx_surface_pixel(&src, 0, 0, 0xF800);
    gfx_surface_pixel(&src, 1, 0, 0x07E0);
    gfx_surface_pixel(&src, 0, 1, 0x001F);
    gfx_surface_pixel(&src, 1, 1, 0xFFFF);

    gfx_surface_blit_scaled(&dst, &src, 0, 0, 4, 4, false, 0);
    /* Nearest: each source pixel fills a 2x2 quadrant. */
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&dst, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x07E0, gfx_surface_get(&dst, 3, 0));
    TEST_ASSERT_EQUAL_UINT16(0x001F, gfx_surface_get(&dst, 0, 3));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&dst, 3, 3));

    gfx_surface_free(&src);
    gfx_surface_free(&dst);
}

void test_gfx_rotate_cw(void)
{
    gfx_surface_t src = {0};
    gfx_surface_t out = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&src, 2, 2));
    gfx_surface_pixel(&src, 0, 0, 0xF800);
    gfx_surface_pixel(&src, 1, 0, 0x07E0);
    gfx_surface_pixel(&src, 0, 1, 0x001F);
    gfx_surface_pixel(&src, 1, 1, 0xFFFF);

    /* One quarter turn: (x,y) -> (h-1-y,x). */
    TEST_ASSERT_TRUE(gfx_surface_rotate_cw(&src, 1, &out));
    TEST_ASSERT_EQUAL_INT(2, out.w);
    TEST_ASSERT_EQUAL_INT(2, out.h);
    TEST_ASSERT_EQUAL_UINT16(0x001F, gfx_surface_get(&out, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&out, 1, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&out, 0, 1));
    TEST_ASSERT_EQUAL_UINT16(0x07E0, gfx_surface_get(&out, 1, 1));
    gfx_surface_free(&out);

    /* Half turn swaps both axes; non-square swaps dimensions. */
    TEST_ASSERT_TRUE(gfx_surface_rotate_cw(&src, 2, &out));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&out, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x07E0, gfx_surface_get(&out, 0, 1));
    gfx_surface_free(&out);

    /* Zero turns copies; NULL-safe failure clears the output. */
    TEST_ASSERT_TRUE(gfx_surface_rotate_cw(&src, 0, &out));
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&out, 0, 0));
    gfx_surface_free(&out);
    TEST_ASSERT_FALSE(gfx_surface_rotate_cw(NULL, 1, &out));
    TEST_ASSERT_NULL(out.px);
    TEST_ASSERT_FALSE(gfx_surface_rotate_cw(&src, 1, NULL));

    gfx_surface_free(&src);
}

void test_gfx_blit_clip_transparent(void)
{
    gfx_surface_t dst = {0};
    gfx_surface_t src = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&dst, 4, 4));
    TEST_ASSERT_TRUE(gfx_surface_alloc(&src, 2, 2));
    gfx_surface_clear(&dst, 0x0000);
    gfx_surface_pixel(&src, 0, 0, 0xF800);
    gfx_surface_pixel(&src, 1, 0, 0x07E0);
    gfx_surface_pixel(&src, 0, 1, 0x001F);
    gfx_surface_pixel(&src, 1, 1, 0xFFFF);
    /* Plain blit at (1,1). */
    gfx_surface_blit(&dst, &src, 1, 1, false, 0x0000);
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&dst, 1, 1));
    TEST_ASSERT_EQUAL_UINT16(0x07E0, gfx_surface_get(&dst, 2, 1));
    TEST_ASSERT_EQUAL_UINT16(0x001F, gfx_surface_get(&dst, 1, 2));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&dst, 2, 2));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&dst, 0, 0));
    /* Clipped blit at (-1,-1): only src(1,1) lands on dst(0,0). */
    gfx_surface_clear(&dst, 0x0000);
    gfx_surface_blit(&dst, &src, -1, -1, false, 0x0000);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&dst, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&dst, 1, 0));
    /* Transparent: white skipped, rest lands. */
    gfx_surface_clear(&dst, 0x1234);
    gfx_surface_blit(&dst, &src, 0, 0, true, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&dst, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x1234, gfx_surface_get(&dst, 1, 1));
    /* NULL-safe. */
    gfx_surface_blit(NULL, &src, 0, 0, false, 0);
    gfx_surface_blit(&dst, NULL, 0, 0, false, 0);
    gfx_surface_free(&dst);
    gfx_surface_free(&src);
}

void test_gfx_565_to_888_row(void)
{
    uint16_t src[3] = {0xF800, 0x07E0, 0x001F};
    uint8_t dst[9] = {0};

    gfx_565_to_888_row(dst, src, 3);
    /* BGR triples: red -> {0,0,248}, green -> {0,252,0}, blue -> {248,0,0}. */
    TEST_ASSERT_EQUAL_UINT8(0, dst[0]);
    TEST_ASSERT_EQUAL_UINT8(0, dst[1]);
    TEST_ASSERT_EQUAL_UINT8(248, dst[2]);
    TEST_ASSERT_EQUAL_UINT8(0, dst[3]);
    TEST_ASSERT_EQUAL_UINT8(252, dst[4]);
    TEST_ASSERT_EQUAL_UINT8(0, dst[5]);
    TEST_ASSERT_EQUAL_UINT8(248, dst[6]);
    TEST_ASSERT_EQUAL_UINT8(0, dst[7]);
    TEST_ASSERT_EQUAL_UINT8(0, dst[8]);
    gfx_565_to_888_row(NULL, src, 3); /* NULL-safe */
    gfx_565_to_888_row(dst, NULL, 3);
}

void test_gfx_hline_vline_clip(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 8, 4));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_hline(&s, 2, 1, 4, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 2, 1));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 5, 1));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 1, 1));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 6, 1));
    /* Left/right clipping. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_hline(&s, -2, 2, 4, 0xFFFF);   /* covers x=0,1 */
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 0, 2));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 1, 2));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 2, 2));
    gfx_surface_hline(&s, 6, 3, 5, 0xFFFF);    /* covers x=6,7 */
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 6, 3));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 7, 3));
    /* Vertical span + no-ops. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_vline(&s, 3, 0, 2, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 3, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 3, 1));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 3, 2));
    gfx_surface_hline(&s, 0, 0, 0, 0xFFFF);
    gfx_surface_hline(&s, 0, 99, 4, 0xFFFF);
    gfx_surface_vline(&s, 0, 0, -1, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));
    gfx_surface_hline(NULL, 0, 0, 4, 0xFFFF); /* NULL-safe */
    gfx_surface_free(&s);
}

void test_gfx_triangle_fill_outline(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 16, 16));
    /* Right triangle (0,0)-(15,0)-(0,15): hypotenuse is x+y=15. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_triangle(&s, 0, 0, 15, 0, 0, 15, 0xFFFF, false);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 15, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 0, 15));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 3, 3));   /* interior */
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 12, 12)); /* outside */
    /* Filled: interior paints, outside stays clear. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_triangle(&s, 0, 0, 15, 0, 0, 15, 0xFFFF, true);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 3, 3));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 12, 12));
    /* Degenerate (collinear) falls back to the outline. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_triangle(&s, 0, 0, 10, 10, 20, 20, 0xFFFF, true);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 5, 5));
    gfx_surface_free(&s);
}

void test_gfx_polygon_fill_outline(void)
{
    gfx_surface_t s = {0};
    /* Concave "U": the notch center (5,6) must stay empty. */
    const int u[16] = {0, 0, 10, 0, 10, 10, 7, 10, 7, 3, 3, 3, 3, 10, 0, 10};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 12, 12));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_polygon(&s, u, 8, 0xFFFF, true);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 1, 1));  /* top bar */
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 5, 1));  /* top bar */
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 1, 6));  /* left arm */
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 8, 6));  /* right arm */
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 5, 6));  /* notch */
    /* Outline mode: interior empty, edge vertex set. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_polygon(&s, u, 8, 0xFFFF, false);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 1, 1));
    /* NULL-safe. */
    gfx_surface_polygon(&s, NULL, 8, 0xFFFF, true);
    gfx_surface_polygon(NULL, u, 8, 0xFFFF, true);
    gfx_surface_free(&s);
}

void test_gfx_ellipse(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 21, 21));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_ellipse(&s, 10, 10, 8, 4, 0xFFFF, true);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 10, 10)); /* center */
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 18, 10)); /* +rx */
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 10, 14)); /* +ry */
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 18, 14)); /* corner */
    /* Outline: center empty, cardinal set. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_ellipse(&s, 10, 10, 8, 4, 0xFFFF, false);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 10, 10));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 18, 10));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 10, 14));
    /* Degenerate radii. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_ellipse(&s, 5, 5, 0, 3, 0xFFFF, false);  /* vertical line */
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 5, 2));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 5, 8));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_ellipse(&s, 5, 5, 3, 0, 0xFFFF, false);  /* horizontal line */
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 2, 5));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 8, 5));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_ellipse(&s, 5, 5, 0, 0, 0xFFFF, false);  /* single pixel */
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 5, 5));
    gfx_surface_free(&s);
}

void test_gfx_flood_fill(void)
{
    gfx_surface_t s = {0};
    int n;

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 8, 8));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_rect(&s, 1, 1, 6, 6, 0xF800, false);  /* hollow box */
    /* Interior is 4x4 = 16 pixels. */
    n = gfx_surface_flood_fill(&s, 3, 3, 0xFFFF);
    TEST_ASSERT_EQUAL_INT(16, n);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 2, 2));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 5, 5));
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&s, 1, 1));  /* border held */
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));  /* outside held */
    /* Outer region is 64 - 36 = 28 pixels; the border keeps it out. */
    n = gfx_surface_flood_fill(&s, 0, 0, 0x07E0);
    TEST_ASSERT_EQUAL_INT(28, n);
    TEST_ASSERT_EQUAL_UINT16(0x07E0, gfx_surface_get(&s, 7, 7));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 3, 3));  /* interior held */
    /* No-op on the target color and out-of-bounds / NULL. */
    TEST_ASSERT_EQUAL_INT(0, gfx_surface_flood_fill(&s, 0, 0, 0x07E0));
    TEST_ASSERT_EQUAL_INT(0, gfx_surface_flood_fill(&s, -1, 0, 0xFFFF));
    TEST_ASSERT_EQUAL_INT(0, gfx_surface_flood_fill(NULL, 0, 0, 0xFFFF));
    gfx_surface_free(&s);
}

void test_gfx_font_table(void)
{
    /* Glyph index = ch; space is blank, 'A' matches the generator. */
    const uint8_t *space = gfx_font8x8[' '];
    const uint8_t *A = gfx_font8x8['A'];

    TEST_ASSERT_EQUAL_INT(8, GFX_FONT_W);
    TEST_ASSERT_EQUAL_INT(8, GFX_FONT_H);
    TEST_ASSERT_EQUAL_INT(256, GFX_FONT_GLYPHS);
    for (int i = 0; i < GFX_FONT_H; i++) {
        TEST_ASSERT_EQUAL_UINT8(0, space[i]);
    }
    TEST_ASSERT_EQUAL_UINT8(0x18, A[0]);
    TEST_ASSERT_EQUAL_UINT8(0x3C, A[1]);
    TEST_ASSERT_EQUAL_UINT8(0x7E, A[4]);
}

void test_gfx_font_extended(void)
{
    /* Extended CP437 glyphs: box drawing (0xC9, 0xBB, 0xBC, 0xC8),
     * accented letters (0x80 'C', 0x82 'e', 0xA0 'a'), symbols (0xB1 '+-', 0xF7 '/'). */
#if P4_CONFIG_GFX_FONT_EXTENDED
    const uint8_t *box_ul = gfx_font8x8[0xC9];  /* ┌ */
    const uint8_t *box_ur = gfx_font8x8[0xBB];  /* ┐ */
    const uint8_t *box_ll = gfx_font8x8[0xC8];  /* └ */
    const uint8_t *box_lr = gfx_font8x8[0xBC];  /* ┘ */
    const uint8_t *accent_C = gfx_font8x8[0x80]; /* Ç */
    const uint8_t *accent_e = gfx_font8x8[0x82]; /* é */
    const uint8_t *accent_a = gfx_font8x8[0xA0]; /* á */
    const uint8_t *pm = gfx_font8x8[0xF1];      /* ± */
    const uint8_t *div = gfx_font8x8[0xF7];     /* ÷ */

    /* Box drawing chars should not be blank. */
    bool box_ul_nonempty = false, box_ur_nonempty = false;
    bool box_ll_nonempty = false, box_lr_nonempty = false;
    for (int i = 0; i < GFX_FONT_H; i++) {
        if (box_ul[i]) box_ul_nonempty = true;
        if (box_ur[i]) box_ur_nonempty = true;
        if (box_ll[i]) box_ll_nonempty = true;
        if (box_lr[i]) box_lr_nonempty = true;
    }
    TEST_ASSERT_TRUE(box_ul_nonempty);
    TEST_ASSERT_TRUE(box_ur_nonempty);
    TEST_ASSERT_TRUE(box_ll_nonempty);
    TEST_ASSERT_TRUE(box_lr_nonempty);

    /* Accented letters and symbols should not be blank. */
    bool accent_C_nonempty = false, accent_e_nonempty = false;
    bool accent_a_nonempty = false, pm_nonempty = false, div_nonempty = false;
    for (int i = 0; i < GFX_FONT_H; i++) {
        if (accent_C[i]) accent_C_nonempty = true;
        if (accent_e[i]) accent_e_nonempty = true;
        if (accent_a[i]) accent_a_nonempty = true;
        if (pm[i]) pm_nonempty = true;
        if (div[i]) div_nonempty = true;
    }
    TEST_ASSERT_TRUE(accent_C_nonempty);
    TEST_ASSERT_TRUE(accent_e_nonempty);
    TEST_ASSERT_TRUE(accent_a_nonempty);
    TEST_ASSERT_TRUE(pm_nonempty);
    TEST_ASSERT_TRUE(div_nonempty);
#else
    /* When extended font is disabled, extended glyphs should be empty. */
    const uint8_t *box_ul = gfx_font8x8[0xC9];
    for (int i = 0; i < GFX_FONT_H; i++) {
        TEST_ASSERT_EQUAL_UINT8(0, box_ul[i]);
    }
#endif
}


void test_gfx_text_render(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 32, 16));
    /* Width helper. */
    TEST_ASSERT_EQUAL_INT(16, gfx_text_width("AB", 1));
    TEST_ASSERT_EQUAL_INT(32, gfx_text_width("AB", 2));
    TEST_ASSERT_EQUAL_INT(0, gfx_text_width("AB", 0) - 16); /* scale<1 -> 1 */
    TEST_ASSERT_EQUAL_INT(0, gfx_text_width(NULL, 1));
    /* Scale 1: 'A' row 0 sets glyph columns 3..4 -> x=3,4. */
    gfx_surface_clear(&s, 0x0000);
    TEST_ASSERT_EQUAL_INT(8, gfx_surface_text(&s, 0, 0, "A", 0xFFFF, 0, false, 1));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 3, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 4, 0));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));
    /* Scale 2: each glyph pixel becomes a 2x2 block. */
    gfx_surface_clear(&s, 0x0000);
    TEST_ASSERT_EQUAL_INT(16, gfx_surface_text(&s, 0, 0, "A", 0xFFFF, 0, false, 2));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 6, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 7, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 8, 1));
    /* Background fill covers the glyph cell; transparent leaves it. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_text(&s, 0, 0, " ", 0xFFFF, 0x001F, true, 1);
    TEST_ASSERT_EQUAL_UINT16(0x001F, gfx_surface_get(&s, 0, 0));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_text(&s, 0, 0, " ", 0xFFFF, 0x001F, false, 1);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));
    /* Newline returns to the start column and advances a row. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_text(&s, 2, 2, "A\nA", 0xFFFF, 0, false, 1);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 5, 2));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 5, 10));
    gfx_surface_text(NULL, 0, 0, "A", 0xFFFF, 0, false, 1); /* NULL-safe */
    gfx_surface_text(&s, 0, 0, NULL, 0xFFFF, 0, false, 1);
    gfx_surface_free(&s);
}

void test_gfx_view_map(void)
{
    gfx_view_t v;
    int sx;
    int sy;

    /* World -10..10 over a 0-based 100x100 raster: edges land on borders. */
    gfx_view_set(&v, -10.0, 10.0, -10.0, 10.0, 0, 0, 100, 100);
    TEST_ASSERT_TRUE(gfx_view_map(&v, 0.0, 0.0, &sx, &sy));
    TEST_ASSERT_EQUAL_INT(50, sx);
    TEST_ASSERT_EQUAL_INT(49, sy);
    TEST_ASSERT_TRUE(gfx_view_map(&v, -10.0, 10.0, &sx, &sy));
    TEST_ASSERT_EQUAL_INT(0, sx);
    TEST_ASSERT_EQUAL_INT(0, sy);
    TEST_ASSERT_TRUE(gfx_view_map(&v, 10.0, -10.0, &sx, &sy));
    TEST_ASSERT_EQUAL_INT(99, sx);
    TEST_ASSERT_EQUAL_INT(99, sy);
    /* Just outside rounds outside. */
    TEST_ASSERT_FALSE(gfx_view_map(&v, 11.0, 0.0, &sx, &sy));
    TEST_ASSERT_FALSE(gfx_view_map(&v, 0.0, -11.0, &sx, &sy));
    /* TUI 1-based rect: (0,0) lands mid-grid and in range. */
    gfx_view_set(&v, -10.0, 10.0, -10.0, 10.0, 1, 1, 80, 25);
    TEST_ASSERT_TRUE(gfx_view_map(&v, 0.0, 0.0, &sx, &sy));
    TEST_ASSERT_EQUAL_INT(41, sx);
    TEST_ASSERT_EQUAL_INT(13, sy);
    /* Degenerate windows, non-finite input, NULLs. */
    gfx_view_set(&v, 5.0, 5.0, -10.0, 10.0, 0, 0, 100, 100);
    TEST_ASSERT_FALSE(gfx_view_map(&v, 0.0, 0.0, &sx, &sy));
    gfx_view_set(&v, -10.0, 10.0, -10.0, 10.0, 0, 0, 1, 100);
    TEST_ASSERT_FALSE(gfx_view_map(&v, 0.0, 0.0, &sx, &sy));
    gfx_view_set(&v, -10.0, 10.0, -10.0, 10.0, 0, 0, 100, 100);
    TEST_ASSERT_FALSE(gfx_view_map(&v, strtod("nan", NULL), 0.0, &sx, &sy));
    TEST_ASSERT_FALSE(gfx_view_map(NULL, 0.0, 0.0, &sx, &sy));
    TEST_ASSERT_FALSE(gfx_view_map(&v, 0.0, 0.0, NULL, &sy));
    gfx_view_set(NULL, 0.0, 1.0, 0.0, 1.0, 0, 0, 10, 10); /* NULL-safe */
}

void test_gfx_view_clip_line(void)
{
    gfx_view_t v;
    int ax;
    int ay;
    int bx;
    int by;

    gfx_view_set(&v, -10.0, 10.0, -10.0, 10.0, 0, 0, 100, 100);
    /* Fully inside: exact clipped endpoints. */
    TEST_ASSERT_TRUE(gfx_view_clip_line(&v, -5.0, -5.0, 5.0, 5.0, &ax, &ay, &bx, &by));
    TEST_ASSERT_EQUAL_INT(25, ax);
    TEST_ASSERT_EQUAL_INT(74, ay);
    TEST_ASSERT_EQUAL_INT(74, bx);
    TEST_ASSERT_EQUAL_INT(25, by);
    /* Crossing the left edge clips to column 0. */
    TEST_ASSERT_TRUE(gfx_view_clip_line(&v, -20.0, 0.0, 0.0, 0.0, &ax, &ay, &bx, &by));
    TEST_ASSERT_EQUAL_INT(0, ax);
    TEST_ASSERT_EQUAL_INT(49, ay);
    TEST_ASSERT_EQUAL_INT(50, bx);
    TEST_ASSERT_EQUAL_INT(49, by);
    /* Vertical span stays in column 50, rows 0..99. */
    TEST_ASSERT_TRUE(gfx_view_clip_line(&v, 0.0, -20.0, 0.0, 20.0, &ax, &ay, &bx, &by));
    TEST_ASSERT_EQUAL_INT(50, ax);
    TEST_ASSERT_EQUAL_INT(99, ay);
    TEST_ASSERT_EQUAL_INT(50, bx);
    TEST_ASSERT_EQUAL_INT(0, by);
    /* Fully outside, degenerate, non-finite, NULL. */
    TEST_ASSERT_FALSE(gfx_view_clip_line(&v, -20.0, 0.0, -15.0, 0.0, &ax, &ay, &bx, &by));
    gfx_view_set(&v, 1.0, 1.0, 0.0, 5.0, 0, 0, 100, 100);
    TEST_ASSERT_FALSE(gfx_view_clip_line(&v, 0.0, 0.0, 2.0, 2.0, &ax, &ay, &bx, &by));
    gfx_view_set(&v, -10.0, 10.0, -10.0, 10.0, 0, 0, 100, 100);
    TEST_ASSERT_FALSE(gfx_view_clip_line(&v, strtod("inf", NULL), 0.0, 1.0, 1.0, &ax, &ay, &bx, &by));
    TEST_ASSERT_FALSE(gfx_view_clip_line(NULL, 0.0, 0.0, 1.0, 1.0, &ax, &ay, &bx, &by));
    TEST_ASSERT_FALSE(gfx_view_clip_line(&v, 0.0, 0.0, 1.0, 1.0, NULL, &ay, &bx, &by));
}

void test_gfx_view_line_draws(void)
{
    gfx_surface_t s = {0};
    gfx_view_t v;

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 20, 20));
    gfx_surface_clear(&s, 0x0000);
    gfx_view_set(&v, -10.0, 10.0, -10.0, 10.0, 0, 0, 20, 20);
    TEST_ASSERT_TRUE(gfx_view_line(&v, &s, -10.0, 0.0, 10.0, 0.0, 0xFFFF));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 0, 9));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 19, 9));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));
    /* A far-outside segment never yields giant coordinates. */
    TEST_ASSERT_FALSE(gfx_view_line(&v, &s, -1e6, -1e6, -2e6, 5.0, 0xFFFF));
    TEST_ASSERT_FALSE(gfx_view_line(&v, NULL, 0.0, 0.0, 1.0, 1.0, 0xFFFF));
    gfx_surface_free(&s);
}

void test_gfx_view_nice_step(void)
{
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1.0, gfx_view_nice_step(10.0, 8));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 10.0, gfx_view_nice_step(95.0, 8));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.5, gfx_view_nice_step(3.0, 8));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.1, gfx_view_nice_step(1.0, 8));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1.0, gfx_view_nice_step(0.0, 8));
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1.0, gfx_view_nice_step(10.0, 0));
}

void test_gfx_frame_stats_intervals(void)
{
    gfx_frame_stats_t s;

    gfx_frame_stats_reset(&s);
    TEST_ASSERT_EQUAL_UINT32(0, s.frames);
    TEST_ASSERT_EQUAL_UINT32(0, gfx_frame_stats_avg_us(&s));
    TEST_ASSERT_DOUBLE_WITHIN(0.001, 0.0, gfx_frame_stats_fps(&s));

    /* First sample is the baseline only. */
    gfx_frame_stats_sample(&s, 1000);
    TEST_ASSERT_EQUAL_UINT32(0, s.frames);
    /* Three intervals: 30, 40, 50 ms -> avg 40 ms, min 30, max 50. */
    gfx_frame_stats_sample(&s, 1000 + 30000);
    gfx_frame_stats_sample(&s, 1000 + 70000);
    gfx_frame_stats_sample(&s, 1000 + 120000);
    TEST_ASSERT_EQUAL_UINT32(3, s.frames);
    TEST_ASSERT_EQUAL_UINT32(30000, s.min_us);
    TEST_ASSERT_EQUAL_UINT32(50000, s.max_us);
    TEST_ASSERT_EQUAL_UINT32(40000, gfx_frame_stats_avg_us(&s));
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 25.0, gfx_frame_stats_fps(&s));
    /* Jitter (population stddev of 30/40/50k) ~= 8165 us. */
    TEST_ASSERT_UINT32_WITHIN(50, 8165, gfx_frame_stats_jitter_us(&s));
}

void test_gfx_frame_stats_dropped(void)
{
    gfx_frame_stats_t s;
    char text[128];

    gfx_frame_stats_reset(&s);
    gfx_frame_stats_set_target_fps(&s, 30);      /* 33333 us target */
    gfx_frame_stats_sample(&s, 0);
    gfx_frame_stats_sample(&s, 33000);           /* on target */
    gfx_frame_stats_sample(&s, 66000);           /* on target */
    gfx_frame_stats_sample(&s, 66000 + 80000);   /* 80 ms -> dropped */
    TEST_ASSERT_EQUAL_UINT32(1, s.dropped);
    gfx_frame_stats_set_target_fps(&s, 0);
    TEST_ASSERT_EQUAL_UINT32(0, s.target_us);

    gfx_frame_stats_format(&s, text, sizeof(text));
    TEST_ASSERT_NOT_NULL(strstr(text, "frames="));
    TEST_ASSERT_NOT_NULL(strstr(text, "avg_us="));
    TEST_ASSERT_NOT_NULL(strstr(text, "dropped="));
    /* NULL / short-buffer safety. */
    TEST_ASSERT_EQUAL_INT(0, gfx_frame_stats_format(NULL, text, sizeof(text)));
    TEST_ASSERT_EQUAL_INT(0, gfx_frame_stats_format(&s, NULL, 0));
}

/* Additive toolkit extensions: each new raster entry point gets its own case.
 * The originals above are untouched, so their exact-pixel expectations stay
 * valid while these cover the new blended/sheet/layer behaviour. */

static void gfx_case_tilemap(void);
static void gfx_case_particles(void);
static void gfx_case_layers(void);

void test_gfx_blend_565(void)
{
    TEST_ASSERT_EQUAL_UINT16(0x1234, gfx_blend_565(0x1234, 0xFFFF, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_blend_565(0x1234, 0xFFFF, 256));
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_blend_565(0x0000, 0xFFFF, 128));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_blend_565(0x0000, 0xFFFF, 1));
    TEST_ASSERT_EQUAL_UINT16(0xC000, gfx_blend_565(0x0000, 0xF800, 200));
}

void test_gfx_line_aa(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 8, 8));
    /* Horizontal: gradient zero, so only the sampled row is covered. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_line_aa(&s, 0, 2, 7, 2, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 0, 2));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 3, 2));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 7, 2));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 3, 1));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 3, 3));
    /* 45 degrees: interior samples are half-covered on two rows; the two
     * endpoints are forced fully opaque. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_line_aa(&s, 0, 0, 4, 4, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&s, 1, 1));
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&s, 1, 2));
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&s, 2, 2));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 4, 4));
    /* Degenerate point and NULL surface are safe. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_line_aa(&s, 3, 3, 3, 3, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 3, 3));
    gfx_surface_line_aa(NULL, 0, 0, 4, 4, 0xFFFF);
    gfx_surface_free(&s);
}

void test_gfx_circle_aa(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 16, 16));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_circle_aa(&s, 8, 8, 3, 0xFFFF);
    /* The ring peaks between radii r and r+1; cardinal r pixels are half. */
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&s, 11, 8));
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&s, 5, 8));
    TEST_ASSERT_TRUE(gfx_surface_get(&s, 11, 9) != 0x0000);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 8, 8));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));
    /* r=0 paints one full pixel; a negative radius is ignored. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_circle_aa(&s, 3, 3, 0, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&s, 3, 3));
    gfx_surface_circle_aa(&s, 3, 3, -2, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 4, 4));
    gfx_surface_circle_aa(NULL, 8, 8, 3, 0xFFFF);
    gfx_surface_free(&s);
}

void test_gfx_rect_aa(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 8, 8));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_rect_aa(&s, 2, 2, 4, 3, 0xFFFF);
    /* Edge column and its outside neighbour share half coverage. */
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&s, 2, 2));
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&s, 1, 3));
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&s, 5, 4));
    /* Interior farther than one pixel from every border stays clear. */
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 3, 3));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));
    /* Degenerate rect and NULL surface are ignored. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_rect_aa(&s, 0, 0, 0, 5, 0xFFFF);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 0, 0));
    gfx_surface_rect_aa(NULL, 2, 2, 4, 3, 0xFFFF);
    gfx_surface_free(&s);
}

void test_gfx_gradient(void)
{
    gfx_surface_t s = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 4, 4));
    /* Horizontal: endpoints exact, one-third sample blended. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_gradient(&s, 0, 0, 4, 4, 0xF800, 0x001F, false);
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0xA80A, gfx_surface_get(&s, 1, 0));
    TEST_ASSERT_EQUAL_UINT16(0x001F, gfx_surface_get(&s, 3, 0));
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&s, 0, 3));
    /* Vertical: the same ramp runs down columns instead. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_gradient(&s, 0, 0, 4, 4, 0xF800, 0x001F, true);
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0xA80A, gfx_surface_get(&s, 3, 1));
    TEST_ASSERT_EQUAL_UINT16(0x001F, gfx_surface_get(&s, 0, 3));
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&s, 3, 0));
    /* Clipped rect: the ramp still spans the requested (partly offscreen)
     * rect, so visible pixel (0,0) sits at t=2/3 rather than at c0. */
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_gradient(&s, -2, -2, 4, 4, 0xF800, 0x001F, false);
    TEST_ASSERT_EQUAL_UINT16(0x5015, gfx_surface_get(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&s, 3, 3));
    gfx_surface_gradient(&s, 0, 0, 0, 4, 0xF800, 0x001F, false);
    gfx_surface_gradient(NULL, 0, 0, 4, 4, 0xF800, 0x001F, false);
    gfx_surface_free(&s);
}

void test_gfx_blit_atlas(void)
{
    gfx_surface_t sheet = {0};
    gfx_surface_t dst = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&sheet, 4, 4));
    TEST_ASSERT_TRUE(gfx_surface_alloc(&dst, 4, 4));
    gfx_surface_clear(&sheet, 0x0000);
    gfx_surface_pixel(&sheet, 0, 2, 0x1234);
    gfx_surface_pixel(&sheet, 1, 2, 0x5678);
    gfx_surface_pixel(&sheet, 0, 3, 0x9ABC);
    gfx_surface_pixel(&sheet, 1, 3, 0xDEF0);
    /* 2x2 cells in a 2-column grid: index 2 is the bottom-left cell, whose
     * four pixels are sheet rows 2..3, columns 0..1. */
    gfx_surface_clear(&dst, 0x0000);
    gfx_surface_blit_atlas(&dst, &sheet, 2, 2, 2, 2, 0, 0, false, 0);
    TEST_ASSERT_EQUAL_UINT16(0x1234, gfx_surface_get(&dst, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x5678, gfx_surface_get(&dst, 1, 0));
    TEST_ASSERT_EQUAL_UINT16(0x9ABC, gfx_surface_get(&dst, 0, 1));
    TEST_ASSERT_EQUAL_UINT16(0xDEF0, gfx_surface_get(&dst, 1, 1));
    /* Transparency uses the one blit rule: the key cell pixel is skipped. */
    gfx_surface_clear(&dst, 0x7777);
    gfx_surface_blit_atlas(&dst, &sheet, 2, 2, 2, 2, 0, 0, true, 0x1234);
    TEST_ASSERT_EQUAL_UINT16(0x7777, gfx_surface_get(&dst, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x5678, gfx_surface_get(&dst, 1, 0));
    /* Out-of-range index / bad geometry / NULL are all no-ops. */
    gfx_surface_clear(&dst, 0x0000);
    gfx_surface_blit_atlas(&dst, &sheet, 2, 2, 2, 4, 0, 0, false, 0);
    gfx_surface_blit_atlas(&dst, &sheet, 2, 2, 0, 0, 0, 0, false, 0);
    gfx_surface_blit_atlas(NULL, &sheet, 2, 2, 2, 0, 0, 0, false, 0);
    gfx_surface_blit_atlas(&dst, NULL, 2, 2, 2, 0, 0, 0, false, 0);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&dst, 0, 0));
    gfx_surface_free(&dst);
    gfx_surface_free(&sheet);
}

void test_gfx_composite(void)
{
    gfx_surface_t dst = {0};
    gfx_surface_t src = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&dst, 2, 2));
    TEST_ASSERT_TRUE(gfx_surface_alloc(&src, 2, 2));
    gfx_surface_clear(&src, 0xFFFF);
    /* Alpha 0 leaves the layer alone; half alpha blends to the shared
     * 0x8410 midpoint; full alpha replaces it. */
    gfx_surface_clear(&dst, 0x0000);
    gfx_surface_composite(&dst, &src, 0, 0, 0);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&dst, 0, 0));
    gfx_surface_composite(&dst, &src, 0, 0, 128);
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&dst, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&dst, 1, 1));
    gfx_surface_composite(&dst, &src, 0, 0, 256);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&dst, 0, 0));
    /* Offset + clipping: only the overlapping cells change. */
    gfx_surface_clear(&dst, 0x0000);
    gfx_surface_composite(&dst, &src, 1, 1, 256);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&dst, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&dst, 1, 1));
    /* Keyed layer: the key pixel is skipped, the rest is blended. */
    gfx_surface_clear(&dst, 0x1234);
    gfx_surface_clear(&src, 0xFFFF);
    gfx_surface_pixel(&src, 0, 0, 0x0000);
    gfx_surface_composite_keyed(&dst, &src, 0, 0, 256, 0x0000);
    TEST_ASSERT_EQUAL_UINT16(0x1234, gfx_surface_get(&dst, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&dst, 1, 0));
    /* NULL surfaces are safe. */
    gfx_surface_composite(NULL, &src, 0, 0, 128);
    gfx_surface_composite(&dst, NULL, 0, 0, 128);
    gfx_surface_composite_keyed(NULL, &src, 0, 0, 128, 0);
    gfx_surface_free(&src);
    gfx_surface_free(&dst);

    /* Bounded game helpers run from this already-registered case: the test
     * runners live outside this file's scope, so the new pure cases are static
     * helpers called here rather than left declared-but-unrun. */
    gfx_case_tilemap();
    gfx_case_particles();
    gfx_case_layers();
}

/** Tilemaps: bounds, packed flags, flips/rotation and ascending-z drawing.
 *  Every stamp must match the one atlas blit core's pixel-exact output. */
static void gfx_case_tilemap(void)
{
    gfx_surface_t sheet = {0};
    gfx_surface_t top = {0};
    gfx_surface_t dst = {0};
    gfx_tilemap_t map;

    TEST_ASSERT_TRUE(gfx_surface_alloc(&sheet, 4, 4));
    gfx_surface_clear(&sheet, 0x0000);
    gfx_surface_pixel(&sheet, 0, 2, 0x1234);
    gfx_surface_pixel(&sheet, 1, 2, 0x5678);
    gfx_surface_pixel(&sheet, 0, 3, 0x9ABC);
    gfx_surface_pixel(&sheet, 1, 3, 0xDEF0);
    gfx_surface_pixel(&sheet, 2, 0, 0x2468);

    TEST_ASSERT_FALSE(gfx_tilemap_create(NULL, "x", &sheet, 2, 2, 2, 2, 0, false, 0));
    TEST_ASSERT_FALSE(gfx_tilemap_create(&map, "x", &sheet, 3, 2, 2, 2, 0, false, 0));
    TEST_ASSERT_TRUE(gfx_tilemap_create(&map, "terrain", &sheet, 2, 2, 2, 2,
                                        2, false, 0x0000));
    TEST_ASSERT_EQUAL_STRING("terrain", map.name);
    TEST_ASSERT_EQUAL_INT(0, (int)gfx_tilemap_get(&map, 0, 0));
    TEST_ASSERT_FALSE(gfx_tilemap_set(&map, -1, 0, 0, 0));
    TEST_ASSERT_FALSE(gfx_tilemap_set(&map, 0, 2, 0, 0));
    TEST_ASSERT_TRUE(gfx_tilemap_set(&map, 0, 0, 2, 0));
    TEST_ASSERT_TRUE(gfx_tilemap_set(&map, 1, 0, 2, GFX_TILE_FLIP_X));
    TEST_ASSERT_TRUE(gfx_tilemap_set(&map, 0, 1, 2, GFX_TILE_ROT90));
    TEST_ASSERT_TRUE(gfx_tilemap_set(&map, 1, 1, 2, GFX_TILE_HIDDEN));
    TEST_ASSERT_EQUAL_UINT32((2u | (GFX_TILE_FLIP_X << 16)), gfx_tilemap_get(&map, 1, 0));

    TEST_ASSERT_TRUE(gfx_surface_alloc(&dst, 4, 4));
    gfx_surface_clear(&dst, 0x7777);
    gfx_tilemap_draw(&map, &dst, 0, 0);
    /* Plain cell. */
    TEST_ASSERT_EQUAL_UINT16(0x1234, gfx_surface_get(&dst, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x5678, gfx_surface_get(&dst, 1, 0));
    TEST_ASSERT_EQUAL_UINT16(0x9ABC, gfx_surface_get(&dst, 0, 1));
    TEST_ASSERT_EQUAL_UINT16(0xDEF0, gfx_surface_get(&dst, 1, 1));
    /* Flip-X cell. */
    TEST_ASSERT_EQUAL_UINT16(0x5678, gfx_surface_get(&dst, 2, 0));
    TEST_ASSERT_EQUAL_UINT16(0x1234, gfx_surface_get(&dst, 3, 0));
    TEST_ASSERT_EQUAL_UINT16(0xDEF0, gfx_surface_get(&dst, 2, 1));
    /* Rotate-90 cell: [c a; d b]. */
    TEST_ASSERT_EQUAL_UINT16(0x9ABC, gfx_surface_get(&dst, 0, 2));
    TEST_ASSERT_EQUAL_UINT16(0x1234, gfx_surface_get(&dst, 1, 2));
    TEST_ASSERT_EQUAL_UINT16(0xDEF0, gfx_surface_get(&dst, 0, 3));
    TEST_ASSERT_EQUAL_UINT16(0x5678, gfx_surface_get(&dst, 1, 3));
    /* Hidden cell leaves the destination untouched. */
    TEST_ASSERT_EQUAL_UINT16(0x7777, gfx_surface_get(&dst, 2, 2));

    /* Tile extraction indexes the SHEET's atlas width (4/2 = 2 columns), not
     * the map's 1-column width: index 1 must read sheet cell (1,0). */
    {
        gfx_tilemap_t wide;

        TEST_ASSERT_TRUE(gfx_tilemap_create(&wide, "wide", &sheet, 1, 1, 2, 2,
                                            0, false, 0));
        TEST_ASSERT_TRUE(gfx_tilemap_set(&wide, 0, 0, 1, 0));
        gfx_surface_clear(&dst, 0x0000);
        gfx_tilemap_draw(&wide, &dst, 0, 0);
        TEST_ASSERT_EQUAL_UINT16(0x2468, gfx_surface_get(&dst, 0, 0));
        gfx_tilemap_free(&wide);
    }

    /* Layer order: a later array entry with higher z paints over the first. */
    TEST_ASSERT_TRUE(gfx_surface_alloc(&top, 2, 2));
    gfx_surface_clear(&top, 0x0F0F);
    {
        gfx_tilemap_t *maps[2];
        gfx_tilemap_t over;

        TEST_ASSERT_TRUE(gfx_tilemap_create(&over, "over", &top, 1, 1, 2, 2,
                                            9, false, 0));
        TEST_ASSERT_TRUE(gfx_tilemap_set(&over, 0, 0, 0, 0));
        maps[0] = &over;
        maps[1] = &map;
        gfx_surface_clear(&dst, 0x0000);
        gfx_tilemap_draw_all(maps, 2, &dst, 0, 0);
        TEST_ASSERT_EQUAL_UINT16(0x0F0F, gfx_surface_get(&dst, 0, 0));
        gfx_tilemap_free(&over);
    }
    gfx_tilemap_free(&map);
    TEST_ASSERT_EQUAL_UINT32(0, gfx_tilemap_get(&map, 0, 0));
    gfx_tilemap_draw(&map, &dst, 0, 0); /* NULL sheet after free: no-op. */
    gfx_surface_free(&top);
    gfx_surface_free(&dst);
    gfx_surface_free(&sheet);
}

/** Particles: fixed-seed replay, 8.8 step math and a bounded pool. */
static void gfx_case_particles(void)
{
    gfx_surface_t dst = {0};
    gfx_emitter_t a;
    gfx_emitter_t b;

    gfx_emitter_reset(&a, 12345u);
    gfx_emitter_reset(&b, 12345u);
    TEST_ASSERT_EQUAL_INT(0, gfx_emitter_live(&a));
    TEST_ASSERT_EQUAL_INT(4, gfx_emitter_emit(&a, 4, 10, 10, 0, 0xF800, 24));
    TEST_ASSERT_EQUAL_INT(4, gfx_emitter_emit(&b, 4, 10, 10, 0, 0xF800, 24));
    TEST_ASSERT_EQUAL_INT(4, gfx_emitter_live(&a));
    /* Same seed + same calls => byte-identical pool (deterministic host hook). */
    TEST_ASSERT_EQUAL_MEMORY(&a, &b, sizeof(gfx_emitter_t));
    TEST_ASSERT_EQUAL_INT(4, gfx_emitter_step(&a, 1, 16));
    /* Seed 12345, spread 0: first particle vx=-77, vy=-75; after one step at
     * gravity 16 its 8.8 position is (2483,2501). */
    TEST_ASSERT_EQUAL_INT(2483, a.p[0].x);
    TEST_ASSERT_EQUAL_INT(2501, a.p[0].y);
    TEST_ASSERT_EQUAL_INT(-59, a.p[0].vy);
    TEST_ASSERT_EQUAL_UINT16(23, a.p[0].life);
    TEST_ASSERT_TRUE(gfx_surface_alloc(&dst, 32, 32));
    gfx_surface_clear(&dst, 0x0000);
    gfx_emitter_draw(&a, &dst, 0, 0);
    TEST_ASSERT_TRUE(gfx_surface_get(&dst, 9, 9) != 0x0000);
    /* Out-of-life particles retire; the pool never exceeds its bound. */
    TEST_ASSERT_EQUAL_INT(0, gfx_emitter_step(&a, 24, 16));
    TEST_ASSERT_EQUAL_INT(0, gfx_emitter_live(&a));
    TEST_ASSERT_EQUAL_INT(GFX_PARTICLE_MAX,
                          gfx_emitter_emit(&a, GFX_PARTICLE_MAX + 50,
                                           0, 0, 2, 0x001F, 8));
    TEST_ASSERT_EQUAL_UINT32(0u, gfx_rand_next(NULL));
    gfx_emitter_reset(NULL, 1u);
    gfx_surface_free(&dst);
}

/** Layers: dirty-rect clipping, alpha through the one composite, z order. */
static void gfx_case_layers(void)
{
    gfx_surface_t src = {0};
    gfx_surface_t dst = {0};
    gfx_layer_t layer;
    int x, y, w, h;

    TEST_ASSERT_TRUE(gfx_surface_alloc(&src, 4, 4));
    TEST_ASSERT_TRUE(gfx_surface_alloc(&dst, 4, 4));
    gfx_surface_clear(&src, 0xFFFF);
    gfx_surface_clear(&dst, 0x0000);
    gfx_layer_bind(&layer, "cloud", &src, 1, 1, 128, 3);
    TEST_ASSERT_EQUAL_UINT32(128, layer.alpha);
    TEST_ASSERT_FALSE(gfx_layer_dirty_rect(&layer, &x, &y, &w, &h));
    /* Layer-local (1,1,2,1) maps to destination (2,2,2,1). */
    TEST_ASSERT_TRUE(gfx_layer_mark_dirty(&layer, 1, 1, 2, 1));
    TEST_ASSERT_TRUE(gfx_layer_dirty_rect(&layer, &x, &y, &w, &h));
    TEST_ASSERT_EQUAL_INT(2, x);
    TEST_ASSERT_EQUAL_INT(2, y);
    TEST_ASSERT_EQUAL_INT(2, w);
    TEST_ASSERT_EQUAL_INT(1, h);
    gfx_layer_present(&dst, &layer);
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&dst, 2, 2));
    TEST_ASSERT_EQUAL_UINT16(0x8410, gfx_surface_get(&dst, 3, 2));
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&dst, 1, 1));
    TEST_ASSERT_FALSE(layer.dirty);
    /* A clean layer presents nothing, even with alpha>0. */
    gfx_layer_present(&dst, &layer);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&dst, 1, 1));
    /* Hidden layers keep their dirty rect but never paint. */
    layer.visible = false;
    TEST_ASSERT_TRUE(gfx_layer_mark_dirty(&layer, 0, 0, 2, 2));
    gfx_layer_present(&dst, &layer);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&dst, 1, 1));
    layer.visible = true;
    /* Union of two rects; alpha clamped to 256 makes an opaque copy. */
    TEST_ASSERT_TRUE(gfx_layer_mark_dirty(&layer, 2, 2, 1, 1));
    TEST_ASSERT_TRUE(gfx_layer_dirty_rect(&layer, &x, &y, &w, &h));
    TEST_ASSERT_EQUAL_INT(1, x);
    TEST_ASSERT_EQUAL_INT(1, y);
    TEST_ASSERT_EQUAL_INT(3, w); /* union of (0,0,2,2) and (2,2,1,1) */
    TEST_ASSERT_EQUAL_INT(3, h);
    gfx_layer_bind(&layer, "solid", &src, 0, 0, 999, 0);
    TEST_ASSERT_EQUAL_UINT32(256, layer.alpha);
    TEST_ASSERT_TRUE(gfx_layer_mark_dirty(&layer, 0, 0, 0, 0));
    gfx_layer_present(&dst, &layer);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&dst, 0, 0));
    TEST_ASSERT_FALSE(gfx_layer_mark_dirty(&layer, 99, 99, 1, 1));
    gfx_surface_free(&src);
    gfx_surface_free(&dst);
}

/* ---- Rich-gfx pure core (v1.7): high-colour art with a DOS-cell feel ---- */

/* The ONE 16-colour CGA palette, supplied by the caller. The pure dither core
 * never owns a palette of its own. */
static const uint32_t s_test_cga[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA,
    0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
    0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF
};

void test_gfx_dither_to_dos(void)
{
    uint16_t mid = gfx_rgb_to_565(0x777777);
    uint8_t a = gfx_dither_to_dos(mid, 0, 0, s_test_cga);
    uint8_t b = gfx_dither_to_dos(mid, 1, 0, s_test_cga);

    TEST_ASSERT_TRUE(a < 16);
    TEST_ASSERT_TRUE(b < 16);
    /* The 4x4 Bayer phase repeats exactly. */
    TEST_ASSERT_EQUAL_UINT8(a, gfx_dither_to_dos(mid, 4, 0, s_test_cga));
    TEST_ASSERT_EQUAL_UINT8(b, gfx_dither_to_dos(mid, 5, 0, s_test_cga));
}

void test_gfx_surface_to_dos_cells(void)
{
    gfx_surface_t s = {0};
    uint8_t cells[4];
    size_t i;

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 2, 2));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_to_dos_cells(&s, 0, 0, 2, 2, s_test_cga, cells);
    for (i = 0; i < 4; i++) {
        TEST_ASSERT_TRUE(cells[i] < 16);
    }
    TEST_ASSERT_EQUAL_UINT8(gfx_dither_to_dos(0x0000, 0, 0, s_test_cga), cells[0]);
    gfx_surface_free(&s);
}

void test_gfx_blend_565_q10(void)
{
    uint16_t mid;

    TEST_ASSERT_EQUAL_UINT16(0x1234, gfx_blend_565_q10(0x1234, 0xFFFF, 0));
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_blend_565_q10(0x1234, 0xFFFF, 1024));
    mid = gfx_blend_565_q10(0xF800, 0x001F, 512);
    TEST_ASSERT_TRUE(mid != 0xF800);
    TEST_ASSERT_TRUE(mid != 0x001F);
}

void test_gfx_surface_composite_q10(void)
{
    gfx_surface_t dst = {0};
    gfx_surface_t src = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&dst, 2, 2));
    TEST_ASSERT_TRUE(gfx_surface_alloc(&src, 2, 2));
    gfx_surface_clear(&dst, 0x0000);
    gfx_surface_clear(&src, 0xFFFF);

    gfx_surface_composite_q10(&dst, &src, 0, 0, 0);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&dst, 0, 0));
    gfx_surface_composite_q10(&dst, &src, 0, 0, 1024);
    TEST_ASSERT_EQUAL_UINT16(0xFFFF, gfx_surface_get(&dst, 0, 0));
    gfx_surface_composite_q10(&dst, &src, 99, 99, 512); /* clipped, no crash */

    gfx_surface_free(&src);
    gfx_surface_free(&dst);
}

void test_gfx_surface_gradient_stops(void)
{
    gfx_surface_t s = {0};
    uint32_t colors[2] = {0xFF0000, 0x0000FF};
    uint16_t stops[2] = {0, 256};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 4, 1));
    gfx_surface_clear(&s, 0x0000);
    gfx_surface_gradient_stops(&s, 0, 0, 4, 1, colors, stops, 2, false);
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_get(&s, 0, 0));
    TEST_ASSERT_TRUE(gfx_surface_get(&s, 3, 0) != 0xF800);
    gfx_surface_free(&s);
}

void test_gfx_surface_sample_bilinear(void)
{
    gfx_surface_t s = {0};
    uint16_t mid;

    TEST_ASSERT_TRUE(gfx_surface_alloc(&s, 2, 1));
    gfx_surface_pixel(&s, 0, 0, 0xF800);
    gfx_surface_pixel(&s, 1, 0, 0x001F);
    TEST_ASSERT_EQUAL_UINT16(0xF800, gfx_surface_sample_bilinear(&s, 0, 0));
    TEST_ASSERT_EQUAL_UINT16(0x001F, gfx_surface_sample_bilinear(&s, 256, 0));
    mid = gfx_surface_sample_bilinear(&s, 128, 0);
    TEST_ASSERT_TRUE(mid != 0xF800);
    TEST_ASSERT_TRUE(mid != 0x001F);
    gfx_surface_free(&s);
}

void test_gfx_surface_blit_scaled_smooth(void)
{
    gfx_surface_t src = {0};
    gfx_surface_t dst = {0};

    TEST_ASSERT_TRUE(gfx_surface_alloc(&src, 2, 2));
    TEST_ASSERT_TRUE(gfx_surface_alloc(&dst, 4, 4));
    gfx_surface_pixel(&src, 0, 0, 0xF800);
    gfx_surface_pixel(&src, 1, 1, 0x001F);
    gfx_surface_clear(&dst, 0x0000);

    gfx_surface_blit_scaled_smooth(&dst, &src, 0, 0, 4, 4, false, 0);
    TEST_ASSERT_TRUE(gfx_surface_get(&dst, 2, 2) != 0x0000);

    gfx_surface_clear(&dst, 0x0000);
    gfx_surface_blit_scaled_smooth(&dst, &src, 0, 0, GFX_MAX_W + 1, 4, false, 0);
    TEST_ASSERT_EQUAL_UINT16(0x0000, gfx_surface_get(&dst, 0, 0));

    gfx_surface_free(&src);
    gfx_surface_free(&dst);
}

/* --- indexed canvas: bounded game capabilities on the ONE surface -------- */
void test_gfx_vga_capability(void)
{
    gfx_surface_t s = {0};
    gfx_surface_t rgb = {0};
    uint8_t cmap[4] = {3, 2, 1, 0};
    uint8_t src[8] = {0, 0, 2, 0, 2, 0, 2, 0};
    uint16_t out[4];
    uint8_t before;
    uint8_t after;
    int x;
    int y;
    int w;
    int h;
    bool full;

    /* The mutable accessor is blessed only on an active indexed canvas. */
    TEST_ASSERT_NULL(gfx_vga_vram_mut(NULL));
    TEST_ASSERT_TRUE(gfx_surface_alloc(&rgb, 2, 2));
    TEST_ASSERT_NULL(gfx_vga_vram_mut(&rgb));
    gfx_surface_free(&rgb);
    TEST_ASSERT_TRUE(gfx_vga_init(&s));
    TEST_ASSERT_NOT_NULL(gfx_vga_vram_mut(&s));
    TEST_ASSERT_TRUE(gfx_vga_vram(&s) == gfx_vga_vram_mut(&s));
    gfx_vga_dirty_clear(&s); /* init seeds the first full frame; start clean */

    /* Dirty union: clipped rects accumulate; a whole-frame edit latches full. */
    TEST_ASSERT_FALSE(gfx_vga_dirty_rect(&s, &x, &y, &w, &h, &full));
    gfx_vga_dirty(&s, 5, 5, 4, 4);
    gfx_vga_dirty(&s, 7, 3, 4, 4);
    TEST_ASSERT_TRUE(gfx_vga_dirty_rect(&s, &x, &y, &w, &h, &full));
    TEST_ASSERT_EQUAL_INT(5, x);
    TEST_ASSERT_EQUAL_INT(3, y);
    TEST_ASSERT_EQUAL_INT(6, w);
    TEST_ASSERT_EQUAL_INT(6, h);
    TEST_ASSERT_FALSE(full);
    gfx_vga_dirty(&s, -5, -5, 2, 2); /* fully out of bounds: ignored */
    TEST_ASSERT_EQUAL_INT(6, w);
    gfx_vga_dirty_clear(&s);
    TEST_ASSERT_FALSE(gfx_vga_dirty_rect(&s, &x, &y, &w, &h, &full));

    /* Column write: colormap translates source bytes, src_step strides rows,
     * and clipping shifts the source by the same number of rows. */
    gfx_vga_fill(&s, 0, 0, s.w, s.h, 0);
    gfx_vga_dirty_clear(&s);
    gfx_vga_column(&s, 10, 4, 4, cmap, src, 2);
    TEST_ASSERT_TRUE(gfx_vga_dirty_rect(&s, &x, &y, &w, &h, &full));
    TEST_ASSERT_EQUAL_INT(10, x);
    TEST_ASSERT_EQUAL_INT(4, y);
    TEST_ASSERT_EQUAL_INT(1, w);
    TEST_ASSERT_EQUAL_INT(4, h);
    TEST_ASSERT_EQUAL_UINT8(cmap[0], gfx_vga_vram(&s)[4 * s.w + 10]);
    TEST_ASSERT_EQUAL_UINT8(cmap[2], gfx_vga_vram(&s)[6 * s.w + 10]);
    /* Clipped top: source is advanced by the two skipped rows. */
    gfx_vga_column(&s, 12, -2, 4, cmap, src, 1);
    TEST_ASSERT_EQUAL_UINT8(cmap[2], gfx_vga_vram(&s)[0 * s.w + 12]);

    /* Palette-only edit: VRAM bytes stay put, ONE full dirty frame is marked. */
    gfx_vga_dirty_clear(&s);
    before = gfx_vga_vram(&s)[77];
    gfx_vga_palette_set(&s, 7, 0x00123456);
    after = gfx_vga_vram(&s)[77];
    TEST_ASSERT_EQUAL_UINT8(before, after);
    TEST_ASSERT_TRUE(gfx_vga_dirty_rect(&s, &x, &y, &w, &h, &full));
    TEST_ASSERT_TRUE(full);
    TEST_ASSERT_EQUAL_INT(0, x);
    TEST_ASSERT_EQUAL_INT(0, y);
    TEST_ASSERT_EQUAL_INT(s.w, w);
    TEST_ASSERT_EQUAL_INT(s.h, h);

    /* The one row expander is the same conversion the refresh path uses. */
    gfx_vga_expand_row(out, gfx_vga_vram(&s) + 4 * s.w,
                       gfx_vga_palette(&s), 4);
    for (int i = 0; i < 4; i++) {
        TEST_ASSERT_EQUAL_UINT16(
            gfx_rgb_to_565(gfx_vga_palette(&s)[gfx_vga_vram(&s)[4 * s.w + i]]),
            out[i]);
    }
    gfx_vga_close(&s);
    TEST_ASSERT_NULL(gfx_vga_vram_mut(&s));
}
