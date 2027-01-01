# tools/

Host-side serial/screenshot/SD helpers (115200 baud). New scripts must reuse
the shared session driver instead of reimplementing serial loops.

## Port selection (all drivers)

First match wins: explicit `port=` argument, a trailing `COMx` argv token, the
`P4_PORT` environment variable, else the board resolved from `P4_BOARD` via
`tools/board_ports.py`. In this two-board workspace the reference board
(JC1060P470C) is `COM3` and the M5Stack Tab5 is `COM6`; pass the port
explicitly when both are attached. Scripts with argparse take
`--port` (same fallback chain). Opening the port is DTR-safe and does **not**
reset the board — every driver opens via `shell_session.open_port()` (DTR/RTS
pre-set low before `open()`); never open raw `serial.Serial` without it.
Anything needing a fresh boot calls `shell_session.hard_reset()` explicitly.

## Production test framework — `p4test/`

One package replaces the copy-pasted serial loops, BMPX/SDFX readers, and
ad-hoc PASS/FAIL bookkeeping. Import it; do not reimplement.

- `p4test/session.py` — `DeviceSession`: DTR-safe open, marker-synchronised
  `run()`, ANSI strip, panic detection, pushback-buffered `read_until` /
  `read_exact`, `read_binary_frame` (BMPX/SDFX).
- `p4test/asserts.py` — `Checklist` (named PASS/FAIL checks + table) and
  `SuiteResult`.
- `p4test/screenshot.py` — streaming capture + a `Bmp` pixel model
  (`px`/`region_mean`/`count_near`/`to_image`/`save_png`, `diff_ratio`).
- `p4test/sdbridge.py` — `push_file`/`push_local`/`pull_file` over the
  firmware `receive`/`send` channels (CRC-checked).
- `p4test/sdbridge_selftest.py` — board-free exercise of the receive reply
  parser (partial ACKs, split replies, a >1 MB push, CRC failure); run
  `python tools/p4test/sdbridge_selftest.py` after touching the protocol.
- `p4test/perf.py` — `parse_perf_report` (the `gfx stats`/`tui stats` line),
  `FrameStats` + smoothness score, `measure_markers`.
- `p4test/device.py` — `Device` facade (boot/run/screenshot/deploy, and the
  EXISTING destructive `factory_reset`/`format_sd` commands).
- `p4test/runner.py` + `p4test_run.py` — suite discovery and PASS/FAIL table.
- `p4test/agent.py` + `dogfood.py` — the autonomous dogfooding agent (below).

Suites live in `tools/suites/` as `sNN_*.py` exposing `NAME`, `TAGS`, and
`run(dev, ctx)`; they cover smoke, storage, batch, data, display, editor,
input/UI, connectivity, power/audio, performance, every reference app, the
P4Sync handshake (`s15_p4sync`), and the MQTT event service (`s16_netsvc`,
live checks skip cleanly without a LAN broker).

```powershell
python tools/p4test_run.py COM3                 # run every suite
python tools/p4test_run.py COM3 --list          # list suites
python tools/p4test_run.py COM3 --tag core      # subset by tag
python tools/p4test_run.py COM3 --only s05_storage,s06_batch
python tools/p4test_run.py COM3 --quick         # shorten soak/boot waits
python tools/p4test_run.py --boards COM3,COM6 --tier fast --fail-fast
# gate a feature on both boards in parallel (minutes)
python tools/p4test_run.py --boards COM3,COM6 --tier full --fail-fast --retry 1
# release gate: merged table, board differential, FLAKY quarantine
python tools/p4test_run.py --static          # host-only gates, no board
python tools/p4test_run.py COM3 --guard      # gates, then the hardware run
```

Tiers: `--tier fast` runs the per-area smoke subset for feature delivery;
`--tier full` (default) runs everything for releases. `--boards` takes COM
ports or board slugs and runs them concurrently, one thread per board, with a
single merged table plus a board-vs-board differential (a suite failing on
exactly one board is a board-specific regression). `--fail-fast` stops the
other board at the first failure; `--keep-going` runs everything.
`--retry N` re-runs a failed suite (never a panic): pass-on-retry is reported
FLAKY, fail-twice is a bug. `--baseline/--write-baseline` track per-suite
durations to catch slow-check regressions.

## Autonomous dogfooding — `dogfood.py`

A seedable policy drives the board like a curious user (help, status, files,
apps, modals, TUI/canvas animation), captures a screenshot after EVERY action,
and journals anomalies (panics, timeouts, blue "BSOD" frames, all-black
frames, static-frame streaks, heap decline) to `screenshots/dogfood/<run>/`
(a `journal.jsonl`, a `report.md`, and the PNG/BMP proofs). It is
reproducible from `--seed`.

```powershell
python tools/dogfood.py COM3 --minutes 15
python tools/dogfood.py COM3 --minutes 3 --seed 7 --out screenshots/dogfood/run7
```

## Agent navigation and test guards

These are the host-side systems behind [`AGENTS.md`](../AGENTS.md),
[`BREADCRUMBS.md`](../BREADCRUMBS.md), and the false-green gate:

- `comment_index.py` — extracts/validates the machine-readable header tags
  (`docs/comment-tags.md`) and writes `comment-index.json`. It also enforces the
  forbidden layering edges/includes and the `// AI:` sweep. `--write` refreshes
  the manifest; the default is check-only.
- `breadcrumbs.py` — builds `breadcrumbs.json` + `BREADCRUMBS.md` from the
  manifest. `--for PATH` prints one file's trail, `--layer NAME` lists a layer,
  `--write` refreshes both artifacts.
- `agent_trail.py` — per-task activity trail in `.agent/trail.jsonl`
  (git-ignored): `record`, `list`, `summary`, `show`, `export-md`, `prune`.
  `--files git` records the current `git status` set.
- `green_guard.py` — static false-green/false-positive guard for the Unity
  suite and `tools/suites/`: assertion-free tests, declared-but-never-run
  tests, missing test `CMakeLists.txt` entries, zero-check `Checklist`s, and
  tautological checks. `--strict` promotes warnings; `--json` writes a report.
  `p4test_run.py --static` runs it with the comment/breadcrumb gates.
- `gallery_audit.py` — identity gate over the committed
  `docs/assets/apps/*.png`: rejects a capture that carries the shell's
  header/prompt/keyboard chrome or duplicates another app's pixels (the defect
  that shipped shell screenshots as app images in v1.4.3). Wired into
  `tools/harness/verify.py` as the `gallery identity` gate.
- `gallery_audit_selftest.py` — red canary for that gate: synthesizes a shell
  dump and a duplicate and requires the audit to reject both (and accept a
  clean set), so a silently broken guard cannot stay green. Also wired into
  `tools/harness/verify.py`.
- `make_web_screenshots.py` — renders the twelve committed HTML proofs
  (`article`, `blog_thread`, `dashboard`, `docs_article`, `form`, `login_form`,
  `news_list`, `portal`, `product_detail`, `search_results`, `status_dashboard`,
  `wiki_esp32`) through the device's one DOM/CSS/JS engine into 1024x600
  DOS-presentation PNGs under `screenshots/web/`, with byte-identical copies in
  `docs/assets/web/`.
  `--check` verifies the committed proofs, `--update` rebuilds them and
  `--self-test` runs the red canaries. The images carry a
  `HOST PROOF - NOT A DEVICE CAPTURE` footer.
- `visual_proof_gate.py` — board-free **visual proof gate, never hardware
  sign-off**. `--check` validates committed proof PNGs using the ONE shared
  pixel model: 1024x600 RGB frame, real DOS-palette pixel share, continuous
  CP437 box borders, ink in header/body/footer bands, no LVGL default-theme
  blue blobs or empty-box glyph runs, a distinct per-screen signature and a
  byte-exact `docs/assets/web/` mirror of each web page. `--update` rewrites the
  signature manifest; `--self-test` runs nine in-memory
  canaries (blank, default-blue/shell-chrome, wrong palette, broken border,
  tofu glyph cells, a duplicate-page signature and a clean frame that must be
  accepted). `host_all_gates.py` exposes gate ids `visual` and
  `visual_canary`. See `harness.md` §2.1.
- `p4sync_gate.py` — P4Sync bridge/CLI **board-free gate, never hardware
  sign-off**: `--check` drives the real `bridge.py --mock` subprocess
  (64 checks over the JSON contract, marker/framing, incremental plan, the
  typed `diag` command and the shipped CLI composition), `--self-test` runs 24
  red canaries and `--parity` runs 76 firmware/host parity checks. It opens no
  serial port and adds no firmware; gate ids `p4sync`/`p4sync_canary` in
  `host_all_gates.py`. See [`p4sync/README.md`](p4sync/README.md) §4.
- **v1.7.3 board diagnostics** — `p4diag.py` / `p4diag/` (the "eyes": `panel`
  same-state tree-vs-panel framebuffer truth, `display`, `tui` cell/colour/
  dump/mirror-alignment conformance, `gfx` canvas conformance + ghost-free
  present, `layout` rect invariants + modal/TUI states, `soak` state
  transitions, `apps` launch/render/exit sweep over every shipped `.bat`).
  `--self-test` runs 47 red canaries; `--profile quick|full` writes
  `report.json` + `report.md` + artifacts. Drives only the sanctioned harness
  (`p4test.device.Device`, DTR-safe). Host gate: `host_diag_gate.py --check`
  (6 checks) / `--self-test` (8 canaries), gate ids
  `diag`/`diag_canary`/`coverage`/`coverage_canary`.
- `coverage_gate.py` — component coverage registry gate: every `@module`
  component must be owned by a Unity test, a host gate, a suite or a p4diag
  probe, or carry an explicit gap entry in `coverage_registry.json` (4 honest
  gaps: camera, event_bus, state_machine, tab5kbd). Fails on an unowned
  module, empty reason, unknown registry key, stale gap or empty module list;
  `--self-test` runs 9 canaries.
- `managed_versions_gate.py` — managed-component freeze/parity gate: IDF 5.5.7
  (CI container, root sdkconfigs, coprocessor lock), LVGL 9.6.1 (main/test
  manifests + vendored tree), `esp_hosted` 3.1.0 host/co-processor parity,
  exact manifest pins vs `dependencies.lock`, no stale `5.5.5`/`5.5.6`/`9.5.0`
  token in current-state sources, and `licence.md` coverage of every vendored
  `managed_components/` directory; `--self-test` runs 17 canaries.
- `setup_board.py` — per-board `CONFIG.SYS` provisioning (byte-exact
  pull/modify/push): COM3 `jc1060p470c` portrait (`ROTATE=90`), COM6
  `m5stack_tab5` landscape (`ROTATE=90`), optional theme/brightness;
  `--show`/`--check`/`--apply`; 14 self-test canaries.
- `release_cut.py` — the mechanical release ritual: `stamp [X.Y.Z]` rewrites
  every current-state version stamp (config macros/YAML, docs stamp table,
  P4Sync host constants) and inserts changelog + release-notes skeletons,
  `check` verifies the stamp table + config gate + P4Sync parity, `build`
  builds the 4 targets and fails on any project warning, `package` runs
  make_release all + SD archive + manifest + SHA verify + stale-artifact
  prune, `publish` tags/pushes/creates the GitHub release; 17 self-test
  canaries. See [`release.md`](../release.md) §1.
- `host_os_gate.py` — v1.6 board-free **`os` facade pre-gate, never hardware
  sign-off**: compiles the pure parse/format region of the shipped
  `components/command/os_commands.c` with mock accessor snapshots and checks
  14 cases / 144 assertions over `os pm|drv|io|fs|disk|net|mem|sec|ver|pwr`,
  the `/b` machine rows and the explicit `unavailable` / ERRORLEVEL contract.
  `--self-test` runs 4 red canaries. Gate ids `os`/`os_canary`.
- `host_power_gate.py` — v1.6 board-free **power/sleep pre-gate**: 300 checks
  across 4 board profiles (stale deepsleep timer, wake-source leakage, honest
  warnings, `DISPLAY_TIMEOUT` 64-bit clamp); `--self-test` runs 10 red
  canaries. Gate ids `power`/`power_canary`.
- `host_audio_gate.py` — v1.6 board-free **audio engine pre-gate**: 179 checks
  over the deterministic offline PCM of the one Q16 mixer/ADSR/sequencer/SFX/
  ducking path, plus host-only miniaudio cross-checks of the PCM baselines and
  an end-to-end asset conversion into the firmware's accepted WAV format
  (vendored in `tools/thirdparty/miniaudio`, never in firmware); `--self-test`
  runs 23 red canaries. Gate ids `audio`/`audio_canary`.
- `audio_asset_prepare.py` — v1.6 board-free **host audio asset preparation**:
  decodes WAV/MP3/FLAC with miniaudio, resamples/converts to the firmware's
  16-bit PCM mono/stereo at 22050/44100 Hz, validates the RIFF/WAVE output and
  SHA-256, and fails loudly on invalid input.
- `host_video_gate.py` — v1.6 board-free **video/EPUB/archive pre-gate**: 18
  assertions over the one `imagefile` decoder, one TUI sampler, pure EPUB
  nav/TOC core and one USTAR/CRC core; `--self-test` runs 15 red canaries. Gate
  ids `video`/`video_canary`.
- `host_engine3d_gate.py` — v1.6 board-free **3D engine pre-gate**: 4 fixtures /
  58 assertions over the Q16 math and one `gfx_surface` raster path;
  `--self-test` runs 16 red canaries. Gate ids `engine3d`/`engine3d_canary`.

`python tools/host_all_gates.py` now runs **104 gates / 50 canaries**; a pass is
a board-free pre-gate only, never hardware sign-off (`harness.md` §0/§2.2).

The p4test runner also treats a zero-assertion `Checklist`/`SuiteResult` as a
failure at run time, so a suite that asserts nothing can never report green.

## Files

- `shell_session.py` — shared USB-Serial/JTAG session driver: `Shell`
  (prompt regex, panic-marker raise), `open_port()` (DTR-safe open that does
  **not** reset the board — the line state is set before `open()`), `hard_reset()`
  (explicit esptool reboot for tools that need a fresh boot), `default_port()`
  (port resolution). Import it, do not reimplement.
- `baseline_sweep.py`, `serial_sweep.py` — canned
  bring-up sweeps (versions, TUI/draw, modals, audio, periph, SD cycle).
- `bsod_watch.py` — timestamped long serial capture for the recurrent
  display-fault hunt; the DSI-underrun "BSOD" was root-caused with it. One
holder per port.
- `display_glitch_watch.py` — camera + serial detector for the "BSOD" MIPI-DSI
  underrun: mean(blue)−mean(red) over the panel ROI (Lorgar = DirectShow index
  1, auto-scaled ROI on 1280x720), saves peak-frame JPEG proofs. Flags:
  `--calibrate`, `--preview`, `--roi`, `--index`, `--device`, `--reset`,
  `--stress` (drives `display stress on/off`). Runs on system Python (cv2).
  See `changelog.md` (0.38.2).
- `led_watch.py` — webcam verifier for the WS2812 status LED. Locates the LED by
  cycling colours, calibrates an exposure-invariant (channel-ratio) colour table,
  then checks the solids, the effects (rainbow/breath/pulse/blink), auto-status,
  the `httpd start` transient blue pulse and the boot flash. Usage:
  `python tools/led_watch.py [COMx] [--camera N]`. System Python (cv2). See
  `changelog.md` (0.38.5).
- `harness/` — one-shot host drivers, all on `shell_session` port handling:
  - Wi-Fi: `wifi_connect.py`, `wifi_connect2.py`, `wifi_connect3.py`,
    `wifi_test.py`, `test_wifi.py`, `test_wifi_cycles.py`, `wifi_dump.py`,
    `wifi_dump2.py`, `httpd_start_test.py` (all need a reachable AP; the
    SSID/password are placeholders (`<P4_WIFI_SSID>` / `<P4_WIFI_PASSWORD>`); set your own before running).
  - Screenshots: `grab_screenshot.py` (`--port/--out/--crop-transcript`,
    BMPX binary protocol), `capture_tui.py` (`--port`, TUI regression +
    goldens), `get_screenshot.py`, `save_to_sd.py` (legacy helpers).
  - Docs screenshots: `tools/capture_docs.py` drives the curated states and
    writes `docs/assets/*.png`; `tools/screenshot_gate.py --update` does the
    same and then proves the frames are reproducible, while a plain
    `screenshot_gate.py` compares a fresh capture with the committed baseline
    pixel for pixel (`tools/screenshot_masks.json` documents the two masked
    transient regions: header telemetry and the caret). A mismatch writes
    `screenshots/visual/<name>.diff.png` with the differing pixels in red.
  - Static tree checks (no hardware): `verify.py`, `final_check.py`,
    `final_verify.py` — run from the repo root.
- `apps/companion/` drivers (not here, same conventions): `deep_test.py`
  (reactive marker-driven suite, 8/8 on hardware — the reference suite),
  `db_test.py`, `alarm_test.py`, `push_sd.py`, `run_companion.py` (retired
  stub forwarding to `deep_test.py`; the pre-TUI triggers it asserted can no
  longer occur).
- `managed_patches.patch` — backup of the hand-authored `managed_components/`
  deltas (currently: LVGL `lv_async` PSRAM/lock hardening, the LVGL
  button-matrix button-area getter used by the `ui` touch verbs (declaration in
  `include/lvgl/widgets/lv_buttonmatrix.h` since 9.6 moved the public headers),
  the port
  JD9165 `swap_xy` guard, the `esp_codec_dev` duplex TX park/unpark fix, and the BSP 4.x board wiring: `boards/<name>/`
  `board_config.h` pin/timing defines (incl. the uSD `BOARD_CFG_SD_*` pin
  redirect), JD9165 panel select, audio fail-soft init, backlight
  config, touch tolerance + remap, SD slot-0 deinit + explicit-V LDO power).
  The generated 384-glyph `unscii_16` font is
  tracked in git; the reapply script restores it from HEAD when the vendored
  LVGL minor version matches (9.6 moved `LVGL_VERSION_MINOR` into
  `include/lvgl/lv_version.h`; the component-root header is now an include
  shim, and the script reads either). The 9.6 rebuild of that font emits each
  extra glyph once — the previous regeneration passed the extra ranges twice,
  so its descriptor table indexed a byte-identical second copy of all 384
  bitmaps (12 KB of redundant `.rodata`).
  Re-apply after `idf.py update-dependencies` with
  `powershell -File tools/reapply_managed_patches.ps1`
  (`-Check` for a dry run). See `changelog.md` 0.35.1/0.35.2.

## Packaging, assets, and dev tooling

- `pkg_sign.py` — ECDSA P-256 manifest keys and signatures (`keygen`, `sign`,
  `verify`); the device verifies `SIGN=<128 hex>` over the canonical manifest
  bytes (see [`ABI.md`](../ABI.md) §4).
- `make_pkg.py` — build a single-file `.PKG` ZIP bundle archive from an app
  source dir or an assembled `PKGS/<APP>/` (`--src`/`--bundle`, optional
  `--sign`). The archive mirrors the directory layout; `pkg install` unpacks it
  on the device through the ONE ZIP reader.
- `font_subset.py` — build a small CJK/English charset for font subsetting
  (GB2312 level-1/level-2 or the GBK Han range, plus ASCII/Latin-1/CJK
  punctuation/fullwidth forms and forced `--ui-strings`). Feed the result to
  `fonttools subset` or `lv_font_conv`. Adapted from ESP-Brookesia
  (`charset_filter.py`, Apache-2.0 — see [`../licence.md`](../licence.md)).
  Relative outputs go under `tools/build/` (git-ignored).
- `lvgl_image_pack.py` — pack PNG/JPEG images into LVGL v9 `.bin`
  (`RGB565A8`) plus an `imageSet` `index.json`, with an optional C header of
  `lv_image_dsc_t` descriptors (`--c-header`). The firmware needs no second
  decoder — LVGL's own image decoder consumes the `.bin`.
- `dev_mcp_server.py` — MCP dev plugin over stdio exposing this repo's host
  tools (`p4_repo_status`, `p4_newapp`, `p4_make_pkg`, `p4_sign`,
  `p4_verify_manifest`, `p4_font_subset`, `p4_image_pack`, `p4_docs_guards`,
  `p4_firmware_build`). Run `python tools/dev_mcp_server.py --list`; point an
  editor agent's MCP client at the script.
- `make_icon.py` — generate the repo icon and the firmware boot-splash asset
  (`icon/icon-512.png`, `main/assets/icon_splash.c/.h`) from the git-ignored
  `icon/icon.png` master.
- `make_sd_archive.py` - assemble the complete public SD payload
  (`release/p4minishell-sd-v1.7.0.zip`) from the same `apps/app_manifest.py`
  list plus templates, dictionaries and the DejaVu reading fonts. No invented
  files; it mirrors what the pushers deploy.
- `size_budget.py` - static DIRAM gate over the built ELF/map (fails above the
  recorded ceiling + 4 KB headroom); wired into `tools/harness/verify.py` when
  an ELF exists. Prints the measured bytes and ceiling.
- `check_assets.py` - fails when a committed UI capture (`docs/assets/apps/*.png`,
  `docs/assets/shell-idle.png`) contains LVGL's default-theme primary; a blob of
  it means a widget lost its theme style (see `harness.md`, "Visual guards").


## Focused drivers (recent)

- `bg_run.py` — shared marker-sync drain driver (`run_quiet`, `marker_done`,
  `boot`) for background/loop tests; reuses `apps/companion/deep_test.py`
  (`worker_line`) rather than reimplementing serial reading. Retired one-shot
  spikes (`spike*.py`, `bg_test*.py`, `bg_kill*.py`, `bg_crash_repro.py`,
  `bounce_*.py`, `serial_sweep2.py`, `asset_test2.py`, `match_debug.py`) were
  removed; their coverage lives in the suites.
- `perf_for_test.py`, `perf_transcript_test.py`, `clip_probe.py` — batch
  performance/correctness probes (loop output, transcript slice path).
- `tcmd_test.py`/`tcmd_shot.py`/`tcmd_debug.py` — dual-pane commander.
- `snake_test.py`/`snake_steer_test.py`/`snake_quit_test.py` — SNAKE.
- `elite_test.py`, `svc_test.py` — ELITE trader + background service/alarm.
- `asset_test.py`/`assets_verify.py`, `draw_list_test.py`,
  `table_cursor_shot.py`, `gfx_sprite_test.py` — asset/manifest + TUI/gfx verbs.
- `pkg_test.py`/`pkg_smoke.py` — packaged SD apps (`pkg` list/info/verify +
  install→run→remove round-trip; needs `apps/push_pkgs.py` first). `pkg_test.py`
  also runs a self-contained ECDSA matrix: it generates a fresh keypair,
  installs it with `pkg key install`, and asserts signed-install OK, tampered
  refusal, unsigned policy notes, `/signed` enforcement, and key cleanup.
- `pkg_sign.py` — host ECDSA P-256 manifest signer/verifier for `pkg`
  (`keygen`/`sign`/`verify`; contract in `ABI.md` §4). `apps/push_pkgs.py
  --sign KEY.pem` signs every bundle it builds.
- `gfx_toolkit_test.py` — runs `GFXTOOL.BAT`, pulls the saved BMP with
  `pull.py`, and checks pixels for the B2 primitives + text, plus the scaled
  `PHOTO.BMP` blit region (when `[M-GFXTOOL-IMG]` is emitted).
- Image support: `apps/push_assets.py` generates/pushes `PHOTO.BMP` (96x64);
  `apps/pics/PICS.BAT` demos `view`/`draw image`/`gfx image`/`image info`. Decode,
  scaled decode, fit, and scaling are unit-tested in `test_gfx.c`.
- **Screenshots capture modals too**: `grab_screenshot.py` works while a
  `dialog`/`list`/`ask`/`browse`/`view`/`image show`/`hexview` modal or the
  `edit` editor is open (the bare streaming `screenshot` is handled by the
  console-reader task because a modal blocks the worker).
- `gen_gfx_font.py` — regenerate `components/gfx/gfx_font.c` from the
  public-domain unscii-8 TTF (run only if the font/cell size changes).
- `theme_test.py` — B3 theme CLI + reboot persistence (`theme list/show/set`).
- `header_test.py` — responsive header: `header mode` switching, layout-fit
  assertions across rotations, persistence (`header mode auto /save`).
- `keyboard_test.py` — OSK page registry + `keyboard mode` command: status,
  the `keyboard.page=<name>` round-trip for every page and alias, an unknown
  page rejection, and `show`/`hide`. Pure `keyboard_mode_name/parse` are unit
  tested in `test/main/test_keyboard.c`.
- `editor_test.py` — the `edit` surface over serial: File > Open round-trip
  (unnamed buffer → `\open` → path → marker → save), the new Nav-page
  Comment/Match/Wrap/Reload verbs, and shell restoration after quit. OSK
  auto-Nav/page switching is unit-tested + screenshot-verified (the editor
  owns serial input while open, so the page cannot be queried there).
- `editor_large_test.py` — large-file `edit`: pushes a generated multi-line
  file (`push_sd.push_file`), loads it, jumps to the end, appends a marker,
  saves, and verifies the marker via `type`. Exercises the PSRAM document, the
  virtualized render window (> `editor_render_rows`), and the internal DMA
  bounce buffer used by save. `[lines]` defaults to 4000.
- `ui_touch_test.py` — exhaustive touch suite built on the firmware `ui`
  verbs (synthetic LVGL pointer indev): taps every shell keyboard key on every
  page, header indicators, input-row buttons, every editor Nav/Edit action key,
  and dialog/list buttons; `--sweep [px]` adds a full-screen coordinate sweep.
  `ui target <id>` is a semantic activation (modal panels live in the
  auto-scrolling transcript, so raw coordinate taps are racy there); `ui tap`
  remains the raw-coordinate path. `ui links` lists transcript hyperlink
  regions and `ui link <n>` activates one (same tap-confirm fire path as a
  finger; coordinates take NATIVE panel pixels for `usb mouse move`, display
  pixels for `ui tap` — read natives from sysinfo's `native W x H`).
- `completion_test.py` — shell input-area verification: the `history /search`
  filter (hit, miss, ERRORLEVEL), the debounced autosave profile in
  `HISTORY.TXT`, and the inline ghost completion driven through the OSK
  (`ui key` + the `ui state` `ghost=` field). Pure completion/search helpers
  are unit-tested in `test/main/test_completion.c` and
  `test/main/test_history_search.c`.
- `plot_test.py` — reproduces the former `PLOT.BAT` reference canvas with the
  `plot` verbs, pulls canvas BMPs with `pull.py` and checks world-coordinate
  pixels (func/axes/data/bar/point/line), plus a TUI-mode screenshot to
  `spikes/plot_tui.bmp`.
- `unit_run.py` — build-independent capture of the unit-test summaries, one
  or two ports concurrently (`unit_run.py COM3 COM6`).
- `host_unit_run.py` — the hardware-free counterpart: builds and runs the
  host subset of the same Unity sources on ESP-IDF's `linux` target, parses the
  same summaries, and (with `--static`) enforces `host_test_manifest.json`:
  every `test_*.c` included or excluded-with-reason, and the case count
  regenerated (395 cases in the v1.7 tree). The lane compiles the **real**
  batch interpreter (`batch.c`, `batch_trap.c`, `batch_dim.c`, `batch_str.c`,
  `batch_map.c`, `error_strings.c`), not a second implementation;
  `test/host/main/host_batch_bridge.c` supplies the firmware/board symbols it
  cannot link with honest "unavailable" behaviour and lives only in
  `test/host` — never in a firmware image. `host_gen_runner.py` generates
  `test/host/main/host_main.c` from that manifest (`--check` for drift). See
  `harness.md` §2.2.
- `host_webapp_gate.py` — host-only **webapp render pre-gate, never hardware
  sign-off**: renders each HTML fixture in `tools/host/fixtures/webapp/` through
  the firmware's ONE DOM/CSS/render engine via the standalone
  `tools/host/main/host_webapp_render.c` harness and compares normalised
  `tui dump /a`-style text and colour runs — plus optional PNG/BMP frames
  through `p4test.screenshot` — against committed baselines in
  `fixtures/webapp/baseline/`. The ELF is discovered under `test/host/build*`
  (no hardcoded path; `--renderer` overrides) and a POSIX ELF is routed through
  WSL on Windows. `--check` (default), `--update` rebaselines, `--self-test` is
  the red canary, `--no-png` is text-only. The v1.6 fixture set adds
  `features.html` (forms/semantics/grid/table/CSS/canvas/JS timers) and the
  functional `portal.html`/`dashboard.html`/`article.html`/`form.html` pages;
  DOS-presentation assertions (boxed frame rows, status/footer line, no
  empty-box glyphs or raw debug labels) were added to the parsed-row checks.
  Refresh the exact assertion count with `--check`. No serial port, no device;
  `apps/browser/BROWSER.BAT` (and `SHOWCASE.BAT`'s webapp panel) is the
  board-facing reference for the same `webapp` facade. See `harness.md` §2.2.
- `host_browser_gate.py` — host-only **real-execution browser pre-gate, never
  hardware sign-off**: discovers the shipped `host_webapp_render.elf`, WSL-routes
  the POSIX ELF on Windows and executes the ONE firmware DOM renderer on 15
  fixtures — `wiki_esp32.html` (H1, infobox, bright-cyan `Espressif Systems`
  anchor, `240 MHz`, both image outcomes), the four DOS showcase pages and the
  ten common-webpage pages.
  `--check` asserts 1004 exact renderer baselines plus 28 labelled STATIC
  wiring checks; `--self-test` runs 111 red canaries; `--renderer PATH` overrides
  the ELF. The wiki PNG is a first-25-rows host proof, not live HTTPS or the
  full 2000-row device page; live input and glass taps are DEVICE-ONLY. Gate ids
  `browser`/`browser_canary` in `host_all_gates.py`. See `harness.md` §2.2 and
  [`web.md`](../web.md) for the browser tutorial and proof origins.
- `host_batch_run.py` — host-only **real `.bat` fixture pre-gate, never hardware
  sign-off**: runs `tools/host/fixtures/batch/HELLO.BAT` through the real
  interpreter via the standalone `test/host/main/host_batch_run.c` ELF built by
  `test/host/main/CMakeLists.txt`. The router calls the firmware's own
  `shell_command_*` verbs with the real expander/tokenizer; it does not
  reimplement the language and does **not** run every verb — lines needing full
  `command.c` dispatch are reported as unsupported on this lane, never faked.
  `test/host/main/host_batch_bridge.c::host_batch_fs_init(root)` installs a
  host-only POSIX I/O backend through the additive `batch_io_ops_t.file_open` /
  `stat_path` hooks; `--root` or `P4_HOST_SD_ROOT` selects the fixture root
  (default `tools/host/fixtures/batch`), and a missing root fails honestly.
  `--fixture`, `--check` (default), `--update` and `--self-test` (11 canaries);
  ELFs are discovered under the repo build dirs and POSIX ELFs route through
  WSL on Windows. Both host pre-gates are
  hardware-free and never sign off a board — see `harness.md` §2.2.
- `host_tui_gate.py` — v1.6 host-only **TUI frame pre-gate**: compiles the ONE
  cell renderer (`components/tui/tui_frame.h`), the ONE ANSI palette and the
  ONE CSS colour parser with a plain C compiler, drives the scene fixtures in
  `tools/host/fixtures/tui/` and compares normalised text rows, `NNN@start-end:fg`
  colour runs and the inclusive dirty rect against `baseline/`. `--check`
  (default), `--update`, `--self-test` (red canary). No second renderer; no
  serial port; never hardware sign-off.
- `host_modal_gate.py` — v1.6 host-only **modal state-transition pre-gate**:
  generates a small C harness from `tools/host/fixtures/modal/transitions.json`,
  compiles it together with the **real** `components/modal/modal_args.c`, runs
  it natively and checks `modal.check` lines and markers for `focus`, `progress`
  and `sessions` (push/pop/suspend/resume/switch/find/focus/bounds).
  `--check`, `--fixture`, `--cc`, `--self-test`. The LVGL/FreeRTOS paint half
  stays on-target.
- `gfx_toolkit_test.py --host` — v1.6 board-free **gfx wiring/contract
  pre-gate**: checks that the exact RGB565 constants in `test/main/test_gfx.c`
  still match `tools/host/fixtures/gfx/expected.json` and that the
  `GFXAA.BAT` fixture still exercises every new gfx verb. Pixel assertions
  live in the host Unity lane; no hardware capture is claimed here.
- `make_native_payload.py build|check|selftest` — host-only builder/checker for
  the signed `NATIVE/<APP>.P4X` fixture in `tools/host/fixtures/native/`.
  `check` never maps or runs the payload; the throwaway P-256 key is test-only
  and never installed on a board (`SECURITY.md`).
- `host_apps_gate.py` — v1.7 host-only **reference-app pre-gate**: drives the
  **21 survivor apps** (20 launch apps plus the shared APPLIB library, including
  the flagship showcase) through the SAME real interpreter ELF by loading
  `host_batch_run.py` as a library (fixtures in `tools/host/fixtures/apps/`,
  exact baselines in `baseline/`). Every app carries an additive `[M-RICH-*]`
  block; all pre-existing `[M-*]` markers are preserved. Current result:
  **21 apps, 659 host assertions PASS, 47 hardware-dependent surfaces SKIP
  with a named reason (gfx/TUI/modal/webapp/native — never faked), 35 canaries**.
  The DOS-redesign pass adds per-app screen-structure assertions (panel/header
  counts, box-border rows and colour runs where available) and distinctness
  across apps; hardware surfaces still SKIP honestly. `--check` (default),
  `--update` and `--self-test`. No serial port, no
  hardware sign-off. Because the new markers intentionally change app
  transcripts, `tools/appdiff/baseline/*.transcript.txt` goldens **must be
  regenerated on a board** before hardware transcript parity can pass.
- `host_app_coverage_gate.py` — the coverage gate for the consolidated app
  suite: for every app in `host_apps_gate.py` it asserts a `tools/suites/*.py`
  driver, a dynamic dogfood path (`launch /list`), a rendered proof or an
  explicit `NON_HEADLESS` reason, and a `docs/apps.md` entry (29 launch apps +
  APPLIB / 14 rendered proofs / 16 documented non-headless, 12 canaries). Board-free
  pre-gate only.
- `host_browser_app_gate.py` — the browser app scene plus 15 static wiring
  checks (9 canaries); board-free pre-gate only.
- **App identity proofs** — `gallery_audit.py` plus `gallery_audit_selftest.py`
  (red canary) reject a shell screenshot published as an app image, and
  `appdiff.py` gates app transcript parity (pending the v1.7 board rebaseline
  above). Host-generated app proofs are labelled as such in `docs/apps.md`.
- `regression.py` — one-command host regression: one reset, then the full
  p4test suite plus the unique-coverage drivers (companion deep/db/alarm,
  package deploy/install, large-editor soak, touch sweep, TX integrity, boot
  regression), PASS/FAIL table, non-zero exit on failure. Area drivers whose
  coverage lives in the suites are not re-run. `--quick` shortens the boot
  soak. Unit tests remain a separate step (`unit_run.py COM3 COM6`).
- `wifi_bench.py` — host endpoint for the firmware `wifi throughput` command:
  runs the matching TCP/UDP peer and prints host- and device-side Mbit/s.
  Host and device must share a subnet.
- `tx_stress_test.py` — TX-pressure output-integrity guard:
  emits numbered lines while pausing reads to build backpressure and verifies
  every line arrived (guards the driver-API transcript mirror).
- `boot_regression.py` — fresh-boot regression guard, one or two ports
  concurrently: reboots N times and
  asserts no panic/assert, exactly one AUTOEXEC run, SD ready, and no
  unexpected W/E log lines (guards the deferred boot-script, header async
  ownership, and boot-warning suppression fixes).
- `audit_fixes_test.py` — hardware checks for the v1.0.0 audit fixes not
  covered elsewhere: `plot auto` refitting an inline `plot bar a,b,c` list,
  `del /s` recursing into subdirectories, and an overlong markdown pipe table
  keeping every row. Prints RESULT OK.
- `pull.py` — pull an SD file over `send` (SDFX framing).
- `pim_sync.py` — serial PIM sync over the `pim` verbs (PIMX framing):
  `pull db <name>|alarms <dir>`, `push`, and `sync` (newer-wins merge by
  UID into a mirror dir of per-`<uid>.vcf`/`<uid>.ics` files).
- `p4sync/` — P4Sync, the **host-side** desktop companion (agent CLI + JSON
  bridge) over the shared `p4test`/`sdbridge`/`pim_sync` transports. No new
  serial code, no second framing engine and **no firmware change**; the
  firmware's read-only `sync` handshake is reused as-is. Full contract:
  [`p4sync/README.md`](p4sync/README.md). Board-free verification:
  `python tools/p4sync_gate.py --check` (64 checks), `--self-test`
  (25 canaries) and `--parity` (76). The typed `diag` command runs the
  board diagnostics over the same bridge; the GUI has a Diagnostics page. The Windows WPF GUI lives in `apps/p4sync_gui/` and is a
  JSON-lines client of the bridge, not a second transport
  ([`apps/p4sync_gui/README.md`](../apps/p4sync_gui/README.md)).
- `radicale_fixture.py` — local CardDAV bench for `pim net` E2E: `serve`
  runs Radicale with a 3-contact addressbook (`/alice/contacts/`,
  alice/benchpass123, bench-only creds) + self-checks (207 + hrefs); `check`
  re-verifies a running instance. Board and PC must share a LAN (verify with
  `tcpterm <pc-ip> <port>` first; phone-hotspot NAT is isolated).
- `parse_debuglog.py` — host-side parser for `debug save` exports
  (`txt`/`csv`/`json`, auto-detected): severity summary + chronological
  table. Pull `DEBUG.LOG` with `pull.py`, then
  `python tools/parse_debuglog.py DEBUG.LOG`.
- Deploy tools: `apps/push_apps.py` (reference apps), `apps/push_assets.py`
  (PIL sprites + `.ASSETS` manifests), and `apps/push_pkgs.py` (build + push
  `PKGS/<APP>/` install bundles). `apps/push_templates.py` pushes the
  writerdeck document templates to `sd:/TEMPLATES/`. `push_fonts.py` also
  pushes the vendored reading serif (`assets/fonts/DejaVuSerif*.ttf`).
- `htmlcheck.py` — host-side validator for `markdown export` output
  (`html`/`print`/`text`): checks the standalone HTML page for doctype,
  charset, `title`, `<main>`, tag balance, and unsafe URL schemes (stdlib
  `html.parser`, no browser), the print pagination (`Page N` + form feed), and
  the plain text for stripped ANSI. Used by `tools/suites/s07_data.py`; run
  standalone as `python tools/htmlcheck.py DOC.HTML`.
- `make_release.py` — assemble the artifacts a public release ships (the
  host-side counterpart to `release.md`): `bins` merges bootloader + partition
  table + app from a build dir into one flashable image (esptool `merge_bin`),
  `srczip` archives the committed tree (`git archive`) without the refetchable
  `managed_components/` and adds `RESTORE.md`, `p4sync` publishes the
  self-contained Windows x64 GUI plus the Python CLI/bridge and its harness
  modules into `p4sync-windows-x64-v<version>.zip` (the binary uploaded to the
  GitHub release), `push <COMx>` sequences the SD pushers (companion → apps →
  assets → templates → dicts → fonts → pkgs), and `manifest` writes
  `release/SHA256SUMS`. `all` runs bins + c6 + srczip + p4sync + manifest;
  `--dry-run` on any subcommand prints the actions. `srczip` verifies that the
  P4Sync GUI source ships and rejects `bin/`/`obj/`/`build/` outputs under
  `apps/p4sync_gui/`; the `p4sync` packer similarly refuses credentials,
  private keys, `__pycache__` and build outputs in the binary bundle. It never
  flashes and never re-implements a pusher's file list.
- `newapp.py` — scaffold a native applib app component from the
  `samples/whoami/` template: `python tools/newapp.py <name>`, then follow
  the printed wiring steps (see `tutorial_native.md` §10).
- `capture_docs.py` — curated public screenshots into `docs/assets/`
  (non-destructive; see `docs/assets/README.md`).
- `capture_demos.py` - capture the GFXTOOL bounce/plot/rich demo frames
  from a board into `docs/assets/demos/` (same verb sequences as the
  `apps/gfxdemo/GFXTOOL.BAT` legs; real device renders).

### P4Sync commands (host only, no board required for `--mock`)

```powershell
python tools/p4sync --mock devices                       # port discovery via board_ports.py
python tools/p4sync --mock --json status                 # one JSON object, same schema as the bridge
python tools/p4sync --board jc1060p470c --json shell "dir /b /s /sdcard"
python tools/p4sync --port COM3 --json plan C:\sync /sdcard --dry-run
python tools/p4sync --port COM3 --json plan C:\sync /sdcard --apply
python tools/p4sync --port COM3 pull /sdcard/NOTES.TXT C:\sync\NOTES.TXT
python tools/p4sync --port COM3 verify /sdcard/NOTES.TXT --crc32 90e37ea3
python tools/p4sync --port COM3 pkg list
python tools/p4sync --port COM6 flash                            # write build-tab5 via esptool
python tools/p4sync --port COM6 vault --action backup --dir C:\vault-backup  # encrypted files only
python tools/p4sync --port COM3 --json full-image --mirror C:\sync --db demo
python tools/p4sync/bridge.py --mock                      # JSON lines on stdin/stdout for the GUI
python tools/p4sync_gate.py --check                       # gate; --self-test = red canaries
```

The CLI and the bridge share one `data` schema; both delegate every device
byte to the existing harness. Credentials stay in the OS (Windows Credential
Manager for the GUI), never in the tree. A gate pass is a board-free pre-gate,
not hardware sign-off; real-board parity still needs `p4test_run.py`. See
[`p4sync/README.md`](p4sync/README.md) and
[`apps/p4sync_gui/README.md`](../apps/p4sync_gui/README.md).
