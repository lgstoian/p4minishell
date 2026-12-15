#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_browser_gate.py - REAL-EXECUTION host gate for browser/webapp features.

This is not a source grep and not a second renderer. It discovers the shipped
``host_webapp_render.elf`` (preferring the canonical ``test/host/build-wsl``
lane), WSL-routes the POSIX ELF on Windows, executes it on twelve real HTML
fixtures, and asserts what the ONE firmware DOM renderer actually emitted:

  * ``wiki_esp32.html``   - the ESP32 H1, the Espressif Systems anchor drawn in
    fg=11 bright cyan, 240 MHz, the infobox rows, and BOTH image outcomes
    (a resized BMP and a missing BMP with visible alt text);
  * the four DOS showcase fixtures - their headings, framed DOS presentation,
    status lines, coloured anchor runs and honest image/canvas outcome lines;
  * seven project-authored synthetic "common webpage" fixtures (documentation,
    news listing, search results, product detail, login form, status dashboard
    and blog thread) with forward document order, an in-palette heading/link
    run, a handler report, image/canvas outcomes and CP437 frames.

Every fixture is also compared against an exact baseline captured from that
same real renderer. The baselines are embedded in this file so the gate owns
its contract without touching another gate's fixture/baseline directory.

A ``--self-test`` drives the SAME assertion functions with red canaries built
from the real captured emission: wrong page, missing infobox, uncoloured link,
silently dropped image, tofu glyph, blank render, broken keyboard/link wiring,
plus six canaries per common-webpage fixture (dropped heading, uncoloured
anchor, dropped image line, reversed document order, tofu glyph, duplicate
signature) and eight transport-failure cases with three canaries each. A
canary that fails to go red fails the self-test.

Cross-track frozen contracts (``browser.open.*`` from W1 and ``webapp.js.*``
from W3) are asserted ONLY when their host ELF and verdict line exist here. An
absent ELF is an explicit SKIP with a reason - never a fake PASS.

Static wiring checks are labelled as STATIC, never as runtime device proof.
There is no board: live HTTPS, a full multi-thousand-row page, real LVGL touch,
mouse and keyboard input, and a tappable link on glass remain DEVICE-ONLY.

Usage:
    python tools/host_browser_gate.py             # --check (default)
    python tools/host_browser_gate.py --check
    python tools/host_browser_gate.py --self-test
    python tools/host_browser_gate.py --renderer PATH
"""
from __future__ import annotations

import argparse
import importlib.util
import re
import sys
import tempfile
import time
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"

# Static source-contract checks for the v1.7.0 capabilities the browser
# consumes. They live in ONE helper and are shared by all three web gates;
# a missing or tampered call is a hard failure, never a silent SKIP.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_web_contract as HWC  # noqa: E402  (path set above)


class GateError(RuntimeError):
    """Any condition that must make this gate red."""


def _load_shipped_gate():
    """Import the shipped host webapp gate as a library; do not copy its parser."""
    spec = importlib.util.spec_from_file_location(
        "p4_browser_host_webapp_gate", TOOLS / "host_webapp_gate.py")
    if spec is None or spec.loader is None:
        raise GateError("cannot import tools/host_webapp_gate.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


hwg = _load_shipped_gate()

FIXTURE_DIR = hwg.FIXTURES
COMMON_WEB_FIXTURES: Tuple[str, ...] = (
    "docs_article.html", "news_list.html", "search_results.html",
    "product_detail.html", "login_form.html", "status_dashboard.html",
    "blog_thread.html",
    # srcset + lazy, <picture> + background, canvas + background: the three
    # indexed-mode presentation cases. Their cell-path baselines are unchanged.
    "responsive_gallery.html", "picture_card.html", "canvas_vga.html",
)
FIXTURES: Tuple[str, ...] = (
    "wiki_esp32.html", "portal.html", "dashboard.html",
    "article.html", "form.html",
) + COMMON_WEB_FIXTURES
# Strict XML / XHTML proofs: one Expat tokenizer, no tag-soup repair. The
# malformed canary is a red canary for the parser's honest rejection.
XML_FIXTURES: Tuple[str, ...] = (
    "xml_wellformed.xhtml", "xml_namespaces.xml", "xml_malformed.xhtml",
)
XML_MALFORMED = frozenset(("xml_malformed.xhtml",))
FIXTURES = FIXTURES + XML_FIXTURES
SHOWCASE = frozenset(FIXTURES[1:]) - XML_MALFORMED

# Exact canonical emission of the ONE shipped host renderer, captured from a
# real run (not authored here). Regenerate with --print-baselines if the
# renderer legitimately changes, then review the diff before committing.
BASELINES = {
    'wiki_esp32.html': [
        'webapp.image kind=img src=esp32-module.bmp state=resized native=64x8 fit=32x2 alt=ESP-WROOM-32 module',
        'webapp.image kind=img src=esp32-die-missing.bmp state=missing native=64x8 fit=0x0 alt=ESP32 die shot unavailable',
        'webapp.render.begin fixture=wiki_esp32.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|ESP32 by Espressif Systems -',
        '002@1-9:7 10-26:11 27-29:7 30-80:16',
        '003|240 MHz dual-core, Wi-Fi and Bluetooth on one die.',
        '003@1-50:7 51-80:16',
        '004|',
        '004@1-80:16',
        '005|Guide: official ESP-IDF page - modules,',
        '005@1-7:7 8-28:11 29-40:7 41-80:16',
        '006|toolchains and bindings.',
        '006@1-24:7 25-80:16',
        '007|+--------------------------------+',
        '007@1-34:7 35-80:16',
        '008||..=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-|',
        '008@1-1:7 2-3:0 4-33:8 34-34:7 35-80:16',
        '009||.........-  ::::::::.  .........|',
        '009@1-1:7 2-10:0 11-11:8 12-13:0 14-22:8 23-24:0 25-25:8 26-33:0 34-34:7 35-80:16',
        '010|+--------------------------------+',
        '010@1-34:7 35-80:16',
        '011|[ESP32 die shot unavailable]',
        '011@1-28:7 29-80:16',
        '012|ESP32',
        '012@1-5:14 6-80:16',
        '013|=====',
        '013@1-5:14 6-80:16',
        '014|',
        '014@1-80:16',
        '015|ESP32 is a family of low-cost, energy-efficient microcontrollers that',
        '015@1-70:7 71-80:16',
        '016|support both Wi-Fi and Bluetooth. The chips are designed by Espressif Systems',
        '016@1-60:7 61-77:11 78-78:7 79-80:16',
        '017|and combine a',
        '017@1-14:7 15-80:16',
        '018|Tensilica Xtensa or RISC-V processor with wireless radios, SRAM and peripheral',
        '018@1-79:7 80-80:16',
        '019|controllers on one die.',
        '019@1-23:7 24-80:16',
        '020|',
        '020@1-80:16',
        '021|ESP32         Microcontroller',
        '021@1-12:14 13-14:7 15-48:14 49-80:16',
        '022|------------------------------------------------',
        '022@1-48:7 49-80:16',
        '023|Manufacturer  Espressif Systems',
        '023@1-12:14 13-48:7 49-80:16',
        '024|------------------------------------------------',
        '024@1-48:7 49-80:16',
        '025|Type          Microcontroller',
        '025@1-12:14 13-48:7 49-80:16',
        'tui.dump.end',
        'webapp.meta semantic=1 controls=0 grids=0 canvases=0',
        'webapp.events handlers=0',
        'webapp.cascade h1_color=h1 spec=0.0.1 imp=0 order=2 fg=14',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=wiki_esp32.html rows=25 runs=25',
    ],
    'portal.html': [
        'webapp.image kind=background src=pixel.bmp state=ok native=32x4 fit=32x4 alt=-',
        'webapp.image kind=img src=pixel.bmp state=resized native=32x4 fit=32x2 alt=P4 badge',
        'webapp.render.begin fixture=portal.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/PORTAL.80COL]────────────────────────────────────────────────────────┐',
        '002@1-80:14',
        '003|├─Address:http://p4.local/portal.html──────────────────────────────────────────┤',
        '003@1-80:14',
        '004|│ WELCOME TO P4 NET                              (C) 2026 P4 NET              │',
        '004@1-79:14 80-80:16',
        '005|│ ┌─  FEATURED  ────────────────────────────────────────────────────────────┐ │',
        '005@1-79:14 80-80:16',
        '006|│ │ RETRO WEB / REAL HTML / ONE DOS RENDERER                                │ │',
        '006@1-79:14 80-80:16',
        '007|│ │ Modern markup with a 1990s browser face.                                │ │',
        '007@1-79:14 80-80:16',
        '008|│ │ Entities: copyright (c) registered (r) trademark (tm)           │ │',
        '008@1-64:14 65-80:16',
        '009|│ └───────────────────────────────────────────────────────────────────────┘ │',
        '009@1-77:14 78-80:16',
        '010|+--------------------------------+',
        '010@1-34:7 35-80:16',
        '011||    ....========XXXX    ....====|',
        '011@1-1:7 2-9:0 10-13:6 14-17:3 18-21:7 22-29:0 30-33:6 34-34:7 35-80:16',
        '012||========XXXX    ....========XXXX|',
        '012@1-1:7 2-5:6 6-9:3 10-13:7 14-21:0 22-25:6 26-29:3 30-34:7 35-80:16',
        '013|+--------------------------------+',
        '013@1-34:7 35-80:16',
        '014|│ MAIN MENU                                              [ 01 / 03 ]          │',
        '014@1-79:14 80-80:16',
        '015|│   > 01  DASHBOARD    panels, tables and a canvas chart                      │',
        '015@1-79:14 80-80:16',
        '016|│   > 02  ARTICLE      columns, typography, reading view                      │',
        '016@1-79:14 80-80:16',
        '017|│   > 03  FORM         inputs, a select, submit handler                       │',
        '017@1-79:14 80-80:16',
        '018|│   1 Dashboard   2 Article   3 Form                                           │',
        '018@1-80:14',
        '019|│   Select a page to continue.                                                 │',
        '019@1-80:14',
        '020|│ STATUS Online | 80 columns | no network                                     │',
        '020@1-79:14 80-80:16',
        '021|├─READY | 3 links | press F1 for help──────────────────────────────────────────┤',
        '021@1-80:14',
        '022|└──────────────────────────────────────────────────────────────────────────────┘',
        '022@1-80:14',
        '023|',
        '023@1-80:16',
        '024|',
        '024@1-80:16',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=0 grids=0 canvases=0',
        'webapp.events handlers=0',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=portal.html rows=25 runs=25',
    ],
    'dashboard.html': [
        'webapp.image kind=canvas src=chart state=resized native=64x8 fit=60x3 alt=-',
        'webapp.render.begin fixture=dashboard.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/DASHBOARD.80COL]─────────────────────────────────────────────────────┐',
        '002@1-80:14',
        '003|├─Address:http://p4.local/dashboard.html───────────────────────────────────────┤',
        '003@1-80:14',
        '004|│ LIVE DASHBOARD                              24-hour view / 5 nodes          │',
        '004@1-79:14 80-80:16',
        '005|',
        '005@1-80:16',
        '006|┌UPTIME 99.7%───────────────┐           ┌LOAD 0.42──────────────────┐',
        '006@1-29:11 30-40:16 41-69:11 70-80:16',
        '007|│ ┌─  TRAFFIC  ─────────────────────────────────────────────────────────────┐ │',
        '007@1-79:14 80-80:16',
        '008|+------------------------------------------------------------+',
        '008@1-62:7 63-80:16',
        '009||==============================XXXXXXXXXXXXXXXXXXXXXXXXXXXXXX|',
        '009@1-1:7 2-31:12 32-61:11 62-62:7 63-80:16',
        '010||==============================XXXXXXXXXXXXXXXXXXXXXXXXXXXXXX|',
        '010@1-1:7 2-31:12 32-61:11 62-62:7 63-80:16',
        '011||==============================XXXXXXXXXXXXXXXXXXXXXXXXXXXXXX|',
        '011@1-1:7 2-31:12 32-61:11 62-62:7 63-80:16',
        '012|+------------------------------------------------------------+',
        '012@1-62:7 63-80:16',
        '013|',
        '013@1-80:16',
        '014|│ └───────────────────────────────────────────────────────────────────────┘ │',
        '014@1-77:14 78-80:16',
        '015|',
        '015@1-80:16',
        '016|NODE │ STATE │ MS',
        '016@1-18:7 19-80:16',
        '017|-----------------------',
        '017@1-23:7 24-80:16',
        '018|alpha │ up │ 12',
        '018@1-18:7 19-80:16',
        '019|beta │ up │ 18',
        '019@1-18:7 19-80:16',
        '020|gamma │ warn │ 97',
        '020@1-18:7 19-80:16',
        '021|',
        '021@1-80:16',
        '022|│ TRAFFIC / LAST 24 HOURS              74% PEAK / 61% LOW                      │',
        '022@1-80:14',
        '023|├─READY | panels + table + chart | F1 help─────────────────────────────────────┤',
        '023@1-80:14',
        '024|└──────────────────────────────────────────────────────────────────────────────┘',
        '024@1-80:14',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=0 grids=1 canvases=1',
        'webapp.events handlers=0',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.canvas id=chart w=64 h=8 pixel0=ff5555ff pixel1=55ffffff grad0=ff0000ff grad1=0000ffff round_corner=00 round_centre=ff shadow=ff0000ff',
        'webapp.render.end fixture=dashboard.html rows=25 runs=25',
    ],
    'article.html': [
        'webapp.render.begin fixture=article.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/ARTICLE.80COL]───────────────────────────────────────────────────────┐',
        '002@1-80:14',
        '003|├─Address:http://p4.local/article.html─────────────────────────────────────────┤',
        '003@1-80:14',
        '004|',
        '004@1-80:16',
        '005|│ THE DOS BROWSER REVISITED              issue 07 / reading view              │',
        '005@1-79:14 80-80:16',
        '006|│ ┌─  LEAD  ────────────────────────────────────────────────────────────────┐ │',
        '006@1-79:14 80-80:16',
        '007|│ │ A modern page in an 80-column cell grid: real HTML,                     │ │',
        '007@1-79:14 80-80:16',
        '008|│ │ one cascade, one renderer, CP437 panels, status line.                   │ │',
        '008@1-79:14 80-80:16',
        '009|│ └───────────────────────────────────────────────────────────────────────┘ │',
        '009@1-77:14 78-80:16',
        '010|',
        '010@1-80:16',
        '011|│ Typography: -- em dash  ... ellipsis  EUR euro                 │',
        '011@1-61:14 62-80:16',
        '012|│ Temp 21degC   (c) 2026   (r) P4   (tm) mark                       │',
        '012@1-60:14 61-80:16',
        '013|',
        '013@1-80:16',
        '014|Columns keep the reading rhythm         short lines, wide gutters, clear type',
        '014@1-31:15 32-40:16 41-77:15 78-80:16',
        '015|',
        '015@1-80:16',
        '016|│ > Quoted: the grid is the interface, not a dump.                            │',
        '016@1-79:14 80-80:16',
        '017|│ > Read on: the article continues in two columns.                            │',
        '017@1-79:14 80-80:16',
        '018|',
        '018@1-80:16',
        '019|│ NEXT: Form / Portal │',
        '019@1-8:14 9-12:11 13-15:14 16-21:11 22-23:14 24-80:16',
        '020|',
        '020@1-80:16',
        '021|├─READY | 2-column reading view | F1 help──────────────────────────────────────┤',
        '021@1-80:14',
        '022|└──────────────────────────────────────────────────────────────────────────────┘',
        '022@1-80:14',
        '023|',
        '023@1-80:16',
        '024|',
        '024@1-80:16',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=0 grids=1 canvases=0',
        'webapp.events handlers=0',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=article.html rows=25 runs=25',
    ],
    'form.html': [
        'webapp.render.begin fixture=form.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/FORM.80COL]──────────────────────────────────────────────────────────┐',
        '002@1-80:14',
        '003|├─Address:http://p4.local/form.html────────────────────────────────────────────┤',
        '003@1-80:14',
        '004|',
        '004@1-80:16',
        '005|│ ACCOUNT SETTINGS                                   form / 3 controls        │',
        '005@1-79:14 80-80:16',
        '006|│ ┌─  PROFILE  ─────────────────────────────────────────────────────────────┐ │',
        '006@1-79:14 80-80:16',
        '007|│ │ Name:User:[Ada] │ │',
        '007@1-23:14 24-80:16',
        '008|│ │ Plan [Pro] │ │',
        '008@1-18:14 19-80:16',
        '009|│ │ Notify [x] email                    │ │',
        '009@1-43:14 44-80:16',
        '010|│ │ Mode [x] fast                      │ │',
        '010@1-42:14 43-80:16',
        '011|│ └───────────────────────────────────────────────────────────────────────┘ │',
        '011@1-77:14 78-80:16',
        '012|',
        '012@1-80:16',
        '013|│ [ Save ] Cancel │',
        '013@1-11:14 12-19:11 20-80:16',
        '014|│ RESULT: NOT SAVED YET                                                       │',
        '014@1-79:14 80-80:16',
        '015|',
        '015@1-80:16',
        '016|│ CHANGES APPEAR HERE AFTER YOU SAVE                                          │',
        '016@1-79:14 80-80:16',
        '017|',
        '017@1-80:16',
        '018|├─READY | submit saves settings | F1 help──────────────────────────────────────┤',
        '018@1-80:14',
        '019|└──────────────────────────────────────────────────────────────────────────────┘',
        '019@1-80:14',
        '020|',
        '020@1-80:16',
        '021|',
        '021@1-80:16',
        '022|',
        '022@1-80:16',
        '023|',
        '023@1-80:16',
        '024|',
        '024@1-80:16',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=7 grids=0 canvases=0',
        'webapp.events handlers=1',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=form.html rows=25 runs=25',
    ],
    'docs_article.html': [
        'webapp.image kind=img src=guide-diagram-missing.bmp state=missing native=0x0 fit=0x0 alt=diagram unavailable',
        'webapp.render.begin fixture=docs_article.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/DOCS.80COL]──────────────────────────────────────────────────────────┐',
        '002@1-80:14',
        '003|├─Address:http://p4.local/docs_article.html────────────────────────────────────┤',
        '003@1-80:14',
        '004|│ P4 GUIDE: DOM RENDERER                                                       │',
        '004@1-80:14',
        '005|│ ┌─  OVERVIEW  ─────────────────────────────────────────────────────────────┐ │',
        '005@1-80:14',
        '006|│ One parser, one cascade, one 80x25 grid.                                     │',
        '006@1-80:14',
        '007|│ No second renderer; no network calls made.                                   │',
        '007@1-80:14',
        '008|│ └──────────────────────────────────────────────────────────────────────────┘ │',
        '008@1-80:14',
        '009|[diagram unavailable]',
        '009@1-22:7 23-80:16',
        '010|│ API: parse / cascade / render tree (one pass)                                │',
        '010@1-80:14',
        '011|API reference Index',
        '011@1-13:11 14-14:7 15-19:11 20-80:16',
        '012|[ OK ]',
        '012@1-6:7 7-80:16',
        '013|│ STATUS Documented | revision 2 | offline                                     │',
        '013@1-80:14',
        '014|├─READY | documentation | 2 links | F1 help────────────────────────────────────┤',
        '014@1-80:14',
        '015|└──────────────────────────────────────────────────────────────────────────────┘',
        '015@1-80:14',
        '016|',
        '016@1-80:16',
        '017|',
        '017@1-80:16',
        '018|',
        '018@1-80:16',
        '019|',
        '019@1-80:16',
        '020|',
        '020@1-80:16',
        '021|',
        '021@1-80:16',
        '022|',
        '022@1-80:16',
        '023|',
        '023@1-80:16',
        '024|',
        '024@1-80:16',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=1 grids=0 canvases=0',
        'webapp.events handlers=1',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=docs_article.html rows=25 runs=25',
    ],
    'news_list.html': [
        'webapp.image kind=img src=wire-photo-missing.bmp state=missing native=0x0 fit=0x0 alt=wire photo unavailable',
        'webapp.render.begin fixture=news_list.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/NEWS.80COL]──────────────────────────────────────────────────────────┐',
        '002@1-80:14',
        '003|├─Address:http://p4.local/news_list.html───────────────────────────────────────┤',
        '003@1-80:14',
        '004|│ P4 NEWS WIRE                                                                 │',
        '004@1-80:14',
        '005|│ ┌─  LATEST  ───────────────────────────────────────────────────────────────┐ │',
        '005@1-80:14',
        '006|│ 01  Renderer gets a CP437 frame mode                                         │',
        '006@1-80:14',
        '007|│ 02  Palette stays in sixteen colours                                         │',
        '007@1-80:14',
        '008|│ 03  Canvas joins the one DOM pass                                            │',
        '008@1-80:14',
        '009|│ └──────────────────────────────────────────────────────────────────────────┘ │',
        '009@1-80:14',
        '010|[wire photo unavailable]',
        '010@1-25:7 26-80:16',
        '011|Read story 01 Story 02',
        '011@1-13:11 14-14:7 15-22:11 23-80:16',
        '012|[ OK ]',
        '012@1-6:7 7-80:16',
        '013|│ STATUS Online | 3 stories | no network                                       │',
        '013@1-80:14',
        '014|├─READY | 3 stories | 2 links | F1 help────────────────────────────────────────┤',
        '014@1-80:14',
        '015|└──────────────────────────────────────────────────────────────────────────────┘',
        '015@1-80:14',
        '016|',
        '016@1-80:16',
        '017|',
        '017@1-80:16',
        '018|',
        '018@1-80:16',
        '019|',
        '019@1-80:16',
        '020|',
        '020@1-80:16',
        '021|',
        '021@1-80:16',
        '022|',
        '022@1-80:16',
        '023|',
        '023@1-80:16',
        '024|',
        '024@1-80:16',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=1 grids=0 canvases=0',
        'webapp.events handlers=1',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=news_list.html rows=25 runs=25',
    ],
    'search_results.html': [
        'webapp.image kind=img src=thumb-missing.bmp state=missing native=0x0 fit=0x0 alt=thumbnail unavailable',
        'webapp.render.begin fixture=search_results.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/SEARCH.80COL]────────────────────────────────────────────────────────┐',
        '002@1-80:14',
        '003|├─Address:http://p4.local/search_results.html──────────────────────────────────┤',
        '003@1-80:14',
        '004|│ SEARCH RESULTS FOR "DOS"                                                     │',
        '004@1-80:14',
        '005|│ ┌─  MATCHES 1-3 OF 3  ─────────────────────────────────────────────────────┐ │',
        '005@1-80:14',
        '006|│ 1  DOS browser / one renderer / 80 cols                                      │',
        '006@1-80:14',
        '007|│ 2  CP437 panels and a status line                                            │',
        '007@1-80:14',
        '008|│ 3  DOS palette in sixteen colours                                            │',
        '008@1-80:14',
        '009|│ └──────────────────────────────────────────────────────────────────────────┘ │',
        '009@1-80:14',
        '010|[thumbnail unavailable]',
        '010@1-24:7 25-80:16',
        '011|Open result 1 Result 2',
        '011@1-13:11 14-14:7 15-22:11 23-80:16',
        '012|[ OK ]',
        '012@1-6:7 7-80:16',
        '013|│ STATUS Done | 3 hits | 0 ms                                                  │',
        '013@1-80:14',
        '014|├─READY | 3 results | 2 links | F1 help────────────────────────────────────────┤',
        '014@1-80:14',
        '015|└──────────────────────────────────────────────────────────────────────────────┘',
        '015@1-80:14',
        '016|',
        '016@1-80:16',
        '017|',
        '017@1-80:16',
        '018|',
        '018@1-80:16',
        '019|',
        '019@1-80:16',
        '020|',
        '020@1-80:16',
        '021|',
        '021@1-80:16',
        '022|',
        '022@1-80:16',
        '023|',
        '023@1-80:16',
        '024|',
        '024@1-80:16',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=1 grids=0 canvases=0',
        'webapp.events handlers=1',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=search_results.html rows=25 runs=25',
    ],
    'product_detail.html': [
        'webapp.image kind=img src=pixel.bmp state=resized native=32x4 fit=32x2 alt=P4 badge',
        'webapp.render.begin fixture=product_detail.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/PRODUCT.80COL]───────────────────────────────────────────────────────┐',
        '002@1-80:14',
        '003|├─Address:http://p4.local/product_detail.html──────────────────────────────────┤',
        '003@1-80:14',
        '004|│ P4 TERMINAL MODEL 80                                                         │',
        '004@1-80:14',
        '005|│ ┌─  SPECIFICATION  ────────────────────────────────────────────────────────┐ │',
        '005@1-80:14',
        '006|│ Display   80 x 25 cell grid                                                  │',
        '006@1-80:14',
        '007|│ Colours   16 entry DOS palette                                               │',
        '007@1-80:14',
        '008|│ Input     keyboard and touch                                                 │',
        '008@1-80:14',
        '009|│ └──────────────────────────────────────────────────────────────────────────┘ │',
        '009@1-80:14',
        '010|+--------------------------------+',
        '010@1-34:7 35-80:16',
        '011||    ....========XXXX    ....====|',
        '011@1-1:7 2-9:0 10-13:6 14-17:3 18-21:7 22-29:0 30-33:6 34-34:7 35-80:16',
        '012||========XXXX    ....========XXXX|',
        '012@1-1:7 2-5:6 6-9:3 10-13:7 14-21:0 22-25:6 26-29:3 30-34:7 35-80:16',
        '013|+--------------------------------+',
        '013@1-34:7 35-80:16',
        '014|',
        '014@1-80:16',
        '015|│ Price: 80 credits  |  in stock                                               │',
        '015@1-80:14',
        '016|Order now Compare',
        '016@1-9:11 10-10:7 11-17:11 18-80:16',
        '017|[ OK ]',
        '017@1-6:7 7-80:16',
        '018|│ STATUS Available | offline catalogue                                         │',
        '018@1-80:14',
        '019|├─READY | product detail | 2 links | F1 help───────────────────────────────────┤',
        '019@1-80:14',
        '020|└──────────────────────────────────────────────────────────────────────────────┘',
        '020@1-80:14',
        '021|',
        '021@1-80:16',
        '022|',
        '022@1-80:16',
        '023|',
        '023@1-80:16',
        '024|',
        '024@1-80:16',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=1 grids=0 canvases=0',
        'webapp.events handlers=1',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=product_detail.html rows=25 runs=25',
    ],
    'login_form.html': [
        'webapp.render.begin fixture=login_form.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/LOGIN.80COL]─────────────────────────────────────────────────────────┐',
        '002@1-80:14',
        '003|├─Address:http://p4.local/login_form.html──────────────────────────────────────┤',
        '003@1-80:14',
        '004|│ SIGN IN TO P4 NET                                                            │',
        '004@1-80:14',
        '005|│ ┌─  CREDENTIALS  ──────────────────────────────────────────────────────────┐ │',
        '005@1-80:14',
        '006|User:[ada]',
        '006@1-10:7 11-80:16',
        '007|[hidden] [x] remember',
        '007@1-21:7 22-80:16',
        '008|│ └──────────────────────────────────────────────────────────────────────────┘ │',
        '008@1-80:14',
        '009|',
        '009@1-80:16',
        '010|[ Sign in ] Reset password',
        '010@1-12:7 13-26:11 27-80:16',
        '011|│ RESULT: NOT SIGNED IN YET                                                    │',
        '011@1-80:14',
        '012|│ STATUS Secure | offline | no network                                         │',
        '012@1-80:14',
        '013|├─READY | sign in | 1 handler | F1 help────────────────────────────────────────┤',
        '013@1-80:14',
        '014|└──────────────────────────────────────────────────────────────────────────────┘',
        '014@1-80:14',
        '015|',
        '015@1-80:16',
        '016|',
        '016@1-80:16',
        '017|',
        '017@1-80:16',
        '018|',
        '018@1-80:16',
        '019|',
        '019@1-80:16',
        '020|',
        '020@1-80:16',
        '021|',
        '021@1-80:16',
        '022|',
        '022@1-80:16',
        '023|',
        '023@1-80:16',
        '024|',
        '024@1-80:16',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=5 grids=0 canvases=0',
        'webapp.events handlers=1',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=login_form.html rows=25 runs=25',
    ],
    'status_dashboard.html': [
        'webapp.image kind=canvas src=gauge state=resized native=64x8 fit=60x3 alt=-',
        'webapp.render.begin fixture=status_dashboard.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/STATUS.80COL]────────────────────────────────────────────────────────┐',
        '002@1-80:14',
        '003|├─Address:http://p4.local/status_dashboard.html────────────────────────────────┤',
        '003@1-80:14',
        '004|│ NETWORK STATUS BOARD                                                         │',
        '004@1-80:14',
        '005|',
        '005@1-80:16',
        '006|┌NODES 5───────────┐                    ┌LOAD 0.42────────┐',
        '006@1-20:11 21-40:16 41-59:11 60-80:16',
        '007|│ ┌─  SIGNAL  ───────────────────────────────────────────────────────────────┐ │',
        '007@1-80:14',
        '008|+------------------------------------------------------------+',
        '008@1-62:7 63-80:16',
        '009||==============================XXXXXXXXXXXXXXXXXXXXXXXXXXXXXX|',
        '009@1-1:7 2-31:12 32-61:11 62-62:7 63-80:16',
        '010||==============================XXXXXXXXXXXXXXXXXXXXXXXXXXXXXX|',
        '010@1-1:7 2-31:12 32-61:11 62-62:7 63-80:16',
        '011||==============================XXXXXXXXXXXXXXXXXXXXXXXXXXXXXX|',
        '011@1-1:7 2-31:12 32-61:11 62-62:7 63-80:16',
        '012|+------------------------------------------------------------+',
        '012@1-62:7 63-80:16',
        '013|',
        '013@1-80:16',
        '014|│ └──────────────────────────────────────────────────────────────────────────┘ │',
        '014@1-80:14',
        '015|',
        '015@1-80:16',
        '016|NODE │ STATE │ MS',
        '016@1-18:7 19-80:16',
        '017|-----------------------',
        '017@1-23:7 24-80:16',
        '018|alpha │ up │ 12',
        '018@1-18:7 19-80:16',
        '019|beta │ warn │ 97',
        '019@1-18:7 19-80:16',
        '020|',
        '020@1-80:16',
        '021|[ Refresh ] Full view',
        '021@1-12:7 13-21:11 22-80:16',
        '022|│ STATUS Online | 2 nodes | 24-hour view                                       │',
        '022@1-80:14',
        '023|├─READY | dashboard | 1 handler | F1 help──────────────────────────────────────┤',
        '023@1-80:14',
        '024|└──────────────────────────────────────────────────────────────────────────────┘',
        '024@1-80:14',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=1 grids=1 canvases=1',
        'webapp.events handlers=1',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.canvas id=gauge w=64 h=8 pixel0=ff5555ff pixel1=55ffffff grad0=ff0000ff grad1=0000ffff round_corner=00 round_centre=ff shadow=ff0000ff',
        'webapp.render.end fixture=status_dashboard.html rows=25 runs=25',
    ],
    'blog_thread.html': [
        'webapp.image kind=img src=avatar-missing.bmp state=missing native=0x0 fit=0x0 alt=avatar unavailable',
        'webapp.render.begin fixture=blog_thread.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/BLOG.80COL]──────────────────────────────────────────────────────────┐',
        '002@1-80:14',
        '003|├─Address:http://p4.local/blog_thread.html─────────────────────────────────────┤',
        '003@1-80:14',
        '004|│ THREAD: ONE RENDERER                                                         │',
        '004@1-80:14',
        '005|│ ┌─  POSTS 1-3  ────────────────────────────────────────────────────────────┐ │',
        '005@1-80:14',
        '006|│ ada    The grid is the interface.                                            │',
        '006@1-80:14',
        '007|│ bob    Agreed: one cascade, one pass.                                        │',
        '007@1-80:14',
        '008|│ cy     A 1990s face on modern markup.                                        │',
        '008@1-80:14',
        '009|│ └──────────────────────────────────────────────────────────────────────────┘ │',
        '009@1-80:14',
        '010|[avatar unavailable]',
        '010@1-21:7 22-80:16',
        '011|Reply Board',
        '011@1-5:11 6-6:7 7-11:11 12-80:16',
        '012|[ OK ]',
        '012@1-6:7 7-80:16',
        '013|│ STATUS Open | 3 posts | offline                                              │',
        '013@1-80:14',
        '014|├─READY | thread | 2 links | F1 help───────────────────────────────────────────┤',
        '014@1-80:14',
        '015|└──────────────────────────────────────────────────────────────────────────────┘',
        '015@1-80:14',
        '016|',
        '016@1-80:16',
        '017|',
        '017@1-80:16',
        '018|',
        '018@1-80:16',
        '019|',
        '019@1-80:16',
        '020|',
        '020@1-80:16',
        '021|',
        '021@1-80:16',
        '022|',
        '022@1-80:16',
        '023|',
        '023@1-80:16',
        '024|',
        '024@1-80:16',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=1 grids=0 canvases=0',
        'webapp.events handlers=1',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=blog_thread.html rows=25 runs=25',
    ],
    'responsive_gallery.html': [
        'webapp.image kind=img src=pixel.bmp state=resized native=32x4 fit=32x2 alt=P4 badge',
        'webapp.image kind=img src=pixel.bmp state=resized native=32x4 fit=32x2 alt=deferred badge',
        'webapp.image kind=img src=gallery-hero-missing.bmp state=missing native=32x4 fit=0x0 alt=hero unavailable',
        'webapp.render.begin fixture=responsive_gallery.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/GALLERY.80COL]────────────────────────────────────────────────────────',
        '002@1-80:14',
        '003|├─Address:http://p4.local/responsive_gallery.html───────────────────────────────',
        '003@1-80:14',
        '004|│ RESPONSIVE IMAGE GALLERY',
        '004@1-80:14',
        '005|│',
        '005@1-1:14 2-80:16',
        '006|│ ┌─  SRCSET  ────────────────────────────────────────────────────────────────┐',
        '006@1-80:14',
        '007|│',
        '007@1-1:14 2-80:16',
        '008|+--------------------------------+',
        '008@1-34:7 35-80:16',
        '009||    ....========XXXX    ....====|',
        '009@1-1:7 2-9:0 10-13:6 14-17:3 18-21:7 22-29:0 30-33:6 34-34:7 35-80:16',
        '010||========XXXX    ....========XXXX|',
        '010@1-1:7 2-5:6 6-9:3 10-13:7 14-21:0 22-25:6 26-29:3 30-34:7 35-80:16',
        '011|+--------------------------------+',
        '011@1-34:7 35-80:16',
        '012|',
        '012@1-80:16',
        '013|│ └──────────────────────────────────────────────────────────────────────────┘ │',
        '013@1-80:14',
        '014|+--------------------------------+',
        '014@1-34:7 35-80:16',
        '015||    ....========XXXX    ....====|',
        '015@1-1:7 2-9:0 10-13:6 14-17:3 18-21:7 22-29:0 30-33:6 34-34:7 35-80:16',
        '016||========XXXX    ....========XXXX|',
        '016@1-1:7 2-5:6 6-9:3 10-13:7 14-21:0 22-25:6 26-29:3 30-34:7 35-80:16',
        '017|+--------------------------------+',
        '017@1-34:7 35-80:16',
        '018|',
        '018@1-80:16',
        '019|[hero unavailable] │ STATUS Offline | 3 sources | one sampler',
        '019@1-19:7 20-80:14',
        '020|│',
        '020@1-1:14 2-80:16',
        '021|[ Next ] Detail',
        '021@1-9:7 10-15:11 16-80:16',
        '022|├─READY | gallery | 1 handler | F1',
        '022@1-35:14 36-80:16',
        '023|help─────────────────────────────────────────┤',
        '023@1-46:14 47-80:16',
        '024|└──────────────────────────────────────────────────────────────────────────────┘',
        '024@1-80:14',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=1 grids=0 canvases=0',
        'webapp.events handlers=1',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=responsive_gallery.html rows=25 runs=25',
    ],
    'picture_card.html': [
        'webapp.image kind=background src=pixel.bmp state=ok native=32x4 fit=32x4 alt=-',
        'webapp.image kind=img src=pixel.bmp state=resized native=32x4 fit=32x2 alt=source badge',
        'webapp.render.begin fixture=picture_card.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/CARD.80COL]───────────────────────────────────────────────────────────',
        '002@1-80:14',
        '003|├─Address:http://p4.local/picture_card.html─────────────────────────────────────',
        '003@1-80:14',
        '004|│ PICTURE CARD / ONE IMAGE SINK',
        '004@1-80:14',
        '005|│',
        '005@1-1:14 2-80:16',
        '006|│ ┌─  PICTURE  ───────────────────────────────────────────────────────────────┐',
        '006@1-80:14',
        '007|│',
        '007@1-1:14 2-80:16',
        '008|+--------------------------------+',
        '008@1-34:7 35-80:16',
        '009||    ....========XXXX    ....====|',
        '009@1-1:7 2-9:0 10-13:6 14-17:3 18-21:7 22-29:0 30-33:6 34-34:7 35-80:16',
        '010||========XXXX    ....========XXXX|',
        '010@1-1:7 2-5:6 6-9:3 10-13:7 14-21:0 22-25:6 26-29:3 30-34:7 35-80:16',
        '011|+--------------------------------+',
        '011@1-34:7 35-80:16',
        '012|',
        '012@1-80:16',
        '013|┌BACKGROUND 32x4─────────────────┐',
        '013@1-34:11 35-80:16',
        '014|│ └──────────────────────────────────────────────────────────────────────────┘ │',
        '014@1-80:14',
        '015|│ STATUS Offline | picture + backdrop | one palette                            │',
        '015@1-80:14',
        '016|[ Flip ] Docs',
        '016@1-9:7 10-13:11 14-80:16',
        '017|├─READY | card | 1 handler | F1 help───────────────────────────────────────────┤',
        '017@1-80:14',
        '018|└──────────────────────────────────────────────────────────────────────────────┘',
        '018@1-80:14',
        '019|',
        '019@1-80:16',
        '020|',
        '020@1-80:16',
        '021|',
        '021@1-80:16',
        '022|',
        '022@1-80:16',
        '023|',
        '023@1-80:16',
        '024|',
        '024@1-80:16',
        '025|',
        '025@1-80:16',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=1 grids=0 canvases=0',
        'webapp.events handlers=1',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.render.end fixture=picture_card.html rows=25 runs=25',
    ],
    'canvas_vga.html': [
        'webapp.image kind=background src=pixel.bmp state=ok native=32x4 fit=32x4 alt=-',
        'webapp.image kind=canvas src=vga state=resized native=64x8 fit=60x3 alt=-',
        'webapp.image kind=img src=pixel.bmp state=resized native=32x4 fit=32x2 alt=indexed badge',
        'webapp.render.begin fixture=canvas_vga.html cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:16',
        '002|┌─[P4.NET/VGA.80COL]────────────────────────────────────────────────────────────',
        '002@1-80:14',
        '003|├─Address:http://p4.local/canvas_vga.html───────────────────────────────────────',
        '003@1-80:14',
        '004|│ INDEXED CANVAS / 256 COLOURS',
        '004@1-80:14',
        '005|│',
        '005@1-1:14 2-80:16',
        '006|',
        '006@1-80:16',
        '007|┌INDEX 320x200─┐                        ┌CELLS 80x25──┐',
        '007@1-16:11 17-40:16 41-55:11 56-80:16',
        '008|│ ┌─  CANVAS  ────────────────────────────────────────────────────────────────┐',
        '008@1-80:14',
        '009|│',
        '009@1-1:14 2-80:16',
        '010|+------------------------------------------------------------+',
        '010@1-62:7 63-80:16',
        '011||==============================XXXXXXXXXXXXXXXXXXXXXXXXXXXXXX|',
        '011@1-1:7 2-31:12 32-61:11 62-62:7 63-80:16',
        '012||==============================XXXXXXXXXXXXXXXXXXXXXXXXXXXXXX|',
        '012@1-1:7 2-31:12 32-61:11 62-62:7 63-80:16',
        '013||==============================XXXXXXXXXXXXXXXXXXXXXXXXXXXXXX|',
        '013@1-1:7 2-31:12 32-61:11 62-62:7 63-80:16',
        '014|+------------------------------------------------------------+',
        '014@1-62:7 63-80:16',
        '015|',
        '015@1-80:16',
        '016|+--------------------------------+',
        '016@1-34:7 35-80:16',
        '017||    ....========XXXX    ....====|',
        '017@1-1:7 2-9:0 10-13:6 14-17:3 18-21:7 22-29:0 30-33:6 34-34:7 35-80:16',
        '018||========XXXX    ....========XXXX|',
        '018@1-1:7 2-5:6 6-9:3 10-13:7 14-21:0 22-25:6 26-29:3 30-34:7 35-80:16',
        '019|+--------------------------------+',
        '019@1-34:7 35-80:16',
        '020|│ └──────────────────────────────────────────────────────────────────────────┘ │',
        '020@1-80:14',
        '021|│ STATUS Offline | one quantiser | text stays 80x25',
        '021@1-80:14',
        '022|│',
        '022@1-1:14 2-80:16',
        '023|[ Paint ] Card',
        '023@1-10:7 11-14:11 15-80:16',
        '024|├─READY | indexed | 1 handler | F1 help───────────────────────────────────────┤',
        '024@1-79:14 80-80:16',
        '025|└──────────────────────────────────────────────────────────────────────────────┘',
        '025@1-80:14',
        'tui.dump.end',
        'webapp.meta semantic=4 controls=1 grids=1 canvases=1',
        'webapp.events handlers=1',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.canvas id=vga w=64 h=8 pixel0=ff5555ff pixel1=55ffffff grad0=ff0000ff grad1=0000ffff round_corner=00 round_centre=ff shadow=ff0000ff',
        'webapp.render.end fixture=canvas_vga.html rows=25 runs=25',
    ],
    'xml_wellformed.xhtml': [
        'webapp.image kind=img src=esp32-module.bmp state=resized native=64x8 fit=32x2 alt=module',
        'webapp.render.begin fixture=xml_wellformed.xhtml cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:7',
        '002|XML & XHTML',
        '002@1-11:12 12-80:7',
        '003|===========',
        '003@1-11:12 12-80:7',
        '004|',
        '004@1-80:7',
        '005|Entities: <tag>A&"done".',
        '005@1-24:11 25-80:7',
        '006|',
        '006@1-80:7',
        '007|Self-closed image: +--------------------------------+',
        '007@1-53:16 54-80:7',
        '008||..=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-|',
        '008@1-1:16 2-3:0 4-33:8 34-34:16 35-80:7',
        '009||.........-  ::::::::.  .........|',
        '009@1-1:16 2-10:0 11-11:8 12-13:0 14-22:8 23-24:0 25-25:8 26-33:0 34-34:16 35-80:7',
        '010|+--------------------------------+',
        '010@1-34:16 35-80:7',
        '011|',
        '011@1-80:7',
        '012|',
        '012@1-80:7',
        '013|  if (a < b) { x(); }',
        '013@1-2:7 3-21:15 22-80:7',
        '014|',
        '014@1-80:7',
        '015|Namespace URI: http://www.w3.org/1999/xhtml',
        '015@1-43:16 44-80:7',
        '016|',
        '016@1-80:7',
        '017|  - One parser for HTML and XML',
        '017@1-2:7 3-31:16 32-80:7',
        '018|  - One DOM for both',
        '018@1-2:7 3-20:16 21-80:7',
        '019|  - One renderer for both',
        '019@1-2:7 3-25:16 26-80:7',
        '020|  - No tag-soup repair',
        '020@1-2:7 3-22:16 23-80:7',
        '021|  - Namespaces resolved',
        '021@1-2:7 3-23:16 24-80:7',
        '022|',
        '022@1-80:7',
        '023|  | Strict input, honest errors.',
        '023@1-2:7 3-32:8 33-80:7',
        '024|',
        '024@1-80:7',
        '025|The quick brown fox jumps over the lazy dog. Pack my box with five dozen',
        '025@1-77:16 78-80:7',
        'tui.dump.end',
        'webapp.meta semantic=0 controls=0 grids=0 canvases=0',
        'webapp.events handlers=0',
        'webapp.cascade h1_color=h1 spec=0.0.1 imp=0 order=0 fg=12',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.xml ok=1 ns=2',
        'webapp.render.end fixture=xml_wellformed.xhtml rows=25 runs=25',
    ],
    'xml_namespaces.xml': [
        'webapp.render.begin fixture=xml_namespaces.xml cols=80 rows=25',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:7',
        '002|Namespaced Feed & Chains',
        '002@1-24:15 25-80:7',
        '003|========================',
        '003@1-24:15 25-80:7',
        '004|',
        '004@1-80:7',
        '005|Entities: <tag>A&"done".',
        '005@1-24:16 25-80:7',
        '006|3',
        '006@1-1:16 2-80:7',
        '007|Numeric: ABC predefined: &<>.',
        '007@1-29:16 30-80:7',
        '008|',
        '008@1-80:7',
        '009|  - Namespace resolved to a URI',
        '009@1-2:7 3-31:16 32-80:7',
        '010|  - Prefix kept in the qname',
        '010@1-2:7 3-28:16 29-80:7',
        '011|  - CDATA preserved',
        '011@1-2:7 3-19:16 20-80:7',
        '012|  - No tag-soup repair',
        '012@1-2:7 3-22:16 23-80:7',
        '013|',
        '013@1-80:7',
        '014|  a < b && c > d',
        '014@1-2:7 3-16:15 17-80:7',
        '015|',
        '015@1-80:7',
        '016|  | Strict input, honest errors.',
        '016@1-2:7 3-32:8 33-80:7',
        '017|',
        '017@1-80:7',
        '018|The quick brown fox jumps over the lazy dog. Pack my box with five dozen liquor',
        '018@1-80:16',
        '019|jugs.',
        '019@1-5:16 6-80:7',
        '020|',
        '020@1-80:7',
        '021|Second paragraph: how vexingly quick daft zebras jump. Digits 0123456789.',
        '021@1-73:16 74-80:7',
        '022|',
        '022@1-80:7',
        '023|',
        '023@1-80:7',
        '024|',
        '024@1-80:7',
        '025|',
        '025@1-80:7',
        'tui.dump.end',
        'webapp.meta semantic=0 controls=0 grids=0 canvases=0',
        'webapp.events handlers=0',
        'webapp.entity &amp;=0026/5 &reg=00AE/4 &#x41;=0041/6 &#1114112;=FFFD/10 &#x80;=20AC/6 &hellip;=2026/8',
        'webapp.xml ok=1 ns=2',
        'webapp.render.end fixture=xml_namespaces.xml rows=25 runs=25',
    ],
    'xml_malformed.xhtml': [
        'webapp.render.begin fixture=xml_malformed.xhtml cols=80 rows=25',
        'webapp.xml ok=0 reason=xml not well-formed: mismatched tag line=5 col=16',
        'tui.dump cols=80 from=1 to=25',
        '001|',
        '001@1-80:7',
        '002|',
        '002@1-80:7',
        '003|',
        '003@1-80:7',
        '004|',
        '004@1-80:7',
        '005|',
        '005@1-80:7',
        '006|',
        '006@1-80:7',
        '007|',
        '007@1-80:7',
        '008|',
        '008@1-80:7',
        '009|',
        '009@1-80:7',
        '010|',
        '010@1-80:7',
        '011|',
        '011@1-80:7',
        '012|',
        '012@1-80:7',
        '013|',
        '013@1-80:7',
        '014|',
        '014@1-80:7',
        '015|',
        '015@1-80:7',
        '016|',
        '016@1-80:7',
        '017|',
        '017@1-80:7',
        '018|',
        '018@1-80:7',
        '019|',
        '019@1-80:7',
        '020|',
        '020@1-80:7',
        '021|',
        '021@1-80:7',
        '022|',
        '022@1-80:7',
        '023|',
        '023@1-80:7',
        '024|',
        '024@1-80:7',
        '025|',
        '025@1-80:7',
        'tui.dump.end',
        'webapp.render.end fixture=xml_malformed.xhtml rows=25 runs=25',
    ],
}

RUN_ITEM_RE = re.compile(r"^(\d+)-(\d+):(\d+)$")
TOFU = ("\u25a1", "\u25af", "\u23a5", "\ufffd")  # □ ▯ ⎕ U+FFFD
DEBUG_TOKENS = ("\\u00", "webapp.", "dom_", "css_", "debug", "trace")

MIN_ROWS = 20
MIN_NONBLANK_ROWS = 10
MIN_RUNS = 20
MIN_INK = 300
MAX_COLS = 80
FG_LINK = 11          # DOS bright cyan: the anchor colour in the real dump
FG_BG = 16            # transparent/background: not an inked foreground

# Static wiring facts (STATIC only: no runtime/device claim is made here).
WIRING_PATHS = {
    "commands": ROOT / "components" / "command" / "browser_commands.c",
    "engine": ROOT / "components" / "browser" / "src" / "browser_engine.c",
    "dom": ROOT / "components" / "markdown" / "dom_render.c",
    "domxml": ROOT / "components" / "markdown" / "dom_xml.c",
    "tui": ROOT / "components" / "tui" / "tui.c",
    "modal": ROOT / "components" / "modal" / "modal_surf.h",
    "shell": ROOT / "components" / "command" / "command.c",
    "browserapi": ROOT / "components" / "browser" / "include" / "browser.h",
    "browsercache": ROOT / "components" / "browser" / "src" / "browser_cache.c",
    "render": ROOT / "tools" / "host" / "main" / "host_webapp_render.c",
}


# ---------------------------------------------------------------------------
# Emission helpers: every input here is what the real renderer printed.
# ---------------------------------------------------------------------------
def parse(raw: str, fixture: str):
    return hwg.parse_emission(raw, fixture, FIXTURE_DIR)


def baseline_raw(fixture: str) -> str:
    lines = BASELINES.get(fixture)
    if not lines:
        raise GateError("no embedded baseline for %s" % fixture)
    return "\n".join(lines) + "\n"


def row_has(result, needle: str) -> bool:
    return any(needle in text for text in result.rows.values())


def coloured_spans(result, needle: str,
                   fg: Optional[int]) -> List[Tuple[int, int, int]]:
    """(row, first_col, last_col) where @p needle sits inside a matching run.

    fg=None means "any inked foreground" (not the transparent/background 16):
    the exact h1 grey/black shade is a CSS decision, but a heading must still
    be painted with some foreground rather than silently falling back to bg.
    """
    spans: List[Tuple[int, int, int]] = []
    for index, text in result.rows.items():
        pos = text.find(needle)
        while pos >= 0:
            start, end = pos + 1, pos + len(needle)
            for item in result.runs.get(index, ()):
                match = RUN_ITEM_RE.match(item)
                if match is None:
                    continue
                lo, hi, colour = (int(match.group(1)), int(match.group(2)),
                                  int(match.group(3)))
                matches = colour != FG_BG if fg is None else colour == fg
                if matches and lo <= start and hi >= end:
                    spans.append((index, start, end))
                    break
            pos = text.find(needle, pos + 1)
    return spans


def image_states(result) -> List[str]:
    states = []
    for line in result.images:
        match = hwg.IMAGE_RE.match(line)
        if match is not None:
            states.append(match.group(3))
    return states


def xml_fails(result, fixture: str) -> List[str]:
    """Assert the strict XML path: a well-formed document rendered through the
    ONE DOM/renderer, or a malformed document rejected with a specific reason
    and no tag-soup repair. No second parser is involved on the host lane."""
    fails: List[str] = []
    xml_lines = [line for line in result.lines if line.startswith("webapp.xml ")]
    if len(xml_lines) != 1:
        fails.append("expected exactly one webapp.xml report, got %d" % len(xml_lines))
        return fails
    line = xml_lines[0]
    if fixture in XML_MALFORMED:
        if "webapp.xml ok=0" not in line:
            fails.append("malformed XML was not rejected: %s" % line)
        if "reason=xml not well-formed" not in line:
            fails.append("malformed XML reason is not the strict-parser reason: %s" % line)
        if "line=" not in line or "col=" not in line:
            fails.append("malformed XML report lacks a line/column: %s" % line)
        if any(text.strip() for text in result.rows.values()):
            fails.append("malformed XML was repaired into page content")
    else:
        if "webapp.xml ok=1" not in line:
            fails.append("well-formed XML was not accepted: %s" % line)
        if "ns=" not in line:
            fails.append("well-formed XML report lacks a namespace count: %s" % line)
    return fails


def shape_fails(result) -> List[str]:
    """Reject a blank, tiny, over-wide or tofu-filled render."""
    fails: List[str] = []
    if len(result.rows) < MIN_ROWS:
        fails.append("only %d row(s), expected >= %d (blank/tiny render)"
                     % (len(result.rows), MIN_ROWS))
    nonblank = [idx for idx, text in result.rows.items() if text.strip()]
    if len(nonblank) < MIN_NONBLANK_ROWS:
        fails.append("only %d non-blank row(s), expected >= %d"
                     % (len(nonblank), MIN_NONBLANK_ROWS))
    ink = sum(len(text.strip()) for text in result.rows.values())
    if ink < MIN_INK:
        fails.append("only %d visible cell(s), expected >= %d" % (ink, MIN_INK))
    if len(result.runs) < MIN_RUNS:
        fails.append("only %d colour run(s), expected >= %d"
                     % (len(result.runs), MIN_RUNS))
    for index, text in sorted(result.rows.items()):
        if len(text) > MAX_COLS:
            fails.append("row %03d is %d columns wide (> %d)"
                         % (index, len(text), MAX_COLS))
        for glyph in TOFU:
            if glyph in text:
                fails.append("row %03d has tofu/empty-box glyph %r" % (index, glyph))
        low = text.lower()
        for token in DEBUG_TOKENS:
            if token in low:
                fails.append("row %03d has raw debug token %r" % (index, token))
    return fails


def wiki_fails(result) -> List[str]:
    """Assert the wiki page's ACTUAL emitted content, not its source HTML."""
    fails: List[str] = []
    if not any(text.startswith("ESP32") for text in result.rows.values()):
        fails.append("infobox/wiki H1 'ESP32' was not emitted as a row prefix")
    if not coloured_spans(result, "ESP32", None):
        fails.append("'ESP32' H1 has no inked foreground run (heading colour lost)")
    if not coloured_spans(result, "Espressif Systems", FG_LINK):
        fails.append("'Espressif Systems' anchor has no fg=%d bright-cyan run" % FG_LINK)
    if not row_has(result, "240 MHz"):
        fails.append("'240 MHz' specification was silently dropped")
    for needle in ("Manufacturer", "Microcontroller", "Espressif Systems"):
        if not row_has(result, needle):
            fails.append("infobox row %r is missing" % needle)
    states = image_states(result)
    for state in ("resized", "missing"):
        if state not in states:
            fails.append("image outcome %r was silently dropped" % state)
    if len(result.images) < 2:
        fails.append("expected >= 2 image outcome lines, got %d" % len(result.images))
    for line in result.images:
        match = hwg.IMAGE_RE.match(line)
        if match is not None and match.group(3) == "missing":
            if match.group(8).strip() in ("", "-"):
                fails.append("missing image has no visible alt text: %s" % line)
    return fails


EXPECTED_HEADINGS = {
    "portal.html": ("WELCOME TO P4 NET", "STATUS", "READY", "3 links"),
    "dashboard.html": ("LIVE DASHBOARD", "NODE", "STATE", "TRAFFIC"),
    "article.html": ("THE DOS BROWSER REVISITED", "NEXT:"),
    "form.html": ("ACCOUNT SETTINGS", "RESULT: NOT SAVED YET"),
    "docs_article.html": ("P4 GUIDE: DOM RENDERER", "OVERVIEW",
                          "STATUS Documented", "READY"),
    "news_list.html": ("P4 NEWS WIRE", "LATEST", "3 stories", "READY"),
    "search_results.html": ('SEARCH RESULTS FOR "DOS"', "MATCHES 1-3 OF 3",
                            "3 hits", "READY"),
    "product_detail.html": ("P4 TERMINAL MODEL 80", "SPECIFICATION",
                            "Price: 80 credits", "READY"),
    "login_form.html": ("SIGN IN TO P4 NET", "CREDENTIALS",
                        "RESULT: NOT SIGNED IN YET", "READY"),
    "status_dashboard.html": ("NETWORK STATUS BOARD", "SIGNAL", "NODE",
                              "2 nodes", "READY"),
    "blog_thread.html": ("THREAD: ONE RENDERER", "POSTS 1-3", "3 posts",
                         "READY"),
    "responsive_gallery.html": ("RESPONSIVE IMAGE GALLERY", "SRCSET",
                                "STATUS Offline", "READY"),
    "picture_card.html": ("PICTURE CARD / ONE IMAGE SINK", "PICTURE",
                          "STATUS Offline", "READY"),
    "canvas_vga.html": ("INDEXED CANVAS / 256 COLOURS", "CANVAS",
                        "STATUS Offline", "READY"),
}
LINKED_TEXT = {
    "article.html": "Form",
    "form.html": "Cancel",
    "docs_article.html": "API reference",
    "news_list.html": "Read story 01",
    "search_results.html": "Open result 1",
    "product_detail.html": "Order now",
    "login_form.html": "Reset password",
    "status_dashboard.html": "Full view",
    "blog_thread.html": "Reply",
    "responsive_gallery.html": "Detail",
    "picture_card.html": "Docs",
    "canvas_vga.html": "Card",
}
# The image outcome each common-webpage proof must report. A missing outcome
# (or a silently dropped image line) is a hard failure, not a quiet diff.
REQUIRED_IMAGE_STATES = {
    "docs_article.html": frozenset(("missing",)),
    "news_list.html": frozenset(("missing",)),
    "search_results.html": frozenset(("missing",)),
    "product_detail.html": frozenset(("resized",)),
    "login_form.html": frozenset(),
    "status_dashboard.html": frozenset(("resized",)),
    "blog_thread.html": frozenset(("missing",)),
    "responsive_gallery.html": frozenset(("resized", "missing")),
    "picture_card.html": frozenset(("ok", "resized")),
    "canvas_vga.html": frozenset(("ok", "resized")),
}


def showcase_fails(result, fixture: str) -> List[str]:
    fails: List[str] = []
    for needle in EXPECTED_HEADINGS.get(fixture, ()):
        if not row_has(result, needle):
            fails.append("%r was not emitted on the rendered page" % needle)
    fails.extend(hwg.check_dos_presentation(result))
    fails.extend(hwg.check_image_reports(result))
    needle = LINKED_TEXT.get(fixture)
    if needle is not None and not coloured_spans(result, needle, FG_LINK):
        fails.append("anchor %r has no fg=%d bright-cyan run" % (needle, FG_LINK))
    states = set(image_states(result))
    if fixture == "portal.html" and not {"ok", "resized"} <= states:
        fails.append("portal must report ok + resized image outcomes, got %s"
                     % sorted(states))
    if fixture == "dashboard.html" and "canvas" not in {
            hwg.IMAGE_RE.match(line).group(1) for line in result.images
            if hwg.IMAGE_RE.match(line)}:
        fails.append("dashboard canvas outcome line was silently dropped")
    if fixture in REQUIRED_IMAGE_STATES:
        for state in sorted(REQUIRED_IMAGE_STATES[fixture]):
            if state not in states:
                fails.append("required image outcome %r was silently dropped"
                             % state)
        if fixture in ("status_dashboard.html", "canvas_vga.html") and \
                "canvas" not in {
                    hwg.IMAGE_RE.match(line).group(1) for line in result.images
                    if hwg.IMAGE_RE.match(line)}:
            fails.append("%s canvas outcome line was silently dropped" % fixture)
        for line in result.images:
            match = hwg.IMAGE_RE.match(line)
            if match is not None and match.group(3) == "missing":
                if match.group(8).strip() in ("", "-"):
                    fails.append("missing image has no visible alt text: %s"
                                 % line)
    return fails


# ---------------------------------------------------------------------------
# STATIC wiring checks. They prove the chain exists in the shipped source;
# they do NOT prove a tap on glass worked. No LVGL is fabricated here.
# ---------------------------------------------------------------------------
def _line_hits(text: str, pattern: str) -> List[int]:
    return [i + 1 for i, line in enumerate(text.splitlines())
            if re.search(pattern, line)]


def static_wiring_checks(sources: Optional[Dict[str, str]] = None
                         ) -> List[Tuple[str, bool, str]]:
    if sources is None:
        sources = {key: path.read_text(encoding="utf-8")
                   for key, path in WIRING_PATHS.items()}
    checks: List[Tuple[str, bool, str]] = []

    def require(label: str, key: str, pattern: str) -> None:
        hits = _line_hits(sources[key], pattern)
        evidence = ", ".join("%s:%d" % (WIRING_PATHS[key].name, n)
                             for n in hits[:2]) or "NOT FOUND"
        checks.append((label, bool(hits), evidence))

    require("STATIC dom_render emits put_link regions", "dom",
            r"c->ops->put_link\(")
    require("STATIC dom_render link-command seam exists", "dom",
            r"->link_command\(")
    require("STATIC browser installs put_link sink", "engine",
            r"ops\.put_link\s*=\s*browser_put_link")
    require("STATIC browser_put_link reaches tui_link_register", "engine",
            r"tui_link_register\(")
    require("STATIC browser_init installs link callback", "engine",
            r"tui_set_link_callback\(browser_link_run\)")
    require("STATIC tui hit-tests with scroll offset", "tui",
            r"tui_link_hit_test\(col,\s*s_scroll_offset\s*\+\s*row")
    require("STATIC link command lookup exists", "engine",
            r"tui_link_command_at\(")
    require("STATIC shell calls browser_init", "shell", r"browser_init\(\);")

    for name, constant in (("PageUp", "MODAL_KEY_PAGE_UP"),
                           ("PageDown", "MODAL_KEY_PAGE_DOWN")):
        lines = sources["commands"].splitlines()
        idx = next((i for i, line in enumerate(lines)
                    if "key_code == " + constant in line), None)
        window = "\n".join(lines[idx:idx + 5]) if idx is not None else ""
        sign = "-" if name == "PageUp" else ""
        ok = ("tui_viewport_scroll_by(%stui_get_rows())" % sign
              in window and "browser_engine_repaint()" in window)
        evidence = ("browser_commands.c:%d" % (idx + 1)) if idx is not None \
            else "NOT FOUND"
        checks.append(("STATIC %s uses %s + visible-row scroll + repaint"
                       % (name, constant), ok, evidence))

    for constant in ("MODAL_KEY_PAGE_UP", "MODAL_KEY_PAGE_DOWN"):
        require("STATIC %s constant defined" % constant, "modal",
                r"#define\s+" + constant + r"\b")

    # Responsive/VGA/live wiring. STATIC only: this proves the one code path is
    # present in the shipped source; it claims no board or live-network result.
    require("STATIC browser uses the one dom_image selector", "engine",
            r"dom_image_best_src\(")
    require("STATIC browser registers responsive source aliases", "browsercache",
            r"browser_image_alias_set\(")
    require("STATIC browser raises image cap only after PSRAM probe", "browsercache",
            r"browser_image_fetch_cap\(")
    require("STATIC browser requests the probed image ceiling", "engine",
            r"browser_image_fetch_cap\(\s*P4_CONFIG_IMAGE_MAX_BYTES\s*\)")
    require("STATIC browser vga verb exists", "commands",
            r"shell_text_equals_ignore_case\(argv\[1\], \"vga\"\)")
    require("STATIC images and canvases share one gfx_vga blit", "engine",
            r"browser_vga_blit_surface\(")
    require("STATIC canvas snapshots use the same blit path", "engine",
            r"browser_vga_blit_pixels\(")
    require("STATIC VGA quantiser is gfx_vga_blit_rgb565", "engine",
            r"gfx_vga_blit_rgb565\(")
    require("STATIC browser live opt-in exists", "engine",
            r"browser_live_load\(")
    require("STATIC live opt-in names the P4_WIFI_LIVE board gate", "engine",
            r"P4_WIFI_LIVE")

    # XML / XHTML: one Expat tokenizer, strict (no repair), honest error page.
    require("STATIC XML parser uses Expat", "domxml", r"XML_ParserCreate\(")
    require("STATIC XML parser rejects malformed input", "domxml",
            r"xml not well-formed")
    require("STATIC XML namespaces are resolved", "domxml",
            r"dom_ns_intern\(")
    require("STATIC engine selects the XML parser", "engine",
            r"dom_parse_xml\(")
    require("STATIC engine emits the xml_not_well_formed reason", "engine",
            r"BROWSER_REASON_XML_NOT_WELL_FORMED")
    require("STATIC host renderer reports the DOM byte budget", "render",
            r"webapp\.budget used=")
    return checks



# ---------------------------------------------------------------------------
# Host-side transport-failure emission fixtures. These are NOT HTML fixtures:
# they are captured/forged emission vectors for the host gate only. Each one
# records an honest rejection verdict AND a degraded render. The gate's job is
# to prove such an emission can never be published as a green proof page.
# ---------------------------------------------------------------------------
TRANSPORT_CASES: Dict[str, Tuple[str, str]] = {
    "oversize_body": ("body_too_large", "tiny"),
    "404_with_body": ("status_404_with_body", "tiny"),
    "gzip_bytes": ("gzip_payload", "tiny"),
    "non_html_mime": ("mime_not_html", "tiny"),
    "unsupported_charset": ("charset_unsupported", "tiny"),
    "too_many_redirects": ("redirect_limit", "tiny"),
    "blank_render": ("blank_render", "blank"),
    "table_overflow": ("table_overflow", "overflow"),
}


def _transport_emission(case: str) -> str:
    """Build the degraded-render emission for one host-side transport case."""
    reason, kind = TRANSPORT_CASES[case]
    if kind == "blank":
        rows = ["%03d|" % i for i in range(1, 26)]
        runs = ["%03d@1-80:16" % i for i in range(1, 26)]
    elif kind == "overflow":
        rows = ["%03d|" % i for i in range(1, 26)]
        rows[4] = "005|TABLE " + "X" * 84
        runs = ["%03d@1-80:16" % i for i in range(1, 26)]
    else:
        rows = ["001|FETCH FAILED", "002|"]
        runs = ["001@1-13:12", "002@1-80:16"]
    body = ["webapp.transport verdict=reject reason=%s source=host" % reason]
    body.append(hwg.BEGIN + " fixture=%s cols=80 rows=25" % case)
    body.append(hwg.DUMP_HEAD + " 80 from=1 to=25")
    for index, row in enumerate(rows):
        body.append(row)
        body.append(runs[index])
    body.append(hwg.DUMP_END)
    body.append("webapp.meta semantic=0 controls=0 grids=0 canvases=0")
    body.append(hwg.END + " fixture=%s rows=%d runs=%d" % (case, len(rows), len(runs)))
    return "\n".join(body) + "\n"


def transport_fails(raw: str, case: str) -> List[str]:
    """A transport-failure emission must be rejected, never published green."""
    fails: List[str] = []
    reason = TRANSPORT_CASES[case][0]
    verdicts = [line for line in raw.splitlines()
                if line.startswith("webapp.transport ")]
    if len(verdicts) != 1:
        fails.append("%s: expected exactly one transport verdict, got %d"
                     % (case, len(verdicts)))
        return fails
    fields = hwg._kv(verdicts[0])
    if fields.get("verdict") != "reject" or fields.get("reason") != reason:
        fails.append("%s: wrong transport verdict %r" % (case, verdicts[0]))
    try:
        result = parse(raw, case)
    except hwg.GateError as exc:
        fails.append("%s: unreadable render: %s" % (case, exc))
        return fails
    degraded = shape_fails(result)
    if not degraded:
        fails.append("%s: transport failure rendered a publishable page" % case)
    return fails


# ---------------------------------------------------------------------------
# OPTIONAL frozen cross-track contracts (W1 browser.open / W3 webapp.js).
# These C tracks are not part of this worktree. A missing ELF or a missing
# captured emission is an explicit SKIP with a reason - NEVER a fake PASS.
# ---------------------------------------------------------------------------
CROSS_TRACK_CONTRACTS: Dict[str, Tuple[str, str, Tuple[str, ...]]] = {
    "browser.open (W1)": (
        "test/host/build-wsl/host_browser_open.elf",
        "browser.open.",
        ("request=", "effective=", "verdict="),
    ),
    "webapp.js (W3)": (
        "test/host/build-wsl/host_webapp_js.elf",
        "webapp.js.",
        ("engine=", "op=", "status="),
    ),
}


def cross_track_contracts() -> List[Tuple[str, str, str]]:
    """Return (track, PASS/FAIL/SKIP, evidence) for the two frozen contracts."""
    rows: List[Tuple[str, str, str]] = []
    for name, (elf_rel, prefix, required) in CROSS_TRACK_CONTRACTS.items():
        elf = ROOT / elf_rel
        captured = elf.with_suffix(".emission.txt")
        if not elf.is_file():
            rows.append((name, "SKIP",
                         "host ELF %s is absent in this worktree (C track not landed)"
                         % elf_rel))
            continue
        if not captured.is_file():
            rows.append((name, "SKIP",
                         "captured emission %s is absent (no frozen verdict line)"
                         % captured.relative_to(ROOT)))
            continue
        text = captured.read_text(encoding="utf-8", errors="replace")
        lines = [line for line in text.splitlines() if line.startswith(prefix)]
        if not lines:
            rows.append((name, "FAIL",
                         "ELF present but no %r verdict line in %s"
                         % (prefix, captured.name)))
            continue
        missing = [key for key in required if not any(key in line for line in lines)]
        if missing:
            rows.append((name, "FAIL",
                         "frozen verdict line lacks %s" % ", ".join(missing)))
            continue
        rows.append((name, "PASS",
                     "%d verdict line(s) from %s" % (len(lines), captured.name)))
    return rows


# ---------------------------------------------------------------------------
# Gate driver.
# ---------------------------------------------------------------------------
def evaluate(raw: str, fixture: str) -> int:
    """One fixture: exact baseline + real emitted content contract."""
    result = parse(raw, fixture)
    hwg.compare_lines(result.lines, BASELINES[fixture], fixture)
    fails = [] if fixture in XML_MALFORMED else shape_fails(result)
    if fixture in XML_FIXTURES:
        fails += xml_fails(result, fixture)
    elif fixture == "wiki_esp32.html":
        fails += wiki_fails(result)
    else:
        fails += showcase_fails(result, fixture)
    if fixture in COMMON_WEB_FIXTURES:
        fails.extend(hwg.check_emission_order(raw, fixture))
        fails.extend(hwg.check_render_contract(raw, result))
    if fails:
        raise GateError("%s: %s" % (fixture, "; ".join(fails)))
    extra = 1 + len(REQUIRED_IMAGE_STATES.get(fixture, ()))
    if fixture in COMMON_WEB_FIXTURES:
        extra += 2  # forward-order + palette/inventory contract checks
    if fixture in XML_FIXTURES:
        extra += 1  # the webapp.xml verdict line
    return len(result.rows) + len(result.runs) + len(result.images) + extra


def renderer_output(renderer: Path, fixture: str) -> str:
    """Run the real ELF; retry only a transient Windows/WSL ELF file lock."""
    for attempt in range(3):
        try:
            return hwg.run_renderer(renderer, FIXTURE_DIR / fixture, FIXTURE_DIR)
        except hwg.GateError as exc:
            if "WinError 32" in str(exc) and attempt < 2:
                time.sleep(0.25)
                continue
            raise
    raise GateError("cannot run renderer for %s" % fixture)


def budget_check(used: int, limit: int) -> List[str]:
    """Pure budget contract: the accounted bytes must respect the configured
    limit, and a generated wide page must actually reach it (otherwise the
    assertion proves nothing)."""
    fails: List[str] = []
    if limit <= 0:
        fails.append("non-positive DOM byte limit %d" % limit)
    if used < 0:
        fails.append("negative DOM byte usage %d" % used)
    if used > limit:
        fails.append("DOM byte budget bypassed: used=%d limit=%d" % (used, limit))
    if limit > 0 and used < limit // 2:
        fails.append("wide page did not reach the budget: used=%d limit=%d"
                     % (used, limit))
    return fails


def budget_assertions(renderer: Path) -> List[Tuple[str, bool, str]]:
    """Generated wide page: prove the configured DOM byte budget is enforced.

    The page has 5000 blocks, far more than the arena+fallback budget can
    hold, so a parser that bypasses the limit (the old per-node calloc fallback)
    would report an unbounded `used`. The real renderer reports the accounted
    bytes through `dom_budget_used()`.
    """
    rows: List[Tuple[str, bool, str]] = []
    with tempfile.TemporaryDirectory(prefix="p4-browser-budget-") as tmp:
        fixture = Path(tmp) / "wide_budget.html"
        with fixture.open("w", encoding="utf-8") as fh:
            fh.write("<html><body><h1>Wide</h1>\n")
            for i in range(5000):
                fh.write("<p>%d</p>\n" % i)
            fh.write("</body></html>\n")
        raw = hwg.run_renderer(renderer, fixture, Path(tmp))
    match = re.search(r"^webapp\.budget used=(\d+) limit=(\d+)$", raw, re.M)
    if match is None:
        rows.append(("wide page reports the DOM byte budget", False,
                     "no webapp.budget line"))
        return rows
    used, limit = int(match.group(1)), int(match.group(2))
    fails = budget_check(used, limit)
    rows.append(("wide page reports the DOM byte budget", True,
                 "used=%d limit=%d" % (used, limit)))
    rows.append(("DOM byte budget is not bypassed", not fails,
                 "used=%d limit=%d%s" % (used, limit,
                                         "" if not fails else " (%s)" % fails[0])))
    rows.append(("wide page actually reaches the budget",
                 not any("did not reach" in item for item in fails),
                 "used=%d limit=%d" % (used, limit)))
    return rows


def run_gate(renderer: Path) -> int:
    if not renderer.is_file():
        raise GateError("renderer %s is missing (build the host lane first)"
                        % renderer)
    assertions = 0
    for fixture in FIXTURES:
        raw = renderer_output(renderer, fixture)
        assertions += evaluate(raw, fixture)
        result = parse(raw, fixture)
        print("  %-16s %2d rows, %2d runs, %d images - REAL RENDER OK"
              % (fixture, len(result.rows), len(result.runs), len(result.images)))
    wiring = static_wiring_checks()
    for label, ok, evidence in wiring:
        print("  [%s] %s (%s)" % ("PASS" if ok else "FAIL", label, evidence))
        if not ok:
            raise GateError("broken wiring: %s (%s)" % (label, evidence))
    assertions += len(wiring)
    budget = budget_assertions(renderer)
    for label, ok, evidence in budget:
        print("  [%s] %s (%s)" % ("PASS" if ok else "FAIL", label, evidence))
        if not ok:
            raise GateError("budget: %s (%s)" % (label, evidence))
    assertions += len(budget)
    print("browser gate: %d fixture(s), %d assertion(s), %d static wiring "
          "check(s) -> OK" % (len(FIXTURES), assertions, len(wiring)))
    for track, status, evidence in cross_track_contracts():
        print("  [%s] OPTIONAL cross-track %s (%s)" % (status, track, evidence))
        if status == "FAIL":
            raise GateError("cross-track contract failed: %s (%s)"
                            % (track, evidence))
    print("NOTE: static wiring is NOT runtime device proof; live HTTPS, full "
          "page, real LVGL input and glass taps remain DEVICE-ONLY. "
          "A cross-track SKIP is not a PASS.")
    return 0


def _expect_red(label: str, fn, checks: List[Tuple[str, bool]],
                needle: Optional[str] = None) -> None:
    try:
        fails = fn()
    except hwg.GateError as exc:
        ok = needle is None or needle in str(exc)
        checks.append((label, ok))
        return
    if isinstance(fails, list):
        ok = any(needle in str(item) for item in fails) if needle else bool(fails)
        checks.append((label, ok))
    else:
        checks.append((label, False))


def self_test() -> int:
    """Red canaries: every tamper must be rejected by the same assertions."""
    wiki = BASELINES["wiki_esp32.html"]
    checks: List[Tuple[str, bool]] = []

    clean = parse(baseline_raw("wiki_esp32.html"), "wiki_esp32.html")
    checks.append(("clean real emission accepted",
                   not (shape_fails(clean) + wiki_fails(clean))))

    wrong = [line.replace("wiki_esp32.html", "portal.html") for line in wiki]
    _expect_red("wrong page rejected",
                lambda: parse("\n".join(wrong) + "\n", "wiki_esp32.html")
                and [], checks, "fixture mismatch")

    blanked = [re.sub(r"^(02[1-5])\|.*$", r"\1|", line) for line in wiki]
    _expect_red("missing infobox rejected",
                lambda: shape_fails(parse("\n".join(blanked) + "\n",
                                          "wiki_esp32.html"))
                + wiki_fails(parse("\n".join(blanked) + "\n",
                                   "wiki_esp32.html")),
                checks, "infobox")

    def flatten_runs(line: str, row: int) -> str:
        return re.sub(r"^%03d@.*$" % row, "%03d@1-80:0" % row, line)

    uncoloured = [flatten_runs(flatten_runs(line, 2), 16) for line in wiki]
    _expect_red("link not coloured rejected",
                lambda: wiki_fails(parse("\n".join(uncoloured) + "\n",
                                         "wiki_esp32.html")),
                checks, "bright-cyan")

    dropped = [line for line in wiki if not line.startswith(
        "webapp.image kind=img src=esp32-die-missing.bmp")]
    _expect_red("missing image silently dropped rejected",
                lambda: wiki_fails(parse("\n".join(dropped) + "\n",
                                         "wiki_esp32.html")),
                checks, "silently dropped")

    tofu = [line.replace("240 MHz", "240 \u25a1 MHz") for line in wiki]
    _expect_red("tofu glyph rejected",
                lambda: shape_fails(parse("\n".join(tofu) + "\n",
                                          "wiki_esp32.html")),
                checks, "tofu")

    tiny = "\n".join([
        hwg.BEGIN + " fixture=wiki_esp32.html cols=80 rows=2",
        hwg.DUMP_HEAD + " 80 from=1 to=2",
        "001|ESP32", "001@1-5:0", "002|ok", "002@1-2:0", hwg.DUMP_END,
        "webapp.meta semantic=0 controls=0 grids=0 canvases=0",
        hwg.END + " fixture=wiki_esp32.html rows=2 runs=2",
    ]) + "\n"
    _expect_red("blank/tiny render rejected",
                lambda: shape_fails(parse(tiny, "wiki_esp32.html")),
                checks, "blank/tiny")

    sources = {key: path.read_text(encoding="utf-8")
               for key, path in WIRING_PATHS.items()}
    broken = dict(sources)
    broken["commands"] = sources["commands"].replace(
        "tui_viewport_scroll_by(tui_get_rows());", "")
    _expect_red("broken PageDown wiring rejected",
                lambda: [item for item in static_wiring_checks(broken)
                         if not item[1]],
                checks, "PageDown")

    broken2 = dict(sources)
    broken2["engine"] = sources["engine"].replace(
        "tui_link_register(x, y, w, h, url);", "")
    _expect_red("broken link-register wiring rejected",
                lambda: [item for item in static_wiring_checks(broken2)
                         if not item[1]],
                checks, "tui_link_register")

    broken3 = dict(sources)
    broken3["domxml"] = sources["domxml"].replace("XML_ParserCreate(NULL)", "")
    _expect_red("broken XML tokenizer wiring rejected",
                lambda: [item for item in static_wiring_checks(broken3)
                         if not item[1]],
                checks, "Expat")

    broken4 = dict(sources)
    broken4["render"] = sources["render"].replace("webapp.budget used=", "")
    _expect_red("broken DOM budget report rejected",
                lambda: [item for item in static_wiring_checks(broken4)
                         if not item[1]],
                checks, "budget")

    malformed_raw = baseline_raw("xml_malformed.xhtml")
    _expect_red("malformed XML accepted-as-ok rejected",
                lambda: xml_fails(parse(
                    malformed_raw.replace("webapp.xml ok=0",
                                          "webapp.xml ok=1"),
                    "xml_malformed.xhtml"), "xml_malformed.xhtml"),
                checks, "not well-formed")
    _expect_red("missing XML verdict rejected",
                lambda: xml_fails(parse(
                    malformed_raw.replace(
                        "webapp.xml ok=0 reason=xml not well-formed: mismatched tag line=5 col=16",
                        "webapp.other x=1"),
                    "xml_malformed.xhtml"), "xml_malformed.xhtml"),
                checks, "webapp.xml")

    _expect_red("DOM budget bypass rejected",
                lambda: budget_check(8000000, 4000000), checks, "bypassed")
    _expect_red("wide page not reaching budget rejected",
                lambda: budget_check(10, 4000000), checks, "did not reach")


    # Seven project-authored common-webpage fixtures: exact baselines in BOTH
    # stores, plus six red canaries each. Every mutation is driven through the
    # same assertion functions that --check uses on the real renderer output.
    def check_distinct_emissions(emissions: Dict[str, List[str]]) -> List[str]:
        fails: List[str] = []
        names = sorted(emissions)
        for index, name in enumerate(names):
            for other in names[index + 1:]:
                if list(emissions[name]) == list(emissions[other]):
                    fails.append("%s and %s are the same screen "
                                 "(duplicate signature)" % (name, other))
        return fails

    committed = {
        fixture: [line.rstrip() for line in
                  (FIXTURE_DIR / "baseline" / (fixture[:-5] + ".txt"))
                  .read_text(encoding="utf-8").splitlines()[1:]
                  if line.strip()]
        for fixture in COMMON_WEB_FIXTURES
    }
    for fixture in COMMON_WEB_FIXTURES:
        good_lines = BASELINES[fixture]
        checks.append(("%s baseline stores agree" % fixture,
                       list(good_lines) == committed[fixture]))

        def rejects(mutated: List[str], needle: str, fixture: str = fixture) -> bool:
            raw = "\n".join(mutated) + "\n"

            def run():
                try:
                    result = parse(raw, fixture)
                except hwg.GateError as exc:
                    return [str(exc)]
                return (shape_fails(result) + showcase_fails(result, fixture) +
                        hwg.check_emission_order(raw, fixture) +
                        hwg.check_render_contract(raw, result))
            found: List[bool] = []
            _expect_red(fixture, run, found, needle)
            return found[0][1] if found else False

        def mutate_flatten(lines: List[str], needle: str) -> List[str]:
            out = list(lines)
            for i, line in enumerate(out):
                if re.match(r"^\d{3}\|", line) and needle in line:
                    out[i + 1] = "%s@1-80:16" % line[:3]
                    break
            return out

        def mutate_tofu(lines: List[str]) -> List[str]:
            out = list(lines)
            for i, line in enumerate(out):
                if line.startswith("004|"):
                    out[i] = line.replace("│", "\u25a1", 1)
                    break
            return out

        def mutate_reverse(lines: List[str]) -> List[str]:
            out = list(lines)
            for i, line in enumerate(out):
                for lo, hi in (("001", "003"), ("003", "001")):
                    if line.startswith(lo + "|"):
                        out[i] = hi + "|" + line[4:]
                        break
                    if line.startswith(lo + "@"):
                        out[i] = hi + "@" + line[4:]
                        break
            return out

        heading = EXPECTED_HEADINGS[fixture][0]
        no_heading = [line.replace(heading, "XXXXXXXX") for line in good_lines]
        link = LINKED_TEXT[fixture]
        uncoloured = mutate_flatten(good_lines, link)
        reversed_order = mutate_reverse(good_lines)
        tofu = mutate_tofu(good_lines)
        checks.append(("%s dropped heading rejected" % fixture,
                       rejects(no_heading, "not emitted")))
        checks.append(("%s uncoloured anchor rejected" % fixture,
                       rejects(uncoloured, "bright-cyan")))
        checks.append(("%s reversed document order rejected" % fixture,
                       rejects(reversed_order, "ascending")))
        checks.append(("%s tofu glyph rejected" % fixture,
                       rejects(tofu, "tofu")))
        checks.append(("%s duplicate signature rejected" % fixture,
                       any("same screen" in item for item in
                           check_distinct_emissions(
                               {fixture: list(good_lines),
                                "clone.html": list(good_lines)}))))

        if any(line.startswith(hwg.IMAGE) for line in good_lines):
            no_image = [line for line in good_lines
                        if not line.startswith(hwg.IMAGE)]
            checks.append(("%s dropped image line rejected" % fixture,
                           rejects(no_image, "silently dropped")))
        else:
            no_handler = [line for line in good_lines
                          if not line.startswith("webapp.events ")]
            checks.append(("%s dropped handler report rejected" % fixture,
                           rejects(no_handler, "handler report")))

    clean_page = list(BASELINES["docs_article.html"])
    checks.append(("distinct common-webpage emissions accepted",
                   not check_distinct_emissions({
                       f: list(BASELINES[f]) for f in COMMON_WEB_FIXTURES})))
    checks.append(("duplicate signature rejected",
                   any("same screen" in item for item in check_distinct_emissions(
                       {"docs_article.html": clean_page,
                        "news_list.html": clean_page}))))

    # Transport failures: each emission must be rejected, and removing the
    # honest verdict or replacing the degraded render with a clean page must
    # go red. These never become publishable green fixtures.
    for case in TRANSPORT_CASES:
        raw = _transport_emission(case)
        checks.append(("%s: honest rejection recorded (no false green)" % case,
                       not transport_fails(raw, case)))
        no_verdict = "\n".join(line for line in raw.splitlines()
                               if not line.startswith("webapp.transport ")) + "\n"
        _expect_red("%s: dropped transport verdict rejected" % case,
                    lambda raw=no_verdict, case=case: transport_fails(raw, case),
                    checks, "verdict")
        clean_lines = []
        for line in BASELINES["docs_article.html"]:
            line = line.replace("docs_article.html", case)
            if re.match(r"^\d{3}\|", line) and len(line) > 84:
                line = line[:84]  # keep the synthetic row inside 80 columns
            clean_lines.append(line)
        clean_with_verdict = (
            "webapp.transport verdict=reject reason=%s source=host\n"
            % TRANSPORT_CASES[case][0] + "\n".join(clean_lines) + "\n")
        _expect_red("%s: false green render rejected" % case,
                    lambda raw=clean_with_verdict, case=case: transport_fails(
                        raw, case),
                    checks, "publishable")

    for name, ok in checks:
        print("  [%s] %s" % ("PASS" if ok else "FAIL", name))
    ok = bool(checks) and all(item[1] for item in checks)
    print("browser gate self-test: %s (%d canaries)" % ("PASS" if ok else "FAIL",
                                                        len(checks)))
    return 0 if ok else 1


def print_baselines() -> int:
    for fixture in FIXTURES:
        print("%s:" % fixture)
        for line in BASELINES[fixture]:
            print("  " + line)
    return 0


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true",
                      help="execute the real renderer and check all fixtures")
    mode.add_argument("--self-test", action="store_true",
                      help="prove the gate can go red with canaries")
    mode.add_argument("--print-baselines", action="store_true",
                      help="show the embedded real-render baselines")
    parser.add_argument("--renderer", type=Path, default=hwg.default_renderer(),
                        help="host_webapp_render.elf (default: discovered)")
    args = parser.parse_args(argv)
    try:
        if args.self_test:
            rc = self_test()
            found, total = HWC.self_test(ROOT)
            return 0 if rc == 0 and found == total else 1
        if args.print_baselines:
            return print_baselines()
        found, total = HWC.check(ROOT, "browser")
        if found != total:
            raise GateError("browser source-contract: %d/%d capability contract(s)"
                            % (found, total))
        return run_gate(args.renderer.resolve())
    except GateError as exc:
        print("browser gate: FAIL - %s" % exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
