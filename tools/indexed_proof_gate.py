#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""indexed_proof_gate.py - board-free proof family for the indexed canvas.

This is a SEPARATE proof family for the new 320x200 / 256-colour Mode-13h-style
canvas. It does not weaken the DOS identity gates: the PNGs it owns live in
``docs/assets/indexed/``, outside ``screenshots/web`` and outside the
``APP_PROOFS`` tuple of ``tools/visual_proof_gate.py``, so that gate's auto-glob
never sees them.

What ``--check`` does (no board, no serial port):

  1. compiles the REAL ``components/gfx/gfx.c`` (the ONE raster core, which now
     owns the gfx_vga_* API) and the REAL ``components/ansi/ansi.c`` (the ONE
     committed 16-colour CGA table) with the tiny libc allocator stubs under
     ``tools/host/fixtures/indexed-canvas/stubs``;
  2. runs ``indexed_canvas_host.c``, which paints a deterministic scene only
     through gfx_vga_init/default_palette/palette_set/pixel/fill/blit_rgb565/
     refresh/vram/palette and the existing RGB565 primitives - it never defines
     a second VRAM buffer, palette, surface or quantiser;
  3. checks the harness report and raw dumps: exactly 320*200 index bytes, a
     256-entry palette whose slots 0..15 equal the shipped CGA colours, an
     index histogram with more than one distinct index, and the SHA-256 of the
     RAW index buffer;
  4. expands indices through that palette into RGB, and validates the two
     committed proof PNGs through the ONE host pixel model
     (``p4test.screenshot.Bmp``) with committed 24x24 signatures.

``--update`` regenerates expected.json and the two PNGs from a fresh real-core
run. ``--self-test`` runs red canaries on synthetic data only; it never needs
the core API and never touches a fixture on disk.

PROVENANCE: these are HOST proofs, not device captures. A pass is a board-free
pre-gate only; ``harness.md`` section 0 still governs hardware sign-off.

Usage:
    python tools/indexed_proof_gate.py --check
    python tools/indexed_proof_gate.py --update
    python tools/indexed_proof_gate.py --self-test
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from collections import Counter
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
FIXTURES = TOOLS / "host" / "fixtures" / "indexed-canvas"
STUBS = FIXTURES / "stubs"
HARNESS = FIXTURES / "indexed_canvas_host.c"
EXPECTED = FIXTURES / "expected.json"
PROOFS = ROOT / "docs" / "assets" / "indexed"
CANVAS_PNG = "indexed-canvas.png"
PALETTE_PNG = "indexed-palette.png"

W, H, PAL_N = 320, 200, 256
VN = W * H
SCHEMA = 1
CUSTOM_IDX = 200
CUSTOM_RGB = 0x0012FE34
DUP_L1 = 8

# Capability proof constants (also hard-coded in the host harness). A game
# column is a bounded index write; the colormap translates source bytes.
CAP_CMAP = (5, 3, 6, 1, 7, 2, 0, 4)
CAP_SRC = (0, 1, 2, 3, 4, 5, 6, 7)
CAP_X, CAP_Y, CAP_H = 10, 20, 8
CAP_PAL_IDX = 9
CAP_PAL_RGB = 0x00ABCDEF
CAP_PRE = "pal_before.bin"
CAP_POST = "pal_after.bin"

BEGIN = "[INDEXED] begin"
END = "[INDEXED] done"
API_KEYS = ("init", "defaults", "palette_set", "pixel", "fill", "blit",
            "refresh", "vram")
REQUIRED_API = (
    "gfx_vga_init", "gfx_vga_default_palette", "gfx_vga_palette_set",
    "gfx_vga_pixel", "gfx_vga_fill", "gfx_vga_blit_rgb565",
    "gfx_vga_refresh", "gfx_vga_vram", "gfx_vga_palette",
    # Bounded game capabilities: all on the ONE canvas, no new renderer.
    "gfx_vga_vram_mut", "gfx_vga_dirty", "gfx_vga_dirty_clear",
    "gfx_vga_dirty_rect", "gfx_vga_column", "gfx_vga_expand_row",
)
# A second raster path would have to smuggle in its own buffer or write straight
# into the one surface. The harness must never do either. Writes through the
# CONST accessors are forbidden too; the blessed mutable accessor plus a dirty
# declaration is the only sanctioned direct-index path.
FORBIDDEN_HARNESS = (
    re.compile(r"\buint8_t\s+\w*vram\w*\s*\["),
    re.compile(r"\buint32_t\s+\w*palette\w*\s*\["),
    re.compile(r"\bvga\.px\s*\["),
    re.compile(r"\bvga\.vga_vram\s*\["),
    re.compile(r"\bstatic\s+uint8_t\s+\w*nearest\w*\s*\("),
    re.compile(r"\bgfx_vga_vram\s*\([^)]*\)\s*\[[^\]]*\]\s*=(?!=)"),
    re.compile(r"\bgfx_vga_palette\s*\([^)]*\)\s*\[[^\]]*\]\s*=(?!=)"),
)


class GateError(RuntimeError):
    """Any condition that must make the gate red."""


# ---------------------------------------------------------------------------
# The ONE committed 16-colour CGA table, read from its source (never copied).
# ---------------------------------------------------------------------------
def shipped_cga() -> List[Tuple[int, int, int]]:
    text = (ROOT / "components" / "ansi" / "ansi.c").read_text(
        encoding="utf-8", errors="replace")
    match = re.search(r"s_cga_rgb\s*\[16\]\s*=\s*\{(.*?)\}", text, re.S)
    if match is None:
        raise GateError("cannot find the committed CGA table in ansi.c")
    words = re.findall(r"0x([0-9A-Fa-f]{6})", match.group(1))
    if len(words) != 16:
        raise GateError("committed CGA table has %d entries, want 16" % len(words))
    return [tuple(int(word[i:i + 2], 16) for i in (0, 2, 4)) for word in words]


# ---------------------------------------------------------------------------
# Source contract: real API, one raster path, no second surface/buffer.
# ---------------------------------------------------------------------------
def check_sources(texts: Dict[str, str]) -> List[str]:
    fails: List[str] = []
    harness, header, raster = texts["harness"], texts["header"], texts["raster"]
    for api in REQUIRED_API:
        if api + "(" not in harness:
            fails.append("harness never calls " + api)
        if api + "(" not in header:
            fails.append("core API not present: gfx.h lacks " + api)
        if api + "(" not in raster:
            fails.append("core API not present: gfx.c lacks " + api)
    if '../../../../components/gfx/gfx.c' not in harness:
        fails.append("harness does not compile the real gfx.c")
    # The core may include ansi.h directly or use the __has_include-guarded
    # weak-declaration fallback; either way it must call the ONE CGA source
    # and must never carry a private 16-entry CGA literal.
    has_ansi_header = 'include "ansi.h"' in raster
    has_weak_fallback = "ansi_cga_color(uint8_t index) __attribute__((weak))" in raster
    if not (has_ansi_header or has_weak_fallback) or "ansi_cga_color(" not in raster:
        fails.append("raster does not use the one committed CGA source")
    if re.search(r"(?:s_cga_rgb|cga)\s*\[16\]\s*=\s*\{", raster):
        fails.append("private CGA palette table in gfx.c")
    if "gfx_surface_alloc(" not in harness:
        fails.append("harness does not allocate the one RGB565 source")
    if sum(harness.count("gfx_surface_" + n + "(")
           for n in ("pixel", "rect", "circle", "hline", "clear", "blit")) < 3:
        fails.append("harness does not paint through the one raster core")
    if header.count("uint8_t *vga_vram;") != 1:
        fails.append("second indexed surface/VRAM field in gfx.h")
    if header.count("uint16_t *px;") != 1:
        fails.append("second RGB565 surface type in gfx.h")
    for pattern in FORBIDDEN_HARNESS:
        if pattern.search(harness):
            fails.append("second raster path in harness: %s" % pattern.pattern)
    return fails


def read_sources() -> Dict[str, str]:
    return {
        "harness": HARNESS.read_text(encoding="utf-8", errors="replace"),
        "header": (ROOT / "components" / "gfx" / "gfx.h").read_text(
            encoding="utf-8", errors="replace"),
        "raster": (ROOT / "components" / "gfx" / "gfx.c").read_text(
            encoding="utf-8", errors="replace"),
    }


# ---------------------------------------------------------------------------
# Compile + run the real core. Only ESP allocator headers are substituted.
# ---------------------------------------------------------------------------
def host_compiler() -> Tuple[List[str], bool]:
    cc = shutil.which("gcc") or shutil.which("cc")
    if cc:
        return [cc], False
    wsl = shutil.which("wsl.exe") or shutil.which("wsl")
    if wsl:
        return [wsl, "--exec", "gcc"], True
    raise GateError("no C compiler found (gcc/cc on PATH, or wsl.exe with gcc)")


def wsl_path(path: Path) -> str:
    text = str(path.resolve()).replace("\\", "/")
    match = re.match(r"^([A-Za-z]):/(.*)$", text)
    if match:
        return "/mnt/%s/%s" % (match.group(1).lower(), match.group(2))
    return text


def compile_harness(build: Path) -> Tuple[Path, bool]:
    build.mkdir(parents=True, exist_ok=True)
    cc, wsl = host_compiler()
    exe = build / ("indexed_canvas_host.exe" if os.name == "nt" and not wsl
                   else "indexed_canvas_host")

    def p(path: Path) -> str:
        return wsl_path(path) if wsl else str(path)

    cmd = list(cc) + [
        "-std=c11", "-O0", "-Wall", "-D_GNU_SOURCE",
        "-I" + p(STUBS),
        "-I" + p(ROOT / "components" / "gfx"),
        "-I" + p(ROOT / "components" / "ansi"),
        "-I" + p(ROOT / "components" / "strutil" / "include"),
        "-I" + p(ROOT),
        p(HARNESS),
        p(ROOT / "components" / "ansi" / "ansi.c"),
        p(ROOT / "components" / "strutil" / "strutil.c"),
        "-lm", "-o", p(exe),
    ]
    try:
        proc = subprocess.run(cmd, cwd=str(ROOT), capture_output=True,
                              text=True, errors="replace", timeout=180)
    except OSError as exc:
        raise GateError("cannot invoke the C compiler: %s" % exc)
    except subprocess.TimeoutExpired:
        raise GateError("harness compile timed out")
    if proc.returncode != 0:
        raise GateError("harness compile failed (core API not integrated?):\n%s"
                        % (proc.stderr or proc.stdout)[-2000:])
    return exe, wsl


def run_harness(exe: Path, out_dir: Path, wsl: bool) -> str:
    out_dir.mkdir(parents=True, exist_ok=True)
    cmd = ([wsl_path(exe)] if wsl else [str(exe)])
    cmd += [wsl_path(out_dir) if wsl else str(out_dir)]
    try:
        proc = subprocess.run(cmd, cwd=str(ROOT), capture_output=True,
                              text=True, encoding="utf-8", errors="replace",
                              timeout=60)
    except OSError as exc:
        raise GateError("cannot run the harness: %s" % exc)
    except subprocess.TimeoutExpired:
        raise GateError("harness timed out")
    if proc.returncode != 0:
        raise GateError("harness exited %d: %s"
                        % (proc.returncode, (proc.stderr or "")[-600:]))
    return proc.stdout


# ---------------------------------------------------------------------------
# Harness report. Parsing is strict so a stale/vacuous report cannot pass.
# ---------------------------------------------------------------------------
@dataclass
class Report:
    width: int
    height: int
    palette: int
    api: Dict[str, int]
    dumps: Dict[str, int]
    override_idx: int
    override_rgb: str
    max_index: int
    distinct: int
    cap: Dict[str, int]


def parse_report(raw: str) -> Report:
    text = raw.replace("\r\n", "\n").replace("\r", "\n")
    lines = [line.strip() for line in text.split("\n") if line.strip()]
    if not lines or not lines[0].startswith(BEGIN) or lines[-1] != END:
        raise GateError("missing/stale begin/end markers in harness report")
    if sum(line.startswith(BEGIN) for line in lines) != 1:
        raise GateError("duplicate begin marker in harness report")
    fields = dict(re.findall(r"(\w+)=(\S+)", lines[0]))
    try:
        width, height, palette = (int(fields[k]) for k in ("w", "h", "pal"))
    except KeyError as exc:
        raise GateError("unreadable report geometry: %s" % exc)
    api: Dict[str, int] = {}
    dumps: Dict[str, int] = {}
    override_idx = override_max = -1
    override_rgb = ""
    max_index = distinct = -1
    cap: Dict[str, int] = {}
    seen_api = seen_scan = seen_override = seen_cap = 0
    for line in lines[1:-1]:
        if line.startswith("[INDEXED] api "):
            if seen_api:
                raise GateError("duplicate api line")
            seen_api = 1
            api = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", line)}
        elif line.startswith("[INDEXED] dump "):
            for name, key, value in re.findall(r"(\w+\.bin)\s+(\w+)=(\d+)", line):
                dumps[name + "." + key] = int(value)
        elif line.startswith("[INDEXED] cap "):
            seen_cap += 1
            km = re.match(r"\[INDEXED\] cap (\w+)", line)
            kind = km.group(1) if km else ""
            got = dict(re.findall(r"(\w+)=(\d+)", line))
            if kind == "palette_full" and "palette_full" in got:
                got["full"] = got["palette_full"]

            def gi(key: str) -> int:
                if key not in got:
                    raise GateError("capability report lacks %s: %s" % (key, line))
                return int(got[key])

            if kind == "dump":
                for name, key, value in re.findall(r"(\w+\.bin)\s+(\w+)=(\d+)",
                                                   line):
                    dumps[name + "." + key] = int(value)
            elif kind in ("column", "union", "full", "palette_full"):
                prefix = kind
                for key in ("x", "y", "w", "h", "full"):
                    cap[prefix + "_" + key] = gi(key)
            elif kind == "vram_mut":
                cap["vram_mut"] = gi("vram_mut")
                cap["null_nonvga"] = gi("null_nonvga")
            else:
                raise GateError("unknown capability report row: %s" % line)
        elif line.startswith("[INDEXED] overrides "):
            seen_override += 1
            got = dict(re.findall(r"(\w+)=(\S+)", line))
            override_idx = int(got.get("idx", "-1"))
            override_rgb = got.get("rgb", "")
        elif line.startswith("[INDEXED] scan "):
            seen_scan += 1
            got = dict(re.findall(r"(\w+)=(\d+)", line))
            max_index = int(got.get("max_index", "-1"))
            distinct = int(got.get("distinct", "-1"))
    if not (seen_api and seen_override == 1 and seen_scan == 1):
        raise GateError("report lacks api/override/scan rows (zero assertions)")
    if seen_cap != 9:
        raise GateError("capability report has %d rows, want 9" % seen_cap)
    return Report(width, height, palette, api, dumps, override_idx,
                  override_rgb, max_index, distinct, cap)


def check_report(report: Report) -> List[str]:
    fails: List[str] = []
    if (report.width, report.height, report.palette) != (W, H, PAL_N):
        fails.append("geometry %dx%d/%d, want %dx%d/%d"
                     % (report.width, report.height, report.palette, W, H, PAL_N))
    for key in API_KEYS:
        if report.api.get(key) != 1:
            fails.append("API call %s missing or repeated" % key)
    if report.dumps.get("vram.bin.bytes") != VN:
        fails.append("vram dump is not %d bytes" % VN)
    if report.dumps.get("palette.bin.entries") != PAL_N:
        fails.append("palette dump is not %d entries" % PAL_N)
    if report.dumps.get("defaults.bin.entries") != PAL_N:
        fails.append("defaults dump is not %d entries" % PAL_N)
    if report.override_idx != CUSTOM_IDX or \
            report.override_rgb.lower() != "0x%06x" % CUSTOM_RGB:
        fails.append("palette_set override not reported")
    if not (0 <= report.max_index < PAL_N):
        fails.append("out-of-range palette index in VRAM: %d" % report.max_index)
    if report.distinct <= 1:
        fails.append("flat frame: only %d distinct index" % report.distinct)
    for key, want in (
            ("column_x", CAP_X), ("column_y", CAP_Y), ("column_w", 1),
            ("column_h", CAP_H), ("column_full", 0),
            ("union_x", 5), ("union_y", 3), ("union_w", 6), ("union_h", 6),
            ("union_full", 0),
            ("full_full", 1), ("full_x", 0), ("full_y", 0),
            ("full_w", W), ("full_h", H),
            ("palette_full_full", 1), ("palette_full_x", 0),
            ("palette_full_y", 0), ("palette_full_w", W),
            ("palette_full_h", H),
            ("vram_mut", 1), ("null_nonvga", 1)):
        if report.cap.get(key) != want:
            fails.append("capability %s=%s, want %d"
                         % (key, report.cap.get(key), want))
    for name, nbytes in (("column.bin", CAP_H), ("expand.bin", CAP_H * 2),
                         (CAP_PRE, VN), (CAP_POST, VN)):
        if report.dumps.get(name + ".bytes") != nbytes:
            fails.append("capability dump %s is not %d bytes" % (name, nbytes))
    return fails


def good_report() -> Report:
    """Synthetic report for canaries; no fixture or core API needed."""
    cap: Dict[str, int] = {}
    for key, want in (
            ("column_x", CAP_X), ("column_y", CAP_Y), ("column_w", 1),
            ("column_h", CAP_H), ("column_full", 0),
            ("union_x", 5), ("union_y", 3), ("union_w", 6), ("union_h", 6),
            ("union_full", 0),
            ("full_full", 1), ("full_x", 0), ("full_y", 0),
            ("full_w", W), ("full_h", H),
            ("palette_full_full", 1), ("palette_full_x", 0),
            ("palette_full_y", 0), ("palette_full_w", W),
            ("palette_full_h", H),
            ("vram_mut", 1), ("null_nonvga", 1)):
        cap[key] = want
    dumps = {"vram.bin.bytes": VN, "palette.bin.entries": PAL_N,
             "defaults.bin.entries": PAL_N, "column.bin.bytes": CAP_H,
             "expand.bin.bytes": CAP_H * 2, CAP_PRE + ".bytes": VN,
             CAP_POST + ".bytes": VN}
    return Report(W, H, PAL_N, {k: 1 for k in API_KEYS}, dumps,
                  CUSTOM_IDX, "0x%06X" % CUSTOM_RGB, 255, 256, cap)


# ---------------------------------------------------------------------------
# Raw fixture: index bytes + palette, both straight from the harness dumps.
# ---------------------------------------------------------------------------
@dataclass
class Fixture:
    vram: bytes
    palette: List[Tuple[int, int, int]]
    defaults: List[Tuple[int, int, int]]


def parse_palette(data: bytes) -> List[Tuple[int, int, int]]:
    if len(data) != PAL_N * 4:
        raise GateError("palette dump is %d bytes, want %d" % (len(data), PAL_N * 4))
    out: List[Tuple[int, int, int]] = []
    for i in range(PAL_N):
        word = data[4 * i] | (data[4 * i + 1] << 8) | (data[4 * i + 2] << 16)
        out.append(((word >> 16) & 0xFF, (word >> 8) & 0xFF, word & 0xFF))
    return out


def read_fixture(out_dir: Path) -> Fixture:
    raw = (out_dir / "vram.bin").read_bytes()
    if len(raw) != VN:
        raise GateError("vram.bin is %d bytes, want exactly %d" % (len(raw), VN))
    return Fixture(raw, parse_palette((out_dir / "palette.bin").read_bytes()),
                   parse_palette((out_dir / "defaults.bin").read_bytes()))


def digest(vram: bytes) -> str:
    return hashlib.sha256(vram).hexdigest()


def histogram(vram: bytes) -> Dict[int, int]:
    return dict(Counter(vram))


# ---------------------------------------------------------------------------
# Capability dumps: byte-exact column, dirty-driven expansion, palette-only
# invariance. The model mirrors the shipped one default-palette decoder and the
# one RGB565 conversion; it is a proof oracle, not a second firmware path.
# ---------------------------------------------------------------------------
def model_default_rgb(idx: int, cga: List[Tuple[int, int, int]]):
    if idx < 16:
        return cga[idx]
    if idx < 232:
        levels = (0, 95, 135, 175, 215, 255)
        n = idx - 16
        return (levels[n // 36], levels[(n // 6) % 6], levels[n % 6])
    v = min(255, 8 + (idx - 232) * 10)
    return (v, v, v)


def model_rgb565(rgb) -> int:
    r, g, b = rgb
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def cap_model(cga: List[Tuple[int, int, int]]):
    palette = [model_default_rgb(i, cga) for i in range(PAL_N)]
    palette[CAP_PAL_IDX] = ((CAP_PAL_RGB >> 16) & 0xFF,
                            (CAP_PAL_RGB >> 8) & 0xFF, CAP_PAL_RGB & 0xFF)
    col = bytes(CAP_CMAP[i] for i in range(CAP_H))
    expand = b"".join(struct.pack("<H", model_rgb565(palette[idx]))
                      for idx in col)
    vram = bytearray(VN)
    for i, idx in enumerate(col):
        vram[(CAP_Y + i) * W + CAP_X] = idx
    return col, expand, bytes(vram)


def read_cap_dumps(out_dir: Path):
    return (out_dir / "column.bin").read_bytes(), \
           (out_dir / "expand.bin").read_bytes(), \
           (out_dir / CAP_PRE).read_bytes(), \
           (out_dir / CAP_POST).read_bytes()


def check_cap_dumps(dumps, cga: List[Tuple[int, int, int]]) -> List[str]:
    col, expand, vram = cap_model(cga)
    got_col, got_expand, pre, post = dumps
    fails: List[str] = []
    if got_col != col:
        fails.append("column dump bytes differ from the colormap model")
    if got_expand != expand:
        fails.append("row expand dump bytes differ from the one 565 conversion")
    if len(pre) != VN or len(post) != VN:
        fails.append("palette-only VRAM dumps are not %d bytes" % VN)
    else:
        if pre != vram or post != vram:
            fails.append("palette-only edit changed VRAM bytes")
        if pre != post:
            fails.append("palette-only edit differs before/after")
    return fails


def analyse(fixture: Fixture, want: Optional[dict], cga: List[Tuple[int, int, int]],
            baseline: bool = True) -> List[str]:
    """Structural + (when requested) committed-baseline checks on raw dumps."""
    fails: List[str] = []
    if len(fixture.vram) != VN:
        fails.append("vram is %d bytes, want %d" % (len(fixture.vram), VN))
    if len(fixture.palette) != PAL_N or len(fixture.defaults) != PAL_N:
        fails.append("palette/defaults are not 256 entries")
        return fails
    if fixture.palette[:16] != cga:
        fails.append("palette slots 0..15 differ from the committed CGA palette")
    for i in range(PAL_N):
        if i == CUSTOM_IDX:
            want_rgb = ((CUSTOM_RGB >> 16) & 0xFF, (CUSTOM_RGB >> 8) & 0xFF,
                        CUSTOM_RGB & 0xFF)
            if fixture.palette[i] != want_rgb:
                fails.append("palette_set slot %d not applied" % CUSTOM_IDX)
            if fixture.palette[i] == fixture.defaults[i]:
                fails.append("override slot %d equals its default" % CUSTOM_IDX)
        elif fixture.palette[i] != fixture.defaults[i]:
            fails.append("palette slot %d drifted from the one default" % i)
    distinct = len(set(fixture.vram))
    if distinct <= 1:
        fails.append("flat colour: %d distinct palette index" % distinct)
    if any(not 0 <= idx < PAL_N for idx in fixture.vram):
        fails.append("out-of-range palette index in raw VRAM")
    if baseline and want is not None:
        if digest(fixture.vram) != want.get("vram_sha256"):
            fails.append("raw VRAM SHA-256 changed: %s" % digest(fixture.vram))
        got_hist = histogram(fixture.vram)
        want_hist = {int(k): v for k, v in (want.get("histogram") or {}).items()}
        if got_hist != want_hist:
            fails.append("index histogram changed (%d distinct)" % len(got_hist))
        if want.get("distinct_indices") != distinct:
            fails.append("distinct index count changed: %d" % distinct)
    return fails


def good_fixture(cga: List[Tuple[int, int, int]]) -> Fixture:
    """Synthetic real-sized fixture for canaries; never written to disk."""
    vram = bytearray(((x // 16 + y // 16) % PAL_N)
                     for y in range(H) for x in range(W))
    defaults = [cga[i] if i < 16 else ((i * 7) % 256, (i * 13) % 256,
                                       (i * 29) % 256) for i in range(PAL_N)]
    palette = list(defaults)
    palette[CUSTOM_IDX] = ((CUSTOM_RGB >> 16) & 0xFF, (CUSTOM_RGB >> 8) & 0xFF,
                           CUSTOM_RGB & 0xFF)
    return Fixture(bytes(vram), palette, defaults)


# ---------------------------------------------------------------------------
# PNG proofs: expand indices through the palette into RGB, then use the ONE
# shared Bmp model for both writing and reading. No second PNG decoder.
# ---------------------------------------------------------------------------
def _load_shot():
    if str(TOOLS) not in sys.path:
        sys.path.insert(0, str(TOOLS))
    from p4test import screenshot  # noqa: E402
    return screenshot


def expand_rgb(vram: bytes, palette: List[Tuple[int, int, int]]) -> bytes:
    out = bytearray(VN * 3)
    for i, idx in enumerate(vram):
        out[3 * i:3 * i + 3] = bytes(palette[idx])
    return bytes(out)


def palette_swatch_rgb(palette: List[Tuple[int, int, int]]) -> bytes:
    side = 16 * 16
    out = bytearray(side * side * 3)
    for idx, colour in enumerate(palette):
        ox, oy = (idx % 16) * 16, (idx // 16) * 16
        for dy in range(16):
            base = ((oy + dy) * side + ox) * 3
            for dx in range(16):
                out[base + 3 * dx:base + 3 * dx + 3] = bytes(colour)
    return bytes(out)


def bmp_from_rgb(width: int, height: int, rgb: bytes) -> bytes:
    """Minimal top-down 24-bit BMP wrapper, parsed by the shared Bmp reader."""
    stride = ((width * 3 + 3) // 4) * 4
    payload = bytearray()
    for y in range(height):
        row = bytearray()
        for x in range(width):
            r, g, b = rgb[3 * (y * width + x):3 * (y * width + x) + 3]
            row += bytes((b, g, r))
        row += b"\x00" * (stride - width * 3)
        payload += row
    header = b"BM" + struct.pack("<IHHI", 54 + len(payload), 0, 0, 54)
    header += struct.pack("<IiiHHIIiiII", 40, width, -height, 1, 24, 0,
                          len(payload), 0, 0, 0, 0)
    return bytes(header + payload)


def load_bmp(path: Path):
    shot = _load_shot()
    if not path.is_file():
        raise GateError("proof frame is missing: %s" % path)
    from PIL import Image

    try:
        with Image.open(path) as img:
            buf = io.BytesIO()
            img.convert("RGB").save(buf, format="BMP")
    except Exception as exc:  # noqa: BLE001
        raise GateError("undecodable proof %s: %s" % (path, exc)) from exc
    bmp = shot.parse_bmp(buf.getvalue())
    if not isinstance(bmp, shot.Bmp):
        raise GateError("proof %s did not decode to the shared Bmp model" % path)
    return bmp


def signature(bmp) -> bytes:
    from PIL import Image

    small = bmp.to_image().resize((24, 24), Image.BOX)
    return small.convert("L").tobytes()


def sig_hex(sig: bytes) -> str:
    return hashlib.sha256(sig).hexdigest()


def check_distinct(sigs: Dict[str, bytes]) -> List[str]:
    fails: List[str] = []
    names = sorted(sigs)
    for i, a in enumerate(names):
        for b in names[i + 1:]:
            dist = sum(abs(x - y) for x, y in zip(sigs[a], sigs[b]))
            if dist <= DUP_L1:
                fails.append("duplicate proof signature: %s and %s (L1=%d)"
                             % (a, b, dist))
    return fails


def check_proof_frames(frames: Dict[str, object], expected: dict,
                       fixture: Fixture) -> List[str]:
    fails: List[str] = []
    sigs: Dict[str, bytes] = {}
    for name in (CANVAS_PNG, PALETTE_PNG):
        bmp = frames.get(name)
        if bmp is None:
            fails.append("proof frame missing: " + name)
            continue
        if (bmp.width, bmp.height) != ((W, H) if name == CANVAS_PNG else (256, 256)):
            fails.append("%s has wrong size %dx%d" % (name, bmp.width, bmp.height))
            continue
        sigs[name] = signature(bmp)
        want = (expected.get("signatures") or {}).get(name)
        if want is None:
            fails.append("%s has no committed signature (run --update)" % name)
        elif sig_hex(sigs[name]) != want:
            fails.append("%s signature changed: %s" % (name, sig_hex(sigs[name])[:12]))
    if CANVAS_PNG in frames and (frames[CANVAS_PNG].width,
                                 frames[CANVAS_PNG].height) == (W, H):
        want_rgb = expand_rgb(fixture.vram, fixture.palette)
        for y in range(H):
            base = y * W * 3
            for x in range(W):
                off = base + 3 * x
                got = frames[CANVAS_PNG].px(x, y)
                if got != (want_rgb[off], want_rgb[off + 1], want_rgb[off + 2]):
                    fails.append("canvas pixel at (%d,%d) does not match the "
                                 "palette-expanded VRAM" % (x, y))
                    break
            if fails and "canvas pixel" in fails[-1]:
                break
    if PALETTE_PNG in frames and (frames[PALETTE_PNG].width,
                                  frames[PALETTE_PNG].height) == (256, 256):
        for i, colour in enumerate(fixture.palette):
            x, y = (i % 16) * 16 + 8, (i // 16) * 16 + 8
            if frames[PALETTE_PNG].px(x, y) != colour:
                fails.append("palette swatch %d does not match the real palette" % i)
                break
    fails.extend(check_distinct(sigs))
    return fails


def load_proof_frames() -> Dict[str, object]:
    return {name: load_bmp(PROOFS / name) for name in (CANVAS_PNG, PALETTE_PNG)}


# ---------------------------------------------------------------------------
# Gate driver.
# ---------------------------------------------------------------------------
def load_expected(allow_blocked: bool = False) -> dict:
    if not EXPECTED.is_file():
        if allow_blocked:
            return {"version": SCHEMA}
        raise GateError("missing baseline %s (run --update)" % EXPECTED)
    doc = json.loads(EXPECTED.read_text(encoding="utf-8"))
    if doc.get("version") != SCHEMA:
        raise GateError("stale baseline schema in %s" % EXPECTED)
    if doc.get("status") != "active" and not allow_blocked:
        raise GateError("BLOCKED pending VGA core integration: %s"
                        % doc.get("note", "baseline is not active"))
    return doc


def write_outputs(fixture: Fixture) -> None:
    expected = {
        "version": SCHEMA,
        "status": "active",
        "note": "HOST proof, not a device capture. Generated from the real "
                "components/gfx/gfx.c via tools/indexed_proof_gate.py --update.",
        "width": W,
        "height": H,
        "vram_bytes": VN,
        "palette_entries": PAL_N,
        "cga_source": "components/ansi/ansi.c s_cga_rgb[16]",
        "palette_overrides": {"idx": CUSTOM_IDX, "rgb": "0x%06X" % CUSTOM_RGB},
        "vram_sha256": digest(fixture.vram),
        "histogram": {str(k): v for k, v in sorted(histogram(fixture.vram).items())},
        "distinct_indices": len(set(fixture.vram)),
        "signatures": {},
    }
    PROOFS.mkdir(parents=True, exist_ok=True)
    shot = _load_shot()
    canvas = shot.parse_bmp(bmp_from_rgb(W, H, expand_rgb(fixture.vram,
                                                          fixture.palette)))
    swatch = shot.parse_bmp(bmp_from_rgb(256, 256,
                                         palette_swatch_rgb(fixture.palette)))
    frames = {CANVAS_PNG: canvas, PALETTE_PNG: swatch}
    for name, bmp in frames.items():
        bmp.save_png(str(PROOFS / name))
        expected["signatures"][name] = sig_hex(signature(bmp))
    if check_distinct({n: signature(b) for n, b in frames.items()}):
        raise GateError("refusing to sign duplicate proof signatures")
    EXPECTED.write_text(json.dumps(expected, indent=2, sort_keys=True) + "\n",
                        encoding="utf-8")
    print("indexed proof gate UPDATE: signed %s and %s" % (CANVAS_PNG, PALETTE_PNG))


def run_gate(update: bool) -> int:
    expected = load_expected(allow_blocked=update)
    src_fails = check_sources(read_sources())
    if src_fails:
        raise GateError("BLOCKED/FAIL: " + "; ".join(src_fails[:4]))
    cga = shipped_cga()
    with tempfile.TemporaryDirectory(prefix="indexed_proof_") as tmp:
        work = Path(tmp)
        exe, wsl = compile_harness(work / "build")
        out_dir = work / "dumps"
        raw = run_harness(exe, out_dir, wsl)
        report = parse_report(raw)
        fails = check_report(report)
        if fails:
            raise GateError("harness report: " + "; ".join(fails))
        fixture = read_fixture(out_dir)
        fails = analyse(fixture, expected, cga, baseline=not update)
        if fails:
            raise GateError("raw fixture: " + "; ".join(fails))
        print("  [PASS] %dx%d VRAM, %d palette entries, %d distinct indices, "
              "sha256=%s" % (report.width, report.height, len(fixture.palette),
                             len(set(fixture.vram)), digest(fixture.vram)[:16]))
        fails = check_cap_dumps(read_cap_dumps(out_dir), cga)
        if fails:
            raise GateError("capability dumps: " + "; ".join(fails))
        print("  [PASS] column, row expansion, dirty union and palette-only "
              "invariance are byte-exact (9 capability report rows)")
        if update:
            write_outputs(fixture)
            return 0
        frames = load_proof_frames()
        fails = check_proof_frames(frames, expected, fixture)
        if fails:
            raise GateError("proof frames: " + "; ".join(fails[:6]))
    print("indexed proof gate CHECK: 2 proof(s), 0 defect(s) -> PASS "
          "(host pre-gate, not hardware sign-off)")
    return 0


# ---------------------------------------------------------------------------
# Red canaries. Synthetic data only; no disk writes, no core API required.
# ---------------------------------------------------------------------------
def synthetic_sources() -> Dict[str, str]:
    calls = "\n".join("%s(&s);" % api for api in REQUIRED_API)
    return {
        "harness": ('#include "../../../../components/gfx/gfx.c"\n' + calls +
                    '\ngfx_surface_alloc(&s, 32, 32);\n'
                    'gfx_surface_clear(&s, 0);\n'
                    'gfx_surface_rect(&s, 0,0,2,2,0,true);\n'
                    'gfx_surface_circle(&s, 1,1,1,0,true);\n'),
        "header": ('typedef struct { uint16_t *px; uint8_t *vga_vram; } '
                   'gfx_surface_t;\n' +
                   "\n".join("%s(...);" % api for api in REQUIRED_API)),
        "raster": ('#include "ansi.h"\nuint32_t x = ansi_cga_color(3);\n'
                   'uint16_t *px;\n' +
                   "\n".join("%s(...) { }" % api for api in REQUIRED_API)),
    }


def self_test() -> int:
    checks: List[Tuple[str, bool]] = []
    shot = _load_shot()
    cga = shipped_cga()
    good = good_fixture(cga)
    want = {
        "vram_sha256": digest(good.vram),
        "histogram": {str(k): v for k, v in histogram(good.vram).items()},
        "distinct_indices": len(set(good.vram)),
        "signatures": {},
    }
    canvas = shot.parse_bmp(bmp_from_rgb(W, H, expand_rgb(good.vram,
                                                          good.palette)))
    swatch = shot.parse_bmp(bmp_from_rgb(256, 256,
                                         palette_swatch_rgb(good.palette)))
    want["signatures"] = {CANVAS_PNG: sig_hex(signature(canvas)),
                          PALETTE_PNG: sig_hex(signature(swatch))}

    def red(label: str, fails: List[str], needle: str = "") -> None:
        ok = bool(fails) and (not needle or any(needle in f for f in fails))
        checks.append((label, ok))

    def green(label: str, fails: List[str]) -> None:
        checks.append((label, not fails))

    # Clean fixtures must be accepted before each canary is trusted.
    green("clean raw fixture accepted", analyse(good, want, cga))
    green("clean proof frames accepted",
          check_proof_frames({CANVAS_PNG: canvas, PALETTE_PNG: swatch},
                             want, good))
    green("clean harness report accepted", check_report(good_report()))
    green("clean source contract accepted", check_sources(synthetic_sources()))
    cap_col, cap_exp, cap_vram = cap_model(cga)
    green("clean capability dumps accepted",
          check_cap_dumps((cap_col, cap_exp, cap_vram, cap_vram), cga))

    # 1. Wrong palette entry (CGA slot tampered in the raw palette).
    wrong = Fixture(good.vram, list(good.palette), list(good.defaults))
    wrong.palette[3] = (1, 2, 3)
    red("wrong palette entry rejected", analyse(wrong, want, cga), "CGA")

    # 2. Wrong palette entry in the expanded PNG (a single canvas pixel).
    from PIL import Image
    bad_png = canvas.to_image()
    bad_png.putpixel((30, 30), (1, 2, 3))
    buf = io.BytesIO()
    bad_png.save(buf, format="BMP")
    tampered = shot.parse_bmp(buf.getvalue())
    red("wrong expanded palette pixel rejected",
        check_proof_frames({CANVAS_PNG: tampered, PALETTE_PNG: swatch},
                           want, good), "canvas pixel")

    # 3. Flat colour: every index is the same.
    flat = Fixture(bytes(VN), list(good.palette), list(good.defaults))
    red("flat colour rejected", analyse(flat, want, cga), "flat")

    # 4. Blank frame: the proof PNG carries no canvas ink.
    blank = shot.parse_bmp(bmp_from_rgb(W, H, bytes(W * H * 3)))
    red("blank frame rejected",
        check_proof_frames({CANVAS_PNG: blank, PALETTE_PNG: swatch},
                           want, good), "canvas pixel")

    # 5. Out-of-range index in the harness report.
    bad_report = good_report()
    bad_report.max_index = 300
    red("out-of-range index rejected", check_report(bad_report), "range")

    # 6. Duplicate proof signature.
    red("duplicate proof signature rejected",
        check_distinct({CANVAS_PNG: signature(canvas),
                        PALETTE_PNG: signature(canvas)}), "duplicate")

    # 7. Shell-dump substitution: a terminal-looking frame cannot stand in for
    #    the palette-expanded canvas (the pixels are checked, not its caption).
    try:
        sys.path.insert(0, str(TOOLS))
        import make_webapp_proof as wp  # noqa: E402
        dump = Image.new("RGB", (W, H), (12, 12, 12))
        for row in range(0, 200 - 20, 24):
            for col, ch in enumerate("[M-DOS-CANARY] screen=CANARY"):
                if col * 12 >= W:
                    break
                wp.paste_cell(dump, ch, (97, 214, 214), col * 12, row)
        dbuf = io.BytesIO()
        dump.save(dbuf, format="BMP")
        dump_bmp = shot.parse_bmp(dbuf.getvalue())
        red("shell-dump substitution rejected",
            check_proof_frames({CANVAS_PNG: dump_bmp, PALETTE_PNG: swatch},
                               want, good), "canvas pixel")
    except Exception as exc:  # noqa: BLE001
        checks.append(("shell-dump substitution rejected", False))
        print("  shell-dump canary setup failed: %s" % exc)

    # 8. Second surface / second raster regression in the harness source.
    sources = synthetic_sources()
    second_surface = dict(sources, harness=sources["harness"] +
                          "\nuint8_t fake_vram[64000];\n")
    red("second VRAM buffer rejected", check_sources(second_surface), "second")
    second_raster = dict(sources, harness=sources["harness"] +
                         "\nvga.vga_vram[0] = 7;\n")
    red("direct VRAM raster write rejected", check_sources(second_raster), "second")
    second_type = dict(sources, header=sources["header"] +
                       "\nuint8_t *vga_vram;\n")
    red("second surface type rejected", check_sources(second_type), "second")
    red("missing API call rejected",
        check_sources(dict(sources, harness=sources["harness"].replace(
            "gfx_vga_blit_rgb565(", "gfx_vga_blit_rgb56X("))), "harness never")

    # 9. Stale committed digest / signature must also go red.
    stale = dict(want, vram_sha256="0" * 64)
    red("stale digest rejected", analyse(good, stale, cga), "SHA-256")
    stale_sig = dict(want, signatures=dict(want["signatures"]))
    stale_sig["signatures"][PALETTE_PNG] = want["signatures"][CANVAS_PNG]
    red("stale signature rejected",
        check_proof_frames({CANVAS_PNG: canvas, PALETTE_PNG: swatch},
                           stale_sig, good), "signature")

    # 10. Capability canaries: a non-byte-exact column, a stale row expansion,
    #     a palette edit that touched VRAM, and a missing dirty/flag report.
    red("tampered column rejected",
        check_cap_dumps((bytes([0] * CAP_H), cap_exp, cap_vram, cap_vram), cga),
        "column")
    bad_expand = bytearray(cap_exp)
    bad_expand[0] ^= 0xFF
    red("stale row expansion rejected",
        check_cap_dumps((cap_col, bytes(bad_expand), cap_vram, cap_vram), cga),
        "expand")
    touched = bytearray(cap_vram)
    touched[0] = 77
    red("palette edit touching VRAM rejected",
        check_cap_dumps((cap_col, cap_exp, bytes(touched), cap_vram), cga),
        "VRAM")
    bad_cap = good_report()
    bad_cap.cap["palette_full_full"] = 0
    red("missing full-frame flag rejected", check_report(bad_cap), "palette_full_full")
    bad_cap = good_report()
    bad_cap.cap["column_x"] = CAP_X + 1
    red("wrong column dirty rect rejected", check_report(bad_cap), "column_x")

    # 11. Second vsync hook / missing subscriber are owned by gfx_commands.c
    #     and canaried in gfx_toolkit_test.py. Here we guard the one VRAM and
    #     the one PALETTE: writes through the CONST accessors are a bypass.
    const_write = dict(sources, harness=sources["harness"] +
                       "\ngfx_vga_vram(&s)[0] = 7;\n")
    red("const-accessor VRAM bypass rejected", check_sources(const_write), "second")
    const_pal_write = dict(sources, harness=sources["harness"] +
                           "\ngfx_vga_palette(&s)[0] = 7;\n")
    red("const-accessor palette bypass rejected",
        check_sources(const_pal_write), "second")

    for name, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
    ok = bool(checks) and all(item[1] for item in checks)
    print("indexed proof gate self-test: %s (%d canaries)"
          % ("PASS" if ok else "FAIL", len(checks)))
    return 0 if ok else 1


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true",
                      help="verify committed proofs against the real core (default)")
    mode.add_argument("--update", action="store_true",
                      help="regenerate expected.json and the two proof PNGs")
    mode.add_argument("--self-test", action="store_true",
                      help="red canaries on synthetic data, no fixtures")
    args = ap.parse_args(argv)
    if args.self_test:
        return self_test()
    try:
        return run_gate(args.update)
    except GateError as exc:
        print("indexed proof gate: FAIL - %s" % exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
