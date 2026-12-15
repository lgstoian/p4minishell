/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file gfx_commands.c
 * @brief `gfx` pixel-canvas verbs for P4MiniShell batch games.
 *
 * Owns one RGB565 canvas (see components/gfx): `gfx init` allocates the
 * PSRAM buffer and shows an lv_canvas in the transcript region,
 * raster verbs mutate the buffer, `gfx show` pushes it to the display,
 * `gfx close` tears down. Ops never auto-show, so animations flicker-free
 * compose several ops per `gfx show`. Sprite slots (`gfx load/blit`,
 * 8 x 64x64 RGB565) hold BMP-ingested art for stamping. `gfx save`
 * writes the canvas as a 24-bit BMP. The canvas is exclusive with TUI
 * mode (`draw close` first) and refused in background jobs (shared
 * display surface, same rule as modal/key-wait/appmode verbs).
 */

#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>

#include "shell.h"
#include "batch.h"
#include "command.h"
#include "gfx.h"
#include "imgdec.h"
#include "tui.h"
#include "storage.h"
#include "windows.h"
#include "ansi.h"
#include "ansi_palette.h"
#include "p4minishell_config.h"
#include "board_config.h"   /* BOARD_CFG_LCD_WIDTH/HEIGHT for gfx vga scale */
#include "esp_heap_caps.h"
#include "p4heap.h"
#include "esp_timer.h"
#include "esp_lvgl_port.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_cache.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "lvgl.h"

static gfx_surface_t s_gfx = {0};
static lv_obj_t *s_gfx_canvas = NULL;
/* Last presented canvas pixels. `gfx show` is the present point: an app that
 * clears and redraws the whole canvas every frame still only changes the
 * moving sprite's pixels, so diffing against this shadow turns the present
 * from a full scaled-canvas repaint (the 15 fps, tearing BOUNCE) into a small
 * rectangle invalidation. PSRAM, one sample size, freed on teardown. */
static uint16_t *s_gfx_shadow = NULL;
static size_t s_gfx_shadow_bytes = 0;

/* ------------------------------------------------------------------------
 * Tear-free partial presents (v1.4.4 blocker).
 *
 * The DSI panel scans a single framebuffer while LVGL's flush copies the
 * dirty rectangle into it. A fast direction change (the ball hitting a wall)
 * can be caught mid-scan and show a one-frame tear. Instead of writing during
 * the scan, stage the changed canvas rows (already scaled to screen pixels by
 * the integer canvas scale) in a small internal-RAM back buffer and copy them
 * into the framebuffer from the DPI bridge's on_vsync hook, i.e. during
 * blanking. The hook runs from the bridge ISR, so it is IRAM_ATTR and every
 * object it reads/writes is forced into internal DRAM. The render cost is
 * still proportional to the sprite: width * changed_rows * 2 bytes, capped.
 * ------------------------------------------------------------------------ */
/** Prefix of lvgl_port_display_ctx_t, mirrored the way serial_commands.c
 *  reaches the panel handle without depending on the port's private header. */
typedef struct {
    int disp_type;
    void *io_handle;
    esp_lcd_panel_handle_t panel_handle;
} gfx_port_disp_prefix_t;

/** Upper bound on the internal-RAM staging buffer. A full-canvas change (the
 *  first present, or a `gfx image`) falls back to LVGL's normal invalidation. */
#define GFX_PRESENT_STAGE_MAX_BYTES (96u * 1024u)

static portMUX_TYPE s_gfx_present_mux = portMUX_INITIALIZER_UNLOCKED;
DRAM_ATTR static uint8_t *s_present_fb;          /**< scanned DSI framebuffer */
DRAM_ATTR static uint32_t s_present_fb_stride;   /**< bytes per screen row */
DRAM_ATTR static int s_present_fb_w;
DRAM_ATTR static int s_present_fb_h;
DRAM_ATTR static uint8_t *s_present_stage;       /**< internal-RAM back buffer */
DRAM_ATTR static size_t s_present_stage_cap;
DRAM_ATTR static volatile bool s_present_pending;
DRAM_ATTR static volatile bool s_present_in_isr;
DRAM_ATTR static uint32_t s_present_sx;
DRAM_ATTR static uint32_t s_present_sy;
DRAM_ATTR static uint32_t s_present_cols;
DRAM_ATTR static uint32_t s_present_rows;
DRAM_ATTR static uint32_t s_present_row_bytes;

/* VGA direct-expand descriptor. The staging buffer is deliberately NOT
 * involved: the vsync owner reads palette indices from the one VRAM and writes
 * scaled RGB565 pixels straight into the scanned framebuffer. All fields are
 * snapshotted in task context under the same present lock. */
DRAM_ATTR static volatile bool s_present_vga;
DRAM_ATTR static const uint8_t *s_present_vga_vram;
DRAM_ATTR static const uint32_t *s_present_vga_pal;
DRAM_ATTR static uint32_t s_present_vga_cx;
DRAM_ATTR static uint32_t s_present_vga_cy;
DRAM_ATTR static uint32_t s_present_vga_cw;
DRAM_ATTR static uint32_t s_present_vga_ch;
DRAM_ATTR static uint32_t s_present_vga_canvas_w;
DRAM_ATTR static uint32_t s_present_vga_n;
DRAM_ATTR static int32_t s_present_vga_ux;
DRAM_ATTR static int32_t s_present_vga_uy;

/** Fullscreen state saved on `gfx init`, restored on `gfx close` (F25-C). */
static bool s_gfx_fullscreen_saved;

/* Frame pacing for the active canvas app: `gfx show` is the app's present
 * point, so the interval between consecutive shows is the app-driven frame
 * time. Exposed through `gfx stats` and parsed by tools/p4test/perf.py. */
static gfx_frame_stats_t s_gfx_stats;
#define GFX_DEFAULT_TARGET_FPS 30u

#define GFX_STATS_FIELDS 160

/* Palette edits change colours without changing any index: the surface's
 * vga_dirty_full flag carries that to the next present (no shadow diff, no
 * eager 64K-pixel re-expansion). The legacy latch stays for `gfx show` callers
 * that explicitly request a full frame. */
static volatile bool s_gfx_vga_force_full;

/* The ONE panel vsync owner also serves bounded game ticks. At most two
 * (callback, context) pairs may be registered; the table lives here, next to
 * p4_gfx_panel_vsync_hook(), so there is never a second ISR hook. */
#define GFX_VSYNC_SUBS 2
typedef struct {
    void (*cb)(void *);
    void *ctx;
} gfx_vsync_sub_t;
DRAM_ATTR static gfx_vsync_sub_t s_gfx_vsync_subs[GFX_VSYNC_SUBS];

/* When on (the default) a VGA present expands the dirty VRAM rows through the
 * palette straight into the scanned framebuffer at vsync. `gfx vga vsync off`
 * restores the LVGL invalidation fallback for diagnosis. */
static volatile bool s_gfx_vga_vsync_direct = true;

/* Sprite bank: PSRAM RGB565 slots for `gfx load/blit` (SNES-class 16-bit
 * assets, at most GFX_SPR_SLOTS x GFX_SPR_MAX x GFX_SPR_MAX). Zero-init:
 * a slot is live exactly when px != NULL. */
static gfx_surface_t s_gfx_spr[GFX_SPR_SLOTS];

/* Additive toolkit state: named tilemaps, one bounded particle emitter and
 * layer descriptors over borrowed sprite slots. The descriptor tables are
 * bulk data too: allocate them lazily from PSRAM (never internal DRAM, which
 * the DMA consumers need) and tag them so `os mem`/the report can show the
 * subsystem peak. NULL means out of memory; the verbs report an error and
 * degrade instead of dereferencing it. */
static gfx_tilemap_t *s_gfx_tilemaps_store;
static gfx_layer_t *s_gfx_layers_store;

static bool gfx_toolkit_ensure(void)
{
    if (s_gfx_tilemaps_store == NULL) {
        s_gfx_tilemaps_store = p4heap_calloc_tagged(
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, "gfx",
            GFX_TILEMAP_SLOTS, sizeof(*s_gfx_tilemaps_store));
    }
    if (s_gfx_layers_store == NULL) {
        s_gfx_layers_store = p4heap_calloc_tagged(
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, "gfx",
            GFX_LAYER_SLOTS, sizeof(*s_gfx_layers_store));
    }
    return s_gfx_tilemaps_store != NULL && s_gfx_layers_store != NULL;
}

/* Keep the verb bodies readable: the names still denote slot arrays. */
#define s_gfx_tilemaps (s_gfx_tilemaps_store)
#define s_gfx_layers (s_gfx_layers_store)

/* The emitter holds the bounded particle state. It is bulk data, so it is
 * allocated lazily from PSRAM; a failed allocation leaves the particle verbs
 * reporting an error. */
static gfx_emitter_t *s_gfx_particles;

static gfx_emitter_t *particles_ensure(void)
{
    if (s_gfx_particles == NULL) {
        s_gfx_particles = p4heap_calloc_tagged(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                               "gfx", 1, sizeof(*s_gfx_particles));
    }
    return s_gfx_particles;
}

static uint32_t s_gfx_particle_seed;
#define GFX_PARTICLE_GRAVITY 16  /**< 8.8 fixed point per step. */

/** Map a color arg to RGB565: 0..15 = CGA table, 16 = black (canvas has no
 * "default"), larger = 24-bit RGB hex. */
static uint16_t gfx_color_arg(const char *s, uint16_t fallback)
{
    unsigned long v;
    char *end = NULL;
    uint32_t rgb;

    if (s == NULL || *s == '\0') return fallback;
    v = strtoul(s, &end, 0);
    if (end == s) return fallback;
    if (v <= 16) {
        rgb = (v == 16) ? 0x000000 : tui_dos_color_rgb((uint8_t)v);
    } else {
        rgb = (v > 0xFFFFFF) ? 0xFFFFFF : (uint32_t)v;
    }
    return gfx_rgb_to_565(rgb);
}

/** Same syntax as gfx_color_arg() but returns the 24-bit RGB word before
 *  quantization. The multi-stop gradient interpolates in this wider space. */
static uint32_t gfx_color_arg_rgb(const char *s, uint32_t fallback)
{
    unsigned long v;
    char *end = NULL;
    uint32_t rgb;

    if (s == NULL || *s == '\0') return fallback;
    v = strtoul(s, &end, 0);
    if (end == s) return fallback;
    if (v <= 16) {
        rgb = (v == 16) ? 0x000000 : tui_dos_color_rgb((uint8_t)v);
    } else {
        rgb = (v > 0xFFFFFF) ? 0xFFFFFF : (uint32_t)v;
    }
    return rgb;
}

/** Free every sprite slot (called by `gfx close`; sessions never leak). */
static void gfx_sprites_free_all(void)
{
    int i;

    for (i = 0; i < GFX_SPR_SLOTS; i++) {
        gfx_surface_free(&s_gfx_spr[i]);
    }
}

/** Free tilemap cell grids and drop layer bindings; sprite slots are freed
 *  separately. Called on every teardown path, so a session never leaks PSRAM. */
static void gfx_toolkit_state_free(void)
{
    int i;

    if (s_gfx_tilemaps_store != NULL) {
        for (i = 0; i < GFX_TILEMAP_SLOTS; i++) {
            gfx_tilemap_free(&s_gfx_tilemaps[i]);
        }
    }
    if (s_gfx_layers_store != NULL) {
        for (i = 0; i < GFX_LAYER_SLOTS; i++) {
            memset(&s_gfx_layers[i], 0, sizeof(s_gfx_layers[i]));
        }
    }
    if (s_gfx_particles != NULL) {
        gfx_emitter_reset(s_gfx_particles, 0);
    }
    /* The descriptor tables and the emitter are bulk PSRAM state owned by
     * the toolkit; free them with their contents so `gfx close` leaves no
     * allocation behind (a later `gfx` session re-creates them lazily). */
    if (s_gfx_tilemaps_store != NULL) {
        p4heap_free(s_gfx_tilemaps_store);
        s_gfx_tilemaps_store = NULL;
    }
    if (s_gfx_layers_store != NULL) {
        p4heap_free(s_gfx_layers_store);
        s_gfx_layers_store = NULL;
    }
    if (s_gfx_particles != NULL) {
        p4heap_free(s_gfx_particles);
        s_gfx_particles = NULL;
    }
}

static bool gfx_require_open(void)
{
    if (s_gfx.px == NULL || s_gfx_canvas == NULL) {
        shell_transcript_appendf_ansi(SH_ERR "gfx: no canvas (gfx init <w> <h> first)\n" SH_RST);
        batch_set_errorlevel(1);
        return false;
    }
    return true;
}

static bool gfx_require_foreground(void)
{
    if (batch_bg_is_background()) {
        shell_transcript_appendf_ansi(SH_ERR "gfx: not available in background jobs (shared display)\n" SH_RST);
        batch_set_errorlevel(1);
        return false;
    }
    return true;
}

/** Shared canvas accessors for the `plot` coordinate-layer verbs
 * (plot_commands.c). Thin wrappers over this file's static canvas state;
 * the `gfx` verbs keep owning allocation, display glue, and sprites. */
uint16_t gfx_canvas_parse_color(const char *s, uint16_t fallback)
{
    return gfx_color_arg(s, fallback);
}

bool gfx_canvas_is_open(void)
{
    return s_gfx.px != NULL && s_gfx_canvas != NULL;
}

gfx_surface_t *gfx_canvas_surface(void)
{
    return gfx_canvas_is_open() ? &s_gfx : NULL;
}

/** Tear down the canvas and sprites and unhide the transcript. Idempotent. */
/** Drop the presented-frame shadow (canvas closed / reinitialised). */
static void gfx_shadow_free(void)
{
    if (s_gfx_shadow != NULL) {
        p4heap_free(s_gfx_shadow);
        s_gfx_shadow = NULL;
    }
    s_gfx_shadow_bytes = 0;
}

/** Wait for an in-flight ISR blit before touching the staged buffer pointer
 *  from task context (alloc/free happens only here, never from the hook). */
static void gfx_present_wait_idle(void)
{
    while (s_present_in_isr) {
        /* A staged dirty rectangle is tiny; the ISR copy finishes promptly. */
    }
}

/** Drop all present state. Called on `gfx close` / reinit. */
static void gfx_present_detach(void)
{
    portENTER_CRITICAL(&s_gfx_present_mux);
    s_present_pending = false;
    /* Subscribers belong to the canvas session: never leave a stale game
     * callback in the one panel hook after close/reinit. */
    for (int i = 0; i < GFX_VSYNC_SUBS; i++) {
        s_gfx_vsync_subs[i].cb = NULL;
        s_gfx_vsync_subs[i].ctx = NULL;
    }
    portEXIT_CRITICAL(&s_gfx_present_mux);
    gfx_present_wait_idle();
    s_present_fb = NULL;
    s_present_fb_stride = 0;
    s_present_fb_w = 0;
    s_present_fb_h = 0;
    if (s_present_stage != NULL) {
        heap_caps_free(s_present_stage);
        s_present_stage = NULL;
    }
    s_present_stage_cap = 0;
}

/** Locate the scanned framebuffer. Called under the LVGL lock on `gfx init`;
 *  a failure simply leaves partial presents on LVGL's normal flush path. */
static bool gfx_present_attach(void)
{
    lv_display_t *disp = lv_display_get_default();
    gfx_port_disp_prefix_t *ctx;
    void *fb = NULL;
    uint32_t w;
    uint32_t h;

    if (disp == NULL) {
        return false;
    }
    ctx = (gfx_port_disp_prefix_t *)lv_display_get_driver_data(disp);
    if (ctx == NULL || ctx->panel_handle == NULL) {
        return false;
    }
    if (esp_lcd_dpi_panel_get_frame_buffer(ctx->panel_handle, 1, &fb) != ESP_OK ||
        fb == NULL) {
        return false;
    }
    w = lv_display_get_horizontal_resolution(disp);
    h = lv_display_get_vertical_resolution(disp);
    if (w == 0 || h == 0) {
        return false;
    }
    /* The direct VSYNC staging path writes the LOGICAL dirty rectangle
     * straight into the NATIVE DSI framebuffer with a stride of
     * w*2. That is only true for an unrotated display: under rotation
     * 90/180/270 the logical resolution/coordinates are swapped relative to
     * the scanned framebuffer, so the staged rows smeared garbage streaks
     * across the panel and left trails (the bounce ghosting seen on the
     * portrait COM3 and landscape COM6 boards after ROTATE=90). Leave
     * rotated displays on LVGL's own rotated flush path; the invalidation
     * fallback in `gfx show` handles the dirty rectangle correctly. */
    if (lv_display_get_rotation(disp) != LV_DISPLAY_ROTATION_0) {
        return false;
    }
    s_present_fb = (uint8_t *)fb;
    s_present_fb_stride = w * 2u;  /* RGB565 on both reference boards */
    s_present_fb_w = (int)w;
    s_present_fb_h = (int)h;
    return true;
}

/** Stage one dirty canvas rectangle, expanded to screen pixels by the integer
 *  scale. @return false when staging is not possible (then the caller uses the
 *  existing LVGL invalidation path). Task context only. */
static bool gfx_present_stage(int32_t scale, const lv_area_t *obj,
                              int x0, int y0, int x1, int y1)
{
    int n = (int)(scale / 256u);
    int ux0 = obj->x1 + x0 * n;   /* unclipped scaled rect on screen */
    int uy0 = obj->y1 + y0 * n;
    int ux1 = obj->x1 + (x1 + 1) * n;
    int uy1 = obj->y1 + (y1 + 1) * n;
    int sx = ux0;
    int sy = uy0;
    int ex = ux1;
    int ey = uy1;
    uint32_t cols;
    uint32_t rows;
    uint32_t row_bytes;
    uint32_t need;
    uint8_t *stage;

    if (n < 1 || s_present_fb == NULL) {
        return false;
    }
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    if (ex > s_present_fb_w) ex = s_present_fb_w;
    if (ey > s_present_fb_h) ey = s_present_fb_h;
    if (sx >= ex || sy >= ey) {
        return false;
    }
    cols = (uint32_t)(ex - sx);
    rows = (uint32_t)(ey - sy);
    row_bytes = cols * 2u;
    need = row_bytes * rows;
    if (need == 0 || need > GFX_PRESENT_STAGE_MAX_BYTES) {
        return false;
    }

    gfx_present_wait_idle();
    if (s_present_stage_cap < need) {
        stage = (uint8_t *)heap_caps_malloc(need, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (stage == NULL) {
            return false;
        }
        if (s_present_stage != NULL) {
            heap_caps_free(s_present_stage);
        }
        s_present_stage = stage;
        s_present_stage_cap = need;
    }

    for (uint32_t r = 0; r < rows; r++) {
        int screen_y = sy + (int)r;
        int canvas_y = y0 + (screen_y - uy0) / n;
        const uint16_t *src = s_gfx.px + (size_t)canvas_y * (size_t)s_gfx.w;
        uint8_t *dst = s_present_stage + (size_t)r * row_bytes;

        if (canvas_y < 0 || canvas_y >= s_gfx.h) {
            return false;
        }
        for (uint32_t c = 0; c < cols; c++) {
            int screen_x = sx + (int)c;
            int canvas_x = x0 + (screen_x - ux0) / n;
            uint16_t px;

            if (canvas_x < 0 || canvas_x >= s_gfx.w) {
                return false;
            }
            px = src[canvas_x];
            dst[c * 2u] = (uint8_t)(px & 0xFFu);
            dst[c * 2u + 1u] = (uint8_t)(px >> 8);
        }
    }

    portENTER_CRITICAL(&s_gfx_present_mux);
    s_present_sx = (uint32_t)sx;
    s_present_sy = (uint32_t)sy;
    s_present_cols = cols;
    s_present_rows = rows;
    s_present_row_bytes = row_bytes;
    s_present_vga = false;
    s_present_pending = true;
    portEXIT_CRITICAL(&s_gfx_present_mux);
    return true;
}

/** Stage a VGA present by DESCRIBING the dirty source, not copying pixels.
 *  No RGB565 stage buffer is allocated or touched: the vsync owner expands
 *  VRAM+palette directly into the framebuffer. @return false when the dirty
 *  rect is empty or there is no scannable framebuffer (caller falls back to
 *  the LVGL invalidation path). Task context only. */
static bool gfx_present_stage_vga(int32_t scale, const lv_area_t *obj,
                                  int x0, int y0, int x1, int y1)
{
    int n = (int)(scale / 256u);
    int ux0 = obj->x1 + x0 * n;   /* unclipped scaled rect on screen */
    int uy0 = obj->y1 + y0 * n;
    int ux1 = obj->x1 + (x1 + 1) * n;
    int uy1 = obj->y1 + (y1 + 1) * n;
    int sx = ux0;
    int sy = uy0;
    int ex = ux1;
    int ey = uy1;

    if (n < 1 || s_present_fb == NULL || s_gfx.vga_vram == NULL ||
        s_gfx.vga_palette == NULL) {
        return false;
    }
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    if (ex > s_present_fb_w) ex = s_present_fb_w;
    if (ey > s_present_fb_h) ey = s_present_fb_h;
    if (sx >= ex || sy >= ey) return false;

    gfx_present_wait_idle();
    portENTER_CRITICAL(&s_gfx_present_mux);
    s_present_sx = (uint32_t)sx;
    s_present_sy = (uint32_t)sy;
    s_present_cols = (uint32_t)(ex - sx);
    s_present_rows = (uint32_t)(ey - sy);
    s_present_vga = true;
    s_present_vga_vram = s_gfx.vga_vram + (size_t)y0 * (size_t)s_gfx.w + x0;
    s_present_vga_pal = s_gfx.vga_palette;
    s_present_vga_cx = (uint32_t)x0;
    s_present_vga_cy = (uint32_t)y0;
    s_present_vga_cw = (uint32_t)(x1 - x0 + 1);
    s_present_vga_ch = (uint32_t)(y1 - y0 + 1);
    s_present_vga_canvas_w = (uint32_t)s_gfx.w;
    s_present_vga_n = (uint32_t)n;
    s_present_vga_ux = (int32_t)ux0;
    s_present_vga_uy = (int32_t)uy0;
    s_present_pending = true;
    portEXIT_CRITICAL(&s_gfx_present_mux);
    return true;
}

/** Expand the snapshotted VRAM rectangle straight into the scanned panel.
 *  Runs from the ONE vsync owner; every object it reads is in internal DRAM
 *  and both the index lookup and the 565 conversion are IRAM-safe. */
static IRAM_ATTR void gfx_vga_expand_to_fb(void)
{
    uint8_t *fb = s_present_fb;
    uint32_t stride = s_present_fb_stride;
    int sx = (int)s_present_sx;
    int sy = (int)s_present_sy;
    int ex = sx + (int)s_present_cols;
    int ey = sy + (int)s_present_rows;
    const uint8_t *vram = s_present_vga_vram;
    const uint32_t *pal = s_present_vga_pal;
    int cw = (int)s_present_vga_cw;
    int ch = (int)s_present_vga_ch;
    int cstride = (int)s_present_vga_canvas_w;
    int n = (int)s_present_vga_n;
    int ux = (int)s_present_vga_ux;
    int uy = (int)s_present_vga_uy;

    if (fb == NULL || vram == NULL || pal == NULL || n < 1) return;
    for (int cy = 0; cy < ch; cy++) {
        int ys = uy + cy * n;
        int ye = ys + n;
        const uint8_t *irow;

        if (ye <= sy || ys >= ey) continue;
        irow = vram + (size_t)cy * (size_t)cstride;
        for (int cx = 0; cx < cw; cx++) {
            uint16_t c565 = gfx_rgb_to_565(pal[irow[cx]]);
            int xs = ux + cx * n;
            int xe = xs + n;
            int x;
            int y;

            if (xs < sx) xs = sx;
            if (xe > ex) xe = ex;
            if (xs >= xe) continue;
            for (y = (ys < sy) ? sy : ys; y < ye && y < ey; y++) {
                uint8_t *dst = fb + (size_t)y * stride;

                for (x = xs; x < xe; x++) {
                    dst[(size_t)x * 2u] = (uint8_t)(c565 & 0xFFu);
                    dst[(size_t)x * 2u + 1u] = (uint8_t)(c565 >> 8);
                }
            }
        }
    }
    /* The framebuffer lives in PSRAM: push the written rows to the DPI DMA. */
    esp_cache_msync(fb + (size_t)sy * stride, (size_t)(ey - sy) * stride,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

/** Register a game tick on the ONE panel vsync owner. Bounded to two pairs. */
bool gfx_present_vsync_subscribe(void (*cb)(void *), void *ctx)
{
    bool ok = false;

    if (cb == NULL) return false;
    portENTER_CRITICAL(&s_gfx_present_mux);
    for (int i = 0; i < GFX_VSYNC_SUBS; i++) {
        if (s_gfx_vsync_subs[i].cb == cb && s_gfx_vsync_subs[i].ctx == ctx) {
            ok = true; /* idempotent re-subscribe */
            break;
        }
    }
    if (!ok) {
        for (int i = 0; i < GFX_VSYNC_SUBS; i++) {
            if (s_gfx_vsync_subs[i].cb == NULL) {
                s_gfx_vsync_subs[i].cb = cb;
                s_gfx_vsync_subs[i].ctx = ctx;
                ok = true;
                break;
            }
        }
    }
    portEXIT_CRITICAL(&s_gfx_present_mux);
    return ok;
}

void gfx_present_vsync_unsubscribe(void (*cb)(void *), void *ctx)
{
    if (cb == NULL) return;
    portENTER_CRITICAL(&s_gfx_present_mux);
    for (int i = 0; i < GFX_VSYNC_SUBS; i++) {
        if (s_gfx_vsync_subs[i].cb == cb && s_gfx_vsync_subs[i].ctx == ctx) {
            s_gfx_vsync_subs[i].cb = NULL;
            s_gfx_vsync_subs[i].ctx = NULL;
            break;
        }
    }
    portEXIT_CRITICAL(&s_gfx_present_mux);
}

/** Strong override of the weak hook declared by the vendored LVGL port.
 *  Runs from the MIPI-DSI bridge ISR at VSYNC (vertical blanking). */
IRAM_ATTR void p4_gfx_panel_vsync_hook(void)
{
    uint8_t *fb;
    uint8_t *stage;
    uint32_t sx;
    uint32_t sy;
    uint32_t rows;
    uint32_t row_bytes;
    uint32_t stride;
    bool pending;
    bool vga;
    /* Snapshot the bounded subscriber table inside the critical section so a
     * task cannot mutate it while the ISR walks it. */
    gfx_vsync_sub_t subs[GFX_VSYNC_SUBS];
    int nsub = 0;

    portENTER_CRITICAL_ISR(&s_gfx_present_mux);
    pending = s_present_pending;
    if (pending) {
        s_present_pending = false;
        s_present_in_isr = true;
    }
    fb = s_present_fb;
    stage = s_present_stage;
    sx = s_present_sx;
    sy = s_present_sy;
    rows = s_present_rows;
    row_bytes = s_present_row_bytes;
    stride = s_present_fb_stride;
    vga = s_present_vga;
    for (int i = 0; i < GFX_VSYNC_SUBS; i++) {
        if (s_gfx_vsync_subs[i].cb != NULL) {
            subs[nsub++] = s_gfx_vsync_subs[i];
        }
    }
    portEXIT_CRITICAL_ISR(&s_gfx_present_mux);

    if (pending) {
        if (vga) {
            /* ONE indexed canvas: expand VRAM+palette straight into the panel
             * framebuffer for just the dirty rows. No RGB565 stage, no full
             * LVGL invalidation, so a full frame is no longer a 64 ms repaint. */
            gfx_vga_expand_to_fb();
        } else if (fb != NULL && stage != NULL) {
            uint8_t *dst = fb + (size_t)sy * stride + (size_t)sx * 2u;

            for (uint32_t r = 0; r < rows; r++) {
                memcpy(dst, stage + (size_t)r * row_bytes, row_bytes);
                dst += stride;
            }
            /* The framebuffer lives in PSRAM: write back the dirty rows so the
             * DPI DMA fetches the pixels we just staged. esp_cache_msync is ISR
             * aware; CONFIG_LCD_DSI_ISR_CACHE_SAFE is off on both boards. */
            esp_cache_msync(fb + (size_t)sy * stride, (size_t)rows * stride,
                            ESP_CACHE_MSYNC_FLAG_DIR_C2M |
                            ESP_CACHE_MSYNC_FLAG_UNALIGNED);
        }
        portENTER_CRITICAL_ISR(&s_gfx_present_mux);
        s_present_in_isr = false;
        portEXIT_CRITICAL_ISR(&s_gfx_present_mux);
    }

    /* The game tick runs on every vsync, whether or not a frame was staged. */
    for (int i = 0; i < nsub; i++) {
        subs[i].cb(subs[i].ctx);
    }
}

/* Defined with the other canvas helpers below; declared here so gfx_teardown
 * (and the shared attach helper) can release VRAM exactly once. */
static void gfx_canvas_surface_free(void);

static void gfx_teardown(void)
{
    /* Stop the ISR hook from touching canvas/staging memory before teardown. */
    gfx_present_detach();
    if (lvgl_port_lock(0)) {
        windows_set_surface_layout_cb(NULL);
        if (s_gfx_canvas != NULL) {
            lv_obj_del(s_gfx_canvas);
            s_gfx_canvas = NULL;
        }
        /* Restore the fullscreen state the app inherited, so a global
         * `draw fullscreen on` survives a gfx session (F25-C). */
        windows_set_fullscreen(s_gfx_fullscreen_saved);
        windows_set_transcript_apply_defer(false);
        windows_exit_app_surface();
        lvgl_port_unlock();
    } else if (s_gfx_canvas != NULL) {
        /* Lock failed: drop the buffer now; the canvas object leaks one
         * LVGL node rather than risking a use-after-free. Loud, rare. */
        s_gfx_canvas = NULL;
        shell_transcript_appendf_ansi(SH_WARN "gfx: LVGL lock failed, display object leaked\n" SH_RST);
    }
    /* One owner for the shared canvas: gfx_vga_close() also releases VRAM
     * (and is a no-op on the tail of an ordinary RGB565 surface). */
    gfx_canvas_surface_free();
    s_gfx_vga_force_full = false;
    gfx_shadow_free();
    gfx_sprites_free_all();
    gfx_toolkit_state_free();
}

/**
 * Fit the canvas to the app viewport. Uniform "contain" scale (aspect
 * preserved, antialias off for crisp pixels), centered in the transcript
 * region. Registered as the window manager's app-surface layout callback so it
 * re-runs on keyboard/fullscreen changes. Must run under the LVGL port lock.
 */
static void gfx_relayout(void)
{
    window_rect_t vp;
    uint32_t scale_x;
    uint32_t scale_y;
    uint32_t scale;

    if (s_gfx_canvas == NULL || s_gfx.w <= 0 || s_gfx.h <= 0) {
        return;
    }
    vp = windows_get_app_viewport();
    if (vp.width <= 0 || vp.height <= 0) {
        return;
    }
    /* Scale is in 1/256 units; >256 upscales. Snap an upscale to a whole
     * multiple and anchor the pivot at the top-left, so one canvas pixel is
     * exactly `n` screen pixels at a known offset: the present's dirty box
     * then maps with integer maths (no transform-space guessing, no
     * fractional resampling). A downscale (canvas larger than the viewport)
     * keeps the fitted scale and the present falls back to a full
     * invalidation. */
    scale_x = (uint32_t)((int64_t)vp.width * 256 / s_gfx.w);
    scale_y = (uint32_t)((int64_t)vp.height * 256 / s_gfx.h);
    scale = (scale_x < scale_y) ? scale_x : scale_y;
    if (scale >= 256) {
        scale = (scale / 256) * 256;
    } else if (scale < 1) {
        scale = 1;
    }
    lv_image_set_pivot(s_gfx_canvas, 0, 0);
    lv_image_set_antialias(s_gfx_canvas, false);
    lv_image_set_scale(s_gfx_canvas, scale);
    /* Centre the SCALED box in the viewport (integer pixels). */
    lv_obj_set_pos(s_gfx_canvas,
                   (vp.width - (lv_coord_t)((int64_t)s_gfx.w * scale / 256)) / 2,
                   (vp.height - (lv_coord_t)((int64_t)s_gfx.h * scale / 256)) / 2);
    lv_obj_invalidate(s_gfx_canvas);
}

/** Release the shared canvas in either mode. gfx_vga_close() is NULL-safe and
 *  clears the indexed tail, so one call covers RGB565 and indexed surfaces
 *  and VRAM is never freed twice. */
static void gfx_canvas_surface_free(void)
{
    gfx_vga_close(&s_gfx);
}

/** Attach an already-allocated canvas to the display. Shared verbatim by
 *  `gfx init` and `gfx vga init`: the shadow, present hook, fullscreen session
 *  and layout callback are identical, so both present through the ONE path.
 *  On failure the surface is released and ERRORLEVEL set. */
static bool gfx_canvas_attach(void)
{
    lv_obj_t *parent;

    gfx_frame_stats_reset(&s_gfx_stats);
    gfx_frame_stats_set_target_fps(&s_gfx_stats, GFX_DEFAULT_TARGET_FPS);
    if (!lvgl_port_lock(0)) {
        gfx_canvas_surface_free();
        shell_transcript_appendf_ansi(SH_ERR "gfx init: could not acquire LVGL lock\n" SH_RST);
        batch_set_errorlevel(1);
        return false;
    }
    parent = windows_enter_app_surface();
    if (parent == NULL) {
        lvgl_port_unlock();
        gfx_canvas_surface_free();
        shell_transcript_appendf_ansi(SH_ERR "gfx init: no transcript surface\n" SH_RST);
        batch_set_errorlevel(1);
        return false;
    }
    gfx_shadow_free();
    s_gfx_shadow_bytes = (size_t)s_gfx.w * (size_t)s_gfx.h * sizeof(uint16_t);
    s_gfx_shadow = p4heap_alloc_psram(s_gfx_shadow_bytes);
    /* Best-effort: find the scanned DSI framebuffer for tear-free presents.
     * A non-DSI display (or a driver without the getter) keeps the old path. */
    gfx_present_detach();
    gfx_present_attach();
    s_gfx_canvas = lv_canvas_create(parent);
    lv_canvas_set_buffer(s_gfx_canvas, s_gfx.px, s_gfx.w, s_gfx.h,
                         LV_COLOR_FORMAT_RGB565);
    /* Give the canvas the whole panel: a gfx app is a full-screen surface,
     * so hide the header/input row for the session and restore the
     * inherited fullscreen state on close (F25-C). */
    s_gfx_fullscreen_saved = windows_is_fullscreen();
    windows_set_fullscreen(true);
    /* Fit the canvas to the live viewport; the callback re-runs on
     * keyboard/fullscreen changes. */
    windows_set_surface_layout_cb(gfx_relayout);
    gfx_relayout();
    /* A canvas animation may echo per frame; its transcript is hidden, so
     * defer the rebuild until the canvas closes (BOUNCE dropped from
     * 33 ms to 416 ms per frame without this). */
    windows_set_transcript_apply_defer(true);
    lvgl_port_unlock();
    return true;
}

/** Present the current pixels: content shadow diff, staged vsync copy or
 *  LVGL invalidation. `force_full` skips the small-rectangle fast path and
 *  invalidates the whole canvas (palette-only edits are invisible to the
 *  diff). The shadow is refreshed on every path. */
/* The ONE presenter. External linkage lets the single native-payload API table
 * call this same path; no second present implementation is introduced. */
bool gfx_present(bool force_full)
{
    bool staged = false;

    if (!lvgl_port_lock(0)) {
        shell_transcript_appendf_ansi(SH_ERR "gfx show: could not acquire LVGL lock\n" SH_RST);
        batch_set_errorlevel(1);
        return false;
    }
    if (s_gfx.vga_mode) {
        /* ONE present function, mode-specific source of "what changed": the
         * indexed surface carries its own clipped dirty union (palette edits
         * latch vga_dirty_full), so no 64K-pixel shadow scan is needed. */
        int x0 = 0;
        int y0 = 0;
        int w = 0;
        int h = 0;
        bool full = false;

        if (force_full) gfx_vga_dirty(&s_gfx, 0, 0, 0, 0);
        if (!gfx_vga_dirty_rect(&s_gfx, &x0, &y0, &w, &h, &full)) {
            staged = true; /* nothing changed this frame */
        } else {
            (void)full; /* full-frame edits are already folded into the rect */
            lv_area_t obj;
            int32_t sc = (int32_t)lv_image_get_scale(s_gfx_canvas);

            lv_obj_get_coords(s_gfx_canvas, &obj);
            if (s_gfx_vga_vsync_direct && sc >= 256 && (sc % 256) == 0) {
                staged = gfx_present_stage_vga(sc, &obj, x0, y0,
                                               x0 + w - 1, y0 + h - 1);
            }
            /* The descriptor snapshots the rect; a later write starts a new
             * dirty union and will be picked up by the next present. */
            gfx_vga_dirty_clear(&s_gfx);
            if (!staged) {
                /* No scannable framebuffer: refresh the one px buffer and
                 * take the ordinary LVGL invalidation path. */
                gfx_vga_refresh(&s_gfx);
                gfx_vga_dirty_clear(&s_gfx);
                lv_obj_invalidate(s_gfx_canvas);
            }
        }
    } else if (s_gfx_shadow != NULL && s_gfx_shadow_bytes ==
            (size_t)s_gfx.w * (size_t)s_gfx.h * sizeof(uint16_t)) {
        int x0 = s_gfx.w;
        int y0 = s_gfx.h;
        int x1 = -1;
        int y1 = -1;

        for (int y = 0; y < s_gfx.h; y++) {
            const uint16_t *row = s_gfx.px + (size_t)y * (size_t)s_gfx.w;
            const uint16_t *old = s_gfx_shadow + (size_t)y * (size_t)s_gfx.w;
            int first = -1;
            int last = -1;

            for (int x = 0; x < s_gfx.w; x++) {
                if (row[x] != old[x]) {
                    if (first < 0) first = x;
                    last = x;
                }
            }
            if (first >= 0) {
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
                if (first < x0) x0 = first;
                if (last > x1) x1 = last;
            }
        }
        memcpy(s_gfx_shadow, s_gfx.px, s_gfx_shadow_bytes);

        if (!force_full && x1 >= x0 && y1 >= y0) {
            lv_area_t obj;
            int32_t sc = (int32_t)lv_image_get_scale(s_gfx_canvas);

            lv_obj_get_coords(s_gfx_canvas, &obj);
            /* Whole-multiple upscale: canvas (x,y) is exactly
             * obj + n*(x,y). Anything else takes full invalidation. */
            if (sc >= 256 && (sc % 256) == 0) {
                /* Tear-free path: stage the changed rows and let the DPI
                 * vsync hook copy them into the scanned framebuffer during
                 * blanking. A too-large dirty rect falls back below. */
                staged = gfx_present_stage(sc, &obj, x0, y0, x1, y1);
            }
            if (!staged) {
                if (sc >= 256 && (sc % 256) == 0) {
                    int32_t n = sc / 256;
                    lv_area_t inv;

                    inv.x1 = obj.x1 + (lv_coord_t)(x0 * n) - 1;
                    inv.y1 = obj.y1 + (lv_coord_t)(y0 * n) - 1;
                    inv.x2 = obj.x1 + (lv_coord_t)((x1 + 1) * n) + 1;
                    inv.y2 = obj.y1 + (lv_coord_t)((y1 + 1) * n) + 1;
                    lv_obj_invalidate_area(s_gfx_canvas, &inv);
                } else {
                    lv_obj_invalidate(s_gfx_canvas);
                }
            }
        } else {
            lv_obj_invalidate(s_gfx_canvas);
        }
    } else {
        lv_obj_invalidate(s_gfx_canvas);
    }
    /* Wake the LVGL port task so the frame presents now. A staged present
     * needs no LVGL redraw - the vsync hook owns this frame. */
    if (!staged) {
        lvgl_port_task_wake(LVGL_PORT_EVENT_DISPLAY, NULL);
    }
    lvgl_port_unlock();
    /* Present point for frame pacing (`gfx stats`). */
    gfx_frame_stats_sample(&s_gfx_stats, (uint64_t)esp_timer_get_time());
    batch_set_errorlevel(0);
    return true;
}

void gfx_force_close(void)
{
    /* Drop the 3D engine first: it allocates its context in PSRAM and binds to
     * this canvas, so it must never survive a rotation/abort teardown (the next
     * `gfx3d init` would report "already open" with no live canvas). */
    gfx3d_force_close();
    if (s_gfx.px == NULL && s_gfx_canvas == NULL) {
        return;
    }
    gfx_teardown();
}

bool shell_command_gfx(int argc, char **argv)
{
    if (argc < 2) {
        shell_transcript_appendf_ansi(SH_ERR "gfx: missing subcommand\n" SH_RST);
            shell_transcript_appendf_ansi("Usage: gfx init|close|status|stats|clear|pixel|line|lineaa|rect|rectaa|circle|circleaa|hline|vline|triangle|ellipse|polygon|gradient|gradientstops|fill|text|show|image|load|blit|blitmany|composite|compositeq|dither|free|slots|tile|particles|layer|save|vga <args>\n");
            shell_transcript_appendf_ansi("       blitmany [/a:<cols>,<cw>,<ch>] takes idx x y triples (sprite sheet); composite blends a slot as a translucent layer\n");
            shell_transcript_appendf_ansi("       gradientstops blends up to 8 RGB stops; compositeq uses 0..1024 alpha [transparent]; dither prints DOS-index cells\n");
            shell_transcript_appendf_ansi("       /smooth on blitmany /s: or image uses the one bilinear sampler (same canvas, no second renderer)\n");
            shell_transcript_appendf_ansi("       tile create|set|draw|free|list; particles seed|emit|step|draw|clear; layer bind|dirty|present|visible\n");
            shell_transcript_appendf_ansi("       vga init|close|palette|pixel|fill|image|present|scale|stats|vsync: 320x200 indexed Mode 13h canvas in the ONE RGB565 surface\n");
            shell_transcript_appendf_ansi("       vga dirty [x y w h] marks a clipped rect; vga column x y h idx writes one index column; vga vsync on|off toggles direct panel expansion\n");
        batch_set_errorlevel(2);
        return false;
    }

    if (shell_text_equals_ignore_case(argv[1], "init")) {
        int w;
        int h;

        if (!gfx_require_foreground()) return false;
        if (s_gfx.px != NULL) {
            shell_transcript_appendf_ansi(SH_ERR "gfx: canvas already open (gfx close first)\n" SH_RST);
            batch_set_errorlevel(1);
            return false;
        }
        if (tui_is_active()) {
            shell_transcript_appendf_ansi(SH_ERR "gfx: TUI mode is active (draw close first)\n" SH_RST);
            batch_set_errorlevel(1);
            return false;
        }
        if (argc != 4) {
            shell_transcript_appendf_ansi(SH_ERR "gfx init: usage: gfx init <w 1..320> <h 1..240>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        w = atoi(argv[2]);
        h = atoi(argv[3]);
        if (!gfx_surface_alloc(&s_gfx, w, h)) {
            shell_transcript_appendf_ansi(SH_ERR "gfx init: bad size or out of memory (max %dx%d)\n" SH_RST,
                                          GFX_MAX_W, GFX_MAX_H);
            batch_set_errorlevel(1);
            return false;
        }
        gfx_surface_clear(&s_gfx, 0x0000);
        if (!gfx_canvas_attach()) return false;
        shell_transcript_appendf("gfx: canvas %dx%d (%u KB PSRAM)\n", w, h,
                                 (unsigned)(((uint32_t)w * (uint32_t)h * 2u) / 1024u));
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "close")) {
        if (s_gfx.px == NULL) {
            shell_transcript_appendf_ansi(SH_ERR "gfx: no canvas open\n" SH_RST);
            batch_set_errorlevel(1);
            return false;
        }
        gfx_teardown();
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "status")) {
        if (s_gfx.px == NULL) {
            shell_transcript_append_text("gfx: no canvas open\n");
        } else {
            int live = 0;

            for (int i = 0; i < GFX_SPR_SLOTS; i++) {
                if (s_gfx_spr[i].px != NULL) live++;
            }
            shell_transcript_appendf("gfx: canvas %dx%d (%u KB PSRAM), %d/%d sprite slots live\n",
                                     s_gfx.w, s_gfx.h,
                                     (unsigned)(((uint32_t)s_gfx.w * (uint32_t)s_gfx.h * 2u) / 1024u),
                                     live, GFX_SPR_SLOTS);
        }
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "show")) {
        if (!gfx_require_open()) return false;
        /* Present only what changed since the last show: the ball's old and
         * new pixels, not the whole scaled canvas. A full-canvas invalidation
         * here forced LVGL to re-render the ~690k-pixel scaled image every
         * frame (BOUNCE measured 64 ms/frame, 15 fps, and the long flush
         * tore). The diff is content-based, so a `clear` + redraw does not
         * dirty anything that did not actually change. A pending palette
         * change is the one case that must invalidate everything. */
        {
            bool force = s_gfx_vga_force_full;

            s_gfx_vga_force_full = false;
            return gfx_present(force);
        }
    }

    if (shell_text_equals_ignore_case(argv[1], "stats")) {
        /* gfx stats [reset|target <fps|off>] - frame pacing for the loop. */
        if (argc >= 3 && shell_text_equals_ignore_case(argv[2], "reset")) {
            gfx_frame_stats_reset(&s_gfx_stats);
            gfx_frame_stats_set_target_fps(&s_gfx_stats, GFX_DEFAULT_TARGET_FPS);
            shell_print_ok("gfx stats: reset");
            batch_set_errorlevel(0);
            return true;
        }
        if (argc >= 4 && shell_text_equals_ignore_case(argv[2], "target")) {
            uint32_t fps = (shell_text_equals_ignore_case(argv[3], "off") ||
                            shell_text_equals_ignore_case(argv[3], "0"))
                           ? 0u : (uint32_t)atoi(argv[3]);
            gfx_frame_stats_set_target_fps(&s_gfx_stats, fps);
            shell_transcript_appendf("gfx stats: target %u fps\n", (unsigned)fps);
            batch_set_errorlevel(0);
            return true;
        }
        {
            char fields[GFX_STATS_FIELDS];
            gfx_frame_stats_format(&s_gfx_stats, fields, sizeof(fields));
            shell_transcript_appendf("gfx stats: %s\n", fields);
        }
        batch_set_errorlevel(0);
        return true;
    }

    /*
     * gfx vga — 320x200 8bpp indexed canvas inside the ONE RGB565 surface.
     * State lives in s_gfx's vga_* tail; the present path is the same single
     * gfx_present(), but indexed mode sources "what changed" from the dirty
     * rect and expands VRAM+palette straight into the panel at vsync.
     */
    if (shell_text_equals_ignore_case(argv[1], "vga")) {
        char *end = NULL;
        int scale = 1;

        if (argc < 3) {
            shell_transcript_appendf_ansi(SH_ERR "gfx vga: usage: gfx vga init|close|palette|pixel|fill|image|present|scale|stats|vsync|dirty|column <args>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }

        if (shell_text_equals_ignore_case(argv[2], "init")) {
            /* gfx vga init: open the indexed canvas on the shared surface. */
            if (!gfx_require_foreground()) return false;
            if (argc != 3) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga init: usage: gfx vga init\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            if (s_gfx.px != NULL) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga init: canvas already open (gfx close first)\n" SH_RST);
                batch_set_errorlevel(1);
                return false;
            }
            if (tui_is_active()) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga init: TUI mode is active (draw close first)\n" SH_RST);
                batch_set_errorlevel(1);
                return false;
            }
            if (!gfx_vga_init(&s_gfx)) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga init: out of memory (320x200 RGB565 + 64 KB VRAM)\n" SH_RST);
                batch_set_errorlevel(1);
                return false;
            }
            s_gfx_vga_force_full = true;
            if (!gfx_canvas_attach()) return false;
            shell_transcript_appendf("gfx: vga canvas %dx%d (%u KB VRAM + %u KB RGB565, %u palette entries)\n",
                                     s_gfx.w, s_gfx.h,
                                     (unsigned)((uint32_t)s_gfx.w * (uint32_t)s_gfx.h / 1024u),
                                     (unsigned)(((uint32_t)s_gfx.w * (uint32_t)s_gfx.h * 2u) / 1024u),
                                     (unsigned)P4_CONFIG_VGA_PALETTE_ENTRIES);
            batch_set_errorlevel(0);
            return true;
        }

        if (shell_text_equals_ignore_case(argv[2], "close")) {
            if (argc != 3) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga close: usage: gfx vga close\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            if (s_gfx.px == NULL || !s_gfx.vga_mode) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga close: no indexed canvas open\n" SH_RST);
                batch_set_errorlevel(1);
                return false;
            }
            gfx_teardown();
            batch_set_errorlevel(0);
            return true;
        }

        if (shell_text_equals_ignore_case(argv[2], "scale")) {
            int k;

            if (argc != 3) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga scale: usage: gfx vga scale\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            k = gfx_vga_scale_for_board(BOARD_CFG_LCD_WIDTH, BOARD_CFG_LCD_HEIGHT,
                                        &scale);
            shell_transcript_appendf("gfx vga: panel=%dx%d canvas=%dx%d scale=%d\n",
                                     (int)BOARD_CFG_LCD_WIDTH,
                                     (int)BOARD_CFG_LCD_HEIGHT,
                                     (int)P4_CONFIG_VGA_W, (int)P4_CONFIG_VGA_H,
                                     k);
            batch_set_errorlevel(0);
            return true;
        }

        if (shell_text_equals_ignore_case(argv[2], "stats")) {
            if (!gfx_require_open()) return false;
            if (argc != 3) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga stats: usage: gfx vga stats\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            (void)gfx_vga_scale_for_board(BOARD_CFG_LCD_WIDTH,
                                          BOARD_CFG_LCD_HEIGHT, &scale);
            shell_transcript_appendf("gfx vga: mode=%s w=%d h=%d vram_bytes=%u palette=%u scale=%d\n",
                                     s_gfx.vga_mode ? "indexed" : "rgb565",
                                     s_gfx.w, s_gfx.h,
                                     (unsigned)((uint32_t)s_gfx.w * (uint32_t)s_gfx.h),
                                     (unsigned)P4_CONFIG_VGA_PALETTE_ENTRIES,
                                     scale);
            batch_set_errorlevel(0);
            return true;
        }

        if (shell_text_equals_ignore_case(argv[2], "vsync")) {
            if (argc != 4 || (!shell_text_equals_ignore_case(argv[3], "on") &&
                              !shell_text_equals_ignore_case(argv[3], "off"))) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga vsync: usage: gfx vga vsync on|off\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            s_gfx_vga_vsync_direct = shell_text_equals_ignore_case(argv[3], "on");
            shell_transcript_appendf("gfx vga: direct vsync present %s\n",
                                     s_gfx_vga_vsync_direct ? "on" : "off");
            batch_set_errorlevel(0);
            return true;
        }

        if (shell_text_equals_ignore_case(argv[2], "present")) {
            bool force;

            if (!gfx_require_open()) return false;
            if (argc != 3) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga present: usage: gfx vga present\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            force = s_gfx_vga_force_full;
            s_gfx_vga_force_full = false;
            return gfx_present(force);
        }

        /* The remaining verbs need an open indexed canvas. */
        if (!gfx_require_foreground()) return false;
        if (!gfx_require_open()) return false;
        if (!s_gfx.vga_mode) {
            shell_transcript_appendf_ansi(SH_ERR "gfx vga: no indexed canvas (gfx vga init first)\n" SH_RST);
            batch_set_errorlevel(1);
            return false;
        }

        if (shell_text_equals_ignore_case(argv[2], "palette")) {
            unsigned idx;
            uint32_t rgb;

            if (argc != 5) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga palette: usage: gfx vga palette <idx 0..255> <rrggbb>\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            idx = (unsigned)strtoul(argv[3], &end, 10);
            if (end == argv[3] || *end != '\0' ||
                idx >= P4_CONFIG_VGA_PALETTE_ENTRIES) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga palette: bad index '%s' (0..255)\n" SH_RST, argv[3]);
                batch_set_errorlevel(2);
                return false;
            }
            end = NULL;
            rgb = (uint32_t)strtoul(argv[4], &end, 16) & 0x00FFFFFFu;
            if (end == argv[4] || *end != '\0') {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga palette: bad color '%s' (rrggbb)\n" SH_RST, argv[4]);
                batch_set_errorlevel(2);
                return false;
            }
            /* gfx_vga_palette_set() marks ONE full dirty frame; the present
             * expands VRAM+palette directly, so no 64K-pixel refresh here. */
            gfx_vga_palette_set(&s_gfx, idx, rgb);
            shell_transcript_appendf("gfx vga: palette[%u]=%06X\n", idx, (unsigned)rgb);
            batch_set_errorlevel(0);
            return true;
        }

        if (shell_text_equals_ignore_case(argv[2], "pixel")) {
            unsigned idx;

            if (argc != 6) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga pixel: usage: gfx vga pixel <x> <y> <idx 0..255>\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            idx = (unsigned)strtoul(argv[5], &end, 0);
            if (end == argv[5] || *end != '\0' || idx >= P4_CONFIG_VGA_PALETTE_ENTRIES) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga pixel: bad index '%s' (0..255)\n" SH_RST, argv[5]);
                batch_set_errorlevel(2);
                return false;
            }
            gfx_vga_pixel(&s_gfx, atoi(argv[3]), atoi(argv[4]), (uint8_t)idx);
            batch_set_errorlevel(0);
            return true;
        }

        if (shell_text_equals_ignore_case(argv[2], "fill")) {
            unsigned idx;

            if (argc != 8) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga fill: usage: gfx vga fill <x> <y> <w> <h> <idx 0..255>\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            idx = (unsigned)strtoul(argv[7], &end, 0);
            if (end == argv[7] || *end != '\0' || idx >= P4_CONFIG_VGA_PALETTE_ENTRIES) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga fill: bad index '%s' (0..255)\n" SH_RST, argv[7]);
                batch_set_errorlevel(2);
                return false;
            }
            gfx_vga_fill(&s_gfx, atoi(argv[3]), atoi(argv[4]),
                         atoi(argv[5]), atoi(argv[6]), (uint8_t)idx);
            batch_set_errorlevel(0);
            return true;
        }

        if (shell_text_equals_ignore_case(argv[2], "image")) {
            int slot;

            if (argc != 6) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga image: usage: gfx vga image <slot 0..%d> <x> <y>\n" SH_RST,
                                              GFX_SPR_SLOTS - 1);
                batch_set_errorlevel(2);
                return false;
            }
            slot = (int)strtol(argv[3], &end, 10);
            if (end == argv[3] || *end != '\0' || slot < 0 || slot >= GFX_SPR_SLOTS) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga image: bad slot '%s' (0..%d)\n" SH_RST,
                                              argv[3], GFX_SPR_SLOTS - 1);
                batch_set_errorlevel(2);
                return false;
            }
            if (s_gfx_spr[slot].px == NULL) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga image: slot %d empty (gfx load first)\n" SH_RST, slot);
                batch_set_errorlevel(1);
                return false;
            }
            gfx_vga_blit_rgb565(&s_gfx, &s_gfx_spr[slot],
                                atoi(argv[4]), atoi(argv[5]));
            batch_set_errorlevel(0);
            return true;
        }

        if (shell_text_equals_ignore_case(argv[2], "dirty")) {
            /* gfx vga dirty [x y w h] - no args prints the pending rect. */
            if (argc == 3) {
                int x = 0;
                int y = 0;
                int w = 0;
                int h = 0;
                bool full = false;

                if (gfx_vga_dirty_rect(&s_gfx, &x, &y, &w, &h, &full)) {
                    shell_transcript_appendf("gfx vga: dirty x=%d y=%d w=%d h=%d full=%d\n",
                                             x, y, w, h, full ? 1 : 0);
                } else {
                    shell_transcript_append_text("gfx vga: dirty clean\n");
                }
            } else if (argc == 7) {
                gfx_vga_dirty(&s_gfx, atoi(argv[3]), atoi(argv[4]),
                              atoi(argv[5]), atoi(argv[6]));
                shell_transcript_append_text("gfx vga: dirty marked\n");
            } else {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga dirty: usage: gfx vga dirty [x y w h]\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            batch_set_errorlevel(0);
            return true;
        }

        if (shell_text_equals_ignore_case(argv[2], "column")) {
            /* gfx vga column <x> <y> <h> <idx> - one bounded index column.
             * The source byte equals its palette index (identity colormap). */
            uint8_t src;
            unsigned idx;

            if (argc != 7) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga column: usage: gfx vga column <x> <y> <h> <idx 0..255>\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            idx = (unsigned)strtoul(argv[6], &end, 0);
            if (end == argv[6] || *end != '\0' ||
                idx >= P4_CONFIG_VGA_PALETTE_ENTRIES) {
                shell_transcript_appendf_ansi(SH_ERR "gfx vga column: bad index '%s' (0..255)\n" SH_RST, argv[6]);
                batch_set_errorlevel(2);
                return false;
            }
            src = (uint8_t)idx;
            gfx_vga_column(&s_gfx, atoi(argv[3]), atoi(argv[4]),
                           atoi(argv[5]), NULL, &src, 0);
            batch_set_errorlevel(0);
            return true;
        }

        shell_transcript_appendf_ansi(SH_ERR "gfx vga: unknown option %s\n" SH_RST, argv[2]);
        batch_set_errorlevel(2);
        return false;
    }

    if (!gfx_require_foreground()) return false;
    if (!gfx_require_open()) return false;

    if (shell_text_equals_ignore_case(argv[1], "clear")) {
        /* gfx clear [color] */
        uint16_t color = (argc > 2) ? gfx_color_arg(argv[2], 0x0000) : 0x0000;

        gfx_surface_clear(&s_gfx, color);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "pixel")) {
        /* gfx pixel <x> <y> <color> */
        if (argc != 5) {
            shell_transcript_appendf_ansi(SH_ERR "gfx pixel: usage: gfx pixel <x> <y> <color>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        gfx_surface_pixel(&s_gfx, atoi(argv[2]), atoi(argv[3]),
                          gfx_color_arg(argv[4], 0xFFFF));
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "line")) {
        /* gfx line <x1> <y1> <x2> <y2> <color> */
        if (argc != 7) {
            shell_transcript_appendf_ansi(SH_ERR "gfx line: usage: gfx line <x1> <y1> <x2> <y2> <color>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        gfx_surface_line(&s_gfx, atoi(argv[2]), atoi(argv[3]),
                         atoi(argv[4]), atoi(argv[5]),
                         gfx_color_arg(argv[6], 0xFFFF));
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "rect")) {
        /* gfx rect <x> <y> <w> <h> <color> [fill] */
        bool fill;

        if (argc != 7 && argc != 8) {
            shell_transcript_appendf_ansi(SH_ERR "gfx rect: usage: gfx rect <x> <y> <w> <h> <color> [fill]\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        fill = (argc > 7) && shell_text_equals_ignore_case(argv[7], "fill");
        gfx_surface_rect(&s_gfx, atoi(argv[2]), atoi(argv[3]),
                         atoi(argv[4]), atoi(argv[5]),
                         gfx_color_arg(argv[6], 0xFFFF), fill);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "circle")) {
        /* gfx circle <x> <y> <r> <color> [fill] */
        bool fill;

        if (argc != 6 && argc != 7) {
            shell_transcript_appendf_ansi(SH_ERR "gfx circle: usage: gfx circle <x> <y> <r> <color> [fill]\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        fill = (argc > 6) && shell_text_equals_ignore_case(argv[6], "fill");
        gfx_surface_circle(&s_gfx, atoi(argv[2]), atoi(argv[3]), atoi(argv[4]),
                           gfx_color_arg(argv[5], 0xFFFF), fill);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "hline")) {
        /* gfx hline <x> <y> <w> <color> */
        if (argc != 6) {
            shell_transcript_appendf_ansi(SH_ERR "gfx hline: usage: gfx hline <x> <y> <w> <color>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        gfx_surface_hline(&s_gfx, atoi(argv[2]), atoi(argv[3]), atoi(argv[4]),
                          gfx_color_arg(argv[5], 0xFFFF));
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "vline")) {
        /* gfx vline <x> <y> <h> <color> */
        if (argc != 6) {
            shell_transcript_appendf_ansi(SH_ERR "gfx vline: usage: gfx vline <x> <y> <h> <color>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        gfx_surface_vline(&s_gfx, atoi(argv[2]), atoi(argv[3]), atoi(argv[4]),
                          gfx_color_arg(argv[5], 0xFFFF));
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "triangle")) {
        /* gfx triangle <x1> <y1> <x2> <y2> <x3> <y3> <color> [fill] */
        bool fill;

        if (argc != 9 && argc != 10) {
            shell_transcript_appendf_ansi(SH_ERR "gfx triangle: usage: gfx triangle <x1> <y1> <x2> <y2> <x3> <y3> <color> [fill]\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        fill = (argc > 9) && shell_text_equals_ignore_case(argv[9], "fill");
        gfx_surface_triangle(&s_gfx, atoi(argv[2]), atoi(argv[3]),
                             atoi(argv[4]), atoi(argv[5]),
                             atoi(argv[6]), atoi(argv[7]),
                             gfx_color_arg(argv[8], 0xFFFF), fill);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "ellipse")) {
        /* gfx ellipse <cx> <cy> <rx> <ry> <color> [fill] */
        bool fill;

        if (argc != 7 && argc != 8) {
            shell_transcript_appendf_ansi(SH_ERR "gfx ellipse: usage: gfx ellipse <cx> <cy> <rx> <ry> <color> [fill]\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        fill = (argc > 7) && shell_text_equals_ignore_case(argv[7], "fill");
        gfx_surface_ellipse(&s_gfx, atoi(argv[2]), atoi(argv[3]),
                            atoi(argv[4]), atoi(argv[5]),
                            gfx_color_arg(argv[6], 0xFFFF), fill);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "polygon")) {
        /* gfx polygon <color> <fill|line> <x1> <y1> <x2> <y2> [<x3> <y3> ...] */
        int pts[GFX_POLY_MAX_PTS * 2];
        int npts;
        int k;
        bool fill;

        if (argc < 10 || ((argc - 4) % 2) != 0) {
            shell_transcript_appendf_ansi(SH_ERR "gfx polygon: usage: gfx polygon <color> <fill|line> <x1> <y1> <x2> <y2> <x3> <y3> [more x y ...]\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        npts = (argc - 4) / 2;
        if (npts > GFX_POLY_MAX_PTS) {
            shell_transcript_appendf_ansi(SH_ERR "gfx polygon: too many vertices (%d, max %d)\n" SH_RST,
                                          npts, GFX_POLY_MAX_PTS);
            batch_set_errorlevel(2);
            return false;
        }
        for (k = 0; k < npts; k++) {
            pts[k * 2] = atoi(argv[4 + k * 2]);
            pts[k * 2 + 1] = atoi(argv[5 + k * 2]);
        }
        fill = shell_text_equals_ignore_case(argv[3], "fill");
        gfx_surface_polygon(&s_gfx, pts, npts, gfx_color_arg(argv[2], 0xFFFF), fill);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "lineaa")) {
        /* gfx lineaa <x1> <y1> <x2> <y2> <color>: smooth line. The original
         * `gfx line` stays pixel-exact; this is a separate raster entry point. */
        if (argc != 7) {
            shell_transcript_appendf_ansi(SH_ERR "gfx lineaa: usage: gfx lineaa <x1> <y1> <x2> <y2> <color>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        gfx_surface_line_aa(&s_gfx, atoi(argv[2]), atoi(argv[3]),
                            atoi(argv[4]), atoi(argv[5]),
                            gfx_color_arg(argv[6], 0xFFFF));
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "circleaa")) {
        /* gfx circleaa <cx> <cy> <r> <color>: smooth 1px circle outline. */
        if (argc != 6) {
            shell_transcript_appendf_ansi(SH_ERR "gfx circleaa: usage: gfx circleaa <cx> <cy> <r> <color>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        gfx_surface_circle_aa(&s_gfx, atoi(argv[2]), atoi(argv[3]),
                              atoi(argv[4]), gfx_color_arg(argv[5], 0xFFFF));
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "rectaa")) {
        /* gfx rectaa <x> <y> <w> <h> <color>: smooth 1px rectangle outline. */
        if (argc != 7) {
            shell_transcript_appendf_ansi(SH_ERR "gfx rectaa: usage: gfx rectaa <x> <y> <w> <h> <color>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        gfx_surface_rect_aa(&s_gfx, atoi(argv[2]), atoi(argv[3]),
                            atoi(argv[4]), atoi(argv[5]),
                            gfx_color_arg(argv[6], 0xFFFF));
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "gradient")) {
        /* gfx gradient <x> <y> <w> <h> <color0> <color1> [h|v]: linear fill.
         * Defaults to horizontal; `v` interpolates down the rows. */
        bool vertical = false;

        if (argc != 9 && argc != 10) {
            shell_transcript_appendf_ansi(SH_ERR "gfx gradient: usage: gfx gradient <x> <y> <w> <h> <color0> <color1> [h|v]\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        if (argc > 9) {
            if (shell_text_equals_ignore_case(argv[9], "v") ||
                shell_text_equals_ignore_case(argv[9], "vertical")) {
                vertical = true;
            } else if (!shell_text_equals_ignore_case(argv[9], "h") &&
                       !shell_text_equals_ignore_case(argv[9], "horizontal")) {
                shell_transcript_appendf_ansi(SH_ERR "gfx gradient: bad direction '%s' (h|v)\n" SH_RST, argv[9]);
                batch_set_errorlevel(2);
                return false;
            }
        }
        gfx_surface_gradient(&s_gfx, atoi(argv[2]), atoi(argv[3]),
                             atoi(argv[4]), atoi(argv[5]),
                             gfx_color_arg(argv[6], 0x0000),
                             gfx_color_arg(argv[7], 0xFFFF), vertical);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "gradientstops")) {
        /* gfx gradientstops <x> <y> <w> <h> <h|v> <n> <color0> <stop0> ...
         * Multi-stop RGB gradient for high-colour art (e.g. a sky): colours
         * are RGB888 words, stops are ascending 0..256 positions, n is 1..8.
         * Still painted through the one canvas and one span raster path. */
        uint32_t colors[GFX_GRAD_MAX_STOPS];
        uint16_t stops[GFX_GRAD_MAX_STOPS];
        bool vertical = false;
        int n;
        int i;

        if (argc < 9) {
            shell_transcript_appendf_ansi(SH_ERR "gfx gradientstops: usage: gfx gradientstops <x> <y> <w> <h> <h|v> <n> <color0> <stop0> ...\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        if (shell_text_equals_ignore_case(argv[6], "v") ||
            shell_text_equals_ignore_case(argv[6], "vertical")) {
            vertical = true;
        } else if (!shell_text_equals_ignore_case(argv[6], "h") &&
                   !shell_text_equals_ignore_case(argv[6], "horizontal")) {
            shell_transcript_appendf_ansi(SH_ERR "gfx gradientstops: bad direction '%s' (h|v)\n" SH_RST, argv[6]);
            batch_set_errorlevel(2);
            return false;
        }
        n = atoi(argv[7]);
        if (n < 1 || n > GFX_GRAD_MAX_STOPS || argc != 8 + 2 * n) {
            shell_transcript_appendf_ansi(SH_ERR "gfx gradientstops: bad stop count %d (1..%d, got %d args)\n" SH_RST,
                                          n, GFX_GRAD_MAX_STOPS, argc);
            batch_set_errorlevel(2);
            return false;
        }
        for (i = 0; i < n; i++) {
            int stop = atoi(argv[9 + 2 * i]);

            if (stop < 0 || stop > 256 ||
                (i > 0 && stop < (int)stops[i - 1])) {
                shell_transcript_appendf_ansi(SH_ERR "gfx gradientstops: stops must ascend in 0..256\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            colors[i] = gfx_color_arg_rgb(argv[8 + 2 * i], 0x000000);
            stops[i] = (uint16_t)stop;
        }
        gfx_surface_gradient_stops(&s_gfx, atoi(argv[2]), atoi(argv[3]),
                                   atoi(argv[4]), atoi(argv[5]),
                                   colors, stops, n, vertical);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "composite")) {
        /* gfx composite <slot> <x> <y> <alpha 0..256> [transparent]: blend a
         * loaded sprite slot as one translucent offscreen layer. The slot is
         * an ordinary gfx_surface_t - there is no second surface type. */
        int slot;
        int alpha;
        char *end = NULL;
        bool use_t = false;
        uint16_t tcolor = 0x0000;

        if (!gfx_require_foreground()) return false;
        if (argc != 6 && argc != 7) {
            shell_transcript_appendf_ansi(SH_ERR "gfx composite: usage: gfx composite <slot 0..%d> <x> <y> <alpha 0..256> [transparent]\n" SH_RST,
                                          GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        slot = (int)strtol(argv[2], &end, 10);
        if (end == argv[2] || *end != '\0' || slot < 0 || slot >= GFX_SPR_SLOTS) {
            shell_transcript_appendf_ansi(SH_ERR "gfx composite: bad slot '%s' (0..%d)\n" SH_RST,
                                          argv[2], GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        if (s_gfx_spr[slot].px == NULL) {
            shell_transcript_appendf_ansi(SH_ERR "gfx composite: slot %d empty (gfx load first)\n" SH_RST, slot);
            batch_set_errorlevel(1);
            return false;
        }
        alpha = atoi(argv[5]);
        if (alpha < 0 || alpha > 256) {
            shell_transcript_appendf_ansi(SH_ERR "gfx composite: bad alpha '%s' (0..256)\n" SH_RST, argv[5]);
            batch_set_errorlevel(2);
            return false;
        }
        if (argc > 6) {
            use_t = true;
            tcolor = gfx_color_arg(argv[6], 0x0000);
        }
        if (use_t) {
            gfx_surface_composite_keyed(&s_gfx, &s_gfx_spr[slot],
                                        atoi(argv[3]), atoi(argv[4]),
                                        (unsigned)alpha, tcolor);
        } else {
            gfx_surface_composite(&s_gfx, &s_gfx_spr[slot],
                                  atoi(argv[3]), atoi(argv[4]),
                                  (unsigned)alpha);
        }
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "compositeq")) {
        /* gfx compositeq <slot> <x> <y> <alpha 0..1024> [transparent]:
         * Q10 alpha layer. Finer than `composite` (0..256) for smooth
         * translucent art; the optional key skips the sprite's black
         * background so an alpha ball is not stamped inside a black box. */
        int slot;
        int alpha;
        char *end = NULL;
        bool use_t = false;
        uint16_t tcolor = 0x0000;

        if (!gfx_require_foreground()) return false;
        if (argc != 6 && argc != 7) {
            shell_transcript_appendf_ansi(SH_ERR "gfx compositeq: usage: gfx compositeq <slot 0..%d> <x> <y> <alpha 0..1024> [transparent]\n" SH_RST,
                                          GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        slot = (int)strtol(argv[2], &end, 10);
        if (end == argv[2] || *end != '\0' || slot < 0 || slot >= GFX_SPR_SLOTS) {
            shell_transcript_appendf_ansi(SH_ERR "gfx compositeq: bad slot '%s' (0..%d)\n" SH_RST,
                                          argv[2], GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        if (s_gfx_spr[slot].px == NULL) {
            shell_transcript_appendf_ansi(SH_ERR "gfx compositeq: slot %d empty (gfx load first)\n" SH_RST, slot);
            batch_set_errorlevel(1);
            return false;
        }
        alpha = atoi(argv[5]);
        if (alpha < 0 || alpha > 1024) {
            shell_transcript_appendf_ansi(SH_ERR "gfx compositeq: bad alpha '%s' (0..1024)\n" SH_RST, argv[5]);
            batch_set_errorlevel(2);
            return false;
        }
        if (argc > 6) {
            use_t = true;
            tcolor = gfx_color_arg(argv[6], 0x0000);
        }
        if (use_t) {
            gfx_surface_composite_q10_keyed(&s_gfx, &s_gfx_spr[slot],
                                            atoi(argv[3]), atoi(argv[4]),
                                            (unsigned)alpha, tcolor);
        } else {
            gfx_surface_composite_q10(&s_gfx, &s_gfx_spr[slot],
                                      atoi(argv[3]), atoi(argv[4]),
                                      (unsigned)alpha);
        }
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "dither")) {
        /* gfx dither <slot> <cols> <rows>: ordered-dither the sprite's
         * top-left cols x rows region into the ONE DOS palette and print the
         * index grid. The mapping is the same pure gfx_dither_to_dos() core
         * a cell overlay uses; this verb makes that mapping visible in the
         * transcript and is fully headless-testable. */
        uint32_t palette[16];
        uint8_t cells[32 * 32];
        int slot;
        int cols;
        int rows;
        int seen[16];
        int unique = 0;
        char *end = NULL;

        if (!gfx_require_foreground()) return false;
        if (argc != 5) {
            shell_transcript_appendf_ansi(SH_ERR "gfx dither: usage: gfx dither <slot 0..%d> <cols 1..32> <rows 1..32>\n" SH_RST,
                                          GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        slot = (int)strtol(argv[2], &end, 10);
        if (end == argv[2] || *end != '\0' || slot < 0 || slot >= GFX_SPR_SLOTS) {
            shell_transcript_appendf_ansi(SH_ERR "gfx dither: bad slot '%s' (0..%d)\n" SH_RST,
                                          argv[2], GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        if (s_gfx_spr[slot].px == NULL) {
            shell_transcript_appendf_ansi(SH_ERR "gfx dither: slot %d empty (gfx load first)\n" SH_RST, slot);
            batch_set_errorlevel(1);
            return false;
        }
        cols = atoi(argv[3]);
        rows = atoi(argv[4]);
        if (cols < 1 || cols > 32 || rows < 1 || rows > 32 ||
            cols > s_gfx_spr[slot].w || rows > s_gfx_spr[slot].h) {
            shell_transcript_appendf_ansi(SH_ERR "gfx dither: grid %dx%d outside slot %dx%d (max 32x32)\n" SH_RST,
                                          cols, rows, s_gfx_spr[slot].w, s_gfx_spr[slot].h);
            batch_set_errorlevel(2);
            return false;
        }
        for (int i = 0; i < 16; i++) {
            palette[i] = ansi_cga_color((uint8_t)i);
            seen[i] = 0;
        }
        gfx_surface_to_dos_cells(&s_gfx_spr[slot], 0, 0, cols, rows, palette, cells);
        for (int i = 0; i < cols * rows; i++) {
            if (seen[cells[i]]++ == 0) unique++;
        }
        shell_transcript_appendf("gfx: dither slot=%d grid=%dx%d unique=%d\n",
                                 slot, cols, rows, unique);
        for (int y = 0; y < rows; y++) {
            char line[33];

            for (int x = 0; x < cols; x++) {
                line[x] = "0123456789ABCDEF"[cells[(size_t)y * (size_t)cols + (size_t)x] & 15u];
            }
            line[cols] = '\0';
            shell_transcript_appendf("%s\n", line);
        }
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "fill")) {
        /* gfx fill <x> <y> <color>: 4-way flood fill of the seed's color. */
        int changed;

        if (argc != 5) {
            shell_transcript_appendf_ansi(SH_ERR "gfx fill: usage: gfx fill <x> <y> <color>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        changed = gfx_surface_flood_fill(&s_gfx, atoi(argv[2]), atoi(argv[3]),
                                         gfx_color_arg(argv[4], 0xFFFF));
        shell_transcript_appendf("gfx: filled %d pixel(s)\n", changed);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "text")) {
        /* gfx text [/bg:<color>] [/scale:<n>] <x> <y> <color> <text...> */
        int i = 2;
        int scale = 1;
        bool use_bg = false;
        uint16_t bg = 0;
        char joined[256];
        size_t used = 0;

        while (i < argc && argv[i][0] == '/') {
            if (strncasecmp(argv[i], "/scale:", 7) == 0) {
                scale = atoi(argv[i] + 7);
                if (scale < 1) scale = 1;
                if (scale > 16) scale = 16;
            } else if (strncasecmp(argv[i], "/bg:", 4) == 0) {
                bg = gfx_color_arg(argv[i] + 4, 0x0000);
                use_bg = true;
            } else {
                shell_transcript_appendf_ansi(SH_ERR "gfx text: unknown option %s\n" SH_RST, argv[i]);
                batch_set_errorlevel(2);
                return false;
            }
            i++;
        }
        if (argc - i < 4) {
            shell_transcript_appendf_ansi(SH_ERR "gfx text: usage: gfx text [/bg:<color>] [/scale:<n>] <x> <y> <color> <text...>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        joined[0] = '\0';
        {
            int t;

            for (t = i + 3; t < argc; t++) {
                size_t len = strlen(argv[t]);

                if (used != 0 && used < sizeof(joined) - 1) {
                    joined[used++] = ' ';
                }
                if (used + len >= sizeof(joined)) {
                    len = sizeof(joined) - 1 - used;
                }
                memcpy(joined + used, argv[t], len);
                used += len;
                joined[used] = '\0';
            }
        }
        gfx_surface_text(&s_gfx, atoi(argv[i]), atoi(argv[i + 1]),
                         joined, gfx_color_arg(argv[i + 2], 0xFFFF),
                         bg, use_bg, scale);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "load")) {
        /* gfx load <slot 0..N> <path>: ingest a 24-bit BI_RGB BMP (the exact
         * format `screenshot <file>` writes) into a sprite slot. File is
         * staged through one bounded PSRAM buffer (GFX_BMP_MAX_BYTES); the
         * pure header parser + decoder in components/gfx keep this verb a
         * thin file shell around unit-tested raster code. */
        uint8_t *buf = NULL;
        size_t got = 0;
        gfx_bmp_info_t info;
        gfx_surface_t decoded = {0};
        int slot;
        char *end = NULL;
        int rc;

        if (!gfx_require_foreground()) return false;
        if (argc != 4) {
            shell_transcript_appendf_ansi(SH_ERR "gfx load: usage: gfx load <slot 0..%d> <path>\n" SH_RST,
                                          GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        slot = (int)strtol(argv[2], &end, 10);
        if (end == argv[2] || *end != '\0' || slot < 0 || slot >= GFX_SPR_SLOTS) {
            shell_transcript_appendf_ansi(SH_ERR "gfx load: bad slot '%s' (0..%d)\n" SH_RST,
                                          argv[2], GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        rc = command_load_file_psram(argv[3], "gfx load", GFX_BMP_MAX_BYTES, &buf, &got);
        if (rc != 0) {
            batch_set_errorlevel(rc);
            return false;
        }
        if (!gfx_bmp_parse_header_ex(buf, got, &info, GFX_SPR_MAX, GFX_SPR_MAX)) {
            shell_transcript_appendf_ansi(SH_ERR "gfx load: not a 24/32-bit BI_RGB BMP <= %dx%d (%s)\n" SH_RST,
                                          GFX_SPR_MAX, GFX_SPR_MAX, argv[3]);
            heap_caps_free(buf);
            batch_set_errorlevel(1);
            return false;
        }
        if (!gfx_bmp_decode_565(buf, got, &info, &decoded)) {
            shell_transcript_appendf_ansi(SH_ERR "gfx load: decode failed (%s)\n" SH_RST, argv[3]);
            heap_caps_free(buf);
            batch_set_errorlevel(1);
            return false;
        }
        heap_caps_free(buf);
        gfx_surface_free(&s_gfx_spr[slot]);
        s_gfx_spr[slot] = decoded;
        shell_transcript_appendf("gfx: slot %d loaded %dx%d (%u KB PSRAM)\n", slot,
                                 info.w, info.h,
                                 (unsigned)(((uint32_t)info.w * (uint32_t)info.h * 2u) / 1024u));
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "blit")) {
        /* gfx blit <slot> <x> <y> [transparent]: stamp a sprite onto the
         * canvas (clipped; needs `gfx show` like every other raster op). */
        int slot;
        char *end = NULL;
        bool use_t = false;
        uint16_t tcolor = 0x0000;

        if (!gfx_require_foreground()) return false;
        if (!gfx_require_open()) return false;
        if (argc != 5 && argc != 6) {
            shell_transcript_appendf_ansi(SH_ERR "gfx blit: usage: gfx blit <slot 0..%d> <x> <y> [transparent]\n" SH_RST,
                                          GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        slot = (int)strtol(argv[2], &end, 10);
        if (end == argv[2] || *end != '\0' || slot < 0 || slot >= GFX_SPR_SLOTS) {
            shell_transcript_appendf_ansi(SH_ERR "gfx blit: bad slot '%s' (0..%d)\n" SH_RST,
                                          argv[2], GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        if (s_gfx_spr[slot].px == NULL) {
            shell_transcript_appendf_ansi(SH_ERR "gfx blit: slot %d empty (gfx load first)\n" SH_RST, slot);
            batch_set_errorlevel(1);
            return false;
        }
        if (argc > 5) {
            use_t = true;
            tcolor = gfx_color_arg(argv[5], 0x0000);
        }
        gfx_surface_blit(&s_gfx, &s_gfx_spr[slot],
                         atoi(argv[3]), atoi(argv[4]), use_t, tcolor);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "blitmany")) {
        /* gfx blitmany <slot> [/s:N] [/r:deg] [/a:<cols>,<cw>,<ch>] [/smooth]
         *   <x1> <y1> [<x2> <y2> ...] [transparent]
         * Stamp one sprite at many positions in a single command, so a batch
         * game draws a whole formation without one transcript line per stamp.
         * A trailing non-multiple token is the transparent color (same as
         * `blit`). `/s:1..4` upscales every stamp (nearest-neighbour by
         * default); add `/smooth` to route the same scale through the ONE
         * bilinear sampler. `/r:0|90|180|270` rotates clockwise first. The
         * additive `/a:` flag switches to sprite-sheet mode: tokens become
         * <cell> <x> <y> triples and each stamp blits one atlas cell through
         * the same sprite slot. `/a:` and `/r:` are mutually exclusive. */
        int slot;
        char *end = NULL;
        bool use_t = false;
        uint16_t tcolor = 0x0000;
        const char *color_arg = NULL;
        int scale = 1;
        int turns = 0;
        int coords = 0;
        int groups = 0;
        int stride = 2;
        int cols = 0;
        int cell_w = 0;
        int cell_h = 0;
        bool atlas = false;
        bool smooth = false;
        int index;
        gfx_surface_t rotated = {0};
        const gfx_surface_t *spr = NULL;

        if (!gfx_require_foreground()) return false;
        if (!gfx_require_open()) return false;
        if (argc < 5) {
            shell_transcript_appendf_ansi(SH_ERR "gfx blitmany: usage: gfx blitmany <slot 0..%d> [/s:1..4] [/r:0|90|180|270] [/a:<cols>,<cw>,<ch>] [/smooth] <x1> <y1> [<x2> <y2> ...] [transparent]\n" SH_RST,
                                          GFX_SPR_SLOTS - 1);
            shell_transcript_appendf_ansi("   /a: switches to <cell> <x> <y> triples; /a: cannot be combined with /r:\n");
            shell_transcript_appendf_ansi("   /smooth routes scaled /s: stamps through the one bilinear sampler\n");
            batch_set_errorlevel(2);
            return false;
        }
        slot = (int)strtol(argv[2], &end, 10);
        if (end == argv[2] || *end != '\0' || slot < 0 || slot >= GFX_SPR_SLOTS) {
            shell_transcript_appendf_ansi(SH_ERR "gfx blitmany: bad slot '%s' (0..%d)\n" SH_RST,
                                          argv[2], GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        if (s_gfx_spr[slot].px == NULL) {
            shell_transcript_appendf_ansi(SH_ERR "gfx blitmany: slot %d empty (gfx load first)\n" SH_RST, slot);
            batch_set_errorlevel(1);
            return false;
        }
        /* Two passes over argv[3..] keep stack use flat: first validate the
         * flags and count the tokens, then stamp. */
        for (index = 3; index < argc; index++) {
            if (shell_text_equals_ignore_case(argv[index], "/smooth")) {
                smooth = true;
            } else if (strncasecmp(argv[index], "/s:", 3) == 0) {
                scale = atoi(argv[index] + 3);
                if (scale < 1 || scale > 4) {
                    shell_transcript_appendf_ansi(SH_ERR "gfx blitmany: bad scale '%s' (1..4)\n" SH_RST,
                                                  argv[index]);
                    batch_set_errorlevel(2);
                    return false;
                }
            } else if (strncasecmp(argv[index], "/r:", 3) == 0) {
                int deg = atoi(argv[index] + 3);

                if (atlas) {
                    shell_transcript_appendf_ansi(SH_ERR "gfx blitmany: /a: cannot be combined with /r:\n" SH_RST);
                    batch_set_errorlevel(2);
                    return false;
                }
                if (deg != 0 && deg != 90 && deg != 180 && deg != 270) {
                    shell_transcript_appendf_ansi(SH_ERR "gfx blitmany: bad rotation '%s' (0|90|180|270)\n" SH_RST,
                                                  argv[index]);
                    batch_set_errorlevel(2);
                    return false;
                }
                turns = deg / 90;
            } else if (strncasecmp(argv[index], "/a:", 3) == 0) {
                if (turns != 0) {
                    shell_transcript_appendf_ansi(SH_ERR "gfx blitmany: /a: cannot be combined with /r:\n" SH_RST);
                    batch_set_errorlevel(2);
                    return false;
                }
                if (sscanf(argv[index] + 3, "%d,%d,%d", &cols, &cell_w, &cell_h) != 3 ||
                    cols < 1 || cell_w < 1 || cell_h < 1) {
                    shell_transcript_appendf_ansi(SH_ERR "gfx blitmany: bad atlas '%s' (want <cols>,<cw>,<ch>)\n" SH_RST,
                                                  argv[index]);
                    batch_set_errorlevel(2);
                    return false;
                }
                atlas = true;
                stride = 3;
            } else {
                coords++;
            }
        }
        if (coords > P4_CONFIG_GFX_BLITMANY_MAX * stride + 1) {
            shell_transcript_appendf_ansi(SH_ERR "gfx blitmany: needs 1..%d %s\n" SH_RST,
                                          P4_CONFIG_GFX_BLITMANY_MAX,
                                          atlas ? "cell X Y triples" : "X Y pairs");
            batch_set_errorlevel(2);
            return false;
        }
        /* A trailing token that does not complete a group is the transparent
         * color (same as `blit`); flags were consumed above, so the last
         * non-flag token dangles. Plain mode kept its odd-token rule; atlas
         * mode uses a whole extra token after complete triples. */
        if ((coords % stride) != 0) {
            for (index = argc - 1; index >= 3; index--) {
                if (strncasecmp(argv[index], "/s:", 3) != 0 &&
                    strncasecmp(argv[index], "/r:", 3) != 0 &&
                    strncasecmp(argv[index], "/a:", 3) != 0 &&
                    !shell_text_equals_ignore_case(argv[index], "/smooth")) {
                    color_arg = argv[index];
                    break;
                }
            }
            use_t = true;
            tcolor = gfx_color_arg(color_arg != NULL ? color_arg : "", 0x0000);
            coords -= coords % stride;
        }
        groups = coords / stride;
        if (groups < 1 || groups > P4_CONFIG_GFX_BLITMANY_MAX) {
            shell_transcript_appendf_ansi(SH_ERR "gfx blitmany: needs 1..%d %s\n" SH_RST,
                                          P4_CONFIG_GFX_BLITMANY_MAX,
                                          atlas ? "cell X Y triples" : "X Y pairs");
            batch_set_errorlevel(2);
            return false;
        }
        spr = &s_gfx_spr[slot];
        if (turns != 0) {
            /* One rotated copy serves every stamp; freed on every path below. */
            if (!gfx_surface_rotate_cw(spr, turns, &rotated)) {
                shell_transcript_append_text("gfx blitmany: out of memory\n");
                batch_set_errorlevel(1);
                return false;
            }
            spr = &rotated;
        }
        {
            int stamp_w = atlas ? cell_w : spr->w;
            int stamp_h = atlas ? cell_h : spr->h;

            if (stamp_w * scale > GFX_MAX_W || stamp_h * scale > GFX_MAX_H) {
                shell_transcript_appendf_ansi(SH_ERR "gfx blitmany: scaled %dx%d exceeds the %dx%d canvas\n" SH_RST,
                                              stamp_w * scale, stamp_h * scale,
                                              GFX_MAX_W, GFX_MAX_H);
                gfx_surface_free(&rotated);
                batch_set_errorlevel(2);
                return false;
            }
        }
        /* Second pass over a heap index (this sits on the recursive batch
         * path, so no line-sized stack array): the pair order is the argv
         * order with flags and the color removed. */
        {
            int *pair_idx = malloc(sizeof(int) * (size_t)coords);
            int held = 0;

            if (pair_idx == NULL) {
                shell_transcript_append_text("gfx blitmany: out of memory\n");
                gfx_surface_free(&rotated);
                batch_set_errorlevel(1);
                return false;
            }
            for (index = 3; index < argc; index++) {
                if (strncasecmp(argv[index], "/s:", 3) == 0 ||
                    strncasecmp(argv[index], "/r:", 3) == 0 ||
                    strncasecmp(argv[index], "/a:", 3) == 0 ||
                    shell_text_equals_ignore_case(argv[index], "/smooth") ||
                    (color_arg != NULL && argv[index] == color_arg)) {
                    continue;
                }
                pair_idx[held++] = index;
            }
            for (index = 0; index + stride - 1 < held; index += stride) {
                int first = atoi(argv[pair_idx[index]]);
                int x;
                int y;

                if (atlas) {
                    x = atoi(argv[pair_idx[index + 1]]);
                    y = atoi(argv[pair_idx[index + 2]]);
                    if (scale == 1) {
                        gfx_surface_blit_atlas(&s_gfx, spr, cell_w, cell_h,
                                               cols, first, x, y, use_t, tcolor);
                    } else {
                        /* Scale the extracted cell through the same atlas
                         * path: stamp into a one-cell view of the sheet. */
                        gfx_surface_t cell = {0};

                        if (gfx_surface_alloc(&cell, cell_w, cell_h)) {
                            gfx_surface_blit_atlas(&cell, spr, cell_w, cell_h,
                                                   cols, first, 0, 0, false, 0);
                            if (smooth) {
                                gfx_surface_blit_scaled_smooth(&s_gfx, &cell, x, y,
                                                               cell_w * scale, cell_h * scale,
                                                               use_t, tcolor);
                            } else {
                                gfx_surface_blit_scaled(&s_gfx, &cell, x, y,
                                                        cell_w * scale, cell_h * scale,
                                                        use_t, tcolor);
                            }
                            gfx_surface_free(&cell);
                        }
                    }
                    continue;
                }
                x = first;
                y = atoi(argv[pair_idx[index + 1]]);
                if (scale == 1) {
                    gfx_surface_blit(&s_gfx, spr, x, y, use_t, tcolor);
                } else if (smooth) {
                    gfx_surface_blit_scaled_smooth(&s_gfx, spr, x, y,
                                                   spr->w * scale, spr->h * scale,
                                                   use_t, tcolor);
                } else {
                    gfx_surface_blit_scaled(&s_gfx, spr, x, y,
                                            spr->w * scale, spr->h * scale,
                                            use_t, tcolor);
                }
            }
            free(pair_idx);
        }
        gfx_surface_free(&rotated);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "image")) {
        /* gfx image [/smooth] <path> [x y [w h]]: decode a BMP/PNG/JPEG
         * straight to the target rect and blit it onto the canvas. Defaults
         * to the native size aspect-fit to the canvas at 0,0. `/smooth`
         * routes the final scale through the ONE bilinear sampler (the
         * decoder is unchanged). Reuses the single image path. */
        uint8_t *buf = NULL;
        size_t got = 0;
        gfx_bmp_info_t info;
        gfx_surface_t img = {0};
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        int rc;
        int base = 2;
        int nargs;
        bool smooth = false;
        int native_w = 0;
        int native_h = 0;

        if (base < argc && shell_text_equals_ignore_case(argv[base], "/smooth")) {
            smooth = true;
            base++;
        }
        nargs = argc - base;
        if (nargs != 1 && nargs != 3 && nargs != 5) {
            shell_transcript_appendf_ansi(SH_ERR "gfx image: usage: gfx image [/smooth] <path> [x y [w h]]\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        if (nargs >= 3) {
            x = atoi(argv[base + 1]);
            y = atoi(argv[base + 2]);
            if (nargs == 5) {
                w = atoi(argv[base + 3]);
                h = atoi(argv[base + 4]);
                if (w < 1 || h < 1) {
                    shell_transcript_appendf_ansi(SH_ERR "gfx image: bad size %dx%d\n" SH_RST, w, h);
                    batch_set_errorlevel(2);
                    return false;
                }
            }
        }
        rc = command_load_file_psram(argv[base], "gfx image",
                                     P4_CONFIG_IMAGE_MAX_BYTES, &buf, &got);
        if (rc != 0) {
            batch_set_errorlevel(rc);
            return false;
        }
        {
            imgdec_format_t fmt = imgdec_probe(buf, got, &native_w, &native_h);

            if (fmt == IMGDEC_FMT_PNG || fmt == IMGDEC_FMT_JPEG) {
                imgdec_image_t imd;
                int dw = w;
                int dh = h;

                if (w < 1 || h < 1) {
                    gfx_bmp_fit(native_w > 0 ? native_w : 1,
                                native_h > 0 ? native_h : 1,
                                s_gfx.w, s_gfx.h, &w, &h);
                }
                if (smooth && native_w > 0 && native_h > 0 &&
                    native_w <= P4_CONFIG_IMGDEC_MAX_W &&
                    native_h <= P4_CONFIG_IMGDEC_MAX_H) {
                    /* Decode at native size, then scale with the ONE bilinear
                     * sampler. The native buffer stays inside the decoder's
                     * own bounded cap. */
                    dw = native_w;
                    dh = native_h;
                }
                if (!imgdec_decode_scaled(buf, got, dw, dh, &imd)) {
                    shell_transcript_appendf_ansi(SH_ERR "gfx image: decode failed (%s)\n" SH_RST, argv[base]);
                    heap_caps_free(buf);
                    batch_set_errorlevel(1);
                    return false;
                }
                heap_caps_free(buf);
                {
                    /* Point a surface at the decoded buffer (no second copy). */
                    gfx_surface_t dec = { .px = imd.pixels, .w = imd.width, .h = imd.height };

                    if (smooth) {
                        gfx_surface_blit_scaled_smooth(&s_gfx, &dec, x, y, w, h,
                                                       false, 0);
                    } else {
                        gfx_surface_blit(&s_gfx, &dec, x, y, false, 0);
                    }
                }
                imgdec_free(&imd);
                batch_set_errorlevel(0);
                return true;
            }
        }
        if (!gfx_bmp_parse_header_ex(buf, got, &info, GFX_IMAGE_MAX_W, GFX_IMAGE_MAX_H)) {
            shell_transcript_appendf_ansi(SH_ERR "gfx image: not a 24/32-bit BMP, or a PNG/JPEG that is malformed or exceeds the %dx%d decode cap (%s)\n" SH_RST,
                                          P4_CONFIG_IMGDEC_MAX_W, P4_CONFIG_IMGDEC_MAX_H,
                                          argv[base]);
            heap_caps_free(buf);
            batch_set_errorlevel(1);
            return false;
        }
        if (w < 1 || h < 1) {
            gfx_bmp_fit(info.w, info.h, s_gfx.w, s_gfx.h, &w, &h);
        }
        {
            /* `/smooth` decodes at native size (still inside the bounded
             * image allocator) and scales through the ONE bilinear sampler;
             * the default path keeps its exact byte-for-byte nearest decode. */
            int dw = w;
            int dh = h;

            if (smooth && info.w <= GFX_IMAGE_MAX_W && info.h <= GFX_IMAGE_MAX_H) {
                dw = info.w;
                dh = info.h;
            }
            if (!gfx_bmp_decode_scaled_565(buf, got, &info, dw, dh, &img)) {
                shell_transcript_appendf_ansi(SH_ERR "gfx image: decode failed (%s)\n" SH_RST, argv[base]);
                heap_caps_free(buf);
                batch_set_errorlevel(1);
                return false;
            }
        }
        heap_caps_free(buf);
        if (smooth) {
            gfx_surface_blit_scaled_smooth(&s_gfx, &img, x, y, w, h, false, 0);
        } else {
            gfx_surface_blit(&s_gfx, &img, x, y, false, 0);
        }
        gfx_surface_free(&img);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "free")) {
        /* gfx free <slot> */
        int slot;
        char *end = NULL;

        if (argc != 3) {
            shell_transcript_appendf_ansi(SH_ERR "gfx free: usage: gfx free <slot 0..%d>\n" SH_RST,
                                          GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        slot = (int)strtol(argv[2], &end, 10);
        if (end == argv[2] || *end != '\0' || slot < 0 || slot >= GFX_SPR_SLOTS) {
            shell_transcript_appendf_ansi(SH_ERR "gfx free: bad slot '%s' (0..%d)\n" SH_RST,
                                          argv[2], GFX_SPR_SLOTS - 1);
            batch_set_errorlevel(2);
            return false;
        }
        gfx_surface_free(&s_gfx_spr[slot]);
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "slots")) {
        /* gfx slots: list live sprite slots (batch `for /f`-friendly). */
        int i;

        for (i = 0; i < GFX_SPR_SLOTS; i++) {
            if (s_gfx_spr[i].px != NULL) {
                shell_transcript_appendf("gfx.slot: %d %dx%d\n",
                                         i, s_gfx_spr[i].w, s_gfx_spr[i].h);
            }
        }
        batch_set_errorlevel(0);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[1], "tile")) {
        /* gfx tile create|set|draw|free|list - named sprite-sheet maps with
         * per-tile flags and ascending-z draw order. Pure raster work; every
         * stamp goes through gfx_surface_blit_atlas(). */
        if (!gfx_toolkit_ensure()) {
            shell_transcript_appendf_ansi(SH_ERR "gfx tile: out of memory (descriptor tables)\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        if (argc < 3) {
            shell_transcript_appendf_ansi(SH_ERR "gfx tile: usage: gfx tile create|set|draw|free|list <args>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        if (shell_text_equals_ignore_case(argv[2], "create")) {
            /* gfx tile create <map> <name> <sheet> <cols> <rows> <cw> <ch>
             *                 [/t:<color>] [/z:<layer>] */
            int map;
            int sheet;
            int cols;
            int rows;
            int cw;
            int ch;
            int z = 0;
            bool use_t = false;
            uint16_t tcolor = 0;
            char *end = NULL;

            if (argc < 9 || argc > 11) {
                shell_transcript_appendf_ansi(SH_ERR "gfx tile create: usage: gfx tile create <map 0..%d> <name> <sheet 0..%d> <cols> <rows> <cw> <ch> [/t:<color>] [/z:<layer>]\n" SH_RST,
                                              GFX_TILEMAP_SLOTS - 1, GFX_SPR_SLOTS - 1);
                batch_set_errorlevel(2);
                return false;
            }
            map = (int)strtol(argv[3], &end, 10);
            if (end == argv[3] || *end != '\0' || map < 0 || map >= GFX_TILEMAP_SLOTS) {
                shell_transcript_appendf_ansi(SH_ERR "gfx tile create: bad map '%s'\n" SH_RST, argv[3]);
                batch_set_errorlevel(2);
                return false;
            }
            end = NULL;
            sheet = (int)strtol(argv[5], &end, 10);
            if (end == argv[5] || *end != '\0' || sheet < 0 || sheet >= GFX_SPR_SLOTS ||
                s_gfx_spr[sheet].px == NULL) {
                shell_transcript_appendf_ansi(SH_ERR "gfx tile create: bad/empty sheet '%s' (gfx load first)\n" SH_RST, argv[5]);
                batch_set_errorlevel(2);
                return false;
            }
            cols = atoi(argv[6]);
            rows = atoi(argv[7]);
            cw = atoi(argv[8]);
            ch = atoi(argv[9]);
            for (int i = 10; i < argc; i++) {
                if (strncasecmp(argv[i], "/t:", 3) == 0) {
                    use_t = true;
                    tcolor = gfx_color_arg(argv[i] + 3, 0x0000);
                } else if (strncasecmp(argv[i], "/z:", 3) == 0) {
                    z = atoi(argv[i] + 3);
                } else {
                    shell_transcript_appendf_ansi(SH_ERR "gfx tile create: unknown option %s\n" SH_RST, argv[i]);
                    batch_set_errorlevel(2);
                    return false;
                }
            }
            gfx_tilemap_free(&s_gfx_tilemaps[map]);
            if (!gfx_tilemap_create(&s_gfx_tilemaps[map], argv[4], &s_gfx_spr[sheet],
                                    cols, rows, cw, ch, z, use_t, tcolor)) {
                shell_transcript_appendf_ansi(SH_ERR "gfx tile create: bad grid or out of memory (max %dx%d cells of %dx%d)\n" SH_RST,
                                              GFX_TILEMAP_MAX_COLS, GFX_TILEMAP_MAX_ROWS,
                                              GFX_TILEMAP_MAX_CELL, GFX_TILEMAP_MAX_CELL);
                batch_set_errorlevel(1);
                return false;
            }
            shell_transcript_appendf("gfx: tilemap %d '%s' %dx%d of %dx%d z=%d\n",
                                     map, s_gfx_tilemaps[map].name, cols, rows, cw, ch, z);
            batch_set_errorlevel(0);
            return true;
        }
        if (shell_text_equals_ignore_case(argv[2], "set")) {
            /* gfx tile set <map> <col> <row> <idx> [/f:<h|v|r|-...>] */
            int map;
            int index;
            unsigned flags = 0;
            char *end = NULL;

            if (argc < 7 || argc > 8) {
                shell_transcript_appendf_ansi(SH_ERR "gfx tile set: usage: gfx tile set <map> <col> <row> <idx> [/f:<h|v|r|-...>]\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            map = (int)strtol(argv[3], &end, 10);
            if (end == argv[3] || *end != '\0' || map < 0 || map >= GFX_TILEMAP_SLOTS ||
                s_gfx_tilemaps[map].cells == NULL) {
                shell_transcript_appendf_ansi(SH_ERR "gfx tile set: bad/empty map '%s' (gfx tile create first)\n" SH_RST, argv[3]);
                batch_set_errorlevel(2);
                return false;
            }
            index = atoi(argv[6]);
            if (argc > 7) {
                if (strncasecmp(argv[7], "/f:", 3) != 0) {
                    shell_transcript_appendf_ansi(SH_ERR "gfx tile set: bad flag '%s' (want /f:<h|v|r|->)\n" SH_RST, argv[7]);
                    batch_set_errorlevel(2);
                    return false;
                }
                for (const char *f = argv[7] + 3; *f != '\0'; f++) {
                    if (*f == 'h' || *f == 'H') flags |= GFX_TILE_FLIP_X;
                    else if (*f == 'v' || *f == 'V') flags |= GFX_TILE_FLIP_Y;
                    else if (*f == 'r' || *f == 'R') flags |= GFX_TILE_ROT90;
                    else if (*f == '-') flags |= GFX_TILE_HIDDEN;
                    else {
                        shell_transcript_appendf_ansi(SH_ERR "gfx tile set: unknown tile flag '%c'\n" SH_RST, *f);
                        batch_set_errorlevel(2);
                        return false;
                    }
                }
            }
            if (!gfx_tilemap_set(&s_gfx_tilemaps[map], atoi(argv[4]), atoi(argv[5]),
                                 index, flags)) {
                shell_transcript_appendf_ansi(SH_ERR "gfx tile set: bad cell or tile index\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            shell_transcript_appendf("gfx: tilemap %d cell %s,%s idx=%d flags=0x%02X\n",
                                     map, argv[4], argv[5], index, flags);
            batch_set_errorlevel(0);
            return true;
        }
        if (shell_text_equals_ignore_case(argv[2], "draw")) {
            /* gfx tile draw <x> <y> [map ...] - no maps draws all by z. */
            gfx_tilemap_t *maps[GFX_TILEMAP_SLOTS];
            int count = 0;

            if (argc < 5) {
                shell_transcript_appendf_ansi(SH_ERR "gfx tile draw: usage: gfx tile draw <x> <y> [map ...]\n" SH_RST);
                batch_set_errorlevel(2);
                return false;
            }
            for (int i = 5; i < argc; i++) {
                int map;
                char *end = NULL;

                map = (int)strtol(argv[i], &end, 10);
                if (end == argv[i] || *end != '\0' || map < 0 || map >= GFX_TILEMAP_SLOTS ||
                    s_gfx_tilemaps[map].cells == NULL) {
                    shell_transcript_appendf_ansi(SH_ERR "gfx tile draw: bad/empty map '%s'\n" SH_RST, argv[i]);
                    batch_set_errorlevel(2);
                    return false;
                }
                maps[count++] = &s_gfx_tilemaps[map];
            }
            if (count == 0) {
                for (int i = 0; i < GFX_TILEMAP_SLOTS; i++) {
                    if (s_gfx_tilemaps[i].cells != NULL) maps[count++] = &s_gfx_tilemaps[i];
                }
            }
            gfx_tilemap_draw_all(maps, count, &s_gfx, atoi(argv[3]), atoi(argv[4]));
            batch_set_errorlevel(0);
            return true;
        }
        if (shell_text_equals_ignore_case(argv[2], "free")) {
            int map;
            char *end = NULL;

            if (argc != 4) {
                shell_transcript_appendf_ansi(SH_ERR "gfx tile free: usage: gfx tile free <map 0..%d>\n" SH_RST,
                                              GFX_TILEMAP_SLOTS - 1);
                batch_set_errorlevel(2);
                return false;
            }
            map = (int)strtol(argv[3], &end, 10);
            if (end == argv[3] || *end != '\0' || map < 0 || map >= GFX_TILEMAP_SLOTS) {
                shell_transcript_appendf_ansi(SH_ERR "gfx tile free: bad map '%s'\n" SH_RST, argv[3]);
                batch_set_errorlevel(2);
                return false;
            }
            gfx_tilemap_free(&s_gfx_tilemaps[map]);
            batch_set_errorlevel(0);
            return true;
        }
        if (shell_text_equals_ignore_case(argv[2], "list")) {
            for (int i = 0; i < GFX_TILEMAP_SLOTS; i++) {
                if (s_gfx_tilemaps[i].cells != NULL) {
                    shell_transcript_appendf("gfx.tilemap: %d %s %dx%d %dx%d z=%d\n",
                                             i, s_gfx_tilemaps[i].name,
                                             s_gfx_tilemaps[i].cols,
                                             s_gfx_tilemaps[i].rows,
                                             s_gfx_tilemaps[i].cell_w,
                                             s_gfx_tilemaps[i].cell_h,
                                             s_gfx_tilemaps[i].z);
                }
            }
            batch_set_errorlevel(0);
            return true;
        }
        shell_transcript_appendf_ansi(SH_ERR "gfx tile: unknown option %s\n" SH_RST, argv[2]);
        batch_set_errorlevel(2);
        return false;
    }

    if (shell_text_equals_ignore_case(argv[1], "particles")) {
        /* gfx particles seed|emit|step|draw|clear - bounded deterministic
         * pool; draws through the existing pixel/blend primitives. */
        if (argc < 3) {
            shell_transcript_appendf_ansi(SH_ERR "gfx particles: usage: gfx particles seed|emit|step|draw|clear <args>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        if (shell_text_equals_ignore_case(argv[2], "seed")) {
            char *end = NULL;
            unsigned long seed;

            if (argc != 4) {
                shell_transcript_append_text("gfx particles seed: usage: gfx particles seed <uint32>\n");
                batch_set_errorlevel(2);
                return false;
            }
            seed = strtoul(argv[3], &end, 0);
            if (end == argv[3] || *end != '\0') {
                shell_transcript_appendf_ansi(SH_ERR "gfx particles seed: bad seed '%s'\n" SH_RST, argv[3]);
                batch_set_errorlevel(2);
                return false;
            }
            s_gfx_particle_seed = (uint32_t)seed;
            if (particles_ensure() == NULL) {
                shell_transcript_appendf_ansi(SH_ERR "gfx particles: out of memory\n" SH_RST);
                batch_set_errorlevel(1);
                return false;
            }
            gfx_emitter_reset(s_gfx_particles, s_gfx_particle_seed);
            shell_transcript_appendf("gfx: particle seed %u\n", (unsigned)s_gfx_particle_seed);
            batch_set_errorlevel(0);
            return true;
        }
        if (shell_text_equals_ignore_case(argv[2], "emit")) {
            int n;
            int spread = 4;

            if (argc < 6 || argc > 8) {
                shell_transcript_append_text("gfx particles emit: usage: gfx particles emit <n> <x> <y> [spread] [color]\n");
                batch_set_errorlevel(2);
                return false;
            }
            n = atoi(argv[3]);
            if (argc > 6) spread = atoi(argv[6]);
            if (n < 1 || n > GFX_PARTICLE_MAX || spread < 0) {
                shell_transcript_appendf_ansi(SH_ERR "gfx particles emit: bad count/spread (1..%d)\n" SH_RST, GFX_PARTICLE_MAX);
                batch_set_errorlevel(2);
                return false;
            }
            if (particles_ensure() == NULL) {
                shell_transcript_appendf_ansi(SH_ERR "gfx particles: out of memory\n" SH_RST);
                batch_set_errorlevel(1);
                return false;
            }
            n = gfx_emitter_emit(s_gfx_particles, n, atoi(argv[4]), atoi(argv[5]),
                                 spread, argc > 7 ? gfx_color_arg(argv[7], 0xFFFF) : 0xFFFF,
                                 24);
            shell_transcript_appendf("gfx: particles emitted %d (live %d)\n",
                                     n, gfx_emitter_live(s_gfx_particles));
            batch_set_errorlevel(0);
            return true;
        }
        if (shell_text_equals_ignore_case(argv[2], "step")) {
            int ticks = (argc > 3) ? atoi(argv[3]) : 1;
            int live;

            if (argc > 4 || ticks < 1 || ticks > 64) {
                shell_transcript_append_text("gfx particles step: usage: gfx particles step [ticks 1..64]\n");
                batch_set_errorlevel(2);
                return false;
            }
            if (particles_ensure() == NULL) {
                shell_transcript_appendf_ansi(SH_ERR "gfx particles: out of memory\n" SH_RST);
                batch_set_errorlevel(1);
                return false;
            }
            live = gfx_emitter_step(s_gfx_particles, ticks, GFX_PARTICLE_GRAVITY);
            shell_transcript_appendf("gfx: particles live %d\n", live);
            batch_set_errorlevel(0);
            return true;
        }
        if (shell_text_equals_ignore_case(argv[2], "draw")) {
            if (argc > 5) {
                shell_transcript_append_text("gfx particles draw: usage: gfx particles draw [x] [y]\n");
                batch_set_errorlevel(2);
                return false;
            }
            if (particles_ensure() == NULL) {
                shell_transcript_appendf_ansi(SH_ERR "gfx particles: out of memory\n" SH_RST);
                batch_set_errorlevel(1);
                return false;
            }
            gfx_emitter_draw(s_gfx_particles, &s_gfx,
                             argc > 3 ? atoi(argv[3]) : 0,
                             argc > 4 ? atoi(argv[4]) : 0);
            batch_set_errorlevel(0);
            return true;
        }
        if (shell_text_equals_ignore_case(argv[2], "clear")) {
            if (particles_ensure() == NULL) {
                shell_transcript_appendf_ansi(SH_ERR "gfx particles: out of memory\n" SH_RST);
                batch_set_errorlevel(1);
                return false;
            }
            gfx_emitter_reset(s_gfx_particles, s_gfx_particle_seed);
            batch_set_errorlevel(0);
            return true;
        }
        shell_transcript_appendf_ansi(SH_ERR "gfx particles: unknown option %s\n" SH_RST, argv[2]);
        batch_set_errorlevel(2);
        return false;
    }

    if (shell_text_equals_ignore_case(argv[1], "layer")) {
        /* gfx layer bind|dirty|present|visible - per-layer alpha and dirty
         * rect over borrowed sprite surfaces, composed with the one path. */
        if (!gfx_toolkit_ensure()) {
            shell_transcript_appendf_ansi(SH_ERR "gfx layer: out of memory (descriptor tables)\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        if (argc < 3) {
            shell_transcript_appendf_ansi(SH_ERR "gfx layer: usage: gfx layer bind|dirty|present|visible <args>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        if (shell_text_equals_ignore_case(argv[2], "bind")) {
            /* gfx layer bind <layer> <sheet> <name> <x> <y> <alpha> [/z:<n>] */
            int layer;
            int sheet;
            int alpha;
            int z = 0;
            char *end = NULL;

            if (argc < 9 || argc > 10) {
                shell_transcript_appendf_ansi(SH_ERR "gfx layer bind: usage: gfx layer bind <layer 0..%d> <sheet 0..%d> <name> <x> <y> <alpha 0..256> [/z:<n>]\n" SH_RST,
                                              GFX_LAYER_SLOTS - 1, GFX_SPR_SLOTS - 1);
                batch_set_errorlevel(2);
                return false;
            }
            layer = (int)strtol(argv[3], &end, 10);
            if (end == argv[3] || *end != '\0' || layer < 0 || layer >= GFX_LAYER_SLOTS) {
                shell_transcript_appendf_ansi(SH_ERR "gfx layer bind: bad layer '%s'\n" SH_RST, argv[3]);
                batch_set_errorlevel(2);
                return false;
            }
            end = NULL;
            sheet = (int)strtol(argv[4], &end, 10);
            if (end == argv[4] || *end != '\0' || sheet < 0 || sheet >= GFX_SPR_SLOTS ||
                s_gfx_spr[sheet].px == NULL) {
                shell_transcript_appendf_ansi(SH_ERR "gfx layer bind: bad/empty sheet '%s' (gfx load first)\n" SH_RST, argv[4]);
                batch_set_errorlevel(2);
                return false;
            }
            alpha = atoi(argv[8]);
            if (alpha < 0 || alpha > 256) {
                shell_transcript_appendf_ansi(SH_ERR "gfx layer bind: bad alpha '%s' (0..256)\n" SH_RST, argv[8]);
                batch_set_errorlevel(2);
                return false;
            }
            if (argc > 9) {
                if (strncasecmp(argv[9], "/z:", 3) != 0) {
                    shell_transcript_appendf_ansi(SH_ERR "gfx layer bind: unknown option %s\n" SH_RST, argv[9]);
                    batch_set_errorlevel(2);
                    return false;
                }
                z = atoi(argv[9] + 3);
            }
            gfx_layer_bind(&s_gfx_layers[layer], argv[5], &s_gfx_spr[sheet],
                           atoi(argv[6]), atoi(argv[7]), (unsigned)alpha, z);
            shell_transcript_appendf("gfx: layer %d '%s' %dx%d alpha=%d z=%d\n",
                                     layer, s_gfx_layers[layer].name,
                                     s_gfx_spr[sheet].w, s_gfx_spr[sheet].h, alpha, z);
            batch_set_errorlevel(0);
            return true;
        }
        if (shell_text_equals_ignore_case(argv[2], "dirty")) {
            int layer;
            char *end = NULL;

            if (argc != 4 && argc != 8) {
                shell_transcript_append_text("gfx layer dirty: usage: gfx layer dirty <layer> [x y w h]\n");
                batch_set_errorlevel(2);
                return false;
            }
            layer = (int)strtol(argv[3], &end, 10);
            if (end == argv[3] || *end != '\0' || layer < 0 || layer >= GFX_LAYER_SLOTS ||
                s_gfx_layers[layer].surface == NULL) {
                shell_transcript_appendf_ansi(SH_ERR "gfx layer dirty: bad/unbound layer '%s'\n" SH_RST, argv[3]);
                batch_set_errorlevel(2);
                return false;
            }
            if (!gfx_layer_mark_dirty(&s_gfx_layers[layer],
                                      argc > 4 ? atoi(argv[4]) : 0,
                                      argc > 4 ? atoi(argv[5]) : 0,
                                      argc > 4 ? atoi(argv[6]) : 0,
                                      argc > 4 ? atoi(argv[7]) : 0)) {
                shell_transcript_append_text("gfx layer dirty: empty rectangle\n");
                batch_set_errorlevel(2);
                return false;
            }
            batch_set_errorlevel(0);
            return true;
        }
        if (shell_text_equals_ignore_case(argv[2], "present")) {
            if (argc == 3 || (argc == 4 && shell_text_equals_ignore_case(argv[3], "all"))) {
                gfx_layer_t *layers[GFX_LAYER_SLOTS];
                int count = 0;

                for (int i = 0; i < GFX_LAYER_SLOTS; i++) {
                    if (s_gfx_layers[i].surface != NULL) layers[count++] = &s_gfx_layers[i];
                }
                gfx_layer_present_all(&s_gfx, layers, count);
            } else if (argc == 4) {
                int layer;
                char *end = NULL;

                layer = (int)strtol(argv[3], &end, 10);
                if (end == argv[3] || *end != '\0' || layer < 0 || layer >= GFX_LAYER_SLOTS) {
                    shell_transcript_appendf_ansi(SH_ERR "gfx layer present: bad layer '%s'\n" SH_RST, argv[3]);
                    batch_set_errorlevel(2);
                    return false;
                }
                gfx_layer_present(&s_gfx, &s_gfx_layers[layer]);
            } else {
                shell_transcript_append_text("gfx layer present: usage: gfx layer present [all|<layer>]\n");
                batch_set_errorlevel(2);
                return false;
            }
            batch_set_errorlevel(0);
            return true;
        }
        if (shell_text_equals_ignore_case(argv[2], "visible")) {
            int layer;
            char *end = NULL;

            if (argc != 5) {
                shell_transcript_append_text("gfx layer visible: usage: gfx layer visible <layer> <on|off>\n");
                batch_set_errorlevel(2);
                return false;
            }
            layer = (int)strtol(argv[3], &end, 10);
            if (end == argv[3] || *end != '\0' || layer < 0 || layer >= GFX_LAYER_SLOTS) {
                shell_transcript_appendf_ansi(SH_ERR "gfx layer visible: bad layer '%s'\n" SH_RST, argv[3]);
                batch_set_errorlevel(2);
                return false;
            }
            if (shell_text_equals_ignore_case(argv[4], "on")) s_gfx_layers[layer].visible = true;
            else if (shell_text_equals_ignore_case(argv[4], "off")) s_gfx_layers[layer].visible = false;
            else {
                shell_transcript_appendf_ansi(SH_ERR "gfx layer visible: bad value '%s' (on|off)\n" SH_RST, argv[4]);
                batch_set_errorlevel(2);
                return false;
            }
            batch_set_errorlevel(0);
            return true;
        }
        shell_transcript_appendf_ansi(SH_ERR "gfx layer: unknown option %s\n" SH_RST, argv[2]);
        batch_set_errorlevel(2);
        return false;
    }

    if (shell_text_equals_ignore_case(argv[1], "save")) {
        /* gfx save <path>: write the canvas as a 24-bit BMP (same layout
         * `screenshot <file>` produces: headers via the shared
         * screenshot_write_bmp_headers, rows bottom-up). Same guarded
         * session + free-space precheck + partial-remove discipline as
         * the screenshot SD path. */
        char resolved[P4_CONFIG_SD_PATH_BYTES];
        shell_sd_session_t session;
        FILE *f = NULL;
        uint8_t headers[54];
        uint8_t *row_buf = NULL;
        uint32_t row_bytes;
        bool write_ok = true;
        int32_t y;

        if (!gfx_require_foreground()) return false;
        if (!gfx_require_open()) return false;
        if (argc != 3) {
            shell_transcript_appendf_ansi(SH_ERR "gfx save: usage: gfx save <path>\n" SH_RST);
            batch_set_errorlevel(2);
            return false;
        }
        if (shell_fs_resolve_path(argv[2], resolved, sizeof(resolved)) != ESP_OK) {
            shell_transcript_appendf_ansi(SH_ERR "gfx save: invalid path %s\n" SH_RST, argv[2]);
            batch_set_errorlevel(2);
            return false;
        }
        if (shell_sd_begin(&session) != ESP_OK) {
            shell_transcript_appendf_ansi(SH_ERR "gfx save: SD card not present\n" SH_RST);
            batch_set_errorlevel(1);
            return false;
        }
        {
            uint64_t needed = 54 + (uint64_t)s_gfx.w * (uint64_t)s_gfx.h * 3;
            uint64_t reclaim = storage_get_file_size(resolved);

            if (!storage_check_free_space(needed, reclaim, "gfx save")) {
                shell_sd_end(&session, "gfx save");
                batch_set_errorlevel(1);
                return false;
            }
        }
        f = fopen(resolved, "wb");
        if (f == NULL) {
            shell_transcript_appendf_ansi(SH_ERR "gfx save: cannot create %s\n" SH_RST, resolved);
            shell_sd_end(&session, "gfx save");
            batch_set_errorlevel(1);
            return false;
        }
        screenshot_write_bmp_headers(headers, (uint32_t)s_gfx.w, (uint32_t)s_gfx.h);
        if (fwrite(headers, 1, sizeof(headers), f) != sizeof(headers)) {
            shell_transcript_appendf_ansi(SH_ERR "gfx save: failed to write BMP header\n" SH_RST);
            fclose(f);
            remove(resolved);
            shell_sd_end(&session, "gfx save");
            batch_set_errorlevel(1);
            return false;
        }
        row_bytes = (uint32_t)s_gfx.w * 3u;
        row_buf = p4heap_alloc_psram(row_bytes);
        if (row_buf == NULL) {
            shell_transcript_appendf_ansi(SH_ERR "gfx save: out of memory for row buffer\n" SH_RST);
            fclose(f);
            remove(resolved);
            shell_sd_end(&session, "gfx save");
            batch_set_errorlevel(1);
            return false;
        }
        for (y = s_gfx.h - 1; y >= 0; y--) {
            gfx_565_to_888_row(row_buf,
                               &s_gfx.px[(size_t)y * (size_t)s_gfx.w],
                               s_gfx.w);
            if (fwrite(row_buf, 1, row_bytes, f) != row_bytes) {
                write_ok = false;
                break;
            }
        }
        heap_caps_free(row_buf);
        fclose(f);
        shell_sd_end(&session, "gfx save");
        if (!write_ok) {
            shell_transcript_appendf_ansi(SH_ERR "gfx save: write failed, removing partial file\n" SH_RST);
            remove(resolved);
            batch_set_errorlevel(1);
            return false;
        }
        shell_transcript_appendf("gfx: saved %s (%u bytes)\n", resolved,
                                 (unsigned)(54 + (uint32_t)s_gfx.w * (uint32_t)s_gfx.h * 3u));
        batch_set_errorlevel(0);
        return true;
    }

    shell_transcript_appendf_ansi(SH_ERR "gfx: unknown subcommand %s\n" SH_RST, argv[1]);
    batch_set_errorlevel(2);
    return false;
}
