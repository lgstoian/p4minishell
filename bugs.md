# P4MiniShell - Bug Log (v1.8.1 dev)

This file is the working log for bug hunting and hardware stress testing. It
was reset for the v1.2.0 campaign (the two-board release) and carried into
v1.3.0, so it reflects what is **still open**.

Fixed entries are removed at each reset (their history lives in
[`changelog.md`](changelog.md) and git).

- **Firmware:** v1.8.1 (ESP-IDF v5.5.7)
- **Boards under test (in parallel):**
  - `jc1060p470c` — ESP32-P4 Function EV Board (COM3), ESP32-C6 co-processor,
    JD9165 1024x600, GT911 touch, SD card present.
  - `m5stack_tab5` — M5Stack Tab5 (COM6), ESP32-C6 co-processor,
    ILI9881C/ST7123 720x1280, ES8388 audio, RX8130CE RTC, SD card present.

> Before you start, read the working rules in
> [`ai-context.md`](ai-context.md) and the module you are about to touch. A bug
> is only closed when the fix is verified on hardware.

## v1.8.1 campaign (2026-12-30, board-free pass)

Fixes landed before the v1.8.1 board pass. Each needs the on-board unit suite
(or the named board check) before it is closed; the code-level verification is
listed with each row.

| ID | Summary | Code verification |
|----|---------|-------------------|
| V55 | `chat host` stored the caller's argv `ssid` pointer in the instance config, and `chat status` read it after the start command returned (dangling read). The handle now owns a 32-byte SSID copy. | Compile; `chat status` on a board |
| V56 | `Set-Cookie: Domain=` was accepted for a host it did not match, allowing cross-domain cookie injection. RFC 6265 §5.3 domain-match is now enforced after normalisation (leading dot stripped). | On-target `test_cookie_rejects_malformed_headers` case added |
| V57 | Stored cookie expiry was never checked, so an expired cookie replayed forever. The send path now skips cookies whose `expires_ts` is in the past via the pure `networking_cookie_is_expired()`. | On-target `test_cookie_expiry_is_honoured` case added |
| V58 | `str /split VAR "" DEST` looped forever (`strstr(p, "")` never advances the cursor). An empty delimiter is now an explicit error with ERRORLEVEL 1. | Compile; batch fixture run pending |
| V59 | `!RANDOM(lo,hi)!` with a span over 32767 computed a zero rejection limit and looped forever (and `hi - lo + 1` could overflow). The bounded form now runs only for a sane 1..32767 span, computed in `long long`. | Compile; batch fixture run pending |
| V60 | `str /split` was keyed on `flag == 'P'`, which no switch produces (`/split` and `/sub` both start with `s`), so the split branch was unreachable and printed "unknown switch /split". Now matched by its full switch text. | On-target/host `test_batch_str_split_and_bounded_random` added; batch spot-check on COM3 |
| V61 | `%RANDOM(lo,hi)%` was rejected by `shell_expand_name_like` (it rejects parentheses), so the documented bounded form printed literally. The `RANDOM(...,...)` shape is now accepted by the name-like gate. | Same regression case; batch spot-check on COM3 |
| V62 | `screenshot`/gallery streaming BMPX captures were truncated by `13 mod 64` bytes then stalled: the stream runs on the UART console task at priority 1 while the command worker (the app) is priority 2, so the app preempted it (the console task was starved for >90 s), and the IDF USJ ISR/enable RMW race + stale `tx_idle_sem` left the ring tail undrained. Fixed: console task priority 3 (above the worker) plus a hardware-robust `shell_uart_console_tx_drain` (re-arm, yield ticks, `txfifo_flush`). | COM6 landscape gallery PASS 98/98, RESULT OK |

**Toolchain / release integrity (also this pass):**
`release_cut.py` now derives its IDF-shaped stamp patterns from one
`IDF_VERSION` constant (the old hard-coded `5.5.6` patterns made `check` red at
the v1.8.0 tag); `test/main` pins LVGL 9.6.1 (was 9.5.0); the ESP32-C6 project
is rebuilt on ESP-IDF 5.5.7 (its lock said 5.5.6) with `esp_hosted` pinned to
3.1.0; and a new board-free `tools/managed_versions_gate.py` (wired into
`host_all_gates.py`) enforces IDF 5.5.7 / LVGL 9.6.1 / `esp_hosted` 3.1.0,
manifest-vs-lock parity, stale-token absence and `licence.md` coverage.

**v1.4.3 round (2026-11-17):** firmware and `test/` build clean on both board
profiles; on-board unit suite **699/0/2 on COM3 and COM6**; host lane 285/285
(last run); fast suite tier green on both boards. Release suites: `s14_apps` 127/127,
`s19_app_features` 37/37, `s20_website` 7/7, `s21_wikipedia` 13/13,
`s22_canvas` 13/13, `s23_apps_usb` 9/9 (ADATA stick on COM6),
`s24_render_alpha` 31/31. Hardware spot-checks: colour pack emoji in the
transcript and TUI, `emoji list/check/path`, blocking `html` (command rejected
while the page is up, `q` restores the prompt), `html /no`, and a service
installed from USB listing `usb:/APPS/DSVC.BAT`.

Two real defects were found and fixed by this round (details in the changelog):
USB `APPS` discovery used the SD-only wildcard matcher, and the LVGL emoji
wrapper returned an image pointer for base-font glyphs. `s24` also documents a
pre-existing stale-surface quirk (alpha blends read black after a long session
until a power-cycle); it needs its own investigation and is not a v1.4.3
regression.

---

## Severity definitions

| Severity | Meaning |
|----------|---------|
| **CRITICAL** | Data loss, corruption, or a crash/reset on a normal path; bricking risk |
| **HIGH** | A major feature is broken or unreliable; crash reachable with specific input |
| **MEDIUM** | A feature is wrong, misleading, or fails in an edge case; no data loss |
| **LOW** | Cosmetic, documentation drift, ergonomics, or a rare flake |
| **OBSERVATION** | Not a bug; recorded so it is not "fixed" or re-reported |

---

## Fixed findings (v1.2.0 two-board campaign)

All fixed. One-line summaries; full details live in `changelog.md` and git.

| ID | Summary | Board |
|----|---------|-------|
| F1 | `about.display` hardcoded reference panel on Tab5 | Tab5 |
| F2 | Synthetic touch taps hit mirror key on rotated display | Tab5 |
| F3 | `board_ports.py` never resolved board id (harness) | both |
| F4 | Suites assumed reference board's panel/name (harness) | Tab5 |
| F5 | `power-audio` required RGB LED (harness) | Tab5 |
| F6 | Tab5 intermittent hosted-SDIO TX storm → task-WDT reboot | Tab5 |
| F7 | `receive` CRC failure during batch suite (harness) | Tab5 |
| F8 | Tab5 BSP warned SD long filenames disabled (misleading) | Tab5 |
| F9 | `deep_test.py` never reset the board (harness) | both |
| F10 | `regression.py` did not deploy package bundles (harness) | Tab5 |
| F11 | `ui_touch_test.py` hardcoded reference input-row band (harness) | Tab5 |
| F12 | Recovered first-RPC read logged as Wi-Fi warning | Tab5 |
| F13 | Tab5 shell ink reaches panel edges — deferred (cosmetic) | Tab5 |
| F14 | `visual_sweep` capture raced a log line (harness) | Tab5 |
| F15 | `visual_sweep` shared one output dir across boards (harness) | both |
| F16 | Tab5 drops lines/truncates frames under TX backpressure | Tab5 |
| F17 | Tab5 boot loop: NVS write from lwIP thread on SNTP sync | Tab5 |
| F18 | Tab5 reported bogus `charging` state | Tab5 |
| F19 | Tab5 camera first init failed / near-black frames | Tab5 |
| F20 | Tab5 battery never charged | Tab5 |
| F21 | Header Wi-Fi indicator stuck red | both |
| F22 | On-screen keyboard only hid for USB keyboards | both |
| F23 | Tab5 `crypt` fails after busy session (AES DMA descriptors) | Tab5 |
| F24 | Tab5 reports 100% "full" battery with no pack attached | Tab5 |
| F25 | Tab5 UI animation/scrolling slow and tears | Tab5 |
| F26 | Transcript per-command cost scales with session length | both |

---

## Fixed findings (v1.4.0 campaign)

### F45. Browser pages drew bottom-up and leaked `<head>` text - **FIXED, verified on hardware**

`browser_render_dom` pushed siblings first-to-last on a LIFO stack, so every
document rendered in reverse document order (the text-presence tests could not
see it). Separately, `dom_parse` only looked for `head`/`body` among the root's
direct children; a normal `<html><head>…</head><body>…</body></html>` left
`tree->body` NULL, so the renderer walked the root and printed `<title>` and
raw `<style>` CSS as page text. Siblings now push `last_child` backwards and
head/body are resolved with `dom_find_first_by_tag`. Verified by
`docs/assets/browser-website.png` (`s20_website`).

### F46. Browser CSS ruleset + DOM recursion forced a 32 KB worker - **FIXED, verified on hardware**

`browser_render_html` kept `css_ruleset_t` (64 x 448 B = ~28 KB) on the worker
stack; 32 KB then starved the boot-time SDMMC/C6 DMA allocations. The ruleset
now lives in PSRAM, DOM parse depth is capped at 64, and the worker is 28 KB.
The remaining internal budget required the SD history save to move off the
`esp_timer` task (4 KB timer stack) and a 10 KB Wi-Fi init task.

### F47. `httpget` freed an uninitialized result on early errors - **FIXED, verified on hardware**

`networking_http_request_internal` zeroed `result` after its argument checks,
so an early return (e.g. `extra_headers != NULL` with count 0) left the caller's
`networking_http_result_free()` freeing garbage (CORRUPT HEAP). Zeroing moved
before every return; `httpget` also initializes the struct and passes NULL when
there are no extra headers.

### F48. `js eval/run/call` used the subcommand as code/filename - **FIXED, verified on hardware**

The helpers indexed argv from 1 while the dispatcher passed the full argv, so
`js run file.js` opened a file named `run` and `js eval code` prefixed `eval`.
Dispatch now narrows argv. The QuickJS runtime is created on the main task and
used on the worker, so `JS_UpdateStackTop()` re-anchors the stack check before
each eval; script paths resolve through the shell path rules and an undefined
result no longer prints `undefined`.

### F49. Second I2S tone faulted when the DMA heap was fragmented - **FIXED, verified on hardware**

The managed codec reconfigures the I2S slot on every open, freeing and
reallocating the DMA descriptors; on a fragmented heap the allocation failed,
IDF left a NULL descriptor and the following enable load-faulted. Fixes:
skip an identical format reconfig and keep the cached format across close;
refuse playback with a clear message when the DMA heap is too small; tear down
both I2S channels after a failed BSP init. Managed patches are tracked in
`tools/managed_patches.patch`.

### F50. `del` stalled for tens of seconds on a nearly-full trash - **FIXED, verified on hardware**

`storage_trash_enforce_limits` deleted one victim per full directory walk and
re-read every `.meta`; a bin near the 7-day age limit made one `del` ~20 s.
Enforcement is now one `readdir`+`stat` pass, sorts by the epoch in the entry
name, and deletes the computed victims in one batch.

### F51. TUI-page screenshots showed the transcript - **FIXED, verified on hardware**

`screenshot` printed "capturing…" and flushed the transcript before taking the
snapshot; both repaint the transcript over a TUI page. The command now prints
nothing before the snapshot and skips the flush while `tui_is_active()`.

### F52. Deep batch apps overflowed the 28 KB worker - **FIXED, verified on hardware**

MOOD's `while … do call` sampler kept the while frame for the whole tick and
overflowed by ~200 B; it now uses a `goto` loop. The APPLIB probe is invoked
with `if "%P4_APP_FEATURES%"=="1" gosub …` so it costs no batch frame when
disabled. `s14_apps` is 187/187 on both boards.

## Fixed findings (2026-10-31 debug sweep)

### F54. Serial-console echoes showed `PS \>` instead of the live prompt - **FIXED, verified on the fast two-board gate**

`shell_uart_console_submit_command()` appended the static `SHELL_PROMPT`
(`PS \>`) to the transcript, while the serial console and the UI rendered the
live prompt (`PS /sdcard>`). The transcript line therefore disagreed with the
prompt, and a serial harness marker could be glued to a stale prompt (a COM6
storage-suite marker timeout). The echo now expands `shell_prompt_expand()`
into a local buffer, so all three paths show the same cwd. Verified on
COM3/COM6 (`PS /sdcard> breadcrumb /b`).

### F55. Tab5 screenshot lost its tail under two-board TX backpressure - **FIXED, verified on the fast two-board gate**

A 2.7 MB Tab5 screenshot arrived 73 bytes short in the concurrent fast gate.
The USB-Serial-JTAG writer's total budget was 10 s; a host pause while the
other board was being serviced exceeded it and the writer dropped the tail.
The budget is now 30 s (`P4_CONFIG_UART_WRITE_TOTAL_MS`), and the host
`p4test.screenshot.capture()` retries a short BMPX frame (drain + re-issue,
never Ctrl-C) before failing. Verified by the two-board fast gate (smoke +
power-audio screenshots).

### F56. Second I2S tone crashed COM3 after a DMA-descriptor failure - **FIXED, verified on hardware**

The MOOD sampler's second tone (`s14_apps`) hit a fragmented DMA heap; IDF
logged `i2s_alloc_dma_desc: allocate DMA buffer failed` and
`i2s_channel_reconfig_std_slot failed`, then `i2s_channel_enable()` load-faulted
on a NULL DMA descriptor. Two managed-codec defects combined:
`esp_codec_dev_open()` ignored the `set_fmt`/`enable` return codes, and
`check_fs_compatible()` cached the requested format before the reconfig, so the
next open skipped the reconfig and enabled the broken channel. The codec now
propagates the errors, invalidates the format cache on failure, and guards NULL
channel handles. Verified by `s14_apps` 127/127 on COM3 and `s12_power_audio`
49/45 on both boards; the managed delta is in `tools/managed_patches.patch`.

### F57. `edit` reported a misleading load failure - **FIXED, verified on hardware**

`edit CONFIG.SYS` could fail with "over the 1024 KB / 65536 line editor limit,
or an I/O error" after screenshot/display churn even though the file was 2.4 KiB
and readable. The editor's DMA bounce allocation could lose its last block while
a screenshot buffer was being freed, and every load failure (missing,
SD-not-mounted, OOM, too large, I/O) shared one message. The load path now
retries the DMA chunk once and falls back to 32 bytes (was 128), and reports the
real reason (`edit: cannot load '...' (out of memory: SD/DMA buffer)` etc.).
Verified by `s09_editor` 36/36 on both boards and a fresh
`docs/assets/editor-editing.png`.

### F58. TUI cell colours rendered with the ANSI palette order - **FIXED, verified on hardware**

`tui_flush` looked up `ansi_get_palette_color((ansi_color_index_t)cell->fg)`
while cells store **DOS** indices (0 black, 1 blue, 2 green, 3 cyan, 4 red...).
The ANSI enum is black/red/green/yellow/blue/..., so DOS 11 (bright cyan) was
painted bright yellow and DOS 12 (bright red) bright blue; the new browser CSS
colours exposed it immediately. The flush now maps through
`tui_dos_color_rgb()`. Verified by the refreshed `browser-website.png` (cyan
title, red event status, cyan table header).

## Fixed findings (2026-11-16 host lane, second round)

### F62. A final `screenshot` froze the app, then reset the board (blue panel) - **FIXED (2026-11-19)**

- **Severity:** HIGH (data loss: the board rebooted mid-app)
- **Component:** `components/command/serial_commands.c` (`screenshot` to SD),
  `apps/gfxdemo/BOUNCE.BAT`
- **Board:** `jc1060p470c` (COM3), `m5stack_tab5` (COM6)
- **Found on:** 2026-11-19, reported from a BOUNCE run: "the ball bounces for
  a while and then gets stuck a few seconds, followed by a baby blue screen
  and a reset".
- **Symptom:** a gfx app's final `screenshot` blocked for several seconds and
  then the board reset; the whole panel showed its blue field during the
  reboot. A shell `screenshot` measured 6.1 s on COM3 and 10.2 s on COM6.
- **Root cause:** the SD path converted the frame bottom-up and called
  `fwrite` once per 3 KB row (600/1280 writes). On the card's small-write
  throughput that exceeded the 5 s task watchdog (`CONFIG_ESP_TASK_WDT_PANIC`),
  so the watchdog aborted and rebooted. `BOUNCE.BAT` also fell through from
  `:end`/`endlocal` into its `:frame` body, printing `set: unexpected
  character` / `gfx: no canvas` after the done marker.
- **Fix:** stage 256 KB of converted rows per `fwrite` and yield one tick
  between chunks (the idle task is the watchdog subscriber). Measured 3.6 s
  (COM3) and 6.9 s (COM6) for a full panel, with no abort. BOUNCE now ends at
  `:eof`.
- **Verification:** three consecutive BOUNCE runs on COM3 (17.5/17.5/18.7 s)
  and one on COM6 (22.4 s) completed with no watchdog, Guru or reset; PSRAM
  free was unchanged before/after (30.95 MB).

---

### F61. Hosted-SDIO card init failed under load, then asserted in `xQueueSemaphoreTake` - **FIXED by esp_hosted 3.1.0 (2026-11-18)**

- **Severity:** HIGH (the board rebooted: a card-init error left a queue
  uncreated, and the next take asserted)
- **Component:** `managed_components/espressif__esp_hosted` (host driver and
  the ESP32-C6 coprocessor), `components/c6ota`
- **Board:** `jc1060p470c` (COM3), `m5stack_tab5` (COM6)
- **Found on:** 2026-11-17, during the v1.4.3 release matrix.
- **Symptom:** `sdmmc_host_init_slot ... returned 0x107` followed by
  `assert failed: xQueueSemaphoreTake queue.c:1709 (( pxQueue ))` and a
  reboot. The trigger was link pressure (Wi-Fi traffic plus SD writes), so it
  looked like a card or wiring problem.
- **Fix:** upstream first: `esp_hosted` 3.0.6 -> 3.1.0 on both the host and
  the C6 (the 3.0.10/3.1.0 line adds card-init retry, stream depth and RX
  staging, mempool and task-stack sizing). No local SDIO patch is carried; the
  one remaining project hunk is the log rate-limit on the credit probe, which
  is re-authored against 3.1.0 in `tools/managed_patches.patch`. Two
  integration fixes came with it: the Tab5 must select the upstream
  `CONFIG_ESP32P4_TAB5_C6_BOARD` personality (3.1.0 range-locks the SDIO pins
  per board), and `P4_CONFIG_C6OTA_TRANSFER_CHUNK` is 1200, because a
  1500-byte chunk no longer fits one vserial frame with the packed `OTAWrite`
  request (the coprocessor never answers it).
- **Verification:** 20/20 cold boots with no assert, no watchdog, no SDIO
  error and `C6 hosted firmware version: 3.1.0`; three Wi-Fi
  connect/HTTPS/SD cycles clean; `c6ota default` transferred 1,361,856 bytes
  at 1200-byte chunks and the C6 rebooted into 3.1.0.

---

### F60. `shell_fs_resolve_path()` read past an empty cwd - **FIXED (2026-11-16)**

- **Severity:** LOW (latent; only reachable before `storage_init()`)
- **Component:** `components/storage/storage_path.c` (was `storage.c`)
- **Found on:** 2026-11-16, while moving the path layer out of `storage.c` so
  the host lane could compile the batch environment.
- **Symptom:** with an empty cwd, resolution computed
  `s_shell_cwd + strlen(mount_point)`, i.e. a pointer past the cwd buffer, so
  the first resolve before mount could read out of bounds.
- **Fix:** an empty cwd is treated as the mount root. Behaviour after
  `storage_init()` is unchanged.
- **Verification:** `test_himem.c`/`test_calc.c` pass on the host lane;
  on-target `unit_run.py COM3 COM6` 633/0/2 and the fast tier are green.

---


## Fixed findings (2026-11-11 host-unit lane)

### F42. `hard_reset()` over USB-Serial-JTAG did not reboot this board - **FIXED (2026-11-11)**

- **Severity:** MEDIUM (harness confusion, not a firmware fault)
- **Component:** harness (`tools/shell_session.py::hard_reset`) vs board
  (COM3 reference)
- **Found on:** 2026-10-11, task-manager debugging: repeated "fresh boot"
  probes ran on stale state (an ancient suspended pool job haunted a full
  day of debugging); a `reboot_check.py` showing zero boot bytes proved
  `hard_reset()` never reset.
- **Symptom:** `hard_reset()` returned normally but no ROM boot text
  followed; pool slots, SD state and uptime all survived. Only the serial
  `reboot` verb (or a real power cycle) reset.
- **Root cause:** USB-Serial-JTAG has no DTR reset line; the DTR/RTS ritual
  only affects classic USB-serial bridges. Pre-setting DTR/RTS low prevents
  reset-on-open, but cannot trigger one.
- **Fix:** `hard_reset()` now resets with `esptool --after watchdog_reset`,
  which starts the image reliably on these boards. Before the change the
  discipline was: any "fresh boot" claim must show boot text, otherwise
  assume stale state.
- **Verification:** `unit_run.py COM3 COM6` no longer produces the spurious
  cold-start misses; both boards report `=== All tests completed ===`
  633/0/2 after a watchdog reset. First hit during the host-lane work, when
  both boards sat in ROM download mode after flashing.

### F59. `history /load` stored whitespace-only lines as entries - **FIXED (2026-11-11)**

- **Severity:** LOW (cosmetic history pollution; no data loss)
- **Component:** `components/shell/shell_core.c` (`shell_history_load_lines`)
- **Found on:** 2026-11-11, by the host unit-test lane: `test_history_file.c`
  runs on the host (where `tmpfile()` works) and reported `Expected 2 Was 4`.
  The same cases are IGNORED on ESP-IDF, so the target suite never saw it.
- **Symptom:** loading a history file containing a blank or whitespace-only
  line added an empty entry to the recall ring.
- **Root cause:** the loop called `shell_trim(line);` and discarded the
  returned pointer. `shell_trim()` skips leading whitespace by advancing the
  pointer, so the buffer's first byte stayed a space and the `line[0] == '\0'`
  skip never fired.
- **Fix:** keep the allocation pointer for `free()` and test/use the trimmed
  view (`const char *trimmed = shell_trim(line);`). Assigning the result back
  to `line` would have freed an interior pointer.
- **Verification:** `test_history_file.c` 3/3 on the host; on-target
  `unit_run.py COM3 COM6` 633/0/2 (the two `tmpfile()` cases remain IGNORED).

---


## Findings (v1.7.x campaign - all closed as of v1.7.3)

The v1.6.0 hardware record closed its four blockers; the v1.7.0-v1.7.3 campaigns
closed the remaining verification gaps and the v1.7.3 diagnostics/renderer
findings. Every row below is in a closed state; the v1.7.3 rows (V34-V37) and
the audit 2.4 burn-down are recorded before the V12 addendum.

| ID | Finding | Status |
|----|---------|--------|
| V1 | `screenshot_gate` determinism | FIXED 2026-12-14 - `--update` completed (`determinism: OK`) + two plain passes green (af0e7e82) |
| V2 | `apps_gallery` MOOD timing budget | FIXED - re-proven by three consecutive clean full sweeps (2026-12-13) |
| V3 | App transcript rebaseline | FIXED - 20/20 appdiff baselines re-captured on board (c284b9b7, 62b7a71e) |
| V4 | Gallery/live-Wikipedia DOS-redesign recapture, P4Sync `full-image` board baseline | FIXED - gallery re-published through the identity audit (e2834157); live Wikipedia passed in the live sweeps; `full-image` board baseline CLEAN on COM3 (2026-12-14) after the empty-store PIMX and prompt-glue host fixes |
| V5 | F45 USB MSC attach hang | FIXED - confirmed with a physical 28.9 GiB stick on COM6 (2026-12-14): attach, mount, dir, write, read, delete all work and the board stays responsive; `usb msc` can drop the experimental label in v1.7.2 |
| V6 | s24 stale-surface quirk (alpha reads black after long sessions until power-cycle) | NOT REPRODUCIBLE in a targeted run (s24 PASS 2026-12-14); it needs a multi-hour session to appear - workaround stays: power-cycle. Reopen with a fresh repro. |
| V7 | Live TLS E2E (`net tls`, `pim net`) | NOT A FIRMWARE ISSUE - bench topology (F37) has no reachable TLS endpoint; unit, refusal-path and CA-store-live coverage hold, and the local amqtt+Radicale fixture is ready for a full-route bench |
| V8 | `taskLVGL` watchdog (CPU 1 starves) while the editor/browser renders a very large document (12k-14k lines); reproduced on COM3, needs a root-cause fix | FIXED - hardware-verified: wrap-on + mid-pass serial line, zero task_wdt on both boards |
| V9 | `CORRUPT HEAP: Bad tail` in QuickJS while the browser evaluates a live page's script - **root-caused off-board and fixed** | FIXED - verified by the green browser suites and sweeps (2026-12-13) |
| V10 | `task_wdt` (IDLE0 starved) during the on-board Unity suite: `p4heap`'s tagged-block registry was a flat array, so freeing a 65k-line editor document was O(n^2) (68.6 s measured) | FIXED |
| V11 | The host `webapp`/`browser`/`web_screens` gates silently ran a stale `host_webapp_render.elf`, so a real baseline drift went unnoticed for a day | FIXED (rebaselined) - the freshness guard also landed (newest-ELF discovery) |
| V12 | COM3 floods `OKOKOK...` (~512 KB/s) after a **watchdog** reset, hanging every console read; the harness's `hard_reset` used that reset flavour - **fixed** (RTS reset + `console_state()` verification) | FIXED |
| V13 | Screenshot while the browser app modal is open desyncs the console stream (raw BMPX bytes, then silence); `s20_website` cannot finish | FIXED - the "board answers nothing" tail was the V25 confirm-close deadlock; `s20_website` completes 12/12 on both boards |
| V14 | `s25_apps_gallery` CALC drive missed `[M-SHEET-CALC-CLOSE]` | FIXED - s25_apps_gallery PASS on COM6 (2026-12-14); the V28 `mpick` fix and the modal-arm harness corrections closed the race |
| V31 | s14 `_modules` + `_companion_deep` (27 checks, both boards, deterministic): menu keys sent on fixed sleeps race the 3-6 s menu draw, so they queue for the busy worker and every later `launch` is dropped by the still-open `list` - a whole-section cascade | FIXED - harness protocol; verified both boards |
| V32 | s21 live leg failed on both boards once the bench had Wi-Fi: the DOM byte budget (4 MB ≈ 673 nodes at ~6.2 KB/node) exhausted mid-table-of-contents, so a real article's body never entered the DOM and `live HTTPS full render` failed | FIXED - `P4_CONFIG_DOM_ARENA_LIMIT_BYTES` 4 MB → 8 MB; live leg 17/17 both boards |
| V15 | Wi-Fi `esp_wifi_connect()` always fails with reason **201 NO_AP_FOUND**, even for an open SoftAP hosted by the sibling board, while `wifi scan` lists every AP | NOT REPRODUCIBLE 2026-12-10 - both boards connect 5/5 after reflash; diagnostics in place |
| V16 | `chat peer` (and any `networking_wifi_connect_to`) re-ran Wi-Fi runtime init while already started: `esp_wifi_init()` failed `ESP_ERR_INVALID_STATE` and wedged Wi-Fi into `failed` | FIXED - verified on COM3 |
| V17 | The retry watchdog called `esp_wifi_disconnect()` unconditionally before every connect, aborting each in-progress attempt (only reason 8 ever surfaced, the real auth failure never did) | FIXED - disconnect only tears down a live association |
| V18 | A second captive-portal start panicked with a stack-protection fault in `dns_srv` (3 KB stack overflow), after the first stop leaked its UDP socket and a task that returned without self-deleting | FIXED - 2 portal cycles verified, no panic |
| V19 | Portal HTTP server could not bind port 80 while the file-sharing httpd ran (portal claimed active, served nothing); the chat AP error path then destroyed the AP netif while still in APSTA, panicking in `esp_netif_set_mac_api` | FIXED - file server parked/restored, STA mode restored before netif destroy |
| V20 | `timesync` task stack overflowed (6 KB) inside newlib `vfprintf` when the station joined an AP without internet access | FIXED - 10 KB PSRAM stack |
| V21 | `httpget` printed nothing on an HTTP error status (e.g. 401) - only ERRORLEVEL changed | FIXED - status/error is printed |
| V22 | Chat was one-way by construction: the peer board never ran a chat service (`chat send`/`poll` always `ESP_ERR_INVALID_STATE`) and the host could not learn the peer's IP, so it could not reply either | FIXED - bidirectional chat verified on hardware (9/9 checks) |
| V24 | COM3 does not boot on USB plug-in | RESOLVED via V33 - the "hold" was the GDB-stub console flood; cold power-on boots normally after the fix (verified 2026-12-14). Host-side auto-boot (`ensure_booted`) also landed |
| V33 | COM3 black panel after the plug-in boot | FIXED 2026-12-14 (shipped in v1.7.1) - the runtime GDB stub config turned cold power-on into the console flood; verified by a cold power-on |
| V34 | GFX ghosting / panel streaks: `gfx show` smear under the new board rotations (the bounce ghosting and leftover trails) | FIXED 2026-12-14 (v1.7.3) - direct VSYNC partial-present staging now refuses rotated displays and falls back to LVGL's rotated flush; verified by the panel ghost test + `gfx` probe ghost leg on COM3/COM6 |
| V35 | TUI/HTML Latin-1 rendering: `café` rendered as tofu in the TUI cell grid and `caf?`/`caf&eacute;` in `tui dump` | FIXED 2026-12-14 (v1.7.3) - TUI cell fonts now cover ISO-8859-1 letters/punctuation/geometric shapes; DOM decodes ISO-8859-1 named entities and passes Latin-1 letters through `dom_presentation` |
| V36 | GFXTOOL bounce demo broken: paddle never moved with no key, ball lost forever, `LIVES -27` | FIXED 2026-12-14 (v1.7.3) - auto-play paddle, respawn after a miss, scoreboard reset after 3 misses |
| V37 | Audit 2026-12 §2.4 UI/gfx/display items (26) | FIXED v1.7.3 - 23 fixed with tests, 3 already fixed earlier; see the burn-down section below |
| V38 | Guarded redirection: `if 1 LSS 0 echo x > file` truncated/created `file` even when the condition was false (cold-seed SHEET failed on COM6) | FIXED 2026-12-14 (v1.7.3) - guard lines (`if`/`for`/`while`) defer `>`/`>>`/`<` to the body; verified on COM3/COM6 |
| V39 | Stray `->` echo text in WRITER/SHOWCASE was parsed as redirection, leaking junk files into the SD root and `redirection: failed` errors | FIXED 2026-12-14 (v1.7.3) - carets escape the arrows; verified on COM3/COM6 |
| V40 | P4Sync GUI: Tasks & Today and Diagnostics pages rendered the ViewModel type name (no DataTemplate, no code-behind, CodeBox style on a TextBlock) and `diag` hung in the persistent bridge (numpy import deadlock while stdin reader blocked) | FIXED 2026-12-15 (v1.7.3) - templates/code-behind, style fix, preload p4diag before reader thread, gate checks/canary; GUI recaptured |
| V25 | The browser app's confirm-close deadlocked the input task: `modal_runtime_signal` re-took the NON-recursive dispatch mutex from inside `handle_serial_line`/`handle_usb_key` - the board answered nothing until a hard reset | FIXED - the app signals the session event group directly (the `surf_request_close` pattern), both boards verified |
| V26 | Saving a large wrap-ON document while the chunked rebuild pass was still running panicked: `assert failed: stbtt_FindGlyphIndex stb_truetype_htcw.h:1780` inside the pass (COM6 tiny_ttf font, 2/2 repro) | FIXED - worker SD access (save/save-as/reload/open/spell/autosave) is held while a pass runs and raised at the pass's settle points; 3/3 no-panic on COM6 |
| V27 | `camera init` on Tab5 panicked - stack protection fault in `isp_task` (the prebuilt esp_video 1.1.2 hard-codes a 4 KB ISP task stack; no Kconfig knob) | FIXED - 8 KB via the managed-component patch pattern; init completes. `camera snap` now fails honestly (vendor AWB CCM out of range) - camera stays experimental |
| V28 | `mpick` could never open: the option scan started at argv[2], skipping argv[1] where `/items` lives - always Usage + errorlevel 2 (since v1.6.0 RC 835eff5c); CALC.BAT exited immediately | FIXED - the scan starts at argv[1]; mpick opens and the CALC keypad works on both boards |
| V29 | A PIM vCard FN containing a space stored the FN as the db index key verbatim; the space-delimited INDEX.TXT parser dropped the line, so the record vanished from count/find. A `pim put db <name>` into a missing db silently reported "nothing merged" after DONE | FIXED - every PIM db write routes through the public `pim_db_key()` sanitizer (FN preserved in the payload); the missing-db put prints an explicit error naming the db |
| V30 | s25 streaming shortfalls (one wall-clock `read_exact` window expired against a healthy-but-slow ~46-69 KB/s stream, retries re-burned the budgets), the shared-staging purge race that aborted the COM3 gallery run (`FileNotFoundError: chat.png`), and the s14 palmtop viewer close (a `_shell_echo` probe that can never pass there + blind `q` retries cascading through :palm_back) | FIXED - no-progress `stall` window under the unchanged timeout backstop (per-caller policy, host canaries), reference-only guarded staging purge, marker/state close protocol (`[M-SHOWCASE-PALMTOP]` as the evidence, one ui-state-gated `q`); firmware TX-full spin now yields, the screenshot stream closes with a byte-accounted verdict, and the two board-side tail mechanisms are fixed: the IDF USJ ISR/writer interrupt-enable race (forced TX-ring drain at every stream end, `drain=R` in the verdict) and the priority-1 console-task starvation gaps (stall 45/60 s rides them) |

### V8. `taskLVGL` watchdog while rendering a very large document

- **Severity:** HIGH - a normal path (opening/editing a large file) can wedge the
  board into the gdb stub, which needs a physical power-cycle.
- **Found on:** 2026-12-07, COM3 (`jc1060p470c`), during the v1.7.0 media dogfood.
- **Reproduction:** open the editor (or a large page) on a 12k-14k-line document
  (`sd:/MEDIA/large.md` - the repo's own docs, 14,215 editor rows), then send one
  serial line. The LVGL task stops yielding and the task watchdog fires:

  ```
  E task_wdt: - IDLE1 (CPU 1)
  E task_wdt: CPU 1: taskLVGL
  Backtrace: 0x401d32e0 0x401d362c 0x4005f7c4 0x4005f8ce 0x4005fc9a
             0x400614f2 0x4005996a 0x401a2ca6 0x40149c2a
  ```

- **Notes:** a fresh boot plus open alone did not reproduce it in 5 attempts; the
  trigger is a serial line arriving while the large document is on screen
  (heap/state dependent). The backtrace symbolizes (against the current tree) into
  `editor_rebuild` -> `editor_render_spans` -> `editor_render_row` from
  `editor_serial_line_cb`, but the flashed ELF differs from the host build, so the
  frames need a matching-ELF symbolization before the fix.
- **Root cause:** a serial line reaches the editor as one `editor_async_call` per
  line (editor.c), and the callback feeds the typed chars through
  `editor_view_batch_begin/end` so the line costs one rebuild, not one per char
  (that part was already fixed by the db4e852f batch coalescing). But with wrap
  ON the windowing virtualization is inactive by design
  (`editor_windowing_active()` returns false whenever wrap is on), so that one
  rebuild renders EVERY row of the document in a single synchronous pass on the
  LVGL task: `editor_wrap_rebuild` does one tagged-PSRAM realloc plus one
  `lv_font_get_glyph_width` per character, `editor_render_row` builds heap spans
  for the whole document, and `lv_obj_update_layout` runs LVGL's per-glyph
  snippet layout over it all - multi-seconds with zero yield points, so IDLE1
  starves and the task watchdog fires. A residual of the same shape: docs under
  the undo snapshot threshold serialized their full content per typed character
  (`editor_doc_undo_mark` inside `editor_apply_ascii`).
- **Fix:** (1) `editor_rebuild` routes a wrap-on document above
  `P4_CONFIG_EDITOR_CHUNK_ROWS` through a chunked pass driven by a persistent
  LVGL timer: every fire renders at most `P4_CONFIG_EDITOR_REBUILD_BUDGET_MS` of
  rows (at least one row), builds the per-row wrap-chunk cache incrementally in
  the same slices, and finalizes exactly like the synchronous tail when done;
  rebuild requests landing mid-pass coalesce into a stale-flag and the pass
  restarts from a fresh snapshot, so every slice stays bounded. Wrap-off
  documents keep the windowed virtualization and small documents keep the
  synchronous path unchanged. (2) `editor_surface_handle_serial_line` retries the
  async queueing briefly (a slice can hold the LVGL port lock for one budget
  window) before the existing drop-with-warning. (3) One serial line now costs
  ONE undo snapshot: the first in-batch `editor_apply_ascii` marks once instead
  of marking per character. Residual (documented, not fixed): a giant
  single-line document cannot be subdivided by row chunking.
- **Status:** FIXED - board verification pending.

### V9. `CORRUPT HEAP: Bad tail` while QuickJS parses a live page script

- **Severity:** HIGH - any live page whose external script contains a long
  non-ASCII string literal aborts the firmware into the gdb stub, which needs a
  physical power-cycle.
- **Found on:** 2026-12-07, COM3 (`jc1060p470c`), `browser https://example.com/`.
  Deterministic on a fresh boot; `js run` of the same script crashes without the
  DOM, so it is a pure engine/heap bug.
- **Reproduction (board-free, deterministic):** compile the shipped
  `components/jsengine/quickjs.c` natively against ESP-IDF's real
  `multi_heap_poisoning.c` + `multi_heap.c` + `tlsf.c`
  (`CONFIG_HEAP_POISONING_COMPREHENSIVE`, 32-bit) with the firmware's
  `js_psram_*` allocator on top, then eval `example.com`'s `/s.js`:

  ```
  CORRUPT HEAP: Bad tail at 0x... Expected 0xbaad5678 got 0x00200065
  jsrepro3_32: multi_heap_poisoning.c:390: multi_heap_get_allocated_size:
  Assertion `head != NULL' failed.
  ```

- **Root cause:** QuickJS treats `js_malloc_usable_size()` as *writable* slack.
  `string_buffer_realloc()` grows a string buffer by that amount and stores into
  it (`s->size = new_size + (slack >> s->is_wide_char)`), and the UTF-8 ->
  UTF-16 widening path (`string_buffer_widen`) does the same. ESP-IDF's
  `heap_caps_get_allocated_size()` is **not** a usable size: it returns the TLSF
  block size (`tlsf_block_size`) minus `POISON_OVERHEAD`, and TLSF rounds the
  block up to its size class. Measured on a 4 MB poisoned pool:

  ```
  requested   520 -> reported   532  (slack 12)
  requested   700 -> reported   708  (slack  8)
  requested  5000 -> reported  5108  (slack 108)
  ```

  With `CONFIG_HEAP_POISONING_COMPREHENSIVE` the tail canary sits at
  `data + requested`, i.e. 8 bytes past the requested size, so any reported
  slack > 8 makes QuickJS overwrite the canary. The corruption is only detected
  on the *next* `multi_heap_get_allocated_size()` of that block, which is why the
  assert fires one realloc later inside the parser's string buffer.
- **Fix:** `js_psram_malloc_usable_size()` must report bytes the engine may
  really write. The allocator now keeps the requested size in an 8-byte header
  in front of every block (`JS_P4_SIZE_HDR`) and reports that exactly, so
  QuickJS never writes past the requested size. Both lanes (libc and PSRAM)
  share the one allocator, so the host tier reproduces firmware behaviour.
  The earlier "allocate/copy/free instead of `heap_caps_realloc`" workaround and
  the temporary "skip non-ASCII external scripts" guard in `browser_engine.c`
  were both symptoms of this and are gone.
- **Status:** FIXED - board verification pending.

### V10. Task watchdog during the on-board Unity suite (68 s editor stall)

- **Severity:** MEDIUM - no test fails and the run completes, but the suite
  starves IDLE0 for ~20 s, so `unit_run.py` reports FAIL on "Backtrace" and the
  ladder cannot go green.
- **Found on:** 2026-12-08, COM3, while re-running the suite after the V9 fix.
  Three `task_wdt: Task watchdog got triggered ... - IDLE0 (CPU 0)` events with
  a backtrace whose innermost frame is `p4heap_tag_index`.
- **Measurement:** `test_editor_line_cap_bounded` alone takes **68.6 s**
  (2.02 s -> 70.65 s wall clock on the serial stream). It builds a
  `P4_CONFIG_EDITOR_MAX_LINES + 8` = 65,544-line document through
  `editor_doc_insert_bytes`, i.e. one tagged allocation per line.
- **Root cause:** `p4heap`'s tagged-block registry was a flat pointer array and
  `p4heap_tag_index()` scanned it linearly. `p4heap_free()` (and therefore every
  editor line free, every tagged realloc) was O(live tagged blocks), so freeing
  the document was O(n^2): 65,536 frees x an average ~32k comparisons.
- **Fix:** the registry is now an open-addressing set with linear probing
  (70 % load, doubling, tombstones compacted on the next rehash). Lookup, insert
  and remove are O(1); `p4heap_tag_reset()` now clears it too. The
  `host_mem_gate` grew a 4,000-cycle churn case and derives its forced-failure
  boundary from `P4HEAP_TAG_SET_MIN`, so the policy cannot drift silently.
- **Verified on COM3:** `test_editor_line_cap_bounded` 68.6 s -> **< 0.01 s**;
  `task_wdt` events 3 -> **0**; `Backtrace` lines 3 -> **0**; the whole suite
  10.1 s, `TOTAL 846 tests, 0 failures, 2 ignored`, `UNIT RESULT OK` (rc=0).
- **Status:** FIXED.

### V11. Stale host renderer ELF masked a real baseline drift

- **Severity:** LOW for the product, HIGH for the gate's honesty - a stale
  `host_webapp_render.elf` satisfied `webapp`/`browser`/`web_screens`, so the
  gates reported PASS while the shipped renderer had changed.
- **Found on:** 2026-12-08, while re-running the pre-gate after V9/V10.
  `webapp`, `browser`, `web_screens` and `web_screens_canary` all failed with
  `line 21: baseline='009||.........-  .........  .........|'
  emitted='009||.........-  ::::::::.  .........|'`.
- **Root cause:** `2f70ec97` (2026-12-06) introduced the ONE RGB565 luminance
  normaliser `ansi_image_level_rgb565()` ("so a white pixel reaches the top ramp
  glyph instead of stopping one level short"). That intentionally shifts the
  image ramp up one step (`.` -> `:`) for the ESP32 module photo. The
  `wiki_esp32.html` baselines were last regenerated at v1.6.0 RC2
  (`1c2a5442`), and `default_renderer()` prefers `test/host/build-wsl/...`, a
  **copy** whose timestamp reflects the copy, not the build - so the Dec-7 green
  run compared against a pre-`2f70ec97` ELF.
- **Fix:** rebaselined `tools/host/fixtures/webapp/baseline/wiki_esp32.txt`, the
  two embedded baselines in `host_browser_gate.py`, and the two
  `wiki_esp32.png` proofs. One rendered row changed; all four gates are green
  again (webapp 19 fixtures / 1040 assertions, browser 18 / 1003).
- **Status:** FIXED (rebaselined). **OPEN follow-up:** the gate does not verify
  that the renderer ELF is newer than the sources it is built from, so a stale
  ELF can still silently satisfy it. `default_renderer()`'s comment claims the
  canonical path prevents this, but the canonical file is itself a copy.

Historical fixed findings and quirks below remain for the record.

### V15. Wi-Fi connect always reports NO_AP_FOUND

- **Severity:** CRITICAL (no network on either board).
- **Found on:** 2026-12-09, COM3 and COM6, current 5.5.6 build.
- **Evidence:** `wifi scan` / `wifi diag` list 11-13 APs (`nova1` -56 dBm,
  `ZTE_T3000_8DE7` -26 dBm). Every `wifi connect` logs
  `disconnected (reason 201)` - NO_AP_FOUND - including with a deliberately
  wrong password and to an **open SoftAP started by the other board**
  (`chat host on`, SSID `P4MiniShell-Chat`, no password). So the failure is
  before authentication and independent of the AP, the password and the auth
  mode.
- **Notes:** the STA MAC is a valid Espressif OUI; `wifi_config_t` is
  zero-initialized; a reboot and a scan immediately before connect do not
  change it. The C6 co-processor image deployed on the boards was built
  2026-11-18 with **ESP-IDF 5.5.5** (`CONFIG_IDF_INIT_VERSION "5.5.5"`), while
  the host now runs 5.5.6 with esp_hosted 3.1.0.
- **Ruled out (2026-12-09):**
  - credentials/auth mode: an **open** SoftAP hosted by the sibling board
    (`chat host on`, SSID `P4MiniShell-Chat`, confirmed visible in COM3's
    scan) also fails with 201;
  - a silent config drop: `esp_wifi_get_config()` reads back
    `ssid="nova1" len=7` from the radio right after `set_config`;
  - the disconnect race and fast-scan cache: the connect path now waits
    200 ms after `esp_wifi_disconnect()` and sets `WIFI_ALL_CHANNEL_SCAN` +
    `WIFI_CONNECT_AP_BY_SIGNAL` (still 201);
  - NVS/PHY-calibration state: a full `erase_flash` + reflash still fails;
  - the C6 image version: the C6 app was rebuilt from source with IDF 5.5.6
    and flashed with `c6ota` (1340 KB, activate, host reconnects at 3.1.0) -
    still 201;
  - the host IDF version: the v1.6-line 5.5.5 app also fails (with the
    5.5.6-built C6 image).
  - esp_hosted/esp_wifi_remote versions are unchanged from v1.6.0 (3.1.0 /
    1.6.5); only ESP-IDF changed 5.5.5 -> 5.5.6 in the lock.
  - host power management: PM light sleep is opt-in (`battery sleep on`),
    off by default, and only tickless idle/DFS are active - the P4 cannot
    manufacture a C6-side reason 201 (the reason is raised by the C6's own
    supplicant and merely forwarded by the hosted RPC layer);
  - a plain channel lock is inconsistent with the open-AP test: both SoftAPs
    are on channel 1 (`P4_CONFIG_CHAT_AP_CHANNEL` / `P4_CONFIG_PORTAL_AP_CHANNEL`).
- **Tooling for the next session (2026-12-10):**
  - host: `wifi hwdiag` (C6 mode/channel/country/PS/protocol/config dump),
    `wifi lastscan` (reads the driver's leftover AP list WITHOUT a new scan -
    what the failed connect's own scan saw), connect options
    `bssid=<mac> channel=<n> fast|allchan clearfast dwell=<min:max>`;
  - host probe script: `tools/harness/wifi_v15_probe.py` runs the whole
    sequence and logs it;
  - C6: a diagnostic image (`coprocessor/esp32c6_slave`, built to
    `build-diag/esp32c6_hosted_slave.bin`) that on the first reason-201
    disconnect rescans on the C6 and stores `D:ch=..,n=..,f=..,r=..` in the STA
    SSID for the host to read back via `wifi hwdiag`; deploy with `c6ota default`;
  - emulator: esp-emu v0.51.0 works in WSL (esplab `sta_connect` passes with
    full C6 logs), so hosted-stack experiments can run without boards.
- **Next:** flash a C6 image built with IDF 5.5.5 (the version the v1.6
  hardware record used) and retest; if that works the C6-side IDF build is the
  regression, otherwise run the hwdiag/lastscan probe on hardware and the
  scan-then-connect matrix in the emulator.
- **2026-12-10 hardware session:** V15 did **not** reproduce on either board.
  After reflashing both boards with the current build, 5/5 connect cycles
  succeeded on COM3 and COM6, board-to-board ping and HTTP (file server) work,
  and the WSL emulator ran the real supplicant through a scan-drain-then-connect
  matrix (fast/all-channel/no-scan) with no 201. The diagnostics above stay in
  the tree so a recurrence is captured on the spot. During this session six
  further defects were found on hardware and fixed (V16-V21).
- **Status:** NOT REPRODUCIBLE 2026-12-10 - both boards connected 5/5 after
  reflash (COM3 and COM6). The diagnostics (`wifi hwdiag`, `wifi lastscan`,
  the connect tuning options and the C6-side diagnostic image) remain in the
  tree so a recurrence is captured on the spot.

### V16-V21. Hardware session fixes (2026-12-10)

All verified on the boards after reflash (both firmwares rebuilt, flashed,
and re-tested):

- **V16** `networking_wifi_connect_to()` (used by `chat peer` and the portal)
  queued a request that set the state to STARTING before the connect task ran,
  so `networking_wifi_runtime_init()`'s "already started" guard never fired:
  it destroyed the live netif and `esp_wifi_init()` failed with
  `ESP_ERR_INVALID_STATE`, leaving Wi-Fi `failed` until reboot
  (`components/networking/networking.c`). A `runtime_ready` flag plus an
  idempotent init guard now adopt the running stack.
- **V17** The persistent watchdog called `esp_wifi_disconnect()` before every
  retry, aborting the attempt already in progress: a wrong password produced
  an endless reason-8 loop instead of the real auth failure. The disconnect now
  runs only when `esp_wifi_sta_get_ap_info()` reports a live association.
- **V18** `wifi setup on|off|on` panicked with a stack-protection fault in
  `dns_srv`: the 3 KB DNS task overflowed, and after the first stop it had
  leaked its socket and returned without self-deleting
  (`components/portal/dns_server.c`). The task now owns its socket, polls a
  volatile flag with a 250 ms receive timeout, answers in place (one 512 B
  buffer), runs on a 4 KB stack, and self-deletes; `dns_server_stop()` waits
  for it.
- **V19** The portal HTTP server could not bind port 80 while the file-sharing
  httpd was running, yet the portal reported "active" and served no setup page;
  separately, `chat host on` destroyed the AP netif while still in APSTA and
  panicked in `esp_netif_set_mac_api` on the tcpip thread. The file server is
  now parked for the portal/chat lifetime and restored on stop, the portal
  propagates the HTTP start error, and every error path switches back to STA
  mode before destroying the AP netif (`components/portal/portal.c`,
  `components/chat/chat.c`).
- **V20** Joining an AP without internet overflowed the 6 KB `timesync` task
  stack inside newlib `vfprintf` (stack-protection panic). The task is
  PSRAM-stack-backed and now gets 10 KB (`components/command/command.c`).
- **V21** `httpget` returned 1 without printing anything on a non-2xx status
  (e.g. the 401 from an auth-protected file server); it now prints the HTTP
  status or the esp_err_t name (`components/command/command.c`).

Also fixed in the same session (not hardware-reproduced): the portal's pending
post-portal join was cleared by `portal_stop()` before it could be consumed and
the HTTP path posted no wake event; `httpget`/`httpd` request bodies were read
with a single `httpd_req_recv`; two JSON responses used wrong fixed lengths;
the httpd now rejects `\` and control bytes after URL decoding and serves files
inside the guarded SD session.

### V22. Chat was one-way by construction

- **Symptom:** on the board that joined the chat SoftAP, `chat send` and
  `chat poll` failed with `ESP_ERR_INVALID_STATE`; the host could receive the
  peer's message but `chat send` answered "no peer set", and a host POST to the
  peer hit the file server's 404.
- **Cause:** the chat service (message store + `/chat` HTTP endpoints) was
  fused with the SoftAP host instance; the peer never created one. The host
  also had no way to learn the peer's address (`s_chat_peer_ip` is only set by
  `chat peer`, which the host cannot run against itself), and `chat poll`'s
  cursor was a function-static that survived instance restarts while hiding
  seq 0.
- **Fix:** `chat_config_t.host_ap` splits the service from the AP;
  `chat_host_peer_on()` starts a peer-mode service (HTTP server on the STA
  interface); port 80 is suppressed/parked for chat via
  `networking_httpd_suppress()`; the sender advertises its own IPv4 in an
  `X-Chat-From` request header so the receiver learns the reply address (the
  message body is unchanged); the poll cursor is per instance and a fresh
  instance lists the full bounded log first.
- **Verified on hardware (COM3 peer / COM6 host, 9/9 checks):** peer joins and
  gets DHCP, peer→host and host→peer messages both arrive, both polls survive
  teardown and the host file server is restored.

### V23. Full sweep 2026-12-10 (COM6) - failures to triage

First complete `--keep-going` sweep on the integration build. COM6 ran every
suite; COM3's setup failed because the board had been left inside a SHOWCASE
modal (the runner's boot probe now hard-resets once when the foreground break
cannot free the shell - fixed this session). Passing suites on COM6: editor,
input-ui, power-audio, browser, http, render_alpha, portrait, apps_layout,
smoke (flaky), batch, display, chat, connectivity, p4sync, netsvc, app_features,
canvas. Open failures:

| Suite | Failing checks | Notes |
|-------|----------------|-------|
| data | archive list member | flaky - passed in the previous sweep, failed twice here |
| apps | palmtop note viewer closed; palmtop crypt returned; CHAT/BROWSER markers | cascade from a modal that did not close under load; CHAT passes standalone and app_features' longer waits pass |
| apps_gallery | tcmd PNG capture; diag streaming capture | known V2/V14-adjacent timing |
| v16_features | ELITE map /values marker; "the old DOM state is gone" | |
| gfx_web_rich | bounce demo finished; done count; GFXTOOL UI reaches done | |
| storage | chkdsk total/free; chkdsk /f scans | |
| perf | bounce smoothness 27 < 40 | threshold vs load |
| website | browser modal desync | known V13 |
| wikipedia | H1 row not exactly "ESP32"; live leg not enabled | the dump shows missing spaces: "ESP32is", "byEspressif Systemsand" - looks like a real text-joining bug in the renderer; live leg needs P4_WIFI_LIVE |
| debug | peek refusal errorlevel | harness parse: got "PS /sdcard> 1", wants "1" |

Triage direction: wikipedia text joining and v16_features ELITE look like real
renderer/app bugs; apps/apps_gallery/perf look load-timing; data is flaky;
debug is a harness expectation bug. Re-run each suite alone (`--only <name>
--bisect`) before changing code.

**2026-12-10 update:** the wikipedia text-joining bug was root-caused and fixed
(the HTML tokenizer trimmed every text run, gluing inline elements together;
it now trims only run edges and keeps one separator). The host webapp/browser
baselines and the DOS proof PNGs were regenerated from the real renderer and
re-signed, and the host renderer discovery now prefers the newest ELF (closing
V11's stale-ELF gap). After reflashing: COM6 `wikipedia` H1 passes (13/14), COM3
still fails only the H1 check - its 80x25 dump does not contain the H1 row
(viewport-height dependent), which needs its own look. The `live Wikipedia leg`
check needs `P4_WIFI_LIVE=1` and a live network.

### V24. COM3 does not boot when the USB cable is plugged in
- **Severity:** HIGH for the bench and the end-user first-run experience: the
  board looks dead after plug-in until a host-side reset ritual runs.
- **Found on:** 2026-12-10, reported by the project owner on COM3
  (`jc1060p470c`): the image starts only after a serial-triggered reset
  (the esptool DTR/RTS ritual), never on bare plug-in.
- **Component:** the ROM's USB-Serial/JTAG reset logic reacting to host line
  states - not application firmware (the app never runs while the chip is
  held), so there is no firmware fix. The P4 eFuse table has download-mode
  gates (`DIS_USB_SERIAL_JTAG_DOWNLOAD_MODE`, `DIS_DOWNLOAD_MODE`) but no
  field that disables the DTR/RTS reset logic.
- **Mechanism (established by the V12 addendum, 3/3 each way):** the
  peripheral maps the host's DTR/RTS onto reset/boot emulation. Both lines
  asserted hold the chip dead; releasing DTR first then RTS gives a clean
  boot (`rst:0x17 CHIP_USB_UART_RESET`, `boot:0x20f SPI_FAST_FLASH_BOOT`);
  the wrong release order leaves it silent. A bare plug-in leaves the chip
  held until a host tool drives a release sequence - exactly the observed
  "boots only after a serial reset".
- **Fix (host-side, landed 2026-12-10):** `tools/shell_session.py` gained
  `boot_probe_state()`/`boot_probe_classify()`/`ensure_booted()`: one
  DTR-safe newline probe; any traffic or a prompt means the board is alive
  and open_port() semantics are kept (a running board is never reset);
  silence means held (or wedged in download mode), so the `hard_reset()`
  ritual runs and the probe is repeated once.
  `tools/p4test/device.py` runs `ensure_booted()` in `Device(boot=True)`
  before the session claims the port, so P4Sync and every boot-probing
  consumer auto-boots a plugged-in silent board in seconds instead of the
  previous two doomed 60 s echo timeouts. `boot_probe_self_test()` is the
  red-canary set (4 checks, pure, no board). Raw `open_port()`/`Shell`
  users are unchanged by default (a TUI-shot tool must never reset a live
  board); they can call `ensure_booted(port)` explicitly.
- **Open experiment (needs the owner's hands at plug time):** who asserts
  the lines at enumeration - the Windows `usbser` driver at device arrival,
  or a bench process auto-opening the port with asserted lines? Three
  one-minute cases on COM3, each starting with the cable unplugged:
  (1) plug in, open nothing, wait 30 s, then `console_state("COM3")` -
  silent means the driver/host asserts without any port open;
  (2) plug in, run `ensure_booted("COM3")` immediately and record whether
  the release came from the probe;
  (3) plug in, open with raw pyserial defaults (dtr/rts asserted), observe
  the hold, then set both lines low and observe whether the boot starts.
  Record which case reproduces and whether Windows re-asserts after a
  release.
- **End-user note for the release:** on Windows the first port open may be
  required to boot a freshly plugged board; P4Sync does it automatically on
  connect.

### V33. COM3 black panel after the plug-in boot - **FIXED (verified 2026-12-14)**

- **Severity:** MEDIUM (visual; the board stays usable over serial)
- **Found on:** 2026-12-14, reported by the project owner right after the
  V24 plug-in boot recovery: "com3 still has a black screen".
- **Root cause (2026-12-15, A/B on hardware):** `CONFIG_ESP_SYSTEM_GDBSTUB_RUNTIME=y`
  (added to `sdkconfig.defaults` in the v1.7.0 line) makes a cold power-on end
  in the USB-Serial-JTAG console flood instead of a normal boot. The A/B:
  the released v1.7.0 image (stub ON) produced **0 console bytes** across a
  power cycle repeatedly; the same HEAD built with the stub OFF booted
  normally (2648 bytes, bootloader + app); the same HEAD with the stub ON
  again produced **20 MB of `OKOK...`** (the V12 flood) right after the
  bootloader loaded the app. A driven esptool reset always recovered, which
  is why the board looked "dead on power only". The exact internal mechanism
  (panic-handler path vs stub init) is not yet pinned - the observable
  behaviour is.
- **Fix (landed):** `CONFIG_ESP_SYSTEM_GDBSTUB_RUNTIME` removed from
  `sdkconfig.defaults`; the flash coredump stays enabled and `debug gdb on`
  reports honestly when the stub is not compiled in. Re-enable temporarily
  only while debugging a panic.
- **2026-12-14 firmware-side experiment (eFuse / console config):** the P4's
  USB/download eFuses are all at their defaults and the console config is
  the standard USB-Serial-JTAG one - neither was the cause.
- **Verification:** cold power-on (unplug/replug) after flashing the fixed
  firmware boots normally - confirmed by the project owner, 2026-12-14.
- **Owner's decision (2026-12-14):** the panel repair ships in **v1.7.1**;
  v1.7.0 is wrapped without it.

### V34. GFX ghosting / panel streaks under rotation - **FIXED (2026-12-14, v1.7.3)**

- **Severity:** HIGH (visual corruption across the whole panel whenever a `gfx`
  canvas is presented on a rotated display - the bounce demo ghosting/trails).
- **Symptom:** after `gfx show` the panel showed a full-height band of
  red/black streaks and leftover trails outside the canvas; `LIVES -27` in the
  bounce leg accompanied the visual breakage (V36). Reproduced with a synthetic
  two-frame test: rect A presented, then cleared and rect B presented - the
  `/panel` framebuffer showed garbage stripes.
- **Root cause:** `gfx_present_attach()` (`components/command/gfx_commands.c`)
  located the native DSI framebuffer but sized the VSYNC-staged partial
  present from `lv_display_get_horizontal/vertical_resolution()`, which under
  display rotation 90 reports the LOGICAL resolution (600x1024 on COM3,
  1280x720 on COM6). The ISR then copied staged rows with a logical stride into
  the native 1024x600 / 720x1280 framebuffer at logical coordinates.
- **Fix:** the direct staging path is refused when
  `lv_display_get_rotation(disp) != LV_DISPLAY_ROTATION_0`; rotated displays
  fall back to LVGL's own rotated invalidation/flush path. (The batches now
  run at 0; both boards are at 90.)
- **Verification:** synthetic ghost test: exactly 1600 red pixels (40x40 block)
  at the moved position and clean background; `gfx` probe `present` ghost leg
  (panel truth after a moved block) passes on COM3/COM6.
- **Gate:** `probe_gfx` ghost-free present leg + `s33_gfx_conformance`.

### V35. TUI/HTML Latin-1 rendering - **FIXED (2026-12-14, v1.7.3)**

- **Severity:** MEDIUM (accented text and typographic glyphs rendered as tofu
  boxes in the TUI grid / `?` in `tui dump`, and named HTML entities such as
  `&eacute;` were shown literally by the browser).
- **Symptom:** the p4diag `tui` probe rendered `café` as `caf□`, `tui dump /a`
  returned `UTF8 caf? ok`, and a page containing `caf&eacute;` dumped as
  `UTF8 caf&eacute; ok`.
- **Root cause (three linked gaps):**
  1. `tools/gen_tui_font.py` RANGES covered only ASCII 0x20-0x7F, box drawing
     0x2500-0x257F and symbols 0x2600-0x26FF; the generated `tui_fonts.c` had
     no Latin-1/punctuation/geometric glyphs.
  2. `components/markdown/html_read.c` `HTML_ENTITIES` lacked the ISO-8859-1
     named entities (`eacute`, `ntilde`, `uuml`, ...).
  3. `dom_render.c` `dom_presentation()` mapped anything outside the old font
     ranges to `?`.
- **Fix:** extended `gen_tui_font.py` RANGES to add Latin-1 0xA0-0xFF,
  punctuation 0x2000-0x206F, geometric shapes 0x25A0-0x25FF and regenerated
  `components/tui/tui_fonts.c`; added the ISO-8859-1 named entity table (with
  a `test_html.c` assertion for `&eacute;`, `&ntilde;` and the semicolon
  requirement); widened `dom_presentation()` pass-through for Latin-1 letters
  and geometric shapes while keeping the existing ASCII stand-ins for the
  typographic punctuation entries.
- **Verification:** `tui` probe 30/30 on COM3 and COM6 (TUI dump shows real
  `café`, glyph cell has ink, DOM page dump preserves UTF-8); `tui` tree
  screenshot shows `café`.

### V36. GFXTOOL bounce demo broken - **FIXED (2026-12-14, v1.7.3)**

- **Severity:** MEDIUM (the shipped bounce demo never played properly).
- **Symptom:** with no key pressed the paddle never moved; the ball fell past
  y=160 on the first descent, was never respawned, and `b_lives` counted down
  to `-27` (`SCORE 30 LIVES -27`); the canvas then showed almost nothing.
- **Root cause:** `:demo_bounce` in `apps/gfxdemo/GFXTOOL.BAT` had no
  auto-play paddle motion, no miss respawn and no game-over/reset branch.
- **Fix:** `:b_none` now tracks the ball with the paddle (clamped 24..216);
  `:b_miss` respawns the ball at the centre moving up, and `:b_gameover` resets
  lives/score and serves again after 3 misses (`[M-GFXTOOL-DEMO-BOUNCE-UI]`).
- **Verification:** bounce run on COM3: 96 frame markers, one hit, lives stay 3
  (no negative), clean quit `[M-GFXTOOL-DONE]`.

### V37. Audit 2026-12 section 2.4 UI/gfx/display burn-down (26 items) - **FIXED (v1.7.3)**

All 26 items in `docs/AUDIT_2026-12.md` section 2.4 were triaged against the
current tree and closed (23 fixed, 3 already fixed in the earlier audit wave):
`tui_pane.c` failed-split rollback; HUD flash expiry repaint + erased cells;
double flush in `tui_new_app_session`; table cursor/selection without header;
UTF-8-safe address/status bars; bounded page-shot address restore; modal
per-mode statusline storage/render and `/t:0` wait-forever; modal mutex never
held across surface callbacks (self-deadlock/ABBA fixed); VGA surface leak on
editor-mode failure; transcript row-eviction/remeasure/padding fixes; header
memory-percentage 64-bit, unknown-RSSI tone, notification `#` escaping,
`+100%` panel width, dropped dead async payload allocations; public
`lvgl_port_get_touch_handle()` accessor; keyboard height read under the port
lock; gfx tilemap sheet-atlas width; `gfx_layer_present` zero-init; gfx3d
view-space light shading (its front-face normal now opposes the cull
winding so a camera-side world light brightens the visible face; the on-board
test_engine3d_depth_order case caught the unflipped normal and passes at
864/0/2). Each fix has a Unity test where host/on-target testable; the LVGL-render-only ones are listed for board spot checks and are
covered by the new `s31`-`s34` diagnostics. Commits in the v1.7.3 range
(`89448e95`..`dca974e4`).

### V38. Guarded redirection truncated the target on a false condition - **FIXED (2026-12-14, v1.7.3)**

- **Severity:** HIGH (data loss: `if <false> echo ... > file` emptied an existing
  file and re-created it as 0 bytes; also broke cold-seed of SHEET).
- **Symptom:** on COM6 with a 0-byte SHEET.CSV, `launch SHEET`
  seeded DEMO.CSV, then left SHEET.CSV at 0 bytes and opened the "Cannot
  open sd:/SHEET.CSV." dialog. A minimal batch proved
  `if 1 LSS 0 echo SHOULD_NOT_WRITE > NOFILE.TXT` created NOFILE.TXT (empty);
  on COM3 it was hidden because SHEET.CSV already held data and jumped over
  the seeding block.
- **Root cause:** `shell_execute_command_segment()` parsed and applied the
  stdout redirection of the whole line before dispatch, so an outer
  `> file` was captured and written (empty) even when `shell_command_if`
  did not run its guarded body. The same affected `for`/`while` bodies.
- **Fix:** `shell_command_is_guard()` (`components/shell/shell_core.c`) is
  shared by the chain splitter and the command pipeline; a guard line keeps
  its redirection in the body, which re-enters the pipeline via
  `batch_run_nested()` only when the condition/iteration runs. Added
  `test_guard_command_detection` (`test_shell_pipeline.c`, registered in
  `test_main.c`).
- **Verification:** on COM6 a cold SHEET launch (`del SHEET.CSV`) seeds from
  DEMO.CSV and enters the TUI grid (`tui=active`), the false `if` leaves no
  file while the true `if` writes `WROTE_OK`; unit suite 864 tests / 0
  failures / 2 ignored on both boards.

### V39. Unescaped `->` in app echoes parsed as redirection - **FIXED (2026-12-14, v1.7.3)**

- **Severity:** MEDIUM (demo output errors plus junk files in the SD root:
  `open the file and press Preview (Ctrl+P)`, `c2f=...`, `edit NOTES.TXT ...`).
- **Symptom:** `launch WRITER` printed four `redirection: failed to write ...`
  errors and ended "one or more steps failed"; SHOWCASE left a `c2f=...` file.
- **Root cause:** the batch echo lines contained a bare `->`; the `>` was
  parsed as stdout redirection to the rest of the message.
- **Fix:** caret-escape the arrows (`^>`) in `apps/writer/WRITER.BAT` (5
  lines) and `apps/showcase/SHOWCASE.BAT` (1 line).
- **Verification:** WRITER on board ends "all steps passed" with no
  redirection errors; the WRITER appdiff transcript baseline is refreshed.

### V40. P4Sync GUI page wiring + persistent bridge diag deadlock - **FIXED (2026-12-15, v1.7.3)**

- **Severity:** HIGH (two GUI pages unusable; the Diagnostics workbench never answered in
  the long-lived bridge).
- **Symptom:** `P4SyncGui --mock --page diagnostics` showed `P4SyncGui.ViewModels.DiagnosticsViewModel`
  and Tasks showed `TasksViewModel`; after adding templates the views were blank and
  Diagnostics threw `XamlParseException: TextBox TargetType does not match ... TextBlock`;
  the List probes button stayed on "Listing probes..." while the bridge child sat alive
  holding the request.
- **Root causes:** (1) `App.xaml` had no `DataTemplate` for `TasksViewModel` or
  `DiagnosticsViewModel`; (2) both views lacked a `.xaml.cs` calling `InitializeComponent()`;
  (3) `DiagnosticsView.xaml` used the TextBox-only `CodeBox` style on a `TextBlock`;
  (4) the Tasks/Diagnostics `ComboBox` bound `SelectedItem` to a string against
  `ComboBoxItem` objects; (5) `bridge.py` imports `p4diag` lazily inside `cmd_diag`, and
  numpy imported while the `_stdin_reader` daemon thread is blocked on stdin deadlocks on
  Windows CPython (the one-shot CLI never saw it because stdin closed).
- **Fix:** added both DataTemplates + code-behind views; TextBox for `CodeBox`; `Actions`
  string lists with TwoWay `SelectedItem`; `bridge.py` preloads optional `p4diag` before
  starting the stdin reader; `p4sync_gate.py` adds a DataTemplate/code-behind/View check,
  a XAML Style-vs-TargetType check and a missing-page red canary; GUI screenshots recaptured
  with live mock data (`p4sync-tasks.png`, `p4sync-diagnostics.png`).
- **Verification:** `p4sync_gate --check` 64 checks, `--self-test` 25 canaries,
  `--parity` 78 checks; GUI builds 0 warnings, 24 console assertions; persistent bridge
  replays status/diag/tasks requests; Diagnostics page lists all 7 probes in the WPF capture.

### V41. Live Wikipedia rendered Vector chrome instead of the article - **FIXED (2026-12-15, v1.7.4)**

- **Severity:** HIGH (the flagship live-HTML proof was unreadable / showed menus).
- **Symptom:** `browser https://en.wikipedia.org/wiki/ESP32` returned bytes but the
  first screen showed table-of-contents/language chrome (`Toggle the table of
  contents`, `Get shortened URL`) instead of the ESP32 title and article body;
  unstyled body cells were dark `#212121` on the dark panel.
- **Root causes:** Vector 2022 puts its toolbar/dropdowns inside `<main>`, so
  focusing `<main>` still rendered chrome first; the 8 MB DOM arena dropped
  article nodes past the table of contents; browser TUI cells left colour `16`
  untagged, inheriting LVGL's dark theme foreground.
- **Fix:** `dom_render` focuses the reader content container inside `<main>`
  (`#mw-content-text`, `.mw-parser-output`, `<article>`, common content classes),
  keeps the page `<h1>` as the lead and skips `mw-editsection`/`mw-empty-elt`;
  DOM arena limit raised to 16 MB; browser cell sink maps default fg/bg to DOS
  7/0; `test_html` covers the wrapper and `s21_wikipedia` rejects chrome.
- **Verification:** live COM3 fetch rendered ESP32 title, lead, Features and
  infobox (358546 bytes, 2736 renderable cells, 14 s); `s21_wikipedia` 18/18
  live on COM3 with the no-chrome check; `test_html` host suite passes; proof
  republished through `publish_proof.py`.

### V42. HTML image embedding was broken / page truncated - **FIXED (2026-12-15, v1.7.4)**

- **Severity:** HIGH (image embedding in the offline HTML showcase and browser
  modal layout failed on the portrait board).
- **Symptom:** `browser sd:/WEB/INDEX.HTML` left the bottom of the portrait
  screen black and reached the logo image only at the viewport edge, falling
  back to `[P4 logo]`; the fixed 57-column panel geometry did not fit a
  48-column grid.
- **Root causes:** `browser_app.c` hardcoded 23 content rows and a fixed panel
  rect; the showcase page was wider/taller than the 48x38 portrait page.
- **Fix:** derive page rows (`tui_get_rows() - 2`) and overlay panel geometry
  from the live grid, initialize TUI before setting view rows, rewrite
  `apps/website/INDEX.HTML` as a 46-column layout with the logo image near the
  top; keep the classic 80x25 measurements unchanged.
- **Verification:** COM3 and COM6 offline browser captures show the embedded
  logo image and full-width page; `s20_website` 13/13 COM3 (with the V45
  capture wait); `docs/assets/apps/browser.png` and `browser-website.png`
  refreshed; `host_browser_app_gate --check` passes.

### V43. SNAKE layout broken / clipped and stray glyph - **FIXED (2026-12-15, v1.7.4)**

- **Severity:** HIGH (game unplayable on the portrait JC1060; HUD/status text
  clipped on both boards).
- **Symptom:** SNAKE drew a thin 44x22 arena in the top of the portrait screen,
  clipped HUD/status strings at spaces, and left a stray `0` below the status
  bar.
- **Root causes:** batch capped `TUIROWS` whenever `rows <= cols` (38 <= 48 on
  COM3), SNAKE used fixed 80x25 coordinates and fixed x=42/48 status positions,
  `if`/nested command reconstruction lost quoting, `set /a` echoed results to
  the transcript, and `draw fullscreen on` did not republish the grown grid.
- **Fix:** adaptive `SNAKE.BAT` geometry over the live grid (top HUD on narrow,
  side panel on wide, fixed 3-row bottom status bar), `APPLIB` dynamic status
  inset and quoted text, physical-aspect `TUIROWS` cap in `batch.c`,
  `batch_join_command_quoted`, suppressed `set /a` echoes, UTF-8 title star,
  and `tui_commands.c` republishes `TUICOLS`/`TUIROWS` after fullscreen.
- **Verification:** clean captures on COM3 600x1024/48x38 and COM6
  1280x720/80x25; docs/apps/snake.png refreshed; no stray bottom ink.

### V44. DIR wiped the screen and left only ~8 lines - **FIXED (2026-12-15, v1.7.4)**

- **Severity:** HIGH (primary filesystem listing unusable).
- **Symptom:** `dir` cleared the screen and showed only ~8 lines at the top,
  with the rest black.
- **Root cause:** a dense transcript window (`dir` rows carry ~4 colour runs
  each) exceeded `P4_CONFIG_TRANSCRIPT_MAX_SPANS` (64); the renderer deleted
  the oldest LVGL spans while keeping the window's original y/height, so rows
  disappeared and the tail floated at the top.
- **Fix:** `windows.c` detects span overflow and rebuilds the same rows as one
  plain default-colour span instead of deleting spans; the heap cap is kept
  and no text is dropped.
- **Verification:** COM3 `draw close; cls; dir` shows the full transcript
  listing (capture checked in the campaign scratch); on-board Unity 864/0/2
  both boards; `p4minishell_config` comment aligned.

### V45. Showcase capture race + live proof orientation - **FIXED (2026-12-15, v1.7.4)**

- **Severity:** MEDIUM (docs pipeline produced a blank `browser-website.bmp`
  and a sideways live proof).
- **Symptom:** `s20_website`'s captured BMP was blank shell chrome because
  `[M-BROWSER-OPEN]` is echoed before `browser app` renders; `s21_wikipedia`
  published a raw 1024x600 `/panel` BMP from the portrait JC1060 instead of an
  upright 600x1024 screen.
- **Fix:** `s20_website` waits for `browser.open.verdict=` and settles before
  capture; `s21_wikipedia` uses the streaming BMPX capture path (live display
  orientation) and emits the staged PNG directly; docs assets republished.
- **Verification:** `s20_website` 13/13 COM3 with a populated screenshot;
  `s21_wikipedia` 18/18 live COM3; `publish_proof.py` wrote upright 600x1024
  proof PNGs; gallery/proof gates pass.

### V46. Landscape text UI target was only 80x25 - **FIXED (2026-12-15, v1.7.5)**

- **Severity:** MEDIUM (cramped app HUDs, missing grid room and empty side margins
  on the 1280x720 landscape panel).
- **Fix:** raised the preferred `P4_CONFIG_TUI_COLS/ROWS` target to 100x30;
  the 12x20 cell fits 1264x608 as 100x30 on COM6 (and 100x33 fullscreen).
  Portrait/too-narrow panels keep the >=80-column / >=25-row app floor
  (48x38 on JC1060, 88x97 on Tab5 portrait); `draw fullscreen on` republishes
  the refreshed grid synchronously. Tests updated to the new contract.
- **Verification:** `tui status` reports 100x30 cell 12x20 on COM6 and 48x38
  cell 12x24 on COM3; app layouts and gallery recaptured landscape.

### V47. Embedded HTML images hidden + page scrolling reset - **FIXED (2026-12-15, v1.7.5)**

- **Severity:** HIGH (inline images below the fold were unreachable in both the
  `html` viewer and browser; PageDown rewound to row 0).
- **Root causes:** browser pages used `s_view_rows` as the whole page buffer
  (23 rows on landscape) while the renderer filled a 2000-row logical page;
  `tui_page_clear()` reset the scroll offset on every repaint; PageDown
  scrolled by `tui_viewport_get_page_rows()` (2000) instead of visible rows;
  full-page CSS background rectangles were huge 2000-row LVGL objects and did
  not account for scroll.
- **Fix:** always allocate/render the full 2000-row page, preserve offset over
  `tui_page_clear()`, scroll by visible rows for browser/html, and convert
  `browser_fill_bg` page rectangles to visible screen coordinates (clamping
  page backgrounds to the live viewport). `s21_wikipedia` gates decoded
  local images and PageDown; showcase/index and fixture pages show their
  images in both `html` and `browser`.
- **Verification:** offline ESP32 fixture reports resized PNG/JPG images and
  PageDown `offset 0 -> 30`; HTML viewer screenshot shows the embedded logo;
  live proof recaptured landscape.

### V48. CHAT / SHOWCASE host proofs overlapped - **FIXED (2026-12-15, v1.7.5)**

- **Severity:** MEDIUM (public host-proof images were unreadable).
- **Fix:** rewrote the CHAT and SHOWCASE host fixtures as separate non-
  overlapping panels and regenerated the committed proofs.
- **Verification:** `host_apps_gate --check` 21 apps/659 assertions; committed
  `docs/assets/apps-proof/CHAT.png` and `SHOWCASE.png` visually checked and
  gated by `make_app_screenshots --check`/`visual_proof_gate`.

### V49. SHEET looked nothing like a spreadsheet - **FIXED (2026-12-15, v1.7.5)**

- **Severity:** HIGH (spreadsheet app/gallery showed empty framed boxes).
- **Fix:** SHEET now draws a live-grid grid (row gutter, A-F headers, cell
  separators/lines, formula/value rows, status band) using quiet `/q` CSV
  cell reads and `draw hold`; host SHEET fixture also draws the coordinate
  grid; `csv ... /q` added to the CSV verb options.
- **Verification:** landscape and portrait SHEET captures show the real grid;
  host proof and live gallery updated.

### V50. GFXTOOL Rich demo rendered black squares instead of alpha balls - **FIXED (2026-12-15, v1.7.5)**

- **Severity:** MEDIUM (flagship GFX demo showed opaque black sprite boxes).
- **Fix:** keyed `blitmany /smooth ... transparent` stamps plus a keyed Q10
  `compositeq ... transparent` path (`gfx_surface_composite_q10_keyed`);
  `GFXTOOL.BAT` and `capture_demos.py` updated, rich demo recaptured.
- **Verification:** `docs/assets/demos/gfxtool-rich.png` shows spheres over
  sky/waves with no black boxes; all demo generation commands accepted.

### V51. SNAKE incorrect top-right TUI corner - **FIXED (2026-12-15, v1.7.5)**

- **Severity:** LOW (wrong double-border corner on the game frame).
- **Fix:** removed the stray title/edge overwrite and use the clean plain
  frame title; double border now joins at the top-right on 100-column
  landscape and 48-column portrait.
- **Verification:** COM3 48x38 and COM6 100x30 screenshots show the correct
  corner; gallery captures refreshed.

### V52. Gallery default portrait on GitHub - **FIXED (2026-12-15, v1.7.5)**

- **Severity:** MEDIUM (public gallery mixed portrait 600x1024 captures while
  the app layout was tested in landscape).
- **Fix:** `s25_apps_gallery` publishes the 1280x720 landscape COM6 set; all
  24 visual app captures, `browser-website.png`, `web.png` and live proof
  were refreshed landscape; portrait remains tested.
- **Verification:** `publish_gallery.py --yes` and `gallery_audit.py` pass;
  every `docs/assets/apps/*.png` is landscape; `visual_proof_gate` passes.

### V53. Website images still rendered as text - **FIXED (2026-12-15, v1.7.6)**

- **Severity:** HIGH (the browser was unusable on photo/article pages: only
  alt text appeared).
- **Root causes:** `browser_load_image()` passed `P4_CONFIG_BROWSER_IMAGE_MAX_BYTES`
  (64 KiB) into `browser_image_fetch_cap()` as both base and requested cap, so
  the PSRAM-probed raise could never trigger; the 512x512 native PNG/JPEG
  probe cap refused normal 800-1280px web images.
- **Fix:** base browser image budget is 1 MiB; the loader probes the 4 MiB
  `P4_CONFIG_IMAGE_MAX_BYTES` ceiling with the existing real PSRAM headroom
  alloc, falling back to the base on failure; `P4_CONFIG_IMGDEC_MAX_W/H` is
  1280x1280 (YAML synchronized). The one imagefile/imgdec path still stays
  bounded and unsupported formats degrade honestly to alt text.
- **Verification:** host browser/webapp gates pass (18 fixtures / 1004
  assertions / 28 wiring checks, 19 fixtures / 1040 assertions), host unit
  lane 395/0; on COM6 final firmware `s20_website` 13/13, `s21_wikipedia`
  21/21 (offline image/scroll + live HTTPS), and a pushed 800x600 302 KB JPEG
  plus 800x500 PNG both rendered (`browser.open.images=2:resized=2,missing=0`).

### V54. Touch modal menus were screen-wide rows; CALC was not a calculator - **FIXED (2026-12-15, v1.7.6)**

- **Severity:** MEDIUM/HIGH (all touch modal app menus looked like a wall of
  full-width text buttons; CALC's keypad was an unreadable vertical list).
- **Fix:** `modal_surf.c` now shares themed display, status and flex-wrap tile
  grid helpers. `list` surfaces render numbered 2-column tiles with a footer
  hint; `mpick` renders tile grids by default and accepts `/cols N` (1..6),
  `/display TEXT`, `/status TEXT` and `/hint TEXT`; `modal_picker_run_ex()`
  carries the additive options while `modal_picker_run()` stays compatible;
  `modal_focus_move_grid()` adds 2D keypad navigation. `CALC.BAT` uses `/cols 4`
  with a framed expression readout, result/last/page status and separate
  numeric/FN keypads.
- **Verification:** host modal/apps/spreadsheet gates pass; `s28_v16_features`
  114/114 on COM6 final firmware (after the showcase repaint-marker sync);
  `s25_apps_gallery` 98/98 recaptured the COM6 landscape app gallery showing
  the new 2-column tile menus and CALC keypad with display/status bars;
  `s26_portrait` 60/60 and `s27_apps_layout` 57/57 verify the tile modals in
  portrait and landscape; `gallery_audit.py` (26 PNGs, clean) and
  `harness/verify.py` pass after publishing the 15 changed captures.

### V12 addendum (COM3 boot behaviour, 2026-12-10)

The USB-Serial-JTAG DTR/RTS release order decides whether the chip boots:
with both lines asserted the chip is held dead; releasing **RTS first then
DTR** leaves it silent (indistinguishable from "did not boot"); releasing
**DTR first then RTS** gives a clean boot (`rst:0x17 CHIP_USB_UART_RESET`,
`boot:0x20f SPI_FAST_FLASH_BOOT`). `tools/shell_session.py open_port()` already
pre-sets both lines low, so it never resets the board. A silent board is
usually a stale host line state or a leftover tool in download mode, not a
firmware boot failure - recover with `hard_reset()` (or OpenOCD when the chip
is halted in the panic gdb stub, which blocks serial writes).

### V13. Screenshot during the browser app modal desyncs the console

- **Severity:** HIGH for the harness and the docs image pipeline (the board
  stays usable after a reset, but the capture path is dead and every later
  serial read is garbage).
- **Component:** `p4test.screenshot.capture()` framing vs the browser app
  modal's serial output (`apps/browser/BROWSER.BAT` -> `browser app`).
- **Boards:** `jc1060p470c` (COM3, current build) and `m5stack_tab5` (COM6,
  Dec-8 build without the 2026-12 change set) - **both fail identically**, so
  it is pre-existing, not a regression from the audit fixes.
- **Found on:** 2026-12-09, running `s20_website` during the v1.7.0 audit.
- **Symptom:** `BROWSER start marker`, `BROWSER opened the page` and
  `showcase screenshot captured` pass; the `q` that should close the modal
  produces a tail of raw binary (`\x18\x08\x10...`, the tail of the BMPX frame)
  mixed with prompts, `[M-BROWSER-DONE]` never arrives, and the following
  `browser sd:/WEB/INDEX.HTML` command is swallowed. Afterwards
  `grab_screenshot.py` fails on the non-UTF-8 stream and the board answers
  nothing until `hard_reset()`.
- **Not the browser itself:** on a fresh boot `browser sd:/WEB/INDEX.HTML`
  renders and prints the full 12-line `browser.open.*` verdict
  (`verdict=ok`, 161366 renderable cells, 478 ms).
- **Next step:** capture the raw byte stream to a file during the
  browser-modal screenshot, compare the BMPX size header with the bytes the
  reader consumed, and check for a second writer (in-page JS timer output)
  interleaving with the binary stream.

### V25. Browser app confirm-close deadlocked the input task - **FIXED (2026-12-11)**

- **Severity:** HIGH - every browser close over serial wedged the console
  reader; the board answered nothing until `hard_reset()`. This was the
  "board answers nothing" tail of V13 and blocked s20's `BROWSER finished`,
  the s14 BROWSER leg and the s25 browser gallery leg.
- **Component:** `components/browser/src/browser_app.c` (the only surface
  signalling `MODAL_EVENT_CLOSE_REQUEST` from inside its input handlers).
- **Root cause (source-verified):** `browser_app_request_close()` and the
  armed `'y'` branch called `modal_runtime_signal(MODAL_EVENT_CLOSE_REQUEST)`.
  `modal_runtime_handle_serial_line()` / `_handle_usb_key()` (modal.c) already
  hold the NON-recursive `s_modal_mutex` while dispatching to the surface's
  handler, so the same task re-took the mutex and deadlocked: the console
  reader (serial) or the key-inject task (USB) blocked forever. Every other
  surface uses the direct `surf_request_close(eg)` event-group write.
- **Fix:** `browser_app_open()` keeps the session event group in the app
  context; both close paths set `MODAL_EVENT_CLOSE_REQUEST` on it directly
  (the same write `surf_request_close` makes). The two-step confirm UX is
  unchanged: the first `q` arms the "Close browser?" status prompt, the
  second `q` closes over serial; y/n/Esc closes over the USB key path.
- **Found by the fix (follow-up):** the app narrowed the engine to its 23
  page rows at open and nothing restored them - after the app closed, every
  later one-shot `browser <url>` render stopped at 23 rows (2617 instead of
  161366 cells), so the s20 link legs found no links. The close now resets
  the engine default (`browser_engine_set_view_rows(0)`, whose clamp maps to
  `P4_CONFIG_TUI_PAGE_ROWS`).
- **Verification (2026-12-11, both boards):** `launch BROWSER` -> `q` ->
  "Close browser?" armed (the prompt still renders) -> `q` ->
  `[M-BROWSER-DONE]` -> a recovery echo answers, 4/4 checks per board;
  `s20_website` 12/12 on both boards (the previously-dead `BROWSER finished`
  and the link-navigation legs now pass); the s14 BROWSER leg passes on both
  boards; the s25 browser leg's TUI mirror reconstructs the screen.
- **Status:** FIXED.

### V26. Editor save during a chunked rebuild pass panicked in stbtt_FindGlyphIndex - **FIXED (2026-12-11)**

- **Severity:** HIGH - a normal path (saving a large wrap-ON document)
  panicked the board 2/2 on COM6.
- **Component:** `components/editor` (editor_view.c chunked pass vs the
  worker save path), the managed LVGL tiny_ttf glyph cache.
- **Found on:** 2026-12-11, the merged-firmware board verification (the V8
  follow-up): on COM6, `\s` while the wrap-ON chunked rebuild of
  `sd:/MEDIA/large.md` (14,215 rows / 848 KB) was still running panicked:
  `assert failed: stbtt_FindGlyphIndex stb_truetype_htcw.h:1780` via
  `editor_rebuild_tick_cb` -> `editor_render_row` -> `editor_width_cache` ->
  `lv_font_get_glyph_width_internal` -> `tiny_ttf_glyph_cache_create_cb`.
  COM3's 8x8 bitmap font never touches the card during render, so it never
  crashed. With the rebuild FINISHED the save was clean (slow, ~31 s).
- **Root cause:** the editor's Tab5 font is tiny_ttf read lazily from
  `sd:/FONTS/*.ttf` through the `F:` lv_fs/stdio bridge: while the pass runs,
  the LVGL task reads font bytes from the card. A concurrent worker SD
  session (the save's `.bak` copy + `.tmp` atomic write; reload; the spell
  dictionary write; the autosave crash writer) races the same FATFS volume -
  `CONFIG_FATFS_FS_LOCK=0` (no per-volume re-entrancy lock) - and the pass
  then parses garbage bytes as the TTF cmap, reaching `STBTT_assert(0)` at
  stb_truetype_htcw.h:1780 (an unsupported cmap format).
- **Fix:** the pass-aware guard design, completed on the request side: the
  worker-request event bits (SAVE / SAVE-AS / RELOAD / OPEN / SPELL) are
  HELD while a chunked pass is mid-flight (`editor_worker_signal`) and raised
  at the pass's settle points (the finalize tail and the abort path), so no
  worker SD session overlaps the pass's font reads. The worker additionally
  skips the autosave tick while the view reports a pass in flight
  (`editor_control_t.view_pass_active`). The markdown-preview entry's
  existing abort (the V8 template) stays for the preview path, where the
  view is replaced anyway.
- **Verification (2026-12-11, COM6):** open `sd:/MEDIA/large.md`, `\w`, then
  `\s` 1 s into the pass - 3/3 attempts, ZERO panic; the held save lands
  once the pass settles (`modified=0`), the typed line reaches the saved
  file (`findstr ZZSAVETRUTH` matches on disk), the clean save after the
  pass settles still works, the editor quits cleanly and the shell answers.
  The 848 KB save takes ~31 s on COM6 - slow but honest.
- **Status:** FIXED.

### V27. `camera init` panicked - isp_task 4 KB stack overflow - **FIXED (2026-12-11)**

- **Severity:** HIGH for the camera surface (deterministic panic on Tab5
  right after `camera: sensor ready (MIPI-CSI, RGB565)`).
- **Component:** the managed `espressif/esp_video` 1.1.2 -
  `src/esp_video_isp_pipeline.c` hard-codes `ISP_TASK_STACK_SIZE 4096`
  (no Kconfig knob for the task stack; the PSRAM-stack option only changes
  WHERE the stack lives).
- **Found on:** 2026-12-11, the merged-firmware board verification (COM6,
  Tab5): stack protection fault in task `isp_task`, SP 0x4ff6a820 below the
  bounds 0x4ff6a860-0x4ff6b850 (0x40 bytes below a 4 KB stack), backtrace
  inside the prebuilt esp_video library (no DWARF).
- **Fix:** `ISP_TASK_STACK_SIZE` 4096 -> 8192 in the component source, with
  the matching hunk appended to `tools/managed_patches.patch` (the project's
  existing pattern for hand-authored managed-component fixes) so a fresh
  dependency fetch re-applies it. No vendor source was hacked ad hoc.
- **Verification (2026-12-11, COM6):** `camera init` completes -
  `camera: sensor ready (MIPI-CSI, RGB565)` with NO panic (the old fault
  landed immediately after that line, 2/2). `camera init` also completes
  when driven through `camera snap`'s auto-init.
- **Newly exposed, recorded (not fixed):** with the panic gone, `camera snap`
  now FAILS HONESTLY: `camera: snap failed: ESP_FAIL` - the vendor ISP's
  auto-white-balance computes a CCM matrix outside the hardware range
  (`E ISP_CCM: esp_isp_ccm_configure(30): Matrix[2][2] value 4.99 is out of
  range [-4.000000, 4.000000]` -> `isp_video_set_ext_ctrl: failed to
  reconfigure white balance` -> the capture is refused; the shell survives).
  That is a vendor AWB/CCM-vs-sensor parameter issue in esp_video, not a
  stack or integration bug; fixing it would mean patching the vendor
  algorithm, which is out of bounds for this round. The camera stays
  labelled experimental (command.md).
- **Status:** FIXED (init); snap honestly refused - camera experimental.

### V28. `mpick` could never open (argv scan skipped `/items`) - **FIXED (2026-12-11)**

- **Severity:** HIGH for the batch surface - every `mpick` printed Usage with
  errorlevel 2, so the picker could never open; CALC.BAT (the v1.7 rewrite
  made mpick its keypad input) exited immediately.
- **Component:** `components/command/modal_commands.c` (`shell_command_mpick`).
- **Found on:** 2026-12-11, the merged-firmware board verification; broken
  since v1.6.0 RC (835eff5c).
- **Root cause:** the option scan started at `i = 2` (as if a subcommand
  occupied argv[1], the `mprog /run ...` convention), but mpick has NO
  subcommand - `/items` lives at argv[1] and was skipped on every invocation.
- **Fix:** the scan starts at `i = 1` (argv[0] is the command name and is
  never an option).
- **Verification (2026-12-11, both boards):** `mpick /items A^|B^|C /title
  PICK /v:M /t:10` opens the picker (no Usage), a serial `q` cancels it with
  errorlevel 1 and the shell answers; `launch CALC` reaches its keypad tour
  (`[M-DOS-CALC]`), the first mpick keypad OPENS and blocks (no immediate
  `[M-SHEET-CALC-CLOSE]`), `q` cancels it and CALC quits cleanly; the s14
  CALC drive legs (`[M-SHEET-CALC]` -> `[M-SHEET-CALC-CLOSE]`) pass on both
  boards; the appdiff CALC baseline (previously missing, blocked by this
  bug) is captured and compares ok.
- **Status:** FIXED.

### V29. PIM vCard FN with a space vanished from count/find; missing-db put was silent - **FIXED (2026-12-11)**

- **Severity:** MEDIUM - silent data invisibility on the normal vCard import
  path (real-world FNs contain spaces), plus a misleading zero-merge report.
- **Component:** `components/pim` (pim_records.c key sanitizer,
  pim_store.c commit choke points), `components/command/pim_commands.c`
  (the `pim put db` report).
- **Found on:** 2026-12-11, the merged-firmware board verification (a
  `pim put db contacts` vCard transfer whose FN contained a space).
- **Root cause:** the vCard commit/upsert paths passed the raw card name as
  the db record key. INDEX.TXT stores `id cat flags key size`
  space-separated, so a key containing a space split the line and the index
  parser dropped it - the record was stored but invisible to count/find.
  The space-free sanitiser (`pim_rec_key`) already existed for the contact/
  task CRUD paths but was private to pim_records.c and never reached the
  vCard/import paths. Separately, a `pim put db <name>` into a db that does
  not exist ended after DONE with the muted "nothing merged (1 skipped)"
  (db_add `ESP_ERR_NOT_FOUND` counted as a skip), naming no cause.
- **Fix:** the sanitizer is now the public `pim_db_key()` (pim.h) and the two
  shared choke points - `pim_db_commit()` and `pim_db_replace()` - route
  EVERY PIM db write through it (vCard commit, uid merge, import
  round-trips): the `k=v` delimiters become spaces and whitespace becomes
  `_`, so `John Smith` lands as the key `John_Smith` while the payload keeps
  the original FN (`name=John Smith`). The PIMX frame format is untouched
  (the bridge/parity gates pin it; `p4sync_gate --check` stayed green). The
  zero-merge case now checks the db and prints
  `pim: db <name> does not exist (nothing merged, N skipped)` as an explicit
  error.
- **Verification (2026-12-11, COM3):** a vCard with `FN:John Smith` merges
  (`merged 1 record(s)`), `db count` reports 1, `db find John` lists
  `key=John_Smith` (the record is VISIBLE - the bug made it vanish), and
  `pim get db` streams the FN back intact ("John Smith"); a put into a
  missing db prints the explicit warning naming the db. New unit test
  `test_pim_db_key_index_safe` (space/delimiter/NULL/truncation) in the
  on-board suite (864 tests, 0 failures, 2 ignored, both boards).
- **Status:** FIXED.


### V30. s25 streaming shortfalls + shared-staging abort; s14 palmtop viewer close — **FIXED (2026-12-11)**

- **Severity:** MEDIUM (harness reliability: lost captures and blown drive
  budgets on healthy boards, plus a cross-board race that aborted the gallery
  sweep; one s14 leg cascading backwards)
- **Components:** host harness (`tools/p4test/session.py::read_exact`,
  `screenshot.py::capture`, `sdbridge.py::pull_file`,
  `suites/s25_apps_gallery.py`, `suites/s14_apps.py`) and firmware
  observability (`components/shell/shell.c`,
  `components/command/serial_commands.c`); the firmware protocol itself was
  innocent in every finding.
- **Root causes (established, 2026-12-11):**
  1. `read_exact` enforced one wall-clock window. Under sweep load a BMPX/SDFX
     stream sustains ~46-69 KB/s (vs ~512 KB/s idle), so the 40 s capture
     window expired against a payload still arriving structurally clean
     (V13-diag K==0); the shortfall was the in-flight tail, not lost bytes.
     Every retry then re-burned its window, blowing drive budgets to ~950 s.
  2. The COM3 `FileNotFoundError: screenshots/gallery/chat.png` abort was the
     shared-staging race, not a lost capture: both boards' gallery runs purge
     the same `screenshots/gallery` folder, so the non-reference run deleted
     the reference run's staged PNGs mid-publish and the unguarded
     `os.remove()` crashed the suite. (The capture that should have produced
     chat.png had failed short - cause 1 - which is what made the artifact
     missing.)
  3. The s14 palmtop crypt leg probed `_shell_echo` while closing the note
     viewer. That probe can NEVER pass there (the shell does not own input
     between the viewer closing and the leg-menu `list` reopening), and each
     blind `q` retry closed a freshly reopened menu modal, cascading backwards
     through `:palm_back`.
- **Fixes:**
  1. `read_exact` gained a no-progress `stall` window (default = timeout, so
     existing callers are unchanged) under the unchanged absolute `timeout`
     backstop: it fails early only when no byte arrives for `stall` seconds.
     Policy: frame payload 120 s/10 s, screenshot capture 120 s/10 s, SDFX
     pull 300 s/20 s, V13 diag 180 s/10 s. Four host-only canaries
     (`read_exact_self_test`) prove gap-raises-early, trickle-completes, and
     unchanged default behaviour; `capture()` also quiet-drains before a
     retry instead of a blind sleep.
  2. The staging purge runs only on the reference panel, every removal
     tolerates a sibling's removal, and `_publish` records a missing staged
     PNG as the failed check it is.
  3. One `q` after the 4 s arm window, then `[M-SHOWCASE-PALMTOP]` as the
     viewer-closed evidence; a second `q` only when `ui state /b` still
     reports `modal=viewer`. No blind retry. The browser close drivers keep
     their verified q-then-q contract.
- **Firmware observability (same round):** `shell_uart_console_write_bytes`
  yields one tick when the TX ring is full instead of spinning at worker
  priority; the screenshot stream now closes with the `send` path's
  byte-accounted verdict (`screenshot: streamed N/N bytes in T ms (KB/s,
  drain=R)`) and `serial_write_raw` returns the accepted byte count.
- **Root cause of the residual tail (measured 2026-12-12):** with the stall
  window in place the shortfalls shrank to 22-333 bytes and every one was
  ~13 mod 64 bytes - the board stopping mid-frame after a partial USB
  packet. The instrumented capture clone (`tools/repro_s25_capture.py`)
  proved the host side was fine (mirror cost 0.39 s total, reads
  continuous) while one read saw no byte for 10.3 s. Two board-side
  mechanisms, both fixed:
  1. the IDF USJ ISR/writer interrupt-enable is a read-modify-write on the
     same register, and the ISR's no-data branch (which disables
     `USB_SERIAL_JTAG_INTR_SERIAL_IN_EMPTY`) can come out last with bytes
     still queued in the driver TX ring; a framed stream ending with a TUI
     page on the glass then has no follow-up console write to un-stick it.
     `shell_uart_console_rx_end` now forces the drain (wait_tx_done per
     20 ms tick, re-arming the TX interrupt on every timeout, 500 ms
     budget; `drain=R` in the verdict line reports the re-arms);
  2. under sweep load the console task is priority-1 and is starved for
     multi-second windows, so a healthy stream pauses mid-frame for >=10 s.
     The host's no-progress stall must exceed that gap: BMPX payload 45 s
     (prelude window 30 s), SDFX pull 60 s (the SD read path's own O6
     contention tail exceeds 60 s), V13 diag 45 s. The wall clocks are
     unchanged.
- **Verification (2026-12-11/12, both boards):**
  - s14_apps **153/180 on both boards** (was 151/180; the delta is exactly
    the two palmtop legs - "note viewer closed" and "crypt returned to the
    leg menu" - now green on both, no new failures; the remaining 27 are the
    known pre-existing modules-section race class, identical on both boards).
  - s25_apps_gallery **COM6 97/97 (1079.6 s)** and **COM3 98/98 (1043.3 s,
    zero failed attempts)** on the drain firmware - every streaming capture
    and every SDFX snapshot pull succeeded on the first attempt, all PNGs
    staged, drive budgets respected (the pre-fix sweeps burned ~950 s on one
    app's retries).
  - Serial-stream round (`tools/verify_serial_streams.py`) 7/7 on both
    boards: byte-exact 256 KB receive/send, CRC-checked receive, and the
    framed screenshot verdict printing `streamed N/N bytes` at 744 KB/s
    (COM3, 2.4 ms/ms) and 735 KB/s (COM6), `drain=0`.
  - Regressions on the drain firmware: s09_editor 36/36 (COM6) and
    s20_website 12/12 (both boards).
- **Status:** FIXED.


### V31. s14 `_modules`: the exit key raced the menu modal and cascaded the whole section - **FIXED (2026-12-12)**

- **Severity:** HIGH for the release gate (27 of s14's 180 checks failed
  deterministically on both boards; no firmware fault - the suite protocol).
- **Component:** harness (`tools/suites/s14_apps.py::_modules`); firmware
  input routing (`components/shell/shell.c` console reader) only explains the
  mechanism, it is correct as designed.
- **Found on:** 2026-12-12, closing the v1.7.0 verification gaps (the
  "known pre-existing modules-section race class" left by V30).
- **Symptom:** 27 checks failed, byte-identical tails on COM3 and COM6 and
  across runs: `SYS back marker` (the tail shows the app still sitting on its
  drawn dashboard), `SYS returned to the shell`, then every later module's
  start marker (bare `PS /sdcard>` tail - the `launch` line was never
  executed), plus the seven `_companion_deep` top-level checks (menu walk,
  SYS/FILES/NET/FUN/SET deep, rotate submenu) wedged behind the same stale
  menu. After the `_modules` fix removed the cascade, COM6 still lost two
  deep legs (`SET deep (brightness/theme)`, `SET rotate submenu`) - the same
  early-key race inside `_companion_deep` itself (COM6 paints the Settings
  menu slower; its menu presses sent "1"/"3" on fixed sleeps).
- **Root cause (measured on COM6 with raw timestamped reads):**
  `_modules` sent the exit key after a fixed `read_for(2.0)` following the
  start marker. The menu `list` modal opens 3-6 s later (the app first draws
  its TUI dashboard). In that window there is no modal and the worker is
  busy, so the key line is **queued for the command worker**
  (`shell_uart_console_submit_command` -> `execute_command_async`) and can
  never reach the menu; the worker never frees (the app blocks inside the
  list forever), the back marker never prints, and the still-open `list`
  then **drops every following serial line** (an unclaimed line while a
  modal is active is routed to the modal, never queued - shell.c's console
  reader). Every later `launch <NAME>` was eaten by the stale SYS menu:
  whole-section cascade. Later legs only recovered by accident (a later
  blind exit key happened to be consumed by the stale menu as "Back").
  `_companion_deep` failed behind the same wedge, and its own fixed-sleep
  menu presses (`read_for(4..6)` before "1"/"3"/"14") lost the same race on
  the slower-painting COM6.
- **Fix (suite protocol, the V30 palmtop pattern - state, never blind
  retries):** `_wait_modal_state()` polls `ui state /b` as a raw serial line
  (the `ui` prefix is claimable on the console-reader task while a modal
  owns the input or the worker is busy - `command_modal_console_command`;
  polls answered every ~2.2 s in the measurement, never a marker-synced
  `run()` so no echo retries queue behind the blocked worker). The exit key
  is sent only once `modal=list` is confirmed; the menu-closed evidence is
  the same probe reporting `modal=none`, then the real shell echo. If the
  menu never cleared, ONE foreground break cancels the `list`
  (`abort_cancels`) via the existing `_ensure_shell` recovery - the echo is
  still the pass signal. When no menu ever reported open, the exit key is
  NOT sent (sending it would recreate the wedge) and the back-marker check
  is registered as the failure it is, so the check count never depends on
  runtime behaviour. `_companion_deep` got the same gate (`_menu_ready`)
  before every menu press of the walk and the SYS/FILES/NET/FUN/SET deep
  legs, plus an `ask`-state gate before the brightness value (the ask owns
  the next line).
- **Verification (2026-12-12, both boards):**
  - Before (bisect, old protocol): COM3 27 failing checks in the exact set
    above; COM6 `_modules`-only probe 17/23 (CONTACTS/TASKS/TODAY passed by
    the accidental-recovery race); after the `_modules` fix alone, the full
    s14 was COM3 185 PASS / COM6 181/183 (`SET deep`, `SET rotate submenu`).
  - After the full protocol: `_modules` + `_companion_deep` standalone on
    COM6 **40/40**; full `s14_apps` all-green on both boards (see the sweep
    table below).
  - The UI-state polls are the only new serial traffic per leg; no app, no
    firmware source changed.
- **Status:** FIXED.


### V32. The live Wikipedia leg could never render a real article: the DOM byte budget held only 673 nodes - **FIXED (2026-12-12)**

- **Severity:** HIGH for the release gate (harness.md's live hard gate failed
  on both boards; the browser could not render any real article's body).
- **Component:** `p4minishell_config.h` (`P4_CONFIG_DOM_ARENA_LIMIT_BYTES`),
  `components/markdown/dom.c` / `dom_arena.c` (budget accounting).
- **Found on:** 2026-12-12, the first bench session with live Wi-Fi reachable
  (V7/F37's blocker lifted: COM3 joined `nova1` and fetched the real HTTPS
  page). The s21 live leg then failed `live HTTPS full render` on both boards
  with `renderable=1010` and no article text in the dump.
- **Root cause (measured with instrumented host runs of the shipped parser):**
  Each DOM node costs **~6.2 KB** - the v1.7.0 attribute slots
  (href/src/action/srcset/sizes/onclick/onload/bg_src/style plus the 1 KB text
  buffer) all live in `dom_node_t`. The one DOM byte budget
  (`dom_budget_allows`: arena bytes + the accounted calloc fallback) is
  `P4_CONFIG_DOM_ARENA_LIMIT_BYTES` = **4 MB**, so a document could hold only
  **673 nodes** (`PARSE-END nodes=673` in the trace). The live Vector 2022
  page needs ~737 nodes to reach the infobox and ~978 for the feature table;
  the budget exhausted mid-table-of-contents, every later node was dropped
  (`dom_node_new_in` returns NULL at `total >= LIMIT`), and the article body
  never entered the DOM. The documented degradation ("past it, nodes fall
  back to plain calloc") is defeated by the fallback sharing the same 4 MB
  budget. The blank-row collapse (landed earlier this session) was a real
  improvement but not this bug's cause - the pre-collapse render died at the
  same node budget (row 181 vs row 122).
- **Fix:** `P4_CONFIG_DOM_ARENA_LIMIT_BYTES` 4 MB → **8 MB** (≈1345 nodes),
  mirrored in `p4minishell_config.yaml`; the stale "~3.6 KB nodes" comment now
  documents the measured ~6.2 KB. The live article's infobox (737) and
  feature table (978) fit with margin; the 200-row TUI page window only ever
  shows the article's first ~120 rows, so deeper nodes stay below the fold.
  The blank-row collapse (landed earlier this session) is what puts the
  article inside the 200-row page window at all.
- **Verification (2026-12-12, both boards):** s21 with `P4_WIFI_LIVE=1` -
  **17/17 on COM3 and COM6** including `live HTTPS full render`, `live render
  shows the infobox`, `live render shows the article title` and the proof
  screenshot saved (`screenshots/proof/wikipedia_live.png`, `web.png`,
  `wikipedia_live.txt` staged for `tools/publish_proof.py`). Zero compiler
  warnings on both board builds.
- **Status:** FIXED.

### V12. COM3 console flood after a watchdog reset

- **Severity:** HIGH for the bench - the console becomes unusable and every
  marker-synchronised read hangs, so the ladder stalls and the board looks
  wedged. The firmware itself is fine.
- **Found on:** 2026-12-08, while running the full tier on COM3.
- **Symptoms, in order:**
  1. The console flooded with exactly alternating `OK` (0x4F 0x4B) at
     ~512 KB/s - a 4 s read returned 1.8 MB with no other byte. Every
     marker-synchronised harness read then hung (the drain loop keeps
     reading and `strip_ansi` re-scans an ever-growing buffer).
  2. When the board did boot, the SD slot failed: `esp_ldo_acquire_channel:
     can't acquire the channel, already in use` / `bsp_sd_pwr_ctrl_new: failed
     to acquire SD IO LDO channel` / `vfs_fat_sdmmc: slot init failed (0x107)`.
  3. `esptool` reports `A serial exception error occurred: Write timeout`
     while the flood is on.
- **Root cause (measured, 3/3 each way):** the reset flavour. On the
  JC1060P470C, `esptool --after watchdog-reset` leaves the USB-Serial-JTAG
  peripheral in a state where the application's first console write makes it
  emit the flood; `--after hard-reset` (RTS) starts the image cleanly with a
  prompt. The harness (`tools/shell_session.hard_reset`) used the watchdog
  reset, so every `NEEDS_CLEAN_BOOT` reboot wedged COM3. The m5stack_tab5 is
  unaffected, which is why only COM3 wedged. Not the V9 wedge: no
  `CORRUPT HEAP`, no `gdb stub`, no panic.
- **Fix:** `hard_reset()` now uses the RTS hard reset and verifies the result
  with a new `console_state()` probe (`flood` / `output` / `silent`),
  retrying up to three times. No watchdog reset is used anywhere.
- **Verification:** 3/3 resets clean (`ok=True state=output`), and the `data`
  suite - which previously hung for over an hour - now runs.
- **Status:** FIXED.

### F53. Long-sweep heap exhaustion / editor unnamed-buffer fault - **FIXED (v1.4.1)**

- **Severity:** HIGH (release gate; no data loss)
- **Components:** transcript/LVGL spans and timers (`components/shell`,
  `components/windows`, `components/editor`), command worker/stdio,
  `components/audio`, the p4test runner.
- **Symptom 1 (Tab5):** a long batch/pkg sweep exhausted internal RAM; the
  next `fopen` aborted in newlib `__sfp`. The transcript span group was the
  dominant consumer (384 spans × ~80 B) and the fallback history save opened
  a FILE while the heap was at the failure floor.
- **Symptom 2 (both boards):** the editor's second/unnamed session or a
  recover-section open faulted with `MEPC 0xcececece` in `lv_timer_exec`
  (freed timer callback), or `edit` refused a file with an I/O error after
  `s08_display` because the 4 KB DMA bounce allocation failed.
- **Root causes and fixes:**
  - Transcript span cap 384 → 192 → 96 → **64** and window rows 128 → **40**;
    the emergency scrollback trim is **silent** (no on-screen
    `[history trimmed ...]` marker), triggers only below **2 KB** free
    internal RAM, and **rebases/drops click/link rows** so `ui link` can
    never fire a command from a different row.
  - httpd autostart requires a **24 KB** internal block (explicit `httpd
    start` unaffected); the debounced history save skips when free internal
    is below **8 KB** and retries on the next tick.
  - Editor: the cursor blink timer is **persistent** (created once, paused
    on close) so no timer is deleted during `lv_timer_exec`; every
    `lv_async_call` from a worker/serial task is issued under the recursive
    LVGL port lock (`editor_async_call`); load/save fall back to a **128-byte
    dynamic DMA** block when the 4 KB chunk is unavailable; stale autosave
    crash files are swept before sessions; screenshots retry without Ctrl-C.
  - Audio: the I2S/codec init is gated on **9 KB largest / 10 KB free**
    DMA-capable internal RAM *before* `bsp_audio_codec_speaker_init`; a
    refusal is muted, not an error, and never reaches the driver's
    failed-slot path (which faulted).
  - Harness: `cls` now clears click regions; `ui links /clear` provides an
    explicit reset; s10 uses it and checks preview output line-wise; s17
    fetches over loopback; the runner starts memory-sensitive areas
    (`editor`, `input-ui`, `power-audio`, `apps`, `browser`, `http`) from a
    clean boot when internal < 12 KB or DMA < 9 KB, and always for those
    areas (SD state persists).
- **Verification (v1.4.1):** the full tier passes on COM3 and COM6; the
  editor, input-ui, power-audio and browser suites pass both standalone and
  after the display/editor pairs; unit tests and boot logs are clean.

### F43. Firmware "brick"/boot-loop: application BSS relocated to PSRAM by a local ESP-IDF patch — **FIXED, verified on hardware**

- **Severity:** CRITICAL (every board reset-looped after flashing; the USB-Serial/JTAG
  console re-enumerated instead of booting; boards had to be kept in download mode to
  stay connected)
- **Component:** build — the local ESP-IDF tree
  (`components/esp_system/ld/ld.dram.sections`), plus a redundant, inert
  `components/event_bus/linker.lf`
- **Board:** `jc1060p470c` (COM3), `m5stack_tab5` (COM6)
- **Found on:** 2026-10-19, recovery pass after a v1.3.2 feature round
- **Symptom:** after flashing, the board never reached the shell. A hard reset dropped
  the chip into download mode (`rst:0x17 (CHIP_USB_UART_RESET)`,
  `boot:0x206 (DOWNLOAD(USB/UART0/SPI))`, `waiting for download`); with the port open
  the console produced no app output. On the console-less path the USB device
  re-enumerated repeatedly ("connect/disconnect").
- **Root cause:** to work around an internal-RAM BSS overflow, the `.dram1.bss` block in
  the local ESP-IDF linker script was rewritten to
  `*(.bss .bss.* … .sbss …) > ext_ram_seg`, moving **all** application BSS (284 KB) from
  internal `dram_high_seg` (0x4FF40000) to PSRAM `ext_ram_seg` (0x48000000). The linked
  ELF then carried a `LOAD 0x48000000 filesz 0 memsz 0x45588` segment — but a NOLOAD
  segment is not emitted into the app image, so the 2nd-stage bootloader saw no PSRAM
  load target and never brought PSRAM up. `call_start_cpu0` then faulted while zeroing
  `_bss_start_high`. Placing `.sbss` in PSRAM is also invalid (gp window). A second copy
  of the same idea lived in `components/event_bus/linker.lf`, which is **inert**: ESP-IDF
  only applies a component fragment declared via `LDFRAGMENTS` in `idf_component_register`.
- **Fix:**
  - Restored `components/esp_system/ld/ld.dram.sections` to the pristine ESP-IDF v5.5.5
    content (`.dram1.bss > dram_high_seg` with `mapping[dram0_bss] mutable[dram0_bss]`).
  - Deleted the inert `components/event_bus/linker.lf`.
  - Kept every feature, but moved the new fixed-capacity tables out of `.bss` into
    lazily-allocated PSRAM (`p4heap_calloc_any()`, PSRAM-first with internal fallback):
    the event-bus topic/subscriber pools, the state-machine pool, the HTTP cookie jar,
    and the browser history/bookmark tables.
- **Verification:** firmware **and** `test/` build 0 errors / 0 warnings on both boards;
  COM3 boots `boot:0x20f (SPI_FAST_FLASH_BOOT)`, SD ready, AUTOEXEC runs, Wi-Fi starts,
  and the boot log carries no `E (`/`W (` lines; internal BSS is now
  `.dram0.bss` 26,640 B + `.dram1.bss` 228,240 B (~34 KB `sram_high` headroom) instead of
  284 KB in PSRAM.

### F44. Intermittent boot Wi-Fi/SDIO failure from the async boot-script task — **FIXED, verified on hardware**

- **Severity:** HIGH (Wi-Fi and the hosted C6 link silently failed to start on ~10–30 % of
  boots; `E wifi: Failed to start Wi-Fi background task` and a storm of
  `E sdmmc_common: sdmmc_allocate_aligned_buf: not enough mem` /
  `eh_host_port_sdio: sdmmc_card_init failed`)
- **Component:** `components/boot` (async boot-script task) vs `components/networking`
  (Wi-Fi/C6 bring-up), root-caused with a temporary boot-RAM probe in `main.c`
- **Board:** `jc1060p470c` (COM3), `m5stack_tab5` (COM6)
- **Found on:** 2026-10-19, boot-RAM pass after F43
- **Symptom:** most boots were clean, but some failed the Wi-Fi background task creation
  (`xTaskCreate` of a 12 KB internal stack) and/or the hosted-C6 SDIO card init
  (`sdmmc_allocate_aligned_buf: not enough mem`). `boot_regression` was 7–9/10.
- **Root cause:** `boot_on_sd_first_mount` runs CONFIG.SYS/AUTOEXEC.BAT on a separate
  `bootscript` task with a **16 KB internal stack**, so a slow script never blocks the
  mounting task. That stack is reclaimed by the idle task only after the task
  self-deletes — which can overlap `networking_init()`. The probe showed internal free
  dropping from 28,008 B (after `usb_init`) to 8,440 B (inside `boot_run_startup`) and back
  to 26,332 B (before `networking_init`) asynchronously; when the script ran long, the
    12 KB Wi-Fi task and the C6 SDIO DMA scratch buffer could not be allocated.
- **Fix:**
  - `boot_wait_script_idle()` (`components/boot/boot.c`, declared in `boot.h`): a bounded
    wait for the boot-script task to finish, called from `main.c` right after
    `boot_run_startup()` and before `networking_init()`, so the C6 bring-up starts on a
    settled heap.
  - `networking_start_task_retry()` (`components/networking/networking.c`): the Wi-Fi
    background/connect task creation retries briefly (up to 1 s) instead of dropping Wi-Fi
    for the whole boot when internal RAM is transiently held.
- **Verification:** `boot_regression COM3 10` and `COM6 10` both **10/10 clean** (and 6/6
  each concurrently); unit suite **585/0** on both boards; 0 build warnings.

### F28. Constant white noise from the Tab5 speaker since v1.3.0 — **FIXED, verified on hardware**

- **Severity:** HIGH (speaker unusable at any volume; survived `volume` and factory reset)
- **Component:** `components/audio/` + Tab5 `board_bsp` + vendored `esp_codec_dev`
- **Board:** `m5stack_tab5` (COM6); reference board (COM3) unaffected by the hiss
  (its amp is codec-driver-owned) but shared the duplex defect below
- **Symptom:** constant white noise from boot; `volume` and factory reset had no effect.
- **Root cause (two coupled v1.3.0 changes):**
  1. The new `audio output` routing applied the resolved route on every codec
     ensure, and the boot pre-warm (`audio_init()` in `main.c`) plus
     `bsp_audio_codec_speaker_init()` latched the NS4150B amp ON from boot —
     while the I2S double-disable fix in the same release left the I2S clocks
     stopped while idle. A powered-but-clockless ES8388 idles as hiss.
  2. Found while verifying with the new mic probe: a microphone record parks
     the shared TX channel (duplex clock master) and never stood it down, so
     the next `tone`/`wavplay` open reconfigured a running channel and failed
     (`I2S_IF: Failed to reconfig STD slot`, playback dead until reboot).
- **Fix:**
  - Amp gated to the playback window only (mute-at-boot invariant, pure
    `audio_amp_should_enable()` predicate, unit-tested): enabled after
    `esp_codec_dev_open()`, muted before every close; `volume`/mode/config
    changes at rest never power the amp; `audio stop` mutes immediately; the
    Tab5 `bsp_audio_codec_speaker_init()` no longer touches the amp.
  - Playback standardized on the M5Stack-proven 48 kHz stereo path
    (`P4_CONFIG_TONE_SAMPLE_RATE_HZ`, stereo-duplicated PCM; WAVs play at
    file rate); post-open the Tab5 programs M5Unified's ES8388 speaker
    register sequence (separate ADC/DAC clocks, DAC mixers, LOUT volumes)
    through a cached I2C handle with read-back (`bsp_audio_codec_speaker_
    post_open`, no-op `NOT_SUPPORTED` on other boards), plus an explicit
    output unmute per play.
  - New `mic level [ms]` / `mic hear <freq> [ms]` / `mic audit [freq]` /
    `mic selftest` verbs (ES7210 on the Tab5, ES8311 on the reference
    board): room levels, a Goertzel tone detector, a lag-immune end-to-end
    speaker audit (waits for actual streaming, retries up to 3 takes) and an
    amp-on vs amp-off hiss verdict that always leaves the amp off; plus
    `audio diag` (live ES8388 register dump).
  - Vendored `audio_codec_data_i2s.c` duplex park/unpark patch (tracked in
    `tools/managed_patches.patch`): the record path still parks TX for the
    duplex clocks but stands it down on record stop (and a stale park is
    dropped before any playback reconfig), with no disable-idle log spam.
- **Verification (COM6 + COM3, focused runs only):** all four builds
  (firmware + `test/`, both boards) 0 errors/0 warnings; fresh-boot serial
  logs 0 ESP_LOG W/E on both boards; boot is silent (operator-confirmed);
  `tone 440` + `tone 880` both audible by ear; `mic audit` reports
  `speaker plays` repeatedly and `audio diag` shows the M5 register state;
  `wavplay`→`mic`→`tone`→`selftest`→`wavplay` in every order with zero `E()`
  lines on both boards; COM3 `mic selftest` reports clean.
- **Known residual (observation, not a bug):** playback start can jitter by
  ~1 s+ on a loaded system and host serial round-trips lag under the same
  load, so a single fixed-window acoustic check can miss the tone; `mic
  audit` compensates (streaming handshake + best-of-3). The 440 Hz band
  couples weakly into the onboard mics in some acoustics, so the audit
  defaults to 880 Hz.

### F27. Transient crash in long mixed sweeps - **CLOSED 2026-12-13 (exit gate met: 3 consecutive clean full sweeps + dogfood + boot soak)**

- **Closure evidence (2026-12-13):** `f27_sweepC` GREEN - banked #3 (0 FLAKY, no
  board differential, no slow checks) on top of `f27_sweepA` (#1) and
  `f27_sweepB` (#2); dogfood soak 15 min each on COM3 and COM6 with no
  high-severity anomalies; boot soak 20/20 clean on both boards
  (`f6_totals=clean`). The exit gate below is satisfied.

- **Owner's counting rule (2026-12-13, binding for the exit gate):** a sweep
  run that fails because of a **harness** issue (suite expectation, marker
  parse, missing artifact path, runner bug, held port) does **not** reset the
  three-sweep count: fix the harness and resume - the clean sweeps already
  banked keep standing and the failed run simply does not count. Only a
  failure attributable to **firmware** (panic, watchdog, crash, or a
  firmware-behaviour check failing) resets the count to #1. An **ambiguous**
  failure class is treated conservatively as firmware. Pass-on-retry (FLAKY)
  quarantines inside a verdict-OK run are recorded but do not fail the run.
- **2026-12-12/13 exit-gate session ledger (all runs `--tier full --fail-fast
  --retry 1`, both boards, `P4_WIFI_LIVE=1`):**
  - `f27_sweep1b` GREEN - banked #1 (1 FLAKY: input-ui pass-on-retry).
  - `f27_sweep2` fail - **harness**: the s07 epub-manifest index check read a
    prompt-glued line (fixed: prompt-stripped parse). Not counted, no reset.
  - `f27_sweep1c` GREEN - banked #2 (1 FLAKY: smoke pass-on-retry).
  - `f27_sweep2b` fail - **firmware**: s25 gallery streaming tails 13/141
    bytes short with no byte for >=60 s - the USJ TX-ring drain trusted a
    stale tx-done and never re-armed (fixed: verified-idle drain, budget
    2 s). Reset to #1.
  - `f27_sweep1d` GREEN - banked #1 (2 FLAKY: smoke, canvas pass-on-retry).
  - `f27_sweep2c` fail - **harness/infra**: COM3 port held by another
    process (PermissionError), the board was healthy. Not counted, no reset.
  - `f27_sweep2d` fail - **firmware**: the same streaming tails again at the
    raised stall windows (13/141 bytes, then permanent silence - the stuck
    bytes never arrived across minutes of later commands). Reset to #1;
    verified-idle TX drain landed.
  - `f27_sweep1e` GREEN - banked #1 (2 FLAKY: smoke = the harness help-check
    indent brittleness, fixed after; input-ui pass-on-retry).
  - `f27_sweep2e` fail - **ambiguous, treated as firmware (conservative)**:
    COM3 smoke's help-usage check lost one indent byte to a prompt/usage
    interleave; fixed harness-side (prompt-stripped, usage-line check) and
    restarted from #1.
  - `f27_sweepA` GREEN - banked #1 (1 FLAKY: input-ui pass-on-retry - the
    s10 transcript-selection state race, never failed a run).
  - `f27_sweepB` GREEN - banked #2 (1 FLAKY: data pass-on-retry - one SDFX
    push's READY frame hiccup, recovered in-sweep).
  - `f27_sweepC` GREEN - banked #3 (0 FLAKY; no board differential, no slow
    checks). Three consecutive clean full sweeps under the counting rule.

- **Resolution (2026-09-30, v1.3.0 hardware pass):** two deterministic faults
  were found and fixed, and they account for the F27 class:
  1. **Boot crash applying `CURSOR=`/`CURSOR_BLINK=` from CONFIG.SYS** — a
     `Load access fault` in `get_local_style` ← `windows_input_cursor_style`
     (`components/windows/windows.c`) from sampling the input-line pointer
     before taking the LVGL port lock (TOCTOU against a concurrent UI rebuild).
     Both cursor accessors now read under the lock. This was 5/6 boots
     panicking; now 20/20 clean on both boards.
  2. **CPU-bound batch app starved IDLE0 into a task-watchdog abort** — a tight
     `for`/`while` loop or gfx animation ran the command worker without ever
     blocking, so IDLE0 never ran and the watchdog fired mid-app
     (`launch GFXTOOL` reproduced it). `batch_run_nested` now yields at most
     once a second. This removed the `s14_apps` task-watchdog seen here.
  With both fixes the full sweep is clean **3 consecutive** on COM6 and COM3,
  `boot_regression.py COMX 20` is 20/20 clean on both, and `dogfood.py` passes
  on both. The historical detail below is kept for the record.
- **Recurrence (2026-11-03, RSS round):** the same signature reappeared once in a
  full COM6 sweep - `task_wdt: IDLE0 (CPU 0)` with `CPU 0: shell_cmd` during
  `launch GFXTOOL`, immediately after `[M-GFXTOOL-IMG]`. `s14_apps` passes 127/127
  on an isolated re-run and COM3 is unaffected, so it stays transient. The yield
  throttle in `batch_run_nested` is one second; the remaining suspects are a single
  command that blocks longer than the watchdog window (`gfx save` / `gfx image` on
  a slow card) and the Tab5's marginal C6 SDIO link (F6). Tracked by the roadmap's
  two-board stability exit criterion, which asks for three clean full sweeps.
- **Severity:** HIGH (crash/reboot under sustained mixed load; not reproduced
  on any targeted re-run yet)
- **Component:** under determination — the F26 transcript pump, esp_hosted
  under load (F6-class), or a pre-existing load-path fault
- **Board:** m5stack_tab5 (COM6)
- **Found on:** 2026-09-22, firmware from the F6/F26 pass
- **Bring-up update (2026-09-29, v1.3.0 hardware pass):** the full
  `tools/p4test_run.py COM6` sweep is now generally clean (13/13 suites) and
  `s14_apps` passes on repeated isolated runs; one full sweep still wedged in
  `s14_apps`' `_deploy` (the board stopped answering `receive` with no panic or
  reset, `!= RX READY`, then recovered on the next boot). No ESP_LOG W/E and no
  reset cause were captured. Several consecutive clean full COM6 sweeps after
  that (including 15/15 clean boots) mean the fault is still intermittent and
  not yet root-caused. The new firmware fixes (Tab5 PSRAM-stack bring-up tasks,
  batch/delayed-expansion bugs) removed the deterministic failure modes found
  during the pass; this residual stall remains the exit gate.
- **Symptom:** three consecutive full `p4test_run COM6` sweeps each lost the
  suite running after `perf`/near the end — sweep 1: `Guru Meditation`
  detected in `s07_data` right after the `appconfig path` check; sweep 2:
  `Task watchdog` detected during `s14_apps` immediately after `launch BOUNCE`
  completed; sweep 3: no panic marker, but `s14_apps` setup shows the signature
  of a silent reboot (prompt cwd reset to `PS \>`, `mkdir APPS` marker timeout,
  then four `receive … no READY` / `timed out waiting for data` failures).
  All targeted re-runs (short sequences and even the exact suite combos) pass
  cleanly; boards always recover on the next boot.
- **Repro attempts (all CLEAN):** `--only s07_data` (93/93), targeted
  appconfig/temp/alarm sequence, `--only s06_batch,s07_data` (202/202),
  `--only s01_smoke,s05_storage,s06_batch,s07_data` (267/267),
  `--only s14_apps` (90/90), `--only s13_perf,s14_apps` (106/106).
- **Sweep 1 (2026-09-23, F26-windowed build):** full `p4test_run COM6` —
  **no F27 crash** (zero `rst:0x`, no panic/WDT). Suite FAILED on 3 non-F27
  issues that are now fixed:
  1. **Batch engine bug:** `call :label` in `while`/`for` loop bodies set
     `s_goto_pending`, which loops misinterpreted as "break" — only 1 iteration.
     Fixed by adding `shell_execute_call_label_inline()` that executes label
     bodies directly (bypassing the goto mechanism). BOUNCE now runs 240 frames;
     GFXTOOL reaches `[M-GFXTOOL-DONE]`.
  2. **s14_apps TypeError:** `marker in tail` with `str`/`bytes` mismatch in
     `_palm` (line 507). Fixed: `marker.encode() in tail`.
  3. **s13_perf `_stat_line`:** returned first `gfx stats:` match (= reset
     echo), not the real stats line. Fixed: returns last match.
  4. **s12_power_audio:** expected `battery.detail:` on INA226 boards that print
     `battery.gauge:`. Fixed: accepts either format.
- **Sweep 2 (post-fix):** 8/11 suites passed with zero failures (smoke through
  connectivity); sweep timed out before reaching power-audio/perf/apps.
- **Next step:** 3/3 fresh full `p4test_run COM6` sweeps on the fixed build.
  The reset-cause instrumentation (`session.rst_cause_strings` → `boot_causes`)
  is in place; if a crash reproduces, the cause is classified (WDT vs PANIC vs
  INT) before tuning `P4_CONFIG_TRANSCRIPT_APPLY_TICK_MS` or adding an apply
  work budget.
- **Context / suspicion:** matches the F6-A residual note ("the Tab5 still
  wedges late in a full p4test sweep under sustained load — the C6 link is
  marginal"): a reboot-less stall or SDIO storm under sustained SD+host traffic
  then escalates to the watchdog. A second candidate is the F26 render pump:
  during heavy batch output the LVGL task now runs an apply every tick
  (10 ms) at near-100 % duty, so a starved task fits too. The v1.2.0 sweeps
  (pre-pump) completed 11/11 on COM6, so the pump is the prime NEW variable,
  unproven.

---

### F29. `comp` builtin shadowed by `alias comp=COMPANION.BAT` — **FIXED, verified on hardware**

- **Severity:** MEDIUM (a DOS file verb silently launched the Companion menu app)
- **Component:** `apps/companion/ALIASES.BAT` (shipped convenience aliases)
- **Board:** jc1060p470c (COM3)
- **Found on:** 2026-10-05, DOS-parity hardware pass
- **Symptom:** typing `comp a.txt b.txt` ran `COMPANION.BAT` (title `P4 Companion`,
  `[C-MENU]`) instead of the byte-compare verb; the menu then owned the console
  until option `6` (`[C-EXIT]`). `fc` worked because no `FC*.BAT` exists.
- **Root cause:** the shipped `ALIASES.BAT` defines `alias comp=COMPANION.BAT`
  and aliases win over builtins. Nothing in the repo used the `comp` short name
  (drivers and suites invoke `COMPANION`; `p4` remains as the short alias).
- **Fix:** removed the `comp=` line from all four shipped `ALIASES.BAT` files
  (`apps/companion|adventure|mood|notes/`, same content) with an explanatory
  comment. Boards pick it up on the next `push_sd` / alias reload;
  live workaround is `alias comp=` (deletes the alias for the session).
- **Verification (COM3):** after `alias comp=`, `comp hwprobe.txt hwprobe2.txt`
  prints the DOS offset/byte report (`Compare error at OFFSET 0`, `10
  mismatches - ending compare`); bare `comp` no longer enters the menu.

### F30. `debug poke` guard unsatisfiable on ESP32-P4 — **FIXED, verified on hardware**

- **Severity:** HIGH (the verb could never succeed: every address refused)
- **Component:** `components/shell/shell.c` (`shell_debug_addr_writable`)
- **Board:** jc1060p470c (COM3), unit suite
- **Found on:** 2026-10-05, DOS-parity hardware pass (via a new unit test)
- **Symptom:** `debug poke <addr> <bytes>` always refused, even for plain DRAM,
  while `debug peek` on the same address worked.
- **Root cause:** the guard used `esp_ptr_executable()` to exclude code, but on
  ESP32-P4 the IRAM0/DRAM0 SRAM window is unified (`SOC_IRAM_* == SOC_DRAM_* ==
  0x4FF00000..0x4FFC0000`), so IDF reports *every* RAM byte executable (ditto
  PSRAM via the SPIRAM branch). The unit test asserting writable-TRUE on a
  `.bss` cell failed on device, proving it.
- **Fix:** the guard now refuses only distinguishable code windows (flash IROM
  + mask ROM + RTC fast memory via `SOC_*` ranges in `shell_debug_addr_known_code()`).
  The YES gate and the audit log remain the protection for ordinary RAM. Header
  docs (`shell.h`) and `command.md` updated to match.
- **Verification:** unit suite 507/507 on COM3 with a new writable-TRUE
  assertion on a DRAM cell (code addresses still refused); `debug poke 0 00`
  still refuses with the audit warning on hardware.

### F31. `find` search header and summary leak into `>` redirects — **FIXED, verified on hardware**

- **Severity:** LOW (cosmetic file pollution when filtering into a file)
- **Component:** `components/storage/storage_text.c` (`find` text search)
- **Board:** jc1060p470c (COM3)
- **Found on:** 2026-10-05, DOS-parity hardware pass
- **Symptom:** `find <text> <file> > out` writes the `---------- <path>` header
  line and the `find: N match(es)` summary line into `out` along with the
  matches. The header also bypasses `/V` (it is printed unconditionally for
  file searches), so `find /V ... > out` still pollutes. During this campaign
  that exact mechanism appended junk lines to CONFIG.SYS (recovered from the
  trash backup; board left pristine).
- **Repro:** any `find <text> <file> > <newfile>`, then `type <newfile>`.
- **Fix:** new `shell_redirect_capture_active()` predicate (`shell.c/h`);
  `find` text search skips the header under redirect, prints a bare count for
  `/C`, and drops the summary otherwise. Interactive output is byte-identical.
- **Verification (COM3):** `find hello f > F.OUT` + `type` shows matches only;
  `find /C … > F.OUT` shows a bare `1`; interactive form unchanged.

### F32. `findstr` regex anchors eaten (`"^find:"` searched `find:`) — **NOT A BUG, documented**

- **Severity:** TRIVIAL (confusing at first sight, no data impact)
- **Component:** shell caret escapes (`components/shell/shell.c`), not findstr
- **Board:** jc1060p470c (COM3)
- **Found on:** 2026-10-05, DOS-parity hardware pass
- **Symptom:** `findstr /R "^find:" CONFIG.SYS` printed `findstr: path not found
  find:` before the real matches — looked like findstr probed the pattern as a
  file.
- **Root cause:** the shell consumes `^c` as a one-character escape *everywhere
  except single quotes* (`shell_unescape_carets_in_place`), so findstr really
  received `find:`. Its "path not found" was then correct (no such file).
- **Resolution:** documented in `command.md` (findstr section): use `^^` for a
  literal caret in double quotes, or single quotes (`findstr /R '^find:'`).
  No code change; caret escapes are intentional DOS-adjacent behavior.

### F33. `DEVICE=<bad>` warns twice at boot — **FIXED, verified on hardware**

- **Severity:** TRIVIAL (one extra boot line for a config typo)
- **Component:** `components/boot/boot.c` (`boot_handle_device` + caller)
- **Board:** jc1060p470c (COM3)
- **Found on:** 2026-10-05, DOS-parity hardware pass
- **Symptom:** `DEVICE=FLOPPY` in CONFIG.SYS prints both the specific refusal
  (`DEVICE: only DEVICE=USB is supported ...`) and the generic
  `config: unknown directive "DEVICE", skipped` + `W boot: Unknown CONFIG.SYS
  directive`. Good values (`DEVICE=USB`) are quiet and verified to set
  `usb.msc.automount: on`.
- **Suggested fix:** skip the generic unknown-directive warning when the DEVICE
  handler already reported (return-value contract already exists).
- **Fix:** removed the `boot_warn_unknown("DEVICE")` call after the specific
  refusal (the dispatcher stays silent for DEVICE, so exactly one line
  remains).
- **Verification (COM3):** `DEVICE=FLOPPY` boot shows only the specific
  refusal line; CONFIG.SYS restored pristine afterwards.

---

### F34. Tab5 command worker creation failure (deterministic boot brick) — **FIXED, verified on hardware**

- **Severity:** CRITICAL (Tab5 booted to a dead shell: every command answered
  `shell: Command worker not initialized`)
- **Component:** `main/main.c` boot order vs Tab5 heap (`components/command/command.c`)
- **Board:** m5stack_tab5 (COM6); jc1060p470c unaffected
- **Found on:** 2026-10-06, deferred-hardware gate (first Tab5 flash of the round)
- **Symptom:** `E p4minishell: Failed to create command worker task` on every
  boot; shell prompt alive but nothing dispatches. Persistent across reboots.
- **Root cause:** the 32 KiB worker stack (`xTaskCreate`) needs one contiguous
  internal-RAM block, but `display_init()` (1280x720 LVGL heap) runs first and
  fragments/eats it — measured 95,943 free / 32,756 largest vs 32,768 needed
  (fails by 12 bytes; any layout shift detonates it). Reference board has
  ~35 KiB+ more headroom (smaller panel) and survived. Unit-test app boots
  fine (516/516 on the same board), exonerating hardware.
- **Fix:** create the shell core + command worker *before* display bring-up in
  `app_main()` (neither depends on the display; transcript memory is
  shell-owned, rendering is lazy). Stack size untouched (no overflow-risk
  change); PSRAM static stacks stay bg-only because the main worker runs OTA
  flash writes, during which PSRAM is inaccessible.
- **Verification:** Tab5 boots to a working shell; 10/10 `boot_regression`
  clean on both boards; full shell sweeps green on both.

### F35. Portal SoftAP brownout-reboots USB-powered boards — **MITIGATED, verified on hardware**

- **Severity:** HIGH (reproducible `E BOD` + `rst:0x3` seconds after AP start)
- **Component:** `components/portal/portal.c` (AP RF power)
- **Board:** jc1060p470c (COM3), 3/3 reproductions
- **Found on:** 2026-10-06, portal hardware bring-up
- **Symptom:** `wifi setup on` prints `captive portal active`, then Brownout
  detector fires and the board reboots. Full-power AP beacons are a continuous
  current draw the USB rail cannot sustain alongside display+SD+PSRAM.
- **Mitigation:** cap AP TX power (`P4_CONFIG_PORTAL_AP_TX_POWER_QDBM`, 13 dBm
  default, pre-value restored on stop); best-effort on hosted stacks. Zero
  brownouts in ~15 min AP-on time after the cap, including a full 300 s
  timeout run. Underlying cause is board power budget, not firmware logic.
- **Also fixed alongside:** `set_config(AP)` ran before `set_mode(APSTA)` and
  failed with ESP_ERR_WIFI_MODE (portal could never start); order corrected.
  `wifi setup on|off` now serializes against the background boot init through
  the init-task claim instead of racing `esp_wifi_init`.

---

### F36. File-loaded PEM never reaches the trust store (`-0x2180`) — **FIXED, verified on hardware**

- **Severity:** HIGH (every `certs add *.pem` / boot-loaded PEM silently inert;
  only DER-converted input worked, because the converter counts the NUL)
- **Component:** `components/certs/certs.c` (`certs_load_sd_store`)
- **Board:** jc1060p470c (COM3)
- **Found on:** 2026-10-06, deferred-hardware round (mosquitto.org CA failed
  to load while its DER twin succeeded)
- **Symptom:** `certs add mosquitto.org.crt` (byte-canonical PEM) →
  `mbedtls_x509_crt_parse of global CA cert returned -0x2180`, store stays
  inactive. The byte-identical DER converts and activates fine.
- **Root cause:** mbedTLS sniffs PEM-vs-DER by testing `buf[len-1] == '\0'`
  (`x509_crt_parse`); the file path passed the file size (ending `\n`), so
  PEM input was DER-parsed. One bad entry poisons the whole `set_global`
  call (all-or-nothing).
- **Fix:** length passed to `esp_tls_set_global_ca_store()` now includes the
  terminator; the heap buffer is oversized by one byte to host it permanently.
- **Verification (COM3):** mosquitto.org CA PEM loads → store ACTIVE;
  `certs info` counts exact.

### F37. Live network E2E blocked by bench topology — **TRACKED (no firmware fault)**

- **Severity:** MEDIUM (feature-complete code without live proof)
- **Component:** bench, not firmware (`net tls`, `pim net`)
- **Found on:** 2026-10-06, deferred-hardware round
- **Symptom:** no TLS endpoint is reachable from any board position: `camera`
  LAN and phone hotspot both allow DNS + ICMP + HTTP:80 only (443/1883/8883
  RST; TLS ClientHello dies with `-0x2700`); board↔dev-PC unrouted on both.
  `test.mosquitto.org` additionally uses a private CA (desktop stores reject
  it too — fetch `mosquitto.org.crt` for any live test).
- **Standing:** unit + refusal-path + CA-store-live coverage holds. Local
  amqtt+Radicale bench tooling exists (`tools/radicale_fixture.py` verified
  locally: 207 + 4 hrefs); rerun the live legs wherever a full-route bench
  appears. Single unexplained board reboot during Wi-Fi bring-up also noted
  (one data point, possibly power; watch for recurrence).

### F38. Double-glyph set in ansi_palette.h duplicated singles — **FIXED, verified on hardware**

- **Severity:** HIGH (wrong box rendering on every TUI draw)
- **Component:** `components/ansi/ansi_palette.h` (double/rounded box macros)
- **Found on:** 2026-10-07, TUI round
- **Symptom:** `SH_BOX_*2` and `SH_BOX_*R` macros duplicated the single-glyph
  bytes (e.g. `X2` had `T2` bytes, `T2`/`B2`/`L2`/`R2` decoded off-spec).
  `tui_draw_box` with `double` or `rounded` rendered single lines.
- **Root cause:** copy-paste error in `ansi_palette.h` when extending the
  box-drawing set; the double/rounded codepoints were not the true CP437
  doubles (U+2550–U+256C).
- **Fix:** replaced all 8 double/rounded macro byte sequences with correct
  UTF-8 for U+2550 (═), U+2551 (║), U+2554 (╔), U+2557 (╗), U+255A (╚),
  U+255D (╝), U+2560 (╠), U+2563 (╣), U+2566 (╦), U+2569 (╩), U+256C (╬),
  and rounded variants; added inline comments with codepoint numbers.
- **Verification:** `tui selftest palette` (unit `test_tui_selftest_palette_clean`)
  now passes on COM3 and COM6; box draws on both boards render correct
  double/rounded lines. 4/4 images zero warnings; unit suite 516/516 both
  boards; boot regression 10/10 both boards; shell sweeps clean.

### F39. Tab5 screenshots exceed the image-viewer caps — **FIXED, verified on hardware**

- **Severity:** MEDIUM (screenshot→view round-trip broken on one board)
- **Component:** image caps (`components/gfx/gfx.h`, `p4minishell_config.h`)
- **Found on:** 2026-10-07, modal round (new `screen run type=image` s06
  coverage failed on COM6 while passing on COM3)
- **Symptom:** `screenshot X.BMP` on the Tab5 captures 1280x720 RGB565
  (~2.7 MB), but `image show` / `view` / `screen run type=image` refused it
  (`image: cannot open`): `GFX_IMAGE_MAX_W/H` (1024x640) and
  `P4_CONFIG_IMAGE_MAX_BYTES` (2 MiB) predate the Tab5 target.
- **Fix:** `GFX_IMAGE_MAX_W/H` → 1280x1280 (covers 1280x720 landscape and
  720x1280 portrait; worst-case decode 3.2 MB PSRAM, well within budget),
  `P4_CONFIG_IMAGE_MAX_BYTES` → 4 MiB. All cap uses are validation bounds +
  PSRAM allocs — no stack/static impact.
- **Verification:** `screen run type=image` over an on-device screenshot now
  opens and auto-closes (EL 0) on COM6; `s06_batch` 142/142 on COM3 and COM6.

### F40. s14 ADVENT moves + TCMD quit fail only in full-suite runs — **FIXED in harness, verified on hardware**

- **Severity:** HIGH (s14 red on hardware; no firmware fault)
- **Component:** harness (`tools/p4test/screenshot.py::capture()`,
  `tools/p4test/device.py::screenshot()`, `tools/suites/s14_apps.py::_screenshot`)
- **Found on:** 2026-10-09, s14 `apps` full-suite runs on COM3 (3/3 failed the
  ADVENT moves and TCMD quit; every standalone and bisect probe passed)
- **Symptom:** in full-suite runs ADVENT printed `[M-ADV]` then every move
  failed as `Unknown command: n` (shell owned the input); TCMD likewise never
  reached `[M-TCMD-DONE]`. Standalone `launch ADVENT` + moves passed 8/8.
- **Root cause:** s14 screenshots ADVENT immediately after `[M-ADV]`, while
  the game still owns the serial input (drawing, pre-`ask`). The swallowed
  screenshot line yields no `streaming` prelude, so the capture retry sent
  Ctrl-C ("foreground break"), which aborts a batch at a line modal: the game
  died (`^C`, shell prompt back), the retry screenshot then succeeded at the
  shell, and all later moves hit the shell. Proven live: Ctrl-C at `ask`
  reproduces the exact signature; a short CONTROL+WRITER+HYBRID+LIB prefix
  reproduced the full-suite death deterministically (heavy transcript slows
  the room draws, so the screenshot line always lands pre-`ask` and is eaten
  when `ask` opens). Singles (WRITER/CONTROL/HYBRID/LIB), SD latency (36 ms
  steady), env pressure (15-16 vars), and the screenshot itself were all
  eliminated as causes.
- **Fix:** `capture()`/`Device.screenshot()` gained `unwind=True` (default —
  dogfood and visual sweep still unwind shell-owned modals); s14 passes
  `unwind=False`, so a swallowed decorative shot is a noted miss and the app
  under test survives. Two attempts, no break, when not unwinding. No
  firmware change: the break semantics are intentional and depended upon
  (`agent.py::_close_surfaces`).
- **Verification:** prefix+immediate-screenshot repro now survives (game
  moves `n` → hall, `---`); Ctrl-C-at-`ask` kill confirmed as the vector;
  full `s14_apps` suite 165/165 on COM3 (ADVENT 8/8, TCMD start/swap/quit/
  shell-return all green).

### F41. `launch`ed batch apps overflow the 32 KB worker stack (MOOD trend) — **FIXED, verified on hardware**

- **Severity:** HIGH (Guru Meditation, stack protection fault in `shell_cmd`)
- **Component:** firmware (`components/command/command.c::shell_command_launch`)
- **Found on:** 2026-10-10, s14 `apps` run on COM3 panicked in MOOD trend
  (first `live_tick`); standalone `launch MOOD` reproduced, direct `MOOD`
  did not
- **Symptom:** `launch MOOD` → trend round 1 prints through `set pct=0`,
  then `Guru Meditation Error: Stack protection fault` in `shell_cmd`
  inside `_svfprintf_r` (SP below the 32 KB worker bounds). Direct `MOOD`
  (same file) completes the trend. Menu size, `rgb`/`tone`, `mem` parsing,
  batch nesting, SD state, and pool size (1→3 revert still crashed) were
  all eliminated by on-board bisection.
- **Root cause:** deep app nesting (`launch` → batch → `while` → `call` →
  `for` → `if`) already runs the worker stack to ~31 KB; `launch` kept
  ~1.3 KB of path scratch (`batch_path` + 3 APPS candidates) on the stack
  for the whole app run — the last straw. (Why the older binary survived:
  its trend path used slightly less stack elsewhere; margin was ~1 KB
  either way.)
- **Fix:** `launch <name>` path buffers are heap-allocated and freed with
  the discovery table after the app returns (the codebase rule: no
  command/line-sized stack locals on the batch recursion path).
- **Verification:** `launch MOOD` trend completes on COM3; full `s14_apps`
  182/182 COM3+COM6; `s01`/`s06`/`s10` green both boards; 4-image
  zero-warning builds; `boot_regression` 10/10 both boards, clean logs.


### F43. Image viewer stack overflow (infinite recursion in `image_surface_free`)

- **Severity:** HIGH (Guru Meditation / stack protection fault in `shell_cmd`)
- **Component:** `components/modal/modal_surf.c`
- **Found on:** 2026-11-02, ESP-Brookesia round hardware validation (COM3/COM6).
- **Symptom:** `screen run P4SCR_I.FRM` (`type=image`) panicked with
  `Guru Meditation Error: Core 0 panic'ed (Stack protection fault)` in task
  `shell_cmd`; the faulting PC resolved to `modal_surf.c:1178`
  (`image_surface_free`) and the backtrace was an unbounded repeat of
  `modal_surf.c:1186`.
- **Root cause:** the `image_surface_free()` helper added for the PNG/JPEG
  viewer called **itself** in the non-imgdec branch instead of
  `gfx_surface_free(&ctx->surface)` — infinite recursion until the 32 KiB
  command-worker stack overflowed (the F41 class).
- **Fix:** call `gfx_surface_free()` for the BMP path and `imgdec_free()` for
  the imgdec path; the helper now frees through the decoder that produced the
  pixels.
- **Verification:** `s06_batch` (which drives `screen run type=image`) PASS on
  both boards; the full release gate is green.

### F44. Hosted NimBLE host will not initialize (`nimble_port_init` → ESP_FAIL)

- **Severity:** MEDIUM (BLE scan/advertise/GATT unusable)
- **Component:** `components/networking/bluetooth.c`, `esp_hosted` NimBLE port
- **Found on:** 2026-11-02, ESP-Brookesia round hardware validation (COM3);
  reproduces after a clean reboot.
- **Symptom:** `bluetooth enable`, `bluetooth scan`, and `bluetooth gatt on`
  all fail with `E (...) BLE_INIT: nimble host init failed` /
  `bluetooth: Hosted BLE startup failed (0xffffffff)`. `bluetooth status`
  shows `hosted ready: yes`, `controller: enabled`, `NimBLE host: off`,
  `synced: no`, `last error: ESP_FAIL`.
- **Root cause:** the IDF default `CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_INTERNAL`
  allocates every NimBLE host pool (msys + HCI evt/cmd/acl) from internal DRAM.
  On this board the P4's internal DRAM is fully committed by the LVGL/display
  buffers, the ESP-Hosted SDIO transport and the USB host — only ~3 KB was free
  at startup — so `ble_buf_alloc()` returned `ESP_ERR_NO_MEM` and
  `esp_nimble_init()` propagated `ESP_FAIL`. The controller and the hosted HCI
  transport were healthy; it was purely a host-side RAM-region problem.
- **Fix:** `CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL=y`. The host talks to an
  external C6 controller over ESP-Hosted, so its pools have no DMA/IRAM
  requirement and can come out of PSRAM. Also added an explicit
  `xTaskGetHandle("nimble_host")` check: `esp_nimble_enable()` ignores the
  `xTaskCreatePinnedToCore()` result, so a failed host-task creation would
  otherwise look exactly like success and leave the stack permanently
  `synced: no`.
- **Verification:** on COM3 `bluetooth enable` now prints
  `BLE host synchronized with the C6 controller`, `ps` lists `nimble_host`,
  and `bluetooth status` reports `synced: yes`; `bluetooth gatt on`,
  `bluetooth advertise on` (issued repeatedly), and `bluetooth scan` all
  succeed with no error-level log lines. Internal DRAM contiguous headroom rose
  from ~3 KB to ~21 KB.
- **Status:** FIXED (hardware-verified on COM3).

---

### F45. USB MSC attach hard-hangs the whole firmware

- **Severity:** HIGH (device unresponsive; needs a power cycle)
- **Component:** `components/usb/usb.c` (`USB_MODULE_EVENT_MSC_CONNECTED`),
  `components/storage` (FATFS mount)
- **Found on:** 2026-11-02, ESP-Brookesia round hardware validation (COM3,
  jc1060p470c): attaching a USB flash stick hung the board completely.
- **Symptom:** the instant the stick is inserted the shell stops responding;
  `q`/`reboot` over serial produce nothing (not even the ROM boot log after a
  serial reboot). The board must be power-cycled.
- **Root cause:** never reproduced under control, but the structural defect is
  clear. The MSC connect path runs `msc_host_install_device()` in the
  `usb_module` task while holding `s_usb_lock`. That call performs blocking SCSI
  transfers (each bounded by `xfer->timeout_ms = 5000`, plus a 5 s
  `msc_wait_for_ready_state()`), so one slow or non-responsive stick stalled
  every other USB operation — the shell's `usb`/`dir u:` commands and the UI
  pointer included — behind it. The remaining candidates (a brownout from the
  stick's power draw, and the FATFS mount of a large volume) stay unconfirmed
  because the board never produced a log.
- **Fix applied:** `s_usb_lock` is now released around enumeration (a per-slot
  `connecting` flag claims the slot across the unlocked enumeration window).
  Raising the USB task stacks was also tried and **reverted**: it cost ~6 KB of
  internal DRAM on the Tab5 (the three stacks grew by 2 KB each), dropping the
  reboot-time headroom from ~14 KB to ~8 KB and regressing `s17_browser` there.
  Internal DRAM is the scarce resource on this board; leave the IDF defaults alone.
- **Impact:** the MSC path stays unusable until this is confirmed; `usb msc`,
  automount, and `u:` I/O are all affected.
- **Status:** FIXED — confirmed 2026-12-14 with a physical 28.9 GiB stick on COM6:
  `usb status` reports the MSC device, `dir u:` mounts /usb0, a write/read/delete
  round-trip succeeds and the board answers throughout (the earlier suite
  stall was a runner marker wait, not a board hang - the board was still
  emitting when the run was killed). `usb msc` can drop its experimental label
  in v1.7.2.

### F46. `vault create/open` panicked the task watchdog — **FIXED, verified on hardware**

- **Severity:** CRITICAL (board panic + gdb stub; serial wedged until a power-cycle)
- **Component:** `components/p4crypto/p4crypto.c`
- **Found on:** 2026-12-27, v1.8.0 vault smoke on COM3/COM6.
- **Symptom:** `vault create` / `vault open` ran PBKDF2-HMAC-SHA256 with 100 000
  iterations on the shell task; the task never yielded, so IDLE1 starved and
  `CONFIG_ESP_TASK_WDT_TIMEOUT_S` (5 s) panicked the board (`task_wdt: IDLE1 …
  Aborting`). The crash wedged the USB-Serial-JTAG link, so even esptool got a
  write timeout until the board was physically replugged.
- **Root cause:** `mbedtls_pkcs5_pbkdf2_hmac_ext()` is a single black-box call with
  no watchdog feed or scheduling point.
- **Fix:** `p4crypto_pbkdf2_sha256()` now implements PBKDF2 itself and calls
  `esp_task_wdt_reset()` + `vTaskDelay(1)` every 1 000 iterations. The derived
  key is unchanged; `vault open` completes on both boards without a panic.
- **Status:** FIXED — verified on COM3/COM6 (create, open, passwd both ways).

### F47. Prompt input over 16 characters lost its terminator — **FIXED, verified on hardware**

- **Severity:** HIGH (`vault add` URL/notes silently merged with the next line)
- **Component:** `p4minishell_config.h` (`P4_CONFIG_KEY_QUEUE_DEPTH`), `components/shell/shell.c`
- **Symptom:** a URL longer than 16 chars (`https://example.com/...`) was stored as
  `https://github.cdemo` and the next prompt consumed the following command.
- **Root cause:** the UART console forwards a whole line into the 16-entry key
  queue during a key wait; the overflow dropped the trailing `\r`, so the line
  reader blocked until the next line arrived.
- **Fix:** queue depth 16 → 256 (the largest prompt field is
  `P4_CONFIG_VAULT_NOTES_BYTES`), so a full line always fits.
- **Status:** FIXED — verified with a 40-char URL and 62-char notes on COM6.

### F48. Vault files written to the raw `sd:/VAULT` path — **FIXED, verified on hardware**

- **Severity:** HIGH (`vault create` returned `ESP_FAIL` on a fresh vault)
- **Component:** `components/vault/vault.c`
- **Symptom:** `vault create` reached "Confirm password" then failed; only the
  directory was created at the resolved mount point, while the header/index
  writes still used the literal `sd:/VAULT/...` string.
- **Root cause:** the path fix only covered `vault_paths()`/`vault_record_path()`;
  `vault_save_header`, `vault_load_header`, `vault_load_index`, `vault_save_index`,
  `vault_exists` and `vault_update_header_count` still built raw paths.
- **Fix:** all header/index writes go through `vault_file_path()`, which resolves
  `sd:/…` to the board mount point first.
- **Status:** FIXED — `vault create/add/list/get/rm/passwd/gen` green on COM3 and COM6.

### F49. Tab5 transcript rendered entirely uncoloured — **FIXED, verified on hardware**

- **Severity:** MEDIUM (help/dense listings lost all ANSI colour on the wide panel)
- **Component:** `p4minishell_config.h`, `components/windows/windows.c`
- **Symptom:** the JC1060 transcript was coloured, but the 1280x720 Tab5 showed a
  completely white `help` page until a scroll changed the window.
- **Root cause:** the wider panel materializes more logical rows in the same
  `WINDOW_ROWS` window; `help` emits up to ~6 colour runs per row, so the window
  exceeded `P4_CONFIG_TRANSCRIPT_MAX_SPANS` (128) and fell back to one plain span.
- **Fix:** window 32 → 64 rows, margin 96 → 192 px, span cap 128 → 384. Measured
  internal heap after `help`: 120 668 B free on Tab5 (was 115 144 B).
- **Status:** FIXED — Tab5 transcript now has 21 448 coloured pixels (was 0).

### F50. Tab5 transcript scrolling was jerky — **FIXED, verified on hardware**

- **Severity:** MEDIUM (UX; the JC1060 was noticeably smoother)
- **Component:** `components/windows/windows.c`, `sdkconfig.*`, `p4minishell_config.h`
- **Symptom:** a fling stuttered on the Tab5; the JC1060 was much better.
- **Root cause:** (a) LVGL's default 33 ms refresh capped the UI at 30 fps while
  the P4 software-rotates every flush; (b) a 32-row window was barely larger than
  the viewport, so a fling rebuilt the span window every row; (c) every rebuild
  re-parsed and re-allocated a span per colour run.
- **Fix:** `CONFIG_LV_DEF_REFR_PERIOD=16`; window 64 rows with a 192 px margin;
  SCROLL rebuilds throttled to 16 ms with the trailing rebuild on the apply timer;
  and a plain-during-scroll fast path (one span per row) that restores full colour
  after 150 ms of scroll idle.
- **Status:** FIXED in firmware — synthetic swipes on Tab5 show no blank bands and
  colours return at rest; the reporter's subjective smoothness check is pending the
  next reflash.

### F51. P4Sync had no flash/update verb — **FIXED, verified on hardware**

- **Severity:** LOW (workflow; `idf.py flash` was the only path)
- **Component:** `tools/p4sync/`, `tools/make_release.py`
- **Symptom:** flashing a new build required leaving P4Sync and running `idf.py`
  or a raw esptool command.
- **Fix:** added `p4sync flash` (bridge + CLI + GUI registry + parity). It reuses
  `make_release.BOARD_FLASH`/`BOARD_BUILD_DIR` and the build's own `flash_args`,
  drops any bridge-owned serial client, writes with esptool, then proves the shell
  came back (`data.booted`). `--build-dir` and `--no-verify` are supported.
- **Status:** FIXED — `p4sync flash` reflashed COM6 (`m5stack_tab5`/`build-tab5`)
  and COM3 (`jc1060p470c`/`build`), both booted.

### F52. Shared CSV record parser dropped field separators — **FIXED, verified on hardware**

- **Severity:** HIGH (`vault import-csv` reported success but added no records;
  any multiline CSV importer would misparse)
- **Component:** `components/storage/storage_csv.c` (`csv_next_record`)
- **Symptom:** `vault import-csv sd:/VAULT.CSV /replace` returned success but the
  record count did not change.
- **Root cause:** the per-field NUL was written at `scratch[used]` but `used`
  was not advanced past it, so the next field overwrote the previous
  terminator; `fields[0]` then read as the concatenation of later fields.
- **Fix:** `scratch[used++] = '\0'`; added `test_csv_next_record_multiline`
  (quoted newline, CRLF, empty field, EOF).
- **Status:** FIXED — `vault import-csv` restored `csvtest` on COM6; suite
  876/0/2.

### F53. Encrypted import aborted on a duplicate name — **FIXED, verified on hardware**

- **Severity:** MEDIUM (restoring a full archive failed on the first existing
  record)
- **Component:** `components/vault/vault.c` (`vault_import`, `vault_import_csv`)
- **Symptom:** `vault import` returned `ESP_ERR_INVALID_STATE` when the archive
  contained a record that already existed.
- **Root cause:** `vault_add()` returns `ESP_ERR_INVALID_STATE` for a duplicate
  name; the loop treated that as fatal.
- **Fix:** skip duplicates unless `/replace` is given (then `vault_update`).
- **Status:** FIXED — encrypted import restored `tmp2` with `github` present.

### F54. `p4sync flash` trusted the running firmware and misflashed the Tab5 — **FIXED, verified on hardware**

- **Severity:** CRITICAL (wrote the JC image to the Tab5; recoverable by
  reflash, but a brick risk)
- **Component:** `tools/p4sync/handlers.py` (`cmd_flash`)
- **Symptom:** after a busy probe, `flash` fell back to `jc1060p470c` and wrote
  `build` to COM6 (the Tab5).
- **Root cause:** the board slug was probed from the running firmware, and a
  silent board defaulted to the reference profile.
- **Fix:** prefer the USB-serial binding in `tools/board_ports.json`; if neither
  `--board` nor the binding identifies the board, refuse instead of guessing
  (mock keeps the reference default).
- **Status:** FIXED — COM6 reflashed with `build-tab5`; `vault` status/backup/
  restore verified.

### F55. `vault edit` cleared a kept field — **FIXED, verified on hardware**

- **Severity:** MEDIUM (URL/notes silently lost when the user pressed Enter)
- **Component:** `components/command/vault_commands.c` (`vault_read_default`)
- **Root cause:** `current` and `out` aliased the same record field; the read
  overwrote `current` before the keep copy.
- **Fix:** snapshot `current` into a local buffer before reading.
- **Status:** FIXED — editing `edittest` changed the username and preserved
  `https://keep.example` / `keepnote`.

### F56. Vault CSV import used the raw `sd:/...` path — **FIXED, verified on hardware**

- **Severity:** MEDIUM (`vault import-csv sd:/...` returned `not found`)
- **Component:** `components/vault/vault.c` (`vault_import_csv`)
- **Root cause:** `vault_read_file()` needs the VFS mount path, not the shell
  `sd:/` spelling.
- **Fix:** resolve with `shell_fs_resolve_path()` before reading.
- **Status:** FIXED — `vault import-csv sd:/VAULT.CSV` restored the record.

---

## Known quirks / by design

These are intentional design decisions, not bugs. Check here before "fixing"
one.

- **JC1060P470C input line is narrower than the prompt.** The portrait
  layout gives the textarea 172 px (148 px content) while `PS /sdcard>`
  renders 176 px, so the inline ghost completion is hidden by design
  (`shell_input_line_ghost_refresh` hides it when the typed text fills the
  line). `s10_input_ui` now asserts the suppression on narrow layouts and the
  completion on wide ones; the Tab5 (292 px) shows the hint. Not a defect.
- **Windows WinRT GATT enumeration stops at 5 services.** `bleak`/WinRT lists
  GAP, GATT, DIS, status and chat, but not the BLE HID service (`0x1812`), even
  after clearing the host GATT cache and using a fresh address. The board's
  local DB has the HID service at handles 32..43 (`bluetooth status`). Pair
  through Windows Settings (the OS keyboard driver uses the HID UUID directly)
  for the manual `vault type` test; the generic GATT-browser test cannot see the
  service on this host. The device->host path itself is verified without
  Windows: COM3 (`bluetooth hid on`) typed into COM6 (`bluetooth connect`, the
  BLE HID central path), which reproduced the key order exactly.

- **`pwd` is not a command.** Use `cd` with no argument (the prompt shows cwd).
- **Serial keys need Enter.** UART console is line-buffered; USB delivers raw.
- **`list` selection is 1-based; ERRORLEVEL is 0-based.** `q` cancels (255).
- **`dir /path` parses `/` as switches.** Use `sd:` prefix or `cd` first.
- **`set /a` prints its result.** Matches DOS/cmd.exe; use
  `draw list /count:VAR /countonly` for quiet counters.
- **Batch files are RAM-resident** (128 KB cap); larger files stream from SD.
- **`gfx text` uses a bitmap font** (unscii-8), not LVGL; `gfx fill` grows a
  PSRAM seed stack.
- **Theme switch leaves two small bits stale** (header `|` separators, open
  modal) until a rebuild. Cosmetic only.
- **Screenshot captures can show horizontal wrap artifact.** Assert layout
  through `header status` / `tui status`, not pixel positions.
- **RSS read state is bounded** (`P4_CONFIG_RSS_READ_MAX`, default 200 entries across
  all feeds). The oldest entries are evicted FIFO, so an item whose hash has been
  evicted reads as unread again. Raise the limit or use `rss reset <name>` to clear it.
- **RSS `read` after switching feeds can report "unchanged"**: the session cache holds
  one feed at a time, so a conditional GET that answers 304 with no cached copy has
  nothing to render. Reading the same feed repeatedly is served from the cache.
- **Boot "No SD card" sometimes prints even though the card works.** Early
  probe can miss during lazy-mount; batch apps run normally.
- **First `tone` after boot logs a benign `i2s_common` error.** Clears after
  first use.
- **Headphone-detect reads the jack at command/play time (no interrupt).** A
  plug inserted mid-playback takes effect at the next play/volume/status call.
  Live plug in/out transitions are build-verified; on-device confirmation is
  pending.
- **`audio output headphones` on a jackless board plays through the speaker**
  with a note (accepted, ERRORLEVEL 0) — there is no second sink to route to.
- **Transcript span footprint grows with history** and stabilises at the
  scrollback ceiling; `cls` reclaims it. Cost of coloured scrollback, not a leak.
- **Tab5 hosted SDIO runs at 10 MHz** (board override) vs 40 MHz on the
  reference board. First hosted RPC is retried once. Both intentional.
- **Writerdeck: spellcheck needs a wordlist** (`apps/dicts/`). Without one, the
  Spell toggle reports the expected path and stays off.
- **Autosave writes on the first dirty tick, then at most every
  `P4_CONFIG_EDITOR_AUTOSAVE_SECS` seconds.** A session that types anything
  spills once promptly; the interval only gates repeats.
- **Crash files survive `temp clean`** (`sd:/tmp/edit/` is exempt); only
  `recover discard|clear` or a successful save removes them.
- **The user dictionary has no spellcheck of its own:** `spell learn` accepts
  any 1..64-byte token without whitespace; typos learned stay learned until
  `spell forget`.
- **`debug disk` opens the hexview modal on interactive consoles** (serial
  included): the hex text prints first, then the modal owns the session until
  `q`/ESC. Batch/headless runs print text only. Serial scripts must expect
  this (send `q` afterwards).
- **Refused `debug peek`/`poke` attempts log one `W debug:` audit line.**
  That warning is the designed audit trail, not a fault.
- **`pim net` requires inline `/p:<pass>` (history-masked); there is no
  interactive password prompt.** Modal password entry over a headless serial
  link proved racy on hardware (silent prompt, orphaned worker), and batch
  runs need the credential inline anyway — same contract as `wifi connect`.
- **The `debug poke` YES gate reads one key at a time** like `format`/`disk`;
  over serial type the whole word (`YES`) and press Enter on one line.
- **HID mouse is cursorless/clickless until opted in.** A plugged mouse only
  scrolls; `usb|bluetooth mouse cursor|click on` enable tracking and taps
  (tap == touch tap). Cursor and click are one shared state across USB+BLE.
- **Hyperlink regions are approximate (max 32, line/col).** Tap hit-testing
  maps the touch point through the terminal font metrics, so wrapped rows and
  trimmed scrollback can shift a region: a miss only refocuses the prompt
  (never runs anything), and a link hit only previews its exact target —
  the second tap on the same target runs it. Only the first 32 regions of a
  long listing (e.g. `help /all`) are tappable; every row still renders the
  `SH_LINK` style. `link list` / `ui links` show the live dense indices.
- **`suspend` freezes everything the job holds** (mutexes stay owned, SD
  sessions stay boosted, deadlines don't advance while frozen). Freeze is
  for inspection/pacing, not deadlock-breaking; `taskkill` wakes a suspended
  job so the stop applies at once.
- **Idle pool tasks report `SUS` in `ps`.** FreeRTOS parks indefinite-block
  waits on the suspended list, so a worker parked in `ulTaskNotifyTake`
  (and a never-launched pool task) shows `SUS`; `start` slot states
  (`idle`/`running`/`suspended`) remain authoritative and relaunch works.
- **`delay` clamps to `P4_CONFIG_DELAY_MAX_MS` (10 s).** `start delay 30000`
  finishes in 10 s. Test victims that must outlive a flow need an endless
  loop file (s06 `P4VICT.BAT`, s14 inline `TMGRVICT.BAT`), not a long delay.
- **`pkg remove` keeps app data by design** (saves, settings, stores survive
  reinstalls); it names what stayed and how to delete it (`pkg purge`).
  `ASSOC.INI`/`STARTUP.INI` entries pointing at removed apps are kept too
  (warn at use, skip at boot) — delete them with `assoc .ext=` / `startup
  remove`.
- **Unmapped `open` opens the viewer modal** (owns serial input until `q`).
  Serial scripts must send `q` afterwards, like `debug disk`.

---

## Tracked / deliberately retained (not bugs)

Known code-quality items intentionally left as-is pending a dedicated pass.
Recorded here so they are not re-reported as new bugs.

| ID | Location | Finding | Status |
|----|----------|---------|--------|
| C3 | `components/header/header.c` | `s_header_state` written from several tasks while LVGL reads | **DEFERRED** — scalar writes are atomic; lock refactor touches 96 accesses in fragile LVGL code |
| C5 | `components/display/display.c` | `display_set_refresh_rate()` was a stub | **RESOLVED (v1.7.0)** — the panel/BSP does not expose dynamic refresh, so the API was removed instead of left returning `ESP_ERR_NOT_SUPPORTED`; `display_get_refresh_config()` remains |
