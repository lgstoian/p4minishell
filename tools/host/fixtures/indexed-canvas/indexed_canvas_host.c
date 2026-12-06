/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file indexed_canvas_host.c
 * @module gfx
 * @layer leaf
 * @domain ui
 * @provides board-free proof of the shipped 320x200 / 256-colour indexed canvas
 * @status stable
 * @test tools/indexed_proof_gate.py
 * @hard-rule ai-context.md#image-support-rules
 * @brief Compiles the REAL components/gfx/gfx.c (plus the REAL components/ansi/
 *        ansi.c for ansi_cga_color) with tiny allocator stubs. Every pixel is
 *        painted through the shipped gfx_vga_* API and the ONE existing RGB565
 *        raster core; this file never defines a second VRAM buffer, palette or
 *        quantiser and never writes into a surface buffer directly. No IDF, no
 *        display, no board (harness.md sect 0).
 *
 * Usage: indexed_canvas_host.c <output-directory>
 * Writes vram.bin (exactly 320*200 raw index bytes), palette.bin (256 little-
 * endian RGB888 words) and defaults.bin (the same for gfx_vga_default_palette).
 * The Python gate expands the indices through that palette; this harness never
 * emits a second raster image.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The only host substitutions: ESP allocator declarations -> libc malloc. They
 * replace no rendering behaviour. */
void heap_caps_free(void *p) { free(p); }
void *p4heap_alloc_psram(size_t n) { return malloc(n ? n : 1); }
void *p4heap_realloc_psram(void *p, size_t n) { return realloc(p, n); }

/* THE REAL raster translation unit, not a copy or a model. */
#include "../../../../components/gfx/gfx.c"

/* gfx.c references the font table; no text verb is called here. */
const uint8_t gfx_font8x8[GFX_FONT_GLYPHS][GFX_FONT_H] = {{0}};

#define REQ(cond, msg) do {                                                   \
    if (!(cond)) {                                                            \
        fprintf(stderr, "[INDEXED] FAIL %s\n", (msg));                       \
        return 2;                                                             \
    }                                                                         \
} while (0)

#define VW P4_CONFIG_VGA_W
#define VH P4_CONFIG_VGA_H
#define VN (VW * VH)
#define VP P4_CONFIG_VGA_PALETTE_ENTRIES
#define CUSTOM_IDX 200u
#define CUSTOM_RGB 0x0012FE34u

static int write_dump(const char *dir, const char *name,
                      const void *data, size_t n)
{
    char path[600];

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    if (f == NULL) return 0;
    size_t written = fwrite(data, 1, n, f);
    int ok = (written == n);
    fclose(f);
    return ok;
}

int main(int argc, char **argv)
{
    const char *dir = (argc > 1) ? argv[1] : ".";
    gfx_surface_t vga = {0};
    gfx_surface_t src = {0};
    const uint8_t *vram;
    const uint32_t *pal;
    uint8_t pal_bytes[VP * 4];
    uint8_t def_bytes[VP * 4];
    int seen[VP];
    int api_init = 0, api_defaults = 0, api_set = 0, api_pixel = 0;
    int api_fill = 0, api_blit = 0, api_refresh = 0, api_vram = 0;
    int distinct = 0;
    unsigned max_index = 0;

    memset(seen, 0, sizeof(seen));

    /* 1. Init + the real default palette. Slots 0..15 MUST be the committed
     *    CGA colours from the one ansi_cga_color() source. */
    REQ(VW == 320 && VH == 200 && VP == 256, "VGA geometry");
    REQ(gfx_vga_init(&vga), "gfx_vga_init");
    api_init = 1;
    vram = gfx_vga_vram(&vga);
    pal = gfx_vga_palette(&vga);
    REQ(vram != NULL && pal != NULL, "read-only accessors");
    api_vram = 1;
    for (unsigned i = 0; i < VP; i++) {
        uint32_t def = gfx_vga_default_palette(i);

        if (i < 16) REQ(def == ansi_cga_color((uint8_t)i), "CGA seed slot");
        gfx_vga_palette_set(&vga, i, def);
        def_bytes[4 * i + 0] = (uint8_t)(def & 0xFFu);
        def_bytes[4 * i + 1] = (uint8_t)((def >> 8) & 0xFFu);
        def_bytes[4 * i + 2] = (uint8_t)((def >> 16) & 0xFFu);
        def_bytes[4 * i + 3] = 0;
    }
    api_defaults = 1;
    api_set = 1;

    /* 2. Prove palette_set is honoured with one deliberate non-default slot. */
    REQ(CUSTOM_RGB != gfx_vga_default_palette(CUSTOM_IDX), "override is distinct");
    gfx_vga_palette_set(&vga, CUSTOM_IDX, CUSTOM_RGB);
    REQ(gfx_vga_palette(&vga)[CUSTOM_IDX] == CUSTOM_RGB, "palette_set applied");

    /* 3. Paint the whole scene through the API. No direct buffer writes. */
    gfx_vga_fill(&vga, 0, 0, VW, VH, 0);
    api_fill = 1;
    for (unsigned i = 0; i < 16; i++) {
        gfx_vga_fill(&vga, (int)(i * 20), 20, 20, 24, (uint8_t)i);
    }
    for (unsigned i = 0; i < 240; i++) {
        gfx_vga_fill(&vga, (int)i, 160, 1, 20, (uint8_t)(i + 16));
    }
    gfx_vga_fill(&vga, 280, 40, 32, 32, (uint8_t)CUSTOM_IDX);
    for (int i = 0; i < 40; i++) {
        gfx_vga_pixel(&vga, 10 + i, 60 + i, 15);
    }
    api_pixel = 1;

    /* The high-colour source uses ONLY the existing RGB565 raster primitives;
     * the one shipped quantiser maps it into VRAM on the blit. */
    REQ(gfx_surface_alloc(&src, 32, 32), "gfx_surface_alloc");
    gfx_surface_clear(&src, gfx_rgb_to_565(0x000000));
    gfx_surface_rect(&src, 0, 0, 32, 32, gfx_rgb_to_565(0xFF0000), true);
    gfx_surface_circle(&src, 16, 16, 12, gfx_rgb_to_565(0x00FF00), true);
    gfx_surface_rect(&src, 8, 8, 16, 16, gfx_rgb_to_565(0x0000FF), false);
    gfx_vga_blit_rgb565(&vga, &src, 60, 70);
    api_blit = 1;
    gfx_surface_free(&src);

    /* 4. Refresh expands VRAM through the palette into the ONE surface. */
    gfx_vga_refresh(&vga);
    api_refresh = 1;
    /* Read through the existing accessor, never by indexing a surface buffer. */
    REQ(gfx_surface_get(&vga, 30, 30) ==
        gfx_rgb_to_565(gfx_vga_palette(&vga)[1]), "refresh expands index 1");

    /* 5. Machine-readable report + raw dumps for the Python gate. */
    for (unsigned i = 0; i < VP; i++) {
        uint32_t c = gfx_vga_palette(&vga)[i];

        pal_bytes[4 * i + 0] = (uint8_t)(c & 0xFFu);
        pal_bytes[4 * i + 1] = (uint8_t)((c >> 8) & 0xFFu);
        pal_bytes[4 * i + 2] = (uint8_t)((c >> 16) & 0xFFu);
        pal_bytes[4 * i + 3] = 0;
    }
    for (int i = 0; i < VN; i++) {
        unsigned v = vram[i];

        if (v > max_index) max_index = v;
        if (!seen[v]++) distinct++;
    }
    REQ(max_index < VP, "index range");
    REQ(distinct > 1, "multiple indices");
    REQ(write_dump(dir, "vram.bin", vram, VN), "write vram.bin");
    REQ(write_dump(dir, "palette.bin", pal_bytes, sizeof(pal_bytes)),
        "write palette.bin");
    REQ(write_dump(dir, "defaults.bin", def_bytes, sizeof(def_bytes)),
        "write defaults.bin");

    printf("[INDEXED] begin w=%d h=%d pal=%d\n", VW, VH, VP);
    printf("[INDEXED] api init=%d defaults=%d palette_set=%d pixel=%d "
           "fill=%d blit=%d refresh=%d vram=%d\n",
           api_init, api_defaults, api_set, api_pixel, api_fill, api_blit,
           api_refresh, api_vram);
    printf("[INDEXED] dump vram.bin bytes=%d\n", VN);
    printf("[INDEXED] dump palette.bin entries=%d\n", VP);
    printf("[INDEXED] dump defaults.bin entries=%d\n", VP);
    printf("[INDEXED] overrides count=1 idx=%u rgb=0x%06X\n",
           CUSTOM_IDX, CUSTOM_RGB);
    printf("[INDEXED] scan max_index=%u distinct=%d\n", max_index, distinct);

    /* 6. Capability proof on another instance of the SAME surface type. The
     *    baseline scene above is already dumped, so nothing below can change
     *    its committed SHA-256. No second VRAM/palette/surface implementation:
     *    every write goes through the shipped gfx_vga_* API and one accessor. */
    {
        gfx_surface_t cap = {0};
        gfx_surface_t plain = {0};       /* vga_mode=false: no VRAM tail active */
        static const uint8_t cap_cmap[8] = {5, 3, 6, 1, 7, 2, 0, 4};
        static const uint8_t cap_src[8] = {0, 1, 2, 3, 4, 5, 6, 7};
        uint8_t col[8];
        uint8_t pre[VN];
        uint8_t post[VN];
        uint16_t got[8];
        uint8_t *mut;
        bool full = false;
        int x = -1;
        int y = -1;
        int w = -1;
        int h = -1;

        REQ(gfx_vga_init(&cap), "capability canvas init");
        gfx_vga_fill(&cap, 0, 0, VW, VH, 0);
        gfx_vga_dirty_clear(&cap);

        /* Column: colormap translates source bytes; dirty is one 1x8 rect. */
        gfx_vga_column(&cap, 10, 20, 8, cap_cmap, cap_src, 1);
        for (unsigned i = 0; i < 8; i++) {
            col[i] = gfx_vga_vram(&cap)[(20u + i) * VW + 10u];
            REQ(col[i] == cap_cmap[i], "column byte");
        }
        REQ(write_dump(dir, "column.bin", col, sizeof(col)), "write column.bin");
        REQ(gfx_vga_dirty_rect(&cap, &x, &y, &w, &h, &full), "column dirty rect");
        printf("[INDEXED] cap column x=%d y=%d w=%d h=%d full=%d\n",
               x, y, w, h, full ? 1 : 0);

        /* Dirty union: clipped, then whole-frame. */
        gfx_vga_dirty_clear(&cap);
        gfx_vga_dirty(&cap, 5, 5, 4, 4);
        gfx_vga_dirty(&cap, 7, 3, 4, 4);
        REQ(gfx_vga_dirty_rect(&cap, &x, &y, &w, &h, &full), "union dirty rect");
        printf("[INDEXED] cap union x=%d y=%d w=%d h=%d full=%d\n",
               x, y, w, h, full ? 1 : 0);
        gfx_vga_dirty_clear(&cap);
        gfx_vga_dirty(&cap, 0, 0, 0, 0);
        REQ(gfx_vga_dirty_rect(&cap, &x, &y, &w, &h, &full), "full dirty rect");
        printf("[INDEXED] cap full=%d x=%d y=%d w=%d h=%d\n",
               full ? 1 : 0, x, y, w, h);

        /* Palette-only edit: VRAM is byte-identical before/after, but ONE
         * full dirty frame is latched (no eager 64K-pixel expansion). */
        gfx_vga_dirty_clear(&cap);
        memcpy(pre, gfx_vga_vram(&cap), VN);
        gfx_vga_palette_set(&cap, 9, 0x00ABCDEFu);
        memcpy(post, gfx_vga_vram(&cap), VN);
        REQ(write_dump(dir, "pal_before.bin", pre, sizeof(pre)), "write pre");
        REQ(write_dump(dir, "pal_after.bin", post, sizeof(post)), "write post");
        REQ(memcmp(pre, post, VN) == 0, "palette edit left VRAM unchanged");
        REQ(gfx_vga_dirty_rect(&cap, &x, &y, &w, &h, &full), "palette dirty rect");
        printf("[INDEXED] cap palette_full=%d x=%d y=%d w=%d h=%d\n",
               full ? 1 : 0, x, y, w, h);

        /* Blessed mutable accessor: NULL off indexed mode, writes VRAM and is
         * followed by an explicit dirty declaration. */
        REQ(gfx_vga_vram_mut(&plain) == NULL, "no mutable VRAM off indexed mode");
        REQ(gfx_vga_vram_mut(NULL) == NULL, "no mutable VRAM on NULL");
        mut = gfx_vga_vram_mut(&cap);
        REQ(mut != NULL && mut == gfx_vga_vram(&cap), "mutable VRAM accessor");
        mut[1234] = 42;
        gfx_vga_dirty(&cap, 1234, 0, 1, 1);
        REQ(gfx_vga_vram(&cap)[1234] == 42, "mutable write visible");
        printf("[INDEXED] cap vram_mut=1 null_nonvga=1\n");

        /* The one row expander, byte-for-byte against gfx_rgb_to_565(). Seed a
         * CONTIGUOUS row through the blessed accessor (the column proof above
         * wrote a vertical span), then expand exactly that row. */
        for (unsigned i = 0; i < 8; i++) {
            mut[30u * VW + 40u + i] = cap_cmap[i];
        }
        gfx_vga_dirty(&cap, 40, 30, 8, 1);
        gfx_vga_expand_row(got, gfx_vga_vram(&cap) + 30u * VW + 40u,
                           gfx_vga_palette(&cap), 8);
        for (unsigned i = 0; i < 8; i++) {
            REQ(got[i] == gfx_rgb_to_565(
                    gfx_vga_palette(&cap)[gfx_vga_vram(&cap)[30u * VW + 40u + i]]),
                "expand row byte");
        }
        REQ(write_dump(dir, "expand.bin", got, sizeof(got)), "write expand.bin");
        printf("[INDEXED] cap dump column.bin bytes=%d\n", (int)sizeof(col));
        printf("[INDEXED] cap dump expand.bin bytes=%d\n", (int)sizeof(got));
        printf("[INDEXED] cap dump pal_before.bin bytes=%d\n", (int)sizeof(pre));
        printf("[INDEXED] cap dump pal_after.bin bytes=%d\n", (int)sizeof(post));
        gfx_vga_close(&cap);
    }

    printf("[INDEXED] done\n");

    gfx_vga_close(&vga);
    return 0;
}
