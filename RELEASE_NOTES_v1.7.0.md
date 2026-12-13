# P4MiniShell — v1.7.0

**Status:** version frozen at v1.7.0 on ESP-IDF v5.5.6. All v1.7 tracks are
integrated. Hardware verification on 2026-12-10..13 (COM3 JC1060P470C, COM6
M5Stack Tab5) is green: on-board Unity **863 tests, 0 failures, 2 ignored** on
each board, **three consecutive clean full `p4test` sweeps** on both boards
(F27 closed), dogfood and boot soaks clean, and the app transcript baselines
re-captured on board (appdiff 20/20). Every host pass below is a pre-gate
(`harness.md` §0/§2.2); the remaining open items are the screenshot-set
determinism gate and the project owner's screenshot sign-off.

## What is in this release

- **Toolchain:** ESP-IDF v5.5.6 in CI, tool docs, `sdkconfig*`, host tools and
  the C6 coprocessor lock file. The 5.5.5 container is no longer used.
- **Trust / false-green hardening:** `p4minishell_config.yaml` now parses and
  is checked against the C header by a new gate with red canaries; the static
  guard rejects tautological C/Unity assertions; the 8 placeholder tests were
  replaced with real assertions.
- **Browser: open any URL honestly.** The post-redirect URL is now the render
  base; MIME/charset is checked (UTF-8/Latin-1/CP1252), compressed bodies are
  refused, HTTP error pages render under a banner, zero-renderable pages fail,
  `<base href>` is honoured, external CSS/scripts are bounded, and
  `browser form <id>` uses the existing POST helper. Every open emits exactly
  12 `browser.open.*` lines. DOM/CSS fidelity is raised in the one parser:
  rel/action/method/name and srcset attributes, 96 CSS rules with at-rule
  handling, 16×8 tables with rowspan, nested lists, textarea and explicit cap
  counters.
- **Common-webpage validity proofs.** Ten synthetic, project-authored pages
  (docs, news, search, product, login, dashboard, blog, responsive gallery,
  picture card, canvas) are checked in all four independent proof layers: exact
  baselines, DOM order, palette runs, image outcomes, handler metadata, pixel
  signatures and red canaries. Eight transport-failure emission cases prove an
  honest rejection never greens.
- **Graphics beyond the flat DOS look.** Ordered dithering of RGB565 art into
  the one DOS palette for cell overlays, 8-stop gradients, Q10 alpha and
  bilinear scaled sprites all go through the one `gfx_surface` raster path;
  `gfx gradientstops|compositeq|dither`, `/smooth` and the `GFXTOOL`
  `-DEMO-RICH` leg ship with 7 new Unity cases and 59 host canaries.
- **Real JavaScript on the host.** A pure engine tier lets CI run inline scripts,
  click handlers, repeating timers and canvas rasterization through the one
  QuickJS runtime. Firmware fixes: `setInterval` repeats, one Promise `fetch`,
  document listeners fire once, and the Canvas 2D no-ops are filled.
- **PIM and palmtop apps.** Contacts/tasks on the one db store, a `pim today`
  panel merging alarms/calendar/tasks/notes, plus SHEET and CALC apps: an
  interactive spreadsheet on the one csv/calc core with `=A1+B1` recalculation
  and explicit `#CYCLE!`/`#VALUE!` cells, and a modal keypad calculator.
- **Platform hardening.** MCP sends exactly one Bearer header through the
  existing networking path; `mcp status` never prints the secret. Extended
  power-wake and USB MSC host checks are board-free; physical USB attach stays
  an explicit SKIP.
- **No more advertised no-ops in the CAS/ZIP/math surfaces.** Bounded series
  expansion and linear solving, a ZIP writer through the one ZIP core, and all
  ANSI math render node kinds are implemented. The hardware-coupled LVGL math
  path reports an honest error instead of faking output.

- Mode 13h-style 320x200x256 canvas: one indexed facade over the shipped RGB565 surface, 256-entry palette (CGA slots 0-15), dynamic board scaling, opt-in gfx vga verbs and app adapters across batch, browser, video, gfx3d, modal/image, editor, EPUB and TUI. DOS 80x25 identity is unchanged.
- Browser: responsive image selection, live browser live opt-in, PSRAM-probed caps, and 256-colour image/background/canvas presentation via the one quantiser. Live HTTPS remains a board-only proof.
- **Hardware session fixes (2026-12-10, both boards).** Wi-Fi connect (V15)
  did not reproduce after reflash: 5/5 connect cycles on COM3 and COM6. The
  chat/portal connect path no longer re-runs Wi-Fi init while the stack is
  started, the retry watchdog no longer aborts an in-progress connect, a
  second captive-portal start no longer panics (DNS task stack and leaked
  socket/task), the portal and file-sharing httpd no longer fight over port
  80, the chat AP error path restores STA mode before destroying the netif,
  `timesync` gets a 10 KB PSRAM stack when joining an AP without internet,
  and `httpget` prints HTTP error statuses. New diagnostics: `wifi hwdiag`,
  `wifi lastscan`, connect tuning (`bssid=`, `channel=`, `fast|allchan`,
  `clearfast`, `dwell=`) and a C6-side diagnostic image. COM3 boot behaviour
  is USB-Serial-JTAG line state (DTR/RTS release order), not a firmware boot
  failure.
- **Bidirectional board-to-board chat.** The chat service is split from the
  SoftAP host, the peer runs its own service, the sender advertises its IPv4
  in an `X-Chat-From` header, and the poll cursor is per instance. Verified
  on hardware (COM3 peer / COM6 host) with 9/9 checks.
- **TUI serial mirror integrity.** Batch `set` no longer echoes assignments
  into the serial mirror, and a fullscreen app's mirror now owns the
  terminal's alternate screen, so transcript output accumulates on the main
  screen and reappears on exit instead of painting over the TUI.
- **Inline-element spacing.** The HTML tokenizer trimmed every text run and
  glued inline elements together (`ESP32byEspressif`); it now trims only run
  edges and keeps one separator cell. The webapp/browser baselines and the DOS
  proof PNGs were regenerated from the real renderer and re-signed.
- **Host renderer freshness (V11).** Host renderer discovery now prefers the
  newest ELF, so a stale `host_webapp_render.elf` can no longer satisfy the
  webapp/browser/visual gates.
- **`p4test` runner.** The sweep summary unpacks the 4-field board result
  tuples; a board whose setup failed is excluded from the board-vs-board
  differential; and a boot probe swallowed by a modal hard-resets the board
  once after the third failed probe.
- **Chunked editor rebuild (V8).** Very large wrap-on documents rebuilt the
  whole view synchronously on the LVGL task and starved IDLE1 into the task
  watchdog. Rebuilds above `P4_CONFIG_EDITOR_CHUNK_ROWS` now run as bounded
  10 ms slices on a persistent timer; serial lines retry queueing; undo takes
  one snapshot per batch. Verified on both boards with zero `task_wdt`.
- **Console frame ownership (V13).** The transcript mirror wrote into framed
  binary transfers; COM6 interleave K=367 -> 0, `send`/`receive` and PIM
  transfers byte-exact. The browser confirm-close deadlock (V25) and the
  post-close view-row restore were fixed with it.
- **Hardware session fixes (2026-12-11..13).** `mpick` can open (V28, blocked
  CALC since v1.6.0 RC); the editor save no longer races an in-flight chunked
  pass into the tiny_ttf cache (V26); the Tab5 camera `isp_task` stack is
  doubled to 8 KB (V27); PIM index keys are space-safe and a missing db warns
  (V29). The USB-Serial/JTAG TX drain now verifies idle before trusting
  tx-done, and a full TX ring yields instead of spinning (V30): streaming
  captures are byte-exact at 720-744 KB/s with zero drain stalls. DOM budget
  8 MB so a real article renders (V32); blank page rows collapse (V31-class).
- **Plug-in boot (V24).** A board held silent by the ROM's USB-Serial/JTAG
  host line state is probed with one newline and reset only when silent;
  P4Sync and every boot-probing consumer auto-boot a plugged-in board.
- **Dependency discipline.** `esp_sccb_intf` is pinned to 1.0.0 in both
  manifests (lift only after an on-board camera/SCCB re-verification), and
  both lock files are normalized and stable.

## Verification so far

- `python tools/config_yaml_gate.py --check` / `--self-test`: PASS.
- `python tools/green_guard.py --strict`: 862 tests, 0 errors, 0 warnings;
  `--self-test`: PASS (17 canaries).
- `python tools/gfx_toolkit_test.py --host` / `--self-test`: PASS
  (rich-gfx compiled real-code harness, 59 canaries).
- `python tools/host_webapp_gate.py --check`: 19 fixtures / 1040 assertions;
  `--self-test`: 37 canaries.
- `python tools/host_browser_gate.py --check`: 18 real-render fixtures /
  1003 assertions / 27 static wiring checks; `--self-test`: 111 canaries.
- `python tools/host_browser_app_gate.py --check`: browser app scene + 15
  wiring checks; `--self-test`: 9 canaries.
- `python tools/host_browser_verdict_gate.py --check` / `--self-test`: PASS
  (12 lines x 2 opens, 6 canaries; compiles the real header with `-Werror`).
- `python tools/make_web_screenshots.py --check`: 12/12 PNGs;
  `python tools/visual_proof_gate.py --check`: 14 proofs, 0 defects.
- `python tools/host_js_gate.py --check` / `--self-test`: 2 fixtures / 12
  assertions, 11 canaries; `host_mcp_gate`: 39 checks / 10 canaries;
  `host_power_ext_gate`: 124 checks / 10 canaries; `host_usb_gate`: 109 checks
  / 10 canaries (physical attach SKIP); `host_pim_gate`: 18 checks / 6 canaries;
  `host_spreadsheet_gate`: 70 assertions / 15 canaries.
- `python tools/host_stubs_gate.py --check` / `--self-test`: 156 checks /
  5 canaries.
- `python tools/host_apps_gate.py --check`: 21 apps / 680 assertions /
  47 honest SKIPs; `host_app_coverage_gate.py --check`: 29 launch apps + APPLIB
  / 14 rendered proofs / 16 documented non-headless.
- `python tools/host_all_gates.py`: **94 gates, 0 failures, 44 canaries**.
- ESP-IDF 5.5.6: clean firmware/test builds for jc1060p470c and m5stack_tab5, host Unity 393/0/0, managed patches verified present after component-manager refresh. Three benign Kconfig warnings remain in vendored esp_hosted (choice without prompt); no project-code warnings.
- Host Unity lane (built and run under the local IDF install): **393 tests,
  0 failures, 0 ignored**, zero compiler warnings. CI uses the 5.5.6 container.
- `python tools/gallery_audit.py` + selftest, `harness/verify.py`: PASS.
- Host gates added to CI: config YAML, green-guard, browser, browser verdict,
  JS, MCP, power-ext, USB, PIM, spreadsheet, webapp, screenshot and visual
  proof gates plus their canaries.
- On-board Unity (2026-12-13, COM3 JC1060P470C + COM6 M5Stack Tab5):
  **863 tests, 0 failures, 2 ignored** on each board,
  `=== All tests completed ===`.
- Full `p4test` sweep (2026-12-13): **RESULT OK on both boards, no board
  differential, no slow checks** - the third consecutive clean full sweep
  (harness-classified failures do not reset the count; firmware ones do).
  `bugs.md` F27 is closed. Dogfood soak 15 min on each board: no
  high-severity anomalies. Boot soak: 20/20 clean on both boards.
- App transcript baselines: re-captured on board (appdiff 20/20, 0 diffs).
  Gallery: 16 fresh captures published through the identity audit.

## Known limitations (labelled experimental)

- **Camera is experimental.** On the Tab5 `camera init` completes (8 KB ISP
  task stack; no SCCB/I2C errors) but `camera snap` fails honestly: the
  vendor AWB computes a CCM matrix outside the sensor's hardware range. The
  reference board reports "no camera" honestly.
- **`usb msc` is experimental.** The attach-hang fix (lock released around
  enumeration) is applied but awaits confirmation with a physical stick
  (`bugs.md` V5).
- **Live TLS end-to-end** (`net tls`, `pim net`) is still limited by the bench
  topology (`bugs.md` V7); unit, refusal-path and CA-store coverage hold.
- Deferred-hardware features (captive portal, TLS `CERTS` store, BLE HID
  host, serial PIM sync, record editing) have focused-path evidence but no
  full acceptance gate.

## Explicitly not claimed

- The screenshot set determinism gate and the project owner's screenshot
  review are the last open items before sign-off; publishing waits for them.
- No hardware sign-off is claimed for the experimental items above.

## Security note

The signed native-payload path still requires
`CONFIG_ESP_SYSTEM_PMP_IDRAM_SPLIT=n` under IDF 5.5.x, leaving internal SRAM
RWX. ECDSA verification, the fixed ABI/no relocations and `.bat`-only launch
remain the mitigations. Re-check this assumption under 5.5.6 on the next board
session.
