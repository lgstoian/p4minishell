# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""``gfx`` probe - deterministic canvas conformance and repeatability."""
from __future__ import annotations

import os
import re
from typing import Dict, List, Optional, Tuple

import numpy as np

from p4test.perf import parse_perf_report
from p4test.screenshot import TOL_TEXT, parse_bmp

from .common import (
    gfx_blend_expected, gfx_blend_q10_expected, make_bmp_bytes, make_result,
    q565_gfx, safe_run,
)

SPR_REMOTE = "P4DIAG_S.BMP"
WHITE_REMOTE = "P4DIAG_W.BMP"
RUN1_REMOTE = "P4DIAG_G1.BMP"
RUN2_REMOTE = "P4DIAG_G2.BMP"
BG_RGB = 0x101820

OPS = [
    "gfx clear 0x101820",
    "gfx pixel 5 5 0xFFFFFF",
    "gfx hline 10 90 140 0xFFFFFF",
    "gfx vline 150 10 80 0xFFFF00",
    "gfx rect 10 15 20 10 0x00FF00 fill",
    "gfx rect 40 15 20 10 0x0000FF",
    "gfx line 10 30 30 30 0xFF00FF",
    "gfx circle 60 35 8 0x00FFFF fill",
    "gfx ellipse 90 35 10 6 0xFF5555 fill",
    "gfx triangle 110 25 130 45 110 45 0xFFFF00 fill",
    "gfx polygon 0x5599FF fill 60 60 80 80 40 80",
    "gfx gradient 10 60 40 10 0xFF0000 0x0000FF h",
    "gfx text /scale:2 100 60 0xFFFFFF HI",
    "gfx load 0 %s" % SPR_REMOTE,
    "gfx load 1 %s" % WHITE_REMOTE,
    "gfx blit 0 80 60",
    "gfx blitmany 0 /s:2 10 78",
    "gfx blitmany 0 /r:90 60 78",
    "gfx composite 1 90 78 128",
    "gfx compositeq 1 110 78 512",
    "gfx tile create 0 map0 0 1 1 16 16 /z:1",
    "gfx tile set 0 0 0 0 /f:h",
    "gfx tile draw 130 78 0",
    "gfx layer bind 0 1 L0 150 78 128 /z:1",
    "gfx layer dirty 0 0 0 16 16",
    "gfx layer present all",
]

ERROR_WORDS = ("usage:", "bad ", "failed", " unknown ", "empty slot",
               "not available", "out of memory", "exceeds ", "refused",
               "error")


def _looks_error(text: str) -> bool:
    low = (" " + text.lower() + " ")
    return any(word in low for word in ERROR_WORDS)


def _sprite_bytes(halves: bool) -> bytes:
    if halves:
        return make_bmp_bytes(
            16, 16,
            lambda x, y: (255, 0, 255) if x < 8 else (0, 255, 255))
    return make_bmp_bytes(16, 16, lambda x, y: (255, 255, 255))


def _run_case(device, out_name: str) -> Tuple[List[str], Dict[str, str], str]:
    errors: List[str] = []
    outputs: Dict[str, str] = {}
    safe_run(device, "gfx close", timeout=15)
    init_out = safe_run(device, "gfx init 200 120", timeout=20)
    outputs["init"] = init_out
    if "canvas 200x120" not in init_out:
        errors.append("gfx init -> %r" % init_out[-200:])
    for cmd in OPS:
        out = safe_run(device, cmd, timeout=20)
        outputs[cmd] = out
        if _looks_error(out):
            errors.append("%s -> %r" % (cmd, out[-200:]))
    dither_out = safe_run(device, "gfx dither 0 4 2", timeout=20)
    outputs["dither"] = dither_out
    if _looks_error(dither_out):
        errors.append("gfx dither -> %r" % dither_out[-200:])
    save_out = safe_run(device, "gfx save %s" % out_name, timeout=40)
    outputs["save"] = save_out
    if "gfx: saved" not in save_out:
        errors.append("gfx save -> %r" % save_out[-200:])
    return errors, outputs, save_out


def _expect_pixel(bmp, checks, label: str, x: int, y: int,
                  rgb: int) -> None:
    got = bmp.px(x, y)
    want = q565_gfx(rgb)
    checks.append({"name": "gfx: " + label, "ok": got == want,
                   "detail": "px(%d,%d)=%r expected=%r (0x%06X)" % (
                       x, y, got, want, rgb)})


def _check_canvas(bmp, checks) -> None:
    bg = q565_gfx(BG_RGB)
    _expect_pixel(bmp, checks, "background clear", 2, 2, BG_RGB)
    _expect_pixel(bmp, checks, "pixel plot", 5, 5, 0xFFFFFF)
    _expect_pixel(bmp, checks, "hline span", 50, 90, 0xFFFFFF)
    _expect_pixel(bmp, checks, "vline span", 150, 50, 0xFFFF00)
    _expect_pixel(bmp, checks, "filled rect boundary", 10, 15, 0x00FF00)
    _expect_pixel(bmp, checks, "filled rect interior", 15, 20, 0x00FF00)
    _expect_pixel(bmp, checks, "rect outline", 40, 15, 0x0000FF)
    got = bmp.px(50, 20)
    checks.append({"name": "gfx: rect outline interior untouched",
                   "ok": got == bg,
                   "detail": "px(50,20)=%r expected=%r" % (got, bg)})
    _expect_pixel(bmp, checks, "bresenham line", 20, 30, 0xFF00FF)
    _expect_pixel(bmp, checks, "filled circle centre", 60, 35, 0x00FFFF)
    got = bmp.px(60, 48)
    checks.append({"name": "gfx: filled circle clips outside radius",
                   "ok": got == bg,
                   "detail": "px(60,48)=%r expected=%r" % (got, bg)})
    _expect_pixel(bmp, checks, "filled ellipse centre", 90, 35, 0xFF5555)
    _expect_pixel(bmp, checks, "filled triangle interior", 112, 40, 0xFFFF00)
    _expect_pixel(bmp, checks, "filled polygon interior", 60, 75, 0x5599FF)
    _expect_pixel(bmp, checks, "gradient horizontal start (c0)", 10, 65,
                  0xFF0000)
    _expect_pixel(bmp, checks, "gradient horizontal end (c1)", 49, 65,
                  0x0000FF)
    text_hits = bmp.count_near(100, 60, 60, 20, q565_gfx(0xFFFFFF),
                               tol=TOL_TEXT)
    checks.append({"name": "gfx: scaled text ink", "ok": text_hits > 0,
                   "detail": "white hits=%d in text region" % text_hits})
    _expect_pixel(bmp, checks, "sprite blit left half", 84, 68, 0xFF00FF)
    _expect_pixel(bmp, checks, "sprite blit right half", 92, 68, 0x00FFFF)
    _expect_pixel(bmp, checks, "blitmany /s:2 scaled left half", 16, 82,
                  0xFF00FF)
    _expect_pixel(bmp, checks, "blitmany /s:2 scaled right half", 34, 82,
                  0x00FFFF)
    _expect_pixel(bmp, checks, "blitmany /r:90 rotated top", 65, 82, 0xFF00FF)
    _expect_pixel(bmp, checks, "blitmany /r:90 rotated bottom", 65, 90,
                  0x00FFFF)
    comp = gfx_blend_expected(BG_RGB, 0xFFFFFF, 128)
    got = bmp.px(95, 85)
    checks.append({"name": "gfx: composite alpha=128 blend",
                   "ok": got == comp,
                   "detail": "px(95,85)=%r expected=%r" % (got, comp)})
    compq = gfx_blend_q10_expected(BG_RGB, 0xFFFFFF, 512)
    got = bmp.px(115, 85)
    checks.append({"name": "gfx: compositeq alpha=512 blend",
                   "ok": got == compq,
                   "detail": "px(115,85)=%r expected=%r" % (got, compq)})
    _expect_pixel(bmp, checks, "tilemap flip-h left half (cyan)", 134, 82,
                  0x00FFFF)
    _expect_pixel(bmp, checks, "tilemap flip-h right half (magenta)", 142, 82,
                  0xFF00FF)
    layer = gfx_blend_expected(BG_RGB, 0xFFFFFF, 128)
    got = bmp.px(155, 85)
    checks.append({"name": "gfx: layer present alpha=128 blend",
                   "ok": got == layer,
                   "detail": "px(155,85)=%r expected=%r" % (got, layer)})


def _check_dither(text: str, checks) -> None:
    m = re.search(r"gfx: dither slot=0 grid=(\d+)x(\d+) unique=(\d+)", text)
    if not m:
        checks.append({"name": "gfx: dither reports grid and unique count",
                       "ok": False, "detail": text[-240:]})
        return
    cols, rows, unique = int(m.group(1)), int(m.group(2)), int(m.group(3))
    grid_lines = [line.strip() for line in text.splitlines()
                  if re.fullmatch(r"[0-9A-F]{1,32}", line.strip())]
    charset_ok = (len(grid_lines) == rows and
                  all(len(line) == cols for line in grid_lines))
    seen = len(set("".join(grid_lines))) if grid_lines else 0
    ok = (cols == 4 and rows == 2 and charset_ok and
          1 <= unique <= cols * rows and unique == seen)
    checks.append({
        "name": "gfx: dither grid format and unique count agree",
        "ok": ok,
        "detail": "grid=%dx%d unique=%d lines=%r seen=%d" % (
            cols, rows, unique, grid_lines, seen),
    })


def _write_artifact_bmp(raw: bytes, bmp, out_dir: str, stem: str) -> List[str]:
    paths = []
    bmp_path = os.path.join(out_dir, stem + ".bmp")
    with open(bmp_path, "wb") as fh:
        fh.write(raw)
    paths.append(bmp_path)
    try:
        paths.append(bmp.save_png(os.path.join(out_dir, stem + ".png")))
    except Exception:  # noqa: BLE001 - artifact only
        pass
    return paths


def probe(device, out_dir: str, opts: Optional[Dict[str, object]] = None) -> Dict[str, object]:
    os.makedirs(out_dir, exist_ok=True)
    out_dir = os.path.abspath(out_dir)
    checks = []
    artifacts = []
    data: Dict[str, object] = {}
    try:
        safe_run(device, "draw close", timeout=15)
        device.push_file(SPR_REMOTE, _sprite_bytes(True))
        device.push_file(WHITE_REMOTE, _sprite_bytes(False))

        errors1, outputs1, _save1 = _run_case(device, RUN1_REMOTE)
        checks.append({
            "name": "gfx: scripted primitive/verb case set accepted",
            "ok": not errors1,
            "detail": "; ".join(errors1) if errors1 else "all verbs ok",
        })
        # Frame-pacing stats sanity (two presents so one interval is measured).
        safe_run(device, "gfx show", timeout=20)
        safe_run(device, "gfx show", timeout=20)
        stats_raw = safe_run(device, "gfx stats", timeout=20)
        stats = parse_perf_report(stats_raw)
        data["stats"] = {
            "raw": stats_raw,
            "frames": stats.frames if stats else None,
            "avg_ms": stats.interval_ms_avg if stats else None,
            "dropped": stats.dropped if stats else None,
        }
        stats_ok = bool(
            stats is not None and stats.frames > 0 and
            stats.interval_ms_avg > 0 and
            stats.interval_ms_min <= stats.interval_ms_avg + 1e-6 and
            stats.interval_ms_avg <= stats.interval_ms_max + 1e-6 and
            "dropped=" in stats_raw and "target_fps=" in stats_raw)
        checks.append({
            "name": "gfx: stats reports sane frame pacing",
            "ok": stats_ok,
            "detail": stats_raw[-240:] if stats_raw else "no stats output",
        })
        _check_dither(outputs1.get("dither", ""), checks)

        raw1 = None
        bmp1 = None
        try:
            raw1 = device.pull_file(RUN1_REMOTE)
            bmp1 = parse_bmp(raw1)
            artifacts.extend(_write_artifact_bmp(raw1, bmp1, out_dir,
                                                "gfx_run1"))
        except Exception as exc:  # noqa: BLE001
            checks.append({"name": "gfx: run 1 BMP pulled and parsed",
                           "ok": False,
                           "detail": "%s: %s" % (type(exc).__name__, exc)})

        errors2, _outputs2, _save2 = _run_case(device, RUN2_REMOTE)
        checks.append({
            "name": "gfx: second deterministic run accepted",
            "ok": not errors2,
            "detail": "; ".join(errors2) if errors2 else "all verbs ok",
        })
        raw2 = None
        bmp2 = None
        try:
            raw2 = device.pull_file(RUN2_REMOTE)
            bmp2 = parse_bmp(raw2)
            artifacts.extend(_write_artifact_bmp(raw2, bmp2, out_dir,
                                                "gfx_run2"))
        except Exception as exc:  # noqa: BLE001
            checks.append({"name": "gfx: run 2 BMP pulled and parsed",
                           "ok": False,
                           "detail": "%s: %s" % (type(exc).__name__, exc)})

        if bmp1 is not None:
            checks.append({
                "name": "gfx: saved canvas geometry 200x120",
                "ok": (bmp1.width, bmp1.height) == (200, 120),
                "detail": "%dx%d" % (bmp1.width, bmp1.height),
            })
            data["dims"] = [bmp1.width, bmp1.height]
            _check_canvas(bmp1, checks)
        else:
            checks.append({"name": "gfx: saved canvas geometry 200x120",
                           "ok": False, "detail": "run 1 BMP unavailable"})
            checks.append({"name": "gfx: canvas pixel expectations",
                           "ok": False, "detail": "run 1 BMP unavailable"})

        if bmp1 is not None and bmp2 is not None:
            same_shape = bmp1.array.shape == bmp2.array.shape
            if same_shape:
                diff = int((bmp1.array != bmp2.array).any(axis=2).sum())
            else:
                diff = -1
            checks.append({
                "name": "gfx: two consecutive runs are pixel-identical",
                "ok": same_shape and diff == 0,
                "detail": "shape1=%r shape2=%r differing_pixels=%d" % (
                    bmp1.array.shape, bmp2.array.shape, diff),
            })
            data["determinism_diff_pixels"] = diff
        else:
            checks.append({
                "name": "gfx: two consecutive runs are pixel-identical",
                "ok": False, "detail": "one or both BMPs unavailable"})

        # ---- Ghost-free present (panel truth across a moved block) ------
        # A bright block is presented, then cleared and presented at a new
        # position: the scanned panel framebuffer must match the LVGL tree in
        # that state (no staged-row smear, no stale pixels at the old spot).
        # The rotated boards once smeared the VSYNC-staged dirty rect across
        # the panel (the bounce ghosting), which only a panel-vs-tree capture
        # can see.
        try:
            from .common import capture_panel_truth

            safe_run(device, "gfx close", timeout=15)
            safe_run(device, "gfx init 320 200", timeout=20)
            safe_run(device, "gfx clear 0x101820", timeout=10)
            safe_run(device, "gfx show", timeout=10)
            safe_run(device, "gfx rect 20 20 40 40 0xFF0000 fill", timeout=10)
            safe_run(device, "gfx show", timeout=10)
            safe_run(device, "gfx clear 0x101820", timeout=10)
            safe_run(device, "gfx rect 160 100 40 40 0xFF0000 fill", timeout=10)
            safe_run(device, "gfx show", timeout=10)
            gt = capture_panel_truth(
                device, out_dir, prefix="gfx_present",
                max_diff_ratio=float(opts.get("max_diff_ratio", 0.02)),
                tol=int(opts.get("tol", 16)))
            artifacts.extend(gt["artifacts"])
            data["present_truth"] = gt["data"]
            for c in gt["checks"]:
                checks.append({
                    "name": "gfx present: " + c["name"].split(": ", 1)[-1],
                    "ok": c["ok"], "detail": c["detail"],
                })
        except Exception as exc:  # noqa: BLE001
            checks.append({
                "name": "gfx present: panel truth after a move",
                "ok": False,
                "detail": "%s: %s" % (type(exc).__name__, exc),
            })
    finally:
        safe_run(device, "gfx close", timeout=20)
        for remote in (SPR_REMOTE, WHITE_REMOTE, RUN1_REMOTE, RUN2_REMOTE):
            safe_run(device, "del /f %s" % remote, timeout=20)

    return make_result(
        "gfx", checks, artifacts=artifacts, data=data,
        summary="gfx: %s (%d/%d checks)" % (
            "ok" if all(c["ok"] for c in checks) else "FAIL",
            sum(1 for c in checks if c["ok"]), len(checks)))
