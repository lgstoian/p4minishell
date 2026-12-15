/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file gfx.c
 * @brief RGB565 raster ops. No LVGL, no display: pure buffer math.
 */

#include "gfx.h"
/* The ONE CGA table provider (no private copy). Firmware builds expose ansi.h
 * through the component dependency; a host harness that compiles this file
 * alone may not, so fall back to a weak link-time declaration. The indexed
 * host gate supplies the real symbol; gfx never duplicates palette data. */
#if defined(__has_include)
#  if __has_include("ansi.h")
#    include "ansi.h"
#    define GFX_HAS_ANSI_HEADER 1
#  endif
#endif
#ifndef GFX_HAS_ANSI_HEADER
uint32_t ansi_cga_color(uint8_t index) __attribute__((weak));
#endif
#include "esp_heap_caps.h"
#include "p4heap.h"
#include "p4minishell_config.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The ONE RGB565 conversion is also called by the panel vsync owner while the
 * flash cache may be unavailable, so it and the one row expander live in IRAM
 * on firmware. Host harnesses compile the same source with an empty macro. */
#if defined(ESP_PLATFORM) || defined(__XTENSA__) || defined(__riscv)
#  include "esp_attr.h"
#  define GFX_IRAM_ATTR IRAM_ATTR
#else
#  define GFX_IRAM_ATTR
#endif

GFX_IRAM_ATTR uint16_t gfx_rgb_to_565(uint32_t rgb)
{
    uint16_t r = (uint16_t)((rgb >> 16) & 0xFFu);
    uint16_t g = (uint16_t)((rgb >> 8) & 0xFFu);
    uint16_t b = (uint16_t)(rgb & 0xFFu);

    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/** Shared bounded allocator: one implementation behind every surface size. */
static bool gfx_surface_alloc_bounded(gfx_surface_t *s, int w, int h,
                                      int max_w, int max_h)
{
    size_t n;

    if (s == NULL) return false;
    if (w < 1 || w > max_w || h < 1 || h > max_h) return false;
    n = (size_t)w * (size_t)h;
    s->px = p4heap_alloc_psram(n * sizeof(uint16_t));
    if (s->px == NULL) {
        s->w = 0;
        s->h = 0;
        return false;
    }
    s->w = w;
    s->h = h;
    return true;
}

bool gfx_surface_alloc(gfx_surface_t *s, int w, int h)
{
    return gfx_surface_alloc_bounded(s, w, h, GFX_MAX_W, GFX_MAX_H);
}

bool gfx_image_surface_alloc(gfx_surface_t *s, int w, int h)
{
    return gfx_surface_alloc_bounded(s, w, h, GFX_IMAGE_MAX_W, GFX_IMAGE_MAX_H);
}

void gfx_surface_free(gfx_surface_t *s)
{
    if (s == NULL) return;
    heap_caps_free(s->px);
    s->px = NULL;
    s->w = 0;
    s->h = 0;
}

void gfx_surface_clear(gfx_surface_t *s, uint16_t color)
{
    size_t n;
    size_t i;

    if (s == NULL || s->px == NULL) return;
    n = (size_t)s->w * (size_t)s->h;
    for (i = 0; i < n; i++) {
        s->px[i] = color;
    }
}

void gfx_surface_pixel(gfx_surface_t *s, int x, int y, uint16_t color)
{
    if (s == NULL || s->px == NULL) return;
    if (x < 0 || y < 0 || x >= s->w || y >= s->h) return;
    s->px[(size_t)y * (size_t)s->w + (size_t)x] = color;
}

uint16_t gfx_surface_get(const gfx_surface_t *s, int x, int y)
{
    if (s == NULL || s->px == NULL) return 0;
    if (x < 0 || y < 0 || x >= s->w || y >= s->h) return 0;
    return s->px[(size_t)y * (size_t)s->w + (size_t)x];
}

void gfx_surface_hline(gfx_surface_t *s, int x, int y, int w, uint16_t color)
{
    int x0;
    int x1;
    uint16_t *row;

    if (s == NULL || s->px == NULL || w <= 0) return;
    if (y < 0 || y >= s->h) return;
    x0 = (x < 0) ? 0 : x;
    x1 = x + w;               /* exclusive */
    if (x1 > s->w) x1 = s->w;
    if (x0 >= x1) return;
    row = &s->px[(size_t)y * (size_t)s->w];
    for (; x0 < x1; x0++) {
        row[x0] = color;
    }
}

void gfx_surface_vline(gfx_surface_t *s, int x, int y, int h, uint16_t color)
{
    int y0;
    int y1;

    if (s == NULL || s->px == NULL || h <= 0) return;
    if (x < 0 || x >= s->w) return;
    y0 = (y < 0) ? 0 : y;
    y1 = y + h;
    if (y1 > s->h) y1 = s->h;
    if (y0 >= y1) return;
    for (; y0 < y1; y0++) {
        s->px[(size_t)y0 * (size_t)s->w + (size_t)x] = color;
    }
}

void gfx_surface_blit(gfx_surface_t *dst, const gfx_surface_t *src, int x,
                      int y, bool use_transparent, uint16_t transparent)
{
    int sy;
    int sx;

    if (dst == NULL || dst->px == NULL) return;
    if (src == NULL || src->px == NULL) return;
    for (sy = 0; sy < src->h; sy++) {
        for (sx = 0; sx < src->w; sx++) {
            uint16_t px = src->px[(size_t)sy * (size_t)src->w + (size_t)sx];

            if (use_transparent && px == transparent) {
                continue;
            }
            gfx_surface_pixel(dst, x + sx, y + sy, px);
        }
    }
}

void gfx_565_to_888_row(uint8_t *dst, const uint16_t *src, int w)
{
    int i;

    if (dst == NULL || src == NULL) return;
    for (i = 0; i < w; i++) {
        uint16_t px = src[i];

        *dst++ = (uint8_t)((px & 0x1F) << 3);          /* B */
        *dst++ = (uint8_t)(((px >> 5) & 0x3F) << 2);   /* G */
        *dst++ = (uint8_t)(((px >> 11) & 0x1F) << 3);  /* R */
    }
}

/** Read a little-endian 16-bit value. */
static uint16_t gfx_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/** Read a little-endian 32-bit value. */
static uint32_t gfx_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool gfx_bmp_parse_header_ex(const uint8_t *buf, size_t len,
                             gfx_bmp_info_t *out, int max_w, int max_h)
{
    uint32_t data_offset;
    uint32_t info_size;
    int32_t w;
    int32_t h;
    uint16_t planes;
    uint16_t bpp;
    uint32_t compression;
    uint64_t row_stride;
    uint64_t need;
    bool top_down;

    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
    if (buf == NULL || out == NULL) return false;
    if (max_w < 1 || max_h < 1) return false;
    if (len < 54) return false;
    if (buf[0] != 'B' || buf[1] != 'M') return false;

    data_offset = gfx_le32(buf + 10);
    info_size = gfx_le32(buf + 14);
    w = (int32_t)gfx_le32(buf + 18);
    h = (int32_t)gfx_le32(buf + 22);
    planes = gfx_le16(buf + 26);
    bpp = gfx_le16(buf + 28);
    compression = gfx_le32(buf + 30);

    if (info_size != 40) return false;
    if (planes != 1) return false;
    if (bpp != 24 && bpp != 32) return false;
    if (compression != 0) return false;

    top_down = (h < 0);
    if (h < 0) h = -h; /* negative height = top-down */
    if (w < 1 || w > max_w) return false;
    if (h < 1 || h > max_h) return false;
    if (data_offset < 54 || data_offset >= len) return false;

    row_stride = ((uint64_t)(uint32_t)w * (uint64_t)(bpp / 8u) + 3u) & ~3u;
    need = (uint64_t)data_offset + row_stride * (uint64_t)(uint32_t)h;
    if (need > (uint64_t)len) return false;

    out->w = w;
    out->h = h;
    out->data_offset = data_offset;
    out->row_stride = (uint32_t)row_stride;
    out->bpp = bpp;
    out->top_down = top_down;
    return true;
}

bool gfx_bmp_parse_header(const uint8_t *buf, size_t len,
                          gfx_bmp_info_t *out)
{
    if (!gfx_bmp_parse_header_ex(buf, len, out, GFX_SPR_MAX, GFX_SPR_MAX)) {
        return false;
    }
    /* Strict sprite format: 24-bit bottom-up only (the `screenshot` layout). */
    if (out->bpp != 24 || out->top_down) {
        memset(out, 0, sizeof(*out));
        return false;
    }
    return true;
}

/** Read one stored BMP pixel (BGR[A]) as RGB565. */
static uint16_t gfx_bmp_pixel(const uint8_t *row, int x, uint16_t bpp)
{
    const uint8_t *p = row + (size_t)x * (size_t)(bpp / 8u);

    return gfx_rgb_to_565(((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | p[0]);
}

bool gfx_bmp_decode_scaled_565(const uint8_t *buf, size_t len,
                               const gfx_bmp_info_t *info,
                               int dst_w, int dst_h, gfx_surface_t *out)
{
    gfx_surface_t tmp = {0};
    size_t src_row_bytes;

    if (out != NULL) {
        out->px = NULL;
        out->w = 0;
        out->h = 0;
    }
    if (buf == NULL || info == NULL || out == NULL) return false;
    if (info->w < 1 || info->h < 1) return false;
    if (info->bpp != 24 && info->bpp != 32) return false;
    if (dst_w < 1 || dst_h < 1) return false;
    if (!gfx_image_surface_alloc(&tmp, dst_w, dst_h)) {
        return false;
    }
    src_row_bytes = (size_t)info->w * (size_t)(info->bpp / 8u);

    for (int y = 0; y < dst_h; y++) {
        int sy = (int)((int64_t)y * info->h / dst_h);
        int file_row;
        const uint8_t *row;

        if (sy >= info->h) sy = info->h - 1;
        /* Stored rows are bottom-up unless the header height was negative. */
        file_row = info->top_down ? sy : (info->h - 1 - sy);
        row = buf + info->data_offset + (uint64_t)(uint32_t)file_row * info->row_stride;
        if ((size_t)(row - buf) + src_row_bytes > len) {
            gfx_surface_free(&tmp);
            return false;
        }
        for (int x = 0; x < dst_w; x++) {
            int sx = (int)((int64_t)x * info->w / dst_w);

            if (sx >= info->w) sx = info->w - 1;
            tmp.px[(size_t)y * (size_t)tmp.w + (size_t)x] =
                gfx_bmp_pixel(row, sx, info->bpp);
        }
    }
    *out = tmp;
    return true;
}

bool gfx_bmp_decode_565(const uint8_t *buf, size_t len,
                        const gfx_bmp_info_t *info, gfx_surface_t *out)
{
    if (info == NULL) {
        if (out != NULL) { out->px = NULL; out->w = 0; out->h = 0; }
        return false;
    }
    return gfx_bmp_decode_scaled_565(buf, len, info, info->w, info->h, out);
}

void gfx_surface_blit_scaled(gfx_surface_t *dst, const gfx_surface_t *src,
                             int x, int y, int dw, int dh,
                             bool use_transparent, uint16_t transparent)
{
    if (dst == NULL || dst->px == NULL) return;
    if (src == NULL || src->px == NULL) return;
    if (dw < 1 || dh < 1) return;
    for (int dy = 0; dy < dh; dy++) {
        int sy = (int)((int64_t)dy * src->h / dh);

        if (sy >= src->h) sy = src->h - 1;
        for (int dx = 0; dx < dw; dx++) {
            int sx = (int)((int64_t)dx * src->w / dw);
            uint16_t px;

            if (sx >= src->w) sx = src->w - 1;
            px = src->px[(size_t)sy * (size_t)src->w + (size_t)sx];
            if (use_transparent && px == transparent) continue;
            gfx_surface_pixel(dst, x + dx, y + dy, px);
        }
    }
}

bool gfx_surface_rotate_cw(const gfx_surface_t *src, int turns, gfx_surface_t *out)
{
    int dw;
    int dh;

    if (out != NULL) {
        out->px = NULL;
        out->w = 0;
        out->h = 0;
    }
    if (src == NULL || src->px == NULL || out == NULL) {
        return false;
    }
    turns %= 4;
    if (turns < 0) {
        turns += 4;
    }
    if (turns == 0) {
        /* Identity: still a copy, so the caller always owns @p out. */
        if (!gfx_surface_alloc(out, src->w, src->h)) {
            return false;
        }
        memcpy(out->px, src->px, (size_t)src->w * (size_t)src->h * sizeof(uint16_t));
        return true;
    }
    dw = (turns % 2 == 0) ? src->w : src->h;
    dh = (turns % 2 == 0) ? src->h : src->w;
    if (!gfx_surface_alloc(out, dw, dh)) {
        return false;
    }
    for (int y = 0; y < src->h; y++) {
        for (int x = 0; x < src->w; x++) {
            uint16_t px = src->px[(size_t)y * (size_t)src->w + (size_t)x];
            int dx;
            int dy;

            if (turns == 1) {
                dx = src->h - 1 - y;
                dy = x;
            } else if (turns == 2) {
                dx = src->w - 1 - x;
                dy = src->h - 1 - y;
            } else {
                dx = y;
                dy = src->w - 1 - x;
            }
            out->px[(size_t)dy * (size_t)dw + (size_t)dx] = px;
        }
    }
    return true;
}

void gfx_bmp_fit(int src_w, int src_h, int max_w, int max_h,
                 int *out_w, int *out_h)
{
    int w;
    int h;

    if (out_w != NULL) *out_w = 1;
    if (out_h != NULL) *out_h = 1;
    if (src_w < 1 || src_h < 1 || max_w < 1 || max_h < 1) return;

    if (src_w <= max_w && src_h <= max_h) {
        /* Already fits: show native (never upscale). */
        w = src_w;
        h = src_h;
    } else if ((int64_t)src_w * max_h >= (int64_t)max_w * src_h) {
        w = max_w;
        h = (int)((int64_t)src_h * max_w / src_w);
    } else {
        h = max_h;
        w = (int)((int64_t)src_w * max_h / src_h);
    }
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (out_w != NULL) *out_w = w;
    if (out_h != NULL) *out_h = h;
}

void gfx_surface_line(gfx_surface_t *s, int x1, int y1, int x2, int y2,
                      uint16_t color)
{
    int dx;
    int dy;
    int sx;
    int sy;
    int err;
    int x = x1;
    int y = y1;

    if (s == NULL || s->px == NULL) return;
    dx = abs(x2 - x1);
    dy = -abs(y2 - y1);
    sx = (x1 < x2) ? 1 : -1;
    sy = (y1 < y2) ? 1 : -1;
    err = dx + dy;
    for (;;) {
        int e2;
        gfx_surface_pixel(s, x, y, color);
        if (x == x2 && y == y2) break;
        e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y += sy;
        }
    }
}

void gfx_surface_rect(gfx_surface_t *s, int x, int y, int w, int h,
                      uint16_t color, bool fill)
{
    int i;
    int j;

    if (s == NULL || s->px == NULL) return;
    if (w < 1 || h < 1) return;
    if (fill) {
        for (j = y; j < y + h; j++) {
            gfx_surface_hline(s, x, j, w, color);
        }
        return;
    }
    for (i = x; i < x + w; i++) {
        gfx_surface_pixel(s, i, y, color);
        gfx_surface_pixel(s, i, y + h - 1, color);
    }
    for (j = y; j < y + h; j++) {
        gfx_surface_pixel(s, x, j, color);
        gfx_surface_pixel(s, x + w - 1, j, color);
    }
}

void gfx_surface_circle(gfx_surface_t *s, int cx, int cy, int r,
                        uint16_t color, bool fill)
{
    int x;
    int y;
    int err;

    if (s == NULL || s->px == NULL) return;
    if (r < 0) return;
    if (r == 0) {
        gfx_surface_pixel(s, cx, cy, color);
        return;
    }
    /* Midpoint circle; filled discs paint horizontal spans per step. */
    x = r;
    y = 0;
    err = 1 - r;
    while (x >= y) {
        if (fill) {
            gfx_surface_hline(s, cx - x, cy + y, 2 * x + 1, color);
            gfx_surface_hline(s, cx - x, cy - y, 2 * x + 1, color);
            gfx_surface_hline(s, cx - y, cy + x, 2 * y + 1, color);
            gfx_surface_hline(s, cx - y, cy - x, 2 * y + 1, color);
        } else {
            gfx_surface_pixel(s, cx + x, cy + y, color);
            gfx_surface_pixel(s, cx - x, cy + y, color);
            gfx_surface_pixel(s, cx + x, cy - y, color);
            gfx_surface_pixel(s, cx - x, cy - y, color);
            gfx_surface_pixel(s, cx + y, cy + x, color);
            gfx_surface_pixel(s, cx - y, cy + x, color);
            gfx_surface_pixel(s, cx + y, cy - x, color);
            gfx_surface_pixel(s, cx - y, cy - x, color);
        }
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

/** 2D cross product (P-A)x(B-A); sign gives the side of line A->B. */
static int64_t gfx_edge(int ax, int ay, int bx, int by, int px, int py)
{
    return (int64_t)(bx - ax) * (int64_t)(py - ay) -
           (int64_t)(by - ay) * (int64_t)(px - ax);
}

void gfx_surface_triangle(gfx_surface_t *s, int x1, int y1, int x2, int y2,
                          int x3, int y3, uint16_t color, bool fill)
{
    int minx;
    int maxx;
    int miny;
    int maxy;
    int x;
    int y;
    int64_t area;

    if (s == NULL || s->px == NULL) return;
    if (!fill) {
        gfx_surface_line(s, x1, y1, x2, y2, color);
        gfx_surface_line(s, x2, y2, x3, y3, color);
        gfx_surface_line(s, x3, y3, x1, y1, color);
        return;
    }
    area = gfx_edge(x1, y1, x2, y2, x3, y3);
    if (area == 0) { /* degenerate: draw the outline */
        gfx_surface_line(s, x1, y1, x2, y2, color);
        gfx_surface_line(s, x2, y2, x3, y3, color);
        gfx_surface_line(s, x3, y3, x1, y1, color);
        return;
    }
    minx = x1 < x2 ? x1 : x2;
    if (x3 < minx) minx = x3;
    maxx = x1 > x2 ? x1 : x2;
    if (x3 > maxx) maxx = x3;
    miny = y1 < y2 ? y1 : y2;
    if (y3 < miny) miny = y3;
    maxy = y1 > y2 ? y1 : y2;
    if (y3 > maxy) maxy = y3;
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= s->w) maxx = s->w - 1;
    if (maxy >= s->h) maxy = s->h - 1;
    for (y = miny; y <= maxy; y++) {
        for (x = minx; x <= maxx; x++) {
            int64_t w0 = gfx_edge(x1, y1, x2, y2, x, y);
            int64_t w1 = gfx_edge(x2, y2, x3, y3, x, y);
            int64_t w2 = gfx_edge(x3, y3, x1, y1, x, y);
            bool inside;

            if (area > 0) {
                inside = (w0 >= 0 && w1 >= 0 && w2 >= 0);
            } else {
                inside = (w0 <= 0 && w1 <= 0 && w2 <= 0);
            }
            if (inside) {
                s->px[(size_t)y * (size_t)s->w + (size_t)x] = color;
            }
        }
    }
}

void gfx_surface_polygon(gfx_surface_t *s, const int *xy, int n,
                         uint16_t color, bool fill)
{
    int i;
    int j;
    int miny;
    int maxy;
    int y;

    if (s == NULL || s->px == NULL || xy == NULL) return;
    if (n > GFX_POLY_MAX_PTS) n = GFX_POLY_MAX_PTS;
    if (!fill) {
        for (i = 0; i < n; i++) {
            j = (i + 1) % n;
            gfx_surface_line(s, xy[i * 2], xy[i * 2 + 1],
                             xy[j * 2], xy[j * 2 + 1], color);
        }
        return;
    }
    if (n < 3) return;
    miny = xy[1];
    maxy = xy[1];
    for (i = 1; i < n; i++) {
        if (xy[i * 2 + 1] < miny) miny = xy[i * 2 + 1];
        if (xy[i * 2 + 1] > maxy) maxy = xy[i * 2 + 1];
    }
    if (miny < 0) miny = 0;
    if (maxy >= s->h) maxy = s->h - 1;
    for (y = miny; y <= maxy; y++) {
        int xs[GFX_POLY_MAX_PTS];
        int m = 0;

        for (i = 0; i < n; i++) {
            int ax;
            int ay;
            int bx;
            int by;

            j = (i + 1) % n;
            ax = xy[i * 2];
            ay = xy[i * 2 + 1];
            bx = xy[j * 2];
            by = xy[j * 2 + 1];
            /* Half-open edge rule: include the lower y, exclude the upper. */
            if ((ay <= y && by > y) || (by <= y && ay > y)) {
                double t = (double)(y - ay) / (double)(by - ay);
                if (m < GFX_POLY_MAX_PTS) {
                    xs[m++] = (int)(ax + t * (double)(bx - ax));
                }
            }
        }
        /* Insertion sort; m is small (<= vertex count). */
        for (i = 1; i < m; i++) {
            int key = xs[i];
            int k = i - 1;

            while (k >= 0 && xs[k] > key) {
                xs[k + 1] = xs[k];
                k--;
            }
            xs[k + 1] = key;
        }
        for (i = 0; i + 1 < m; i += 2) {
            gfx_surface_hline(s, xs[i], y, xs[i + 1] - xs[i] + 1, color);
        }
    }
}

void gfx_surface_ellipse(gfx_surface_t *s, int cx, int cy, int rx, int ry,
                         uint16_t color, bool fill)
{
    int dy;

    if (s == NULL || s->px == NULL) return;
    if (rx < 0 || ry < 0) return;
    if (rx == 0 && ry == 0) {
        gfx_surface_pixel(s, cx, cy, color);
        return;
    }
    if (rx == 0) {
        gfx_surface_vline(s, cx, cy - ry, 2 * ry + 1, color);
        return;
    }
    if (ry == 0) {
        gfx_surface_hline(s, cx - rx, cy, 2 * rx + 1, color);
        return;
    }
    /* Per-scanline half-width from the ellipse equation: exact enough for a
     * raster canvas and free of integer-overflow edge cases. */
    for (dy = -ry; dy <= ry; dy++) {
        double t = 1.0 - ((double)dy * (double)dy) / ((double)ry * (double)ry);
        int dx;

        if (t < 0.0) t = 0.0;
        dx = (int)((double)rx * sqrt(t) + 0.5);
        if (fill) {
            gfx_surface_hline(s, cx - dx, cy + dy, 2 * dx + 1, color);
        } else {
            gfx_surface_pixel(s, cx - dx, cy + dy, color);
            gfx_surface_pixel(s, cx + dx, cy + dy, color);
        }
    }
}

/** Flood-fill seed point (16-bit is ample for GFX_MAX_W/H). */
typedef struct {
    int16_t x;
    int16_t y;
} gfx_ff_pt_t;

/** Push a seed, growing the PSRAM-backed stack. @return false on OOM. */
static bool gfx_ff_push(gfx_ff_pt_t **st, size_t *n, size_t *cap, int x, int y)
{
    if (*n == *cap) {
        size_t ncap = *cap * 2;
        gfx_ff_pt_t *ns = p4heap_realloc_psram(*st, ncap * sizeof(**st));

        if (ns == NULL) return false;
        *st = ns;
        *cap = ncap;
    }
    (*st)[*n].x = (int16_t)x;
    (*st)[*n].y = (int16_t)y;
    (*n)++;
    return true;
}

int gfx_surface_flood_fill(gfx_surface_t *s, int x, int y, uint16_t color)
{
    uint16_t target;
    gfx_ff_pt_t *st;
    size_t cap = 512;
    size_t n = 0;
    int filled = 0;

    if (s == NULL || s->px == NULL) return 0;
    if (x < 0 || y < 0 || x >= s->w || y >= s->h) return 0;
    target = gfx_surface_get(s, x, y);
    if (target == color) return 0;

    st = p4heap_alloc_psram(cap * sizeof(*st));
    if (st == NULL) return 0;
    st[n].x = (int16_t)x;
    st[n].y = (int16_t)y;
    n++;

    while (n > 0) {
        int px;
        int py;
        int lx;
        int rx;
        int ny;

        n--;
        px = st[n].x;
        py = st[n].y;
        if (gfx_surface_get(s, px, py) != target) continue;
        lx = px;
        while (lx - 1 >= 0 && gfx_surface_get(s, lx - 1, py) == target) lx--;
        rx = px;
        while (rx + 1 < s->w && gfx_surface_get(s, rx + 1, py) == target) rx++;
        gfx_surface_hline(s, lx, py, rx - lx + 1, color);
        filled += rx - lx + 1;
        for (ny = py - 1; ny <= py + 1; ny += 2) {
            int ix;
            bool in_run = false;

            if (ny < 0 || ny >= s->h) continue;
            for (ix = lx; ix <= rx; ix++) {
                if (gfx_surface_get(s, ix, ny) == target) {
                    if (!in_run) {
                        if (!gfx_ff_push(&st, &n, &cap, ix, ny)) {
                            /* OOM: stop the fill early (the canvas is never
                             * corrupted); `filled` reports what was done. */
                            heap_caps_free(st);
                            return filled;
                        }
                        in_run = true;
                    }
                } else {
                    in_run = false;
                }
            }
        }
    }
    heap_caps_free(st);
    return filled;
}

int gfx_surface_text(gfx_surface_t *s, int x, int y, const char *text,
                     uint16_t color, uint16_t bg, bool use_bg, int scale)
{
    int startx;
    const unsigned char *p;

    if (s == NULL || s->px == NULL || text == NULL) return 0;
    if (scale < 1) scale = 1;
    startx = x;
    for (p = (const unsigned char *)text; *p != '\0'; p++) {
        unsigned char ch = *p;
        const uint8_t *glyph;
        int gy;

        if (ch == '\n') {
            x = startx;
            y += GFX_FONT_H * scale;
            continue;
        }
        /* Control characters (0x00-0x1F, 0x7F) render as empty space.
         * Printable CP437 (0x20-0xFF) use the font glyph when extended font is enabled.
         * When extended font is disabled, only ASCII 0x20-0x7E render. */
#if P4_CONFIG_GFX_FONT_EXTENDED
        if (ch < 0x20 || ch == 0x7F) {
#else
        if (ch < 0x20 || ch > 0x7E || ch == 0x7F) {
#endif
            /* Render empty glyph for control characters */
            static const uint8_t empty_glyph[GFX_FONT_H] = {0};
            glyph = empty_glyph;
        } else {
            glyph = gfx_font8x8[ch];
        }
        for (gy = 0; gy < GFX_FONT_H; gy++) {
            uint8_t bits = glyph[gy];
            int gx;

            for (gx = 0; gx < GFX_FONT_W; gx++) {
                bool on = (bits & (uint8_t)(1u << (GFX_FONT_W - 1 - gx))) != 0;
                int sy;

                if (!on && !use_bg) continue;
                for (sy = 0; sy < scale; sy++) {
                    gfx_surface_hline(s, x + gx * scale,
                                      y + gy * scale + sy, scale,
                                      on ? color : bg);
                }
            }
        }
        x += GFX_FONT_W * scale;
    }
    return x - startx;
}

int gfx_text_width(const char *text, int scale)
{
    if (text == NULL) return 0;
    if (scale < 1) scale = 1;
    return (int)strlen(text) * GFX_FONT_W * scale;
}

/*
 * Frame-present statistics. Pure across the whole struct: no clocks, no
 * allocation, no LVGL. Callers feed esp_timer_get_time() timestamps from the
 * gfx/TUI present paths; a target frame rate turns overruns into "dropped".
 */
void gfx_frame_stats_reset(gfx_frame_stats_t *s)
{
    if (s == NULL) return;
    memset(s, 0, sizeof(*s));
}

void gfx_frame_stats_set_target_fps(gfx_frame_stats_t *s, uint32_t fps)
{
    if (s == NULL) return;
    s->target_us = (fps == 0) ? 0u : (1000000u / fps);
}

void gfx_frame_stats_sample(gfx_frame_stats_t *s, uint64_t now_us)
{
    uint64_t interval;

    if (s == NULL) return;
    if (s->started_us == 0) {
        s->started_us = now_us;
        s->last_us = now_us;
        return;
    }
    if (now_us <= s->last_us) {
        return; /* non-monotonic sample: ignore rather than underflow */
    }
    interval = now_us - s->last_us;
    s->last_us = now_us;
    if (s->frames == 0 || interval < s->min_us) s->min_us = (uint32_t)interval;
    if (interval > s->max_us) s->max_us = (uint32_t)interval;
    s->sum_us += interval;
    s->sum_sq_us += interval * interval;
    s->frames++;
    if (s->target_us != 0 && interval > (uint64_t)s->target_us * 3u / 2u) {
        s->dropped++;
    }
}

uint32_t gfx_frame_stats_avg_us(const gfx_frame_stats_t *s)
{
    if (s == NULL || s->frames == 0) return 0;
    return (uint32_t)(s->sum_us / s->frames);
}

uint32_t gfx_frame_stats_jitter_us(const gfx_frame_stats_t *s)
{
    double mean;
    double variance;

    if (s == NULL || s->frames < 2) return 0;
    mean = (double)s->sum_us / (double)s->frames;
    variance = (double)s->sum_sq_us / (double)s->frames - mean * mean;
    if (variance <= 0.0) return 0;
    return (uint32_t)(sqrt(variance) + 0.5);
}

double gfx_frame_stats_fps(const gfx_frame_stats_t *s)
{
    uint32_t avg = gfx_frame_stats_avg_us(s);
    return (avg == 0) ? 0.0 : (1000000.0 / (double)avg);
}

int gfx_frame_stats_format(const gfx_frame_stats_t *s, char *out, size_t out_size)
{
    unsigned fps10;

    if (out == NULL || out_size == 0) return 0;
    if (s == NULL) {
        out[0] = '\0';
        return 0;
    }
    fps10 = (unsigned)(gfx_frame_stats_fps(s) * 10.0 + 0.5);
    return snprintf(out, out_size,
                    "frames=%u min_us=%u avg_us=%u max_us=%u jitter_us=%u "
                    "dropped=%u fps10=%u target_fps=%u",
                    (unsigned)s->frames, (unsigned)s->min_us,
                    (unsigned)gfx_frame_stats_avg_us(s), (unsigned)s->max_us,
                    (unsigned)gfx_frame_stats_jitter_us(s), (unsigned)s->dropped,
                    fps10, (unsigned)(s->target_us ? 1000000u / s->target_us : 0u));
}

/* -------------------------------------------------------------------------
 * v1.7 rich-gfx extension.
 *
 * Additive and deliberately inside this one raster translation unit: the
 * dither sampler only emits palette indices (it paints nothing), while the
 * gradient/alpha/blit entry points paint exclusively through the existing
 * pixel, span and blend primitives above. There is no second surface type,
 * raster loop, font or palette copy here.
 * ------------------------------------------------------------------------- */

const uint8_t gfx_bayer4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5,
};

/** Nearest palette index for an RGB888 word over @p n entries. Strict '<'
 *  keeps ties on the lower index, so a given colour always resolves
 *  identically. This is the ONE nearest-colour core: the 16-entry DOS path,
 *  the 256-entry indexed canvas and the `gfx3d` VGA ops all call it, so there
 *  is no second quantiser hidden in any path. */
uint8_t gfx_palette_nearest(uint32_t rgb, const uint32_t *palette,
                            unsigned n)
{
    uint8_t best = 0;
    uint32_t best_d = (uint32_t)-1;
    int r = (int)((rgb >> 16) & 0xFFu);
    int g = (int)((rgb >> 8) & 0xFFu);
    int b = (int)(rgb & 0xFFu);

    if (palette == NULL || n == 0) return 0;
    for (unsigned i = 0; i < n; i++) {
        int dr = r - (int)((palette[i] >> 16) & 0xFFu);
        int dg = g - (int)((palette[i] >> 8) & 0xFFu);
        int db = b - (int)(palette[i] & 0xFFu);
        uint32_t d = (uint32_t)(dr * dr + dg * dg + db * db);

        if (d < best_d) {
            best_d = d;
            best = (uint8_t)i;
        }
    }
    return best;
}

/** Ordered dither into a palette of @p n entries: the ONE Bayer core, used
 *  by both the 16-colour DOS sampler and the 256-colour indexed blit. */
static uint8_t gfx_dither_to_dos_n(uint16_t rgb565, int x, int y,
                                   const uint32_t *palette, unsigned n)
{
    unsigned threshold = gfx_bayer4[((y & 3) << 2) | (x & 3)];
    int delta = ((int)threshold - 7) * 8; /* -56..+64, centred around zero */
    int r = (int)(((rgb565 >> 11) & 0x1Fu) * 255u / 31u) + delta;
    int g = (int)(((rgb565 >> 5) & 0x3Fu) * 255u / 63u) + delta;
    int b = (int)((rgb565 & 0x1Fu) * 255u / 31u) + delta;
    uint32_t rgb;

    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    return gfx_palette_nearest(rgb, palette, n);
}

uint8_t gfx_dither_to_dos(uint16_t rgb565, int x, int y,
                          const uint32_t palette[16])
{
    return gfx_dither_to_dos_n(rgb565, x, y, palette, 16);
}

void gfx_surface_to_dos_cells(const gfx_surface_t *s, int x, int y,
                              int w, int h, const uint32_t palette[16],
                              uint8_t *out)
{
    if (s == NULL || out == NULL || w < 1 || h < 1) return;
    for (int cy = 0; cy < h; cy++) {
        for (int cx = 0; cx < w; cx++) {
            uint16_t px = gfx_surface_get(s, x + cx, y + cy);

            out[(size_t)cy * (size_t)w + (size_t)cx] =
                gfx_dither_to_dos(px, x + cx, y + cy, palette);
        }
    }
}

uint16_t gfx_blend_565_q10(uint16_t dst, uint16_t src, unsigned coverage10)
{
    unsigned a;
    unsigned dr;
    unsigned dg;
    unsigned db;
    unsigned sr;
    unsigned sg;
    unsigned sb;

    if (coverage10 == 0) return dst;
    if (coverage10 >= 1024) return src;
    a = coverage10;
    dr = (dst >> 11) & 0x1Fu;
    dg = (dst >> 5) & 0x3Fu;
    db = dst & 0x1Fu;
    sr = (src >> 11) & 0x1Fu;
    sg = (src >> 5) & 0x3Fu;
    sb = src & 0x1Fu;
    return (uint16_t)((((sr * a + dr * (1024u - a) + 512u) / 1024u) << 11) |
                      (((sg * a + dg * (1024u - a) + 512u) / 1024u) << 5) |
                       ((sb * a + db * (1024u - a) + 512u) / 1024u));
}

void gfx_surface_composite_q10(gfx_surface_t *dst, const gfx_surface_t *src,
                               int x, int y, unsigned coverage10)
{
    if (dst == NULL || dst->px == NULL || src == NULL || src->px == NULL) return;
    if (coverage10 == 0) return;
    if (coverage10 > 1024) coverage10 = 1024;
    for (int sy = 0; sy < src->h; sy++) {
        int dy = y + sy;

        if (dy < 0 || dy >= dst->h) continue;
        for (int sx = 0; sx < src->w; sx++) {
            int dx = x + sx;
            uint16_t old;
            uint16_t px;

            if (dx < 0 || dx >= dst->w) continue;
            old = dst->px[(size_t)dy * (size_t)dst->w + (size_t)dx];
            px = src->px[(size_t)sy * (size_t)src->w + (size_t)sx];
            dst->px[(size_t)dy * (size_t)dst->w + (size_t)dx] =
                gfx_blend_565_q10(old, px, coverage10);
        }
    }
}

void gfx_surface_composite_q10_keyed(gfx_surface_t *dst,
                                     const gfx_surface_t *src,
                                     int x, int y, unsigned coverage10,
                                     uint16_t transparent)
{
    if (dst == NULL || dst->px == NULL || src == NULL || src->px == NULL) return;
    if (coverage10 == 0) return;
    if (coverage10 > 1024) coverage10 = 1024;
    for (int sy = 0; sy < src->h; sy++) {
        int dy = y + sy;

        if (dy < 0 || dy >= dst->h) continue;
        for (int sx = 0; sx < src->w; sx++) {
            int dx = x + sx;
            uint16_t old;
            uint16_t px;

            if (dx < 0 || dx >= dst->w) continue;
            px = src->px[(size_t)sy * (size_t)src->w + (size_t)sx];
            if (px == transparent) continue;
            old = dst->px[(size_t)dy * (size_t)dst->w + (size_t)dx];
            dst->px[(size_t)dy * (size_t)dst->w + (size_t)dx] =
                gfx_blend_565_q10(old, px, coverage10);
        }
    }
}

void gfx_surface_gradient_stops(gfx_surface_t *s, int x, int y, int w, int h,
                                const uint32_t *colors, const uint16_t *stops,
                                int n, bool vertical)
{
    int x0;
    int x1;
    int y0;
    int y1;
    int count;

    if (s == NULL || s->px == NULL || colors == NULL || stops == NULL) return;
    if (w < 1 || h < 1 || n < 1 || n > GFX_GRAD_MAX_STOPS) return;
    for (int i = 1; i < n; i++) {
        if (stops[i] < stops[i - 1]) return; /* stop list must ascend */
    }
    x0 = (x < 0) ? 0 : x;
    y0 = (y < 0) ? 0 : y;
    x1 = x + w;
    y1 = y + h;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    if (x0 >= x1 || y0 >= y1) return;

    count = vertical ? h : w;
    for (int pos = 0; pos < count; pos++) {
        int t256 = (count > 1) ? (pos * 256) / (count - 1) : 0;
        uint32_t rgb;
        uint16_t c;

        if (n == 1) {
            rgb = colors[0];
        } else {
            int seg = 0;
            int denom;
            int frac;

            while (seg < n - 2 && t256 > (int)stops[seg + 1]) seg++;
            denom = (int)stops[seg + 1] - (int)stops[seg];
            frac = (denom > 0) ? ((t256 - (int)stops[seg]) * 256) / denom : 0;
            if (frac < 0) frac = 0; else if (frac > 256) frac = 256;
            {
                uint32_t c0 = colors[seg];
                uint32_t c1 = colors[seg + 1];
                unsigned r = (((c0 >> 16) & 0xFFu) * (256u - (unsigned)frac) +
                              ((c1 >> 16) & 0xFFu) * (unsigned)frac + 128u) / 256u;
                unsigned g = (((c0 >> 8) & 0xFFu) * (256u - (unsigned)frac) +
                              ((c1 >> 8) & 0xFFu) * (unsigned)frac + 128u) / 256u;
                unsigned b = ((c0 & 0xFFu) * (256u - (unsigned)frac) +
                              (c1 & 0xFFu) * (unsigned)frac + 128u) / 256u;

                rgb = (r << 16) | (g << 8) | b;
            }
        }
        c = gfx_rgb_to_565(rgb);
        if (vertical) {
            int yy = y + pos;

            if (yy >= y0 && yy < y1) gfx_surface_hline(s, x0, yy, x1 - x0, c);
        } else {
            int xx = x + pos;

            if (xx >= x0 && xx < x1) gfx_surface_vline(s, xx, y0, y1 - y0, c);
        }
    }
}

uint16_t gfx_surface_sample_bilinear(const gfx_surface_t *s, int sx8, int sy8)
{
    int x0;
    int y0;
    int x1;
    int y1;
    int fx;
    int fy;
    uint16_t top;
    uint16_t bot;

    if (s == NULL || s->px == NULL || s->w < 1 || s->h < 1) return 0;
    fx = sx8 & 0xFF;
    fy = sy8 & 0xFF;
    x0 = sx8 >> 8;
    y0 = sy8 >> 8;
    x1 = x0 + 1;
    y1 = y0 + 1;
    if (x0 < 0) x0 = 0; else if (x0 >= s->w) x0 = s->w - 1;
    if (x1 < 0) x1 = 0; else if (x1 >= s->w) x1 = s->w - 1;
    if (y0 < 0) y0 = 0; else if (y0 >= s->h) y0 = s->h - 1;
    if (y1 < 0) y1 = 0; else if (y1 >= s->h) y1 = s->h - 1;
    top = gfx_blend_565(s->px[(size_t)y0 * (size_t)s->w + (size_t)x0],
                        s->px[(size_t)y0 * (size_t)s->w + (size_t)x1],
                        (unsigned)fx);
    bot = gfx_blend_565(s->px[(size_t)y1 * (size_t)s->w + (size_t)x0],
                        s->px[(size_t)y1 * (size_t)s->w + (size_t)x1],
                        (unsigned)fx);
    return gfx_blend_565(top, bot, (unsigned)fy);
}

void gfx_surface_blit_scaled_smooth(gfx_surface_t *dst, const gfx_surface_t *src,
                                    int x, int y, int dw, int dh,
                                    bool use_transparent, uint16_t transparent)
{
    if (dst == NULL || dst->px == NULL || src == NULL || src->px == NULL) return;
    if (dw < 1 || dh < 1 || dw > GFX_MAX_W || dh > GFX_MAX_H) return;
    for (int dy = 0; dy < dh; dy++) {
        int sy8 = (int)(((int64_t)(2 * dy + 1) * 128 * src->h) / dh) - 128;

        for (int dx = 0; dx < dw; dx++) {
            int sx8 = (int)(((int64_t)(2 * dx + 1) * 128 * src->w) / dw) - 128;
            uint16_t px = gfx_surface_sample_bilinear(src, sx8, sy8);

            if (use_transparent && px == transparent) continue;
            gfx_surface_pixel(dst, x + dx, y + dy, px);
        }
    }
}

/*
 * Additive toolkit extensions. They live in this one raster translation unit
 * so pixel access and colour blending still have exactly one implementation;
 * nothing above this line changes behaviour.
 */

uint16_t gfx_blend_565(uint16_t dst, uint16_t src, unsigned coverage)
{
    unsigned a;
    unsigned dr;
    unsigned dg;
    unsigned db;
    unsigned sr;
    unsigned sg;
    unsigned sb;

    if (coverage == 0) return dst;
    if (coverage >= 256) return src;
    a = coverage;
    dr = (dst >> 11) & 0x1Fu;
    dg = (dst >> 5) & 0x3Fu;
    db = dst & 0x1Fu;
    sr = (src >> 11) & 0x1Fu;
    sg = (src >> 5) & 0x3Fu;
    sb = src & 0x1Fu;
    return (uint16_t)((((sr * a + dr * (256u - a) + 128u) / 256u) << 11) |
                      (((sg * a + dg * (256u - a) + 128u) / 256u) << 5) |
                       ((sb * a + db * (256u - a) + 128u) / 256u));
}

/** Plot one anti-aliased sample. The major axis has already been chosen: in
 * steep mode the logical (x,y) pair is swapped before it reaches the surface.
 * Coverage is clamped and converted to the shared 0..256 blend unit. */
static void gfx_aa_plot(gfx_surface_t *s, int x, int y, uint16_t color,
                        double coverage, bool steep)
{
    int px = steep ? y : x;
    int py = steep ? x : y;

    if (coverage <= 0.0) return;
    if (coverage >= 1.0) {
        gfx_surface_pixel(s, px, py, color);
    } else {
        unsigned a = (unsigned)(coverage * 256.0 + 0.5);

        gfx_surface_pixel(s, px, py,
                          gfx_blend_565(gfx_surface_get(s, px, py), color, a));
    }
}

void gfx_surface_line_aa(gfx_surface_t *s, int x1, int y1, int x2, int y2,
                         uint16_t color)
{
    bool steep;
    double dx;
    double dy;
    double gradient;
    double center;
    int x;
    int tmp;

    if (s == NULL || s->px == NULL) return;
    if (x1 == x2 && y1 == y2) {
        gfx_surface_pixel(s, x1, y1, color);
        return;
    }
    /* Walk the longer axis so there is at most one column step per sample. */
    steep = fabs((double)(y2 - y1)) > fabs((double)(x2 - x1));
    if (steep) {
        tmp = x1; x1 = y1; y1 = tmp;
        tmp = x2; x2 = y2; y2 = tmp;
    }
    if (x1 > x2) {
        tmp = x1; x1 = x2; x2 = tmp;
        tmp = y1; y1 = y2; y2 = tmp;
    }
    dx = (double)(x2 - x1);
    dy = (double)(y2 - y1);
    gradient = (dx == 0.0) ? 1.0 : dy / dx;
    /* Pixel centers sit at x+0.5; sample the ideal line there and split the
     * coverage between the two rows it crosses. The final endpoint pass
     * paints both endpoints fully opaque. */
    center = (double)y1 + gradient * 0.5;
    for (x = x1; x <= x2; x++) {
        int iy = (int)floor(center);
        double frac = center - (double)iy;

        gfx_aa_plot(s, x, iy, color, 1.0 - frac, steep);
        gfx_aa_plot(s, x, iy + 1, color, frac, steep);
        center += gradient;
    }
    gfx_aa_plot(s, x1, y1, color, 1.0, steep);
    gfx_aa_plot(s, x2, y2, color, 1.0, steep);
}

void gfx_surface_circle_aa(gfx_surface_t *s, int cx, int cy, int r,
                           uint16_t color)
{
    int y;
    int x;
    double radius;

    if (s == NULL || s->px == NULL || r < 0) return;
    if (r == 0) {
        gfx_surface_pixel(s, cx, cy, color);
        return;
    }
    /* The ideal 1px ring sits half a pixel outside the integer radius, so the
     * r and r+1pixel rows each receive half coverage instead of a hard edge. */
    radius = (double)r + 0.5;
    for (y = cy - r - 2; y <= cy + r + 2; y++) {
        for (x = cx - r - 2; x <= cx + r + 2; x++) {
            double dx = (double)(x - cx);
            double dy = (double)(y - cy);
            double dist = sqrt(dx * dx + dy * dy);
            double cover = 1.0 - fabs(dist - radius);

            if (cover > 0.0) {
                gfx_aa_plot(s, x, y, color, cover, false);
            }
        }
    }
}

void gfx_surface_rect_aa(gfx_surface_t *s, int x, int y, int w, int h,
                         uint16_t color)
{
    int py;
    int px;
    int right;
    int bottom;

    if (s == NULL || s->px == NULL) return;
    if (w < 1 || h < 1) return;
    right = x + w - 1;
    bottom = y + h - 1;
    /* Ideal border lines sit half a pixel outside the integer rect, so the
     * edge column and its outside neighbour share the coverage evenly. */
    for (py = y - 2; py <= bottom + 2; py++) {
        for (px = x - 2; px <= right + 2; px++) {
            double dx = 0.0;
            double dy = 0.0;
            double dist;
            double cover;

            if (px < x) dx = (double)x - 0.5 - (double)px;
            else if (px > right) dx = (double)px - (double)right - 0.5;
            if (py < y) dy = (double)y - 0.5 - (double)py;
            else if (py > bottom) dy = (double)py - (double)bottom - 0.5;
            if (dx > 0.0 && dy > 0.0) {
                dist = sqrt(dx * dx + dy * dy);  /* rounded corner */
            } else if (dx > 0.0 || dy > 0.0) {
                dist = (dx > 0.0) ? dx : dy;     /* straight side */
            } else {
                double l = (double)px - (double)x + 0.5;
                double r = (double)right + 0.5 - (double)px;
                double t = (double)py - (double)y + 0.5;
                double b = (double)bottom + 0.5 - (double)py;

                dist = l;
                if (r < dist) dist = r;
                if (t < dist) dist = t;
                if (b < dist) dist = b;
            }
            cover = 1.0 - dist;
            if (cover > 0.0) {
                gfx_aa_plot(s, px, py, color, cover, false);
            }
        }
    }
}

void gfx_surface_gradient(gfx_surface_t *s, int x, int y, int w, int h,
                          uint16_t c0, uint16_t c1, bool vertical)
{
    int x0;
    int x1;
    int y0;
    int y1;
    int count;

    if (s == NULL || s->px == NULL) return;
    if (w < 1 || h < 1) return;
    x0 = (x < 0) ? 0 : x;
    y0 = (y < 0) ? 0 : y;
    x1 = x + w;
    y1 = y + h;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    if (x0 >= x1 || y0 >= y1) return;

    if (vertical) {
        count = h;
        for (int yy = y0; yy < y1; yy++) {
            double t = (count > 1) ? (double)(yy - y) / (double)(count - 1) : 0.0;
            uint16_t c = gfx_blend_565(c0, c1, (unsigned)(t * 256.0 + 0.5));

            gfx_surface_hline(s, x0, yy, x1 - x0, c);
        }
    } else {
        count = w;
        for (int xx = x0; xx < x1; xx++) {
            double t = (count > 1) ? (double)(xx - x) / (double)(count - 1) : 0.0;
            uint16_t c = gfx_blend_565(c0, c1, (unsigned)(t * 256.0 + 0.5));

            gfx_surface_vline(s, xx, y0, y1 - y0, c);
        }
    }
}

void gfx_surface_blit_atlas(gfx_surface_t *dst, const gfx_surface_t *sheet,
                            int cell_w, int cell_h, int cols, int index,
                            int x, int y, bool use_transparent,
                            uint16_t transparent)
{
    int ox;
    int oy;

    if (dst == NULL || dst->px == NULL || sheet == NULL || sheet->px == NULL) return;
    if (cell_w < 1 || cell_h < 1 || cols < 1 || index < 0) return;
    ox = (index % cols) * cell_w;
    oy = (index / cols) * cell_h;
    if (ox >= sheet->w || oy >= sheet->h) return;
    for (int sy = 0; sy < cell_h && oy + sy < sheet->h; sy++) {
        for (int sx = 0; sx < cell_w && ox + sx < sheet->w; sx++) {
            uint16_t px = sheet->px[(size_t)(oy + sy) * (size_t)sheet->w +
                                    (size_t)(ox + sx)];

            if (use_transparent && px == transparent) continue;
            gfx_surface_pixel(dst, x + sx, y + sy, px);
        }
    }
}

void gfx_surface_composite(gfx_surface_t *dst, const gfx_surface_t *src,
                           int x, int y, unsigned coverage)
{
    if (dst == NULL || dst->px == NULL || src == NULL || src->px == NULL) return;
    for (int sy = 0; sy < src->h; sy++) {
        for (int sx = 0; sx < src->w; sx++) {
            int dx = x + sx;
            int dy = y + sy;
            uint16_t px;

            if (dx < 0 || dy < 0 || dx >= dst->w || dy >= dst->h) continue;
            px = src->px[(size_t)sy * (size_t)src->w + (size_t)sx];
            dst->px[(size_t)dy * (size_t)dst->w + (size_t)dx] =
                gfx_blend_565(dst->px[(size_t)dy * (size_t)dst->w + (size_t)dx],
                              px, coverage);
        }
    }
}

void gfx_surface_composite_keyed(gfx_surface_t *dst, const gfx_surface_t *src,
                                 int x, int y, unsigned coverage,
                                 uint16_t transparent)
{
    if (dst == NULL || dst->px == NULL || src == NULL || src->px == NULL) return;
    for (int sy = 0; sy < src->h; sy++) {
        for (int sx = 0; sx < src->w; sx++) {
            int dx = x + sx;
            int dy = y + sy;
            uint16_t px;

            if (dx < 0 || dy < 0 || dx >= dst->w || dy >= dst->h) continue;
            px = src->px[(size_t)sy * (size_t)src->w + (size_t)sx];
            if (px == transparent) continue;
            dst->px[(size_t)dy * (size_t)dst->w + (size_t)dx] =
                gfx_blend_565(dst->px[(size_t)dy * (size_t)dst->w + (size_t)dx],
                              px, coverage);
        }
    }
}

/* -------------------------------------------------------------------------
 * Bounded game helpers: tilemaps, particles and layers.
 * ------------------------------------------------------------------------- */

bool gfx_tilemap_create(gfx_tilemap_t *map, const char *name,
                        const gfx_surface_t *sheet, int cols, int rows,
                        int cell_w, int cell_h, int z,
                        bool use_transparent, uint16_t transparent)
{
    size_t n;

    if (map == NULL) return false;
    memset(map, 0, sizeof(*map));
    if (name == NULL || sheet == NULL || sheet->px == NULL) return false;
    if (cols < 1 || cols > GFX_TILEMAP_MAX_COLS ||
        rows < 1 || rows > GFX_TILEMAP_MAX_ROWS) return false;
    if (cell_w < 1 || cell_w > GFX_TILEMAP_MAX_CELL ||
        cell_h < 1 || cell_h > GFX_TILEMAP_MAX_CELL) return false;
    if ((int64_t)cols * (int64_t)cell_w > sheet->w ||
        (int64_t)rows * (int64_t)cell_h > sheet->h) return false;
    n = (size_t)cols * (size_t)rows;
    map->cells = (uint32_t *)p4heap_alloc_psram(n * sizeof(uint32_t));
    if (map->cells == NULL) return false;
    memset(map->cells, 0, n * sizeof(uint32_t));
    strncpy(map->name, name, sizeof(map->name) - 1);
    map->sheet = sheet;
    map->cols = cols;
    map->rows = rows;
    map->cell_w = cell_w;
    map->cell_h = cell_h;
    map->z = z;
    map->use_transparent = use_transparent;
    map->transparent = transparent;
    return true;
}

void gfx_tilemap_free(gfx_tilemap_t *map)
{
    if (map == NULL) return;
    heap_caps_free(map->cells);
    memset(map, 0, sizeof(*map));
}

bool gfx_tilemap_set(gfx_tilemap_t *map, int col, int row, int index,
                     unsigned flags)
{
    if (map == NULL || map->cells == NULL) return false;
    if (col < 0 || col >= map->cols || row < 0 || row >= map->rows) return false;
    if (index < 0 || index > 0xFFFF) return false;
    map->cells[(size_t)row * (size_t)map->cols + (size_t)col] =
        (uint32_t)index | ((uint32_t)(flags & 0xFFu) << 16);
    return true;
}

uint32_t gfx_tilemap_get(const gfx_tilemap_t *map, int col, int row)
{
    if (map == NULL || map->cells == NULL) return 0;
    if (col < 0 || col >= map->cols || row < 0 || row >= map->rows) return 0;
    return map->cells[(size_t)row * (size_t)map->cols + (size_t)col];
}

/** Mirror a scratch cell in place. Pairwise swaps only: no second blit path. */
static void gfx_tile_flip_inplace(gfx_surface_t *s, bool flip_x, bool flip_y)
{
    uint16_t tmp;

    if (s == NULL || s->px == NULL) return;
    if (flip_x) {
        for (int y = 0; y < s->h; y++) {
            for (int x = 0; x < s->w / 2; x++) {
                tmp = s->px[(size_t)y * (size_t)s->w + (size_t)x];
                s->px[(size_t)y * (size_t)s->w + (size_t)x] =
                    s->px[(size_t)y * (size_t)s->w + (size_t)(s->w - 1 - x)];
                s->px[(size_t)y * (size_t)s->w + (size_t)(s->w - 1 - x)] = tmp;
            }
        }
    }
    if (flip_y) {
        for (int y = 0; y < s->h / 2; y++) {
            for (int x = 0; x < s->w; x++) {
                tmp = s->px[(size_t)y * (size_t)s->w + (size_t)x];
                s->px[(size_t)y * (size_t)s->w + (size_t)x] =
                    s->px[(size_t)(s->h - 1 - y) * (size_t)s->w + (size_t)x];
                s->px[(size_t)(s->h - 1 - y) * (size_t)s->w + (size_t)x] = tmp;
            }
        }
    }
}

void gfx_tilemap_draw(const gfx_tilemap_t *map, gfx_surface_t *dst, int x, int y)
{
    gfx_surface_t cell = {0};
    gfx_surface_t rot = {0};
    int sheet_cols;

    if (map == NULL || map->cells == NULL || map->sheet == NULL ||
        map->sheet->px == NULL || dst == NULL || dst->px == NULL) return;
    if (map->cell_w < 1) return;
    sheet_cols = map->sheet->w / map->cell_w;
    if (sheet_cols < 1) sheet_cols = 1;
    if (!gfx_surface_alloc(&cell, map->cell_w, map->cell_h)) return;
    for (int row = 0; row < map->rows; row++) {
        for (int col = 0; col < map->cols; col++) {
            uint32_t packed = map->cells[(size_t)row * (size_t)map->cols +
                                         (size_t)col];
            unsigned flags = (packed >> 16) & 0xFFu;
            const gfx_surface_t *stamp = &cell;

            if (flags & GFX_TILE_HIDDEN) continue;
            /* Extract the sheet cell through the ONE atlas blit core. The
             * atlas width is the SHEET's column count, not the map's. */
            gfx_surface_clear(&cell, map->transparent);
            gfx_surface_blit_atlas(&cell, map->sheet, map->cell_w, map->cell_h,
                                   sheet_cols, (int)(packed & 0xFFFFu),
                                   0, 0, map->use_transparent,
                                   map->transparent);
            if (flags & (GFX_TILE_FLIP_X | GFX_TILE_FLIP_Y)) {
                gfx_tile_flip_inplace(&cell,
                                      (flags & GFX_TILE_FLIP_X) != 0,
                                      (flags & GFX_TILE_FLIP_Y) != 0);
            }
            if (flags & GFX_TILE_ROT90) {
                gfx_surface_free(&rot);
                if (!gfx_surface_rotate_cw(&cell, 1, &rot)) continue;
                stamp = &rot;
            }
            /* Stamp the transformed cell through that same core (a 1-cell
             * view), so every tile pixel follows one clipping/blit routine. */
            gfx_surface_blit_atlas(dst, stamp, stamp->w, stamp->h, 1, 0,
                                   x + col * map->cell_w,
                                   y + row * map->cell_h,
                                   map->use_transparent, map->transparent);
        }
    }
    gfx_surface_free(&rot);
    gfx_surface_free(&cell);
}

void gfx_tilemap_draw_all(gfx_tilemap_t **maps, int count,
                          gfx_surface_t *dst, int x, int y)
{
    int order[GFX_TILEMAP_SLOTS];
    int n = 0;

    if (maps == NULL || dst == NULL || dst->px == NULL) return;
    if (count > GFX_TILEMAP_SLOTS) count = GFX_TILEMAP_SLOTS;
    for (int i = 0; i < count; i++) {
        if (maps[i] != NULL) order[n++] = i;
    }
    /* Insertion sort: small fixed bound, no scratch allocation. */
    for (int i = 1; i < n; i++) {
        int key = order[i];
        int j = i - 1;

        while (j >= 0 && maps[order[j]]->z > maps[key]->z) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }
    for (int i = 0; i < n; i++) {
        gfx_tilemap_draw(maps[order[i]], dst, x, y);
    }
}

uint32_t gfx_rand_next(uint32_t *state)
{
    if (state == NULL) return 0;
    *state = *state * 1664525u + 1013904223u;
    return *state;
}

void gfx_emitter_reset(gfx_emitter_t *e, uint32_t seed)
{
    if (e == NULL) return;
    memset(e, 0, sizeof(*e));
    e->rng = seed;
}

int gfx_emitter_emit(gfx_emitter_t *e, int n, int x, int y, int spread,
                     uint16_t color, uint16_t life)
{
    int spawned = 0;

    if (e == NULL || n < 1) return 0;
    if (spread < 0) spread = 0;
    if (spread > 1024) spread = 1024;  /* keep the modulo span in range */
    for (int i = 0; i < GFX_PARTICLE_MAX && spawned < n; i++) {
        gfx_particle_t *p = &e->p[i];
        int dx;
        int dy;
        int vx;

        if (p->alive) continue;
        dx = (int)(gfx_rand_next(&e->rng) % (uint32_t)(2 * spread + 1)) - spread;
        dy = (int)(gfx_rand_next(&e->rng) % (uint32_t)(2 * spread + 1)) - spread;
        vx = (int)(gfx_rand_next(&e->rng) % 201u) - 100;
        {
            int64_t px = (int64_t)(x + dx) * 256;
            int64_t py = (int64_t)(y + dy) * 256;

            if (px < -32768) px = -32768;
            if (px > 32767) px = 32767;
            if (py < -32768) py = -32768;
            if (py > 32767) py = 32767;
            p->x = (int16_t)px;
            p->y = (int16_t)py;
        }
        p->vx = (int16_t)vx;
        p->vy = (int16_t)(-(int)(gfx_rand_next(&e->rng) % 161u) - 16);
        p->life = life;
        p->max_life = (life > 0) ? life : 1;
        p->color = color;
        p->size = 1;
        p->alive = 1;
        spawned++;
    }
    return spawned;
}

int gfx_emitter_step(gfx_emitter_t *e, int ticks, int gravity)
{
    int live = 0;

    if (e == NULL || ticks < 1) return gfx_emitter_live(e);
    for (int i = 0; i < GFX_PARTICLE_MAX; i++) {
        gfx_particle_t *p = &e->p[i];

        if (!p->alive) continue;
        {
            int32_t nx = (int32_t)p->x + (int32_t)p->vx * ticks;
            int32_t ny = (int32_t)p->y + (int32_t)p->vy * ticks +
                         (int32_t)gravity * ticks;
            int32_t nv = (int32_t)p->vy + (int32_t)gravity * ticks;

            if (nx < -32768) nx = -32768;
            if (nx > 32767) nx = 32767;
            if (ny < -32768) ny = -32768;
            if (ny > 32767) ny = 32767;
            if (nv < -32768) nv = -32768;
            if (nv > 32767) nv = 32767;
            p->x = (int16_t)nx;
            p->y = (int16_t)ny;
            p->vy = (int16_t)nv;
        }
        if (p->life <= (uint16_t)ticks) {
            p->alive = 0;
            p->life = 0;
        } else {
            p->life -= (uint16_t)ticks;
            live++;
        }
    }
    return live;
}

int gfx_emitter_live(const gfx_emitter_t *e)
{
    int live = 0;

    if (e == NULL) return 0;
    for (int i = 0; i < GFX_PARTICLE_MAX; i++) {
        if (e->p[i].alive) live++;
    }
    return live;
}

void gfx_emitter_draw(const gfx_emitter_t *e, gfx_surface_t *dst,
                      int ox, int oy)
{
    if (e == NULL || dst == NULL || dst->px == NULL) return;
    for (int i = 0; i < GFX_PARTICLE_MAX; i++) {
        const gfx_particle_t *p = &e->p[i];
        unsigned coverage;

        if (!p->alive) continue;
        coverage = (unsigned)p->life * 256u / (unsigned)p->max_life;
        if (coverage > 256u) coverage = 256u;
        for (int sy = 0; sy < p->size; sy++) {
            for (int sx = 0; sx < p->size; sx++) {
                int px = ox + (p->x >> 8) + sx;
                int py = oy + (p->y >> 8) + sy;

                gfx_surface_pixel(dst, px, py,
                                  gfx_blend_565(gfx_surface_get(dst, px, py),
                                                p->color, coverage));
            }
        }
    }
}

void gfx_layer_bind(gfx_layer_t *layer, const char *name,
                    const gfx_surface_t *surface, int x, int y,
                    unsigned alpha, int z)
{
    if (layer == NULL) return;
    memset(layer, 0, sizeof(*layer));
    layer->surface = surface;
    if (name != NULL) {
        strncpy(layer->name, name, sizeof(layer->name) - 1);
    }
    layer->x = x;
    layer->y = y;
    layer->z = z;
    layer->alpha = (alpha > 256u) ? 256u : alpha;
    layer->visible = true;
}

bool gfx_layer_mark_dirty(gfx_layer_t *layer, int x, int y, int w, int h)
{
    int x0;
    int y0;
    int x1;
    int y1;

    if (layer == NULL || layer->surface == NULL ||
        layer->surface->px == NULL) return false;
    if (w < 1 || h < 1) {
        x0 = 0;
        y0 = 0;
        x1 = layer->surface->w;
        y1 = layer->surface->h;
    } else {
        x0 = (x < 0) ? 0 : x;
        y0 = (y < 0) ? 0 : y;
        x1 = x + w;
        y1 = y + h;
        if (x1 > layer->surface->w) x1 = layer->surface->w;
        if (y1 > layer->surface->h) y1 = layer->surface->h;
    }
    if (x0 >= x1 || y0 >= y1) return false;
    if (!layer->dirty) {
        layer->dx = x0;
        layer->dy = y0;
        layer->dw = x1 - x0;
        layer->dh = y1 - y0;
    } else {
        int nx0 = (x0 < layer->dx) ? x0 : layer->dx;
        int ny0 = (y0 < layer->dy) ? y0 : layer->dy;
        int nx1 = (x1 > layer->dx + layer->dw) ? x1 : layer->dx + layer->dw;
        int ny1 = (y1 > layer->dy + layer->dh) ? y1 : layer->dy + layer->dh;

        layer->dx = nx0;
        layer->dy = ny0;
        layer->dw = nx1 - nx0;
        layer->dh = ny1 - ny0;
    }
    layer->dirty = true;
    return true;
}

void gfx_layer_clear_dirty(gfx_layer_t *layer)
{
    if (layer == NULL) return;
    layer->dirty = false;
    layer->dx = 0;
    layer->dy = 0;
    layer->dw = 0;
    layer->dh = 0;
}

bool gfx_layer_dirty_rect(const gfx_layer_t *layer,
                          int *x, int *y, int *w, int *h)
{
    if (layer == NULL || !layer->dirty || layer->surface == NULL) return false;
    if (x != NULL) *x = layer->x + layer->dx;
    if (y != NULL) *y = layer->y + layer->dy;
    if (w != NULL) *w = layer->dw;
    if (h != NULL) *h = layer->dh;
    return true;
}

void gfx_layer_present(gfx_surface_t *dst, gfx_layer_t *layer)
{
    gfx_surface_t view = {0};

    if (dst == NULL || dst->px == NULL || layer == NULL) return;
    if (!layer->visible || !layer->dirty || layer->alpha == 0 ||
        layer->surface == NULL || layer->surface->px == NULL) return;
    /* A window into the SAME borrowed pixels: still one gfx_surface_t, so the
     * one composite primitive does all blending and clipping. */
    view.px = layer->surface->px +
              (size_t)layer->dy * (size_t)layer->surface->w +
              (size_t)layer->dx;
    view.w = layer->dw;
    view.h = layer->dh;
    gfx_surface_composite(dst, &view, layer->x + layer->dx,
                          layer->y + layer->dy, layer->alpha);
    gfx_layer_clear_dirty(layer);
}

void gfx_layer_present_all(gfx_surface_t *dst, gfx_layer_t **layers, int count)
{
    int order[GFX_LAYER_SLOTS];
    int n = 0;

    if (dst == NULL || dst->px == NULL || layers == NULL) return;
    if (count > GFX_LAYER_SLOTS) count = GFX_LAYER_SLOTS;
    for (int i = 0; i < count; i++) {
        if (layers[i] != NULL) order[n++] = i;
    }
    for (int i = 1; i < n; i++) {
        int key = order[i];
        int j = i - 1;

        while (j >= 0 && layers[order[j]]->z > layers[key]->z) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }
    for (int i = 0; i < n; i++) {
        gfx_layer_present(dst, layers[order[i]]);
    }
}

/* -------------------------------------------------------------------------
 * Mode 13h-style indexed canvas.
 *
 * 320x200 indices live in PSRAM; the palette holds RGB888 words. Every write
 * expands into the SAME RGB565 `px` buffer through gfx_surface_pixel() /
 * gfx_surface_hline(), so the existing presenter (shadow diff + vsync staged
 * path) needs no changes and no LVGL I8 canvas exists. The DOS dither core
 * above is shared with the 256-entry palette via gfx_dither_to_dos_n().
 * ------------------------------------------------------------------------- */

uint32_t gfx_vga_default_palette(unsigned idx)
{
    if (idx >= P4_CONFIG_VGA_PALETTE_ENTRIES) return 0u;
    if (idx < 16u) {
        /* The ONE fixed CGA table — never copied into this translation unit. */
        return ansi_cga_color((uint8_t)idx);
    }
    if (idx < 232u) {
        /* xterm-256 cube (identical to the one decoder in tui_256_rgb(); gfx
         * is a leaf below tui, so it cannot include tui_frame.h). No second
         * palette data: these are the decoder's fixed level values. */
        static const int levels[6] = {0, 95, 135, 175, 215, 255};
        unsigned n = idx - 16u;

        return ((uint32_t)levels[n / 36u] << 16) |
               ((uint32_t)levels[(n / 6u) % 6u] << 8) |
               (uint32_t)levels[n % 6u];
    }
    {
        int v = 8 + (int)(idx - 232u) * 10;

        if (v > 255) v = 255;
        return ((uint32_t)v << 16) | ((uint32_t)v << 8) | (uint32_t)v;
    }
}

/** The ONE clipping path for indexed writes: fill, column, dirty and pixel
 *  all reduce a requested rect to the same half-open, in-bounds box. */
static bool gfx_vga_clip(const gfx_surface_t *s, int *x, int *y, int *w, int *h)
{
    int x0;
    int y0;
    int x1;
    int y1;

    if (s == NULL || !s->vga_mode || s->w < 1 || s->h < 1) return false;
    if (*w < 1 || *h < 1) return false;
    x0 = (*x < 0) ? 0 : *x;
    y0 = (*y < 0) ? 0 : *y;
    x1 = *x + *w;
    y1 = *y + *h;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    if (x0 >= x1 || y0 >= y1) return false;
    *x = x0;
    *y = y0;
    *w = x1 - x0;
    *h = y1 - y0;
    return true;
}

void gfx_vga_close(gfx_surface_t *s)
{
    if (s == NULL) return;
    heap_caps_free(s->vga_vram);
    s->vga_vram = NULL;
    s->vga_mode = false;
    heap_caps_free(s->vga_palette);
    s->vga_palette = NULL;
    gfx_vga_dirty_clear(s);
    gfx_surface_free(s);
}

bool gfx_vga_init(gfx_surface_t *s)
{
    size_t vram_bytes;

    if (s == NULL) return false;
    /* Idempotent: tear down any previous indexed canvas (and any ordinary
     * surface) before allocating the new one, so no VRAM is ever leaked. */
    gfx_vga_close(s);
    if (!gfx_surface_alloc(s, P4_CONFIG_VGA_W, P4_CONFIG_VGA_H)) return false;
    vram_bytes = (size_t)P4_CONFIG_VGA_W * (size_t)P4_CONFIG_VGA_H;
    s->vga_vram = p4heap_alloc_psram(vram_bytes);
    if (s->vga_vram == NULL) {
        gfx_surface_free(s);
        return false;
    }
    memset(s->vga_vram, 0, vram_bytes);
    /* The palette lives in PSRAM too: embedding 1 KiB in every gfx_surface_t
     * would multiply internal BSS across all static surfaces and overflow the
     * P4 test image. Only an active indexed canvas pays for it. */
    s->vga_palette = p4heap_alloc_psram(
        P4_CONFIG_VGA_PALETTE_ENTRIES * sizeof(uint32_t));
    if (s->vga_palette == NULL) {
        heap_caps_free(s->vga_vram);
        s->vga_vram = NULL;
        gfx_surface_free(s);
        return false;
    }
    for (unsigned i = 0; i < P4_CONFIG_VGA_PALETTE_ENTRIES; i++) {
        s->vga_palette[i] = gfx_vga_default_palette(i);
    }
    s->vga_mode = true;
    /* Palette 0 is CGA black: seed every RGB565 pixel from VRAM index 0. */
    gfx_vga_refresh(s);
    return true;
}

void gfx_vga_palette_set(gfx_surface_t *s, unsigned idx, uint32_t rgb)
{
    if (s == NULL || !s->vga_mode ||
        idx >= P4_CONFIG_VGA_PALETTE_ENTRIES) return;
    s->vga_palette[idx] = rgb & 0x00FFFFFFu;
    /* A palette edit recolours every VRAM index without changing one index,
     * so a shadow diff cannot see it. Mark one full dirty frame instead of
     * eagerly re-expanding 64K pixels; the present expands VRAM+palette
     * directly into the panel framebuffer. */
    gfx_vga_dirty(s, 0, 0, 0, 0);
}

uint8_t *gfx_vga_vram_mut(gfx_surface_t *s)
{
    if (s == NULL || !s->vga_mode) return NULL;
    return s->vga_vram;
}

void gfx_vga_dirty(gfx_surface_t *s, int x, int y, int w, int h)
{
    int x0;
    int y0;
    int w0;
    int h0;

    if (s == NULL || !s->vga_mode) return;
    if (s->vga_dirty_full) return; /* already whole-frame: nothing to add */
    if (w < 1 || h < 1) {
        s->vga_dx = 0;
        s->vga_dy = 0;
        s->vga_dw = s->w;
        s->vga_dh = s->h;
        s->vga_dirty = true;
        s->vga_dirty_full = true;
        return;
    }
    x0 = x;
    y0 = y;
    w0 = w;
    h0 = h;
    if (!gfx_vga_clip(s, &x0, &y0, &w0, &h0)) return;
    if (!s->vga_dirty) {
        s->vga_dx = x0;
        s->vga_dy = y0;
        s->vga_dw = w0;
        s->vga_dh = h0;
        s->vga_dirty = true;
        return;
    }
    {
        int nx0 = (x0 < s->vga_dx) ? x0 : s->vga_dx;
        int ny0 = (y0 < s->vga_dy) ? y0 : s->vga_dy;
        int nx1 = (x0 + w0 > s->vga_dx + s->vga_dw) ?
                  x0 + w0 : s->vga_dx + s->vga_dw;
        int ny1 = (y0 + h0 > s->vga_dy + s->vga_dh) ?
                  y0 + h0 : s->vga_dy + s->vga_dh;

        s->vga_dx = nx0;
        s->vga_dy = ny0;
        s->vga_dw = nx1 - nx0;
        s->vga_dh = ny1 - ny0;
    }
}

bool gfx_vga_dirty_rect(const gfx_surface_t *s, int *x, int *y, int *w, int *h,
                        bool *full)
{
    if (s == NULL || !s->vga_mode || !s->vga_dirty) return false;
    if (x != NULL) *x = s->vga_dx;
    if (y != NULL) *y = s->vga_dy;
    if (w != NULL) *w = s->vga_dw;
    if (h != NULL) *h = s->vga_dh;
    if (full != NULL) *full = s->vga_dirty_full;
    return true;
}

void gfx_vga_dirty_clear(gfx_surface_t *s)
{
    if (s == NULL) return;
    s->vga_dirty = false;
    s->vga_dirty_full = false;
    s->vga_dx = 0;
    s->vga_dy = 0;
    s->vga_dw = 0;
    s->vga_dh = 0;
}

GFX_IRAM_ATTR void gfx_vga_expand_row(uint16_t *dst, const uint8_t *idx,
                                      const uint32_t *palette, int n)
{
    if (dst == NULL || idx == NULL || palette == NULL || n < 1) return;
    for (int i = 0; i < n; i++) {
        dst[i] = gfx_rgb_to_565(palette[idx[i]]);
    }
}

void gfx_vga_refresh(gfx_surface_t *s)
{
    if (s == NULL || !s->vga_mode || s->px == NULL || s->vga_vram == NULL) return;
    for (int y = 0; y < s->h; y++) {
        size_t row = (size_t)y * (size_t)s->w;

        gfx_vga_expand_row(s->px + row, s->vga_vram + row,
                           s->vga_palette, s->w);
    }
    gfx_vga_dirty(s, 0, 0, 0, 0);
}

void gfx_vga_pixel(gfx_surface_t *s, int x, int y, uint8_t idx)
{
    if (s == NULL || !s->vga_mode || s->px == NULL || s->vga_vram == NULL) return;
    if (x < 0 || y < 0 || x >= s->w || y >= s->h) return;
    /* idx is uint8_t; palette entries are 256, so any value is in range. */
    s->vga_vram[(size_t)y * (size_t)s->w + (size_t)x] = idx;
    gfx_surface_pixel(s, x, y, gfx_rgb_to_565(s->vga_palette[idx]));
    gfx_vga_dirty(s, x, y, 1, 1);
}

void gfx_vga_column(gfx_surface_t *s, int x, int y, int h,
                    const uint8_t *colormap, const uint8_t *src, int src_step)
{
    int cx;
    int cy;
    int cw;
    int ch;

    if (src == NULL) return;
    cx = x;
    cy = y;
    cw = 1;
    ch = h;
    if (!gfx_vga_clip(s, &cx, &cy, &cw, &ch)) return;
    if (src_step < 1) src_step = 1;
    src += (size_t)(cy - y) * (size_t)src_step;
    for (int r = 0; r < ch; r++) {
        uint8_t v = src[(size_t)r * (size_t)src_step];
        uint8_t idx = (colormap != NULL) ? colormap[v] : v;

        /* One raster path: gfx_vga_pixel writes VRAM + px and marks dirty. */
        gfx_vga_pixel(s, cx, cy + r, idx);
    }
}

void gfx_vga_fill(gfx_surface_t *s, int x, int y, int w, int h, uint8_t idx)
{
    int x0;
    int y0;
    int w0;
    int h0;
    uint16_t color;

    if (s == NULL || !s->vga_mode || s->px == NULL || s->vga_vram == NULL) return;
    x0 = x;
    y0 = y;
    w0 = w;
    h0 = h;
    if (!gfx_vga_clip(s, &x0, &y0, &w0, &h0)) return;
    color = gfx_rgb_to_565(s->vga_palette[idx]);
    for (int yy = y0; yy < y0 + h0; yy++) {
        size_t row = (size_t)yy * (size_t)s->w + (size_t)x0;

        memset(s->vga_vram + row, idx, (size_t)w0);
        gfx_surface_hline(s, x0, yy, w0, color);
    }
    gfx_vga_dirty(s, x0, y0, w0, h0);
}

void gfx_vga_blit_rgb565(gfx_surface_t *s, const gfx_surface_t *src,
                         int x, int y)
{
    if (s == NULL || !s->vga_mode || s->px == NULL || s->vga_vram == NULL) return;
    if (src == NULL || src->px == NULL) return;
    for (int sy = 0; sy < src->h; sy++) {
        const uint16_t *row = src->px + (size_t)sy * (size_t)src->w;

        for (int sx = 0; sx < src->w; sx++) {
            uint8_t idx = gfx_dither_to_dos_n(row[sx], x + sx, y + sy,
                                              s->vga_palette,
                                              P4_CONFIG_VGA_PALETTE_ENTRIES);

            gfx_vga_pixel(s, x + sx, y + sy, idx);
        }
    }
}

int gfx_vga_scale_for_board(int panel_w, int panel_h, int *scale)
{
    int k;

    if (scale != NULL) *scale = 1;
    if (panel_w < P4_CONFIG_VGA_W || panel_h < P4_CONFIG_VGA_H) return 1;
    k = panel_w / P4_CONFIG_VGA_W;
    {
        int kh = panel_h / P4_CONFIG_VGA_H;

        if (kh < k) k = kh;
    }
    if (k > P4_CONFIG_VGA_MAX_SCALE) k = P4_CONFIG_VGA_MAX_SCALE;
    if (k < 1) k = 1;
    if (scale != NULL) *scale = k;
    return k;
}

const uint8_t *gfx_vga_vram(const gfx_surface_t *s)
{
    if (s == NULL || !s->vga_mode) return NULL;
    return s->vga_vram;
}

const uint32_t *gfx_vga_palette(const gfx_surface_t *s)
{
    if (s == NULL || !s->vga_mode) return NULL;
    return s->vga_palette;
}
