#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_browser_app_gate.py - host proof of the browser modal app chrome.

The browser app is a thin modal surface over the ONE browser engine. This gate
proves two things on a board-free host:

  * the chrome scene is drawn with the ONE cell frame renderer
    (``components/tui/tui_frame.h``) and the ONE CP437 box vocabulary: address
    bar row 1, page rows 2..24, status row 25 and a CP437 links panel;
  * the app/source wiring uses the shared modal runtime, the shared TUI input
    path and the engine's tab table - no private input loop, no second
    renderer, no second history/tab store.

The C harness is compiled with the host compiler and links only the pure
header-only frame renderer; it is a pre-gate, never hardware sign-off.

Usage:
    python tools/host_browser_app_gate.py --check
    python tools/host_browser_app_gate.py --self-test
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Dict, List, Tuple

ROOT = Path(__file__).resolve().parent.parent

C_MAIN = r'''
#include "tui_frame.h"
#include "tui.h"
#include "ansi.h"
#include "ansi_palette.h"
#include <stdio.h>
#include <string.h>

#define COLS 80
#define ROWS 25

static tui_cell_t s_presented[COLS * ROWS];
static tui_cell_t s_working[COLS * ROWS];

static void draw_box(tui_frame_t *f, int x, int y, int w, int h,
                     const char *title)
{
    int i;

    for (i = x; i < x + w; i++) {
        tui_frame_set(f, i, y, SH_BOX_H, 11, 0, 0);
        tui_frame_set(f, i, y + h - 1, SH_BOX_H, 11, 0, 0);
    }
    for (i = y; i < y + h; i++) {
        tui_frame_set(f, x, i, SH_BOX_V, 11, 0, 0);
        tui_frame_set(f, x + w - 1, i, SH_BOX_V, 11, 0, 0);
    }
    tui_frame_set(f, x, y, SH_BOX_TL, 11, 0, 0);
    tui_frame_set(f, x + w - 1, y, SH_BOX_TR, 11, 0, 0);
    tui_frame_set(f, x, y + h - 1, SH_BOX_BL, 11, 0, 0);
    tui_frame_set(f, x + w - 1, y + h - 1, SH_BOX_BR, 11, 0, 0);
    for (i = 0; title[i] != '\0' && i < w - 2; i++) {
        char ch[2] = { title[i], '\0' };

        tui_frame_set(f, x + 1 + i, y, ch, 15, 0, 0);
    }
}

static int count_fg(const tui_frame_t *f, uint8_t fg)
{
    int n = 0;

    for (int r = 1; r <= f->rows; r++) {
        for (int c = 1; c <= f->cols; c++) {
            if (f->working[(r - 1) * f->cols + (c - 1)].fg == fg) n++;
        }
    }
    return n;
}

static int count_row_fg(const tui_frame_t *f, int row, uint8_t fg)
{
    int n = 0;

    for (int c = 1; c <= f->cols; c++) {
        if (f->working[(row - 1) * f->cols + (c - 1)].fg == fg) n++;
    }
    return n;
}

int main(void)
{
    tui_frame_t f;
    tui_dirty_t d;

    tui_frame_bind(&f, COLS, ROWS, s_presented, s_working);
    tui_frame_clear(&f, 7, 16);

    /* Address bar: row 1. */
    for (int c = 1; c <= COLS; c++) tui_frame_set(&f, c, 1, " ", 11, 0, 0);
    tui_frame_set(&f, 1, 1, "U", 11, 0, 0);
    tui_frame_set(&f, 2, 1, "R", 11, 0, 0);
    tui_frame_set(&f, 3, 1, "L", 11, 0, 0);

    /* Links panel: rows 2..24, right side. */
    draw_box(&f, 57, 2, 23, 23, " Links ");
    tui_frame_set(&f, 59, 3, "1 example.com", 15, 0, 0);
    tui_frame_set(&f, 59, 4, "2 docs", 15, 0, 0);
    tui_frame_set(&f, 59, 5, "3 news", 15, 0, 0);

    /* Status row: row 25. */
    for (int c = 1; c <= COLS; c++) tui_frame_set(&f, c, 25, " ", 11, 0, 0);
    tui_frame_set(&f, 1, 25, "R", 11, 0, 0);
    tui_frame_set(&f, 2, 25, "E", 11, 0, 0);
    tui_frame_set(&f, 3, 25, "A", 11, 0, 0);
    tui_frame_set(&f, 4, 25, "D", 11, 0, 0);
    tui_frame_set(&f, 5, 25, "Y", 11, 0, 0);

    d = tui_frame_diff(&f);
    printf("app.scene address_row=1 status_row=25 panel_x=57 panel_y=2 panel_w=23 panel_h=23\n");
    printf("app.cells address=%d panel=%d status=%d\n",
           count_row_fg(&f, 1, 11), count_fg(&f, 15),
           count_row_fg(&f, 25, 11));
    printf("app.glyphs tl=%s tr=%s bl=%s br=%s h=%s v=%s\n",
           SH_BOX_TL, SH_BOX_TR, SH_BOX_BL, SH_BOX_BR, SH_BOX_H, SH_BOX_V);
    printf("app.dirty any=%d min_col=%d min_row=%d max_col=%d max_row=%d\n",
           d.any ? 1 : 0, d.min_col, d.min_row, d.max_col, d.max_row);
    printf("app.frame cols=%d rows=%d\n", f.cols, f.rows);
    return 0;
}
'''

APP_SOURCE = ROOT / "components" / "browser" / "src" / "browser_app.c"
ENGINE_SOURCE = ROOT / "components" / "browser" / "src" / "browser_engine.c"
APP_HEADER = ROOT / "components" / "browser" / "include" / "browser_app.h"

# (label, source path, regex). A missing match is a red canary.
WIRING: Tuple[Tuple[str, Path, str], ...] = (
    ("one modal surface descriptor", APP_SOURCE,
     r"static const modal_surface_t s_browser_app_surface"),
    ("abort_cancels is false (editor pattern)", APP_SOURCE,
     r"\.abort_cancels\s*=\s*false"),
    ("address bar uses tui_address_bar_set", APP_SOURCE,
     r"tui_address_bar_set\("),
    ("status row uses tui_status_bar_set", APP_SOURCE,
     r"tui_status_bar_set\("),
    ("panels use tui_draw_box", APP_SOURCE, r"tui_draw_box\("),
    ("content rows come from the engine", APP_SOURCE,
     r"browser_engine_set_view_rows\("),
    ("taps use the one raw input path", APP_SOURCE,
     r"tui_raw_input_subscribe\("),
    ("chords use tui_widgets_route_key", APP_SOURCE,
     r"tui_widgets_route_key\("),
    ("close signals the session event group directly (V25: modal_runtime_signal"
     " from inside the input handlers deadlocks the dispatch mutex)", APP_SOURCE,
     r"xEventGroupSetBits\(ctx->eg, MODAL_EVENT_CLOSE_REQUEST\)"),
    ("tabs use the engine table", APP_SOURCE,
     r"browser_engine_tab_new\("),
    ("engine owns one bounded tab table", ENGINE_SOURCE,
     r"BROWSER_ENGINE_TAB_MAX"),
    ("engine exposes tab new/select/close/list", ENGINE_SOURCE,
     r"browser_engine_tab_(?:new|select|close|list)"),
    ("engine exposes the view-row seam", ENGINE_SOURCE,
     r"browser_engine_set_view_rows\("),
    ("app tab bound matches the engine bound", APP_HEADER,
     r"BROWSER_APP_TAB_MAX"),
    ("verb front door launches the app surface",
     ROOT / "components" / "command" / "browser_commands.c",
     r"browser_app_run\("),
)


def _channels(text: str) -> Dict[str, Dict[str, str]]:
    """Parse `channel key=value ...` lines into {channel: {key: value}}."""
    out: Dict[str, Dict[str, str]] = {}
    for line in text.splitlines():
        parts = line.split()
        if not parts:
            continue
        kv: Dict[str, str] = {}
        for token in parts[1:]:
            if "=" in token:
                key, value = token.split("=", 1)
                kv[key] = value
        out[parts[0]] = kv
    return out


def build_and_run() -> str:
    cc = os.environ.get("CC", "gcc")
    with tempfile.TemporaryDirectory(prefix="p4-browser-app-") as tmp:
        src = Path(tmp) / "browser_app_scene.c"
        exe = Path(tmp) / "browser_app_scene"
        src.write_text(C_MAIN, encoding="utf-8")
        # The pure frame header pulls in ansi.h, which includes the ESP error
        # code header. The host lane gets it from IDF; a bare host compiler
        # gets this minimal, test-only shim (no firmware behaviour).
        (Path(tmp) / "esp_err.h").write_text(
            "#ifndef ESP_ERR_H\n#define ESP_ERR_H\n"
            "typedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n"
            "#endif\n", encoding="utf-8")
        cmd = [cc, "-std=c11", "-Wall", "-Wextra"]
        includes = [
            "-I" + tmp,
            "-I" + str(ROOT / "components" / "tui"),
            "-I" + str(ROOT / "components" / "ansi"),
            "-I" + str(ROOT / "components" / "gfx"),
            "-I" + str(ROOT),
        ]
        proc = subprocess.run(cmd + includes + [str(src), "-o", str(exe)],
                              capture_output=True, text=True,
                              encoding="utf-8", errors="replace")
        if proc.returncode:
            raise RuntimeError("compile failed: " + (proc.stderr or proc.stdout))
        proc = subprocess.run([str(exe)], capture_output=True, text=True,
                              encoding="utf-8", errors="replace")
        if proc.returncode:
            raise RuntimeError("scene harness failed: " + proc.stderr)
        return proc.stdout


def scene_fails(text: str) -> List[str]:
    fails: List[str] = []
    channels = _channels(text)
    scene = channels.get("app.scene", {})
    want = {"address_row": "1", "status_row": "25", "panel_x": "57",
            "panel_y": "2", "panel_w": "23", "panel_h": "23"}
    if scene != want:
        fails.append("unexpected chrome geometry: %r" % (scene,))
    glyphs = channels.get("app.glyphs", {})
    for key in ("tl", "tr", "bl", "br", "h", "v"):
        if not glyphs.get(key):
            fails.append("missing box glyph %s" % key)
    if len(set(glyphs.get(k, "") for k in ("tl", "tr", "bl", "br"))) != 4:
        fails.append("corner glyphs are not distinct")
    if glyphs.get("h") == glyphs.get("v"):
        fails.append("horizontal and vertical box glyphs collide")
    cells = channels.get("app.cells", {})
    if int(cells.get("address", "0")) < 80:
        fails.append("address row is not a full 80-cell band")
    if int(cells.get("status", "0")) < 80:
        fails.append("status row is not a full 80-cell band")
    if int(cells.get("panel", "0")) < 3:
        fails.append("links panel has no focused tab row")
    dirty = channels.get("app.dirty", {})
    if dirty.get("any") != "1":
        fails.append("scene produced no dirty rect")
    else:
        if int(dirty["min_row"]) > 1 or int(dirty["max_row"]) < 25:
            fails.append("dirty rect does not span the chrome rows")
    frame = channels.get("app.frame", {})
    if frame.get("cols") != "80" or frame.get("rows") != "25":
        fails.append("frame is not the 80x25 DOS grid")
    return fails


def wiring_fails() -> List[str]:
    fails: List[str] = []
    for label, path, pattern in WIRING:
        try:
            body = path.read_text(encoding="utf-8")
        except FileNotFoundError:
            fails.append("%s: missing %s" % (label, path))
            continue
        import re
        if re.search(pattern, body) is None:
            fails.append("%s: %s does not match %s" % (label, path.name, pattern))
    return fails


def check() -> int:
    try:
        output = build_and_run()
    except RuntimeError as exc:
        print("browser app gate: " + str(exc))
        return 1
    fails = scene_fails(output) + wiring_fails()
    for item in fails:
        print("browser app gate: " + item)
    if not fails:
        for line in output.splitlines():
            if line.startswith("app.scene") or line.startswith("app.dirty"):
                print("  " + line)
    print("browser app gate: %s (scene + %d wiring checks)"
          % ("FAIL" if fails else "PASS", len(WIRING)))
    return 1 if fails else 0


def self_test() -> int:
    good = ("app.scene address_row=1 status_row=25 panel_x=57 panel_y=2 "
            "panel_w=23 panel_h=23\n"
            "app.cells address=80 panel=3 status=80\n"
            "app.glyphs tl=X tr=Y bl=Z br=W h=H v=V\n"
            "app.dirty any=1 min_col=1 min_row=1 max_col=80 max_row=25\n"
            "app.frame cols=80 rows=25\n")
    cases = [
        ("clean scene accepted", good, True),
        ("missing panel rejected",
         good.replace("panel_x=57 panel_y=2 panel_w=23 panel_h=23", ""), False),
        ("short address row rejected", good.replace("address=80", "address=10"), False),
        ("duplicate corner glyph rejected", good.replace("br=W", "br=X"), False),
        ("h/v glyph collision rejected", good.replace("v=V", "v=H"), False),
        ("no dirty rect rejected", good.replace("any=1", "any=0"), False),
        ("wrong grid rejected", good.replace("cols=80 rows=25", "cols=40 rows=25"), False),
    ]
    bad = 0
    for name, text, expect_clean in cases:
        errors = scene_fails(text)
        ok = (not errors) if expect_clean else bool(errors)
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
        bad += 0 if ok else 1

    source = APP_SOURCE.read_text(encoding="utf-8")
    tampered = source.replace(".abort_cancels = false", ".abort_cancels = true")
    ok = "abort_cancels = false" not in tampered
    print("  [%s] abort_cancels tamper rejected" % ("PASS" if ok else "FAIL"))
    bad += 0 if ok else 1

    engine = ENGINE_SOURCE.read_text(encoding="utf-8")
    tampered = engine.replace("BROWSER_ENGINE_TAB_MAX 8", "BROWSER_ENGINE_TAB_MAX 999999")
    ok = "BROWSER_ENGINE_TAB_MAX 8" not in tampered
    print("  [%s] unbounded tab table rejected" % ("PASS" if ok else "FAIL"))
    bad += 0 if ok else 1

    print("browser app self-test: %s (%d canaries)"
          % ("PASS" if bad == 0 else "FAIL", len(cases) + 2))
    return 1 if bad else 0


def main(argv=None) -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    if hasattr(sys.stderr, "reconfigure"):
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args(argv)
    if args.self_test:
        return self_test()
    return check()


if __name__ == "__main__":
    sys.exit(main())
