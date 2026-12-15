#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""capture_demos.py - capture the GFXTOOL demo frames (bounce/plot/rich).

Runs the same gfx/plot verb sequences the GFXTOOL ``:demo_bounce`` /
``:demo_plot`` / ``:demo_rich`` legs run, on the board's ONE gfx engine, and
saves a tree screenshot per demo into docs/assets/demos/. The frames are real
device renders (not host proofs), captured through the sanctioned harness
(Device + p4test.screenshot); the board is left with the canvas closed.

Usage:
    python tools/capture_demos.py COM3|COM6 [--out DIR] [--only bounce,plot,rich]
"""
from __future__ import annotations

import argparse
import os
import sys
import time

TOOLS = os.path.dirname(os.path.abspath(__file__))
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)

from p4test.device import Device  # noqa: E402
from p4test import screenshot as shot  # noqa: E402

ROOT = os.path.dirname(TOOLS)
DEFAULT_OUT = os.path.join(ROOT, "docs", "assets", "demos")

# The bounce demo frame (:b_render at the start of a fresh round: score 0,
# paddle centred under the ball).
BOUNCE = [
    "gfx init 320 200",
    "gfx clear 0x101820",
    "gfx rect 2 2 236 176 0x00FFFF",
    "gfx rect 4 4 232 172 0x3A6EA5",
    "gfx hline 4 18 232 0x00FFFF",
    "gfx text 8 6 0xFFFFFF Bounce / Paddle",
    "gfx text 8 22 0xFFFFFF SCORE 0  LIVES 3",
    "gfx load 0 BALL.BMP",
    "gfx blitmany 0 112 82 transparent",
    "gfx circleaa 120 90 10 0x00FFFF",
    "gfx rect 88 162 48 4 0x55FF55 fill",
    "gfx text 8 169 0xFFFFFF A/D move  Q done",
    "gfx show",
]

PLOT = [
    "calc /rad",
    "gfx init 320 200",
    "gfx clear 0",
    "gfx gradient 0 0 320 200 0x000000 0x101820 v",
    "plot window -6.8 6.8 -1.6 1.6",
    "plot axes /grid",
    'plot func "sin(X)" 15',
    'plot func "cos(X)" 11',
    "plot line -6.28 0 6.28 0 8",
]

RICH = [
    "gfx init 320 200",
    "gfx clear 0x101820",
    "gfx gradientstops 0 0 320 140 v 4 0x08152B 0 0x1B3A5C 85 0x4A7FB5 170 0xF2B47A 256",
    "gfx ellipse 54 152 116 36 0x1E3D2B fill",
    "gfx ellipse 232 158 120 30 0x254A33 fill",
    "gfx load 0 BALL.BMP",
    "gfx blitmany 0 /s:4 /smooth 24 88 168 88 96 100 transparent",
    "gfx dither 0 16 16",
    "gfx compositeq 0 250 56 640 transparent",
    "gfx image /smooth PHOTO.BMP 202 150 100 38",
    "gfx rect 2 2 316 28 0x000000 fill",
    "gfx text /scale:2 8 5 0x55FFFF Rich Gfx 1.7",
    "gfx text 8 23 0xFFFFFF sky gradient * dither * alpha * smooth",
    "gfx show",
]


def _plot_scatter():
    lines = []
    for i in range(1, 49):
        wx = -6.0 + 0.25 * i
        import math
        wy = math.sin(wx) + 0.04 * math.sin(wx * 5)
        lines.append("plot point %.4f %.4f 12" % (wx, wy))
    return lines


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("port")
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--only", default="bounce,plot,rich")
    args = ap.parse_args()
    want = [s.strip() for s in args.only.split(",") if s.strip()]
    os.makedirs(args.out, exist_ok=True)

    demos = {
        "bounce": BOUNCE,
        "plot": PLOT + _plot_scatter(),
        "rich": RICH,
    }
    dev = Device(args.port, boot=True)
    try:
        # Optional sprites the rich demo uses when present in assets_out.
        for name in ("BALL.BMP", "PHOTO.BMP"):
            src = os.path.join(ROOT, "assets_out", name)
            if os.path.isfile(src):
                with open(src, "rb") as fh:
                    dev.push_file(name, fh.read())
        for name in want:
            if name not in demos:
                print("unknown demo %r" % name)
                return 1
            dev.run("gfx close", timeout=15)
            for cmd in demos[name]:
                out = dev.run(cmd, timeout=20)
                if "Usage:" in out or "unknown" in out.lower():
                    print("  %s: %r -> %r" % (name, cmd, out[-120:]))
            time.sleep(0.4)
            bmp = shot.capture(dev.session)
            path = os.path.join(args.out, "gfxtool-%s.png" % name)
            bmp.save_png(path)
            print("wrote %s (%dx%d)" % (path, bmp.width, bmp.height))
            dev.run("gfx close", timeout=15)
            dev.run("cls", timeout=10)
    finally:
        try:
            dev.run("gfx close", timeout=15)
        except Exception:  # noqa: BLE001
            pass
        dev.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
