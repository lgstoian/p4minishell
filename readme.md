# P4MiniShell

<img src="icon/icon-512.png" alt="P4MiniShell icon" width="220">

**A modular shell and application framework for ESP32-P4 handhelds.**

P4MiniShell turns an ESP32-P4 board with an ESP32-C6 radio into a small,
self-contained computer: a persistent command shell, a real batch-file
language, an SD-card application ecosystem, a native C app SDK, and a
display/TUI/GFX stack you can build on.

**Version:** 1.8.0 · **Target:** ESP32-P4 + ESP32-C6 (ESP-Hosted SDIO) · **Display:** JD9165 1024x600 MIPI-DSI · **License:** MIT

| Shell | TUI apps |
|---|---|
| ![Shell prompt](docs/assets/shell-idle.png) | ![TUI boxes](docs/assets/tui-boxes.png) |
| Plot graphs | Text editor |
| ![Sine and cosine plot](docs/assets/plot-graph.png) | ![edit editor](docs/assets/editor-editing.png) |

**The browser, rendering a real website on the device.** `browser` parses HTML
and CSS, lays out headings, lists, links, tables, images and in-page JavaScript
into an 80-column page that holds 2000 rows in PSRAM (25 visible on the
landscape panel, more rows in portrait, with touch/wheel scrolling), and can
read the page from SD with no network at all. CSS
colours and `background-image` backdrops, block-glyph images (BMP/PNG/JPEG
through the one decoder) and JS `onload`/`onclick` handlers are live on the
device - the live Wikipedia article is fetched and rendered whole. The showcase dashboard ships in
`apps/website/` and is driven by `apps/browser/BROWSER.BAT`.

![The P4MiniShell browser rendering the device dashboard from sd:/WEB/INDEX.HTML](docs/assets/browser-website.png)

### Wikipedia in our browser

Two evidence-backed views of the same DOM/CSS engine: a deterministic **host
proof** of the saved ESP32 article fixture, and the **latest live board
capture** of the real HTTPS article (staged by the v1.7 `s21_wikipedia` live
leg and published through `tools/publish_proof.py`). The host image is **not a
device capture**. Full tutorial: [`web.md`](web.md).

| Host proof (first 25 rows, `wiki_esp32.html`) | Live board proof (real HTTPS, v1.7 live leg) |
|---|---|
| ![ESP32 Wikipedia article, first 25 rows, as a labelled DOS host proof](docs/assets/web/wiki_esp32.png) | ![Live on-device Wikipedia render from the v1.7 live leg](docs/assets/proof/wikipedia_live.png) |

**Visual direction.** P4MiniShell deliberately looks like a modern take on
retro MS-DOS: a 100x30 CP437 cell grid, box-drawn panels, the DOS/CGA palette,
a chunky bitmap cell font, status bars and keyboard menus. The point is richer
information density and smoother keyboard/touch interaction, not modern web
cards or gradients. Every surface goes through the one TUI cell renderer, CSS
colour parser/DOS palette and input path (see
[`documentation.md`](documentation.md), "Rendering"), so a `.bat` app, a browser
page and a native app share the same screen language.

---

## HTML examples and screenshots

**HTML5, CSS and JavaScript examples ship with this repository.** They are not
just a capability claim: the browser/HTML engine renders them from SD or from a
host fixture, and the rendered pages are screenshot-proofed. The `webapp`
facade lets a `.bat` app present the same pages, read the cell grid and dispatch
events/timers through the one DOM/CSS/JS engine (no second renderer). The pages
are laid out into the same 100x30 DOS grid as the shell: box-drawn panels, CGA
colours, a chunky bitmap font, a status line and keyboard menus, rather than
web-style cards or gradients.

| What | Where |
|------|-------|
| HTML5 feature fixture (semantic elements, forms/inputs, grid, table `colspan`, selectors, CSS gradients/opacity, canvas gradients/shadows, JS timers/events) | [`tools/host/fixtures/webapp/features.html`](tools/host/fixtures/webapp/features.html) |
| Minimal page fixture | [`tools/host/fixtures/webapp/hello.html`](tools/host/fixtures/webapp/hello.html) |
| Functional showcase pages: portal, dashboard, article and form | [`portal.html`](tools/host/fixtures/webapp/portal.html), [`dashboard.html`](tools/host/fixtures/webapp/dashboard.html), [`article.html`](tools/host/fixtures/webapp/article.html), [`form.html`](tools/host/fixtures/webapp/form.html) |
| ESP32 Wikipedia article fixture (H1, infobox, link colour, image outcomes) | [`wiki_esp32.html`](tools/host/fixtures/webapp/wiki_esp32.html) |
| Exact rendered text/colour-run baselines | [`features.txt`](tools/host/fixtures/webapp/baseline/features.txt), [`hello.txt`](tools/host/fixtures/webapp/baseline/hello.txt) |
| Richer shipped example page (deployed via `apps/app_manifest.py`) | [`apps/webapp/RICH.HTML`](apps/webapp/RICH.HTML) |
| Batch-facing app shim | [`apps/showcase/SHOWCASE.BAT`](apps/showcase/SHOWCASE.BAT) (webapp panel) |
| Fixture format and gate rules | [`tools/host/fixtures/webapp/README.md`](tools/host/fixtures/webapp/README.md) |

**DOS presentation proofs (host-generated from the real render path, not device
captures).** Every image below is 1024x600 and carries a
`HOST PROOF - NOT A DEVICE CAPTURE` footer; all are checked by the board-free
visual proof gate. The twelve proof pages show the DOS screen language in
four roles: a menu-style portal, a data dashboard with boxed panels and ASCII
charts, a long-form article, and a form driven by the keyboard.

| Portal | Dashboard |
|--------|-----------|
| ![DOS portal page](screenshots/web/portal.png) | ![DOS dashboard page](screenshots/web/dashboard.png) |

| Article | Form |
|---------|------|
| ![DOS article page](screenshots/web/article.png) | ![DOS form page](screenshots/web/form.png) |

**Wikipedia article (first screen only).** This is the saved
`wiki_esp32.html` fixture rendered through the same DOM/CSS/sampler into the
DOS grid — the H1, infobox, a bright-cyan `Espressif Systems` link, `240 MHz`
and both image outcomes (a resized BMP and visible alt text for the missing
one). It is a **first-25-rows host proof**, not a live HTTPS capture and not the
full 2000-row page the device can hold in PSRAM; on a board, `browser`/`html`
fetches and renders the real article whole, and tap links/PageUp/PageDown are
device behaviour. The companion [`web.md`](web.md) documents the browser
verbs, image support and how to reproduce both the host and the live proof.

![ESP32 Wikipedia article, first 25 rows, as a labelled DOS host proof](docs/assets/web/wiki_esp32.png)

The feature-detail and form-detail proofs are regenerated in the same DOS
presentation:

![HTML5 feature render: forms, semantics, grid, table, CSS and canvas](docs/assets/web-features.png)

![Webapp forms render: labels, inputs, select, button and events](docs/assets/webapp-forms.png)

The four showcase PNGs are committed both under [`screenshots/web/`](screenshots/web/)
and as byte-identical documentation copies under [`docs/assets/web/`](docs/assets/web/).
All of these web images are labelled host-generated proofs; the live device
captures (apps, demos, Wikipedia) are tracked in `docs/assets/apps/`,
`docs/assets/demos/` and `docs/assets/proof/`. The checked gallery of verified captures - with host proofs explicitly marked -
is [`docs/assets/proof-index.html`](docs/assets/proof-index.html), and the richer
per-app proofs (including the browser, dashboard and live Wikipedia render) are
in the [reference app gallery](docs/apps.md) and
[`docs/assets/README.md`](docs/assets/README.md).

Reproduce the HTML and visual proofs without a board (Linux/WSL2, ESP-IDF v5.5.7
sourced):

```powershell
python tools/host_webapp_gate.py --check      # renders fixtures, compares text/colour-run baselines
python tools/host_webapp_gate.py --self-test  # red canary: a wrong baseline must fail
python tools/host_webapp_gate.py --update     # intentional re-baseline; review the diff
python tools/make_web_screenshots.py --update # twelve pages -> screenshots/web + docs/assets/web
python tools/make_web_screenshots.py --check  # verify the committed DOS proofs
python tools/make_webapp_proof.py --update    # DOS feature + form proofs (--check / --self-test too)
python tools/visual_proof_gate.py --check     # DOS palette, box borders, ink bands, distinct signatures
python tools/visual_proof_gate.py --self-test # 9 canaries: blank/blue/palette/border/tofu/duplicate + clean control
python tools/host_browser_gate.py --check     # real renderer on wiki + 4 DOS + 10 common + 3 XML/XHTML (18 fixtures, 1004 assertions)
python tools/host_browser_gate.py --self-test # 111 red canaries, no board
```

These gates open no serial port and are **pre-gates only** — never hardware
sign-off (`harness.md` §0 and §2.2). On a board, `webapp open
sd:/WEB/INDEX.HTML` renders the shipped showcase page
through the same engine; `webapp event`/`webapp tick` drive JS handlers/timers.

All other app screenshots are captured live from the device over USB serial
(`python tools/capture_docs.py <COM_PORT>`; the P4Sync GUI captures are mock-mode
and the `apps-proof/` set is host-generated); the full set is in
[`docs/assets/`](docs/assets/README.md), and every visual app has a captured main screen in the
[`app gallery`](docs/apps.md); headless services and one-shot transcript emitters
are verified by markers instead. `screenshots/` is git-ignored scratch except
for the committed `screenshots/web/*.png` proof set linked above.

The v1.7.5 **live device app gallery** covers 24 visual launch apps in
landscape 1280x720 on the Tab5 (the 16
reference apps plus the 8 visual COMPANION/PIM modules; see the
[reference app gallery](docs/apps.md) and
[`docs/assets/README.md`](docs/assets/README.md)). The three migrated GFXTOOL
workbench demos were captured on the Tab5 by `tools/capture_demos.py`:

| Bounce / Paddle | Plot (sin/cos + scatter) | Rich gfx |
|---|---|---|
| ![GFXTOOL bounce demo](docs/assets/demos/gfxtool-bounce.png) | ![GFXTOOL plot demo](docs/assets/demos/gfxtool-plot.png) | ![GFXTOOL rich gfx demo](docs/assets/demos/gfxtool-rich.png) |

The `screenshot` command reports success in the header notification only
(v1.4.3); the transcript stays clean, and only errors are printed.

---

## What is P4MiniShell?

P4MiniShell is not a single app. It is a **software framework for building
palmtops, PDAs, writerdecks, and similar handheld devices** on the ESP32-P4.
It provides the parts such devices share:

- a **touch-first shell** with history, completion, and a serial console bridge;
- a **DOS-style batch language** (variables, `if`/`for`/`goto`/`call`/`gosub`/`on`,
  pipes, redirection, aliases, error levels) that runs from the SD card;
- an **application model** where a `.bat` file *is* an app, plus a **native C
  SDK** (`applib`) for the polished surfaces batch cannot draw;
- shared **UI surfaces**: modals (`dialog`, `list`, `ask`, `browse`, `view`,
  `hexview`), an `edit` text editor, an 80-column TUI cell buffer (25 rows
  landscape, more rows on a portrait panel), and an RGB565
  `gfx` canvas with docs, sprites, and a plot/graph layer;
- **data and state** primitives: a Palm-OS-style record store (`db`), CSV/JSON
  handling, INI settings, alarms/calendar, encryption, and backups;
- **connectivity**: hosted Wi-Fi, BLE, USB host (storage/keyboard/mouse/serial),
  an HTTP file server, and C6 firmware OTA;
- a **hardware abstraction** (display, touch, keyboard, audio, status LED,
  battery, power) already wired for the ESP32-P4 Function EV Board class.

Everything is driven by one central config (`p4minishell_config.h` + its YAML
twin) and one contract for extending it (`SDK.md`).

The shell is intentionally DOS-shaped (`dir`, `copy`, `set`, `if`, `for`) but
it is a modern embedded implementation: colour output, tab completion,
background jobs, and a C app ABI included.

---

## Current state (v1.8.1)

v1.8.1 is frozen on **ESP-IDF v5.5.7** and **LVGL 9.6.1**. It is the
**encrypted vault and renderer-polish release** on top of the verified v1.7.x
line: a device-rooted credential vault (`vault` command, AES-256-GCM records
under a random DEK wrapped by a PBKDF2-HMAC-SHA256 KEK, no plaintext export),
a watchdog-safe PBKDF2 path, a 256-deep key queue so long prompt lines are not
truncated, the Tab5 ANSI-colour and scroll fixes (16 ms LVGL refresh, 64-row
window, plain-during-scroll fast path), and `p4sync flash` as the one
deployment path (esptool from the build's own `flash_args`, with a post-flash
boot probe). The on-board Unity suite is green (**888 tests, 0 failures, 2
ignored** on COM3, including the new `test_p4crypto.c`/`test_vault.c` cases);
v1.7.1 fixed cold power-on on the JC1060P470C (the runtime GDB stub config);
the v1.7.3 diagnostics layer (`tools/p4diag/`, the `s31`–`s34` suites and the
`apps` sweep) and the P4Sync workbench remain in place. Both
boards run the new default orientations: COM3 `jc1060p470c` portrait
(`ROTATE=90`) and COM6 `m5stack_tab5` landscape (`ROTATE=90`). The genuine
host pre-gates remain pre-gates only, never hardware sign-off (see
[`harness.md`](harness.md) §2.2). The first public release was v1.0.0
(2026-09-18). Earlier firmware was hardware-verified on the ESP32-P4 Function
EV Board (JC1060P470C, JD9165 panel, GT911 touch, SD card) and on the M5Stack
Tab5 (ILI9881C/ST7123 720x1280 DSI, ES8388 audio, hosted C6 Wi-Fi + BLE,
Tab5Keyboard input with two independent RGB LEDs, INA226 pack gauge with
charging, RX8130CE RTC, BMI270 IMU with tilt auto-rotate, and an SC202CS
MIPI-CSI camera whose init is verified with `snap` still honest-failing and
labelled experimental). See [`test/README.md`](test/README.md) for the current
unit-test count and [`tools/README.md`](tools/README.md) for the hardware
drivers.

**New in v1.8.0 (all additive):**

- **Encrypted credential vault.** `vault status|state|create|open|close|lock|
  list|find|add|edit|get|totp|copy|rm|passwd|gen|strength|autolock|verify|use|
  vaults|delete|export|import|export-csv|import-csv` keeps AES-256-GCM records on
  `sd:/VAULT/` under a random DEK wrapped by a PBKDF2-HMAC-SHA256 KEK. The header
  MAC covers the index hash (checked on open) and every record hash is checked on
  get, so swapped or rolled-back data is rejected; `vault verify` re-checks the
  whole vault. `security lock`, boot lock and auto-lock close it. See
  [`vault.md`](vault.md) for the full password-manager tutorial.
- **Encrypted and browser CSV interchange.** `vault export`/`import` use the
  streamed `P4VEXP1` container (passphrase + PBKDF2 + AES-256-GCM).
  `vault export-csv`/`import-csv` speak the Chrome/Edge
  `name,url,username,password,note` order plus Bitwarden and Firefox headers;
  CSV export is explicitly PLAINTEXT and YES-gated.
- **One shared CSV core.** `components/storage/storage_csv.c` now owns quoting,
  field writing, stream reading and in-memory record parsing (quoted newlines
  included); the `csv` grid, `import`/`export`, the spreadsheet app and the
  vault all use it.
- **HID typing sinks.** A shared `hid_type` registry plus `hid_ascii_to_key()`
  map text to boot-keyboard reports. `bluetooth hid on` advertises the board as
  a BLE keyboard (HID service `0x1812`, keyboard appearance); `vault type
  <name>` types a record's password to the paired host, and `hid type <text>`
  does the same for arbitrary text. USB HID *device* mode is not wired on these
  boards (USB-C is the USB-Serial/JTAG console, USB-A is the OTG host), so the
  USB sink reports `ESP_ERR_NOT_SUPPORTED`; a board with a USB OTG device port
  can replace it.
- **Watchdog-safe crypto.** `components/p4crypto/` implements PBKDF2 itself and
  yields every 1 000 iterations so the idle task feeds the task watchdog; a
  100 000-iteration `vault open` no longer panics the board.
- **`p4sync flash`.** The host CLI/bridge/GUI writes the current IDF build with
  esptool from the build's own `flash_args`, resolves the board from `--board` or
  the USB-serial binding (never the running firmware), and proves the shell came
  back (`--build-dir`, `--no-verify`).
- **Renderer/scroll integrity.** Tab5 ANSI colour restored (384-span window cap,
  64-row window) and scrolling smoothed (16 ms LVGL refresh, 192 px margin,
  plain-during-scroll fast path that restores colour at rest).

**New in v1.6.0 (all additive):**

- **OS subsystems & platform services.** A read-only `os` facade, power/sleep
  fixes, a unified audio engine, video/EPUB/archive, 3D (`gfx3d`), registry/shared
  library/structured-error (`reg`/`lib`/`try`/`finally`) and a multitasking window
  switcher — all batch-callable facades over the ONE existing owner of each
  capability, with board-free host gates. See the
  [OS subsystems & platform services](#os-subsystems--platform-services) table
  below and [`documentation.md`](documentation.md) / [`SDK.md`](SDK.md).
- **One signed native payload path.** `native info|status|verify <APP>` inspects
  a `NATIVE/<APP>.P4X` envelope; `natrun <APP> [args]` is the single `.bat`-facing
  launch app. No unsigned code executes, no MMU isolation is claimed, and the
  firmware trusts one `p4sign` key (see [`SECURITY.md`](SECURITY.md)).
- **Gfx toolkit:** `lineaa`/`circleaa`/`rectaa` coverage AA, `gradient` linear
  fills, `composite` alpha-blended sprite slots and `blitmany /a:` sprite-sheet
  atlas stamps; host-gated against exact RGB565 constants.
- **Batch:** `func NAME`/`return <expr>` publishing `%RESULT%`, `for /K` map-key
  iteration, `trap /on errorlevel|exit|int`, `str /rev|/count|/pad` and
  `map /values|/incr` (see [`batch.md`](batch.md)).
- **HTML5/CSS/JS:** semantic elements and forms, responsive grid, table
  `colspan`, CSS units/selectors/gradients/opacity, JS timers/events/console and
  canvas gradients/shadows — shipped fixtures plus screenshot proofs (above).
- **TUI:** one double-buffered cell frame with dirty-rect diff, plus
  focus/layout/scroll/route and `draw run`/`draw sprite`; modal picker,
  progress, extended form and a suspendable session stack.
- **Verification:** host gates for batch, webapp, gfx, tui, modal **and the
  consolidated 21 reference apps** (`tools/host_apps_gate.py --check`: 21 apps,
  659 host assertions, 47 hardware surfaces honestly SKIP, 35 red canaries),
  plus false-green hardening and labelled screenshot proofs. The new
  `[M-RICH-*]` transcript lines required a board rebaseline of
  `tools/appdiff/baseline/*.transcript.txt` (completed on board in v1.7.3:
  20/20 apps, 0 diffs). All host passes are pre-gates.

**New in v1.7.0 (all additive):**

- **Browser transport honesty.** `browser <url>` uses the post-redirect URL as
  the render base, sends browser-like Accept headers, refuses compressed bodies,
  applies a MIME/charset gate, renders bounded HTTP error pages, fails on zero
  renderable cells, honours `<base href>`, bounds external scripts/stylesheets,
  and supports `browser form <id>` POST. A pure verdict header emits exactly 12
  `browser.open.*` lines, and `browser live <url>` is a named board-only opt-in.
- **Richer graphics without a second renderer.** Ordered dithering into the one
  DOS palette, 8-stop gradients (`gfx gradientstops`), Q10 alpha
  (`gfx compositeq`), `gfx dither` and `/smooth` bilinear blits all go through
  the one `gfx_surface` raster path.
- **Mode 13h indexed canvas.** `gfx vga` adds one 320x200 8bpp VRAM plane and one
  256-entry palette inside the one RGB565 surface; `draw vga`, `image /vga`,
  `video /vga`, `gfx3d vga` and `browser vga` share the one quantiser. The 100x30
  DOS identity is unchanged.
- **PIM completion.** `pim contact|task|today|init` on the one store, a merged
  today panel, and the CONTACTS/TASKS/TODAY apps.
- **Spreadsheet and calculator.** A1 references and bounded recalculation
  through the one `calc` evaluator, plus the SHEET and CALC apps.
- **App suite consolidation.** The reference app suite was consolidated from 40
  to 21 apps (deprecated apps migrated); `tools/host_app_coverage_gate.py
  --check` asserts every gated app has a suite driver, a dogfood path, a
  rendered proof or an explicit non-headless reason, and a `docs/apps.md` entry.
- **QuickJS on the host.** A pure engine tier runs real scripts, click handlers,
  repeating timers and canvas rasterization in CI.
- **Platform hardening.** MCP sends one Bearer header through the existing
  networking seam; extended power-wake and USB MSC host checks are board-free,
  with physical USB attach an explicit SKIP. CAS/ZIP/math stubs are implemented
  or report an honest "not implemented".
- **Verification.** `tools/host_all_gates.py` runs **104 gates / 50 canaries**
  (94/44 at v1.7.0 before the v1.7.3 diagnostics/coverage gates);
  `green_guard.py --strict` reports **866 tests, 0 errors, 0 warnings**; the host
  Unity lane has **395 cases**; the app proof gate covers **21 apps / 659 host
  assertions / 47 honest SKIPs**. All are board-free pre-gates; no hardware
  sign-off is claimed.

**New in v1.7.1 / v1.7.2 (fixes):**

- **Cold power-on (V33, v1.7.1).** `CONFIG_ESP_SYSTEM_GDBSTUB_RUNTIME=y` turned
  a cold power-on on the JC1060P470C into the USB-Serial-JTAG console flood;
  the runtime GDB stub is no longer enabled by default (the flash coredump
  stays, `debug gdb on` reports honestly). Verified by a cold power-on.
- **v1.7.2 closed every open entry in [`bugs.md`](bugs.md)**: empty PIM stores
  now answer in protocol with an empty PIMX frame and a `full-image` board
  baseline runs CLEAN; P4Sync status parsing tolerates prompt-glued lines;
  the P4Sync parity canary bumps the live patch digit; V1–V9/V14/V24/V33 were
  reconciled with their evidence (USB MSC confirmed with a physical 28.9 GiB
  stick, screenshot determinism rebaselined + two passes, appdiff 20/20,
  gallery republished through the identity audit).

**New in v1.7.3 (diagnostics + renderer integrity):**

- **Board diagnostics layer** — `tools/p4diag/` + `tools/p4diag.py` with seven
  probes (`panel`, `display`, `tui`, `gfx`, `layout`, `soak`, `apps`), typed
  checks/artifacts and `report.json`/`report.md` output; 47 board-free
  self-test canaries; host gate `tools/host_diag_gate.py`; suites `s31`–`s34`.
  `panel` proves the scanned MIPI-DSI framebuffer against the LVGL tree in the
  same state (rotation-aware, masked transient chrome); `tui` samples DOS
  palette cells, `tui dump /a` colour runs and the serial-mirror cell-grid
  alignment (box corners, nested sub-windows, tables, bars); `gfx` checks
  scripted canvas pixels, determinism and ghost-free presents; `apps` launches
  all 29 shipped `.bat` apps and verifies start, rendered-screen change,
  TUI/HTML specifics and a clean exit (123/123 checks on COM3).
- **GFX ghosting/streaks fixed (V34).** The direct VSYNC partial-present path
  wrote logical dirty rectangles with a logical stride straight into the
  native framebuffer; under the new board rotations that smeared streaks
  across the panel (the bounce ghosting). The path now refuses rotated
  displays and falls back to LVGL's rotated flush.
- **TUI/HTML Latin-1 rendering (V35).** The embedded TUI cell font now covers
  ISO-8859-1 letters, general punctuation and geometric shapes (regenerated
  from unscii-8); the DOM entity table decodes the ISO-8859-1 named entities
  (`&eacute;`, `&ntilde;`, ...) and `dom_presentation` lets those glyphs
  through instead of `?`. `café` now renders as `café` in the TUI page and
  in `tui dump`.
- **GFXTOOL bounce demo (V37).** Auto-playing paddle (tracks the ball when no
  key is pressed), respawn after a miss, scoreboard reset after 3 misses —
  no more `LIVES -27` with a vanished ball.
- **UI/gfx/display audit burn-down.** All 26 items of
  [`docs/AUDIT_2026-12.md`](docs/AUDIT_2026-12.md) §2.4 triaged: 23 fixed
  (pane rollback, HUD flash repaint, table cursor off-by-one, UTF-8 bars,
  page-shot safety, modal statusline storage, modal/LLVGL lock order, VGA leak,
  transcript padding/remeasure/eviction, header percentage/RSSI/`#`/charging
  panel, touch-handle accessor, keyboard lock, tilemap atlas width,
  layer-present tail, gfx3d view-space light) and 3 already fixed earlier.
- **P4Sync as the diagnostics workbench.** Bridge split into
  `common.py`/`session.py`/`handlers.py`/`bridge.py`; `BoardSession` health
  tracking; typed `diag` bridge/CLI command (`probes|run|report`) over the
  same `p4diag` package; GUI Diagnostics page with probe/profile runs, result
  table and artifacts; parity 78 checks, bridge 64 checks, 25 red canaries.
- **Tooling.** `tools/coverage_gate.py` component→test coverage registry
  (4 documented gaps); `tools/setup_board.py` per-board `CONFIG.SYS`
  provisioning; `tools/release_cut.py` automates version stamps, build,
  package and publish; host pre-gates grew to **104 gates / 50 canaries**.

**Visual redesign (verified in v1.7.3).** The reference apps were redrawn as
distinct DOS dashboards (boxed panels, status bars, ASCII/CP437 charts, one
flagship showcase), and the HTML fixtures render into DOS-style browser
screenshots. The host-generated proof set is checked by
`tools/visual_proof_gate.py --check`; the 24 live device app captures and the
three GFXTOOL demo captures are published in the [app gallery](docs/apps.md)
after `tools/gallery_audit.py`. See the [changelog](changelog.md) v1.7.3
section.

**Implemented and verified**

- **Shell:** transcript with ANSI colour on screen and serial, scrollback,
  command history with SD save/restore, tab + ghost completion, reverse search,
  a flexible `prompt` template, a `title` session title, and a worker task so
  heavy commands never stall the UI.
- **Filesystem:** DOS file verbs (`cd dir copy move del ren md rd type write
  append touch`), full `dir` switch set, `xcopy`, `attrib`, `label`, a recycle
  bin (`undelete`/`trash`), `chkdsk`, `format`, and `disk` partition tools.
- **Batch:** `set`/`set /a`/`set /p`, `calc` (floating point + BASIC-style
  math/string functions incl. `UPPER$`/`LOWER$`/`TRIM$`/`INSTR`/`REPLACE$`),
  `if` (+ single-line `(cmd) else (cmd)` groups), `for`, `for /f`, `for /L`,
  `for /A`, `for /D`, `for /R`, `while` condition loops, `switch` string
  dispatch, `NAME[i]` arrays, `%VAR:~%`/`%VAR:old=new%` string forms,
  `!VAR!` delayed expansion, `goto`,
  `call`/`gosub` (local and shared-library routines with `return`),
  `on … goto|gosub` computed dispatch, `shift` (`/n` start index), `title`,
  DOS `echo.`/`echo/`/`echo(`/`echo:` forms, `for /f` with `eol=;` default,
  `alias`, `bind`, `macro`,
  `start`/`taskkill` background jobs, `suspend`/`resume`/`nice` pool control
  with per-slot CPU%/memory and `tmgr_*` automation events, `dialog`/`list`/
  `ask` modals, declarative screens and multi-screen flows (`screen run` /
  `screen flow`, see [batch.md](batch.md) §13), and `exit /b`.
- **Apps:** every app launches through a `*.bat` shim (pure batch, hybrid, or
  native-linked — see [ABI.md](ABI.md)); PATH + `sd:/APPS` discovery with
  `APPINFO` metadata, `pkg` install/remove from CRC-checked and **ECDSA-signed**
  bundles (`pkg key`, `tools/pkg_sign.py`, `tools/make_pkg.py`), single-file
  `.PKG` ZIP archives (`pkg unpack`/`pkg scan`), a remote `store` client,
  asset manifests (`asset`), and the `applib` native-app runtime.
- **Data:** `db` record store, `csv` grid + `=EXPR` evaluation, `export`/`import`
  interchange, `pim` serial sync (PIMX + `tools/pim_sync.py`), `archive`/`backup`,
  `crypt` (AES-256-GCM), `ini`/`appconfig`/`temp`.
- **Display:** `draw` TUI verbs, `gfx` RGB565 canvas with sprites and images
  (BMP in `gfx`, **PNG/JPEG in `imgdec`**), `plot` graphs, `font` registry with
  SD TTFs and CJK fallback, and UI themes.
- **Emoji:** emoji render with a **retro MS-DOS/CP437 look** from a built-in
  MIT map (no SD card or network needed) in the TUI page, the browser and the
  HTML modal. An optional colour pack (`EMOJI/EMOJI.INI` + BMP/PNG on SD or
  USB) renders real colour glyphs - in LVGL chrome too - through one shared
  image decoder and PSRAM cache. A project-authored MIT sample pack ships in
  `apps/emoji/`; `emoji list|check|path` manage it. Without a pack, a symbol
  the TUI font does not cover shows as a box in LVGL labels, so app titles and
  menus stay ASCII and put their glyph in a `draw box` header.
- **Transparency:** opt-in, per app. CSS `rgba()`, `transparent` and `opacity`
  are honoured in HTML and the Canvas 2D context, with matching TUI cells,
  real alpha background rectangles, a modal panel opacity and a dimming
  backdrop scrim. Apps opt in with `alpha=`/`scrim=` in their `APPINFO`;
  the default stays fully opaque.
- **HTML on demand:** `html <file|url>` renders a page through the same
  browser engine (DOM, CSS, JavaScript, images, canvas, HTTP(S)) as a blocking
  modal (Esc closes); `html /no` keeps it non-blocking for scripts, and native
  apps reach it with `applib_html_open()`. Real pages up to 2 MB render
  (Wikipedia's article is fetched whole) and every supported image renders,
  including CSS `background-image` backdrops tiled behind the text.
- **Pointer parity:** touch drag and the mouse wheel scroll the browser/TUI
  page and the modal viewers; long-press then drag selects text on the page,
  in the modal `view`/`hexview`/`browse` pagers and in the transcript
  scrollback (tap the selection to copy, or `ui selection copy`), and the
  editor keeps its drag selection. One selection core backs every surface.
- **Runs from USB:** the shell publishes `%APPDRIVE%`/`%APPROOT%` per app,
  `launch` discovers `usb:/APPS`, and the reference apps keep their data on
  the drive they run from. `apps/push_apps.py --drive usb:` installs the same
  bundle on a stick.
- **Connectivity:** hosted Wi-Fi (station + known-network list), BLE,
  `ping`/`dns`/`httpget`/`tcpterm`, `httpd` file server, `netstat`/`ipconfig`,
  **`browser`** (HTML/CSS pages over HTTP or from an SD file, navigation
  history, bookmarks, Basic auth, in-page JavaScript, native PNG/JPEG/BMP images,
  PSRAM image/page caches that make back and forward instant, a stripped-down
  HTML5 subset with Canvas 2D and CSS backgrounds, and `<main>` reader focus),
  **`httpget`
  flags** (`/h:`, `/post`, `/stream`, `/cookie` with a persisted cookie jar),
  USB host (MSC, HID, CDC-ACM `usb userial`), **board-to-board `chat` over
  SoftAP + HTTP**, **`bluetooth chat` over BLE GATT** (no AP or broker), and C6
  OTA.
- **Internationalization:** locale-aware date/time/number formatting
  (`locale`, `config LOCALE=` persisted in CONFIG.SYS) and an embedded
  JavaScript engine (`js eval|run|call`).
- **Hardware:** brightness/rotation, battery telemetry, audio (`beep`/`tone`/
  `wavplay`, output routing with headphone auto-mute on the Tab5, `mic`
  diagnostics + speaker self-test), WS2812
  status LED, GPIO/PWM/ADC/I2C toolkit, idle display-off,
  and sleep/deep-sleep.
- **Editor:** a touch-first, PSRAM-backed `edit` editor for any SD text file.
- **Writerdeck:** focus/typewriter mode (`edit /focus`, live word count),
  document templates (`sd:/TEMPLATES/`, push with
  `python apps/push_templates.py <COM_PORT>`), proportional/serif *reading*
  typography for `view`/preview (vendored `DejaVuSerif`, push with
  `python apps/push_fonts.py <COM_PORT>`), offline spelling underlines from an SD
  wordlist (`sd:/DICTS/`, push the `apps/dicts/` sample with
  `python apps/push_dicts.py <COM_PORT>`), a learnable user dictionary
  (`spell learn`, editor `AddWord` key), dirty-buffer autosave with `recover`,
  and
  `markdown export <src> <out> [text|html|print|epub]` (plain text, a standalone
  HTML reader page, a paginated print layout, or a one-chapter EPUB 3 book)
  for sharing over `httpd`, and
  on-device reading/editing of `.html`/`.htm` (`view`/`open`/`type` render
  them; `edit` highlights the markup) alongside Markdown.
- **EPUB Reader:** `epub open|read|next|prev|goto|toc` for `.epub` files —
  ZIP-based EPUB archives with OPF/NCX/nav parsing, chapter rendering via
  HTML-to-ANSI, spine/TOC navigation (`epub toc <n>` jumps by TOC entry),
  opening on chapter 1, and resource extraction; `markdown export ... epub`
  is the matching write side.
- **RSS / Atom / JSON Feed reader (`components/rss`):** `rss_parse()` handles
  all three feed formats (XML through Expat, JSON Feed through the shared
  `components/json` reader) and `rss_fetch()` performs conditional GET
  (`If-None-Match` / `If-Modified-Since`) with Basic or Bearer auth through
  `networking_http_get_ex()`, so an unchanged feed costs a 304 instead of a
  re-download. Per-feed capacities live in `p4minishell_config.h`; poll
  interval, retention and the rest are CONFIG.SYS tunables.
  Nothing above is turnkey: each SD payload must be pushed once (see
  [SD card layout](#4-sd-card-layout) and
  [Deploy the reference apps](#5-deploy-the-reference-apps)); missing pieces
  fall back visibly (bitmap font, `Spell` stays off, empty template buffer).

> **Shipped and hardware-verified in v1.3.0** (see [`changelog.md`](changelog.md)):
> the `sync` USB handshake, the `net` MQTT event service with SD outbox, the
> batch DOS-parity round (`title`, `shift /n`, `echo.` forms, `for /f` `eol=;`),
> and the redirection round (missing-target errors, `1>`/`2>` merge, `NUL`/`CON`,
> `type` stdin, pipe spools under `sd:/tmp`). The tour below describes them;
> both boards pass the full regression sweep and dogfood run on this release.

The reference app suite was consolidated from 40 to 21 apps; the authoritative
list, the deprecated-app mapping and each app's proof live in
[`docs/apps.md`](docs/apps.md). The survivors are `APPLIB` (the shared routine
library every entry app calls), `ADVENT`, `GFXTOOL` (the gfx workbench with the
migrated BOUNCE/PLOT/RICH demo legs), `MOOD`, `CHAT`, `DIAG`, `ELITE`, `NOTES`,
`PICS`, `SNAKE`, `BROWSER` (the one web front door), `TCMD`, `TASKMGR`, `WRITER`,
`PKGTEST`, `UITEST`, `COMPANION` (the pure-batch system hub with the
SYS/FILES/NET/FUN/SET modules), `SHEET`, `CALC`, `SHOWCASE` (the flagship
dashboard with the migrated webapp/control/hybrid/palmtop legs) and `PIM` (the
contacts/tasks/today/agenda hub). `MOODSVC`, `SVC` and `MEMLOG` are installed
services, not launch apps (no `APPINFO`). `APPLIB.BAT` is the shared routine
library; every entry app calls its opt-in `probe` when `P4_APP_FEATURES=1`,
which the regression suite uses to exercise the locale, JS, browser and cookie
surfaces from every app.

> **Build constraints.** The LVGL sample applications are excluded from the
> build to fit the image budget. SoftAP is compiled in for the captive portal
> and board-to-board chat; default runtime is STA-only (opt-in APSTA via
> `chat host on` / `wifi setup on`). EPUB support adds ZIP (zlib) + Expat
> dependencies for EPUB parsing. Logging is warn-level. ESP-Hosted resets
> the C6 on every host boot.

---

## Quick start

### 1. Prerequisites

- [ESP-IDF **v5.5.7**](https://docs.espressif.com/projects/esp-idf/) and the
  `esp32p4` toolchain.
- An ESP32-P4 board with a MIPI-DSI display and touch — the ESP32-P4 Function
  EV Board / JC1060P470C (JD9165 1024x600 + GT911) is the reference, and the
  M5Stack Tab5 (ILI9881C/ST7123 720x1280, ES8388, Tab5Keyboard) is also
  supported (`-DP4_BOARD=m5stack_tab5`, see [`PORTING.md`](PORTING.md) §6) — an
  ESP32-C6 co-processor on the SDIO link, and a FAT32 microSD card.
- Python 3 with `pyserial` (and `opencv-python` for the camera diagnostics) to
  run the host tools.

### 2. Build and flash

```powershell
# Source ESP-IDF (adjust the path to your install)
$env:IDF_PATH = "<path-to-esp-idf-v5.5.7>"
. $env:IDF_PATH\export.ps1

# From the repository root:
idf.py build
idf.py -p <COM_PORT> flash monitor
```

Replace `<COM_PORT>` with your board's serial port (e.g. `COM3` on Windows,
`/dev/ttyACM0` on Linux). Host tools accept the port as a trailing argument
or via the `P4_PORT` environment variable.

The C6 co-processor firmware is flashed with `c6ota` from the **app image**
(the `esp32c6_hosted_slave.bin` produced by the C6 project), never the merged
P4 flash image. To update it from the card, push the image for your board to
the SD root and run `c6ota default`:

```powershell
python apps/push_c6.py <COM_PORT>   # pushes this board's esp32c6_hosted_slave.bin to sd:/
```

### 3. First boot

On first boot with an SD card inserted, the firmware creates minimal
`CONFIG.SYS` and `AUTOEXEC.BAT` files (with commented defaults), shows an
"SD card ready" welcome, and opens the prompt. Without a card it boots in a
degraded, in-memory mode and tells you why.

Type `help` for the command summary, or `help /all` for the full offline
reference. `about` prints the build identity and license.

### 4. SD card layout

| Path | Purpose |
|------|---------|
| `CONFIG.SYS` | Boot directives (Wi-Fi, display, UI, GPIO, `LAUNCH_APP=`) |
| `AUTOEXEC.BAT` | Boot batch script |
| `APPS/` | Installed app metadata (`<APP>.APPINFO`, `<APP>.ASSETS`) |
| `PKGS/<APP>/` | Installable package bundles for `pkg install` |
| `DBS/` | `db` record stores (`DBS/<name>.DB/`) |
| `ALARMS/` | Persisted alarms and calendar events |
| `FONTS/` | Optional SD TrueType fonts (`font set`); the vendored reading serif (`DejaVuSerif`) is pushed by `apps/push_fonts.py` and auto-selected for `view`/preview |
| `TEMPLATES/` | Writerdeck new-file seeds (`edit <file> /template <name>`); pushed by `apps/push_templates.py` |
| `DICTS/` | Writerdeck spell wordlists (`<name>.words`, default `en`); the `apps/dicts/` sample is pushed by `apps/push_dicts.py`; without one `Spell` stays off |
| `WIFI.KNOWN` | Saved Wi-Fi networks |
| `esp32c6_hosted_slave.bin` | ESP32-C6 co-processor app image (`c6ota default` flashes it from the SD root); per-board, pushed by `apps/push_c6.py` |
| `NET.INI`, `NET/OUTBOX/` | MQTT broker coordinates and the event-service offline publish journal |
| `HISTORY.TXT`, `ALIASES.BAT`, `BIND.BAT`, `SHELL.INI` | Persistent shell state |

Put an app's entry `.bat` on `PATH` or under `sd:/APPS`. Run `launch` to see
the discovered apps in a menu, or `launch <name>` to run one directly.

### 5. Deploy the reference apps

Host tools in `apps/` push files to the card over serial
(replace `<COM_PORT>` with your port, or set `P4_PORT`):

```powershell
python apps/companion/push_sd.py <COM_PORT>   # the Companion app
python apps/push_apps.py <COM_PORT>           # tcmd/snake/elite/adventure/...
python apps/push_assets.py <COM_PORT>         # demo BMP sprites + manifests
python apps/push_pkgs.py <COM_PORT>           # build + push PKGS/ bundles
python apps/push_fonts.py <COM_PORT>          # optional SD fonts (incl. the reading serif)
python apps/push_templates.py <COM_PORT>      # writerdeck document templates -> sd:/TEMPLATES/
python apps/push_dicts.py <COM_PORT>          # writerdeck spell wordlists -> sd:/DICTS/
```

Then, at the shell prompt: `launch COMPANION`, `tcmd`, `snake`, `gfxtool`, and
so on. Install a package with `pkg install <app>` and remove it with
`pkg remove <app>`.

### 6. Test it

```powershell
python tools/unit_run.py <COM_PORT>     # on-board unit suite (Unity)
python tools/regression.py <COM_PORT>   # host regression (apps, modals, gfx, ...)

# Hardware-free pre-gate (Linux/WSL2, and the CI host-unit job): the pure-logic
# Unity cases on ESP-IDF's "linux" target. No board, ~50 ms.
python3 tools/host_unit_run.py --build
python3 tools/host_unit_run.py --static
```

`tools/regression.py` resets the board and runs every host-side suite and
guard, printing a PASS/FAIL table with a non-zero exit on failure. The host
lane is a **pre-gate only**: hardware sign-off still comes from
`unit_run.py` plus `p4test_run.py` (see `harness.md` §2.2 and §0).

---

## Feature tour

### Shell, input, and output

- Colour-coded output everywhere: ANSI SGR on the LVGL transcript (per-span
  colours) and raw escape sequences on the serial console, from one palette in
  `components/ansi/ansi_palette.h`.
- Scrollback that jumps to the newest output; scroll by touch, the input-row
  `Up`/`Dn` buttons, USB keyboard `PageUp`/`PageDown`, or the mouse wheel.
  USB/BLE mice also drive an opt-in pointer (`usb mouse cursor|click on`,
  shared cursor, tap == touch tap; scroll works with everything off).
  `usb mouse move <x> <y>` + `usb mouse click` simulate the same pointer over
  serial. Tappable hyperlinks (`help` names, `complete` matches, `launch` menu
  apps, `link` labels) preview on first tap and run on the second.
- Command history (32 entries, Up/Down, `Ctrl+R` reverse search) saved to
  `HISTORY.TXT`; tab and ghost completion for commands, aliases, and paths;
  `history /save` `/load` `/search` `/clear`.
- A configurable `prompt` template (`$p $g $t $d $v $n` …) driving both the
  serial console and the on-screen input line, plus a `title` session title
  (also listed by `sysinfo`).
- Serial bridge: `idf.py monitor` is an interactive shell endpoint.

### Files, volumes, and storage guardrails

- DOS file verbs with wildcards, `dir /W /P /S /B /L /A /O`, `xcopy` (full DOS
  switch set), `attrib`, `label`, `tree`, `fc`, `comp`, `sort`, `find`,
  `findstr`, `more`, `csv`, `json`, `markdown` — all volume-aware across SD
  and USB MSC sticks (`usb:/`, `u:`/`v:`/`w:`/`x:`, `DEVICE=USB` automount).
- Recycle bin: `del`/`rd /s` move to `.trash`; `undelete`/`trash restore`
  recover; `trash list|info|purge|empty` manage it.
- `chkdsk`, `format` (exact confirmation word), `debug mem|peek|poke|disk`
  (MS-DOS DEBUG parity), and `disk list|detail|clean|create partition|delete
  partition|active|type|mbr|verify|geometry|image|format`.
- Free-space prechecks on every write, self-copy protection, and atomic writes.

### Batch language (the app runtime)

- `set`, `set /a` (full COMMAND.COM operator set), `set /p` (prompted and
  file/pipe input), `^` line continuation.
- `calc` floating-point calculator with the FX-870P/VX-4 style math and string
  functions, angle modes, hex, and environment-variable results.
- `if` (errorlevel / exist / defined / numeric keywords / `/i`), `for`,
  `for /f`, `goto`, `call`, `gosub`/`return`/`on` (BASIC control flow), and
  `call <file.bat>::<routine>` shared libraries.
- Multi-stage pipes (spooled under `sd:/tmp`), `<`/`>`/`>>` redirection
  (missing targets error, `1>`/`2>` merge into the one stream, `NUL`/`CON`
  devices, `type` reads stdin), `&`/`&&`/`||` chaining, and
  quote/escape rules shared by one scanner.
- `alias`/`unalias`, `bind` (F-keys and Ctrl-chords), `macro` recorder,
  `delay`, `start`/`taskkill` background jobs, and a foreground break
  (`Ctrl+C` / the Stop button).

### Apps and data

- **Apps launch through a `.bat` shim** (pure batch, hybrid, or native-linked),
  with Path/`APPS` discovery, `APPINFO` metadata, and the `launch` menu — see
  [ABI.md](ABI.md).
- **`pkg`** installs apps from CRC-checked `PKGS/<APP>/` bundles (or a
  single-file `PKGS/<APP>.PKG` ZIP archive) and verifies optional ECDSA P-256
  signatures (`pkg install /signed`, `pkg key`, host signer `tools/pkg_sign.py`);
  installs are staged (backup + atomic replace + rollback). **`asset`**
  verifies asset manifests; **`crc32`** hashes files. Installs enforce
  versions/dependencies (`/force` downgrades, `requires=`/`services=`/`min_fw=`
  gates); `pkg outdated` flags staged updates, `pkg remove` keeps app data
  (with a hint), `pkg purge` deletes it.
- **`store`** is a remote app-store client: `store list` fetches a JSON
  `apps[]` index and `store install <id>` streams an entry's archive to
  `PKGS/<id>.PKG` and installs it (index URL: `P4_CONFIG_STORE_INDEX_URL`).
- **`download <url> <path> [/resume] [/progress]`** streams a resource to SD
  (defaults into `sd:/DOWNLOAD/`) with a `Range`-header resume and coalesced
  progress, through the ONE HTTP client.
- **Bluetooth** runs BLE central + HID host, `bluetooth gatt on|off` adds a
  GATT server (Device Information + a P4MiniShell status characteristic) with
  connectable advertising, and **`bluetooth chat`** adds a board-to-board
  GATT service (RX write / TX notify) so two boards talk without Wi-Fi, a
  broker or a cable.
- **RSS reader** — RSS 2.0 / Atom 1.0 / JSON Feed with conditional GET and
  Basic/Bearer auth. `rss add|remove|enable|interval|refresh|read|open|reset|
  import|export|set`; subscriptions persist in `sd:/RSS/SUBS.INI`, read state in
  `sd:/RSS/READING`, and OPML is the interchange format.
- **Apps register DOS-style, with no registry**: `assoc`/`ftype` map
  extensions to apps (`open` dispatches), `startup` runs boot apps,
  `launch <app> /setup` runs setup, and APPINFO `handles=`/`setup=`/
  `autostart=`/`alias=`/`data=`/`requires=`/`min_fw=` keys declare it all.
- **`db`** — a Palm-OS-style record store (records, categories, secret fields,
  `db /field:`/`/sort:`), with `export`/`import` to CSV/JSON/TXT/VCF/ICS and
  in-place record editing via `edit db <name> <id>` (CSV-safe, sync-stamp
  preserving).
- **`pim`** — serial CardDAV-lite sync: `pim get`/`pim put` over PIMX framing
  with uid/newer-wins merge, plus host-side `tools/pim_sync.py`
  (`pull`/`push`/`sync` against a mirror directory); `pim net pull|push|sync`
  speaks HTTP CardDAV to a collection URL.
- **`sync`** — USB-sync handshake for the future P4Sync desktop app: one
  read-only `sync.*` capability snapshot (see [roadmap.md](roadmap.md) §F),
  plus `tools/p4sync full-image` (handshake + PIM + files + apps + shot).
- **`alarm`/`cal`** — persisted events with recurrence and a background checker
  that can run a `/run:` batch file; `edit alarm <id>` edits one event as
  INI text (sync identity preserved).
- **`archive`/`backup`** — USTAR `.p4a` backups with CRC manifests.
- **`gfind`** — Palm-style global find over `db` records + alarms, plus an
  opt-in `/files` scan of text files (one shared storage search core; no index,
  always live).
- **`crypt`** — AES-256-GCM + PBKDF2 file encryption.
- **Native app SDK (`applib`)** — transcript stdout (so `myapp > out.txt`
  works), PSRAM-aware allocation, time/input/state helpers, Wi-Fi accessors,
  message publish/subscribe (`applib_msg.h` over the event service),
  and the native-app ABI (`app_register`).

### P4Sync desktop companion (host only)

P4Sync is a host-side companion, not firmware: `tools/p4sync` provides an
agent-friendly CLI and a JSON-lines bridge that reuse the **existing** USB
harness (`p4test` sessions, SDFX `sdbridge`, `pim_sync`, screenshots). No new
serial code, framing engine or firmware verb is added. The Windows 11 WPF GUI
in `apps/p4sync_gui` is a JSON client of that bridge with eleven pages (devices,
dashboard, files, screenshot, PIM, apps, shell, plan, tasks, diagnostics,
settings), SDFX
push/pull, a screenshot preview verified by PNG SHA-256/size, stale
`image.json` recovery and credentials in Windows Credential Manager. Run the
board-free gate with `python tools/p4sync_gate.py --check` (64 checks;
`--self-test` runs 25 red canaries; `--parity` 78 checks); `--mock` needs no
board and no pyserial.
The dedicated guide with capabilities, CLI examples and **screenshots of the
GUI pages** is [`p4sync.md`](p4sync.md). The `diag` command runs the p4diag
probes over the bridge and projects them on the Diagnostics page. The redesigned
bridge is split into `common.py`/`session.py` (BoardSession health
tracking)/`handlers.py`/`bridge.py`. The downloadable Windows binary
is built by `python tools/make_release.py p4sync`. Lower-level details are in
[`tools/p4sync/README.md`](tools/p4sync/README.md) and
[`apps/p4sync_gui/README.md`](apps/p4sync_gui/README.md). A mock pass is a
pre-gate, never hardware sign-off (`harness.md` §0/§2.2).

### Display, TUI, and graphics

- **`draw`** TUI verbs (box/line/fill/text/bar/table/list/window/cursor/hold/
  fullscreen/flip) over an 80-column cell grid (25 rows landscape, more in
  portrait) that maps to the live transcript region.
- **`gfx`** — an RGB565 canvas with pixel/line/rect/circle/polygon/fill/text,
  BMP load/save, 8 sprite slots (up to 64x64) for batch games with bulk
  `blitmany` formation stamps, and firmware-measured frame pacing
  (`gfx stats`: frames/min/avg/max/jitter/dropped/fps).
- **`plot`** — world-coordinate graphs (`func`/`polar`/`para`/`data`/`bar`/
  `table`) sampling `calc` expressions onto the canvas or the TUI.
- **`font`** registry (roles/sizes/fallbacks), SD TTF loading, CJK fallback,
  and **`theme`** (default/amber/ice/mono, live-switchable and persisted).
- **TUI workspace** — named panes with focus ring (`pane`), declarative widgets
  (`wig`), HUD status cells with diff rendering (`hud`), script-visible event
  multiplexer (`event`), key bindings (`key`), touch hotspots (`tap`), on-screen
  diagnostics (`trace`), and enhanced line input (`prompt`).
- **Modal layer** — typed mode frame stack (`mode`), multi-stroke keymaps with
  leader keys (`mbind`), nested blocking dialogs with return values
  (`mdialog`), mode-scoped state bags (`scope`), transition guards (`guard`),
  command palette (`palette`), event macro record/replay (`mmacro`), chord
  buffer (`pending`), per-mode statusline (`mstatus`), repeat count
  (`repeat`), cancel unwind (`cancel`), and modal text buffer (`buffer`).
- An `edit` editor for any SD text file (see [tutorial_edit.md](tutorial_edit.md)).

### Connectivity and hardware

- Hosted Wi-Fi on the C6 (default STA; SoftAP for portal and board-to-board chat) with a known-network list, `wifi scan`
  and rich `wifi status`, plus `ping`, `dns`, `httpget`, and `tcpterm`.
- An SD **HTTP file server** (`httpd`), `netstat`, and `ipconfig`.
- An MQTT **event service** (`net` verbs + `/onmsg` batch hook): one task
  owns a persistent session (plain TCP, or TLS via `net tls on`) with an SD outbox (offline
  publishes flush on reconnect) and newer-wins `$pim/...` merges.
- Hosted BLE on the C6 (scan/advertise, GATT server, BLE HID host), USB host
  MSC/HID/CDC-ACM, and C6 OTA.
- Brightness/rotation, battery, audio, status LED(s), GPIO/PWM/ADC/I2C, and
  power management (idle display-off, sleep, deep-sleep, and `shutdown`).
- Status LED(s): a single WS2812 on the EV board, or the two **independently
  addressable** keyboard LEDs on the Tab5 (`rgb 1|2 <r> <g> <b>`; LED1 = status,
  LED2 = CPU gauge by default: green/amber/red from the same CPU sample the header shows; `rgb 2 ...` overrides it until `rgb auto on`).
- **Battery:** EV = ADC divider; Tab5 = INA226 pack gauge (read-only measurement)
  with charging enabled at boot and an honest `charging`/`discharging`/`idle`/
  `full` state.
- **IMU** (`imu`): Tab5 BMI270 accel/gyro + orientation, opt-in tilt auto-rotate,
  and `IMU_*` environment variables for batch.
- **Camera** (`camera`): Tab5 SC202CS MIPI-CSI still capture to 24-bit BMP.
- `shutdown`/`poweroff`: flush, darken the LEDs, and cut board power (PMIC latch
  on the Tab5, deep sleep on the EV board).
- The on-screen keyboard auto-hides whenever **any** physical keyboard is present
  (USB HID, a connected Bluetooth HID keyboard, or the Tab5 keyboard).

A responsive status header shows Wi-Fi, battery, Bluetooth, USB, SD, memory,
CPU, and the clock, with a notification queue and adaptive refresh; the Wi-Fi
indicator color follows the connection/signal state (and stays green when
associated even if the hosted path cannot report an RSSI).

### OS subsystems & platform services

v1.6.0 adds a set of **batch-callable facades over the one existing owner** of
each capability. None introduces a second driver, decoder, renderer, dispatcher
or settings core; each reports `unavailable` honestly and sets an ERRORLEVEL
(0 success / 1 unavailable or not found / 2 usage), and every `/b` form emits
uncoloured, machine-parsable rows for pipes and scripts.

| Area | Verbs | One owner / contract |
|------|-------|----------------------|
| OS facade | `os pm\|drv\|io\|fs\|disk\|net\|mem\|sec\|ver\|pwr [/b]` | Read-only over the subsystem accessors that already exist; `/b` machine rows; explicit `unavailable`; ERRORLEVEL 0/1/2. |
| Power & sleep | `power …`, `sleep`, `deepsleep`, `shutdown` | Stale deepsleep timer disabled, wake-source leakage cleared, honest warnings; `DISPLAY_TIMEOUT` 64-bit-clamped before narrowing; pure `shell_power_clamp_idle_seconds`. |
| Audio engine | `audio mix\|sfx\|seq\|env\|gain\|meter` | One codec/playback task with a Q16 mixer, ADSR, sequencer, SFX bus and ducking; legacy `beep`/`tone`/`wavplay` verbs preserved. |
| Video | `video play <dir\|manifest> [/fps:N] [/loop] [/tui] [/b]`, `video status [/b]`, `video stop` | One `imagefile` decoder and one TUI sampler; no second decoder or player. |
| EPUB / archive | `epub …`, `archive …` | Pure EPUB nav/TOC core (duplicate-symbol link fix) and one USTAR/CRC core with machine rows. |
| 3D | `gfx3d init\|close\|status\|camera\|mesh\|draw\|rotate\|translate\|scale\|light\|mode\|project\|clear\|stats\|identity` | Q16 math (BMDS ideas re-expressed, no code copied) and all pixels through the one `gfx_surface` raster path and one DOS palette. |
| Registry | `reg [/b] list\|get\|set\|del` | Over the one `storage_ini` core with atomic writes. |
| Shared library | `lib [/b] list\|info\|load` | Shared batch/applib routines from `sd:/APPS/LIBS.INI` — **not** native dynamic linking. |
| Structured errors | `try :catch`, `finally :cleanup` | The existing trap scope stack, LIFO unwind and preserved ERRORLEVEL. |
| Window switcher | `mstack /switch NAME`, `windows switcher` | Physical Alt+Tab and a bottom-left edge-swipe cycle foreground sessions through the existing shell screen save/restore, in a DOS 100x30 CP437 overlay. |

All of it is batch-callable; see [`documentation.md`](documentation.md)
("Expanded subsystems") for the one-owner mapping and the batch/SD-app
compatibility contract, and [`SDK.md`](SDK.md) for the verb and ERRORLEVEL
conventions. These surfaces are board-free host-gated pre-gates only; the
on-board unit suite (864/0/2 both boards) and the v1.7.x hardware records
remain the authority (`harness.md` sections 0/2.2).

---

## Architecture

Dependencies flow one way:

```
main -> command -> batch -> storage -> shell -> (ansi, display, windows,
                                                header, keyboard, clock)
```

The only upward dependencies are inverted through registration tables
(`shell_command_ops_t`, `batch_command_ops_t`, `applib_*_ops_t`), so the shell
core and batch engine never include the command layer. Modal surfaces share one
runtime (`components/modal/`). All tunables live in `p4minishell_config.h`
(documented in `p4minishell_config.yaml`); board pins live in
`boards/<name>/board_config.h` (from the matching `.yaml`; default
`boards/jc1060p470c/`, with `boards/m5stack_tab5/` also shipped).

See [documentation.md](documentation.md) for the full module map and
[SDK.md](SDK.md) for how to extend the system.

---

## Hardware baseline

Two first-class board profiles ship under `boards/` (select with
`-DP4_BOARD=<name>`, default `jc1060p470c`). Both are ESP32-P4 + ESP32-C6 with
LVGL 9.6.1 (esp_lvgl_port 2.9.0), FATFS SD storage (255-char long filenames),
USB host (MSC at `/usb0` + HID keyboard/mouse + lazy CDC-ACM serial), and
ESP-IDF v5.5.7. Full bring-up checklist in [`PORTING.md`](PORTING.md).

| Component | JC1060P470C (reference) | M5Stack Tab5 |
|-----------|-------------------------|--------------|
| **Host MCU** | ESP32-P4 (rev 1, dual core) | ESP32-P4NRW32 (rev 1, dual core) |
| **Co-processor** | ESP32-C6 over ESP-Hosted SDIO 3.1.0 | ESP32-C6-MINI-1U over ESP-Hosted SDIO 3.1.0 |
| **Display** | JD9165 1024x600 MIPI-DSI, rotation 0 | 1280x720 MIPI-DSI (native 720x1280, rotation 90), runtime auto-detect ILI9881C / ST7123 / ST7121 (`BOARD_CFG_LCD_FORCE_VERSION` pins it) |
| **Touch** | GT911 via I2C (GPIO7/8) | GT911 on ILI9881C units, integrated Sitronix TDDI otherwise (INT GPIO23) |
| **Audio** | ES8311 codec via I2S + GPIO20 amp; no headphone jack | ES8388 codec + ES7210 front end via I2S (amp on IO expander, gated to the playback window only so idle is silent); 3.5 mm jack with detect (0x43 P7), speaker auto-mutes on insert (`audio output auto`); `mic level`/`mic selftest` hiss probe |
| **Battery** | ADC on GPIO53 with a 2:1 divider | INA226 pack gauge (0x41, 5 mOhm) on SYS I2C; charging enabled once at boot; `battery` shows V/A/W/state, `battery diag` dumps registers, header shows `+NN%` while charging |
| **RGB LED** | WS2812 status LED on GPIO26 | Two Tab5Keyboard RGB LEDs over I2C (`rgb 1\|2 ...`; LED1 = status, LED2 = user) |
| **Hosted SDIO** | Slot 1, 40 MHz: CLK=18 CMD=19 D0=14 D1=15 D2=16 D3=17, reset GPIO54 | Slot 1, **10 MHz**: CLK=12 CMD=13 D0=11 D1=10 D2=9 D3=8, reset GPIO15 (40 MHz crashes on assoc; first RPC retried once via transport reset) |
| **Input** | USB HID + on-screen keyboard | + Tab5Keyboard module (STM32F030, EXT I2C 0x6D, INT GPIO50); OSK auto-hides for any physical keyboard |
| **Sensors** | — | BMI270 IMU (`imu`, tilt auto-rotate, `IMU_*` vars); RX8130CE RTC; SC202CS MIPI-CSI camera (`camera init` + `camera snap <file.bmp>`, BMP stills only) |
| **Power** | `shutdown` = deep sleep | `shutdown`/`poweroff` cuts the PMIC rail (PI4IOE5V6408 P4 latch) |
| **Build it** | `idf.py -DP4_BOARD=jc1060p470c build` | `idf.py -DP4_BOARD=m5stack_tab5 build` (per-board `sdkconfig.<board>`, CI builds both) |

Other panels are supported by the vendored BSP drivers (ILI9881C, EK79007,
LT8912B); porting to a new board is documented in [`PORTING.md`](PORTING.md).

---

## Configuration

All tunable values are in `p4minishell_config.h`, grouped by subsystem. The
companion `p4minishell_config.yaml` documents each value (type, meaning,
range). Edit the header, then keep the YAML in sync. Hardware pins and display
timing live in `boards/<name>/board_config.h` / `.yaml` (default
`boards/jc1060p470c/`, selected by `-DP4_BOARD=`); build options live in
`sdkconfig` (generated — edit via `idf.py menuconfig`, the committed source
of truth is `sdkconfig.defaults`). Adding a board is documented in
[`PORTING.md`](PORTING.md).

> **Fresh checkout:** `dependencies.lock` may contain absolute paths from the
> machine that last ran the component manager. If a build complains about
> missing component paths, delete `dependencies.lock` (and
> `test/dependencies.lock`) and run `idf.py update-dependencies`, then
> re-apply the vendored patches with
> `powershell -File tools/reapply_managed_patches.ps1` (see
> `tools/README.md`). `build/`, `test/build/`, `sdkconfig`, `screenshots/`,
> `spikes/`, and `assets_out/` are all local-only and git-ignored.

---

## Documentation

| File | Purpose |
|------|---------|
| [readme.md](readme.md) | This overview and quick start |
| [web.md](web.md) | Browser tutorial: pages from SD/http(s), verbs, image formats, limits, navigation, proof reproduction |
| [tutorial_getting_started.md](tutorial_getting_started.md) | Guided first run |
| [tutorial_batch.md](tutorial_batch.md) | Write and package a batch app |
| [tutorial_native.md](tutorial_native.md) | Write a native `applib` app |
| [tutorial_edit.md](tutorial_edit.md) | Complete `edit` editor guide |
| [editor.md](editor.md) | `edit` quick reference |
| [vault.md](vault.md) | Password-manager tutorial: create/open, records, TOTP, generator, auto-lock, named vaults, encrypted export, browser CSV import/export, P4Sync backup |
| [command.md](command.md) | Complete command reference |
| [batch.md](batch.md) | Batch app language spec (loops, arrays, strings, game kit) — the single file for writing `.bat` apps |
| [architecture.md](architecture.md) | System views: context, runtime flows, concurrency, memory, power/reset domains, persistence, board layer, ADRs |
| [documentation.md](documentation.md) | Technical reference (per-module layout, boot sequence, data flow) |
| [SDK.md](SDK.md) | Integration guide for extending the system |
| [API.md](API.md) | Public module API reference |
| [ABI.md](ABI.md) | Application ABI + package trust (launch model, entry ABI, signing) |
| [roadmap.md](roadmap.md) | Feature history and future direction |
| [changelog.md](changelog.md) | Version history |
| [release.md](release.md) | Pre-public-release gate: version freeze, artifacts, verification ladder, packaging, sign-off |
| [burner.md](burner.md) | M5Stack burner (burner.m5stack.com) publishing: staging/validation, browser upload, full-erase warning, C6 step, review, credentials |
| [bugs.md](bugs.md) | Bug campaign template and known quirks |
| [ai-context.md](ai-context.md) | Working rules for AI-assisted development |
| [licence.md](licence.md) | MIT license + third-party notices |
| [SECURITY.md](SECURITY.md) | Security policy: device lock, secrets, httpd auth |
| [test/README.md](test/README.md) | Unit-test layout and how to run them |
| [harness.md](harness.md) | Full testing harness guide (unit, suites, drivers, diagnostics) |
| [tools/README.md](tools/README.md) | Host-side drivers and hardware tests |
| [p4sync.md](p4sync.md) | P4Sync user guide: capabilities, CLI/bridge usage, Windows 11 GUI with screenshots of all eleven pages |
| [tools/p4sync/README.md](tools/p4sync/README.md) | P4Sync agent CLI + JSON bridge over the existing USB harness (commands, contract, board-free gate) |
| [apps/p4sync_gui/README.md](apps/p4sync_gui/README.md) | Windows 11 / WPF desktop companion: pages, mock mode, credentials, build/tests |
| [tools/thirdparty/miniaudio/README.md](tools/thirdparty/miniaudio/README.md) | Host-only miniaudio v0.11.26 (MIT-0/public domain) used for firmware-ready WAV asset preparation |
| [tools/thirdparty/lufa/README.md](tools/thirdparty/lufa/README.md) | Host-only LUFA HID constants/checker validating our real USB descriptors; full licence notice |
| [PORTING.md](PORTING.md) | Board profiles (`boards/`) and bring-up checklist |
| [schematics.md](schematics.md) | Per-board hardware reference: pinouts, buses, power tree, expander maps |
| [docs/apps.md](docs/apps.md) | Reference app gallery: each app's distinct DOS screen and proof origin |
| [docs/native_packaging.md](docs/native_packaging.md) | Package spec: bundle layout, hybrid/native types, signed manifests (packaging spec v1.3) |
| [docs/assets/README.md](docs/assets/README.md) | Public screenshot set + capture guide |
| [apps/companion/FINDINGS.md](apps/companion/FINDINGS.md) | Companion batch-app findings log (test campaigns) |
| [assets/fonts/README.md](assets/fonts/README.md) | Vendored/pushed font payloads |
| [boards/m5stack_tab5/board_bsp/README.md](boards/m5stack_tab5/board_bsp/README.md) \| [boards/m5stack_tab5/board_bsp/API.md](boards/m5stack_tab5/board_bsp/API.md) | Vendored Tab5 BSP notes + API surface |
| [coprocessor/esp32c6_slave/README.md](coprocessor/esp32c6_slave/README.md) | C6 hosted-slave firmware project |
| [samples/whoami/README.md](samples/whoami/README.md) | Sample native app (`whoami`) |
| `apps/templates/*.MD` | Writerdeck new-file seeds (letter/note/log, pushed to `sd:/TEMPLATES/`) |

> **Screenshots:** curated public captures live in `docs/assets/` (see its
> README for the naming convention and the build-mode capture commands).
> `screenshots/` at the repo root is git-ignored test scratch, except for the
> committed DOS web proofs under `screenshots/web/` linked above.

---

## Testing

- **Unit tests:** Unity suites in `test/` run on the P4 target
  (`python tools/unit_run.py COM3`; non-zero exit on any failure).
- **Hardware suites:** `python tools/p4test_run.py COM3` runs the shared
  `tools/p4test/` framework over `tools/suites/` (smoke, storage, batch, data,
  display, editor, input/UI, connectivity, power/audio, performance, apps,
  p4sync, netsvc) and prints a PASS/FAIL table. `python tools/regression.py COM3`
  remains as the legacy host regression. The netsvc live checks need a LAN
  MQTT broker; without one they record notes, not failures.
- **Dogfooding:** `python tools/dogfood.py COM3 --minutes 15` autonomously
  drives the board like a curious user, screenshots every action, and journals
  anomalies (panics, timeouts, "BSOD" frames, heap decline).
- **Camera diagnostics:** `tools/display_glitch_watch.py` and
  `tools/led_watch.py` watch the panel and the status LED with a webcam.
- **Host pre-gates (no board, CI-enforced):** `python tools/host_gen_runner.py
  --check`, `python tools/host_unit_run.py --static/--build`,
  `python tools/host_batch_run.py --check`, `python tools/host_webapp_gate.py
  --check`, `python tools/host_browser_gate.py --check` (real renderer, 18
  fixtures), `python tools/host_browser_app_gate.py --check` (15 wiring checks),
  `python tools/host_tui_gate.py --check`,
  `python tools/host_modal_gate.py --check`, `python tools/gfx_toolkit_test.py
  --host`, `python tools/host_apps_gate.py --check` (21 apps, consolidated),
  `python tools/host_app_coverage_gate.py --check` (29 launch apps + APPLIB / 14 rendered proofs),
  `python tools/p4sync_gate.py --check` / `--self-test` (64 checks, 25 canaries;
  `--parity` 78; the Windows GUI build/tests run on a `windows-latest` job),
  the v1.7.3 diagnostics gates (`python tools/p4diag.py --self-test`,
  `python tools/host_diag_gate.py --check` / `--self-test`,
  `python tools/coverage_gate.py --check` / `--self-test`) and the `s31`–`s34`
  board suites,
  the new v1.6.0 subsystem gates `python tools/host_os_gate.py --check`,
  `host_power_gate.py --check`, `host_audio_gate.py --check`,
  `host_video_gate.py --check` and `host_engine3d_gate.py --check`,
  plus the false-green/identity gates (`green_guard.py --strict`,
  `gallery_audit.py`, `gallery_audit_selftest.py`) and the visual proof gates
  (`python tools/make_web_screenshots.py --check`,
  `python tools/visual_proof_gate.py --check` / `--self-test`).
  `python tools/host_all_gates.py` runs 104 gates / 50 canaries; a pass is never
  hardware sign-off (`harness.md` §0/§2.2); the app transcript goldens were
  re-captured on board (20/20 apps, 0 diffs).

See [bugs.md](bugs.md) for the reporting template and [ai-context.md](ai-context.md)
for the change/verification rules.

---

## License

P4MiniShell is released under the **MIT License**. See [LICENSE](LICENSE) and
[licence.md](licence.md). Third-party components (ESP-IDF, LVGL, ESP-Hosted,
FreeRTOS, lwIP, FatFs, mbedTLS, and others) remain under their own licenses;
the full list and terms are in [licence.md](licence.md).

