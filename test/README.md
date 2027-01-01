# P4MiniShell Unit Tests (firmware v1.8.1)

This directory contains the unit tests for the P4MiniShell components. They use
the Unity framework (included in ESP-IDF) and run in two places:

- **On the P4 target** - the authoritative run (`tools/unit_run.py COM3 COM6`).
- **On the host** - a hardware-free pre-gate that compiles the real interpreter
  (`test/host/`, ESP-IDF `linux` target, 402 cases). See `harness.md` 2.2 and
  section "Host suite" below.

Last recorded hardware baseline (v1.8.0, 2026-12-27): **888 tests, 0 failures,
2 ignored on both COM3 (`jc1060p470c`) and COM6 (`m5stack_tab5`)**.
The host lane generates **402 cases**; the last recorded host run was 395/0/0
(WSL2 lane, before the v1.8.0 additions). The new `test_shell_key_fifo.c` cases
are host-capable and must be run on Linux/WSL2 before quoting a host number. The current static case
count is **890** (what `tools/green_guard.py` sees in `test/main/test_*.c`:
`RUN_TEST` registrations + self-registering `TEST_CASE`s, including the v1.6
native-payload/loader, gfx toolkit, TUI frame/widget, modal and HTML/JS cases,
the v1.7.6 modal-grid and CSS-layout cases, the v1.8.0 `test_p4crypto.c`,
`test_vault.c`, shared-CSV multiline/quoted cases and `test_hid.c` HID
map/registry cases, the new HTTP cookie-expiry case and the batch `str /split`
/ `%RANDOM` regression case), and the generated host runner expects **402** cases
(`tools/host_test_manifest.json`). Refresh the hardware and host run counts with `tools/unit_run.py`
and `tools/host_unit_run.py` before quoting them as verified; the difference
between the static target count and a hardware run is cases that only compile
for the target. The runner completes cleanly with `=== All tests completed ===`
and no reboot; if the board is reset-looping, check for a newly added test that
calls an LVGL/heap path before `lv_init()`.

The suite is organised by component. Dated round-by-round detail lives in
`changelog.md`; this file documents the layout and how to run it.

## Test Structure

```
test/
  CMakeLists.txt            # Test project build configuration
  main/
    CMakeLists.txt          # Test main component (lists every test_*.c)
    test_main.c             # Test runner entry point (RUN_TEST registrations)
    test_breadcrumb.c       # breadcrumb trail formatter (pure)
    test_mcp.c              # MCP JSON-RPC request builder + client defaults
    test_shell_parser.c     # split_args, trim, text_equals, percentage parse, echo-glued detector
    test_shell_history.c    # history store/recall/password mask
    test_shell_prompt.c     # prompt template + metacharacters, session title
    test_shell_quoting.c    # quoting/escaping, chain split
    test_shell_pipeline.c   # pipe detection, redirect devices/missing targets/handle prefixes
    test_shell_abort.c      # foreground-break flag and worker-busy state
    test_shell_variables.c  # variable expansion
    test_shell_debug_log.c  # debug log buffer
    test_ansi_format.c      # ANSI format string builder + image glyph ramp
    test_storage_format.c   # size formatting, path helpers
    test_storage_volumes.c  # hexdump rows, DEBUG number parsing + guards, volume classification, MBR decode
    test_certs.c            # DER->PEM conversion (real CA cert fixture)
    test_portal.c           # portal HTML escaping
    test_pim_carddav.c      # CardDAV multistatus scan, card split, UID, URL join
    test_batch_expr.c       # set /a integer evaluator
    test_batch_control.c    # labels, on/goto parsing, for/while/switch helpers, shift parser, forf defaults
    test_macro.c            # macro recorder
    test_trap.c             # trap: install/clear, /raise, one-shot fire, ERRORLEVEL gate (4 cases)
    test_completion.c       # tab-completion and inline ghost providers
    test_history_search.c   # reverse-history search matching
    test_clock.c            # header-clock formatter
    test_calc.c             # calc float/string evaluator
    test_findstr.c          # findstr matcher
    test_comp.c             # byte compare
    test_task_sort.c        # ps/tasks/top sort comparator
    test_tmgr.c             # task-manager pool config, priority bounds/clamp, tmgr_* event names, nice parser
    test_editor.c           # editor document model + OSK map + word count
    test_keyboard.c         # keyboard/external-input state
    test_config.c           # CONFIG.SYS directive helpers
    test_applib.c           # applib runtime helpers
    test_db.c               # db record store
    test_alarm.c            # alarm parse/advance helpers
    test_modal.c            # modal option parsers
    test_himem.c            # himem size/handle parsers, CRC-32 vectors, handle bounds/quota/lock, env overlay isolation
    test_svc.c              # sync name/mutex/event semantics, service registry guards
    test_power.c            # power/idle state
    test_audio.c            # audio output-mode parse, route/amp-gate resolve, WAV params, mic stats, Goertzel
    test_serial.c           # serial framing/CRC
    test_tui.c              # TUI state, table width/parse helpers, draw hold, selftest (palette/coverage/metrics), bound cell info + v1.6 frame/dirty-rect/widget geometry/image sampler
    test_clipboard.c        # RAM clipboard
    test_history_file.c     # history file round-trip
    test_markdown.c         # markdown ANSI renderer + HTML serializer + print paginator
    test_filetype.c         # filetype registry
    test_json.c             # json validate/pretty
    test_gfx.c              # RGB565 raster + BMP (24/32-bit, top-down, scaled decode, fit) + blit + row convert + toolkit (spans/tri/poly/ellipse/fill/text, v1.6 AA/gradient/atlas/composite) + viewport (map/clip/nice-step) + frame-stats (intervals/jitter/dropped/format)
    test_native_payload.c   # native envelope parse/verdicts (magic/version/size/CRC/SHA/signature)
    test_native_exec.c      # v1.6: fixed export table, API mask, plan/inspect/launch (pure half host-testable)
    test_asset.c            # CRC-32 vectors + asset manifest parser
    test_pkg.c              # pkg APPINFO-name helper + ECDSA signature vectors + version compare + requires= parse
    test_assoc.c            # assoc extension normalize + argument split
    test_screen.c           # screen list splitter + declarative flow router
    test_gfind.c            # gfind /files pure name filter (hidden/store/ext/kinds)
    test_theme.c            # UI theme registry (lookup/selection)
    test_header.c           # header layout policy (fit/compact/yield/smaller-font)
    test_wifi_state.c       # Wi-Fi state machine
    test_csv.c              # CSV splitter + R1C1 ref substitution + field formatter
    test_bind.c             # F-key bind table (set/lookup/count/index)
    test_crypt.c            # PBKDF2 key derivation + AES-GCM envelope round-trip (unit always runs; the former s07 hardware skip is gone — crypt now passes on both boards, F23 fixed)
    test_tcpterm.c          # tcpterm target parse, escape expansion, reply sanitize
    test_netsvc.c           # MQTT codec, topic matcher, backoff, outbox framing
    test_archive.c          # USTAR core
    test_epub.c             # EPUB config, OPF/NCX parse, spine/TOC, render
    test_rss_store.c        # RSS store record editors (name/round-trip/reject/separator), read-line parse, CONFIG.SYS directives
    test_browser_cache.c    # browser PSRAM caches: image round-trip/miss/refresh/LRU/clear, page-cache no-page degradation
    test_hardware.c         # Tab5 hardware-support pure helpers
    test_sw_gcm.c           # software AES-256-GCM fallback
    test_userial.c          # userial VID:PID + line-coding parsers
    test_import.c           # vCard/iCalendar line + DATE-TIME parsers, JSON unescape
    test_pim.c              # PIM render buffer + uid mint + newer-wins + identity payload
    test_browser.c          # website renderer (DOM/CSS/images/JS hooks)
    test_cas.c              # CAS parser/simplify/diff/solve/series
    test_chat.c             # chat transport (config, inbox/log ring, sequence, send/poll/clear)
    test_error_strings.c    # error-code -> message table
    test_html.c             # HTML reader (components/markdown/html_read.c) + v1.6 semantics/forms/grid/table colspan
    test_httpget.c          # cookie jar for httpget/browser
    test_imgdec.c           # PNG/JPEG/BMP format probe, RGB565 mapping, decode caps
    test_rss_opml.c         # OPML parse: standard/extensions, sanitising, limits, write
    test_usb_hid_layout.c   # HID report-descriptor map, 16-bit axes, wheel, report IDs
    test_js_canvas.c        # Canvas 2D core: alpha, transforms, paths, text, snapshots + v1.6 gradient/shadow/rounded rects
    test_locale.c           # locale formatting (date order, 12/24h, decimals, thousands)
```

## Running Tests

From the project root:

```powershell
$env:IDF_PATH = "<path-to-esp-idf-v5.5.7>"
. $env:IDF_PATH\export.ps1
cd test
idf.py build flash
# or capture the summaries on the host (replace <COM_PORT> with your port):
python ..\tools\unit_run.py <COM_PORT>
# or both boards concurrently:
python ..\tools\unit_run.py COM3 COM6
```

> The test app drives no UI: after flashing it the display stays black and
> only the serial console speaks (Unity output). This is expected. Always
> reflash the **main** firmware from the repo root (`idf.py flash`) when you
> are done, and take a screenshot to confirm the shell UI is back.

## Host suite

The same sources also build natively with ESP-IDF's preview `linux` target
(`test/host/`), so the pure-logic cases run on the host and in CI without a
board. Coverage today is **402 generated cases** (manifest count; refresh with
`tools/host_unit_run.py`) - the leaf components with no
board dependency (`ansi`, `json`, `markdown`/`html`, `gfx`, `filetype`), the
hardware-free halves of the shell (`shell_core.c` for text/scanning/history/
abort/help, `shell_transcript.c` for the transcript model behind an optional
sink), header (`header_layout/status/notify_queue/refresh.c`), theme
(`font/theme.c`), clock (`clock_core.c`, `clock_timer.c`), and the batch layer:
the **real interpreter** (`batch.c` plus `batch_trap.c`, `batch_dim.c`,
`batch_str.c`, `batch_map.c`, `error_strings.c`) with new suites for control
flow (`test_batch_control.c`), binds (`test_bind.c`), macros (`test_macro.c`),
error strings (`test_error_strings.c`), `trap` (`test_trap.c`), variable
expansion (`test_shell_variables.c`) and pipes/redirection
(`test_shell_pipeline.c`). This is not a second implementation of the language.

```sh
cd test/host && idf.py build && ./build/p4minishell_host_tests.elf
python3 tools/host_unit_run.py            # build + run + parse (repo root)
python3 tools/host_unit_run.py --static   # manifest/orphan/case-count gates
```

`tools/host_test_manifest.json` is the single source of truth: it lists the
included test files, the excluded ones with a reason, and the expected case
count. `tools/host_gen_runner.py` generates `test/host/main/host_main.c` from it.
To add a suite, the owning component must not pull a board-only `REQUIRES`
(`shell`/`storage`/`display`/LVGL); add it to `test/host/main/CMakeLists.txt`
and the manifest, then re-run the generator. The firmware-only services the
real interpreter needs are supplied by `test/host/main/host_batch_bridge.c`,
which lives only in `test/host` and reports "unavailable" for board-only calls —
never firmware behaviour. This lane remains a pre-gate only — see
`harness.md` §2.2.

Several host-only pre-gates are separate from this Unity case count and open no
serial port:

- `tools/host_webapp_gate.py` checks the shared HTML/CSS/TUI render path against
  `tools/host/fixtures/webapp/` fixtures (`hello.html`, `features.html`) through
  `tools/host/main/host_webapp_render.c` and exact text/colour-run baselines.
- `tools/host_batch_run.py` runs the real `tools/host/fixtures/batch/HELLO.BAT`
  and `FEATURES.BAT` through the real interpreter in
  `test/host/main/host_batch_run.c` over the host-only POSIX fixture-root
  backend (`str /rev|count|pad`, `map /values|incr`, `for /K`, `func`/`return`,
  `trap /on`).
- `tools/host_tui_gate.py` compiles the one `tui_frame.h` cell renderer, the one
  ANSI palette and the one CSS colour parser over `tools/host/fixtures/tui/`
  scenes and compares dirty rects and colour runs.
- `tools/host_modal_gate.py` generates a harness from
  `tools/host/fixtures/modal/transitions.json` and links the real
  `components/modal/modal_args.c` for focus/progress/session transitions.
- `tools/gfx_toolkit_test.py --host` checks the exact RGB565 constants shared
  with `test/main/test_gfx.c` and the verb coverage of `GFXAA.BAT`.
- `tools/host_apps_gate.py --check` drives all **21 reference apps** (the
  consolidated suite, 40 → 21 with the deprecated apps migrated) through the
  same real interpreter ELF as the
  batch gate: **659 host assertions PASS, 47 hardware surfaces honestly SKIP
  (gfx/TUI/modal/webapp/native, reason named) and 35 red-canary checks**. The `[M-RICH-*]` markers are additive;
  pre-existing `[M-*]` markers are unchanged. The new transcript lines mean
  `tools/appdiff/baseline/*.transcript.txt` goldens need a board rebaseline.
- `tools/host_app_coverage_gate.py --check` is the coverage gate: for every
  gated app it asserts a `tools/suites/*.py` driver, a dynamic dogfood path, a
  rendered proof or an explicit `NON_HEADLESS` reason, and a `docs/apps.md`
  entry (29 launch apps + APPLIB / 14 rendered proofs / 16 documented non-headless, 7 canaries).
- `tools/make_native_payload.py check|selftest` verifies the signed test
  envelope in `tools/host/fixtures/native/` with a throwaway key; no bytes are
  mapped or executed, and the key is never installed on a board.
- `tools/p4sync_gate.py --check` / `--self-test` / `--parity` — P4Sync's **board-free**
  CLI/bridge gate (64 checks, 25 red canaries, 78 parity checks), including the
  typed `diag` command and `BoardSession` health. It runs the real
  `bridge.py --mock` subprocess and the shipped CLI composition over the
  **existing** `p4test`/`sdbridge`/`pim_sync` harness (JSON contract, marker
  and CRC framing, incremental plan, screenshot PNG proof and stale-manifest
  recovery). No serial port, no firmware build and no board. The companion
  WPF GUI in `apps/p4sync_gui/` builds and runs 24 console assertions on a
  `windows-latest` CI job with no NuGet packages. It is a pre-gate, never
  hardware sign-off (`harness.md` §0/§2.2). See
  [`tools/p4sync/README.md`](../tools/p4sync/README.md) and
  [`apps/p4sync_gui/README.md`](../apps/p4sync_gui/README.md).
- `tools/make_web_screenshots.py --check` regenerates/verifies the twelve
  committed DOS-style web proofs (`article`, `blog_thread`, `dashboard`,
  `docs_article`, `form`, `login_form`, `news_list`, `portal`, `product_detail`,
  `search_results`, `status_dashboard`, `wiki_esp32`) in `screenshots/web/` and
  `docs/assets/web/`; `--update` rebuilds them and `--self-test` runs the red
  canaries. `python tools/visual_proof_gate.py
  --check` then validates the committed PNGs (1024x600 frame, DOS-palette
  pixels, CP437 box borders, ink bands, no default-theme blue/empty-box runs,
  and a distinct signature per screen). Its nine `--self-test` canaries cover
  blank, default-blue/shell-chrome, wrong palette, broken border, tofu glyphs
  and a duplicate page, with a clean frame that must be accepted. The
  `host_webapp_gate.py` and `host_apps_gate.py` suites above also gained DOS
  visual-structure assertions over their parsed rows.
- `tools/host_browser_gate.py --check` executes the real renderer on 18 HTML
  fixtures (the ESP32 wiki first-screen proof, the four DOS pages and the ten
  common-webpage pages): 1004 assertions and 28 labelled STATIC wiring checks;
  `--self-test` runs 111 red canaries. The wiki PNG is the first 25 rows of a
  saved fixture, not live HTTPS or the 2000-row device page. Live input and
  glass taps remain DEVICE-ONLY. `tools/host_browser_app_gate.py --check` adds
  the browser app scene + 15 wiring checks (9 canaries).
  `python tools/host_all_gates.py` now reports **104 gates, 50 canaries**
  (`browser`/`browser_canary`, `browser_app`, `visual`/`visual_canary`,
  `p4sync`/`p4sync_canary`, the new `os`/`power`/`audio`/`video`/
  `engine3d` gates plus their canaries, and the v1.7.3 `diag`/`diag_canary`
  and `coverage`/`coverage_canary` gates included).

All of these are board-free pre-gates only — none signs off hardware, no
device capture is claimed, and the on-device suites remain authoritative
(`harness.md` §2.1/§2.2).

## False-green guard

`python ../tools/green_guard.py` rejects assertion-free Unity tests, tests that
are declared but never `RUN_TEST`-ed, test files missing from
`main/CMakeLists.txt`, and tautological host-suite checks. The p4test runner
also treats a zero-assertion `Checklist` as a failure at run time, so a vacuous
suite can never report green. Run the guard after adding a test; the release
gate does (`release.md`). See `docs/comment-tags.md` for the header tags and
`AGENTS.md` / `BREADCRUMBS.md` for the navigation map.

The committed `test/sdkconfig` is a generated file; if a test knob (e.g.
`CONFIG_LV_FONT_UNSCII_16`) silently reverts, re-check `test/sdkconfig.defaults`
and regenerate (see `bugs.md` M42). The unit image uses a custom partition
table (`test/partitions.csv`, 3 MB app) because the suite links every component
and the default 1 MB single-app partition ran out of room.

## Coverage notes

- Pure/headless logic is unit-tested; anything needing the LVGL label, SD
  card, or display (transcript flush, TUI rendering, modals, screenshot) is
  hardware-verified via the `apps/companion` drivers and `tools/`.

