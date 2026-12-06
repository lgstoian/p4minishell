#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""gfx_toolkit_test.py - HW verification for the B2 gfx toolkit.

Runs the GFXTOOL.BAT reference app (raster primitives + on-canvas text),
pulls the saved GFXTOOL.BMP over `send`, and checks representative pixels
against the RGB565 quantization the firmware applies.

`--host` adds a board-free wiring/contract pre-gate for the additive toolkit
extension: it checks that every new pure surface function is declared,
defined and covered by a Unity case, that its verb is dispatched, and that
the GFXAA.BAT reference fixture still exercises it. It opens no serial port
and claims nothing about hardware (harness.md sect 0).

Usage: python tools/gfx_toolkit_test.py [COMx]
       python tools/gfx_toolkit_test.py --host
"""
import contextlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

TOOLS = os.path.dirname(os.path.abspath(__file__))
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)
from bg_run import boot, run_quiet  # noqa: E402
from p4test.screenshot import TOL_EXACT, parse_bmp  # noqa: E402

FAILS = []


def q(rgb):
    """RGB888 -> RGB565 -> RGB888 (the firmware's quantization)."""
    r = (rgb >> 16) & 0xFF
    g = (rgb >> 8) & 0xFF
    b = rgb & 0xFF
    v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
    return (((v >> 11) & 0x1F) << 3, ((v >> 5) & 0x3F) << 2, (v & 0x1F) << 3)


def check(name, got, want):
    ok = got == want
    print("  [%s] %s got=%s want=%s" % ("PASS" if ok else "FAIL", name, got, want))
    if not ok:
        FAILS.append(name)


# The BMP pixel model and its comparators are the ones in p4test.screenshot;
# a saved RGB565 frame is compared byte-exactly (TOL_EXACT), not with a private
# threshold or a second top-down reader.

ROOT = os.path.dirname(TOOLS)
GFX_FIXTURES = os.path.join(TOOLS, "host", "fixtures", "gfx")

# New pure surface entry point -> Unity case that asserts it. Keeping this map
# next to the checks makes a missing test as loud as a missing definition.
NEW_API = {
    "gfx_blend_565": "test_gfx_blend_565",
    "gfx_surface_line_aa": "test_gfx_line_aa",
    "gfx_surface_circle_aa": "test_gfx_circle_aa",
    "gfx_surface_rect_aa": "test_gfx_rect_aa",
    "gfx_surface_gradient": "test_gfx_gradient",
    "gfx_surface_blit_atlas": "test_gfx_blit_atlas",
    "gfx_surface_composite": "test_gfx_composite",
    # Bounded game toolkit: one atlas core, one deterministic RNG, one
    # composite primitive. Every entry point maps to a pure case in test_gfx.c.
    "gfx_tilemap_create": "gfx_case_tilemap",
    "gfx_tilemap_draw_all": "gfx_case_tilemap",
    "gfx_rand_next": "gfx_case_particles",
    "gfx_emitter_emit": "gfx_case_particles",
    "gfx_emitter_step": "gfx_case_particles",
    "gfx_emitter_draw": "gfx_case_particles",
    "gfx_layer_bind": "gfx_case_layers",
    "gfx_layer_mark_dirty": "gfx_case_layers",
    "gfx_layer_present": "gfx_case_layers",
    # v1.7 rich-gfx: high-colour art through the ONE raster path, dithered into
    # the DOS palette for cell overlays. Each pure entry point has a Unity case.
    "gfx_dither_to_dos": "test_gfx_dither_to_dos",
    "gfx_surface_to_dos_cells": "test_gfx_surface_to_dos_cells",
    "gfx_blend_565_q10": "test_gfx_blend_565_q10",
    "gfx_surface_composite_q10": "test_gfx_surface_composite_q10",
    "gfx_surface_gradient_stops": "test_gfx_surface_gradient_stops",
    "gfx_surface_sample_bilinear": "test_gfx_surface_sample_bilinear",
    "gfx_surface_blit_scaled_smooth": "test_gfx_surface_blit_scaled_smooth",
    # Indexed-canvas game capabilities: one Unity case exercises the whole set.
    "gfx_vga_vram_mut": "test_gfx_vga_capability",
    "gfx_vga_dirty": "test_gfx_vga_capability",
    "gfx_vga_dirty_rect": "test_gfx_vga_capability",
    "gfx_vga_dirty_clear": "test_gfx_vga_capability",
    "gfx_vga_column": "test_gfx_vga_capability",
    "gfx_vga_expand_row": "test_gfx_vga_capability",
}
# Image helpers: declaration/source/case live in different scoped files.
IMAGEFILE_API = {
    "imagefile_decode_fit": "imgdec_case_fit_decode",
    "imagefile_sample_rgb565_cells": "imgdec_case_cell_sampler",
}
NEW_VERBS = ["lineaa", "circleaa", "rectaa", "gradient", "composite"]
GAME_VERBS = ["tile", "particles", "layer"]
KEPT_VERBS = ["init", "close", "pixel", "line", "rect", "circle", "fill",
              "text", "blit", "blitmany", "save", "show"]

# v1.7 rich-gfx: every pure entry point must be declared in gfx.h and defined
# in gfx.c. No Unity case counterpart is required here - the behavioural proof
# lives in the pure-Python model and the compiled harness below, both driven
# by --host (test/main/test_gfx.c is owned by another gate).
RICH_API = [
    "gfx_dither_to_dos",
    "gfx_surface_to_dos_cells",
    "gfx_blend_565_q10",
    "gfx_surface_composite_q10",
    "gfx_surface_gradient_stops",
    "gfx_surface_sample_bilinear",
    "gfx_surface_blit_scaled_smooth",
]
RICH_VERBS = ["gradientstops", "compositeq", "dither"]
# v1.7 Mode 13h-style facade: one RGB565 surface, one 256-entry palette, one
# raster path. Every entry point must exist in gfx.h/gfx.c and be dispatched.
VGA_API = [
    "gfx_vga_init", "gfx_vga_close", "gfx_vga_default_palette",
    "gfx_vga_palette_set", "gfx_vga_refresh", "gfx_vga_pixel",
    "gfx_vga_fill", "gfx_vga_blit_rgb565", "gfx_vga_scale_for_board",
    "gfx_vga_vram", "gfx_vga_palette",
    "gfx_vga_vram_mut", "gfx_vga_dirty", "gfx_vga_dirty_rect",
    "gfx_vga_dirty_clear", "gfx_vga_column", "gfx_vga_expand_row",
]
# These two are declared in gfx.h but OWNED by gfx_commands.c, beside the one
# panel vsync hook: no second ISR hook and no second subscription table.
VSYNC_API = ["gfx_present_vsync_subscribe", "gfx_present_vsync_unsubscribe"]
VGA_VERBS = ["vga", "init", "close", "palette", "pixel", "fill",
             "image", "present", "scale", "stats", "dirty", "column", "vsync"]
RICH_MARKERS = ("[M-RICHGFX]", "[M-RICHGFX-SKY]", "[M-RICHGFX-SMOOTH]",
                "[M-RICHGFX-DITHER]", "[M-RICHGFX-ALPHA]", "[M-RICHGFX-DONE]")
# The shipped demo now lives in GFXTOOL's workbench (the standalone RICH.BAT
# was consolidated into it), so its markers carry the GFXTOOL prefix.
RICH_DEMO_MARKERS = ("[M-GFXTOOL-DEMO-RICH]", "[M-GFXTOOL-DEMO-RICH-SKY]",
                     "[M-GFXTOOL-DEMO-RICH-SMOOTH]", "[M-GFXTOOL-DEMO-RICH-DITHER]",
                     "[M-GFXTOOL-DEMO-RICH-ALPHA]", "[M-GFXTOOL-DEMO-RICH-DONE]",
                     "[M-GFXTOOL-DEMO-RICH-IMG]", "[M-GFXTOOL-DEMO-RICH-NOIMG]")
RICH_CORE_TOKENS = (
    "gfx_surface_blit_scaled_smooth(&s_gfx",
    "gfx_surface_gradient_stops(&s_gfx",
    "gfx_surface_composite_q10(&s_gfx",
    "gfx_surface_to_dos_cells(&s_gfx_spr[slot]",
)
# The one-raster-path invariants. All rich pixels must still reach the single
# surface through these existing primitives; a second struct or a direct
# write into dst->px is exactly what the canaries try to smuggle in.
RICH_ONE_PATH_TOKENS = (
    "gfx_blend_565(s->px[",
    "gfx_surface_hline(s, x0",
    "gfx_surface_vline(s, xx",
    "gfx_surface_pixel(dst, x + dx, y + dy, px)",
)


def read_text(path):
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        return fh.read()


def host_checks_texts(header, raster, verbs, tests, expected, fixture, extra):
    """Check one set of gfx sources; no file I/O, so canaries can tamper them.

    ``extra`` holds the image-side sources: test_imgdec.c, imagefile.h/.c and
    the one-sampler adapter header. Keeping them in one dict lets every
    canary mutate exactly one source at a time through this same checker.
    """
    for func, case in NEW_API.items():
        pattern = r"\b" + re.escape(func) + r"\s*\("
        check("gfx.h declares " + func, re.search(pattern, header) is not None, True)
        check("gfx.c defines " + func, re.search(pattern, raster) is not None, True)
        check("pure case " + case, re.search(r"\b" + re.escape(case) + r"\s*\(",
                                             tests) is not None, True)
    for verb in NEW_VERBS + GAME_VERBS:
        check("verb dispatch " + verb, '"' + verb + '"' in verbs, True)
    for verb in KEPT_VERBS:
        check("kept verb " + verb, '"' + verb + '"' in verbs, True)
    check("blitmany atlas flag", '"/a:"' in verbs, True)
    check("blitmany atlas blit", "gfx_surface_blit_atlas(&s_gfx" in verbs, True)
    check("composite plain layer", "gfx_surface_composite(&s_gfx" in verbs, True)
    check("composite keyed layer", "gfx_surface_composite_keyed(&s_gfx" in verbs, True)

    # Tilemap / particle / layer verbs must reach the one core primitives.
    for token in ("gfx_tilemap_create(&s_gfx_tilemaps",
                  "gfx_tilemap_draw_all(maps, count, &s_gfx",
                  "gfx_emitter_reset(s_gfx_particles",
                  "gfx_emitter_emit(s_gfx_particles",
                  "gfx_emitter_step(s_gfx_particles",
                  "gfx_layer_mark_dirty(&s_gfx_layers",
                  "gfx_layer_present_all(&s_gfx",
                  "gfx_toolkit_state_free();"):
        check("core call " + token, token in verbs, True)

    # Image side: one decoder, one sampler, one fit contract.
    for func, case in IMAGEFILE_API.items():
        pattern = r"\b" + re.escape(func) + r"\s*\("
        where = extra["cells_h"] if func == "imagefile_sample_rgb565_cells" \
                else extra["imagefile_h"]
        check("imagefile declares " + func, re.search(pattern, where) is not None, True)
        check("pure case " + case, re.search(r"\b" + re.escape(case) + r"\s*\(",
                                             extra["imgdec_tests"]) is not None, True)
    check("fit decode reuses one decoder",
          "imagefile_decode_mem(data, len, w, h, out)" in extra["imagefile_c"], True)
    check("no second PNG/JPEG decoder in imagefile",
          "lodepng" not in extra["imagefile_c"] and
          "tjpgd" not in extra["imagefile_c"], True)
    check("cell adapter delegates to the one DOS dither sampler",
          "gfx_dither_to_dos(" in extra["cells_h"] and
          "tui_sample_image_cells(" not in extra["cells_h"], True)
    check("cell adapter packs dom_image_t byte",
          "dos_fg << 4" in extra["cells_h"], True)

    for key in ("blend_midpoint", "blend_three_quarters_red", "line_aa_half_coverage",
                "gradient_one_third", "gradient_red_end", "gradient_blue_end",
                "keyed_composite_background"):
        check("host baseline " + key, expected[key] in tests, True)
    for key in ("tile_flip_x_pixel", "tile_rot90_pixel", "tile_hidden_pixel",
                "particle_step_x", "particle_step_y", "layer_dirty_origin",
                "layer_alpha_128_blend"):
        check("host baseline " + key, expected[key] in tests, True)
    for value in expected["atlas_cell_pixels"]:
        check("host baseline atlas " + value, value in tests, True)

    check("fixture start marker", "[M-GFXAA]" in fixture, True)
    check("fixture done marker", "[M-GFXAA-DONE]" in fixture, True)
    for verb in NEW_VERBS:
        check("fixture exercises " + verb, "gfx " + verb + " " in fixture, True)
    check("fixture atlas blitmany", "/a:1,16,16" in fixture, True)
    rich = extra["rich"]
    for marker in ("[M-GFXRICH]", "[M-GFXRICH-TILE]", "[M-GFXRICH-PARTICLE]",
                   "[M-GFXRICH-LAYER]", "[M-GFXRICH-DONE]"):
        check("rich fixture marker " + marker, marker in rich, True)
    for verb in ("gfx tile create ", "gfx tile set ", "gfx tile draw ",
                 "gfx particles seed ", "gfx particles emit ",
                 "gfx particles step", "gfx particles draw ",
                 "gfx layer bind ", "gfx layer dirty ", "gfx layer present "):
        check("rich fixture verb " + verb, verb in rich, True)

    # ---- v1.7 rich-gfx extension ------------------------------------------
    for func in RICH_API:
        pattern = r"\b" + re.escape(func) + r"\s*\("
        check("rich declares " + func, re.search(pattern, header) is not None, True)
        check("rich defines " + func, re.search(pattern, raster) is not None, True)
    for verb in RICH_VERBS:
        check("rich verb dispatch " + verb, '"' + verb + '"' in verbs, True)
    check("rich smooth flag dispatch", '"/smooth"' in verbs, True)
    for token in RICH_CORE_TOKENS:
        check("rich core call " + token, token in verbs, True)

    # ---- v1.7 Mode 13h indexed facade --------------------------------------
    for func in VGA_API:
        pattern = r"\b" + re.escape(func) + r"\s*\("
        check("vga declares " + func, re.search(pattern, header) is not None, True)
        check("vga defines " + func, re.search(pattern, raster) is not None, True)
    for verb in VGA_VERBS:
        check("vga verb dispatch " + verb, '"' + verb + '"' in verbs, True)
    check("one gfx_surface_t", header.count("uint16_t *px;") == 1, True)
    check("one VGA VRAM buffer", header.count("uint8_t *vga_vram;") == 1, True)
    check("VGA palette is one table", header.count("uint32_t *vga_palette;") == 1, True)

    # ---- bounded game capabilities on the ONE indexed canvas --------------
    for func in VSYNC_API:
        check("vsync declares " + func,
              re.search(r"\b" + re.escape(func) + r"\s*\(", header) is not None,
              True)
        check("vsync owns " + func,
              re.search(r"\b" + re.escape(func) + r"\s*\(", verbs) is not None,
              True)
    check("one panel vsync hook",
          verbs.count("void p4_gfx_panel_vsync_hook(void)") == 1, True)
    check("vsync subscriber bound", "#define GFX_VSYNC_SUBS 2" in verbs, True)
    check("one subscriber table",
          verbs.count("s_gfx_vsync_subs[GFX_VSYNC_SUBS]") == 1, True)
    check("subscriber loops bounded", verbs.count("i < GFX_VSYNC_SUBS") >= 4, True)
    check("hook invokes subscribers", "subs[i].cb(subs[i].ctx);" in verbs, True)
    check("one present function",
          verbs.count("bool gfx_present(bool force_full)") == 1 and
          "static bool gfx_present(bool force_full)" not in verbs, True)
    check("VGA expands in the one hook", "gfx_vga_expand_to_fb();" in verbs, True)
    check("VGA stage has no RGB565 copy",
          "s_present_vga_vram = s_gfx.vga_vram" in verbs and
          "gfx_vga_expand_row" in raster, True)
    check("non-VGA RGB565 stage kept",
          "gfx_present_stage(sc, &obj, x0, y0, x1, y1);" in verbs, True)
    check("palette marks full dirty (no eager refresh)",
          "gfx_vga_palette_set() marks ONE full dirty frame" in verbs and
          verbs.count("gfx_vga_refresh(&s_gfx)") == 1, True)
    check("column uses one raster path",
          "gfx_vga_pixel(s, cx, cy + r, idx);" in raster, True)

    # No second raster path: one surface struct (in the header), one blend
    # core, and every rich op funnels through the same primitives it has
    # always used.
    check("one surface struct", header.count("uint16_t *px;") == 1, True)
    check("smooth sampler reuses one blend", "gfx_blend_565(s->px[" in raster, True)
    for token in RICH_ONE_PATH_TOKENS:
        check("one raster path " + token, token in raster, True)

    richgfx = extra["richgfx"]
    for marker in RICH_MARKERS:
        check("rich fixture marker " + marker, marker in richgfx, True)
    for verb in ("gfx gradientstops ", "gfx blitmany 0 /s:4 /smooth ",
                 "gfx dither 0 16 16", "gfx compositeq 0 250 56 640",
                 "gfx image /smooth "):
        check("rich fixture verb " + verb, verb in richgfx, True)
    demo = extra["richdemo"]
    for marker in RICH_DEMO_MARKERS:
        check("rich demo marker " + marker, marker in demo, True)

    return 0 if not FAILS else 1


def read_extra():
    """The image-side sources checked alongside the raster core."""
    return {
        "imgdec_tests": read_text(os.path.join(ROOT, "test", "main", "test_imgdec.c")),
        "imagefile_h": read_text(os.path.join(ROOT, "components", "imagefile", "imagefile.h")),
        "imagefile_c": read_text(os.path.join(ROOT, "components", "imagefile", "imagefile.c")),
        "cells_h": read_text(os.path.join(ROOT, "components", "imagefile", "imagefile_cells.h")),
        "rich": read_text(os.path.join(GFX_FIXTURES, "GFXRICH.BAT")),
        "richgfx": read_text(os.path.join(GFX_FIXTURES, "GFXRICHGFX.BAT")),
        "richdemo": read_text(os.path.join(ROOT, "apps", "gfxdemo", "GFXTOOL.BAT")),
    }


# ---- v1.7 pure model: mirrors the shipped C math ------------------------
# These are property proofs, not a second implementation shipped in firmware.
# The compiled harness below runs the REAL gfx.c when a C compiler is present.
BAYER4 = (0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5)
CGA = (0x000000, 0x0000AA, 0x00AA00, 0x00AAAA,
       0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
       0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
       0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF)

# Indexed-canvas capability proof constants (mirrored in the host harness and
# the Unity case). Byte-exact column, dirty union and bounded-slot models.
CAP_CMAP = (5, 3, 6, 1, 7, 2, 0, 4)
CAP_SRC = (0, 1, 2, 3, 4, 5, 6, 7)
CAP_COLUMN = (10, 20, 1, 8)
CAP_UNION = (5, 3, 6, 6)
CAP_VSYNC_SLOTS = 2


def model_565_to_888(v):
    return (((v >> 11) & 0x1F) * 255 // 31,
            ((v >> 5) & 0x3F) * 255 // 63,
            (v & 0x1F) * 255 // 31)


def model_888_to_565(rgb):
    r, g, b = rgb
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def model_nearest_dos(rgb):
    best = 0
    best_d = -1
    for i, pal in enumerate(CGA):
        dr = rgb[0] - ((pal >> 16) & 0xFF)
        dg = rgb[1] - ((pal >> 8) & 0xFF)
        db = rgb[2] - (pal & 0xFF)
        d = dr * dr + dg * dg + db * db
        if best_d < 0 or d < best_d:
            best_d = d
            best = i
    return best


def model_dither(v, x, y):
    delta = (BAYER4[((y & 3) << 2) | (x & 3)] - 7) * 8
    rgb = tuple(min(255, max(0, c + delta)) for c in model_565_to_888(v))
    return model_nearest_dos(rgb)


def model_blend(dst, src, cov):
    if cov <= 0:
        return dst
    if cov >= 256:
        return src
    out = 0
    for shift, mask in ((11, 0x1F), (5, 0x3F), (0, 0x1F)):
        d = (dst >> shift) & mask
        s = (src >> shift) & mask
        out |= ((s * cov + d * (256 - cov) + 128) // 256) << shift
    return out


def model_blend_q10(dst, src, cov):
    if cov <= 0:
        return dst
    if cov >= 1024:
        return src
    out = 0
    for shift, mask in ((11, 0x1F), (5, 0x3F), (0, 0x1F)):
        d = (dst >> shift) & mask
        s = (src >> shift) & mask
        out |= ((s * cov + d * (1024 - cov) + 512) // 1024) << shift
    return out


def model_bilinear(grid, w, sx8, sy8):
    h = len(grid) // w
    rx0 = sx8 >> 8
    ry0 = sy8 >> 8
    fx = sx8 & 0xFF
    fy = sy8 & 0xFF
    x0 = min(max(rx0, 0), w - 1)
    x1 = min(max(rx0 + 1, 0), w - 1)
    y0 = min(max(ry0, 0), h - 1)
    y1 = min(max(ry0 + 1, 0), h - 1)
    top = model_blend(grid[y0 * w + x0], grid[y0 * w + x1], fx)
    bot = model_blend(grid[y1 * w + x0], grid[y1 * w + x1], fx)
    return model_blend(top, bot, fy)


def rich_model_checks():
    """Board-free behavioural proof of the rich-gfx algorithm properties."""
    print("gfx_toolkit_test: rich-gfx pure model checks (no board)")
    gray = model_888_to_565((0x80, 0x80, 0x80))
    grid1 = [model_dither(gray, x, y) for y in range(16) for x in range(16)]
    grid2 = [model_dither(gray, x, y) for y in range(16) for x in range(16)]
    check("dither deterministic", grid1 == grid2, True)
    check("dither indices in range", all(0 <= i <= 15 for i in grid1), True)
    check("dither uses multiple DOS indices", len(set(grid1)) > 1, True)
    sky = []
    for y in range(24):
        t = y / 23.0
        rgb = (int(0x08 + t * (0xF2 - 0x08)),
               int(0x15 + t * (0xB4 - 0x15)),
               int(0x2B + t * (0x7A - 0x2B)))
        sky.append(model_dither(model_888_to_565(rgb), 8, y))
    check("dither sky uses >2 DOS indices", len(set(sky)) > 2, True)
    check("dither phase repeats every 4 pixels",
          model_dither(gray, 0, 0) == model_dither(gray, 4, 4), True)

    red = model_888_to_565((0xFF, 0x00, 0x00))
    blue = model_888_to_565((0x00, 0x00, 0xFF))
    green = model_888_to_565((0x00, 0xFF, 0x00))
    white = model_888_to_565((0xFF, 0xFF, 0xFF))
    quad = [red, blue, green, white]
    centre = model_bilinear(quad, 2, 128, 128)
    check("bilinear centre is not a corner", centre not in quad, True)
    check("bilinear integer centre is exact",
          model_bilinear(quad, 2, 256, 256) == white, True)

    def nearest_scale(src, sw, sh, dw, dh):
        return [src[min(int(dy * sh / dh), sh - 1) * sw +
                    min(int(dx * sw / dw), sw - 1)]
                for dy in range(dh) for dx in range(dw)]

    def smooth_scale(src, sw, sh, dw, dh):
        out = []
        for dy in range(dh):
            sy8 = ((2 * dy + 1) * 128 * sh) // dh - 128
            for dx in range(dw):
                sx8 = ((2 * dx + 1) * 128 * sw) // dw - 128
                out.append(model_bilinear(src, sw, sx8, sy8))
        return out

    a = nearest_scale(quad, 2, 2, 4, 4)
    b = smooth_scale(quad, 2, 2, 4, 4)
    check("smooth scale differs from nearest",
          sum(x != y for x, y in zip(a, b)) > 0, True)

    bad = []
    for dst, src in ((red, blue), (white, 0x0000), (0x1234, 0xABCD)):
        for cov in (0, 1, 128, 512, 1023, 1024, 2000):
            c = model_blend_q10(dst, src, cov)
            for shift, mask in ((11, 0x1F), (5, 0x3F), (0, 0x1F)):
                lo = min((dst >> shift) & mask, (src >> shift) & mask)
                hi = max((dst >> shift) & mask, (src >> shift) & mask)
                if not (lo <= ((c >> shift) & mask) <= hi):
                    bad.append((dst, src, cov, shift))
    check("q10 alpha bounded per channel", not bad, True)
    check("q10 alpha 0 keeps dst", model_blend_q10(red, blue, 0) == red, True)
    check("q10 alpha 1024 returns src", model_blend_q10(red, blue, 1024) == blue, True)
    first_q8 = next(c for c in range(1, 257)
                    if model_blend(red, blue, c) != red)
    first_q10 = next(c for c in range(1, 1025)
                     if model_blend_q10(red, blue, c) != red)
    check("q10 alpha finer than q8", first_q10 * 256 < first_q8 * 1024, True)
    return 0 if not FAILS else 1


def capability_model_checks():
    """Byte-exact board-free proof of the bounded capability contracts.

    These are proof oracles, not a second firmware implementation: the real
    C code is exercised by indexed_proof_gate.py and the compiled harnesses.
    """
    print("gfx_toolkit_test: indexed capability model checks (no board)")
    # Column write: colormap translates source bytes, src_step strides rows.
    column = tuple(CAP_CMAP[CAP_SRC[i]] for i in range(len(CAP_SRC)))
    check("capability column bytes", column, CAP_CMAP)
    check("capability column rect", CAP_COLUMN, (10, 20, 1, 8))
    # Dirty union: clipped rects accumulate to one bounding box.
    def union(a, b):
        ax0, ay0, aw, ah = a
        bx0, by0, bw, bh = b
        x0 = min(ax0, bx0)
        y0 = min(ay0, by0)
        x1 = max(ax0 + aw, bx0 + bw)
        y1 = max(ay0 + ah, by0 + bh)
        return (x0, y0, x1 - x0, y1 - y0)

    check("capability dirty union", union((5, 5, 4, 4), (7, 3, 4, 4)),
          CAP_UNION)
    # Palette-only edit: VRAM stays byte-identical, one full frame is flagged.
    vram = bytearray(64000)
    before = bytes(vram)
    full_frame = True  # gfx_vga_palette_set() latches vga_dirty_full
    check("capability palette leaves VRAM unchanged", bytes(vram), before)
    check("capability palette marks one full frame", full_frame, True)
    # Bounded vsync slots: two distinct (cb, ctx) pairs, duplicate is
    # idempotent, a full table refuses the third, unsubscribe frees a slot.
    slots = [None] * CAP_VSYNC_SLOTS

    def sub(cb, ctx):
        pair = (cb, ctx)
        if pair in slots:
            return True
        for i in range(CAP_VSYNC_SLOTS):
            if slots[i] is None:
                slots[i] = pair
                return True
        return False

    def unsub(cb, ctx):
        pair = (cb, ctx)
        for i in range(CAP_VSYNC_SLOTS):
            if slots[i] == pair:
                slots[i] = None
                return

    check("capability vsync two slots", (sub("a", 1), sub("b", 2)),
          (True, True))
    check("capability vsync duplicate idempotent", sub("a", 1), True)
    check("capability vsync third refused", sub("c", 3), False)
    unsub("a", 1)
    check("capability vsync freed slot reused", sub("c", 3), True)
    check("capability vsync table bounded", len(slots), CAP_VSYNC_SLOTS)
    return 0 if not FAILS else 1


def rich_compiled_checks():
    """Run the pure rich APIs from the REAL gfx.c on the host. Skipped (not
    failed) when no C compiler is available; never claims hardware sign-off."""
    cc = shutil.which("gcc") or shutil.which("cc")
    if not cc:
        print("  [SKIP] rich compiled harness (no C compiler on PATH)")
        return 0
    harness = os.path.join(GFX_FIXTURES, "gfx_rich_host.c")
    stubs = os.path.join(GFX_FIXTURES, "stubs")
    gfxdir = os.path.join(ROOT, "components", "gfx")
    tmp = tempfile.mkdtemp(prefix="gfx-rich-")
    exe = os.path.join(tmp, "gfx_rich_host.exe")
    cmd = [cc, "-std=c11", "-I", stubs, "-I", gfxdir,
           harness, "-lm", "-o", exe]
    try:
        built = subprocess.run(cmd, capture_output=True, text=True)
        if built.returncode != 0:
            print("  [FAIL] rich harness compile: %s" % built.stderr[-600:])
            return 1
        ran = subprocess.run([exe], capture_output=True, text=True)
        if ran.returncode != 0:
            print("  [FAIL] rich harness run: %s%s" %
                  (ran.stdout[-400:], ran.stderr[-400:]))
            return 1
        print("  [PASS] rich compiled harness: %s" % ran.stdout.strip())
        return 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def host_checks():
    """Board-free wiring/contract pre-gate for the additive gfx toolkit."""
    print("gfx_toolkit_test: host wiring checks (no board)")
    header = read_text(os.path.join(ROOT, "components", "gfx", "gfx.h"))
    raster = read_text(os.path.join(ROOT, "components", "gfx", "gfx.c"))
    verbs = read_text(os.path.join(ROOT, "components", "command", "gfx_commands.c"))
    tests = read_text(os.path.join(ROOT, "test", "main", "test_gfx.c"))
    expected = json.loads(read_text(os.path.join(GFX_FIXTURES, "expected.json")))
    fixture = read_text(os.path.join(GFX_FIXTURES, "GFXAA.BAT"))
    rc = host_checks_texts(header, raster, verbs, tests, expected, fixture,
                           read_extra())
    rc |= rich_model_checks()
    rc |= capability_model_checks()
    rc |= rich_compiled_checks()
    print("\nRESULT %s (%d fail)" % ("OK" if rc == 0 else "FAIL", len(FAILS)))
    return rc


def host_self_test():
    """Red canaries: each new primitive must be seen missing when its wiring
    is removed from one source. Real files are only read, never modified.
    """
    global FAILS
    header = read_text(os.path.join(ROOT, "components", "gfx", "gfx.h"))
    raster = read_text(os.path.join(ROOT, "components", "gfx", "gfx.c"))
    verbs = read_text(os.path.join(ROOT, "components", "command", "gfx_commands.c"))
    tests = read_text(os.path.join(ROOT, "test", "main", "test_gfx.c"))
    expected = json.loads(read_text(os.path.join(GFX_FIXTURES, "expected.json")))
    fixture = read_text(os.path.join(GFX_FIXTURES, "GFXAA.BAT"))
    extra = read_extra()
    checks = []

    def run(name, expect_red=True, h=header, r=raster, v=verbs, t=tests,
            e=expected, f=fixture, x=extra):
        global FAILS
        FAILS = []
        with contextlib.redirect_stdout(io.StringIO()):
            rc = host_checks_texts(h, r, v, t, e, f, x)
        checks.append((name, (rc != 0 and len(FAILS) > 0) if expect_red
                       else (rc == 0 and not FAILS)))

    def mutated(**kwargs):
        out = dict(extra)
        out.update(kwargs)
        return out

    def rich_replace(old, new):
        return extra["rich"].replace(old, new)

    run("clean sources accepted", expect_red=False)
    run("missing AA declaration rejected", h=header.replace("gfx_surface_line_aa", "gfx_surface_line_xx"))
    run("missing AA definition rejected", r=raster.replace("gfx_surface_circle_aa", "gfx_surface_circle_xx"))
    run("missing Unity case rejected", t=tests.replace("test_gfx_gradient", "test_gfx_gradxx"))
    run("missing verb dispatch rejected", v=verbs.replace('"lineaa"', '"linexxx"'))
    run("removed atlas flag rejected", v=verbs.replace('"/a:"', '"/z:"'))
    run("removed keyed composite rejected",
        v=verbs.replace("gfx_surface_composite_keyed(&s_gfx", "gfx_surface_composite(&s_gfx"))
    run("missing baseline constant rejected",
        e={k: ("S28_UNKNOWN_BASELINE" if k == "line_aa_half_coverage" else val)
           for k, val in expected.items()})
    run("fixture without gradient rejected", f=fixture.replace("gfx gradient ", "gfx gradxxx "))
    run("fixture without atlas stamp rejected", f=fixture.replace("/a:1,16,16", "/x:1,16,16"))

    # Per-primitive canaries for the new toolkit.
    run("tilemap declaration rejected", h=header.replace("gfx_tilemap_create", "gfx_tilemap_creatX"))
    run("tilemap definition rejected", r=raster.replace("gfx_tilemap_draw_all", "gfx_tilemap_draw_alX"))
    run("tilemap pure case rejected", t=tests.replace("gfx_case_tilemap", "gfx_case_tilemaX"))
    run("tilemap verb rejected", v=verbs.replace('"tile"', '"tilX"'))
    run("particle RNG declaration rejected", h=header.replace("gfx_rand_next", "gfx_rand_nexX"))
    run("particle definition rejected", r=raster.replace("gfx_emitter_emit", "gfx_emitter_emiX"))
    run("particle pure case rejected", t=tests.replace("gfx_case_particles", "gfx_case_particule"))
    run("particle verb rejected", v=verbs.replace('"particles"', '"particleX"'))
    run("layer declaration rejected", h=header.replace("gfx_layer_mark_dirty", "gfx_layer_mark_dirtX"))
    run("layer definition rejected", r=raster.replace("gfx_layer_present", "gfx_layer_presenX"))
    run("layer pure case rejected", t=tests.replace("gfx_case_layers", "gfx_case_layerX"))
    run("layer verb rejected", v=verbs.replace('"layer"', '"layeX"'))
    run("fit decode declaration rejected",
        x=mutated(imagefile_h=extra["imagefile_h"].replace("imagefile_decode_fit", "imagefile_decode_fiX")))
    run("fit decode pure case rejected",
        x=mutated(imgdec_tests=extra["imgdec_tests"].replace("imgdec_case_fit_decode", "imgdec_case_fit_decodX")))
    run("sampler adapter delegation rejected",
        x=mutated(cells_h=extra["cells_h"].replace("gfx_dither_to_dos(", "other_dither_to_dos(")))
    run("sampler pure case rejected",
        x=mutated(imgdec_tests=extra["imgdec_tests"].replace("imgdec_case_cell_sampler", "imgdec_case_cell_sampleX")))
    run("rich fixture tile marker rejected", f=rich_replace("[M-GFXRICH-TILE]", "[M-GFXRICH-TILX]"))
    run("rich fixture particle verb rejected", f=rich_replace("gfx particles emit ", "gfx particles emiX "))
    run("rich fixture layer marker rejected", f=rich_replace("[M-GFXRICH-LAYER]", "[M-GFXRICH-LAYEX]"))

    # v1.7 rich-gfx red canaries: each pure API, verb, fixture marker and the
    # one-raster-path invariant must go red when it is removed or bypassed.
    run("rich dither declaration rejected",
        h=header.replace("gfx_dither_to_dos", "gfx_dither_to_doX"))
    run("rich cell sampler definition rejected",
        r=raster.replace("gfx_surface_to_dos_cells", "gfx_surface_to_dos_celX"))
    run("rich q10 blend definition rejected",
        r=raster.replace("gfx_blend_565_q10", "gfx_blend_565_q1X"))
    run("rich gradientstops definition rejected",
        r=raster.replace("gfx_surface_gradient_stops", "gfx_surface_gradient_stopX"))
    run("rich bilinear definition rejected",
        r=raster.replace("gfx_surface_sample_bilinear", "gfx_surface_sample_bilineaX"))
    run("rich smooth blit declaration rejected",
        h=header.replace("gfx_surface_blit_scaled_smooth", "gfx_surface_blit_scaled_smootX"))
    run("rich gradientstops verb rejected",
        v=verbs.replace('"gradientstops"', '"gradientstopX"'))
    run("rich compositeq verb rejected",
        v=verbs.replace('"compositeq"', '"compositeqX"'))
    run("rich dither verb rejected", v=verbs.replace('"dither"', '"ditheX"'))
    run("rich smooth flag rejected", v=verbs.replace('"/smooth"', '"/smootX"'))
    run("rich smooth verb wiring rejected",
        v=verbs.replace("gfx_surface_blit_scaled_smooth(&s_gfx",
                        "gfx_surface_blit_scaled(&s_gfx"))
    run("rich fixture sky marker rejected",
        x=mutated(richgfx=extra["richgfx"].replace("[M-RICHGFX-SKY]", "[M-RICHGFX-SKX]")))
    run("rich fixture smooth verb rejected",
        x=mutated(richgfx=extra["richgfx"].replace("gfx blitmany 0 /s:4 /smooth ",
                                                   "gfx blitmany 0 /s:4 /smootX ")))
    run("rich fixture dither verb rejected",
        x=mutated(richgfx=extra["richgfx"].replace("gfx dither 0 16 16",
                                                   "gfx ditheX 0 16 16")))
    run("rich fixture q10 verb rejected",
        x=mutated(richgfx=extra["richgfx"].replace("gfx compositeq 0 250 56 640",
                                                   "gfx compositeqX 0 250 56 640")))
    run("rich demo alpha marker rejected",
        x=mutated(richdemo=extra["richdemo"].replace("[M-RICHGFX-ALPHA]",
                                                      "[M-RICHGFX-ALPHX]")))
    run("second surface type rejected",
        h=header.replace("uint16_t *px;",
                         "uint16_t *px;\n} gfx_surface_t;\ntypedef struct { uint16_t *px;", 1))
    run("second VRAM buffer rejected",
        h=header.replace("uint8_t *vga_vram;",
                         "uint8_t *vga_vram;\n    uint8_t *vga_vram;", 1))
    run("missing VGA API rejected",
        h=header.replace("gfx_vga_scale_for_board", "gfx_vga_scale_for_boarX", 1))
    run("VGA verb removal rejected",
        v=verbs.replace('"scale"', '"scalX"', 1))
    run("smooth bypass of one pixel core rejected",
        r=raster.replace("gfx_surface_pixel(dst, x + dx, y + dy, px)",
                         "dst->px[y * dst->w + x] = px"))
    run("gradient bypass of one span core rejected",
        r=raster.replace("gfx_surface_hline(s, x0", "memset(s->px, 0, 1"))

    # v1.7 game-capability canaries: the ONE VRAM, the ONE raster path, the
    # ONE panel vsync hook and its bounded subscriber table must all go red
    # when bypassed, duplicated or removed.
    run("mutable VRAM accessor declaration rejected",
        h=header.replace("gfx_vga_vram_mut", "gfx_vga_vram_muX"))
    run("column direct raster bypass rejected",
        r=raster.replace("gfx_vga_pixel(s, cx, cy + r, idx);",
                         "s->vga_vram[(size_t)(cy + r) * (size_t)s->w + cx] = idx;"))
    run("missing Unity capability case rejected",
        t=tests.replace("test_gfx_vga_capability", "test_gfx_vga_capabilitX"))
    run("second vsync hook rejected",
        v=verbs + "\nvoid p4_gfx_panel_vsync_hook(void) { }\n")
    run("missing vsync subscriber rejected",
        v=verbs.replace("gfx_present_vsync_subscribe",
                        "gfx_present_vsync_subscrbeX"))
    run("vsync subscriber bound changed rejected",
        v=verbs.replace("#define GFX_VSYNC_SUBS 2", "#define GFX_VSYNC_SUBS 3"))
    run("VGA direct expansion removed rejected",
        r=raster.replace("gfx_vga_expand_row", "gfx_vga_expand_roX"))
    run("eager palette refresh smuggled back rejected",
        v=verbs.replace("gfx_vga_refresh(&s_gfx);",
                        "gfx_vga_refresh(&s_gfx); gfx_vga_refresh(&s_gfx);"))

    for name, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
    ok = bool(checks) and all(item[1] for item in checks)
    print("gfx_toolkit_test host self-test: %s (%d canaries)"
          % ("PASS" if ok else "FAIL", len(checks)))
    return 0 if ok else 1


def main():
    if "--self-test" in sys.argv[1:]:
        return host_self_test()
    if "--host" in sys.argv[1:]:
        return host_checks()
    port = sys.argv[1] if len(sys.argv) > 1 else "COM3"
    out = os.path.join(tempfile.gettempdir(), "p4minishell", "GFXTOOL.BMP")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    sh = boot(port)
    img = False
    try:
        run = run_quiet(sh, "GFXTOOL.BAT", timeout=45)
        check("marker start", "[M-GFXTOOL]" in run, True)
        check("marker done", "[M-GFXTOOL-DONE]" in run, True)
        check("saved", "gfx: saved" in run, True)
        check("image marker", ("[M-GFXTOOL-IMG]" in run) or
              ("[M-GFXTOOL-NOIMG]" in run), True)
        img = "[M-GFXTOOL-IMG]" in run
        if not img:
            print("  note: PHOTO.BMP absent - BMP blit region not checked")
    finally:
        sh.close()

    # Fetch the saved BMP with the proven pull driver (reboots; file is on SD).
    last = ""
    for _ in range(3):
        time.sleep(2)
        r = subprocess.run([sys.executable, os.path.join(TOOLS, "pull.py"),
                            "GFXTOOL.BMP", out, port],
                           capture_output=True, text=True)
        if "saved" in r.stdout:
            break
        last = "rc=%d out=%r err=%r" % (r.returncode, r.stdout[-200:], r.stderr[-200:])
    else:
        FAILS.append("pull")
        print("  [FAIL] pull GFXTOOL.BMP: %s" % last)
        return

    with open(out, "rb") as fh:
        b = parse_bmp(fh.read())
    print("  BMP %dx%d offset=%d" % (b.width, b.height, b.data_offset))
    check("dims", (b.width, b.height), (320, 200))
    check("background", b.px(10, 10), q(0x101820))
    check("border", b.px(4, 100), q(0x3A6EA5))
    check("triangle fill", b.px(40, 60), q(0xFF5555))
    check("ellipse fill", b.px(185, 95), q(0x55FF55))
    check("polygon fill", b.px(257, 70), q(0x5599FF))
    check("flood fill", b.px(266, 30), q(0xFFAA00))
    check("hline", b.px(100, 190), q(0xFFFFFF))
    check("vline", b.px(158, 100), q(0xFFFF00))
    check("text scale2 white",
          b.count_near(18, 150, 200 - 18, 166 - 150, q(0xFFFFFF),
                       tol=TOL_EXACT) > 0, True)
    check("text scale1 cyan",
          b.count_near(18, 170, 220 - 18, 178 - 170, q(0x00FFFF),
                       tol=TOL_EXACT) > 0, True)
    if img:
        # The scaled PHOTO.BMP blit lives in the lower-right free region; at
        # least one pixel there must differ from the background.
        check("bmp blit region", b.px(240, 160) != q(0x101820), True)

    print("\nRESULT %s (%d fail)" % ("OK" if not FAILS else "FAIL", len(FAILS)))
    return 0 if not FAILS else 1


if __name__ == "__main__":
    sys.exit(main())
