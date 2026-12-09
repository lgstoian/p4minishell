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
| Gated app set + markers | `python tools/host_apps_gate.py --check` (21 apps, 680 host assertions, 47 honest SKIPs, 35 canaries) |
| Coverage wiring | `python tools/host_app_coverage_gate.py --check` / `--self-test` (29 launch apps + APPLIB, 12 canaries) |
| Screenshot proofs | `python tools/make_app_screenshots.py --check` / `--self-test` (14 rendered proofs) |
| App transcript parity | `python tools/appdiff.py --list` (20 launch apps; rebaseline on a board) |

## Proof origin at a glance

| Capture | Origin |
|---------|--------|
| `docs/assets/apps-proof/<APP>.png` | **Host-generated proof** rendered from the real 80x25 cell grid by `tools/make_app_screenshots.py` (14 headless DOS dashboards); not a device capture |
| `docs/assets/apps/<APP>.png` | Older capture from an earlier campaign (the legacy set; `gfxtool.png` is a host-generated proof, `snake.png` an older device capture); hardware recapture is pending |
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

`GFXTOOL`/`SNAKE` also have older captures under `docs/assets/apps/`
(`gfxtool.png` is a host-generated proof; `snake.png` is an older device
capture).

## Coverage guarantee

`python tools/host_app_coverage_gate.py --check` fails closed when any of the
29 launch apps (or the shared `APPLIB` library) is missing from the `p4test`
suite drivers, the dogfood discovery, the screenshot set (or its `NON_HEADLESS`
reason) or this page, or when any relative link on this page does not resolve.
Dogfood discovers apps dynamically through `launch /list`, so it exercises
exactly what the card ships.
