# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Shared helpers for p4diag probes.

Everything in this module is either a pure parser/maths helper (board-free and
exercised by ``p4diag.selftest``) or a thin wrapper over the sanctioned
``p4test`` device/screenshot/session primitives. No probe opens a serial port
itself: :func:`p4diag.run_probe` owns that through ``p4test.device.Device``.

Pixel comparisons are orientation-aware: ``screenshot /panel <file>`` writes
the MIPI-DSI framebuffer in NATIVE panel orientation, while the streaming
``screenshot`` renders the LVGL tree in LOGICAL orientation. The mapping below
was derived from the ``/panel`` implementation in
``components/command/serial_commands.c`` (native dimensions recovered by
swapping back for 90/270) and confirmed on both boards: at display rotation 90
the panel image rotated 90 degrees clockwise (PIL ``rotate(270)``) matches the
logical tree. The expected rotation is derived from the live display rotation
(never chosen by best-match alone), so a wrong orientation cannot pass.
"""
from __future__ import annotations

import os
import re
import struct
import time
from pathlib import Path
from typing import Callable, Dict, Iterable, List, Optional, Sequence, Tuple

import numpy as np

from p4test.screenshot import Bmp, TOL_DIFF, TOL_TEXT, parse_bmp

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / "tools"

# Known native panel geometry per board profile. The effective logical
# resolution swaps width/height for rotations 90/270.
BOARD_NATIVE_GEOMETRY = {
    "jc1060p470c": (1024, 600),
    "m5stack_tab5": (720, 1280),
}

# Classic CGA/DOS palette (components/ansi/ansi.c ansi_cga_color) — the ONE
# palette the TUI cell renderer uses for `tui dump` fg indices.
CGA_RGB = [
    (0x00, 0x00, 0x00), (0x00, 0x00, 0xAA), (0x00, 0xAA, 0x00), (0x00, 0xAA, 0xAA),
    (0xAA, 0x00, 0x00), (0xAA, 0x00, 0xAA), (0xAA, 0x55, 0x00), (0xAA, 0xAA, 0xAA),
    (0x55, 0x55, 0x55), (0x55, 0x55, 0xFF), (0x55, 0xFF, 0x55), (0x55, 0xFF, 0xFF),
    (0xFF, 0x55, 0x55), (0xFF, 0x55, 0xFF), (0xFF, 0xFF, 0x55), (0xFF, 0xFF, 0xFF),
]

PROMPT_PREFIX_RE = re.compile(r"^\s*(?:PS\s+\S+\s*>\s*)+")


# ---------------------------------------------------------------------------
# Result model
# ---------------------------------------------------------------------------
def check(name: str, ok: bool, detail: str = "") -> Dict[str, object]:
    """Build one probe check record."""
    return {"name": str(name), "ok": bool(ok), "detail": str(detail or "")}


def jsonable(obj):
    """Convert numpy scalars/containers into plain JSON-able Python values."""
    if isinstance(obj, dict):
        return {str(k): jsonable(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [jsonable(v) for v in obj]
    if isinstance(obj, np.ndarray):
        return obj.tolist()
    if isinstance(obj, (np.integer,)):
        return int(obj)
    if isinstance(obj, (np.floating,)):
        return float(obj)
    if isinstance(obj, (np.bool_,)):
        return bool(obj)
    if isinstance(obj, Path):
        return str(obj)
    return obj


def make_result(name: str, checks: Sequence[Dict[str, object]],
                artifacts: Optional[Sequence[str]] = None,
                data: Optional[Dict[str, object]] = None,
                summary: Optional[str] = None) -> Dict[str, object]:
    """Assemble the stable result dict; a check-less probe is a failure."""
    checks = [dict(c) for c in checks]
    if not checks:
        checks = [check("%s: probe recorded a check" % name, False,
                        "probe produced no checks (vacuous result)")]
    ok = all(bool(c.get("ok")) for c in checks)
    passed = sum(1 for c in checks if c.get("ok"))
    if summary is None:
        summary = "%s: %s (%d/%d checks)" % (
            name, "ok" if ok else "FAIL", passed, len(checks))
    absolute = []
    for path in artifacts or []:
        absolute.append(os.path.abspath(str(path)))
    return {
        "name": str(name),
        "ok": bool(ok),
        "summary": str(summary),
        "checks": checks,
        "artifacts": absolute,
        "data": jsonable(data or {}),
    }


# ---------------------------------------------------------------------------
# Colour / RGB565 helpers
# ---------------------------------------------------------------------------
def rgb_int(rgb: Tuple[int, int, int]) -> int:
    return ((int(rgb[0]) & 0xFF) << 16) | ((int(rgb[1]) & 0xFF) << 8) | (int(rgb[2]) & 0xFF)


def rgb_to_565(rgb: int) -> int:
    r = (rgb >> 16) & 0xFF
    g = (rgb >> 8) & 0xFF
    b = rgb & 0xFF
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def q565_gfx(rgb: int) -> Tuple[int, int, int]:
    """RGB565 -> RGB888 as `gfx save` writes it (simple shift, gfx.c)."""
    v = rgb_to_565(rgb)
    return (((v >> 11) & 0x1F) << 3, ((v >> 5) & 0x3F) << 2, (v & 0x1F) << 3)


def q565_shot(rgb: int) -> Tuple[int, int, int]:
    """RGB565 -> RGB888 as `screenshot`/`gfx save` BMPs expand it?

    The screenshot path (``imagefmt_rgb565_to_bgr24``) uses bit replication.
    ``gfx save`` uses the simple shift in :func:`q565_gfx` instead.
    """
    v = rgb_to_565(rgb)
    r5 = (v >> 11) & 0x1F
    g6 = (v >> 5) & 0x3F
    b5 = v & 0x1F
    return ((r5 << 3) | (r5 >> 2),
            (g6 << 2) | (g6 >> 4),
            (b5 << 3) | (b5 >> 2))


def tui_cell_rgb(dos_index: int) -> Tuple[int, int, int]:
    """Expected screenshot RGB for a TUI cell fg DOS index 0..15."""
    return q565_shot(rgb_int(CGA_RGB[int(dos_index) & 15]))


def gfx_blend_expected(dst_rgb: int, src_rgb: int, coverage: int) -> Tuple[int, int, int]:
    """Host expectation for gfx_blend_565(), converted as gfx save writes it."""
    dst = rgb_to_565(dst_rgb)
    src = rgb_to_565(src_rgb)
    if coverage <= 0:
        px = dst
    elif coverage >= 256:
        px = src
    else:
        a = int(coverage)
        dr, dg, db = (dst >> 11) & 0x1F, (dst >> 5) & 0x3F, dst & 0x1F
        sr, sg, sb = (src >> 11) & 0x1F, (src >> 5) & 0x3F, src & 0x1F
        px = (((sr * a + dr * (256 - a) + 128) // 256) << 11) | \
             (((sg * a + dg * (256 - a) + 128) // 256) << 5) | \
             ((sb * a + db * (256 - a) + 128) // 256)
    return (((px >> 11) & 0x1F) << 3, ((px >> 5) & 0x3F) << 2, (px & 0x1F) << 3)


def gfx_blend_q10_expected(dst_rgb: int, src_rgb: int,
                           coverage10: int) -> Tuple[int, int, int]:
    """Host expectation for gfx_blend_565_q10(), converted as gfx save writes."""
    dst = rgb_to_565(dst_rgb)
    src = rgb_to_565(src_rgb)
    if coverage10 <= 0:
        px = dst
    elif coverage10 >= 1024:
        px = src
    else:
        a = int(coverage10)
        dr, dg, db = (dst >> 11) & 0x1F, (dst >> 5) & 0x3F, dst & 0x1F
        sr, sg, sb = (src >> 11) & 0x1F, (src >> 5) & 0x3F, src & 0x1F
        px = (((sr * a + dr * (1024 - a) + 512) // 1024) << 11) | \
             (((sg * a + dg * (1024 - a) + 512) // 1024) << 5) | \
             ((sb * a + db * (1024 - a) + 512) // 1024)
    return (((px >> 11) & 0x1F) << 3, ((px >> 5) & 0x3F) << 2, (px & 0x1F) << 3)


# ---------------------------------------------------------------------------
# Synthetic BMP construction (for host canaries; parsed by the ONE parser)
# ---------------------------------------------------------------------------
def make_bmp_bytes(width: int, height: int,
                   pixel_fn: Callable[[int, int], Tuple[int, int, int]]) -> bytes:
    """Build a 24-bit bottom-up BI_RGB BMP from ``pixel_fn(x, y) -> (r,g,b)``."""
    width = int(width)
    height = int(height)
    row = width * 3
    stride = (row + 3) & ~3
    pad = b"\x00" * (stride - row)
    rows = bytearray()
    for y in range(height - 1, -1, -1):
        for x in range(width):
            r, g, b = pixel_fn(x, y)
            rows += bytes((int(b) & 0xFF, int(g) & 0xFF, int(r) & 0xFF))
        rows += pad
    size = 54 + len(rows)
    header = (b"BM" + struct.pack("<IHHI", size, 0, 0, 54)
              + struct.pack("<IiiHHIIiiII", 40, width, height, 1, 24, 0,
                            len(rows), 2835, 2835, 0, 0))
    return header + bytes(rows)


def make_bmp_from_array(arr: np.ndarray) -> bytes:
    arr = np.asarray(arr, dtype=np.uint8)
    h, w = arr.shape[0], arr.shape[1]
    return make_bmp_bytes(w, h, lambda x, y: tuple(int(v) for v in arr[y, x]))


# ---------------------------------------------------------------------------
# Orientation-aware screenshot comparison
# ---------------------------------------------------------------------------
def panel_rotation_to_logical(rotation_deg: int) -> int:
    """Panel rotation (display rotation degrees) -> clockwise panel rotation.

    Returns degrees (0/90/180/270) to rotate the native panel image clockwise
    to obtain the logical tree orientation. At display rotation 90 this is a
    90-degree clockwise rotation (the same as PIL ``rotate(270)``), confirmed
    on COM3 and COM6; it equals the display rotation mod 360.
    """
    return int(rotation_deg) % 360


def rotate_array_cw(arr: np.ndarray, deg: int) -> np.ndarray:
    """Rotate an (H, W, C) array clockwise by 0/90/180/270 degrees."""
    k = (int(deg) // 90) % 4
    if k == 0:
        return np.ascontiguousarray(arr)
    return np.ascontiguousarray(np.rot90(arr, k=-k))


def panel_to_logical_array(panel_arr: np.ndarray, rotation_deg: int) -> np.ndarray:
    return rotate_array_cw(panel_arr, panel_rotation_to_logical(rotation_deg))


def mask_to_bool(shape: Tuple[int, int], mask_rects: Optional[Iterable[Sequence[int]]]) -> np.ndarray:
    """Boolean mask True where pixels are excluded; rects are (x, y, w, h)."""
    h, w = shape[0], shape[1]
    mask = np.zeros((h, w), dtype=bool)
    for rect in mask_rects or []:
        if len(rect) != 4:
            continue
        x, y, rw, rh = (int(v) for v in rect)
        x0, y0 = max(0, x), max(0, y)
        x1, y1 = min(w, x + rw), min(h, y + rh)
        if x1 > x0 and y1 > y0:
            mask[y0:y1, x0:x1] = True
    return mask


def compare_panel_arrays(panel_arr: np.ndarray, tree_arr: np.ndarray,
                         tol: int = TOL_DIFF,
                         mask_rects: Optional[Iterable[Sequence[int]]] = None,
                         tile: int = 32) -> Tuple[Dict[str, object], np.ndarray]:
    """Compare panel (already rotated to logical) and tree RGB arrays.

    Returns ``(stats, diff_mask)``. Masked regions (header telemetry, input
    row/OSK) are excluded from counts and top regions.
    """
    stats: Dict[str, object] = {
        "shape_match": False,
        "aligned": False,
        "panel_shape": list(panel_arr.shape[:2]),
        "tree_shape": list(tree_arr.shape[:2]),
        "different": 0,
        "total": 0,
        "ratio": 1.0,
        "top_regions": [],
        "mask_rects": [list(map(int, r)) for r in (mask_rects or [])],
        "tol": int(tol),
    }
    if panel_arr.shape[:2] != tree_arr.shape[:2]:
        return stats, np.zeros((1, 1), dtype=bool)
    h, w = tree_arr.shape[:2]
    mask = mask_to_bool((h, w), mask_rects)
    delta_pixels = np.abs(panel_arr.astype(np.int16) - tree_arr.astype(np.int16)).max(axis=2)
    diff = (delta_pixels > tol) & (~mask)
    total = int((~mask).sum())
    different = int(diff.sum())
    ratio = float(different) / float(total) if total else 0.0
    regions = []
    tile = max(1, int(tile))
    for ty in range(0, h, tile):
        for tx in range(0, w, tile):
            y1, x1 = min(h, ty + tile), min(w, tx + tile)
            sub_diff = diff[ty:y1, tx:x1]
            sub_mask = mask[ty:y1, tx:x1]
            count = int(sub_diff.sum())
            if count == 0:
                continue
            avail = int((~sub_mask).sum())
            regions.append({
                "x": tx, "y": ty, "w": x1 - tx, "h": y1 - ty,
                "count": count,
                "ratio": (float(count) / float(avail)) if avail else 0.0,
            })
    regions.sort(key=lambda r: (-int(r["count"]), int(r["y"]), int(r["x"])))
    stats.update({
        "shape_match": True,
        "aligned": True,
        "different": different,
        "total": total,
        "ratio": ratio,
        "top_regions": regions[:5],
    })
    return stats, diff


def save_array_png(arr: np.ndarray, path: str) -> str:
    from PIL import Image
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    image = Image.fromarray(np.ascontiguousarray(arr, dtype=np.uint8), "RGB")
    image.save(path)
    return os.path.abspath(path)


def save_diff_png(tree_arr: np.ndarray, diff_mask: np.ndarray,
                  mask_bool: np.ndarray, path: str) -> str:
    """Save a visual diff: dimmed tree, differing pixels red, masked blue."""
    base = (tree_arr.astype(np.uint16) // 4).astype(np.uint8)
    out = base.copy()
    if mask_bool is not None and mask_bool.shape[:2] == out.shape[:2]:
        out[mask_bool] = (0, 0, 80)
    if diff_mask is not None and diff_mask.shape[:2] == out.shape[:2]:
        out[diff_mask] = (255, 0, 0)
    return save_array_png(out, path)


def compare_panel_bmps(panel_bmp: Bmp, tree_bmp: Bmp, rotation_deg: int,
                       tol: int = TOL_DIFF,
                       mask_rects: Optional[Iterable[Sequence[int]]] = None,
                       tile: int = 32) -> Tuple[Dict[str, object], np.ndarray]:
    """Rotate the native panel BMP by the expected display rotation and compare."""
    panel_arr = panel_to_logical_array(panel_bmp.array, rotation_deg)
    stats, diff = compare_panel_arrays(panel_arr, tree_bmp.array, tol=tol,
                                       mask_rects=mask_rects, tile=tile)
    stats["display_rotation_deg"] = int(rotation_deg)
    stats["panel_rotation_applied_deg"] = int(panel_rotation_to_logical(rotation_deg))
    return stats, diff


# ---------------------------------------------------------------------------
# Geometry helpers
# ---------------------------------------------------------------------------
def expected_current_resolution(native: Tuple[int, int], rotation_deg: int) -> Tuple[int, int]:
    nw, nh = int(native[0]), int(native[1])
    if (int(rotation_deg) % 360) in (90, 270):
        return (nh, nw)
    return (nw, nh)


def grid_origin_and_cell(viewport: Tuple[int, int, int, int],
                         cols: int, rows: int,
                         cell_w: int, cell_h: int) -> Tuple[int, int]:
    """Top-left pixel of the centred TUI grid inside the app viewport.

    ``viewport`` is ``(x, y, w, h)``. The firmware centres the label in the
    transcript content rect (tui_apply_layout: (cw-gw)/2, (ch-gh)/2).
    """
    vx, vy, vw, vh = (int(v) for v in viewport)
    gw = int(cols) * int(cell_w)
    gh = int(rows) * int(cell_h)
    return vx + max(0, (vw - gw) // 2), vy + max(0, (vh - gh) // 2)


def cell_box(geom: Dict[str, object], col: int, row: int,
             margin: int = 0) -> Tuple[int, int, int, int]:
    """Pixel box (x, y, w, h) of a 1-based TUI cell from parsed geometry."""
    viewport = geom.get("app_viewport") or (0, 0, 0, 0)
    cols = int(geom.get("cols") or 0)
    rows = int(geom.get("rows") or 0)
    cw = int(geom.get("cell_w") or 0)
    ch = int(geom.get("cell_h") or 0)
    ox, oy = grid_origin_and_cell(viewport, cols, rows, cw, ch)
    x = ox + (int(col) - 1) * cw - margin
    y = oy + (int(row) - 1) * ch - margin
    return x, y, cw + 2 * margin, ch + 2 * margin


def count_near_box(bmp: Bmp, box: Tuple[int, int, int, int],
                   rgb: Tuple[int, int, int], tol: int = TOL_TEXT) -> int:
    x, y, w, h = box
    x0, y0 = max(0, int(x)), max(0, int(y))
    x1, y1 = min(bmp.width, int(x) + int(w)), min(bmp.height, int(y) + int(h))
    if x1 <= x0 or y1 <= y0:
        return 0
    block = bmp.array[y0:y1, x0:x1].astype(np.int16)
    delta = np.abs(block - np.array(rgb, dtype=np.int16)).max(axis=2)
    return int((delta <= tol).sum())


def count_non_background(bmp: Bmp, box: Tuple[int, int, int, int],
                         bg: Tuple[int, int, int], tol: int = TOL_DIFF) -> int:
    x, y, w, h = box
    x0, y0 = max(0, int(x)), max(0, int(y))
    x1, y1 = min(bmp.width, int(x) + int(w)), min(bmp.height, int(y) + int(h))
    if x1 <= x0 or y1 <= y0:
        return 0
    block = bmp.array[y0:y1, x0:x1].astype(np.int16)
    delta = np.abs(block - np.array(bg, dtype=np.int16)).max(axis=2)
    return int((delta > tol).sum())


# ---------------------------------------------------------------------------
# Firmware output parsers
# ---------------------------------------------------------------------------
def strip_prompt(line: str) -> str:
    return PROMPT_PREFIX_RE.sub("", line.replace("\r", ""))


def parse_ui_state(text: str) -> Optional[Dict[str, str]]:
    """Parse one ``ui state /b`` line into its key=value fields."""
    for raw in str(text).splitlines():
        line = strip_prompt(raw).strip()
        if "modal=" not in line:
            continue
        # Split on whitespace before a known key= token; values such as
        # input= may themselves contain spaces (or be empty).
        known = ("modal", "keyboard", "mode", "editor", "modified", "row",
                 "col", "lines", "readonly", "preview", "wrap", "nav",
                 "path", "input", "ghost", "search", "cursor", "link")
        pattern = r"(%s)=" % "|".join(known)
        matches = list(re.finditer(pattern, line))
        if not matches:
            continue
        out: Dict[str, str] = {}
        for i, m in enumerate(matches):
            key = m.group(1)
            start = m.end()
            end = matches[i + 1].start() if i + 1 < len(matches) else len(line)
            value = line[start:end].rstrip()
            out[key] = value
        return out
    return None


def parse_keyboard_status(text: str) -> Optional[Dict[str, object]]:
    m = re.search(r"keyboard:\s*(visible|hidden),\s*mode=(\d+),"
                  r"\s*height=(-?\d+),\s*external=(\w+)", str(text))
    if not m:
        return None
    return {"visible": m.group(1) == "visible", "visibility": m.group(1),
            "mode": int(m.group(2)), "height": int(m.group(3)),
            "external": m.group(4)}


def parse_header_status(text: str) -> Optional[Dict[str, object]]:
    s = str(text)
    out: Dict[str, object] = {}
    m = re.search(r"header\.mode=(\w+)", s)
    if m:
        out["mode"] = m.group(1)
    m = re.search(r"header\.height=(\d+)", s)
    if m:
        out["height"] = int(m.group(1))
    m = re.search(r"header\.visible=(ON|OFF)", s, re.IGNORECASE)
    if m:
        out["visible"] = m.group(1).upper() == "ON"
    m = re.search(r"header\.status_style=(\w+)", s)
    if m:
        out["status_style"] = m.group(1)
    m = re.search(r"header\.levels=status:(\d+) sys:(\d+) font:(\d+) "
                  r"center:(on|off)", s)
    if m:
        out["levels"] = {"status": int(m.group(1)), "sys": int(m.group(2)),
                         "font": int(m.group(3)),
                         "center": m.group(4) == "on"}
    m = re.search(r"header\.widths=screen:(\d+) want:(\d+)/(\d+)/(\d+) "
                  r"actual:(\d+)/(\d+)/(\d+)", s)
    if m:
        vals = [int(v) for v in m.groups()]
        out["widths"] = {
            "screen": vals[0],
            "want": {"left": vals[1], "center": vals[2], "right": vals[3]},
            "actual": {"left": vals[4], "center": vals[5], "right": vals[6]},
        }
    return out or None


def header_fit_problem(header: Optional[Dict[str, object]]) -> Tuple[bool, str]:
    """Validate header width accounting (no overflow / saturation)."""
    if not header or "widths" not in header:
        return False, "header.widths missing"
    widths = header["widths"]
    screen = int(widths["screen"])
    actual = widths["actual"]
    parts = [int(actual["left"]), int(actual["center"]), int(actual["right"])]
    if screen <= 0:
        return False, "screen width %d" % screen
    if any(v < 0 for v in parts):
        return False, "negative panel width %r" % parts
    total = sum(parts)
    free = screen - total
    if free < 0:
        return False, "panels overlap: %d > screen %d" % (total, screen)
    if header.get("visible", True) and total <= 0:
        return False, "visible header reports zero-width panels"
    return True, "screen=%d actual=%r free=%d" % (screen, parts, free)


def parse_windows_info(text: str) -> Optional[Dict[str, object]]:
    s = str(text)
    out: Dict[str, object] = {"rects": {}}
    m = re.search(r"windows\.display:\s*(\d+)\s*x\s*(\d+)", s)
    if m:
        out["display"] = (int(m.group(1)), int(m.group(2)))
    for m in re.finditer(r"windows\.(header|transcript|input_row|keyboard):"
                         r"\s*x=(-?\d+)\s+y=(-?\d+)\s+w=(-?\d+)\s+h=(-?\d+)", s):
        out["rects"][m.group(1)] = {
            "x": int(m.group(2)), "y": int(m.group(3)),
            "w": int(m.group(4)), "h": int(m.group(5)),
        }
    if "display" not in out or not out["rects"]:
        return None
    return out


def parse_display_info(text: str) -> Optional[Dict[str, object]]:
    s = str(text)
    out: Dict[str, object] = {}
    m = re.search(r"display:\s*(\d+)\s*x\s*(\d+)\s*\(native\s*(\d+)\s*x\s*(\d+)\),"
                  r"\s*([^,\n]+),", s)
    if not m:
        return None
    out["current"] = (int(m.group(1)), int(m.group(2)))
    out["native"] = (int(m.group(3)), int(m.group(4)))
    out["panel_driver"] = m.group(5).strip()
    m = re.search(r"display\.state:\s*brightness=(\d+)%\s+rotation=(\d+)\s+"
                  r"power=(\w+)\s+refresh=(\d+)Hz", s)
    if m:
        out["brightness"] = int(m.group(1))
        out["rotation"] = int(m.group(2))
        out["power"] = m.group(3)
        out["refresh_hz"] = int(m.group(4))
    m = re.search(r"display\.timing:\s*pclk=(\d+)MHz,\s*lanes=(\d+),"
                  r"\s*bitrate=(\d+)Mbps", s)
    if m:
        out["pclk_mhz"] = int(m.group(1))
        out["lanes"] = int(m.group(2))
        out["bitrate_mbps"] = int(m.group(3))
    m = re.search(r"display\.buffer:\s*draw=(\d+),\s*double=(\d),"
                  r"\s*dma=(\d),\s*spiram=(\d),\s*sw_rotate=(\d)", s)
    if m:
        out["buffer"] = {
            "draw": int(m.group(1)), "double": int(m.group(2)),
            "dma": int(m.group(3)), "spiram": int(m.group(4)),
            "sw_rotate": int(m.group(5)),
        }
    m = re.search(r"display\.touch:\s*(\S+)\s+on\s+I2C(\d+)", s)
    if m:
        out["touch_driver"] = m.group(1)
    return out


def parse_display_resolution(text: str) -> Optional[Dict[str, object]]:
    m = re.search(r"display\.resolution:\s*(\d+)\s*x\s*(\d+)\s*"
                  r"\(native\s*(\d+)\s*x\s*(\d+)\)", str(text))
    if not m:
        return None
    return {"current": (int(m.group(1)), int(m.group(2))),
            "native": (int(m.group(3)), int(m.group(4)))}


def parse_display_refresh(text: str) -> Optional[Dict[str, int]]:
    m = re.search(r"display\.refresh:\s*target=(\d+)Hz\s+current=(\d+)Hz\s+"
                  r"pclk=(\d+)MHz\s+dsi_bitrate=(\d+)Mbps", str(text))
    if not m:
        return None
    return {"target_hz": int(m.group(1)), "current_hz": int(m.group(2)),
            "pclk_mhz": int(m.group(3)), "bitrate_mbps": int(m.group(4))}


def parse_tui_status(text: str) -> Optional[Dict[str, object]]:
    # The first output line is legally glued to the prompt
    # ("PS /sdcard> tui active"); strip prompt prefixes on every line.
    s = "\n".join(strip_prompt(raw) for raw in str(text).splitlines())
    out: Dict[str, object] = {}
    m = re.search(r"(?m)^\s*tui\s+(active|inactive)\s*$", s)
    if m:
        out["tui"] = m.group(1)
    m = re.search(r"(?m)^\s*fullscreen\s+(on|off)\s*$", s)
    if m:
        out["fullscreen"] = m.group(1)
    m = re.search(r"transcript rect\s+(\d+)x(\d+)\s+at\s+(-?\d+),(-?\d+)", s)
    if m:
        out["transcript_rect"] = (int(m.group(1)), int(m.group(2)),
                                  int(m.group(3)), int(m.group(4)))
    m = re.search(r"cols/rows\s+(\d+)\s*x\s*(\d+)", s)
    if m:
        out["cols"], out["rows"] = int(m.group(1)), int(m.group(2))
    m = re.search(r"app viewport\s+(\d+)x(\d+)\s+at\s+(-?\d+),(-?\d+)", s)
    if m:
        out["app_viewport"] = (int(m.group(3)), int(m.group(4)),
                               int(m.group(1)), int(m.group(2)))
    m = re.search(r"grid fit\s+(\d+)x(\d+)\s*->\s*(\d+)\s*x\s*(\d+),"
                  r"\s*cell\s+(\d+)x(\d+)", s)
    if m:
        out["grid_fit"] = {
            "viewport": (int(m.group(1)), int(m.group(2))),
            "cols": int(m.group(3)), "rows": int(m.group(4)),
            "cell_w": int(m.group(5)), "cell_h": int(m.group(6)),
        }
    m = re.search(r"cell font\s+(\d+)x(\d+)", s)
    if m:
        out["cell_w"], out["cell_h"] = int(m.group(1)), int(m.group(2))
    return out or None


def parse_display_size_from_sysinfo(text: str) -> Optional[Tuple[int, int]]:
    m = re.search(r"display:\s*(\d+)\s*x\s*(\d+)", str(text))
    if not m:
        return None
    return (int(m.group(1)), int(m.group(2)))


def parse_rotation_from_sysinfo(text: str) -> Optional[int]:
    m = re.search(r"rotation=(\d+)", str(text))
    return int(m.group(1)) if m else None


# ---------------------------------------------------------------------------
# `tui dump [from] [to] [/a]` parser
# ---------------------------------------------------------------------------
def parse_tui_dump(text: str) -> Dict[str, object]:
    """Parse a ``tui dump`` response into rows + ``NNN@start-end:fg`` runs."""
    out: Dict[str, object] = {
        "cols": None, "from": None, "to": None,
        "rows": {}, "runs": {}, "ended": False,
    }
    for raw in str(text).splitlines():
        line = strip_prompt(raw)
        m = re.match(r"tui\.dump\s+cols=(\d+)\s+from=(\d+)\s+to=(\d+)", line)
        if m:
            out["cols"] = int(m.group(1))
            out["from"] = int(m.group(2))
            out["to"] = int(m.group(3))
            continue
        if line.strip() == "tui.dump.end":
            out["ended"] = True
            continue
        m = re.match(r"^(\d{3})\|(.*)$", line)
        if m:
            out["rows"][int(m.group(1))] = m.group(2)
            continue
        m = re.match(r"^(\d{3})@(.*)$", line)
        if m:
            row = int(m.group(1))
            runs = []
            for rm in re.finditer(r"(\d+)-(\d+):(-?\d+)", m.group(2)):
                runs.append({
                    "start": int(rm.group(1)),
                    "end": int(rm.group(2)),
                    "fg": int(rm.group(3)),
                })
            out["runs"][row] = runs
    return out


def tui_dump_cell_fg(dump: Dict[str, object], row: int, col: int) -> Optional[int]:
    for run in dump.get("runs", {}).get(int(row), []):
        if int(run["start"]) <= int(col) <= int(run["end"]):
            return int(run["fg"])
    return None


def tui_dump_fg_for_token(dump: Dict[str, object], row: int,
                          token: str) -> Optional[int]:
    """Uniform fg index covering ``token`` on ``row`` (ASCII cell columns)."""
    text = dump.get("rows", {}).get(int(row))
    if text is None or token not in text:
        return None
    start_col = text.index(token) + 1
    values = {tui_dump_cell_fg(dump, row, start_col + i)
              for i in range(len(token))}
    if len(values) != 1:
        return None
    return next(iter(values))


# ---------------------------------------------------------------------------
# Console-local command helper (while a modal blocks the worker)
# ---------------------------------------------------------------------------
def console_command(device, line: str, timeout: float = 4.0,
                    quiet: float = 0.25) -> str:
    """Send a console-local line and drain its reply without a marker.

    Used only for commands the firmware's console-reader task claims while a
    modal owns the worker (``ui state``, ``ui targets``, ``tui status``).
    """
    session = device.session
    session.reset_input()
    session.write_line(line)
    chunks: List[str] = []
    end = time.time() + max(0.5, float(timeout))
    last = time.time()
    while time.time() < end:
        chunk = session.read_for(0.15)
        if chunk:
            chunks.append(chunk)
            last = time.time()
        elif chunks and (time.time() - last) >= quiet:
            break
    return "".join(chunks)


def wait_modal(device, want: str, timeout: float = 6.0):
    """Poll ``ui state /b`` until ``modal=<want>``; return (state, text)."""
    end = time.time() + max(0.5, float(timeout))
    text = ""
    state = "?"
    while time.time() < end:
        text = console_command(device, "ui state /b", timeout=2.0)
        parsed = parse_ui_state(text)
        if parsed and "modal" in parsed:
            state = parsed["modal"]
            if state == want:
                return state, text
        time.sleep(0.2)
    return state, text


def parse_ui_targets(text: str) -> List[Dict[str, object]]:
    """Parse ``ui targets`` rows: id x y w h name."""
    rows = []
    for raw in str(text).splitlines():
        line = strip_prompt(raw)
        m = re.match(r"\s*(\d+)\s+(-?\d+)\s+(-?\d+)\s+(\d+)\s+(\d+)\s+(.+?)\s*$",
                     line)
        if m:
            rows.append({
                "id": int(m.group(1)), "x": int(m.group(2)),
                "y": int(m.group(3)), "w": int(m.group(4)),
                "h": int(m.group(5)), "name": m.group(6),
            })
    return rows


# ---------------------------------------------------------------------------
# Safe console queries
# ---------------------------------------------------------------------------
def safe_run(device, cmd: str, timeout: float = 30.0, settle: float = 0.0) -> str:
    """Run a command, returning '' on failure (callers assert presence)."""
    try:
        return device.run(cmd, timeout=timeout, settle=settle)
    except Exception as exc:  # noqa: BLE001 - a probe records the failure
        return ""


def read_display_rotation(device) -> Tuple[int, Optional[Dict[str, object]]]:
    """Read the live display rotation degrees and parsed display info."""
    text = safe_run(device, "display info", timeout=25)
    info = parse_display_info(text)
    if info and "rotation" in info:
        return int(info["rotation"]), info
    rot = parse_rotation_from_sysinfo(device.sysinfo())
    return (int(rot) if rot is not None else 0), info


def collect_layout_state(device) -> Dict[str, object]:
    """Read layout metadata used to derive comparison masks and invariants."""
    ui_text = safe_run(device, "ui state /b", timeout=20)
    header_text = safe_run(device, "header status", timeout=20)
    windows_text = safe_run(device, "windows info", timeout=20)
    keyboard_text = safe_run(device, "keyboard status", timeout=20)
    tui_text = safe_run(device, "tui status", timeout=20)
    return {
        "ui_state": parse_ui_state(ui_text),
        "header": parse_header_status(header_text),
        "windows": parse_windows_info(windows_text),
        "keyboard": parse_keyboard_status(keyboard_text),
        "tui": parse_tui_status(tui_text),
        "raw": {
            "ui_state": ui_text,
            "header": header_text,
            "windows": windows_text,
            "keyboard": keyboard_text,
            "tui": tui_text,
        },
    }


def mask_rects_from_layout(layout: Dict[str, object]) -> List[Tuple[int, int, int, int]]:
    """Transient chrome bands to exclude from panel/tree pixel comparisons.

    Header telemetry (clock/RAM/CPU) and the input row / OSK toolbar change
    between two captures; everything else must match. Rects come from
    ``windows info`` (header, input_row, keyboard) and ``header status``.
    """
    rects: List[Tuple[int, int, int, int]] = []
    header = layout.get("header") or {}
    windows = layout.get("windows") or {}
    wrects = windows.get("rects") if windows else None
    if wrects:
        for name in ("header", "input_row", "keyboard"):
            rect = wrects.get(name)
            if not rect:
                continue
            if name == "header" and header.get("visible") is False:
                continue
            if int(rect.get("w", 0)) > 0 and int(rect.get("h", 0)) > 0:
                rects.append((int(rect["x"]), int(rect["y"]),
                              int(rect["w"]), int(rect["h"])))
    elif header.get("visible") and header.get("height"):
        rects.append((0, 0, 4096, int(header["height"])))
    return rects


def wait_quiet(device, budget: float = 4.0, floor: float = 0.8) -> bool:
    try:
        return device.wait_quiet(budget, floor)
    except Exception:  # noqa: BLE001 - legacy/mock devices may not expose it
        try:
            device.session.quiet_for(budget, floor)
            return True
        except Exception:  # noqa: BLE001
            return False


# ---------------------------------------------------------------------------
# Panel-truth capture (same-state batch: /panel then bare screenshot stream)
# ---------------------------------------------------------------------------
def capture_panel_truth(device, out_dir: str, prefix: str = "panel",
                        mask_rects: Optional[Sequence[Sequence[int]]] = None,
                        max_diff_ratio: float = 0.02,
                        tag: Optional[str] = None,
                        tol: int = TOL_DIFF,
                        prelude: Optional[Sequence[str]] = None,
                        epilogue: Optional[Sequence[str]] = None,
                        ) -> Dict[str, object]:
    """Capture the native panel framebuffer and the LVGL tree in one state.

    A tiny ``@echo off`` batch writes ``screenshot /panel <file>`` followed
    immediately by the silent bare ``screenshot`` stream (no prompt echo or
    scroll between the two captures); the file is pulled only after the batch
    ends. The panel image is rotated by the expected display rotation and
    compared against the tree with the header/input-row/OSK bands masked.
    """
    os.makedirs(out_dir, exist_ok=True)
    out_dir = os.path.abspath(out_dir)
    checks: List[Dict[str, object]] = []
    artifacts: List[str] = []
    data: Dict[str, object] = {}
    if tag is None:
        short = re.sub(r"[^A-Za-z0-9]", "", prefix).upper()[:5] or "X"
        tag = "P4D%s" % short
    tag = tag[:8]
    bat_name = tag + ".BAT"
    bmp_name = tag + ".BMP"
    lines = ["@echo off"]
    if prelude:
        lines.extend(prelude)
    # Let any transcript scroll/repaint animation settle before the two
    # captures: typing the batch line itself scrolls a full transcript and a
    # capture taken mid-animation reads a half-scrolled frame (the probe diff
    # then flags every text row). A caller's own settle delay is kept too.
    if not any(str(x).strip().lower().startswith("delay ")
               for x in (prelude or [])):
        lines.append("delay 300")
    lines += ["screenshot /panel %s" % bmp_name, "screenshot"]
    if epilogue:
        lines.extend(epilogue)
    bat_body = ("\r\n".join(lines) + "\r\n").encode("utf-8")

    layout = collect_layout_state(device) if mask_rects is None else {}
    if mask_rects is None:
        mask_rects = mask_rects_from_layout(layout) if layout else []
        data["layout"] = {k: layout.get(k) for k in
                          ("ui_state", "header", "windows", "keyboard", "tui")}
    data["mask_rects"] = [list(map(int, r)) for r in mask_rects]
    rotation, display_info = read_display_rotation(device)
    data["display_rotation_deg"] = rotation
    data["display_info"] = display_info

    tree_raw = None
    panel_raw = None
    capture_error = ""
    try:
        wait_quiet(device, budget=4.0, floor=0.8)
        device.push_file(bat_name, bat_body)
        session = device.session
        session.reset_input()
        session.write_line(bat_name)
        tree_raw = session.read_binary_frame(b"BMPX", 60.0, 120.0, stall=90.0)
        # The batch ends right after the streaming capture; a marker-synced
        # command proves the worker is free before the SD pull.
        safe_run(device, "echo P4DIAGCAPDONE", timeout=30)
        panel_raw = device.pull_file(bmp_name)
    except Exception as exc:  # noqa: BLE001 - degraded probe records a check
        capture_error = "%s: %s" % (type(exc).__name__, exc)
    finally:
        safe_run(device, "del /f %s" % bat_name, timeout=20)
        safe_run(device, "del /f %s" % bmp_name, timeout=20)

    if capture_error:
        checks.append(check("panel: capture batch completed", False,
                            capture_error))

    tree_bmp = None
    panel_bmp = None
    if tree_raw:
        try:
            tree_bmp = parse_bmp(tree_raw)
            path = os.path.join(out_dir, prefix + "_tree.bmp")
            with open(path, "wb") as fh:
                fh.write(tree_raw)
            artifacts.append(path)
            png = tree_bmp.save_png(os.path.join(out_dir, prefix + "_tree.png"))
            artifacts.append(png)
        except Exception as exc:  # noqa: BLE001
            checks.append(check("panel: tree screenshot parses", False,
                                "%s: %s" % (type(exc).__name__, exc)))
            tree_bmp = None
    checks.append(check("panel: tree screenshot captured",
                        tree_bmp is not None,
                        ("%dx%d" % (tree_bmp.width, tree_bmp.height))
                        if tree_bmp is not None else
                        (capture_error or "no BMPX frame")))

    panel_ok = False
    if panel_raw:
        try:
            panel_bmp = parse_bmp(panel_raw)
            path = os.path.join(out_dir, prefix + "_panel.bmp")
            with open(path, "wb") as fh:
                fh.write(panel_raw)
            artifacts.append(path)
            png = panel_bmp.save_png(os.path.join(out_dir, prefix + "_panel.png"))
            artifacts.append(png)
            panel_ok = panel_bmp.width > 0 and panel_bmp.height > 0
        except Exception as exc:  # noqa: BLE001
            checks.append(check("panel: /panel framebuffer parses", False,
                                "%s: %s" % (type(exc).__name__, exc)))
            panel_bmp = None
    checks.append(check(
        "panel: capture succeeded (screenshot /panel)",
        panel_ok,
        ("%dx%d bytes=%d" % (panel_bmp.width, panel_bmp.height, len(panel_raw)))
        if panel_ok and panel_bmp is not None else
        (capture_error or "no panel BMP pulled")))

    if panel_bmp is None or tree_bmp is None:
        data["diff"] = {"aligned": False, "reason": "missing capture"}
        return {"checks": checks, "artifacts": artifacts, "data": data,
                "ok": all(c["ok"] for c in checks),
                "tree_bmp": tree_bmp, "panel_bmp": panel_bmp}

    native = None
    if display_info and display_info.get("native"):
        native = tuple(display_info["native"])
    native_ok = (native is None or (panel_bmp.width, panel_bmp.height) == native)
    checks.append(check(
        "panel: framebuffer is native-oriented",
        native_ok,
        "panel=%dx%d expected_native=%r" % (
            panel_bmp.width, panel_bmp.height, native)))

    applied_deg = panel_rotation_to_logical(rotation)
    aligned = panel_to_logical_array(panel_bmp.array, rotation)
    orientation_ok = aligned.shape[:2] == tree_bmp.array.shape[:2]
    checks.append(check(
        "panel: orientation aligns with the logical tree",
        orientation_ok,
        "display rotation=%d -> panel rotated %d deg; panel(logical)=%dx%d "
        "tree=%dx%d" % (
            rotation, applied_deg, aligned.shape[1], aligned.shape[0],
            tree_bmp.width, tree_bmp.height)))

    if orientation_ok:
        stats, diff_mask = compare_panel_arrays(
            aligned, tree_bmp.array, tol=tol, mask_rects=mask_rects)
        stats["display_rotation_deg"] = rotation
        stats["panel_rotation_applied_deg"] = applied_deg
        data["diff"] = stats
        mask_bool = mask_to_bool(aligned.shape[:2], mask_rects)
        aligned_png = save_array_png(aligned, os.path.join(
            out_dir, prefix + "_panel_logical.png"))
        artifacts.append(aligned_png)
        diff_png = save_diff_png(tree_bmp.array, diff_mask, mask_bool,
                                 os.path.join(out_dir, prefix + "_diff.png"))
        artifacts.append(diff_png)
        ratio = float(stats["ratio"])
        regions = stats.get("top_regions") or []
        top_text = ", ".join(
            "%dx%d@%d,%d:%d" % (r["w"], r["h"], r["x"], r["y"], r["count"])
            for r in regions[:3])
        checks.append(check(
            "panel: panel and tree pixels agree outside masked chrome",
            ratio <= max_diff_ratio,
            "different=%d/%d ratio=%.5f threshold=%.3f masked=%r top=%s" % (
                int(stats["different"]), int(stats["total"]), ratio,
                max_diff_ratio, list(mask_rects), top_text or "(none)")))
    else:
        data["diff"] = {
            "aligned": False,
            "panel_native": [panel_bmp.width, panel_bmp.height],
            "tree": [tree_bmp.width, tree_bmp.height],
            "display_rotation_deg": rotation,
            "panel_rotation_applied_deg": applied_deg,
        }
        checks.append(check(
            "panel: panel and tree pixels agree outside masked chrome",
            False, "dimensions do not match after expected rotation %d" %
            applied_deg))

    data["panel_native"] = [panel_bmp.width, panel_bmp.height]
    data["tree"] = [tree_bmp.width, tree_bmp.height]
    return {"checks": checks, "artifacts": artifacts, "data": data,
            "ok": all(c["ok"] for c in checks),
            "tree_bmp": tree_bmp, "panel_bmp": panel_bmp}
