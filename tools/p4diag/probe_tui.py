# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""``tui`` probe - cell-grid render conformance, dump /a and pixel sampling."""
from __future__ import annotations

import os
import time
from typing import Dict, Optional, Tuple

import numpy as np

from p4test.screenshot import TOL_DIFF, TOL_TEXT

from .common import (
    capture_panel_truth, cell_box, check, count_near_box, count_non_background,
    make_result, parse_tui_dump, parse_tui_status, safe_run, tui_cell_rgb,
    tui_dump_cell_fg, tui_dump_fg_for_token, wait_quiet,
)

UTF8_WORD = "caf\u00e9"

TUI_HTML = """<!doctype html>
<html><head><meta charset="utf-8"><title>P4DIAG</title>
<style>
body { color: #aaaaaa; }
h1 { color: #00ffff; }
.accent { color: #ff5555; }
</style></head><body>
<h1>P4DIAG H1</h1>
<p><span class="accent">ACCENT</span> plain</p>
<p>UTF8 caf&eacute; ok</p>
</body></html>
"""

DRAW_COMMANDS = [
    "draw hold on",
    "draw clear screen",
    'draw box 2 2 30 8 double 11 0 "P4DIAG"',
    'draw box 34 2 20 6 rounded 14 0 "R"',
    "draw text 4 4 P4DIAG 15 0",
    "draw text 4 5 %s 14 0" % UTF8_WORD,
    'draw run 4 6 "COLORRUN" /fg 12 /bg 0',
    "draw line 4 9 28 9 14 0",
    "draw fill 4 10 6 2 X 10 0",
    "draw bar 36 4 16 50 # - 10 0",
    'draw table 4 12 7 0 "H1|H2" "a|b" "c|d"',
    "draw refresh",
    "draw hold off",
]


def _dominant_rgb(bmp) -> Tuple[int, int, int]:
    arr = bmp.array[::3, ::3].reshape(-1, 3)
    colors, counts = np.unique(arr, axis=0, return_counts=True)
    return tuple(int(v) for v in colors[int(np.argmax(counts))])


def probe(device, out_dir: str, opts: Optional[Dict[str, object]] = None) -> Dict[str, object]:
    opts = opts or {}
    checks = []
    artifacts = []
    data: Dict[str, object] = {}
    html_remote = "WEB/P4DIAG.HTML"
    try:
        safe_run(device, "draw close", timeout=15)
        safe_run(device, "draw fullscreen off", timeout=15)
        # ------------------------------------------------------------------
        # Leg A: draw a deterministic TUI page and sample its rendered cells.
        # ------------------------------------------------------------------
        draw_errors = []
        for cmd in DRAW_COMMANDS:
            out = safe_run(device, cmd, timeout=20)
            if "Usage:" in out or "draw:" in out and "error" in out.lower():
                draw_errors.append("%s -> %r" % (cmd, out[-160:]))
        locate_out = safe_run(device, "locate 4 20 & echo P4DIAG_LOC=%ERRORLEVEL%",
                              timeout=20)
        checks.append(check(
            "tui: draw verbs accepted", not draw_errors,
            "; ".join(draw_errors) if draw_errors else
            "box/line/text/run/fill/bar/table accepted"))
        checks.append(check(
            "tui: cursor positioning (`locate`) accepted",
            "P4DIAG_LOC=0" in locate_out,
            "output=%r" % locate_out[-160:]))
        wait_quiet(device, budget=3.0, floor=0.6)

        status_text = safe_run(device, "tui status", timeout=20)
        tui = parse_tui_status(status_text)
        data["tui_status"] = tui
        checks.append(check(
            "tui: status reports an active grid",
            tui is not None and tui.get("tui") == "active" and
            int(tui.get("cols") or 0) > 0 and int(tui.get("rows") or 0) > 0 and
            int(tui.get("cell_w") or 0) > 0 and int(tui.get("cell_h") or 0) > 0,
            status_text[-240:] if tui else "tui status failed"))

        # `tui dump` reads the browser page model; on a draw-only page the
        # structural header/footer must still be valid (s24 documents the
        # empty rows). The HTML leg below asserts real text + colour runs.
        draw_dump_text = safe_run(device, "tui dump 1 3 /a", timeout=20)
        draw_dump = parse_tui_dump(draw_dump_text)
        data["draw_dump"] = {
            "cols": draw_dump["cols"], "rows": draw_dump["rows"],
            "ended": draw_dump["ended"],
        }
        checks.append(check(
            "tui: draw-page `tui dump /a` emits the documented structure",
            draw_dump["cols"] is not None and draw_dump["ended"] and
            len(draw_dump["rows"]) >= 1,
            "cols=%r rows=%d ended=%s" % (
                draw_dump["cols"], len(draw_dump["rows"]),
                draw_dump["ended"])))

        # The drawn TUI page only stays on screen while no shell command
        # prints to the transcript: running `tui status` (or the capture
        # batch's own `receive`) after the draw sequence reverts the view to
        # the transcript. So the page is (re)drawn and both captures are
        # taken inside ONE `@echo off` batch, exactly like the panel probe.
        truth = capture_panel_truth(
            device, out_dir, prefix="tui",
            max_diff_ratio=float(opts.get("max_diff_ratio", 0.02)),
            tol=int(opts.get("tol", 16)),
            prelude=list(DRAW_COMMANDS) + ["delay 300"],
            epilogue=["draw close"])
        artifacts.extend(truth["artifacts"])
        data["panel_truth"] = truth["data"]
        checks.extend(truth["checks"])
        tree = truth.get("tree_bmp")

        if tui is not None and tree is not None:
            geom = {
                "app_viewport": tui.get("app_viewport"),
                "cols": tui.get("cols"), "rows": tui.get("rows"),
                "cell_w": tui.get("cell_w"), "cell_h": tui.get("cell_h"),
            }
            if not geom["app_viewport"] or not geom["cell_w"]:
                fit = tui.get("grid_fit") or {}
                if not geom["app_viewport"] and tui.get("transcript_rect"):
                    w, h, x, y = tui["transcript_rect"]
                    geom["app_viewport"] = (x, y, w, h)
                geom["cell_w"] = geom["cell_w"] or fit.get("cell_w") or 8
                geom["cell_h"] = geom["cell_h"] or fit.get("cell_h") or 12
            bg = _dominant_rgb(tree)
            vp = geom["app_viewport"]
            viewport_box = (int(vp[0]), int(vp[1]), int(vp[2]), int(vp[3]))

            cyan = tui_cell_rgb(11)
            red = tui_cell_rgb(12)
            yellow = tui_cell_rgb(14)
            green = tui_cell_rgb(10)
            corner_hits = count_near_box(
                tree, cell_box(geom, 2, 2, margin=2), cyan, TOL_TEXT)
            checks.append(check(
                "tui: double-box corner renders DOS 11 (bright cyan)",
                corner_hits > 0,
                "cell (2,2) box=%r expected=%r hits=%d" % (
                    cell_box(geom, 2, 2, margin=2), cyan, corner_hits)))
            run_hits = count_near_box(
                tree, cell_box(geom, 4, 6, margin=1), red, TOL_TEXT)
            checks.append(check(
                "tui: draw run cell renders DOS 12 (bright red)",
                run_hits > 0,
                "cell (4,6) hits=%d expected=%r" % (run_hits, red)))
            utf_hits = count_non_background(
                tree, cell_box(geom, 8, 5, margin=1), bg, TOL_DIFF)
            checks.append(check(
                "tui: UTF-8 glyph cell (e-acute) has ink",
                utf_hits > 0,
                "cell (8,5) non-bg=%d bg=%r" % (utf_hits, bg)))
            table_hits = count_near_box(
                tree, cell_box(geom, 4, 12, margin=1), tui_cell_rgb(7),
                TOL_TEXT)
            checks.append(check(
                "tui: table border renders DOS 7",
                table_hits > 0, "cell (4,12) hits=%d" % table_hits))
            for label, rgb in (("DOS 10", green), ("DOS 11", cyan),
                               ("DOS 12", red), ("DOS 14", yellow)):
                hits = tree.count_near(
                    viewport_box[0], viewport_box[1], viewport_box[2],
                    viewport_box[3], rgb, tol=TOL_TEXT)
                checks.append(check(
                    "tui: tree pixels contain %s" % label, hits > 0,
                    "hits=%d expected=%r in viewport=%r" % (
                        hits, rgb, viewport_box)))
        else:
            checks.append(check(
                "tui: rendered cell pixels sampled", False,
                "missing tui geometry or tree screenshot"))

        # ------------------------------------------------------------------
        # Leg B: browser page model -> real `tui dump /a` text + fg runs.
        # ------------------------------------------------------------------
        safe_run(device, "draw close", timeout=15)
        safe_run(device, "md WEB", timeout=15)
        device.push_file(html_remote, TUI_HTML.encode("utf-8"))
        safe_run(device, "webapp open /no sd:/WEB/P4DIAG.HTML", timeout=60)
        dump = None
        dump_text = ""
        for attempt in range(24):
            dump_text = safe_run(device, "tui dump 1 25 /a", timeout=20)
            dump = parse_tui_dump(dump_text)
            rows = dump.get("rows") or {}
            if any("P4DIAG H1" in str(row) for row in rows.values()):
                break
            time.sleep(0.4)
        rows = (dump or {}).get("rows") or {}
        data["web_dump"] = {
            "cols": (dump or {}).get("cols"),
            "rows": {str(k): v for k, v in rows.items()},
            "runs": {str(k): v for k, v in ((dump or {}).get("runs") or {}).items()},
            "ended": (dump or {}).get("ended"),
        }
        h1_row = next((r for r, text in rows.items()
                       if "P4DIAG H1" in str(text)), None)
        checks.append(check(
            "tui: webapp page renders P4DIAG H1 in `tui dump /a`",
            h1_row is not None and bool((dump or {}).get("ended")),
            dump_text[-320:]))
        if h1_row is not None and dump is not None:
            h1_fg = tui_dump_fg_for_token(dump, h1_row, "P4DIAG H1")
            checks.append(check(
                "tui: dump /a reports H1 colour run fg=11",
                h1_fg == 11, "row=%d token=P4DIAG H1 fg=%r runs=%r" % (
                    h1_row, h1_fg, dump.get("runs", {}).get(h1_row))))
            accent_row = next(
                (r for r, text in rows.items() if "ACCENT" in str(text)), None)
            accent_fg = (tui_dump_fg_for_token(dump, accent_row, "ACCENT")
                         if accent_row is not None else None)
            checks.append(check(
                "tui: dump /a reports CSS accent colour run fg=12",
                accent_fg == 12,
                "row=%r token=ACCENT fg=%r" % (accent_row, accent_fg)))
            plain_row = accent_row
            plain_fg = (tui_dump_fg_for_token(dump, plain_row, "plain")
                        if plain_row is not None else None)
            checks.append(check(
                "tui: dump /a reports body text fg=7", plain_fg == 7,
                "row=%r token=plain fg=%r" % (plain_row, plain_fg)))
            utf_row = next(
                (r for r, text in rows.items()
                 if UTF8_WORD in str(text) or "UTF8" in str(text)), None)
            checks.append(check(
                "tui: dump /a preserves UTF-8 text (cafe-acute)",
                utf_row is not None and UTF8_WORD in str(rows.get(utf_row, "")),
                "row=%r text=%r expected=%r" % (
                    utf_row, rows.get(utf_row) if utf_row is not None else None,
                    UTF8_WORD)))
            # Every parsed row's runs cover columns monotonically.
            bad_runs = []
            for r, runs in ((dump or {}).get("runs") or {}).items():
                last = 0
                for run in runs:
                    if run["start"] <= last or run["end"] < run["start"]:
                        bad_runs.append((r, runs))
                        break
                    last = run["end"]
            checks.append(check(
                "tui: dump /a run ranges are ascending and non-overlapping",
                not bad_runs, "bad=%r" % bad_runs[:3]))
        else:
            for name in ("tui: dump /a reports H1 colour run fg=11",
                         "tui: dump /a reports CSS accent colour run fg=12",
                         "tui: dump /a reports body text fg=7",
                         "tui: dump /a preserves UTF-8 text (cafe-acute)",
                         "tui: dump /a run ranges are ascending and non-overlapping"):
                checks.append(check(name, False, "page did not render/dump"))

    finally:
        safe_run(device, "draw hold off", timeout=15)
        safe_run(device, "draw close", timeout=15)
        safe_run(device, "del /f %s" % html_remote, timeout=20)

    return make_result(
        "tui", checks, artifacts=artifacts, data=data,
        summary="tui: %s (%d/%d checks)" % (
            "ok" if all(c["ok"] for c in checks) else "FAIL",
            sum(1 for c in checks if c["ok"]), len(checks)))
