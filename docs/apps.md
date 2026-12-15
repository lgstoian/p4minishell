# Reference app gallery

The reference apps are batch-first `.bat` programs on the SD card. They were
consolidated from **40 to 29 launch apps** so the suite covers the same
capabilities with one app per job instead of several near-duplicates: 20 gated
reference apps plus the shared `APPLIB` library (no `.APPINFO` of its own), and
the 9 COMPANION sub-apps / PIM modules. Every launch app is exercised by the
harness, the dogfood run, the screenshot set (or an honest `NON_HEADLESS`
reason) and this page; the coverage is enforced by
`python tools/host_app_coverage_gate.py --check` (a shipped app missing from
any surface is a red gate).

| Surface | Command |
|---------|---------|
| Gated app set + markers | `python tools/host_apps_gate.py --check` (21 apps, 659 host assertions, 47 honest SKIPs, 35 canaries) |
| Coverage wiring | `python tools/host_app_coverage_gate.py --check` / `--self-test` (29 launch apps + APPLIB, 12 canaries) |
| Screenshot proofs | `python tools/make_app_screenshots.py --check` / `--self-test` (14 rendered proofs) |
| App transcript parity | `python tools/appdiff.py --list` (20 launch apps; rebaseline on a board) |

## Proof origin at a glance

| Capture | Origin |
|---------|--------|
| `docs/assets/apps-proof/<APP>.png` | **Host-generated proof** rendered from the real 80x25 cell grid by `tools/make_app_screenshots.py` (14 headless DOS dashboards); not a device capture |
| `docs/assets/apps/<APP>.png` | **Live device captures (v1.7.5, 1280x720 landscape on COM6)** from the `p4diag`/`s25` gallery sweep (24 visual launch apps incl. the 8 COMPANION/PIM modules). `gfxtool.png` is the proof-owned host-generated graphic proof; `web.png` is the latest live Wikipedia capture from `tools/publish_proof.py` |
| `docs/assets/web/*.png` | **Host-generated DOS-presentation proofs** of functional HTML/CSS/JS pages through the real engine (`tools/make_web_screenshots.py`); not device captures |
| `docs/assets/web/wiki_esp32.png` | **Host-generated first-screen proof** of the saved ESP32 Wikipedia fixture through the real DOM/CSS/sampler |
| `docs/assets/proof/*.png` | Live device captures staged by `s21_wikipedia` |

All **host-generated** proof PNGs carry a `HOST PROOF - NOT A DEVICE CAPTURE`
footer and are checked by `python tools/visual_proof_gate.py --check` /
`--self-test`. Live device captures under `docs/assets/proof/` are not host
proofs and are not part of that gate. A host pass is a board-free pre-gate,
never hardware sign-off (`harness.md` §2.1/§2.2).

## Consolidated suite

The 40-app set was consolidated; deprecated names and where their capability
went. The COMPANION and PIM entries are still launch apps (each carries its own
`.APPINFO`), so they are listed again in the module table below.

| Deprecated | Capability now lives in |
|------------|-------------------------|
| `WEB` (website shim) | `BROWSER` (the one web front door) |
| `WEBAPP` | `SHOWCASE` webapp panel |
| `BOUNCE`, `PLOT`, `RICH` | `GFXTOOL` workbench demos |
| `CONTROL` | `SHOWCASE` control-flow leg |
| `HYBRID` | `SHOWCASE` hybrid leg |
| `PALMTOP` | `SHOWCASE` palmtop leg |
| `SYS`, `FILES`, `NET`, `FUN`, `SET`, `LIB` | `COMPANION` modules (`gosub %APPROOT%/<NAME>.BAT::main`) |
| `CONTACTS`, `TASKS`, `TODAY`, `AGENDA` | `PIM` hub modules |
| `MOODSVC`, `SVC`, `MEMLOG` | service payloads (deployed, no APPINFO → not launch apps) |

## Live device captures (v1.7.5)

These 24 images are real device captures from the **landscape 1280x720**
Tab5/COM6 gallery run (with the portrait JC1060 orientation still tested by
the app-layout suites) and were published through
`tools/publish_gallery.py` after passing `tools/gallery_audit.py`. They
cover the 16 visual reference apps plus the 8 visual COMPANION/PIM launch
modules; the one-shot transcript emitters (`PKGTEST`, `UITEST`, `WRITER`,
`AGENDA`) have no full-screen page and are verified by markers instead.
`GFXTOOL` keeps its proof-owned host graphic proof in `assets/apps/gfxtool.png`
and its demos are captured under "GFXTOOL demo captures" below.

### Text Adventure - `ADVENT`

![Text Adventure](assets/apps/advent.png)

A tiny pure-batch text adventure: rooms, inventory, score, save/load on the app drive

### Browser - `BROWSER`

![Browser](assets/apps/browser.png)

Opens a page in the browser modal app (address bar, links, history, tabs)

### Pocket Calculator - `CALC`

![Pocket Calculator](assets/apps/calc.png)

FX-870P style modal keypad over the one calc evaluator, with history

### Chat - `CHAT`

![Chat](assets/apps/chat.png)

Board-to-board chat over the local link (SoftAP + HTTP)

### P4 Companion - `COMPANION`

![P4 Companion](assets/apps/companion.png)

A pure-batch system helper: dashboard, files, network, games, settings

### Contacts - `CONTACTS`

![Contacts](assets/apps/contacts.png)

Address book on the one PIM db store

### P4 Diagnostics - `DIAG`

![P4 Diagnostics](assets/apps/diag.png)

System health, capability and frame-rate diagnostics console; mem shows internal heap + PSRAM

### Elite Trader - `ELITE`

![Elite Trader](assets/apps/elite.png)

Turn-based space trading: markets, travel, pirates, saves on the app drive

### File Tools - `FILES`

![File Tools](assets/apps/files.png)

Browse, view, search, trash, clipboard and note pad on %APPDRIVE%

### Fun / Demos - `FUN`

![Fun / Demos](assets/apps/fun.png)

Melody, RGB effects, number guessing, calc, Snake and Elite Trader

### Mood Dashboard - `MOOD`

![Mood Dashboard](assets/apps/mood.png)

Live board mood from free heap: RGB/audio bands plus mem (heap + PSRAM) and sysinfo snapshots

### Network Tools - `NET`

![Network Tools](assets/apps/net.png)

Wi-Fi status, connect, ping, DNS, fetch and the MQTT messaging view

### Zettelkasten Notes - `NOTES`

![Zettelkasten Notes](assets/apps/notes.png)

Linked notes on the db record store: categories, search, export/import (db store is SD-only)

### Pictures - `PICS`

![Pictures](assets/apps/pics.png)

BMP image viewer, TUI draw, and gfx canvas blit on the app drive (needs PHOTO.BMP)

### PIM Hub - `PIM`

![PIM Hub](assets/apps/pim.png)

Hub for Contacts, Tasks, Agenda/Today and the agenda job on the one PIM db store

### Preferences - `SET`

![Preferences](assets/apps/set.png)

Brightness, volume, rotate, theme, fonts, input and security (CONFIG.SYS)

### MicroSheet Spreadsheet - `SHEET`

![MicroSheet Spreadsheet](assets/apps/sheet.png)

Interactive csv grid with A1/R1C1 =formulas, arrow navigation, edit and save

### DOS Showcase - `SHOWCASE`

![DOS Showcase](assets/apps/showcase.png)

One 100x30 CP437 dashboard on landscape (80x25-compatible) tiling batch, TUI, modal, webapp and gfx proofs

### Snake - `SNAKE`

![Snake](assets/apps/snake.png)

TUI snake: fixed body slots, timeout steering, one flush per frame

### Live System - `SYS`

![Live System](assets/apps/sys.png)

Live dashboard: memory (heap + PSRAM), tasks, services, packages

### Task Manager - `TASKMGR`

![Task Manager](assets/apps/taskmgr.png)

Batch task manager: pool jobs, priorities, services, events; pool view reports mem incl. PSRAM

### Tasks - `TASKS`

![Tasks](assets/apps/tasks.png)

To-do list feeding the agenda TODAY view on the one PIM db store

### Commander - `TCMD`

![Commander](assets/apps/tcmd.png)

Dual-pane file commander: browse selectors plus copy/move/delete/mkdir/rename/view/edit on the app drive

### Agenda / Today - `TODAY`

![Agenda / Today](assets/apps/today.png)

One DOS panel merging alarms, calendar, tasks and notes

## GFXTOOL demo captures (live device captures)

The three migrated GFXTOOL workbench demos were captured on the device
(M5Stack Tab5, 1280x720 landscape) by `python tools/capture_demos.py COM6`
using the same verb sequences as the `apps/gfxdemo/GFXTOOL.BAT` legs.
They show the rotated-display ghosting fix (V34) and the bounce leg fix (V36).

### Bounce / Paddle

![GFXTOOL bounce demo on the gfx canvas](assets/demos/gfxtool-bounce.png)

### Plot (sin / cos + scatter)

![GFXTOOL plot demo with sin, cos and scatter points](assets/demos/gfxtool-plot.png)

### Rich gfx (gradient sky, smooth sprite, dither, Q10 alpha, image)

![GFXTOOL rich gfx demo with a gradient sky, sprites and photo image](assets/demos/gfxtool-rich.png)
## Rendered headless dashboards (host proofs)

### Adventure — `ADVENT`
![ADVENT](assets/apps-proof/ADVENT.png)
`[M-RICH-ADV]` (`-K`, `-F`, `-S`): `str /rev|/count|/pad`, `map /set` + `for /K`,
`func`/`return`/`%RESULT%`.
*DOS screen `ADVENT-MAP` — three boxed panels, one meter, amber, status line.*

### Calculator — `CALC`
![CALC](assets/apps-proof/CALC.png)
`[M-RICH-CALC]`: modal keypad calculator over the ONE `calc` evaluator.
*DOS screen `CALC-KEYPAD` — ice, two panels, status line.*

### Chat — `CHAT`
![CHAT](assets/apps-proof/CHAT.png)
`[M-RICH-CHAT]` (`-K`, `-F`, `-S`): board-to-board chat over the local link.
*DOS screen `CHAT-INBOX` — three panels, two meters, ice, status line.*

### P4 Companion — `COMPANION`
![COMPANION](assets/apps-proof/COMPANION.png)
`[M-RICH-COMPANION]` (`-K`, `-F`, `-S`): the pure-batch system hub menu
(Live System / File Tools / Network / Fun / Settings), each a module.
*DOS screen `COMPANION-HUB` — three panels, two meters, a table, amber.*

### Diagnostics — `DIAG`
![DIAG](assets/apps-proof/DIAG.png)
`[M-RICH-DIAG]` (`-K`, `-F`, `-S`): system health, capability and frame-rate
diagnostics; `mem` shows internal heap + PSRAM.
*DOS screen `DIAG-HEALTH` — four panels, a health table, a CPU sparkline, green.*

### Elite Trader — `ELITE`
![ELITE](assets/apps-proof/ELITE.png)
`[M-RICH-ELITE]` (`-K`, `-F`, `-S`): turn-based space trading with market
previews and cargo math.
*DOS screen `ELITE-MARKET` — three panels, market bars and a table, amber.*

### Mood Dashboard — `MOOD`
![MOOD](assets/apps-proof/MOOD.png)
`[M-RICH-MOOD]` (`-K`, `-F`, `-S`): live board mood from free heap, RGB/audio
bands, mem and sysinfo snapshots.
*DOS screen `MOOD-LIVE` — a sample-trend sparkline, a gauge bank, green.*

### Zettelkasten Notes — `NOTES`
![NOTES](assets/apps-proof/NOTES.png)
`[M-RICH-NOTE]` (`-K`, `-F`, `-S`): linked notes on the ONE db record store.
*DOS screen `NOTES-ZETTEL` — two boxed panels, amber, status line.*

### PIM hub — `PIM`
![PIM](assets/apps-proof/PIM.png)
`[M-RICH-PIM]`: the one personal-information hub (contacts / tasks / today /
agenda), each a module.
*DOS screen `PIM-HUB` — three panels, a table, green, status line.*

### Pictures — `PICS`
![PICS](assets/apps-proof/PICS.png)
`[M-RICH-PICS]`: BMP image viewer, TUI draw and gfx canvas blit.
*DOS screen `PICS-VIEWER` — two panels, green, status line.*

### Spreadsheet — `SHEET`
![SHEET](assets/apps-proof/SHEET.png)
`[M-RICH-SHEET]`: interactive spreadsheet on the ONE csv/calc core; `A1` refs and
bounded recalculation.
*DOS screen `SHEET-GRID` — amber, two panels, a table, status line.*

### Flagship Showcase — `SHOWCASE`
![SHOWCASE](assets/apps-proof/SHOWCASE.png)
`[M-RICH-SHOWCASE]` plus the migrated webapp / control / hybrid / palmtop legs:
one 80x25 DOS screen tiling batch, TUI, modal, webapp and gfx panels.
*DOS screen `SHOWCASE-MASTER` — six panels, three bars, a table, two sparklines, ice.*

### Task Manager — `TASKMGR`
![TASKMGR](assets/apps-proof/TASKMGR.png)
`[M-RICH-TMGR]` (`-K`, `-F`, `-S`, `-MODAL`): pool jobs, priorities, services and
events.
*DOS screen `TMGR-OVERVIEW` — four panels, a load bar, a job table, a sparkline, green.*

### Commander — `TCMD`
![TCMD](assets/apps-proof/TCMD.png)
`[M-RICH-TCMD]` (`-K`, `-F`, `-S`): dual-pane file commander with browse, copy,
move, delete, mkdir, rename, view and edit.
*DOS screen `TCMD-DUALPANE` — four panels, two `draw list` panes, ice.*

## COMPANION sub-apps and PIM modules (launch apps)

These 9 apps ship their own `.APPINFO` and appear in `launch /list`, so they are
launch apps even though `host_apps_gate.py` cannot drive them: their real page
is a modal `list`/`form` menu over a TUI dashboard, and no host-safe cell-grid
fixture is committed. `tools/suites/s14_apps.py` launches each one standalone
and asserts its own marker (the `MODULES` table); the marker column is read from
the app source.

| App | Source | Launch marker | DOS screen | Why no host proof |
|-----|--------|---------------|------------|-------------------|
| `SYS` | [`SYS.BAT`](../apps/companion/SYS.BAT) | `[M-SYS]`, `[M-SYS-BACK]` | `SYS-DASHBOARD` (green, 4 panels) | modal `list` dashboard |
| `FILES` | [`FILES.BAT`](../apps/companion/FILES.BAT) | `[M-FILES]`, `[M-FILES-BACK]` | `FILES-TOOLS` (ice, 3 panels) | modal `list` toolbox |
| `NET` | [`NET.BAT`](../apps/companion/NET.BAT) | `[M-NET]`, `[M-NET-BACK]` | `NET-TOOLS` (ice, 3 panels) | modal `list` tools page |
| `FUN` | [`FUN.BAT`](../apps/companion/FUN.BAT) | `[M-FUN]`, `[M-FUN-BACK]` | `FUN-DEMOS` (amber, 2 panels) | modal `list` demo menu |
| `SET` | [`SET.BAT`](../apps/companion/SET.BAT) | `[M-SET]`, `[M-SET-BACK]` | `SET-PREFS` (ice, 2 panels) | modal `list` settings menu |
| `AGENDA` | [`AGENDA.BAT`](../apps/companion/AGENDA.BAT) | `[M-AGENDA]`, `[M-AGENDA-DONE]` | `AGENDA-HEADLESS` (mono, 0 panels) | headless job, no draw verbs |
| `CONTACTS` | [`CONTACTS.BAT`](../apps/companion/CONTACTS.BAT) | `[M-CONTACTS]` | `CONTACTS-DB` (green, 2 panels) | modal `list`/`form` address book |
| `TASKS` | [`TASKS.BAT`](../apps/companion/TASKS.BAT) | `[M-TASKS]` | `TASKS-DB` (amber, 2 panels) | modal `list`/`form` to-do list |
| `TODAY` | [`TODAY.BAT`](../apps/companion/TODAY.BAT) | `[M-TODAY]` | `AGENDA-TODAY` (ice, 2 panels) | modal `list` over the `pim today` panel |

The `APPLIB` shared library every app gosubs into has no `.APPINFO` of its own,
so it is not one of the 29; it is covered by the gated set and by `LIB.BAT`'s
selftest.

## Non-headless apps (no host grid proof — honest reason)

These apps draw on a canvas, a modal surface or a pure transcript, so the host
lane cannot render an honest 80x25 grid for them. `tools/make_app_screenshots.py`
lists the reason in `NON_HEADLESS`; the apps gate still checks their markers and
DOS contract.

| App | Markers | DOS screen | Why no host proof |
|-----|---------|------------|-------------------|
| `BROWSER` | `[M-RICH-BROWSER]` | `BROWSER` (ice, 3 panels) | modal `browser app` surface; the fixture has no draw verbs |
| `GFXTOOL` | `[M-RICH-GFXTOOL]` (`-ATLAS`, `-TILELAYER`) + the migrated `-DEMO-BOUNCE/-PLOT/-RICH` legs | `GFXTOOL-HEADLESS` (mono, canvas) | gfx canvas workbench; no draw verbs in the fixture |
| `SNAKE` | `[M-RICH-SNAKE]` | `SNAKE-ARENA` (green, 2 panels) | interactive TUI arena; the fixture is a transcript extract |
| `WRITER` | `[M-RICH-WRITER]` (`-K`, `-S`, `-F`, `-FINAL`) | `WRITER-HEADLESS` (mono) | headless one-shot transcript emitter |
| `PKGTEST` | `[M-RICH-PKGTEST]` (`-K`, `-F`, `-S`) | `PKGTEST-HEADLESS` (mono) | headless one-shot transcript emitter |
| `UITEST` | `[M-RICH-UITEST]` | `UITEST-HEADLESS` (mono) | headless UI/touch diagnostics |
| `APPLIB` | `[M-RICH-<TAG>]` | — (no screen of its own) | shared batch routine library every app calls |
| `SYS` | `[M-RICH-SYS]` | `SYS-DASHBOARD` (green, 4 panels) | COMPANION sub-app; modal `list` dashboard, no committed headless cell-grid fixture |
| `FILES` | `[M-RICH-FILES]` | `FILES-TOOLS` (ice, 3 panels) | COMPANION sub-app; modal `list` toolbox, no committed headless cell-grid fixture |
| `NET` | `[M-RICH-NET]` | `NET-TOOLS` (ice, 3 panels) | COMPANION sub-app; modal `list` tools page, no committed headless cell-grid fixture |
| `FUN` | `[M-RICH-FUN]` | `FUN-DEMOS` (amber, 2 panels) | COMPANION sub-app; modal `list` demo menu, no committed headless cell-grid fixture |
| `SET` | `[M-RICH-SET]` | `SET-PREFS` (ice, 2 panels) | COMPANION sub-app; modal `list` settings menu, no committed headless cell-grid fixture |
| `AGENDA` | `[M-RICH-AGENDA]` | `AGENDA-HEADLESS` (mono, 0 panels) | headless agenda job; the app has no draw verbs |
| `CONTACTS` | `[M-RICH-CONTACTS]` | `CONTACTS-DB` (green, 2 panels) | PIM module; modal `list`/`form` address book, no committed headless cell-grid fixture |
| `TASKS` | `[M-RICH-TASKS]` | `TASKS-DB` (amber, 2 panels) | PIM module; modal `list`/`form` to-do list, no committed headless cell-grid fixture |
| `TODAY` | `[M-RICH-TODAY]` | `AGENDA-TODAY` (ice, 2 panels) | PIM module; modal `list` over the `pim today` panel, no committed headless cell-grid fixture |

`GFXTOOL` keeps the proof-owned host graphic proof under
`docs/assets/apps/gfxtool.png` (verified by `tools/make_gfx_proof.py --check`);
`SNAKE`, `BROWSER` and the other visual apps use the v1.7.5 landscape live
device captures above. The latest live Wikipedia capture is
`docs/assets/apps/web.png` / `docs/assets/proof/wikipedia_live.png`.

## Coverage guarantee

`python tools/host_app_coverage_gate.py --check` fails closed when any of the
29 launch apps (or the shared `APPLIB` library) is missing from the `p4test`
suite drivers, the dogfood discovery, the screenshot set (or its `NON_HEADLESS`
reason) or this page, or when any relative link on this page does not resolve.
Dogfood discovers apps dynamically through `launch /list`, so it exercises
exactly what the card ships.
