# P4MiniShell Roadmap

> **Superseded (2026-12-30):** this was the board-free v1.7.0 release-candidate
> plan. The current, maintained roadmap is [`roadmap.md`](roadmap.md); this file
> is kept only as the historical planning record.

P4MiniShell is a **software framework for building palmtops, PDAs,
writerdecks, and similar handhelds on the ESP32-P4 + ESP32-C6**. This document
records where the project is, what must still happen before the current release
ships, and where it is going.

The application model is **batch-first**: an on-SD `.bat` file is an app, and a
native C SDK (`applib`) supplies the polished surfaces batch cannot draw. Every
app launches through a `.bat` shim; the frozen contract is [`ABI.md`](ABI.md).
See [`readme.md`](readme.md) for the feature tour, [`architecture.md`](architecture.md)
for the system views, and [`changelog.md`](changelog.md) for per-version detail.

**Status: v1.7.0 release candidate - board-free.** All v1.7 tracks are
integrated and green on the host/static pre-gates. **No hardware sign-off is
claimed for v1.7.0**; the on-board suites remain the authority
([`harness.md`](harness.md) §0/§2.2). Counts in this file are deliberately
omitted where a tool can print them: run `python tools/host_all_gates.py --list`
for the gate set, `python tools/green_guard.py` for the Unity count, and
`python tools/p4test_run.py <PORT> --list` for the hardware suites.

---

## 1. Release lines

| Line | State | Hardware |
|------|-------|----------|
| v1.7.0 | **Release candidate**, version frozen, ESP-IDF v5.5.6 | Not verified - board-free RC |
| v1.6.0 | Released (2026-11-28) | Verified - see `release.md` §8 historical record |
| v1.4.x / v1.3.x | Released | Verified in their campaigns |
| v1.0.0 | First public release (2026-09-18) | Firmware unchanged from v0.38.5 |

---

## 2. v1.7.0 - the additive expansion

### 2.1 What shipped (host-verified)

Every item below is additive; no existing feature was removed or replaced.

- **Browser transport honesty.** The post-redirect URL is the render base,
  browser-like Accept headers, compressed bodies refused, a MIME/charset gate
  (UTF-8/Latin-1/CP1252), bounded HTTP error pages, zero-renderable-cell
  failure, `<base href>`, bounded external scripts/stylesheets, and
  `browser form <id>` POST. A pure verdict header emits exactly 12
  `browser.open.*` lines. `browser live <url>` is a named board-only opt-in.
- **DOM/CSS/render fidelity.** rel/action/method/name and srcset attributes,
  96 CSS rules with at-rule handling, 16x8 tables with rowspan, nested lists,
  textarea, explicit cap counters, and one exported C1 remap table.
- **Ten synthetic common-webpage fixtures** proven in four independent layers
  (exact baselines, DOM order, palette runs, image outcomes, handler metadata,
  pixel signatures, red canaries).
- **Richer graphics on the one raster path.** Ordered dithering into the DOS
  palette, 8-stop gradients, Q10 alpha, bilinear scaled sprites;
  `gfx gradientstops|compositeq|dither`, `/smooth` and the GFXTOOL
  `-DEMO-RICH` leg.
- **Mode 13h indexed canvas.** `gfx vga` adds one 320x200 8bpp plane and one
  256-entry palette inside the one RGB565 surface; `draw vga`, `image /vga`,
  `video /vga`, `gfx3d vga`, `browser vga` share one quantiser. The 80x25 DOS
  identity is unchanged.
- **QuickJS host tier.** Real inline scripts, click handlers, repeating timers
  and canvas rasterization run in CI; firmware gains repeating `setInterval`,
  one Promise `fetch`, single-fire document listeners and the missing Canvas
  2D methods.
- **PIM completion.** Contacts/tasks on the one store, `pim today` merging
  alarm/cal/tasks/notes, and the CONTACTS/TASKS/TODAY apps.
- **Spreadsheet/calculator.** A1 references and bounded recalculation through
  the one `calc` evaluator, `#CYCLE!`/`#VALUE!` cells, SHEET and CALC apps.
- **Stub cleanup.** Bounded CAS series/linear solving, a real ZIP writer through
  the one ZIP core, all ANSI math render node kinds, and an honest
  "not implemented" LVGL math path.
- **MCP / power / USB.** One Bearer header through the existing networking
  seam; extended power-wake and USB MSC host checks; physical USB attach is an
  explicit SKIP.
- **Gfx toolkit, TUI/modal/HTML5 additions and 21 consolidated reference apps**
  from the v1.6 line continue to be exercised by the host gates.

### 2.2 What is left before v1.7.0 ships

This is the complete remaining-work list for the release. It is the merge of
`bugs.md`'s open items, `release.md`'s checklist, and the 2026-12 audit
([`docs/AUDIT_2026-12.md`](docs/AUDIT_2026-12.md)).

#### A. Release-blocking code fixes (host-reproducible)

From the audit; each fix must land with a regression test or a gate case.

| ID | Area | Issue |
|----|------|-------|
| C1 | zip | Heap overflow from unvalidated central-directory extra/comment lengths |
| C2 | cas | Serializer writes `buf[pos]` past a 1024-byte buffer |
| C3 | jsengine | `getImageData` size multiplication wraps on 32-bit |
| C4 | jsengine | `js_rss_parse` position underflow past its heap buffer |
| C5 | video | Uninitialised `gfx_surface_t` freed by `gfx_vga_init` |
| C6 | portal | Scan JSON `o` overflow -> stack OOB write/transmit |
| C7 | himem | `offset + count` overflow -> ~4 GB memset |
| H1 | ansi | `spec_buf[32]` overflow for long printf specifiers |
| H2 | portal | DNS response overflow for a 512-byte crafted query |
| H3 | netsvc | Outbox length wrap -> `memcpy` overflow in the MQTT encoder |
| H4 | epub | NULL `current_toc` dereference on a crafted NCX |
| H5 | archive | ZIP verify CRC seeded/inverted wrong; false green |
| H6 | storage | `storage_replace_file` can destroy both copies |
| H7 | shell | `debug` argv copy overflows `clean[8]` |
| H8 | tui | Scope-list `snprintf` accounting underflow |
| H9 | command | `pane add` reads `argv[6]` with an `argc < 6` guard |
| H10 | batch | `str /lower` unreachable (keyed on `'W'`) |
| H11 | batch | `dim` switch letters collide (`/pop` vs `/unshift`, `/ref` vs `/ins`) |
| H12 | batch | `map` update appends a duplicate entry |
| H13 | batch | `map /size` unreachable (keyed on `'Z'`) |
| H14 | batch | `trap` last bg slot shares foreground state |
| H15 | apps | `SET.BAT` Security menu shifted; missing `:sec_owner` label |
| H16 | command | RSS link command injection into the shell |
| H17 | chat | `chat host off` leaves SoftAP configured; handle leak |
| H18 | main | `lv_async_call` from the USB task without the LVGL port lock |
| H19 | test | Nested `UNITY_BEGIN` groups in `test_main.c` |
| M1 | storage | INI read truncation silently rewrites the tail away |
| M2 | rss | Subscription save can wipe `SUBS.INI` on a full card |
| M3 | alarm | Boot catch-up never fires (tick before init) |
| M4 | jsengine | `js call` wrapper truncated at 512 bytes; path unescaped |
| H20 | jsengine | `tui.box`/`tui.line` free the literal `"single"` when style is omitted |
| H21 | archive | USTAR extraction accepts `..\` components (zip-slip via backslash) |
| H22 | zip | inflate loop spins forever on a corrupt member (`Z_DATA_ERROR`) |
| H23 | epub | Chapter-art extraction targets an empty path and always fails |
| H24 | cas | Simplifier treats any two number leaves as equal (`2-3` -> 0) |
| H25 | markdown | CSS descendant matching is exponential on a crafted page |
| H26 | networking | Cross-domain `Set-Cookie: Domain=` accepted (cookie injection) |
| H27 | chat | Host config keeps a caller argv pointer after return (dangling SSID) |
| H28 | jsengine | Timer callbacks inherit the last eval's timeout anchor |

**Status (2026-12-09 work pass):** every row above is fixed in the working tree
except H21 (USTAR `..\` path), H23 (EPUB chapter-art temp path), H24 (CAS
simplifier equality), H25 (exponential CSS matching), H26 (cross-domain cookie
`Domain`) and H27 (chat SSID pointer), which stay open with the audit's triage
list (`docs/AUDIT_2026-12.md` §2 and §8). H10-H13 were first confirmed live on
COM3 and are now fixed and host-proven (`str /lower`, `map /size`, map update,
`dim` dispatch). The fixes are compile-verified by the host lane and the
required ESP-IDF 5.5.6 firmware build; board confirmation is still pending.

#### B. Hardware verification (both boards, COM3 + COM6)

- [ ] Firmware and `test/` build with **zero errors and zero warnings** on
      `jc1060p470c` and `m5stack_tab5` (ESP-IDF v5.5.6).
- [ ] On-board Unity suite green on both boards; refresh `test/README.md`.
- [ ] `p4test` full sweep, `regression.py`, `boot_regression`, `dogfood` soak.
- [ ] **V1** `screenshot_gate` determinism: `--update` rebaseline plus two plain
      verification passes.
- [ ] **V2** `apps_gallery` MOOD timing re-proven by a clean strict-green sweep.
- [ ] **V5/F45** USB MSC attach with a physical stick (low-power stick, serial
      captured, board stays responsive).
- [ ] **V6** `s24` stale-surface quirk (alpha reads black after a long session).
- [ ] **V8** `taskLVGL` watchdog when the editor/browser renders a 12k-14k-line
      document - root cause and fix.
- [ ] **V9** board verification of the QuickJS usable-size allocator fix.
- [ ] **C3** header state lock refactor (deferred; 96 accesses).
- [ ] **F27** two-board stability exit criterion: three clean full sweeps on
      both boards plus a dogfood soak, then close it.
- [ ] **F37/V7** live TLS E2E when a routed bench exists (`net tls`, `pim net`).
- [ ] **HW-1 (reported 2026-12-09, reproduced):** the reference board does not
      come up from cable insertion alone - COM3 arrived in the USB-Serial-JTAG
      `OKOKOK...` flood state (V12) and `shell_session.hard_reset()` (RTS hard
      reset, verified via `console_state()`) recovered it first try. Document
      the flood wedge as the power-on symptom and the reset (or power cycle) as
      the recovery in `schematics.md` and the readme; capture reset cause and
      USB current if it recurs without the flood. Related: F35 (AP brownout),
      Tab5 PMIC latch.
- [ ] Reflash both boards with the same current build before the board pass
      (COM3 and COM6 were running different Dec-8 builds, both `-dirty`).

#### C. Rebaselines and proofs

- [ ] **V3** app transcript rebaseline for the `[M-RICH-*]` lines (21 apps)
      and the new `browser.open.*` verdict lines (`tools/appdiff.py --update`
      on a board).
- [ ] **V4** Gallery and live-Wikipedia DOS-redesign recapture; P4Sync
      `full-image` board baseline.
- [ ] **V11** follow-up: the host renderer ELF freshness guard so a stale
      `host_webapp_render.elf` can never satisfy the gates again.
- [ ] `make_release.py` artifacts for both boards; SD content confirmed on a
      provisioned card.

#### D. Documentation and repository hygiene

- [ ] Sweep the drift in the audit §3 (gate/canary counts, Unity count, app
      coverage numbers, 9 vs 11 P4Sync pages, 6 vs 12 modal surfaces, silent
      transcript trim, removed refresh-rate API, `main.c` line count, 156 vs
      273 dispatch spellings, five vs seven shell TUs, SDK stack-buffer example,
      64 vs 416 env slots, batch.md cross-reference, `(v1.7.1)` stamp, dead
      `launch WEBAPP`, `docs/assets` self-link, IDF 5.5.5/5.5.6 stories,
      backslash command typos, v1.6.0 references in v1.7.0 docs, F27 status,
      P4Sync HW status, EPUB-as-future, Tab5 draw buffer, 2 MB vs 3 MB test
      partition, `s22_canvas` description, undefined config macro names).
- [ ] Fix `boards/jc1060p470c/board_config.yaml` (invalid YAML, stale
      ESP-IDF 5.5.5 and `host_version: 3.0.6`) and add a gate that parses every
      `boards/*/board_config.yaml` and checks it against `board_config.h`.
      Either write the generator the header claims, or stop claiming it.
- [ ] `python tools/dep_lock_gate.py --write` and commit the project-relative
      lock (4 absolute `/mnt/d/...` paths today).
- [ ] Align `test/main/idf_component.yml` with `main/` (LVGL 9.5.0 -> 9.6.0~1).
- [ ] Mirror the 36 missing options into `test/sdkconfig.defaults` (or document
      each deliberate difference).
- [ ] Add `nativeexec` and `selection` to the root `CMakeLists.txt`
      `EXTRA_COMPONENT_DIRS` (the documented both-projects rule).
- [ ] Delete tracked scratch files: `temp_roadmap_entry.txt`,
      `temp_roadmap_entry2.txt`, `commit_msg.txt`, `fix_editor.py`; move
      `push_fonts.py` under `tools/` and make it use `shell_session.open_port()`.
- [ ] Delete `coprocessor/esp32c6_slave/ota.bin` and the three `*.bak` files.
- [ ] Add SPDX headers to the first-party files that lack one; complete the
      `licence.md` third-party table (12 managed components missing).
- [ ] Resolve the 28 dead `P4_CONFIG_*` macros: wire `P4_CONFIG_JS_TIMEOUT_MS`
      into the engine (it hardcodes 5000), delete the "superseded" ones, and
      keep "Reserved" only with a documented owner and date.
- [ ] Add the 12 missing `@test` tags (comment_index warnings).
- [ ] Drop the stale `esp32_p4_function_ev_board.h` hunk from
      `tools/managed_patches.patch`.
- [ ] Make `fw_link` detect a stale/mismatched build directory and SKIP with a
      reason instead of reporting a link failure.
- [ ] Clean the workspace root (198 stray `*.log`, four host build dirs).

#### E. Release mechanics (`release.md`)

- [ ] Version macros, `config_version`, all doc stamps and `changelog.md`.
- [ ] `host_all_gates.py` green (count from `--list`), `green_guard --strict`,
      visual proof gates, `harness/verify.py`.
- [ ] `p4test` full + regression + boot regression green on both boards.
- [ ] F27 closure record (or explicit carry-over).
- [ ] `make_release.py bins/c6/srczip/p4sync/manifest`; SD provisioning.
- [ ] Legal/hygiene checklist; docs gate.
- [ ] Tag, publish artifacts + `SHA256SUMS`, upload the P4Sync bundle.

### 2.3 Explicitly not in v1.7.0

- No hardware feature was added or removed for the board-free candidate.
- No ABI change: `applib-1` stays; signed payloads remain opt-in.
- No second runtime, loader, renderer, event model, or package format.
- No secure-boot / flash-encryption provisioning profile.

### 2.4 Definition of done for v1.7.0

The release ships only when: every §2.2-A fix is merged with a test, both
boards build warning-free, the on-board Unity suite and the full `p4test` sweep
are green, every rebaseline in §2.2-C is committed, the documentation sweep in
§2.2-D is complete, and `release.md`'s checklist is signed off.

---

## 3. After v1.7.0 - candidate directions

Priorities are suggestions, not commitments. Anything requiring a board is
marked as such.

### A. Framework and portability

| Feature | Why | Notes |
|---------|-----|-------|
| Additional board/panel profiles | More hardware | EK79007 and LT8912B vendored; a `boards/<name>/` profile + BSP wiring is the remaining work ([`PORTING.md`](PORTING.md)) |
| One board-profile validator | Truth on disk | Parse every `board_config.yaml`, check it against `board_config.h`, and fail CI on drift (new) |
| Remaining hardware-coupled host models | PR-time coverage | `batch_expr` needs `shell_sd_begin/end`; `svc` needs `storage_ini_file_foreach`; `tui` is NO-GO (real LVGL font metrics) |
| PC/WASM simulation | Offline CI for shell/TUI/batch | Needs a HAL seam the project does not have; revisit after a board-abstraction refactor |
| Thread profiler | Better `ps`/`top` | Extend `shell_sample_cpu_percent` only; never add a second sampler |

### B. Browser and web platform

| Feature | Why | Notes |
|---------|-----|-------|
| Full live HTTPS acceptance | Prove the transport | Needs a routed bench; `browser live` is the opt-in entry |
| Tear-free partial presents | Visual quality | Stage the dirty rectangle in a back buffer and blit during VBlank (`on_vsync` callback); no full-frame refresh, no second framebuffer |
| CSS layout (flex/grid) | More real pages | Must extend the one DOM/CSS engine, never a second layout engine |
| Image/table edge cases | Real websites | Continues the one parser and the one image path |
| Browser tab docs | Consistency | Tabs are implemented; `ai-context.md` still says they are not |

### C. PDA / PIM / apps

| Feature | Why | Notes |
|---------|-----|-------|
| Secrets manager | Passwords on the go | `crypt` core + `db` secret fields behind a passcode lock |
| Emoji install from ZIP | Pack management | Today `archive extract` is the documented path; add `emoji install` + a pack picker UI |
| Expanded live PIM sync | Real PIM | CardDAV sync exists; live-server E2E still blocked by bench routing (F37) |
| More reference apps | Showcase | Keep the 21-app proof set; new apps need an APPINFO, a suite driver, and a proof |

### D. Power, connectivity, security

| Feature | Why | Notes |
|---------|-----|-------|
| Deep low-power / AON | All-day battery | Started: light-sleep wake from wired touch/keyboard, deep-sleep RTC-IO GPIO wake, camera rail off. Open: power-domain tuning, retention/AON memory, runtime PM, RTC-alarm wake (RX8130 INT not routed), GT911/JC1060 touch wake |
| WSS transport | Encrypted events | MQTTS is done over `esp_tls`; WSS remains |
| Secure boot + flash encryption | Production trust | No provisioned profile ships today; document the trade-offs first |
| Camera live preview | Classic PDA | BMP stills work; streaming frames into an LVGL canvas is not implemented |
| USB automount on arrival | Ergonomics | MSC works with a stick; automount and a broader `u:`..`x:` sweep need a board |

### E. Tooling and developer experience

| Feature | Why | Notes |
|---------|-----|-------|
| One host-gate freshness rule | Honesty | A gate must rebuild or verify its renderer ELF before trusting it (V11 follow-up) |
| One board-free runner | CI parity | `host_all_gates.py` is that runner; new gates must register there, never in a second list |
| Appdiff/golden automation | Fewer rebaselines | A board-side `appdiff --update` recipe in `release.md` |
| P4Sync desktop milestones | Host sync product | The CLI/bridge and WPF client exist; hardware parity and the board baseline are open |

---

## 4. Deferred / open gaps

| Gap | Status |
|-----|--------|
| Tear-free partial presents on the DSI panels | Deferred design is in §3-B; needs a board |
| Touch wake from sleep | Wired on Tab5 ST7123/ST7121 (GPIO23); unavailable on GT911 Tab5 units and the JC1060P470 reference (no interrupt) |
| RTC-alarm wake | RX8130CE INT not routed; deep sleep only wakes GPIO0..GPIO15 |
| USB MSC with a physical stick | Partly proven (v1.4.3 `s23_apps_usb` 9/9 on a real stick); automount and a broad file-I/O sweep remain |
| `xcopy`/`findstr` on USB | Code done; live stick I/O needs the bench |
| Pixel-exact transcript link mapping | Tap hit-testing is font-metric approximate; a span-tagged model would make every row exact |
| Camera live preview | BMP capture only |
| `s24` stale surface after long sessions | Needs a power-cycle; root cause unknown |
| Live TLS E2E | Blocked by bench topology (F37) |
| Reference board power-on from cable insertion (HW-1) | Reported 2026-12-09; expected behaviour not yet documented |

---

## 5. Not planned

| Item | Why not |
|------|---------|
| Second application-runtime model | Batch + hybrid/native is the contract, including the one opt-in signed payload launched by a `.bat` shim |
| SD/flash code execution | C apps are linked into firmware and reached through a `.bat` shim; the only exception is the signed envelope, with no ELF/relocator |
| Second display writer / windowing model | Transcript/TUI/modal/GFX surfaces are the contract |
| Native Preferences GUI | Settings stay in `CONFIG.SYS` + `config`; `SET.BAT` is the touch UI |
| Rich Text Format (RTF) | A lossy subset would mislead; Markdown + HTML cover on-device reading |
| Second emoji core, colour parser, palette, image sampler or HTML engine | Hard Rules: every capability has exactly ONE implementation |

---

## 6. History (condensed - full detail in `changelog.md`)

- **v0.1-v0.13 Foundation.** Shell on LVGL, transcript, prompt, history, OSK,
  UART bridge, header, window/display/keyboard managers, rotation, config,
  first DOS file verbs, ANSI colour, unit-test project.
- **v0.14-v0.17 Architecture and shell core.** Module split, one-way
  dependency graph, registration tables, restored DOS commands.
- **v0.18-v0.21 DOS language completeness.** Control flow, pipes,
  redirection, quoting, chaining, `set /a`, `set /p`, volume management.
- **v0.22-v0.24 Hardening, devices, editor.** Palette, crash hardening,
  recycle bin, `findstr`/`comp`/`xcopy`, task introspection, config, boot
  scripting, audio, history, HTTP server, Wi-Fi known networks, LED,
  peripherals, `edit`.
- **v0.30-v0.33 Apps, data, connectivity.** Serial transfer, ESP-Hosted,
  batch-first app model, `applib`, ABI, `db`, `alarm`.
- **v0.34-v0.38 Palmtop parity.** Full CP437 font, `calc`, TUI, gfx, plot,
  `pkg`, themes, fonts, markdown, CSV, `crypt`, INI, header, jobs, macros,
  `tcpterm`, USB serial, splash, security.
- **v1.0.0 First public release.** MIT licence, SPDX, rewritten docs.
- **v1.2.x Two boards and the batch era.** M5Stack Tab5 as a first-class
  target; `for` variants, `while`, `switch`, arrays, substrings, `!VAR!`;
  `.bat` shims, signed `PKGS`, `.FRM`/`.FLOW`; shared search core.
- **v1.4.0-v1.4.3 Browser, emoji, transparency, memory hardening.** Browser
  and MCP; PNG/JPEG through the one image path; `download`; provisioning API;
  BLE GATT server; gestures; F53 memory closure; ESP-Brookesia study.
- **v1.6.0 Additive expansion.** One signed native loader path, gfx toolkit,
  TUI frame/widgets, modal surface family, batch `func`/`for /K`/`trap /on`,
  HTML5/CSS/JS expansion, host gate ladder, 21 consolidated reference apps.
- **v1.7.0 Current candidate.** Browser transport honesty, PIM completion,
  SHEET/CALC, Mode 13h indexed canvas, QuickJS host tier, stub cleanup,
  MCP/power/USB hardening - board-free release candidate.

---

## 7. How to propose work

1. Check this file and [`bugs.md`](bugs.md) to avoid duplicate effort.
2. Read the owning module's rules in [`ai-context.md`](ai-context.md), the
   integration guide in [`SDK.md`](SDK.md), and the app contract in
   [`ABI.md`](ABI.md).
3. Follow the change and verification workflow in [`ai-context.md`](ai-context.md):
   build both projects clean, verify on hardware, update the docs and changelog.
