# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Board-free red canaries for the p4diag helpers (no serial port opened).

Run via ``python tools/p4diag.py --self-test`` or
``python tools/host_diag_gate.py --self-test``.
"""
from __future__ import annotations

import os
import tempfile
from typing import Callable, List, Tuple

import numpy as np

from p4test.screenshot import parse_bmp

from .common import (
    BOARD_NATIVE_GEOMETRY, CGA_RGB, cell_box, check, compare_panel_arrays,
    compare_panel_bmps, expected_current_resolution, gfx_blend_expected,
    gfx_blend_q10_expected, grid_origin_and_cell, header_fit_problem,
    make_bmp_bytes, make_bmp_from_array, make_result, parse_display_info,
    parse_display_refresh, parse_display_resolution, parse_header_status,
    parse_keyboard_status, parse_tui_dump, parse_tui_status, parse_ui_state,
    parse_windows_info, panel_rotation_to_logical, panel_to_logical_array,
    q565_gfx, q565_shot, rotate_array_cw, save_diff_png, tui_cell_rgb,
    tui_dump_cell_fg, tui_dump_fg_for_token,
)

DISPLAY_INFO = """display: 600 x 1024 (native 1024 x 600), JD9165, reset GPIO 34, backlight GPIO 33
display.state: brightness=100% rotation=90 power=on refresh=60Hz
display.timing: pclk=46MHz, lanes=2, bitrate=1000Mbps, hsync=10 hbp=20 hfp=20 vsync=2 vbp=8 vfp=8
display.buffer: draw=51200, double=1, dma=1, spiram=1, sw_rotate=1
display.touch: GT911 on I2C0, SDA GPIO 7, SCL GPIO 8, 400000Hz, pullup=1
"""

TUI_STATUS = """tui active
fullscreen off
transcript rect 1024x510 at 0,34
cols/rows 80 x 25
app viewport 1008x510 at 8,34 (grid target)
grid fit 1008x510 -> 80 x 25, cell 12x20
cell font 12x20 (slot 1 of 4)
"""

TUI_DUMP = """PS /sdcard> tui.dump cols=80 from=1 to=4
001|P4DIAG H1
001@1-9:11 10-80:7
PS /sdcard> 002|ACCENT plain
002@1-6:12 7-7:7 8-12:7 13-80:7
003|
003@
004|UTF8 caf\u00e9 ok
004@1-4:7 5-8:7 9-11:7
tui.dump.end
"""

UI_STATE = ("modal=dialog keyboard=hidden mode=text_lower editor=closed "
            "modified=0 row=0 col=0 lines=0 readonly=0 preview=0 wrap=0 "
            "nav=na path=(unnamed) input= ghost= search= cursor=0,0 "
            "link=(none)")

WINDOWS_INFO = """windows.display: 1024 x 600
  windows.header: x=0 y=0 w=1024 h=34
  windows.transcript: x=0 y=34 w=1024 h=448
  windows.input_row: x=0 y=482 w=1024 h=64
  windows.keyboard: x=0 y=546 w=1024 h=54
"""

HEADER_OK = """header.mode=auto
header.height=34
header.visible=ON
header.levels=status:2 sys:2 font:0 center:on
header.widths=screen:1024 want:300/200/300 actual:300/200/300
"""

HEADER_BAD = """header.mode=full
header.height=34
header.visible=ON
header.widths=screen:1024 want:500/400/300 actual:500/400/300
"""


def _synthetic_logical() -> np.ndarray:
    h, w = 16, 24
    arr = np.zeros((h, w, 3), dtype=np.uint8)
    for y in range(h):
        for x in range(w):
            arr[y, x] = ((x * 11) % 256, (y * 15) % 256, ((x + y) * 7) % 256)
    # An asymmetric marker so a 180/90 rotation can never accidentally match.
    arr[2:5, 3:7] = (250, 10, 20)
    arr[10:13, 17:21] = (5, 240, 30)
    return arr


def run_selftest(verbose: bool = True) -> int:
    checks: List[Tuple[str, bool, str]] = []

    def add(name: str, ok: bool, detail: str = "") -> None:
        checks.append((name, bool(ok), str(detail)))

    # 1. Public surface: known probes/profiles, honest unknown-probe failure.
    import p4diag
    names = p4diag.list_probes()
    add("list_probes returns the six probes in order",
        names == ["panel", "display", "tui", "gfx", "layout", "soak"],
        str(names))
    add("quick profile is panel/display/layout",
        list(p4diag.PROFILES.get("quick", [])) == ["panel", "display", "layout"],
        str(p4diag.PROFILES.get("quick")))
    add("full profile covers every probe",
        list(p4diag.PROFILES.get("full", [])) == names,
        str(p4diag.PROFILES.get("full")))
    unknown = p4diag.run_probe(None, "does_not_exist")
    add("unknown probe fails honestly without a device",
        unknown.get("ok") is False and
        any(not c["ok"] for c in unknown.get("checks", [])) and
        "unknown" in str(unknown.get("summary", "")).lower(),
        str(unknown.get("summary")))

    # 2. Synthetic BMP builder round-trips through the ONE parser.
    raw = make_bmp_bytes(4, 3, lambda x, y: (x * 40, y * 50, 17))
    bmp = parse_bmp(raw)
    add("synthetic BMP parses with p4test.screenshot.parse_bmp",
        (bmp.width, bmp.height, bmp.bpp) == (4, 3, 24) and
        bmp.px(2, 1) == (80, 50, 17),
        "%dx%d px(2,1)=%r" % (bmp.width, bmp.height, bmp.px(2, 1)))

    # 3. Diff logic: identical, mutated pixel, mask, regions, shape mismatch.
    arr = _synthetic_logical()
    base = parse_bmp(make_bmp_from_array(arr))
    stats, diff_mask = compare_panel_arrays(arr, arr, tol=0)
    add("identical arrays report zero different pixels",
        stats["aligned"] and stats["different"] == 0 and stats["ratio"] == 0.0,
        str(stats))
    mut = arr.copy()
    mut[9, 14] = (255, 255, 255)
    stats, diff_mask = compare_panel_arrays(mut, arr, tol=0, tile=4)
    regions = stats["top_regions"]
    region_hit = any(r["x"] <= 14 < r["x"] + r["w"] and
                     r["y"] <= 9 < r["y"] + r["h"] for r in regions)
    add("one changed pixel is detected with its diff region",
        stats["aligned"] and stats["different"] == 1 and
        stats["ratio"] > 0.0 and len(regions) >= 1 and region_hit,
        "different=%s ratio=%s regions=%r" % (
            stats["different"], stats["ratio"], regions[:2]))
    stats, _ = compare_panel_arrays(mut, arr, tol=0,
                                    mask_rects=[(10, 6, 8, 8)])
    add("pixels inside a mask rect are excluded", stats["different"] == 0,
        str(stats))
    mut_header = arr.copy()
    mut_header[1, 5] = (255, 255, 255)
    stats, _ = compare_panel_arrays(mut_header, arr, tol=16,
                                    mask_rects=[(0, 0, 24, 4)])
    add("masked header band hides mutated header pixels",
        stats["different"] == 0, str(stats))
    mut2 = arr.copy()
    mut2[12, 3] = (255, 255, 255)
    stats, _ = compare_panel_arrays(mut2, arr, tol=0,
                                    mask_rects=[(0, 0, 24, 4)])
    add("mutation outside the mask is still detected",
        stats["different"] == 1, str(stats))
    short = arr[:8, :12].copy()
    stats, _ = compare_panel_arrays(short, arr, tol=0)
    add("shape mismatch is a hard mismatch (not a silent pass)",
        stats["aligned"] is False and stats["ratio"] == 1.0 and
        stats["top_regions"] == [], str(stats))

    # 4. Orientation mapping: all four rotations align; wrong rotation fails.
    rotation_ok = True
    rotation_detail = []
    for deg in (0, 90, 180, 270):
        applied = panel_rotation_to_logical(deg)
        panel_arr = rotate_array_cw(arr, (360 - applied) % 360)
        panel_bmp = parse_bmp(make_bmp_from_array(panel_arr))
        stats, _ = compare_panel_bmps(panel_bmp, base, deg, tol=0)
        rotation_detail.append(
            "%d->%d:aligned=%s,ratio=%s,dims=%r" % (
                deg, applied, stats["aligned"], stats["ratio"],
                stats["panel_shape"]))
        if not (stats["aligned"] and stats["ratio"] == 0.0):
            rotation_ok = False
    add("panel rotation mapping aligns all four display rotations",
        rotation_ok, "; ".join(rotation_detail))
    add("display rotation 90 maps to a 90-degree clockwise panel rotation",
        panel_rotation_to_logical(90) == 90 and
        panel_rotation_to_logical(270) == 270 and
        panel_rotation_to_logical(180) == 180,
        "90->%d 270->%d 180->%d" % (
            panel_rotation_to_logical(90), panel_rotation_to_logical(270),
            panel_rotation_to_logical(180)))
    # Square image so a wrong rotation has matching dimensions and MUST be
    # detected by pixels (the verdict may not say match on wrong orientation).
    sq = arr[:, :16].copy()
    sq_bmp = parse_bmp(make_bmp_from_array(sq))
    panel_sq = parse_bmp(make_bmp_from_array(
        rotate_array_cw(sq, (360 - panel_rotation_to_logical(90)) % 360)))
    stats_ok, _ = compare_panel_bmps(panel_sq, sq_bmp, 90, tol=0)
    stats_wrong, _ = compare_panel_bmps(panel_sq, sq_bmp, 270, tol=0)
    add("wrong rotation on matching dimensions is detected",
        stats_ok["aligned"] and stats_ok["ratio"] == 0.0 and
        stats_wrong["aligned"] and stats_wrong["ratio"] > 0.25,
        "expected_ratio=%s wrong_ratio=%s" % (
            stats_ok["ratio"], stats_wrong["ratio"]))
    panel_native = parse_bmp(make_bmp_from_array(
        rotate_array_cw(arr, 90)))
    stats_no, _ = compare_panel_bmps(panel_native, base, 0, tol=0)
    add("unrotated native panel against swapped logical fails alignment",
        stats_no["aligned"] is False and stats_no["ratio"] == 1.0,
        str(stats_no))
    masked_arr = panel_to_logical_array(rotate_array_cw(arr, 270), 90)
    add("panel_to_logical_array round-trips the 90-degree mapping",
        np.array_equal(masked_arr, arr), "shape=%r" % (masked_arr.shape,))

    # Diff PNG artifact writes a real non-empty image.
    with tempfile.TemporaryDirectory() as tmp:
        diff = (mut != arr).any(axis=2)
        path = save_diff_png(arr, diff, np.zeros(arr.shape[:2], dtype=bool),
                             os.path.join(tmp, "diff.png"))
        add("diff PNG is written",
            os.path.isfile(path) and os.path.getsize(path) > 0,
            path)

    # 5. TUI dump /a parser and colour-run helpers.
    dump = parse_tui_dump(TUI_DUMP)
    add("tui dump parser reads header and EOF",
        dump["cols"] == 80 and dump["from"] == 1 and dump["to"] == 4 and
        dump["ended"] is True, str({k: dump[k] for k in
                                    ("cols", "from", "to", "ended")}))
    add("tui dump parser strips prompt prefixes and keeps row text",
        dump["rows"].get(1) == "P4DIAG H1" and
        dump["rows"].get(2) == "ACCENT plain",
        str(dump["rows"]))
    add("tui dump parser reads colour runs per cell",
        tui_dump_cell_fg(dump, 1, 3) == 11 and
        tui_dump_cell_fg(dump, 1, 10) == 7 and
        tui_dump_cell_fg(dump, 2, 3) == 12 and
        tui_dump_cell_fg(dump, 3, 1) is None,
        "row1col3=%r row1col10=%r row2col3=%r row3col1=%r" % (
            tui_dump_cell_fg(dump, 1, 3),
            tui_dump_cell_fg(dump, 1, 10),
            tui_dump_cell_fg(dump, 2, 3),
            tui_dump_cell_fg(dump, 3, 1)))
    add("tui dump token->fg helper checks uniform token runs",
        tui_dump_fg_for_token(dump, 1, "P4DIAG H1") == 11 and
        tui_dump_fg_for_token(dump, 2, "ACCENT") == 12 and
        tui_dump_fg_for_token(dump, 2, "plain") == 7,
        "H1=%r ACCENT=%r plain=%r" % (
            tui_dump_fg_for_token(dump, 1, "P4DIAG H1"),
            tui_dump_fg_for_token(dump, 2, "ACCENT"),
            tui_dump_fg_for_token(dump, 2, "plain")))
    add("tui dump preserves UTF-8 row text",
        "caf\u00e9" in str(dump["rows"].get(4, "")),
        str(dump["rows"].get(4)))
    malformed = parse_tui_dump("not a dump\n001|orphan row\n")
    add("malformed dump does not claim a complete header/EOF",
        malformed["cols"] is None and malformed["ended"] is False and
        malformed["rows"].get(1) == "orphan row",
        str(malformed))

    # 6. Firmware output parsers.
    info = parse_display_info(DISPLAY_INFO)
    add("display info parser reads geometry/state/driver",
        bool(info) and info["current"] == (600, 1024) and
        info["native"] == (1024, 600) and info["rotation"] == 90 and
        info["panel_driver"] == "JD9165" and info["refresh_hz"] == 60 and
        info["pclk_mhz"] == 46 and info["buffer"]["sw_rotate"] == 1 and
        info["touch_driver"] == "GT911",
        str(info))
    res = parse_display_resolution(
        "display.resolution: 600 x 1024 (native 1024 x 600)\n")
    ref = parse_display_refresh(
        "display.refresh: target=60Hz current=60Hz pclk=46MHz "
        "dsi_bitrate=1000Mbps\n")
    add("display resolution/refresh parsers read all fields",
        res == {"current": (600, 1024), "native": (1024, 600)} and
        ref == {"target_hz": 60, "current_hz": 60, "pclk_mhz": 46,
                "bitrate_mbps": 1000},
        "res=%r ref=%r" % (res, ref))
    add("board native geometry table covers both boards",
        BOARD_NATIVE_GEOMETRY.get("jc1060p470c") == (1024, 600) and
        BOARD_NATIVE_GEOMETRY.get("m5stack_tab5") == (720, 1280),
        str(BOARD_NATIVE_GEOMETRY))
    add("effective resolution swaps for 90/270 and matches the sample",
        expected_current_resolution((1024, 600), 90) == (600, 1024) and
        expected_current_resolution((1024, 600), 270) == (600, 1024) and
        expected_current_resolution((1024, 600), 180) == (1024, 600) and
        expected_current_resolution((720, 1280), 90) == (1280, 720),
        "ok")
    tui = parse_tui_status(TUI_STATUS)
    add("tui status parser reads grid, viewport and cell",
        bool(tui) and tui["tui"] == "active" and tui["cols"] == 80 and
        tui["rows"] == 25 and tui["cell_w"] == 12 and tui["cell_h"] == 20 and
        tui["transcript_rect"] == (1024, 510, 0, 34) and
        tui["app_viewport"] == (8, 34, 1008, 510) and
        tui["grid_fit"]["cols"] == 80,
        str(tui))
    geom = {"app_viewport": tui["app_viewport"], "cols": 80, "rows": 25,
            "cell_w": 12, "cell_h": 20}
    add("grid origin centres the cell grid in the app viewport",
        grid_origin_and_cell((8, 34, 1008, 510), 80, 25, 12, 20) ==
        (32, 39) and cell_box(geom, 1, 1) == (32, 39, 12, 20) and
        cell_box(geom, 2, 2) == (44, 59, 12, 20),
        "origin=%r cell11=%r" % (
            grid_origin_and_cell((8, 34, 1008, 510), 80, 25, 12, 20),
            cell_box(geom, 1, 1)))
    header = parse_header_status(HEADER_OK)
    ok, detail = header_fit_problem(header)
    bad = parse_header_status(HEADER_BAD)
    bad_ok, bad_detail = header_fit_problem(bad)
    add("header status parser and free-space accounting",
        bool(header) and header["height"] == 34 and
        header["visible"] is True and
        header["widths"]["actual"]["left"] == 300 and ok is True and
        bad_ok is False,
        "ok=%s/%s bad=%s/%s" % (ok, detail, bad_ok, bad_detail))
    windows = parse_windows_info(WINDOWS_INFO)
    add("windows info parser reads display and four rects",
        bool(windows) and windows["display"] == (1024, 600) and
        windows["rects"]["transcript"] == {"x": 0, "y": 34, "w": 1024,
                                           "h": 448} and
        windows["rects"]["keyboard"]["y"] == 546,
        str(windows))
    ui = parse_ui_state(UI_STATE)
    kb = parse_keyboard_status(
        "keyboard: hidden, mode=0, height=240, external=off\n")
    add("ui state and keyboard status parsers",
        bool(ui) and ui.get("modal") == "dialog" and
        ui.get("keyboard") == "hidden" and ui.get("input") == "" and
        bool(kb) and kb["visible"] is False and kb["height"] == 240 and
        kb["external"] == "off",
        "ui=%r kb=%r" % (ui, kb))

    # 7. Colour / gfx host expectations.
    add("gfx save q565 conversion uses simple shift",
        q565_gfx(0xFFFFFF) == (248, 252, 248) and
        q565_gfx(0x101820) == (16, 24, 32) and
        q565_gfx(0xFF00FF) == (248, 0, 248),
        "%r %r" % (q565_gfx(0xFFFFFF), q565_gfx(0x101820)))
    add("screenshot q565 conversion uses bit replication",
        q565_shot(0xFFFFFF) == (255, 255, 255) and
        q565_shot(0x55FFFF) == (82, 255, 255) and
        tui_cell_rgb(11) == (82, 255, 255) and
        tui_cell_rgb(12) == (255, 85, 82),
        "white=%r cyan=%r red=%r" % (
            q565_shot(0xFFFFFF), tui_cell_rgb(11), tui_cell_rgb(12)))
    add("gfx blend expectations match the documented 565 formula",
        gfx_blend_expected(0x000000, 0xFFFFFF, 0) == (0, 0, 0) and
        gfx_blend_expected(0x000000, 0xFFFFFF, 256) == (248, 252, 248) and
        gfx_blend_expected(0x000000, 0xFFFFFF, 128) == (128, 128, 128) and
        gfx_blend_expected(0x101820, 0xFFFFFF, 128) == (136, 140, 144) and
        gfx_blend_q10_expected(0x000000, 0xFFFFFF, 512) == (128, 128, 128),
        "mid=%r bgmid=%r q10=%r" % (
            gfx_blend_expected(0x000000, 0xFFFFFF, 128),
            gfx_blend_expected(0x101820, 0xFFFFFF, 128),
            gfx_blend_q10_expected(0x000000, 0xFFFFFF, 512)))
    add("CGA palette table has 16 entries with DOS bright cyan/red",
        len(CGA_RGB) == 16 and CGA_RGB[11] == (85, 255, 255) and
        CGA_RGB[12] == (255, 85, 85),
        str((CGA_RGB[11], CGA_RGB[12])))

    # 8. Result aggregation: a failing check must make the result red.
    red = make_result("probe", [check("a", True, "ok"),
                                check("b", False, "boom")])
    add("a failing check produces ok=False with the detail",
        red["ok"] is False and red["summary"].find("FAIL") >= 0 and
        any(c["name"] == "b" and not c["ok"] and c["detail"] == "boom"
            for c in red["checks"]),
        str(red["summary"]))
    empty = make_result("probe", [])
    add("a check-less probe result is a failure (no false green)",
        empty["ok"] is False and len(empty["checks"]) == 1 and
        empty["checks"][0]["ok"] is False,
        str(empty["summary"]))
    add("result data is JSON-able (numpy scalars converted)",
        make_result("probe", [check("a", True)], data={
            "i": np.int64(3), "b": np.bool_(True)})["data"] ==
        {"i": 3, "b": True}, "ok")

    if verbose:
        for name, ok, detail in checks:
            suffix = "" if ok else "  (%s)" % detail
            print("  [%s] %s%s" % ("PASS" if ok else "FAIL", name, suffix))
    bad = sum(1 for _n, ok, _d in checks if not ok)
    if verbose:
        print("p4diag self-test: %s (%d canaries)" %
              ("PASS" if bad == 0 else "FAIL", len(checks)))
    return 1 if bad else 0
