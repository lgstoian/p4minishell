# Large diverse Markdown fixture (P4MiniShell documentation, MIT)

---

# Source: command.md

# P4MiniShell Command Reference

Complete reference for all shell commands available in P4MiniShell.

> **Applies to firmware v1.7.0** (ESP-IDF v5.5.6, ESP32-P4 + ESP32-C6). This is
> the authoritative command reference; the on-device `help /all` mirrors it.
> Current verified test baselines live in [`test/README.md`](test/README.md).
> Hardware-free pre-gates (`tools/host_batch_run.py` for real `.bat` fixtures,
> `tools/host_webapp_gate.py` for the shared render path,
> `tools/host_tui_gate.py` for TUI frames, `tools/host_modal_gate.py` for modal
> transitions and `tools/gfx_toolkit_test.py --host` for gfx wiring) check the
> host build only; the on-device suites remain authoritative (`harness.md` §2.2).
> **Marker contract (v1.6 + DOS redesign):** the consolidated 21 reference apps
> (40 → 21; the deprecated apps were migrated) emit additive `[M-RICH-*]` markers
> for the new batch/GFX/TUI/modal/webapp surfaces; every pre-existing `[M-*]` marker is
> preserved. `tools/host_apps_gate.py --check` proves 21 apps on the host (680
> assertions, 47 honest hardware SKIPs).
> The new transcript lines require a board rebaseline of
> `tools/appdiff/baseline/*.transcript.txt`.
> Related docs: [`readme.md`](readme.md) (overview),
> [`documentation.md`](documentation.md) (architecture),
> [`SDK.md`](SDK.md) (integration).

## ANSI/VT Color Support

Every command uses the same built-in colour scheme by default. There is nothing to
configure: the palette is compiled in and applied automatically on both the LVGL
transcript and the serial console.

Colours are defined once in `components/ansi/ansi_palette.h` as named `SH_*` macros.
Commands compose output from those names rather than choosing colours themselves, so
the whole shell stays consistent and a palette change is a single-file edit.

### Default colour scheme

| Category | Colour | Palette macro |
|----------|--------|---------------|
| Section headings and titles | Bright green | `SH_HEAD` |
| Sub-headings | Bright yellow | `SH_SUBHEAD` |
| Field labels and keys | Cyan | `SH_LBL` |
| Body text | Bright green | `SH_TEXT` |
| Muted, secondary, timestamps | Bright black (grey) | `SH_MUTE` |
| Success, connected, OK | Green / bright green | `SH_OK`, `SH_OK_HI` |
| Errors and failures | Red / bright red | `SH_ERR`, `SH_ERR_HI` |
| Warnings | Yellow / bright yellow | `SH_WARN`, `SH_WARN_HI` |
| Important values (SSID, IP, MAC) | Bright white | `SH_VAL` |
| Numbers, sizes, percentages | Bright magenta | `SH_NUM` |
| Paths and filenames | Bright blue | `SH_PATH` |
| Prompt and command names | Bright cyan | `SH_PROMPT`, `SH_CMD` |
| Usage syntax | Yellow | `SH_USAGE` |
| Help descriptions | White | `SH_DESC` |
| Directory entries | Bold bright blue | `SH_DIR` |
| File entries | White | `SH_FILE` |
| Executable / `.bat` entries | Bright green | `SH_EXE` |
| Hyperlinks (tappable) | Bright cyan + underline | `SH_LINK` |
| Listing sizes | Bright magenta | `SH_SIZE` |
| Listing timestamps | Grey | `SH_TIME` |
| Wi-Fi connected / disconnected | Green / grey | `SH_NET_UP`, `SH_NET_DOWN` |
| Bluetooth | Magenta | `SH_BT` |
| USB attached / detached | Green / grey | `SH_USB_UP`, `SH_USB_DOWN` |
| OTA progress and success | Bright green | `SH_OTA` |
| Reset | Default | `SH_RST` |

### Where colour shows up

- **`dir` and `sd ls`** colour each entry by kind: directories in bold bright blue,
  runnable `.bat` files in bright green, ordinary files in white, with grey timestamps
  and magenta sizes. `dir /b` is deliberately left uncoloured so redirected or piped
  output stays machine-parsable.
- **Status commands** (`sysinfo`, `wifi status`, `usb status`, `chkdsk`) use cyan
  labels with bright-white values and bright-magenta numbers.
- **Errors, warnings, and usage lines** are consistent across every command, because
  they all go through the same helpers.
- **`c6ota`** shows progress in bright green and the destructive YES confirmation in
  bright red.
- **Hyperlinks** (`help` names, `complete` matches, `launch` menu apps, `link`
  labels) render bright cyan + underline (`SH_LINK`, always via the
  `shell_link` helpers). Capable serial terminals additionally get a native
  OSC 8 hyperlink; the LVGL transcript and plain buffers only ever see the
  label. First tap previews the target, second tap runs it.

### ANSI format specifiers

These are the low-level codes the palette macros expand to. Prefer the `SH_*` names in
new code; these are listed for reference and for the rare case that needs a raw colour.

| Specifier | Meaning |
|-----------|---------|
| `@R` | Reset all attributes |
| `@B` | **Bold** (not blue) |
| `@D` | Dim |
| `@I` | Italic |
| `@U` | Underline |
| `@k` | Foreground black — **near-invisible on the dark background; use `@K` for grey** |
| `@r` | Foreground red |
| `@g` | Foreground green |
| `@y` | Foreground yellow |
| `@b` | Foreground blue |
| `@m` | Foreground magenta |
| `@c` | Foreground cyan |
| `@w` | Foreground white |
| `@K` | Foreground bright black (grey) |
| `@E` | Foreground bright red |
| `@G` | Foreground bright green |
| `@Y` | Foreground bright yellow |
| `@L` | Foreground bright blue |
| `@M` | Foreground bright magenta |
| `@C` | Foreground bright cyan |
| `@W` | Foreground bright white |
| `@@` | A literal `@` |

Standard printf specifiers work alongside these, including flags, width, and
precision: `@c%-10s@R` and `@M%8.2f@R` behave as expected.

## UI Model

- Fixed top header bar with status icons (Wi-Fi, Bluetooth, USB, SD) and system panel (MEM, CPU, BAT) dynamically linked to FreeRTOS
- Scrollable transcript (LVGL span group) for coloured command output (read-only). It keeps
  a multi-screenful history and jumps to the output of the command you just submitted.
  Scrolling: drag on the transcript, the input-row `Up`/`Dn` buttons, USB keyboard
  `PageUp`/`PageDown` (one viewport per press), or the USB mouse wheel
  (`P4_CONFIG_TRANSCRIPT_SCROLL_STEP` pixels per notch).
- Single-line input textarea with prompt for command entry
- On-screen LVGL keyboard attached to input line
- Prev/Next buttons for 32-command recall history
- Serial console: idf.py monitor accepts same commands via UART/USB-Serial-JTAG
- Command submission: LV_EVENT_READY on input line (touch) or Enter (serial)
- Heavy commands run on dedicated worker task (not LVGL input callback stack)
- Native modal surfaces (`dialog`, `list`, `ask`, `browse`, `view`, `hexview`, `image`, `form`, `form-ex`, `picker`, `progress` and the browser `html` surface) plus the `edit` editor take over the transcript area
  using the shared modal runtime in `components/modal/`. The 12 ready-made surfaces and the editor fill the live transcript region (resizes with rotation and keyboard visibility), accept `/t:secs`, and work both interactively and in batch — the `dialog`/`list`/`ask` dispatcher was fixed to handle both paths. Batch files remain the
  apps; these commands are the polished UI layer a batch app can drop into.

## Where Commands Live

| Command group | Implemented in |
|---------------|----------------|
| `help`, `sysinfo`, `version`/`ver`, `about`, `mem`, `debug` | `components/shell/shell.c` (`debug save` export lives in `components/command/command.c` beside `history /save`) |
| `cd`/`chdir`, `dir`, `tree` | `components/storage/storage_nav.c` |
| `copy`, `move`, `del`/`erase`, `ren`/`rename`, `md`/`mkdir`, `rd`/`rmdir`, `type`, `write`, `append`, `touch`, `undelete`, `trash`, `attrib`, `label`, `xcopy` | `components/storage/storage_files.c` |
| `find`, `findstr`, `more`, `fc`, `comp`, `sort` | `components/storage/storage_text.c` |
| `chkdsk`/`scandisk`, `format` | `components/storage/storage_disk.c` |
| `sd info|ls|stat|cat|mount|eject`, `sdeject`, `disk` family | `components/storage/storage_fam.c` + `storage.c` |
| `set`, `calc`, `path`, `echo`, `call`, `if`, `for`, `for /L`, `while`, `goto`, `shift`, `pause`, `choice`, `setlocal`,
`endlocal`, `exit`, `delay`, `notify`, `appmode`, `trap`, `try`, `finally`, `dim`, `str`, `map` | `components/batch/batch.c` + `components/batch/batch_expr.c` (`set
/a` evaluator) + `components/batch/calc.c` (TUI/modal verbs dispatch from `components/command/`) |
| `dialog`, `list`, `ask`, `browse`, `view`, `hexview`, `image`, `form` | `components/command/tui_commands.c` + `components/modal/modal_surf.c` (dispatched from `components/command/command.c`) |
| `screen` (`run`/`flow`/`info`) | `components/command/screen_commands.c` (flat KEY=VALUE reader + argv synthesis into the existing `dialog`/`list`/`ask`/`form`/`menu` verbs — no second surface; `flow` walks a declarative `.FLOW` graph over `.FRM` nodes) |
| `draw` (`box`/`line`/`fill`/`text`/`clear`/`window`/`close`/`refresh`/`fullscreen`) | `components/tui/tui.c` (`tui_draw_box` `components/tui/tui.c` title+style via `tui_cell_set` `components/tui/tui.c` `utf8[4]` `components/tui/tui.h` single `SH_BOX_TL`/`H`/`V` double `SH_BOX_TL2`/`H2`/`V2` rounded `SH_BOX_TLR`/`TRR`/`BLR`/`BRR`, `tui_draw_line` `components/tui/tui.c` single/double/heavy, `tui_fill` `tui_print_at`, `tui_flush` `components/tui/tui.c` recolor `#RRGGBB` per fg run `ansi_get_palette_color`, `tui_enter_fullscreen` `components/tui/tui.c` / `windows_set_fullscreen` `components/windows/windows.c`, `windows_notify_keyboard_visibility` → `windows_refresh_tui_surface`, `tui_hide_for_modal`) + `components/command/command.c` dispatcher (auto-enters TUI for box/text/line/fill/clear/window `tui_init` `components/tui/tui.c`) |
| `tui` (`status`/`clear`/`fullscreen`/`refresh`) | `components/tui/tui.c` (`tui_status` rect `1024x510` cols `80` rows `25` `p4minishell_config.h`, `tui_enter_fullscreen`/`tui_exit_fullscreen` `components/tui/tui.c`, `tui_refresh_surface` `components/tui/tui.c`, `tui_flush` `components/tui/tui.c`) + `components/windows/windows.c` (`windows_enter_tui_mode` keeps header visible by default, `windows_set_fullscreen`/`header_set_visible` `components/windows/windows.c` hides header only on fullscreen, `windows_notify_keyboard_visibility` / `windows_refresh_tui_surface` `components/windows/windows.c`, `tui_hide_for_modal`) |
| `color`, `locate`, `tui`, `draw`, `anchor` | `components/command/tui_commands.c` + `components/tui/tui.c` (`tui_set_default_color` `color` DOS parity, `tui_set_cursor` `locate` DOS parity, both TUI-aware via `tui_cell_set` `utf8[4]` and `tui_flush` recolor `#RRGGBB` per fg run) |
| `gfx` (`init`/`close`/`status`/`stats`/`clear`/`pixel`/`line`/`rect`/`circle`/`hline`/`vline`/`triangle`/`ellipse`/`polygon`/`fill`/`text`/`show`/`image`/`load`/`blit`/`blitmany`/`lineaa`/`rectaa`/`circleaa`/`gradient`/`gradientstops`/`composite`/`compositeq`/`dither`/`free`/`slots`/`save`/`vga`) | `components/command/gfx_commands.c` + `components/gfx/gfx.c` (pure RGB565 raster, `gfx_font.c` 8x8 CP437 font) + `gfx_vga_*` indexed Mode 13h canvas |
| `gfx3d` (`init`/`close`/`status`/`camera`/`mesh`/`draw`/`rotate`/`translate`/`scale`/`light`/`mode`/`project`/`clear`/`stats`/`identity`/`vga`) | `components/command/engine3d_commands.c` + `components/gfx3d/` (Q16 math; every pixel through the one `gfx_surface` raster path and one DOS palette) |
| `plot` (`tui`/`window`/`auto`/`axes`/`func`/`polar`/`para`/`data`/`bar`/`table`/`line`/`point`/`clear`/`status`) | `components/command/plot_commands.c` + `components/gfx/gfx_view.c` (pure viewport math) + `components/batch/calc.c` (expression sampling) |
| `beep`, `tone`, `wavplay`, `audio`, `volume` | `components/command/audio_commands.c` + `components/audio/audio.c` (parsing here, codec/playback in `audio`) |
| `json` (`validate`/`pretty`) | `components/command/json_commands.c` + `components/json/json.c` (the ONE JSON reader: `json_validate_text`/`json_pretty_text`/`json_walk`) |
| `cas` (`open`/`close`/`simplify`/`expand`/`factor`/`diff`/`integrate`/`solve`/`series`/`substitute`/`evaluate`/`latex`) | `components/command/cas_commands.c` + `components/cas/` (exact-rational CAS core; no GPL giac) |
| `math` (`new`/`open`/`close`/`edit`/`render`/`eval`/`cursor`/`insert`) | `components/command/math_disp_commands.c` + `components/math_disp/` (natural-display math; `eval` serializes and delegates to the one `calc_evaluate`) |
| `epub` (`open`/`close`/`info`/`toc`/`read`/`next`/`prev`/`goto`/`extract`) | `components/command/epub_commands.c` + `components/epub/` (ZIP via `components/zip`, XML via Expat) |
| `video` (`play`/`status`/`stop`) | `components/command/video_commands.c` + `components/video/` (one `imagefile` decoder + one TUI sampler; `/vga` presents frames through the indexed canvas) |
| `chat` (`host`/`peer`/`send`/`poll`/`log`/`clear`/`status`/`onmsg`) | `components/command/chat_commands.c` + `components/chat/` (SoftAP host + HTTP; host control serialized through networking's Wi-Fi init-task claim) |
| `webapp` (`open`/`dump`/`css`/`js`/`event`/`tick`/`images`) | `components/command/webapp_commands.c` (batch-facing facade over the ONE engine: `html`, `tui dump`, `browser css`, `js eval` — no second renderer) |
| Batch file execution, `:label` scanning, `for` loops, `\|` pipes, setlocal scoping | `components/batch/batch.c` |
| Keypress wait (`pause`, `choice`, `more`) and the `prompt` template engine | `components/shell/shell.c` |
| `brightness`, `rotate`, `battery`, `power`, `sleep`, `deepsleep` | `components/command/power_commands.c` |
| `gpio`, `pwm`, `freq`, `adc`, `i2c`, `spi`, `rgb`, `camera` | `components/command/periph_commands.c` (+ board GPIO table/gate) |
| `screenshot`, `receive`, `send` | `components/command/serial_commands.c` |
| `display`, `keyboard`, `windows` (UI query) | `components/command/command_ui.c` (dispatched from `components/command/command.c`) |
| `config` (persistent settings / CONFIG.SYS + factory reset) | `components/command/config_cmd.c` |
| `crc32`, `asset check|list` + package install/verify/signing (`pkg`, `pkg key`) | `components/command/asset_commands.c` + `components/command/pkg_commands.c` |
| `db` (record store verbs, incl. `/field:`/`/sort:`) | `components/command/db_commands.c` (dispatched from `components/command/command.c`; field parser in `components/db/db.c`) |
| `alarm`/`cal` (alarm + calendar verbs) | `components/command/alarm_commands.c` (dispatched from `components/command/command.c`) |
| `gfind` (Palm-style global find over db + alarms + opt-in text files) | `components/command/gfind_commands.c` (dispatched from `components/command/command.c`; file scope reuses `storage_walk_files`/`storage_scan_file_lines` from `components/storage/`) |
| `export` (portable store interchange) | `components/command/export_commands.c` (dispatched from `components/command/command.c`) |
| `pim` (`get`/`put`/`net` sync; `contact`/`task`/`today`/`init` records) | `components/command/pim_commands.c` (dispatched from `components/command/command.c`; identity/merge + the shared store in `components/pim/`) |
| `sync` (P4Sync USB handshake, read-only `sync.*` snapshot) | `components/command/sync_commands.c` (dispatched from `components/command/command.c`) |
| `net` (persistent MQTT event service: status/broker/connect/sub/pub/msg/onmsg/outbox) | `components/command/netsvc_commands.c` over `components/networking/netsvc.c` (+ pure `mqtt_codec.c`) |
| `csv` (grid substrate) | `components/command/csv_commands.c`; pure parser `components/storage/storage_csv.c` |
| `crypt` (password file encryption) | `components/command/crypt_commands.c` (mbedTLS AES-256-GCM) |
| `usb userial` (CDC-ACM serial) | `components/command/userial_commands.c` → byte API in `components/usb/userial.c` |
| `timer`/`stopwatch` | `components/clock/clock_timer.c` + `clock_commands.c` (dispatched from command.c) |
| `bind`/`unbind` (F-key bindings; shell hook) | `components/batch/batch.c` + `components/shell/shell.c` key path |
| `reboot`, `clear`/`cls`, `prompt`, `launch`, `apps` | `components/command/command.c` |
| `assoc`, `ftype`, `startup` | `components/command/command.c` (ASSOC.INI/STARTUP.INI via shared `storage_ini`; boot runner in `components/boot/boot.c`) |
| `start`, `taskkill`/`kill`, `suspend`, `resume`, `nice`/`renice`, `taskmgr` | `components/command/command.c` (pool + verbs; per-slot CPU via `shell_task_runtime_for_handle()` in `components/shell/shell.c`, slots/env in `components/batch/batch.c`, himem in `components/batch/himem.c`) |
| HID mouse cursor/click state + LVGL pointer indev | `components/display/display.c`/`display.h` (shared indev, parsers in `components/usb/usb.c` + `components/networking/bluetooth.c` forward deltas only) |
| `date`, `time`, `timezone`, `sntp`/`ntpsync` | `components/clock/clock_commands.c` (dispatched from command.c) |
| `wifi`, `bluetooth`/`bt`, `usb`, `c6ota`, `httpd`, `netstat`, `ipconfig` (family routing) | `components/command/command.c` → owning module |
| `ping`, `dns`/`nslookup`, `httpget`/`wget`, `tcpterm` (dispatched here, implemented in networking) | `components/command/command.c` → `components/networking/` |
| `download` | `components/command/download_commands.c` (streams an HTTP resource to SD with progress and `/resume` through the ONE HTTP client; no second downloader) |

Every command is reached through the single dispatcher `shell_execute_command_core()` in
`components/command/command.c`. `main/main.c` contains no command implementations. It routes
LVGL input events into `shell_execute_command_async()`, which queues the line on the command
worker task.

## System Commands

| Command | Description |
|---------|-------------|
| help | Show built-in command list; `help /all` prints the full offline reference; `help <command>` prints one entry |
| sysinfo | Show board, display, storage, heap, FreeRTOS tasks, uptime, Wi-Fi, and OTA state (includes build date/time and Git hash) |
| clear / cls | Clear transcript history and redraw prompt |
| reboot | Restart the board |
| version / ver | Show app banner, version, build date/time, Git hash, IDF version, chip info, uptime, heap, and task count |
| about | Show shell and board summary with build metadata, header description, uptime, task count, the copyright/MIT notice, and a third-party license summary |
| debug | Show last 5 error/warning entries, Wi-Fi state, heap, warning count (`debug save [file] [txt\|csv\|json]` exports the ring for `tools/parse_debuglog.py`) |
| mem | Show free heap, total heap, minimum heap, internal heap, task count, PSRAM state |

### apps

List the registered native apps (the applib ABI table). Each row shows the
command name and its one-line description. Native apps are C functions linked
into the firmware and registered via `app_register()`; invoking one dispatches
to it with `argc`/`argv` (see `SDK.md`, "Native-app ABI"). ERRORLEVEL: 0.

### launch

Discover, list, and run the apps installed on the shell. **Every app launches
through a batch file** (see [`ABI.md`](ABI.md)): an app is any `*.bat` or
`*.cmd` in a PATH directory, in `sd:/APPS`, or in `usb:/APPS` (up to
`P4_CONFIG_LAUNCH_MAX` entries, `.bat` first per directory); its optional
metadata lives in `sd:/APPS/<name>.APPINFO` or, for a USB install,
`usb:/APPS/<name>.APPINFO` (INI format: `title=`, `description=`,
`version=`, `type=` — a `hybrid` shim that drives a linked-in C `entry=` is
tagged ` [hybrid]` — and the opt-in `alpha=`/`scrim=` transparency pair,
described below), shown when present. Typing an app name runs it directly
(extensionless names probe `.bat` then `.cmd`); `launch` does the same by
name.

While an app's batch file runs, the shell publishes three variables so one
script serves both drives:

| Variable | Value |
|----------|-------|
| `%APPDRIVE%` | `sd:` or `usb:` — the drive the running script is on |
| `%APPROOT%` | the script's directory in shell form (e.g. `usb:/APPS`) |
| `%APPNAME%` | the script's stem (e.g. `NOTES`) |
| `%TUICOLS%` `%TUIROWS%` | the live logical TUI grid the app surface lays out against (80x25 landscape, 80x97 on the 720x1280 portrait panel); restored when the script returns |

The reference apps write their data through `%APPDRIVE%`, which is why the
identical bundle works from SD and USB (`apps/push_apps.py --drive usb:`).
Library calls (`call LIB.BAT::routine`) keep the running app's values.
Services are the exception: the service registry and its sample store live on
SD by design.

- `launch` — list the installed apps as a numbered menu and run the chosen one.
  Each app name is a tap-confirm hyperlink (`launch <name>`).
- `launch <name>` — run an app by name (PATH resolution, then `sd:/APPS`).
- `launch /list` — bare list (`name  -  title`, ` [hybrid]` suffix), for scripting.
  Deliberately link-free so `for /f` parsing never sees escape bytes.

**Per-app transparency.** An APPINFO may set `alpha=` (the whole TUI surface
and every modal panel, 0-255 or `0-100%`) and `scrim=` (a black backdrop
behind modal panels). Both default to opaque (`255`/`0`); `launch` applies
them for the app's lifetime and restores the defaults afterwards. Invalid
values fall back to the default. See `TCMD.APPINFO` and `DIAG.APPINFO` for
working examples.

ERRORLEVEL: 0 ok, 1 not found, 2 usage.

Example:
```
launch /list        ->  COMPANION  -  P4 Companion
                    ->  SHOWCASE  -  DOS Showcase
launch COMPANION    ->  runs COMPANION.BAT
launch SHOWCASE     ->  runs SHOWCASE.BAT, the flagship 80x25 dashboard
```

The boot flow can offer an app automatically: a CONFIG.SYS `LAUNCH_APP=<app>`
directive asks `run <app> now? (Y/N)` once after AUTOEXEC.BAT and launches it
on `Y` (a timeout declines). Manage it with `config LAUNCH_APP=<app>` /
`config reset LAUNCH_APP`.

`launch <app> /setup` runs the app's setup entrypoint: the batch file is
executed with `%1` set to `/setup`, and apps handle it with a `:setup`
label (`if "%1"=="/setup" goto setup`). The convention is advertised by an
APPINFO `setup=` key (shown by `pkg info`); apps without one simply ignore
the argument.

### startup — one-shot boot apps

DOS STARTUP-folder semantics without a folder: one app name per `name=1`
line in `sd:/STARTUP.INI`, run in file order after AUTOEXEC.BAT and the
`LAUNCH_APP` offer, before resident services — with boot privilege
(pre-lock), as foreground one-shot apps. Unlike `service`s they are NOT
supervised or restarted (no second supervisor: boot apps vs TSRs).

```
startup               (list the boot apps)
startup add MOOD      (MOOD runs at every boot)
startup remove MOOD
```

Unknown entries are kept (the app may be installed later) but skipped at
boot with one muted line. ERRORLEVEL: 0 ok / 1 I/O failure / 2 usage.

### assoc / ftype — file associations

DOS-shaped app registration without a registry: extension→app pairs in
`sd:/ASSOC.INI`, apps optionally declaring `handles=` in their APPINFO,
and `open` dispatching to the mapped app with the file as `%1`.

```
assoc                 (list every .ext=APP mapping)
assoc .txt            (show one mapping)
assoc .txt=NOTES      (map; warns when the app is unknown, keeps anyway)
assoc .txt=           (clear the mapping)
ftype                 (every installed app declaring handles=)
ftype NOTES           (its declared handlers + its assigned extensions)
open NOTES.TXT        (mapped: launches NOTES "NOTES.TXT"; unmapped: viewer)
```

Extensions normalize to lowercase with a dot (`TXT`/`.TXT` → `.txt`).
Executable types never dispatch (`open FOO.BAT` always shows source).
A mapping to a removed app warns (`mapped but missing`) and falls back to
the viewer — forgiving, like DOS. ERRORLEVEL (`assoc`): 0 ok / 1 no such
mapping|I/O failure / 2 usage. ERRORLEVEL (`ftype`): 0 always (informational).

### help [command | /all]

`help` prints a quick command summary. It is also a full offline command
reference:

- `help /all` (or `help /?`) — prints every built-in command with a one-line
  usage/description, so the reference is always available without a network or
  a host doc.
- `help <command>` — prints a single entry, e.g. `help wifi`; an unknown name
  prints an error and points at `help /all`.

Every printed command name is a tap-confirm hyperlink (`help <name>`), in the
summary, `/all`, and single-entry forms alike. The entries mirror the
authoritative `command.md` reference in this repository.

### about — license and third-party notice

`about` adds a **License** section that surfaces the copyright/MIT notice
(`P4_CONFIG_COPYRIGHT_NOTICE`) and a **Third-party components** summary naming
the principal open-source components and their SPDX identifiers (ESP-IDF,
LVGL, esp_hosted, esp_wifi_remote, FreeRTOS, lwIP, FatFs, protobuf-c, USB host
stack). The project's own license is in [`LICENSE`](LICENSE) and
[`licence.md`](licence.md); full third-party license texts ship in the
project's `managed_components/` directories.

### Header long-press

Pressing and holding anywhere on the top status bar shows a transient banner
with the build identity: `P4MiniShell v1.7.0 | built <date> <time> | git
<hash>`. The same identity is reported by `version`, `about`, and `sysinfo`.

### header — responsive status bar

The header (WiFi/BT/USB/SD status, notification center, MEM/CPU/BAT system
panel, uptime) lays itself out responsively: every render measures the live
content and fits the three panels into the display width with no overlap.
When space runs out it abbreviates labels (`WiFi HI`→`W:HI`, `MEM 12.3M`→
`M12.3M`), drops the CPU sparkline/bars and separators, may step the header
text to a smaller font, and hides the notification center before
dropping any indicator. Portrait rotations compact automatically.

Status indicators are **color-coded** in both styles. The default
`P4_CONFIG_HEADER_STATUS_STYLE=glyph` shows one compact letter per indicator
(`W BT U S` and `M C B`), colored by state — green healthy, amber degraded,
red off/failed, muted absent (SD slot empty) — which returns the reclaimed
width to the notification area. Set `status_style=0` to restore the verbose
words (`WiFi HI`, `USB ON`). An `A` activity indicator appears only while a C6
OTA or a background job is running. **Tap** an indicator to show a one-line
detail in the notification area; **long-press** to run that subsystem's status
command (`wifi status`, `bluetooth status`, `usb status`, `sd info`, `ps`,
`mem`, `top`, `battery`).

The center shows the local clock (`HH:MM`, `--:--` until SNTP syncs) when there
is no active notification. Notifications queue FIFO and are colored by severity
(info/warn/error), so an alarm or OTA alert is not lost behind a later trivial
message. The header poll is adaptive (roughly 150 ms while the display is off,
1 s while an OTA/job runs, 2 s idle), with expensive telemetry still sampled at
5 s.

| Form | Meaning |
|------|---------|
| `header` / `header status` | Mode, height, visibility, font step, content levels, and wanted vs actual panel widths. |
| `header mode [auto\|full\|compact] [/save]` | Layout density (`auto` = fit, `full` = prefer full labels, `compact` = abbreviated); `/save` persists to `SHELL.INI`, restored at boot. |
| `header show\|hide` | Show/hide the bar (rebuilds the layout). |

CONFIG.SYS accepts `HEADER=ON|OFF` and `HEADER_MODE=AUTO|FULL|COMPACT`.
ERRORLEVEL: `0` ok, `2` usage.

### ps | tasks | top [/b] [/O:key]

Read-only FreeRTOS task introspection. `ps` and `tasks` print a colour-coded
table; `top` prints the same table plus a summary line with the live task
count, free heap, and uptime. Each row shows:

- **Name** — FreeRTOS task name
- **Sta** — state (`RUN` running, `RDY` ready, `BLK` blocked, `SUS` suspended, `DEL` deleted)
- **Prio** — current priority
- **Core** — pinned core, or `-1` when the task has no core affinity (unpinned)
- **HeadB** — stack high-water mark: the minimum free stack bytes remaining
  since the task was created (lower = closer to a stack overflow)
- **CPU%** — the task's CPU share since the previous `ps`/`top`/`tasks` call,
  computed by diffing FreeRTOS run-time counters

`/b` emits uncoloured machine-parsable rows (`name state prio core headb cpu`)
suitable for redirection and pipes, e.g. `ps /b > tasks.txt`.

**Sorting** — `/O:` uses the same switch syntax as `dir`:

| Key | Sorts by |
|-----|----------|
| N | Name (default tie-breaker) |
| C | CPU % |
| S | Stack high-water |
| P | Priority |
| T | State |

Prefix with `-` to reverse, e.g. `/O:-C`. Bare `/O` sorts by name. `top`
defaults to CPU descending (real `top` behaviour); `ps`/`tasks` keep the
FreeRTOS order unless `/O:` is given.

All three verbs set an ERRORLEVEL: 0 ok, 2 usage (e.g. an unknown `/O:` key),
so `top && echo ok`, `if errorlevel 2`, and `top /b /O:-C | findstr /V IDLE`
work in batch files and pipes.

The command is read-only — it never suspends, deletes, or reprioritises tasks.
Freeze/thaw/priority live in `suspend`/`resume`/`nice` (pool slots only).

## Hardware Commands

### brightness <0-100>
Set LCD backlight brightness through the display manager's PWM path (BSP LEDC).
Uses `display_set_brightness()` from `components/display/`.

### rotate <0|90|180|270>
Rotate display and remap GT911 touch orientation to match.
Uses `display_set_rotation()` from `components/display/`. Triggers full UI rebuild
via the window manager's `windows_deinit()` + `windows_init()` cycle through the
registered callback. Touch remapping is handled automatically by the display manager.

### display info
Show comprehensive display information from the display manager: resolution, rotation,
brightness, refresh rate, power state, panel driver, touch driver, timing parameters,
buffer configuration, and MIPI DSI lane info. Uses `display_get_info()` / `display_print_info()`.

### display resolution
Show current effective and native display resolution. Uses `display_get_resolution()`.

### display refresh
Show current display refresh rate configuration. Uses `display_get_refresh_config()`.

### display power <on|sleep|off>
Control display power state. Uses `display_set_power_state()`. Sleep/off turns off
backlight; on restores it.

### display stress <on|off>
Force continuous full-screen LVGL redraws (invalidate `lv_screen_active()` every
`P4_CONFIG_DISPLAY_STRESS_PERIOD_MS`) to reproduce DSI-underrun display glitches.
Used with `tools/display_glitch_watch.py --stress` to verify the "BSOD" fix
(see changelog). Off by default; not persisted.

### windows info
Show window manager layout information: display dimensions, region rectangles for
header, transcript, input row, and keyboard. Uses `windows_get_rect()` and
`windows_get_display_width()`/`windows_get_display_height()`.

### keyboard show|hide|toggle|status|mode
Control the on-screen keyboard visibility. `hide` removes the keyboard and
expands the transcript area; `show` restores it. `toggle` switches between
visible and hidden. `status` reports current visibility, mode, height, and the
external-input state (`external=on` while a USB keyboard is attached and the
OSK is auto-hidden). Tapping the input line — or the transcript, when the OSK
is hidden and no USB keyboard is attached — summons the on-screen keyboard.

`keyboard mode` prints the current page (`keyboard.page=<name>`) and
`keyboard mode <page>` switches it. Pages: `text_lower` (alias `letters`),
`text_upper` (`caps`), `number` (`num`), `symbols` (`special`), `nav`, and
`nav2` (`edit`). The two `nav` pages are the editor control pages; the editor
selects `nav` itself when it opens (see [editor.md](editor.md)). The page is
**not persisted**: the touch keyboard always starts on the letters page at boot,
and every ready-made modal (`dialog`/`list`/`ask`/`browse`/`view`/`hexview`/
`image`/`form`) resets it to letters when it opens.

`keyboard nav [on|off]` controls the symbols/edit page **`Nav` key
availability**. The `Nav` key is only useful where the editor navigation page
is reachable, so it is greyed out (disabled, and it never fires) in every other
context — the shell prompt, batch apps, non-editor modals. The shell enables it
automatically while the editor is open; batch apps request it explicitly:

```
keyboard nav on     rem enable the Nav key while my app drives the editor pages
...                 rem use the navigation page
keyboard nav off    rem release it
```

Requests are reference-counted and ORed with the shell context, so nested
requesters are safe. `keyboard nav` (no argument) prints `keyboard.nav=on|off`.
The `ui state` line also reports the current page's key as `nav=on` (usable),
`nav=off` (greyed), or `nav=na` (page has no Nav key).

The on-screen symbols keyboard covers every printable ASCII character
(0x20-0x7E), including the shell-critical pipe `|`, caret `^` (the shell
escape character), tilde `~`, and backtick, so DOS operators and escaped
characters can be typed directly. Use the `1#` / `abc` mode buttons to switch
between text and symbols. The shell input row also has a `Tab` button that runs
the same completion as the USB `Tab` key.

### ui tap|longpress|swipe|press|move|release|key|target|targets|hit|state|links|link|selection
Synthetic touch automation and UI inspection (firmware `components/uitest/` +
`components/command/ui_commands.c`). A second LVGL pointer indev is driven by
the command, so `ui` taps go through the normal hit-testing/event path — the
same code a finger exercises.

- `ui tap <x> <y> [ms]` — press+release at a display pixel.
- `ui longpress <x> <y> [ms]` — hold past the LVGL long-press time (default 800).
- `ui swipe <x1> <y1> <x2> <y2> [ms] [steps]` — paced drag then release.
- `ui press <x> <y>` / `ui move <x> <y>` / `ui release` — low-level hold/drag.
- `ui key <label> [ms]` — tap an on-screen-keyboard key by its label.
- `ui targets [/b] [/v:NAME]` — list every tappable widget as
  `id x y w h name` (buttonmatrices expand to one row per key, `kbd:<label>`).
  A textarea is always named `textarea`, never by its document text.
  A trailing ` [C]` marks a clipped widget that extends outside an ancestor's
  bounds (e.g. an off-view scroll-list row) and therefore is not visible or
  tappable where reported.
- `ui target <id>` — activate a listed target (its own click/value event).
- `ui selection copy|clear` — the serial face of the
  shared text selection: `copy` copies the current selection (the open
  modal pager's character range, or the transcript's row range) to the
  shell clipboard and prints `ui.selection: copied|none`; `clear` drops
  it on both surfaces. It works while a modal blocks the worker (the
  console reader claims it, like `ui tap`), which is how a script
  drives the pager selection.
- `ui hit <x> <y> [/v:NAME]` — report the target id under a point.
- `ui links` — list transcript link/anchor regions as `id label -> command`
  (dense indices for `ui link`). `ui links /clear` drops every region and any
  armed preview; `cls` also clears them now (automation reset).
- `ui link <n>` — semantically activate link `n`: the same fire path as a
  transcript tap (confirm-gated links preview first, `ui.link: preview`; a
  repeat runs — no coordinate race with the auto-scrolling transcript, the
  `ui target` pattern for links).
- `ui state [/b] [/v:NAME]` — active modal, keyboard visibility/mode, editor
  document state, the shell input-line text, the inline `ghost=` completion
  suffix, the active `search=` reverse-search query, the current page's
  `nav=on|off|na` capability-key state, the shared-pointer `cursor=X,Y`
  (native pixels), and the armed tap-confirm `link=<label|none>`.

Batch-friendly: `ERRORLEVEL` 0/1/2, `/b` bare output, `/v:NAME` result
variables, redirection. While a modal blocks the command worker a `ui` line is
handled by the console-reader task, so the editor/dialog/list UI can be driven
over serial (this is what `tools/ui_touch_test.py` uses). Reference batch demo:
`apps/uitest/UITEST.BAT`.

### font info | font coverage | font list | font set | font size
Font roles and live switching (`components/font/` registry: terminal role
for monospace surfaces, UI role for chrome with a Montserrat icon fallback,
and a **reading** role for the `view` viewer and the editor Markdown
preview, where proportional/serif faces are allowed).
`font info` shows roles, line heights, fallback state. `font coverage`
prints labeled glyph rows whose serial bytes are exact. `font list` shows
built-ins plus `sd:/FONTS/*.ttf|*.otf` with per-role `name@px`.
`font set <terminal|ui|reading> <name> [/save]` switches live (`/save`
persists to CONFIG.SYS, restored at first SD mount; terminal refuses
proportional fonts and sizes that break the 80x25 grid, naming the max that
fits; reading defaults to the proportional UI face until an SD serif TTF is
selected). The 80-column TUI grid automatically falls back to the committed 8 px
extended unscii (`components/tui/tui_font_8.c`, generated by
`tools/gen_tui_font.py`) whenever the active terminal font's cell advance would
overflow the transcript width; the shell transcript itself keeps the terminal
font. `font size <terminal|ui|reading> <px 10..28> [/save]` resizes TTF-backed
roles (bitmaps refuse — they are fixed-size). Missing/corrupt TTFs fail with
an errorlevel and never disturb the current fonts; without SD the built-ins
carry the full UI. NotoSansSC auto-attaches as a CJK fallback tail whenever
present (never a selectable terminal primary). Known limits: stb picks one
cmap subtable, so U+2600/2601 miss via the SC tail (DejaVu covers them);
very long CJK rows can wrap-mangle ~3 chars (short lines are exact). The
reading role ships a serif face (`DejaVuSerif` in `assets/fonts/`, pushed to
`sd:/FONTS/`; auto-selected at first mount) plus reader line spacing
(`P4_CONFIG_READING_LINE_SPACING`).
### theme list | show [name] | set <name> [/save]

Switch the UI color theme. Four built-ins ship: `default` (forest green CRT,
pixel-identical to the compiled palette), `amber` (amber phosphor), `ice`
(cool blue), and `mono` (neutral grey). Each table holds the chrome colors
(screen/transcript/input-row/keyboard backgrounds, accent/body/muted/warn
text, header panel tints, modal border/title/message) and the font roles.

- `theme list` — one line per built-in (the active one marked `*`).
- `theme show [name]` — print the active table (or a named one): colors as
  `RRGGBB` and the font roles/sizes.
- `theme set <name> [/save]` — swap the active table and re-apply it live to
  the screen/transcript/input row, the keyboard, and the header. `/save`
  writes the choice to `sd:/APPS/SHELL.INI` (`theme=<name>`) and it restores
  at the next boot's first SD mount. Modal surfaces pick up the table when
  they next open.

Fonts stay under the `font` verb; `theme set` changes colors only. ERRORLEVEL:
`0` ok, `1` unknown theme (the active theme is unchanged) or a `/save` that
could not write, `2` usage. Companion UI: **Settings ‣ Theme**. The
`sd:/APPS/THEME.INI` file format is reserved for a future per-key override;
today the choice lives in `SHELL.INI`.

### cursor [block|bar] [blink <ms 0..2000|off>]
Input-line cursor style (session-only): block (editor-like full cell) or
thin bar, plus blink period (`off`/0 = steady). Blink also retimes an open
editor. Defaults from `P4_CONFIG_CURSOR_BLINK_MS` (shared with the editor
timer). USB keyboard: arrows move, Ctrl+arrows word-jump, Home/End jump.

### markdown <file> | markdown -e <text> | markdown on | off | markdown export <src> <out> [text|html|print|epub]
Render Markdown (CommonMark-ish subset: headings, nested lists, quotes,
fences, GFM tables with alignment, task lists, bold/italic/strike/code,
links as `text (url)`) through the ANSI SGR pipeline, so spans style it on
screen (bold/italic via DejaVu TTF variants with bright fallback,
underline/strike decor) and serial terminals render it natively.
`markdown on|off` toggles auto-render of `echo`/`type` output (default on).
Auto-render is per-line and flanking-safe: `2 * 3`, `foo_bar`, and `*ptr`
pass through untouched (no closer, no style); `echo /raw ...` bypasses per
invocation. Batch scripts with literal `#`/`*` lines should use `/raw`.
`type` renders `.md` per line (tables align only in document mode, i.e. the
`markdown` command, which buffers full tables). Tables measure display width
(ASCII 1, CJK 2) so CJK columns align.

**`markdown export <src> <out> [text|html|print|epub]`** writes `src` to `out` as a
portable document (writerdeck): `text` renders then strips SGR (the same
plain-text bridge the viewer uses); `html` writes a standalone
`<!DOCTYPE html>` reader page (embedded CSS, `<title>` from the source
basename, body = headings, lists, quotes, fences, bold/italic/strike/code,
links, escaped text) for sharing without extra assets; `print` lays the text
 out in fixed pages
 (`P4_CONFIG_PRINT_COLUMNS` x `P4_CONFIG_PRINT_ROWS`, default 80x60) with a
 `title   Page N` header and a form feed between pages — a PDF-less document for
 printing. `epub` writes a one-chapter EPUB 3 book (`mimetype` first and
 stored, `META-INF/container.xml`, OPF, nav, NCX, and one XHTML chapter
 rendered by the same Markdown-to-HTML writer) that `epub open` reads on the
 device and any EPUB reader can open elsewhere; there is one ZIP writer for
 it (`zip_writer`), not a second packager. Sources past 64 KB are refused, not
 truncated (`markdown export: ... is larger than 64 KB - not exported`);
 output that
 would expand past `P4_CONFIG_MD_EXPORT_MAX_BYTES` (256 KB) is likewise
 refused unwritten. The write is atomic (`storage_write_text_file`); an EPUB
 write that fails part-way removes the partial archive. Pass
 exactly one format (`text|html|print|epub`); naming two is a usage error. An
  exported `.html` serves over `httpd`
  (`httpd start`, then `http://<ip>/<name>.HTML`), and its images are
  relative-path references, so keep the page beside its image files (or serve
  it from the SD over `httpd`). ERRORLEVEL: `0` ok,
  `1` open/write/refused failure, `2` usage/unknown format.

**Reading and editing HTML.** `.html`/`.htm` are a first-class text type:
`view`/`open`/`type` render them (headings, nested lists, tables, frames,
quotes, links, images, entities) through the same ANSI pipeline via the
built-in reader (`components/markdown/html_read.c`), and `edit` opens them with
HTML syntax highlighting (tags, attributes, values, comments, doctype) plus
the `<!-- -->` comment toggle; the editor preview (`Ctrl+P`) renders HTML too.
`view --raw` (and `open --raw`) still shows the source markup. `type` renders
HTML in document mode (tags are parsed, not shown). The reader is bounded by
`P4_CONFIG_HTML_RENDER_MAX_BYTES` (256 KB).

### markdown / spellcheck / templates (writerdeck)

The writing-oriented surfaces share one theme:

- **Focus / typewriter** — `edit <file> /focus` hides the header and keyboard
  and keeps the caret centred (toggle `Ctrl+Shift+F` / `Focus` / `\focus`).
- **Word count** — the editor status bar shows `W n` live.
- **Reading typography** — `view` (for `.md` and `.html`) and the editor's
  Markdown/HTML preview render in the `reading` font role (proportional/serif allowed):
  `font set reading <name>` / `font size reading <px>` (persisted like the
  other roles). A proportional **serif** face (`DejaVuSerif`, vendored in
  `assets/fonts/`) is auto-selected at first SD mount when present, and
  `P4_CONFIG_READING_LINE_SPACING` adds reader line spacing. The terminal role
  stays monospace-only.
- **Spellcheck** — see below.
- **Templates** — see below.

### Spellcheck

The editor underlines misspellings using an offline wordlist on the SD card.
The default is `sd:/DICTS/<name>.words` (`<name>` = `P4_CONFIG_SPELL_DICT_NAME`,
default `en`): one lower-case word per line. A curated `en` sample ships in
`apps/dicts/` — push it with `python apps/push_dicts.py <COM_PORT>`. Toggle
with the nav/edit `Spell` key, `Ctrl+Shift+S`, or the serial verb `\spell`;
the status bar shows `SPELL` while on. With no dictionary present the toggle
reports the expected path and stays off. The wordlist is loaded once per
session into PSRAM (read through an internal DMA bounce buffer, since PSRAM
is not DMA-capable) and bounded by `P4_CONFIG_SPELL_MAX_BYTES` /
`P4_CONFIG_SPELL_MAX_WORDS`; lookups themselves accept any token length,
single-character words included. Tokenization is UTF-8 aware: in-word
`'`/`-` (plus U+2019) keep `don't`/`well-known` whole (a contraction passes
when its parts do, so `don't` needs `don`); tokens with CJK, digits, `_`, or
non-ASCII Latin letters are never flagged, since the wordlist cannot cover
them. Underlines compose with word-wrap. `P4_CONFIG_SPELL_ENABLE=0` compiles
the engine out and makes the toggle report that it is disabled.

**User dictionary.** Words you add live in `sd:/DICTS/user.words` (same
one-per-line format, `P4_CONFIG_SPELL_USER_FILE`, capped at
`P4_CONFIG_SPELL_USER_MAX_WORDS`) and are checked before the base list, so
they silence underlines immediately. Learn the word under the cursor with
`Ctrl+D` (any physical keyboard) or the serial verb `\spell-add [word]`;
`\spell-forget <word>` removes a learned word again (base words are never
removable), `\spell-ignore [word]` skips a word for this session only, and
`\spell-list` shows the overlay count. Outside the editor the same store is
managed with `spell learn <word> | spell forget <word> | spell list user`
(ERRORLEVEL 0 ok, 1 failed/absent, 2 usage). Learned words persist on the card
at once (no save step); pull them home with
`python apps/push_dicts.py pull`, or union them into the local file with
`python apps/push_dicts.py merge`.

### Document templates

New-file seeds live in `sd:/TEMPLATES/<name>.MD`. `edit <file> /template <name>`
starts a **new** buffer pre-filled from that template (the target file must not
already exist — an existing file is never overwritten). Templates ship in
`apps/templates/` (`LETTER.MD`, `NOTE.MD`, `LOG.MD`) and are pushed with
`python apps/push_templates.py <COM_PORT>`. The `WRITER` reference app
(`apps/writer/WRITER.BAT`) exercises the flow without an interactive session
(template seed → build → `markdown` render → all three `markdown export`
formats → spell-wordlist check → share over `httpd`) and prints the
interactive commands (`/focus`, preview, `Spell`) it cannot drive itself.

### config [KEY=VALUE | KEY value | save | reset [key] | factory]
Read and write the persistent settings stored in `sd:/CONFIG.SYS` — the same
file the boot component parses at startup, so a saved setting is re-applied on
every boot with no extra boot code.

- `config` — show every tracked setting: current value, factory default, and
  whether it is saved in CONFIG.SYS.
- `config BRIGHTNESS` — show one setting.
- `config BRIGHTNESS=40` (or `config BRIGHTNESS 40`) — apply the setting now
  and write `BRIGHTNESS=40` into CONFIG.SYS. A value may span several tokens
  (e.g. `config PROMPT PS $p$g`).
- `config save` — persist the current value of every tracked setting.
- `config reset` — restore every tracked default in RAM and remove all
  tracked directive lines. `config reset <key>` does the same for one key.
- `config factory` — full factory reset: restores every default, clears
  history/aliases/known-networks, and deletes CONFIG.SYS, AUTOEXEC.BAT,
  WIFI.KNOWN, ALIASES.BAT, and HISTORY.TXT (the default boot files are
  regenerated at the next boot). Gated by the same interactive "YES"
  confirmation as `format` and is refused from batch files.

Tracked settings and their CONFIG.SYS directive:

| Key | Directive | Default | Applies to |
|-----|-----------|---------|------------|
| `BRIGHTNESS` | `BRIGHTNESS=0-100` | `P4_CONFIG_DISPLAY_DEFAULT_BRIGHTNESS` | backlight |
| `ROTATE` | `ROTATE=0\|90\|180\|270` | `0` | display rotation |
| `VOLUME` | `VOLUME=0-100` | `P4_CONFIG_VOLUME_DEFAULT_PCT` | speaker |
| `PROMPT` | `PROMPT=template` | `P4_CONFIG_PROMPT_DEFAULT_TEMPLATE` | prompt line |
| `WIFI_AUTOCONNECT` | `WIFI_AUTOCONNECT=ON\|OFF` | `ON` | watchdog auto-retry |
| `DISPLAY_TIMEOUT` | `DISPLAY_TIMEOUT=<secs\|OFF>` | `0` | idle display-off |
| `OSK` | `OSK=ON\|OFF` | `ON` | on-screen keyboard at boot |
| `HEADER` | `HEADER=ON\|OFF` | `ON` | header status bar at boot |
| `HEADER_MODE` | `HEADER_MODE=AUTO\|FULL\|COMPACT` | `AUTO` | header layout density at boot |
| `LAUNCH_APP` | `LAUNCH_APP=<app>` | *(none)* | offer to run a `.bat` app after boot |

CONFIG.SYS is edited in place with a guarded, atomic temp-file+rename write;
comments, blank lines, and unknown directives (e.g. `WIFI_SSID=`,
`GPIO ...`, `SET ...`) are preserved. `P4_CONFIG_CONFIG_MAX_BYTES` (16 KB)
bounds the file size the command handles. Errors set ERRORLEVEL 1, usage
errors 2; output is transcript-based, so `config > file` and pipes work.

### battery
Read battery ADC pin (GPIO53, 2:1 divider), show scaled voltage, estimated percentage (3.3V-4.2V range), raw ADC data, and light-sleep state.

### battery sleep <on|off|status>
Request or inspect light sleep. Only available when CONFIG_PM_ENABLE is enabled in sdkconfig.

### power [status] | power idle [seconds|off]
Report power-management state: PM enabled status, the automatic light sleep
request (`battery sleep on|off`), display power state, the idle display-off
timeout, Wi-Fi link state, battery level/voltage, the configured wake GPIO,
the assembled wake sources (`power.wake_sources`, with a deep-sleep
eligibility note), and the last sleep wake-up cause.

`power idle <seconds>` turns the display backlight off after that many seconds
without user input (touch, USB keyboard/mouse, or a serial command); `power
idle 0` / `power idle off` disables; `power idle` prints the setting. A fresh
touch, keypress, mouse wheel, or serial command wakes the display back to the
live shell. The timeout is capped at `P4_CONFIG_POWER_IDLE_DISPLAY_MAX_SECS`
and can be set at boot with the CONFIG.SYS `DISPLAY_TIMEOUT=` directive.
Returns an ERRORLEVEL (0 ok / 2 usage).

### delay <ms>
A pure, deterministic wait of `<ms>` milliseconds. Unlike `sleep` (light
sleep: blanks the display, tears down Wi-Fi), `delay` simply blocks the
command worker — the right tool for melodies, animations, and pacing in batch
files. Clamped to `P4_CONFIG_DELAY_MAX_MS`. In 100 ms chunks, so a
background job (`start`) stays killable during long waits. ERRORLEVEL:
0 ok / 1 stopped by `taskkill` / 2 usage.

```
delay 250
tone 523 180 & delay 450   (spaces notes out so they don't overlap)
```

### start [/wait] [/t:secs] <command> [args] | taskkill <job>
`start` runs a command line or batch file as a background job on a pooled
worker task (`bg0`..`bgN`, pool size `P4_CONFIG_BG_TASKS`). Bare `start`
lists the pool. A resolvable batch file runs as a script, anything else
through the normal pipeline:

```
start ADVENT          (adventure game in the background)
start MOOD.BAT happy
start /wait BACKUP.BAT        (join: block until the job finishes, EL=its EL)
start /t:30 SLOW.BAT          (auto-kill after 30 s, like taskkill)
taskkill bg0          (cooperative stop: batch lines and `delay` exit early)
taskkill bg*           (wildcard: stop all jobs matching pattern, e.g. bg*, *.bat)
```

Each job owns a private batch context (frames, errorlevel, `%*`, goto),
transcript defer slot, and storage redirect slot. **Environment writes are
job-private**: a bg job reads the global table but `set` lands in a
lazily-allocated per-job overlay (`P4_CONFIG_BG_ENV_SLOTS` slots, freed at
job exit), so a background `set` never leaks into the foreground; aliases
stay global by design. `himem` blocks are owner-tracked with a per-job quota
(see below) and freed at job exit — nothing a job allocates outlives it (no
TSRs). Modal/key-wait/appmode verbs (`ask`, `dialog`, `choice`,
`pause`, `view`, fullscreen TUI) refuse headlessly in a bg job instead of
blocking the shared UI. Stops are cooperative: `taskkill` (or the `/t:`
deadline) sets the slot's kill flag, checked per batch line and per 100 ms
of `delay`; a job inside a single long native command runs it to completion.
`/wait` polls the same way (Ctrl+C breaks the wait only — the job keeps
running detached). Pool stacks live in PSRAM
(32 KB internal no longer fits at runtime), so `start` is refused while a
C6 OTA is pending and `c6ota` is refused while a job runs — flash writes
make PSRAM briefly inaccessible. ERRORLEVEL (`start`): 0 started|job EL
with `/wait` / 1 pool full|unavailable|OTA pending|wait interrupted /
2 usage. ERRORLEVEL (`taskkill`):
0 stop requested / 1 no such job|already finished / 2 usage.

### suspend <job> | resume <job> | nice <job> <1..3|+n|-n> | taskmgr
Task-manager control over pool slots only (`bg0`..`bgN`): system tasks
(LVGL, idle, telemetry) are untouchable — `ps`/`tasks`/`top` stay
read-only by design.

```
suspend bg0         (freeze; deadlines pause, taskkill wakes it to stop)
resume bg0          (thaw; refused unless suspended)
nice bg0 3          (absolute priority 1..3, bounds P4_CONFIG_TMGR_PRIO_MIN/MAX)
nice bg0 -1         (relative adjust, clamped; renice is an alias)
taskmgr             (open the TASKMGR.BAT task manager app)
```

A suspended job holds whatever it held (mutexes stay owned, SD sessions
stay open) — freeze is for inspection and pacing, not for breaking
deadlocks. `taskkill` on a suspended job resumes it first so the stop
applies immediately (`stop requested (resumed to stop)`). A job can never
suspend its own slot. Per-slot CPU% (since spawn), stack high-water,
overlay bytes and himem bytes ride along in the pool listing and in
`start /b` machine rows
(`bgN|state|exit|prio|cpu|stack|ovl|himem|line`, `-1` when unknown).
ERRORLEVEL (`suspend`/`resume`): 0 ok / 1 no such job|not
running|already (un)suspended|own slot / 2 usage. ERRORLEVEL (`nice`):
0 ok / 1 no such job|not running|priority outside 1..3 / 2 usage.

### Task-manager events (tmgr_exit | tmgr_svc_restart | tmgr_pool_full)
Well-known `signal`/`wait` names (`P4_CONFIG_TMGR_EVENT_*`) so batch
automation can rendezvous with the pool instead of polling it:

```
wait tmgr_exit /t:5             (one job exit wakes exactly one waiter)
wait tmgr_svc_restart /t:30     (supervisor restarted a service)
wait tmgr_pool_full /t:5        (a launch found no free slot)
```

Every job exit fires `tmgr_exit` (auto-clear: one signal wakes one
waiter); every supervisor restart fires `tmgr_svc_restart` with a WARN
header notification (`service '<name>' restarted`); every refused launch
fires `tmgr_pool_full` with a WARN notification; a parked service posts an
ERR notification (`service '<name>' parked after N restarts`). The
reference consumer is `apps/taskmgr/TASKMGR.BAT` (Refresh/Save views).

### himem [info] | alloc | free | lock | unlock | fill | load | save | crc
XMS-style extended memory for batch apps: handle blocks over PSRAM above
the 64-variable environment ceiling, for staging bulk data (file slices,
computed tables) without touching the SD card. One table
(`P4_CONFIG_HIMEM_HANDLES` handles), zeroed at alloc; blocks never move, so
`lock` guards against `free` rather than promising relocation:

```
himem alloc 64K /v:H         (handle number in %H%)
himem fill %H% 0
himem load %H% DATA.BIN
himem crc %H%                (himem.crc: B737FB1A — single strutil CRC-32)
himem save %H% OUT.BIN
himem free %H%
```

Sizes take decimal, `0x` hex, or DOS `K`/`M` suffixes; `fill`/`load`/`save`/
`crc` take `[offset] [count]` (count 0 = to end of block). A bg job's
holdings are capped by `P4_CONFIG_HIMEM_JOB_QUOTA_BYTES` (foreground
uncapped) and freed automatically when the job exits, locked or not.
ERRORLEVEL: 0 ok / 1 failure (full/quota/foreign/locked/range) / 2 usage.

### service install | remove | list | start | stop
Resident services — TSRs that survive: named background lines persisted in
`sd:/SERVICES.INI` (shared INI core, no new format), supervised by a 5 s
timer, and re-started at boot after AUTOEXEC.BAT:

```
service install svc "SVC" /restart      (reinstall = replace; autostart on)
service install memlog "MEMLOG 300000" /restart /noauto
service list                            (state, flags, restarts, line)
service start svc
service stop svc                        (admin off switch: never restarted)
service remove svc                      (refused while running)
```

**Drive-aware installs (v1.4.3).** When the installed command's first token
is a bare script name and only `usb:/APPS/<name>` exists, the registry stores
that explicit path; the service then runs with `APPDRIVE=usb:` and keeps its
data on the stick. SD/PATH copies win and are stored unchanged. The registry
itself (`sd:/SERVICES.INI`) stays on SD by design.

`start` launches immediately and marks supervised; unexpected exits (anything
except `service stop`, **including `taskkill`**) restart within one tick,
bounded by `P4_CONFIG_SVC_RESTART_MAX` restarts per boot (then `parked`).
Each restart fires `tmgr_svc_restart` and posts a WARN header notification;
parking posts an ERR notification.
One-shot services (no `/restart`) come to rest after their first exit.
`stop` never counts and never restarts. Pool-full/OTA launch failures retry
uncounted. Only the first `P4_CONFIG_BG_EAGER_TASKS` pool tasks exist at
boot; further slots are created lazily on first claim (past the boot heap
window), so all `P4_CONFIG_BG_TASKS` slots work identically once up.
ERRORLEVEL: 0 ok / 1 failure (full/running/not-found/pool-busy) / 2 usage.

### lock <name> [/t:secs] | unlock <name> | signal <name> | wait <name> [/t:secs]
Batch-level concurrency primitives for background jobs (one mutex table +
one event table in the batch engine). Names are `[A-Za-z0-9_-]+`
(case-sensitive), up to `P4_CONFIG_SYNC_MUTEX_MAX` mutexes and
`P4_CONFIG_SYNC_EVENT_MAX` events:

```
lock memlog                   (take; blocks, /t: bounds the wait)
unlock memlog                 (owner only, or the foreground supervisor)
signal moodtick               (sticky until taken)
wait moodtick /t:10           (auto-clears on take: one signal wakes one waiter)
```

All blocking waits poll in 100 ms chunks, so `taskkill`, `start /t:`, and
Ctrl+C stay responsive mid-wait. Mutexes are owner-tracked and released
automatically when the owning job exits — a dead job can never wedge one.
Signals are sticky (no waiter needed yet) and table-bounded. The pool
reserves `tmgr_exit`, `tmgr_svc_restart`, and `tmgr_pool_full` for
task-manager rendezvous (see above); application signals should use other
names.
ERRORLEVEL: 0 ok / 1 failure (timeout/foreign/full) / 2 usage.

### Background apps: services, alarms, calendar

A "background app" is an ordinary batch file started with `start` (or fired
by the alarm scheduler), so it runs on the background worker while the shell
stays live. The rules are the reverse of the display rule: background code
uses only **headless-safe** verbs — file/DB/INI/calendar I/O, `notify`,
`tone`/`beep`, `led`, `delay`, `if`/`for`/`goto` — and must never call
`draw`, `gfx`, `dialog`/`list`/`ask`/`browse`/`view`/`hexview`, `choice`,
`pause`, `anchor`, or `appmode` (they refuse in bg with ERRORLEVEL 1, or fall
back to a delay for `pause`/`choice`). Use `delay` (killable in 100 ms
slices) rather than `sleep`, which tears Wi-Fi down.

Two schedulers exist, and they compose:

- **`start`** — manual, immediate, one pooled slot (`bg0`..`bgN`,
  `P4_CONFIG_BG_TASKS` slots; bare `start` lists them). `start /wait` joins,
  `start /t:secs` auto-kills. Ideal for one-off background work.
- **Resident `service`s** — installed (`service install svc "SVC" /restart`),
  supervised (restart on unexpected exit, `taskkill` included), boot-persistent
  (`sd:/SERVICES.INI`, autostart unless `/noauto`). Reference:
  `apps/companion/SVC.BAT` (companion service demo with calendar ticks);
  `apps/mood/MOODSVC.BAT` (headless heap sampler feeding `MOODLAST.INI` for
  the MOOD dashboard's Service view); `apps/companion/MEMLOG.BAT` (bounded
  memory CSV log under the `memlog` mutex). Companion exposes services under
  **Live System ‣ Services** (Status / Start / Stop / List alarms /
  Run agenda now), now driving the `service` verbs.
- **`alarm`** — time-based and persistent (`sd:/ALARMS`), polled every
  `P4_CONFIG_ALARM_POLL_MS` (30 s) with boot catch-up. `alarm add DATE TIME
  /run:APP.BAT [/daily|/weekly:mask|/monthly|/yearly] [/day:D] [/month:M]
  [/byw:N|last] [/beep] [/led] [/silent]` queues
  `call APP.BAT` on the command worker when the time arrives, so a batch
  file can be the action. `cal [today|week|next|YYYY-MM]` reads the same store.
  Reference job: `apps/companion/AGENDA.BAT` (`cal today` + `cal next` +
  `notify`), runnable foreground or scheduled.

`notify TEXT [/t:secs]` posts the header notification (bg-safe), and
`notify -` clears it. Because background stdout is deferred into the shared
transcript, a service can log with plain `echo`. One display writer at a
time is still the rule, so a background app has no UI of its own — it reacts
and logs; the UI belongs to the foreground shell and `draw list`/`draw
table` apps such as TCMD.

### sleep [seconds]
Enter light sleep. RAM is retained, so the shell resumes with all state
(env, aliases, cwd, variables) intact. With no argument the duration is
`P4_CONFIG_POWER_SLEEP_DEFAULT_SECS` (60 s); `sleep 0` clears the timer and
wakes only from an external source. Before sleeping, the display is blanked
and Wi-Fi/hosted state is torn down through `networking_wifi_shutdown()`.
On wake the wake cause is reported and the display is restored. When Wi-Fi
was connected before sleeping, the wake path re-establishes it automatically
in the background (`networking_wifi_request_wake_restore()`, the same request
shape as the post-OTA restore) instead of leaving a manual `wifi connect` —
the line-current palmtop behaviour. Light-sleep Wi-Fi teardown can be
disabled with `P4_CONFIG_POWER_LIGHT_SLEEP_SHUTDOWN_WIFI=0`.

Wake sources: the timer is always available. Light sleep can wake from any
IO, so `sleep` also arms the touch controller interrupt when the fitted panel
wires it (`P4_CONFIG_POWER_WAKE_TOUCH`) and the Tab5Keyboard interrupt on
GPIO50 (`P4_CONFIG_POWER_WAKE_KEYBOARD`), plus a user-wired button on
`P4_CONFIG_POWER_WAKE_GPIO`. The touch interrupt is read from the live panel
driver, not the compile-time pin macro: the M5Stack Tab5 keeps it on GPIO23
for ST7123/ST7121 units but straps GPIO23 low and reports **no** interrupt on
ILI9881C+GT911 units, so `sleep` reports touch wake honestly per revision and
never arms a strapped pin. The JC1060P470 reference has no touch interrupt
wired at all. For an always-on touch/USB-wake screen use `power idle` instead.

### deepsleep [seconds]
Enter deep sleep. RAM is lost, so on wake the device boots fresh (same path
as `reboot`). With `seconds` the chip wakes on a timer; without it, wake
requires an external wake source. Battery level is reported before sleeping.
Deep sleep can only wake from an RTC IO, so the user GPIO
(`P4_CONFIG_POWER_WAKE_GPIO`) is armed only when it is in the ESP32-P4 RTC
domain (GPIO0..GPIO15); a pin outside that range is reported honestly and the
timer remains the only source. The touch and keyboard interrupts cannot wake
deep sleep (both are outside the RTC domain).

### shutdown (alias poweroff)
Shut the board down: flush recall history and the wall-time anchor, stop Wi-Fi,
blank the panel/audio, darken every status LED, then cut power. On the M5Stack
Tab5 this pulses the PMIC power-off latch (PI4IOE5V6408 P4 on 0x44); on a board
with no software power latch (the JC1060P470 reference) it falls back to deep
sleep. Returns only if the latch fails (then it deep-sleeps anyway).

### imu [read] | imu status | imu rotate <on|off>
Reads the M5Stack Tab5 BMI270 six-axis IMU (`components/imu/`, SYS I2C 0x68).

- `imu` / `imu read` — prints acceleration (m/s²), angular rate (deg/s),
  pitch/roll, and the classified held orientation. It also publishes the sample
  to the environment (`IMU_AX/AY/AZ`, `IMU_GX/GY/GZ`, `IMU_PITCH`, `IMU_ROLL`,
  `IMU_ORIENT` = rotation degrees) so batch files can consume it.
- `imu status` — presence, orientation, and auto-rotate state.
- `imu rotate on|off` — enable/disable rotating the display as the board is
  turned (gravity-based, with hysteresis; off by default). A manual `rotate`
  does not disable auto-rotate.

On boards without an IMU every form reports the gap honestly (ERRORLEVEL 1).

### camera init | camera snap <file.bmp>
Powers and initialises the M5Stack Tab5 MIPI-CSI camera (SC202CS at SCCB 0x36)
through the managed `espressif/esp_video` stack. `camera snap` captures one
still and writes a **24-bit BMP** (the only format supported; non-`.bmp` names
are rejected). Live preview is future work. On boards without a camera the
command reports the gap (ERRORLEVEL 1); a detached camera module fails sensor
detection and reports NOT_FOUND.

### volume [<0-100>]
Set speaker volume through the board codec path (ES8311 on the reference
board, ES8388 on the Tab5). `volume` with no argument
prints the current level (`volume: <pct>%`); `volume <0-100>` sets it. All
audio output (`beep`, `tone`, `wavplay`) rides on this volume. Returns an
ERRORLEVEL (0 ok / 2 usage).

### beep
Play a short default tone (`P4_CONFIG_BEEP_FREQ_HZ` 880 Hz for
`P4_CONFIG_BEEP_DURATION_MS` 100 ms). Returns immediately (background
playback). ERRORLEVEL: 0 started, 1 busy, 2 usage.

### tone <freq> [ms]
Play a sine wave at `freq` (20..`P4_CONFIG_TONE_FREQ_MAX` Hz) for `ms`
(10..`P4_CONFIG_TONE_DURATION_MAX_MS`, default
`P4_CONFIG_TONE_DURATION_DEFAULT_MS`). Background playback with a short
fade-in/out. ERRORLEVEL: 0 started, 1 busy, 2 usage.

### wavplay <file>
Stream a short 16-bit PCM WAV from the SD card through the speaker. Mono or
stereo at 22050 or 44100 Hz are accepted (stereo is mixed to mono, 44100 is
decimated to 22050); other formats are rejected. Files are bounded by
`P4_CONFIG_WAV_MAX_BYTES`. Background playback. ERRORLEVEL: 0 started,
1 busy / file not found, 2 usage.

### audio status | audio stop | audio diag | audio output [auto|speaker|headphones] [/b] [/v:NAME]
`audio status` reports `playing` or `idle`, plus the output mode
(`audio.output:`), the effective route (`audio.route: speaker|headphones`), and
the jack state (`audio.jack: in|out|n/a` — `n/a` on boards without a jack).
`audio stop` cuts the current
background playback short (useful for a long tone or WAV). `audio diag` prints
the live speaker-codec register dump (`audio.regs.*`, Tab5 only) for hardware
debugging. ERRORLEVEL 0/1/2.

`audio output` selects where playback goes. `auto` (default) plays the speaker
unless headphones are detected; `speaker` forces the amp on; `headphones`
forces it off. On the Tab5 a 3.5 mm plug is detected on the headphone line and
auto-mutes the speaker amp; on boards without a jack the route is always the
speaker (`headphones` is accepted with a note). The speaker amp is gated to
the playback window only (enabled after the codec opens with clocks running,
muted before every close; always off while idle), so a powered but clockless
codec can never idle as white noise through the speaker — `volume` and
`audio output` switches while idle never power the amp; the route takes effect
at the next play (or immediately mid-play). With `/b` the verb prints one plain route line for
`for /f`; with `/v:NAME` it stores the route in the environment. Persists via
`config AUDIO_OUTPUT=` (re-applied from CONFIG.SYS at boot). ERRORLEVEL: 0
ok, 1 apply/env failure, 2 usage.

### mic level [ms] | mic hear <freq> [ms] | mic audit [freq] | mic selftest
Microphone diagnostics (ES7210 front end on the Tab5; the reference board
records through its ES8311). `mic level [ms]` records the mic (default
`P4_CONFIG_MIC_DEFAULT_MS` 500 ms, max `P4_CONFIG_MIC_MAX_MS`) and reports
`mic.rms:` / `mic.peak:` sample levels in 16-bit LSB units — the room floor
when the speaker is idle, or the room plus the speaker output when a playback
is running (start a `tone` and run `mic level` to check audibility
objectively). `mic hear <freq> [ms]` is frequency-selective: it reports the
in-band tone RMS (`mic.hear.tone:`) beside the broadband total
(`mic.hear.total:`) and verdicts `heard` (ERRORLEVEL 0) only when the band
dominates — hiss spreads everywhere, a real tone does not. `mic audit [freq]`
(default 880 Hz — the band the onboard mics couple best; low bands can read
quiet even when the speaker plays) is the end-to-end speaker proof in one
lag-immune command: it records the room floor, plays the sine through the
speaker path, waits for actual streaming, listens with the tone detector
(retrying the record up to 3 times and keeping the best take, since playback
start can jitter on a loaded system), then stops and reports
`mic.audit.room/tone/total` plus a `speaker plays` / `speaker silent`
verdict. `mic selftest` records with the speaker amp forced
on and again with it forced off, then reports both pairs plus a verdict:
`HISS` (ERRORLEVEL 1) when the amp-on level dwarfs the room floor, `clean`
(ERRORLEVEL 0) otherwise. The amp is always left off afterwards. Refused while
a playback is active (the speaker and mic share the I2S clocks). On boards
without a microphone input both verbs report the gap (ERRORLEVEL 1).

### clip [text] | clip copy [N] | clip file <path> | clip read <file>
RAM clipboard for text, transcript lines, and files.

| Form | Effect |
|------|--------|
| clip | Print the clipboard (`clipboard: <text>` / `(file: <path>)` / `(empty)`). Redirectable: `clip > note.txt` saves it. |
| clip <text> | Set the clipboard to the text (`clip hello world`). |
| clip copy [N] | Copy the last N transcript lines (default 1, cap `P4_CONFIG_CLIP_COPY_LINES_MAX`) into the clipboard. |
| clip file <path> | Store a file reference in the clipboard (for `paste <dest>`). |
| clip read <file> | Load a text file's contents into the clipboard (bounded by `P4_CONFIG_CLIPBOARD_BYTES`). |

ERRORLEVEL: 0 ok / 1 empty, missing, or too-large / 2 usage.

### paste [<destination>]
`paste` inserts the clipboard into the input line at the cursor, so a copied
path or line can be edited and submitted immediately. With a destination
argument and a file-reference clipboard (`clip file`), `paste <dest>` copies
that file to the destination (a directory keeps the file's name) — file
copy-paste on the SD card. ERRORLEVEL: 0 ok / 1 empty or copy failure /
2 usage.

Examples:
```
clip copy 3          copy the last three transcript lines
paste                insert them into the input line
clip file CONFIG.SYS
paste backup\        copy CONFIG.SYS into backup\
clip read CONFIG.SYS
clip > out.txt       save the file text
```

### history | history /save [file] | history /load [file] | history /search <text> | history /clear
The recall history is heap-backed (up to `P4_CONFIG_COMMAND_HISTORY_DEPTH`
commands, capped at `P4_CONFIG_HISTORY_TOTAL_BYTES`) and Up/Down arrows recall
it. With `P4_CONFIG_HISTORY_AUTOSAVE` the profile (`P4_CONFIG_HISTORY_PROFILE`,
default `HISTORY.TXT`) is auto-loaded at the first SD mount and auto-saved 5 s
after the ring last changed; `reboot` flushes it before reset.

| Form | Effect |
|------|--------|
| history | List the numbered recall buffer (redirectable: `history > hist.txt`). |
| history /save [file] | Write the history to SD (default `P4_CONFIG_HISTORY_PROFILE`), atomic with partial-file cleanup. |
| history /load [file] | Restore history from SD (append, dedupe; blank and whitespace-only lines are skipped). |
| history /search <text> | Print matching entries (newest first, case-insensitive substring). Its own command line is skipped so the query cannot self-match. |
| history /clear | Clear the RAM history. |

ERRORLEVEL: 0 ok / 1 missing card or file or no match / 2 usage.

### Tab completion (USB keyboard)
Pressing **Tab** completes the current word at the end of the input line. The
candidate set comes from a **single source**: the shell help table. The first
token completes every help-listed command name, aliases, installed
`APPS/*.APPINFO` app names, and `.bat` files; any later token completes
subcommands/flags tokenized from that command's usage string, plus the
`launch`/`open`/`run` app names, `pkg` bundle names, and SD file/directory
paths (directories get a trailing `/`). A unique match fills in, repeated Tab
cycles up to `P4_CONFIG_COMPLETION_MAX_MATCHES` matches, and the first Tab with
several matches lists them in the transcript. Command lines accept up to
`P4_CONFIG_COMMAND_BYTES` (4096) characters.

### Ghost completion (typing ahead)
With `P4_CONFIG_COMPLETION_GHOST` the best completion's remaining suffix is
drawn muted immediately after the caret as you type; pressing **Right** or
**Tab** accepts it. The suggestion is SD-free (help table + aliases only, no
I/O), and is hidden when the caret is not at the end of the line, a modal owns
the screen, or the line already fills the visible width. It applies to the
shell input line only (not modal prompts).

### Ctrl+R reverse history search
Inside the shell input line, **Ctrl+R** starts an incremental,
case-insensitive search over the recall ring. Typed characters extend the
query (shown in a small overlay in the input row), the best/newest match fills
the line, **Ctrl+R** again cycles to older matches, **Enter** accepts the
current match, and **Esc** cancels and restores the draft. The same
substring test backs `history /search`.


### pwm <pin> <freq_hz> <duty_pct> | pwm stop <pin> | pwm status
Drive a non-reserved GPIO with an LEDC PWM signal. `pwm <pin> <freq_hz>
<duty_pct>` configures or updates the output (freq 1..`P4_CONFIG_PWM_FREQ_MAX_HZ`,
duty 0..100); `pwm stop <pin>` releases the channel and returns the pin to its
default; `pwm status` lists active outputs. The toolkit uses LEDC timers 0/2/3
and channels excluding the backlight's channel 1, with the same XTAL clock the
backlight auto-selects, so it never disturbs the display. Max concurrent
outputs: `P4_CONFIG_PWM_CHANNEL_MAX` (3). Reserved board lines are refused.

### freq <pin> <hz> | freq stop <pin> | freq status
Square-wave generator at 50% duty — the same LEDC engine as `pwm` at
`P4_CONFIG_PWM_DUTY_DEFAULT_PCT` (50). `freq stop <pin>` and `freq status`
share the `pwm` stop/status paths.

### adc <pin> [samples] | adc status
Read any ADC-capable, non-reserved GPIO with a fresh one-shot unit. `adc
<pin> [samples]` averages 1..`P4_CONFIG_ADC_MAX_SAMPLES` reads and reports the
raw code plus the calibrated voltage (0..~3.3 V at `P4_CONFIG_ADC_ATTEN`). `adc
status` live-samples every SOC ADC pin and lists only the ones that currently
read back, so a busy ADC unit is reported as unavailable. ADC1: GPIO16-23,
ADC2: GPIO49-54 (reserved lines skipped); pins whose ADC unit is held by
another driver get a clear "in use" error.

### i2c status | i2c scan [sda=.. scl=..] | i2c peek <addr> <reg> [sda=.. scl=..] | i2c poke <addr> <reg> <value> [sda=.. scl=..]
I2C bus tool over the `i2c_master` driver. With no pins, `i2c scan` / `peek` /
`poke` reuse the board's shared bus (SDA 7 / SCL 8, 400 kHz) through the BSP
handle, so a scan never conflicts with the GT911 touch; any other `sda=`/`scl=`
pin pair gets a temporary bus on a free port (clock
`P4_CONFIG_I2C_TOOL_CLK_HZ`). Addresses and registers accept hex (`0x68`).
`i2c scan` probes `P4_CONFIG_I2C_SCAN_FIRST_ADDR`..`_LAST_ADDR` using normal
device transactions (a short per-address timeout), so it is fast and does not
reprogram the shared controller. `peek` reads one byte, `poke` writes one byte.
Reserved pin pairs other than the board bus are refused.

### spi status | spi loopback <sclk> <mosi> <miso> | spi peek <sclk> <mosi> <miso> <cs> <reg> | spi poke <sclk> <mosi> <miso> <cs> <reg> <value> | spi release
SPI master transactions on the P4's third SPI host (SPI3). `spi status`
reports the toolkit configuration (host, mode, clock, timeout) and confirms
transactions are available. The bus is brought up lazily on first use with the
**pins you supply**, routed through the GPIO matrix (`SPICOMMON_BUSFLAG_GPIO_PINS`)
so it never claims the IOMUX SPI2 pins that overlap the board's I2C/I2S/SDIO
lines:

- `spi loopback <sclk> <mosi> <miso>` — shift a 16-byte pattern and compare the
  received bytes. Bridge MOSI→MISO (with a level shifter if needed) to see
  `spi loopback: OK`; otherwise it reports the first mismatched byte (expected
  on a floating MISO line).
- `spi peek <sclk> <mosi> <miso> <cs> <reg>` — read one register byte using the
  bit7=0 read convention (`reg -> 0xNN`).
- `spi poke <sclk> <mosi> <miso> <cs> <reg> <value>` — write one register byte
  (bit7=1 write convention).
- `spi release` — tear the bus down when you are done with an accessory.

Every pin is gated through the board GPIO table (`shell_pin_is_reserved()`), so
active I2C/I2S/SDIO/display/SD lines are refused. The ESP-Hosted C6 link and the
microSD card live on the SDMMC controller (not a SPI host) and are unaffected by
SPI use — verified on both boards with the C6 running (Wi-Fi/BLE stay up).
ERRORLEVEL: `0` ok, `1` transaction/validation failure, `2` usage.

### rgb status | rgb off | rgb <r> <g> <b> | rgb #RRGGBB | rgb <effect> [speed] | rgb auto <on|off> | rgb <1|2> <r> <g> <b>
Controls the status LED(s). On the JC1060P470 that is the WS2812 (NeoPixel) on
GPIO26; on the M5Stack Tab5 it is the **two RGB LEDs on the keyboard module**
(I2C), driven by `components/led` through `components/tab5kbd`. `components/led`
owns the driver, a small animation task, and the auto status layer.

- `rgb status` — report driver pin, mode (auto/manual), effect, colour, speed,
  and brightness; on a two-LED board it also lists the independent LED2 colour.
- `rgb off` — turn the (primary) LED off.
- `rgb <r> <g> <b>` — solid colour, each channel 0-255 (switches to manual).
- `rgb #RRGGBB` — solid colour from a hex value.
- `rgb <effect> [speed]` — `rainbow`, `breath`, `pulse`, `blink`, or `solid`;
  speed 1 (slow) .. 10 (fast).
- `rgb auto <on|off>` — enable/disable the status-driven colour layer. In auto
  mode the LED follows Wi-Fi state (amber while connecting, green when
  connected, green when idle with no network to join, amber pulse when a
  configured network drops, red pulse on watchdog timeout) and flashes blue
  when the HTTP server starts. A green flash confirms boot.
- `rgb 1 <r> <g> <b>` / `rgb 2 <r> <g> <b>` — set one LED independently
  (Tab5 keyboard LEDs only). LED1 (index 1) is the status engine; LED2
  (index 2) is the CPU gauge by default (perceptual green->yellow->red ramp: 0% green, ~10% yellow-green, ~20% yellow, ~50% orange, 100% red). On single-LED boards the CPU colour is blended into the status colour in proportion to load. `rgb status` also reports the last colour actually written and the current CPU sample.
  `rgb 2 ...` takes manual control until `rgb auto on` hands it back.
  `rgb 1|2 off` clears one.

**ERRORLEVEL:** 0 success, 1 failure (LED driver unavailable), 2 usage.
Works in batch files (`rgb 255 0 0 && echo led-red`, `if errorlevel 1 ...`) and
is redirectable/pipable. GPIO26 is reserved, so `pwm`/`freq`/`adc`/`i2c`/`spi`
refuse it.

CONFIG.SYS supports an `RGB=` directive: `RGB=<r>,<g>,<b> | #RRGGBB |
<effect>[,speed] | OFF | AUTO,<ON|OFF>` (commas separate arguments), applied at
boot through the `rgb` command.

### date [MM-DD-YYYY]
Show the full clock panel or set the system date. With no argument, prints the
local time, UTC time, Unix timestamp, timezone, uptime, and NTP sync status.
`date 08-11-2026` (also accepts `/` separators) sets the date; the C library
clock is updated and a later SNTP sync overrides it. Implemented in
`components/clock/clock_commands.c`.

### time [HH:MM[:SS]]
Show the full clock panel or set the system time. With no argument, prints the
same panel as `date`. `time 14:30:00` (or `14:30`) sets the time. Implemented
in `components/clock/clock_commands.c`.

### timezone [TZ]
Show the current POSIX timezone string, or set a new one. `timezone` prints the
active TZ and the local time; `timezone UTC` restores UTC, and `timezone
CET-1CEST,M3.5.0,M10.5.0/3` selects Central European Time with DST rules. The
local date/time re-renders immediately. Implemented in
`components/clock/clock_commands.c`.

### locale [US|UK|DE|FR|list]
Show or set the active locale for date/time/number formatting. `locale` prints
the current locale with sample date, time, and number formatting; `locale US`,
`locale UK`, `locale DE`, or `locale FR` sets the locale; `locale list` shows
available locales. The `%DATE%` and `%TIME%` virtual variables respect the active
locale (date order, separator, 12/24h clock, decimal/thousands separators).
Four locales: US (MM-DD-YYYY, 12h AM/PM, period decimal), UK (DD-MM-YYYY, 24h,
period decimal), DE (DD.MM.YYYY, 24h, comma decimal), FR (DD/MM/YYYY, 24h,
comma decimal, space thousands). Implemented in `components/shell/locale.c`.

The locale is RAM-only unless persisted: `config LOCALE=US|UK|DE|FR` writes a
`LOCALE=` line to CONFIG.SYS and boot re-applies it through the same parser
(`locale_parse`, which also accepts the numeric MS-DOS country code `0..3`).
`locale <name>` changes the running value only.

### sntp / ntpsync [sync]
Show the NTP synchronization state or force a fresh exchange. `sntp` prints the
configured server, whether the clock is synced, and the local time. `sntp sync`
(alias `ntpsync sync`) restarts the SNTP client against
`P4_CONFIG_NTP_SERVER` (default `pool.ntp.org`); once Wi-Fi is connected the
clock jumps to the network time. Implemented in
`components/clock/clock_commands.c`.

### rtc [anchor]
RTC backup status: how wall time survives reboots without SNTP. The ESP32-P4
keeps its microsecond RTC counter across resets (and across power loss with a
VBAT coin cell); every anchor stores `{unix, rtc_us}` in NVS, replayed at
boot as `unix + (rtc_now - rtc_anchor)/1e6`. Anchors land on SNTP sync,
manual `date`/`time` set, `reboot`, and every `P4_CONFIG_RTC_ANCHOR_PERIOD_S`
(1 h). `rtc` prints the source (`none|anchor|stale|manual|sntp|ext|preset`),
validity (a counter reset without VBAT applies last-known time as *stale*,
honestly `--:--`), the live counter, anchor age, ext-chip presence, and SNTP
state; `rtc anchor` forces a write now. An optional external DS3231-class
I2C chip (`P4_CONFIG_RTC_EXT_*`, default off) is read first at boot and
rewritten on sync/set. Implemented in `components/clock/clock_rtc.c`.

### timer | stopwatch start|stop|lap|status [name] [/b] [/v:NAME]
Named stopwatch runs over `esp_timer_get_time()` (HP palmtop stopwatch parity),
owned by `components/clock/clock_timer.c` and surfaced by
`clock_commands.c`. Names default to `default`; up to
`P4_CONFIG_TIMER_SLOTS` (8) runs are held, and starting an existing run
restarts it from zero.

- `timer start [name]` — start (or restart) a run.
- `timer stop [name] [/v:NAME]` — freeze the run; `NAME` receives the elapsed
  milliseconds.
- `timer lap [name] [/v:NAME]` — record a split; `NAME` receives the running
  total.
- `timer status [name] [/b]` — print one run, or every run when no name is
  given. `/b` emits `name state ms laps` rows for `for /f`.

ERRORLEVEL: 0 ok, 1 no such slot / run / no timers, 2 usage. Headless-safe.

```
timer start build
delay 2500
timer stop build /v:MS      -> MS=2500
timer status /b
```

### gpio list
Show exposed board GPIO table with pin numbers, current levels, write policy, and role descriptions.

### gpio status
Show current levels and role text for all exposed board pins.

### gpio read <pin>
Read current logic level from any GPIO number.

### gpio set <pin> <0|1>
Drive a GPIO output. Only allowed for pins marked safe for writes in the shell pin table.

### screenshot [filename.bmp] (aliases: scr, capture)
Capture the current LVGL screen as a BMP image. Without a filename, streams the
BMP over the UART/USB-Serial-JTAG console with magic markers for host-side
extraction. With a filename, saves to the SD card with free-space precheck and
partial-destination cleanup on failure.

BMP format: 24-bit RGB888, bottom-up, no compression, 96 DPI. Pixel-perfect
capture of the entire screen (1024x600 = 1,228,800 bytes of pixels + 54-byte header).

**Feedback (v1.4.3):** a successful capture prints **nothing** on the
transcript. The header notification is the acknowledgement (`screenshot
saved: SHOT.BMP`, `screenshot streamed`, `screenshot: streaming to serial`).
Errors (no SD, write failure, PSRAM exhaustion, invalid path) still print to
the transcript and set ERRORLEVEL. Scripts that used to grep for
`screenshot: saved` should test the file (or the BMPX frame) instead; the
hardware suite does exactly that.

**Usage:**
```
screenshot                  Stream BMP to serial with magic markers
screenshot shot.bmp         Save BMP to SD card (current directory)
scr shot.bmp                Alias form
capture shot.bmp            Alias form
```

**Serial streaming:** Without a filename the BMP is framed for host-side
extraction exactly like `send`: a 4-byte `BMPX` magic (`P4_CONFIG_SCREENSHOT_BMP_MAGIC`),
a 4-byte little-endian payload size, then the raw BMP bytes. The host reads the
magic, then the size, then exactly that many bytes. The console reader is
suspended for the duration and the bytes are written straight to the
USB-Serial/JTAG driver (no CRLF translation), so the frame is byte-exact.

**Screenshot while a modal is open:** the bare `screenshot` command is handled
by the console-reader task itself (via `shell_command_ops_t.modal_console_command`)
when a modal surface is active, because the modal blocks the command worker.
This lets the host capture `dialog`/`list`/`ask`/`browse`/`view`/`image show`/
`hexview` and the `edit` editor while they are on screen. Only the streaming
(no-argument) form is intercepted; `screenshot <file.bmp>` still runs on the
worker, so while a modal is open it is queued and executes when the modal closes.

**SD card save:** Uses the same storage path as `copy`, `write`, etc. Free-space
is prechecked, the session is guarded, and a partial destination is removed on
write failure.

**ERRORLEVEL:** 0 on success, 1 on failure (snapshot error, PSRAM exhaustion, SD
write error, invalid path), 2 on usage error (too many arguments).

### emoji [status | list | check | path <cp> | reload]

Report the emoji renderer or rescan the pack. The built-in **retro DOS
fallback** is always active: every emoji codepoint maps deterministically to
a CP437 glyph (smileys, hearts, marks, media, weather, food, transport,
files, status symbols), and the TUI page, the browser and the HTML modal draw
that glyph directly. LVGL chrome (labels, menus, app titles) can only draw a
glyph the TUI font's cmap covers, so without a colour pack a symbol with no
mapped glyph falls back to a box; reference apps keep titles/menus ASCII and
put their glyph in a `draw box` header. An optional third-party pack is read
from `EMOJI/EMOJI.INI` on SD (then USB) and renders as **colour** glyphs: a
real RGB565 image in LVGL labels and a representative colour per cell in the
TUI.
A project-authored MIT sample pack ships in `apps/emoji/` (deploy with
`python apps/push_apps.py <COM>`):

```ini
; sd:/EMOJI/EMOJI.INI
1F600=GRIN.BMP      ; file relative to EMOJI/, BMP or PNG
1F600.cells=2       ; width in cells, 1-2, default 2
1F60D=HEART.PNG
```

Pack glyphs render as cell-ramp images in the TUI/HTML page (one shared image
sampler), and LVGL labels use the retro fallback through the font chain.
Single codepoints only in 1.4.3: ZWJ sequences (families/professions), flags
and skin-tone modifiers fall back to their components. Up to 128 entries, a
four-glyph PSRAM decode cache; a malformed pack is ignored, never fatal.

```
emoji            ->  map active; pack count or "none"
emoji reload     ->  rescan SD then USB
```

```
emoji                (summary: map active, pack source/count, sample)
emoji list           (every entry: codepoint, file, cells)
emoji check          (resolve/open every file, flag missing/oversized)
emoji path 1F600     (resolved path for one codepoint)
emoji reload         (rescan SD then USB)
```

ERRORLEVEL: 0 for status/list/path hits, 1 for `check` problems or a missing
codepoint, 2 usage.

### html [/no] <file|url>

Render a page for batch and native flows through the **same browser page
engine** as `browser`: DOM parsing, the CSS cascade (including the alpha
forms), JavaScript, images, `<canvas>`, links and HTTP(S). There is no second
HTML parser or renderer; `html` is the script-facing entry point that skips
the browser command's history/bookmark verbs. It is a **blocking modal** by
default: the page stays up until Esc/q (or an empty/`q`/`close` serial line),
then the previous transcript is restored. `/no` keeps the non-blocking
surface `browser` has always had, for scripts that continue immediately.
Up/down (or `up`/`down` on the console) scroll the page.

```
html sd:/WEB/INDEX.HTML          blocks until closed
html /no sd:/WEB/INDEX.HTML      renders and returns (BROWSER.BAT uses this)
html https://example.com/
```

ERRORLEVEL: 0 rendered, 1 fetch/parse/render error, 2 usage.

### webapp open [/no] <file|url> | dump [from] [to] [/a] | css | js <code> | event <id> <type> | tick

A thin **batch-facing facade** over the same page engine: every subcommand
forwards to an existing verb and returns its ERRORLEVEL. No second renderer, JS
runtime, colour model or surface is introduced.

| Form | Delegates to | Effect |
|------|--------------|--------|
| `webapp open [/no] <file\|url>` | `html [/no] ...` | Present a page (blocking modal unless `/no`). |
| `webapp dump [from] [to] [/a]` | `tui dump ...` | Read the rendered grid back; `/a` appends the `NNN@start-end:fg` colour runs the suites assert. |
| `webapp css` | `browser css` | Show parsed rules and computed styles. |
| `webapp js <code>` | `js eval <code>` | Evaluate code in the existing page engine. |
| `webapp event <id> <click\|load\|input\|change\|submit>` (v1.6) | the page engine's one DOM event dispatcher | Dispatch a scripted event to the element with that id, running its `onclick`/`addEventListener` handler. |
| `webapp tick` (v1.6) | the page engine's JS timer queue | Run all due `setTimeout`/`setInterval` callbacks and repaint the page; use it to advance timers in a headless batch app. |
| `webapp images` | browser image-outcome report | Print the last rendered page's image outcomes (decoded/scaled blits and missing files with visible alt text) as batch-friendly lines. |

```
webapp open /no %APPDRIVE%/WEB/INDEX.HTML
webapp dump 1 8 /a
webapp css
webapp js "document.title"
webapp event btn click
webapp tick
```

The shipped HTML5 fixture `tools/host/fixtures/webapp/features.html` exercises
semantic elements, forms/inputs, a grid, table `colspan`, CSS gradients/opacity,
canvas gradients/shadows and JS timers/events. Its exact text/colour-run
baseline is in `baseline/features.txt`; the host gate is a pre-gate only.

The reference app `apps/showcase/SHOWCASE.BAT` uses this facade (its webapp leg)
and emits `[M-WEBAPP]` / `[M-WEBAPP-DONE]` / `[M-WEBAPP-FAIL]` markers; the
host-only `tools/host_webapp_gate.py` checks the shared render path against
fixtures in `tools/host/fixtures/webapp/` (pre-gate only, never hardware
sign-off — see `harness.md` §2.2). The four showcase plus seven common-webpage and wiki proofs
(`portal`/`dashboard`/`article`/`form`) exercise the same render path and are
screen-shotted as labelled DOS-presentation host proofs (`screenshots/web/`,
`docs/assets/web/`), checked by `tools/visual_proof_gate.py --check`. The saved
`wiki_esp32.html` fixture renders the ESP32 article's first 25 lines through the
same engine (`docs/assets/web/wiki_esp32.png`): a first-screen host proof, not
live HTTPS or the full 2000-row device page; `tools/host_browser_gate.py`
executes that renderer over all twelve fixtures. See [`batch.md`](batch.md) §5c.

### receive <path> <size> [/crc]
Push a binary from the host into an SD file over the USB-Serial/JTAG console.
The transfer is ACK-paced so the device's small USB RX ring never drops bytes:
the device prints `=== RX READY ===`, reads the payload in chunks, writes it to
the SD card, and echoes `RX <cumulative>` after each chunk; the host sends the
remaining delta based on those counts. `=== RX DONE ===` closes a successful
transfer. The console reader is suspended for the duration so the binary is
never mistaken for command lines.

**Usage:**
```
receive /sdcard/ota.bin 1203888          Push 1,203,888 bytes into ota.bin
receive /sdcard/file.bin 4096 /crc       Same, plus a CRC-32 trailer check
```

**`/crc`:** with this flag the host appends a 4-byte little-endian CRC-32
(IEEE 802.3, matching zlib's `crc32`) after the last data byte. The device
computes the CRC over what it received and compares; a mismatch removes the
partial file, prints a clear error, and sets ERRORLEVEL 1. Use it to guarantee a
byte-exact transfer.

The final size is bounded by `P4_CONFIG_SERIAL_RX_MAX_BYTES` (8 MiB). A host
that stops sending for `P4_CONFIG_SERIAL_XFER_IDLE_TIMEOUT_MS` (4 s) aborts the
transfer and removes the partial file.

**ERRORLEVEL:** 0 success, 1 transfer/IO error or CRC mismatch, 2 usage.

### send <path> [offset] [count]  (and: send /diag)
Stream an SD file (or a byte range of it) back to the host over the
USB-Serial/JTAG console, framed for host-side extraction:
`SDFX` magic + 4-byte little-endian payload size + raw bytes + a 4-byte
little-endian CRC-32 trailer (IEEE 802.3, matching zlib's `crc32` over the
payload) + `=== TX DONE ===`. The host reads the magic, then the size, then
that many bytes, then the CRC, and verifies the CRC to confirm the frame was
not corrupted or interleaved (empty payload => CRC `0x00000000`). `pim get`
reuses the same framing with the `PIMX` magic (see `pim` below); `pim put`
reuses the `receive` upload protocol above.

**Usage:**
```
send /sdcard/log.txt                   Stream the whole file
send /sdcard/fw.bin 0 65536            Stream the first 64 KiB
send /sdcard/data.bin 1024 4096        Stream bytes 1024..5119
send /diag                             Stream a diagnostic report
```

`<offset>` and `<count>` are clamped to the file size and to
`P4_CONFIG_SERIAL_SEND_MAX_BYTES` (16 MiB). `send /diag` streams a compact text
report (version, board, IDF, chip, heap free/internal/PSRAM, uptime, task count,
cwd, Wi-Fi state) so a host script can poll device health. The console reader is
suspended during the stream and the bytes go straight to the USB-Serial/JTAG
driver (no CRLF translation). Each raw write is time-bounded by
`P4_CONFIG_SERIAL_SEND_TIMEOUT_MS` (10 s), so a host that stops reading can
never hang the command worker — the send aborts with ERRORLEVEL 1.

**ERRORLEVEL:** 0 success, 1 IO error (SD absent, path invalid, open/size/read
failure), 2 usage.

**Host round-trip example (push a file with CRC, pull it back, verify):**
```batch
rem on the device
receive /sdcard/ota.bin 1203888 /crc
send /sdcard/ota.bin
```
The host sends the 1,203,888 bytes plus the 4-byte CRC trailer, then reads the
`SDFX` frame and compares it to the local copy; a match at both steps proves
the link and the SD card are byte-exact.

**Batch file example:**
```batch
receive /sdcard/fw.bin 4096 /crc
if errorlevel 1 echo FIRMWARE TRANSFER FAILED
if not errorlevel 1 echo FIRMWARE TRANSFER OK
```

**Batch file example:**
```batch
screenshot shot.bmp
if errorlevel 1 echo Screenshot failed
```

## DOS-Style File Commands

All file commands operate on SD card through guarded mount/unmount. Working directory and environment are RAM-only (not persisted across boots).

| Command | Description |
|---------|-------------|
| cd / chdir | Show current working directory |
| cd <path> | Change working directory (sd:/, /sdcard/, relative, ., ..) |
| dir [path] [options] | List directory entries (see the option table below) |
| copy <src> <dst> | Copy file on SD, with free-space and self-copy guards |
| move <src> <dst> | Move or rename file/directory |
| del / erase [opts] <path> | Delete or move to the recycle bin (see below) |
| ren / rename <src> <dst> | Rename file or directory |
| md / mkdir <path> | Create directory |
| rd / rmdir [opts] <path> | Remove directory; `/s` moves to the recycle bin |
| undelete <name\|index> | Restore a recycle-bin entry (alias: `restore`) |
| trash [subcommand] | Manage the recycle bin (alias: `recycle`) |
| type <path> | Print text-safe file preview (no raw binary); with no path reads the active `< file` / pipe input |
| write <path> <text> | Create or overwrite text file |
| append <path> <text> | Append text to file |
| touch <path> | Create empty file or refresh timestamp |

### Recycle bin (`del`, `rd`, `undelete`, `trash`)

`del`/`erase` and `rd /s` no longer delete outright. They move files and whole
directory trees into a hidden `.trash` folder (created with the hidden FAT
attribute and suppressed by default in `dir`, like DOS does), and record the
original path in a `.meta` side-car so entries can be restored exactly where
they came from.

- `del <path>` — move the file to the recycle bin.
- `del <pattern> [/s]` — move every matching file, optionally recursing.
- `rd /s <path>` — move the whole directory tree to the recycle bin.
- `/p` / `/f` / `/permanent` — bypass the bin and delete permanently.
- `undelete <name|index>` (or `restore`) — restore one entry to its original
  location; missing parent directories are recreated and an occupied
  destination is refused rather than overwritten.
- `trash list` / `trash info` — list entries or report count/size/oldest age.
- `trash restore <name|index>` — same as `undelete`.
- `trash purge <name|index>` — permanently delete one entry (requires `YES`).
- `trash empty` — permanently delete every entry (requires `YES`).

`del /s` and `rd /s` require the exact confirmation word typed at the prompt
before anything happens, and `del *.* /s` never recurses into `.trash` itself.
Limits (bytes / age / entry count) are enforced on every operation, purging
the oldest entries first. All of `del`, `rd`, `format`, `disk`, `undelete`,
and `trash` set an ERRORLEVEL: 0 success, 1 failure/cancelled, 2 usage.

### dir options

Options may appear before or after the path, and the `:` separator is optional.

| Option | Meaning |
|--------|---------|
| /W | Wide multi-column listing; directories shown as `[name]` |
| /P | Pause after each screenful; Enter or Space continues, `Q` quits |
| /S | Recurse into subdirectories, with a grand total at the end |
| /B | Bare listing, names only. Under `/S` prints full paths so it can be piped |
| /L | Lowercase names |
| /A:attrs | Filter by attribute (see below); bare `/A` shows everything |
| /O:order | Sort order (see below) |

**Attribute filters** for `/A`. Combine letters freely; prefix any letter with `-`
to exclude instead of require. With no `/A` at all, hidden and system entries
are suppressed (DOS behaviour) — this keeps the `.trash` recycle bin out of
ordinary listings; a bare `/A` shows every entry including hidden ones.

| Letter | Matches |
|--------|---------|
| D | Directories |
| H | Hidden |
| S | System |
| R | Read-only |
| A | Archive |

**Sort orders** for `/O`. Prefix with `-` to reverse. Name is always the
tie-breaker, so listings are deterministic.

| Letter | Sorts by |
|--------|----------|
| N | Name |
| S | Size |
| E | Extension |
| D | Date and time |
| G | Directories first, then the other key |

Examples:

```
dir                        Detailed listing with timestamps and free space
dir /w                     Four-column wide listing
dir /s /b                  Every file in the tree, full paths, pipeable
dir *.log /o:-d            Log files, newest first
dir /a:d /o:n              Directories only, sorted by name
dir /a:-h /p               Skip hidden entries, pause each screenful
dir logs\ /s /o:gs         Recurse, directories first then by size
```

Each directory prints its own file and directory counts. A `/S` run adds a
grand total, and every non-bare listing ends with the free space on the volume.
Listings are bounded to 128 entries per directory and recursion to 8 levels.

## Environment and Batch Commands

| Command | Description |
|---------|-------------|
| set | List all RAM-only environment variables |
| set NAME=VALUE | Create or update environment variable |
| local NAME=value | Guarded front door over `set`: assigns into the existing frame-local slot class; valid only inside a `call :label` / `gosub` scope (ERRORLEVEL 2 outside one), no new variable table |
| set /a NAME=<expr> | Evaluate integer arithmetic and store the result |
| set /p NAME=<prompt> | Prompt the user and store the typed line |
| set /p NAME=<prompt> /T:secs | Prompt with a timeout; on timeout the variable is unchanged and errorlevel is 1 |
| set /p NAME=<prompt> /P | Password mode: the typed line is stored without being echoed |
| set /p NAME=< file | Read one line from the `< file` redirection / pipe source into NAME (cmd.exe behavior) |
| calc [NAME=] <expr> | Evaluate a floating-point expression with the BASIC math/string functions and print it (or store it in NAME) |
| calc /deg \| /rad \| /angle | Set or query the `calc` trig angle mode |
| calc /hex <expr> | Print an integral result as `&H` hex |
| calc /fin \| /date | Print the financial / date function cheatsheets |
| path | Show current batch PATH |
| path <dir1>;<dir2>;... | Replace PATH for .bat lookup |
| echo <text> | Print text after variable expansion |
| echo. / echo/ / echo( / echo: [text] | DOS glued forms: blank line when bare, otherwise the glued text prints literally (`echo.on` prints `on`, it does not toggle echo) |
| echo on / echo off | Enable/disable batch command echoing |
| call <file.bat> [args] | Execute batch file; `%0` is the script name, `%1..%9`/`%*` are the forwarded arguments, and the caller's errorlevel becomes the script's final errorlevel |
| call <file.bat>::<routine> [args] | Call one routine from a shared library of batch routines: execution starts at `:routine` in the external file, isolated from the caller's variables, and returns on `exit /b` / `goto :eof` / EOF |
| call :label [args] | Run a `:label` block in the current file as a subroutine; returns on `return` / `exit /b` / `goto :eof` / EOF |
| gosub :label [args] | BASIC-named sibling of `call :label` |
| gosub <file.bat>::<routine> [args] | BASIC-named sibling of `call <file.bat>::<routine>` |
| return [code] \| return <expr> | Return from a `call`/`gosub` scope (or, at the top level of a file, end the frame like `goto :eof`); an optional numeric code sets errorlevel. Inside a `func NAME` routine, `return <expr>` evaluates the `set /a` expression and publishes the result as `%RESULT%` in the frame-local class (an undefined bare name is returned as text). |
| func NAME [args] | Named local routine: a thin front door over `call :label` that binds `%1..%9` and jumps to `:NAME`; pair with `return <expr>` to publish `%RESULT%` (no second dispatcher or frame stack) |
| on <expr> goto <label>[,<label>...] | BASIC computed jump: the integer `expr` (via the `set /a` evaluator) selects the 1-based target; out of range falls through |
| on <expr> gosub <label>[,<label>...] | As above, but `gosub`-calls the selected target (`on … call` is an alias) |
| switch <value> <m>:<label> [...] [/d:<label>] | String-match dispatch: first case-insensitive match jumps, else the `/d:` default, else fallthrough with ERRORLEVEL 1 |
| if [not] errorlevel N cmd | Run cmd when errorlevel is at least N |
| if [not] exist <file> cmd | Run cmd when the file or directory exists |
| if [/i] [not] "a"=="b" cmd | Run cmd when the strings match; `/i` makes the comparison case-insensitive |
| if [not] a EQU\|NEQ\|LSS\|LEQ\|GTR\|GEQ b cmd | Run cmd on a numeric comparison of `a` and `b` (parsed as decimal; non-numeric reads as 0) |
| goto <label> | Jump to a `:label` in the running batch file |
| goto :eof | Jump to the end of the current batch file, unwinding its open setlocal scopes |
| for %%v in (set) do cmd | Loop over literal tokens or a wildcard pattern |
| for /f "opts" %%v in (file-set) do cmd | Loop over the lines of a file (or the active `< file`/pipe input); options: `eol=c` (default `;`, empty disables), `skip=n` (empty skips nothing), `delims=xyz`, `tokens=a,b,m-n,*`; a single-quoted set `in ('command')` iterates command output |
| for /L %%v in (start,step,end) do cmd | Count inclusively (negative step counts down; cap `P4_CONFIG_FORL_ITER_MAX`) |
| for /A %%k in (PREFIX) do cmd | Iterate one `PREFIX[...]` array: `%%k` binds the index, the next letter the live value |
| for /K %%k in (MAP) do cmd | Iterate a `map` created with `map /set`: `%%k` binds the key, the next letter (`%%l`) the live value. Shares the one hash-slot collector with `map /keys` and `map /values` |
| dim NAME SIZE [DEFAULT] | Declare a bounds-checked 1D/2D array; element N is `%NAME[N]%` and a read past the end is a trapped error. Switches: `/len` `/info` `/push` `/pop` `/shift` `/unshift` `/ins` `/rem` `/slice` `/copy` `/fill` `/reverse` `/sort` `/find` `/sum` `/avg` `/min` `/max` `/cmp`, plus `/ref` `/get` `/set` for C-like pointer access |
| str /len VAR \| /sub VAR START LEN DEST \| /find VAR NEEDLE [IDX_VAR] \| /upper VAR DEST \| /lower VAR DEST \| /trim VAR DEST \| /rep VAR OLD NEW DEST \| /split VAR DELIM DEST \| /join VAR DELIM DEST \| /fmt DEST "format" args... \| /rev VAR DEST \| /count VAR NEEDLE [DEST] \| /pad VAR WIDTH DEST [CHAR] | String-operation suite: length, substring, search, case conversion, trim, replace, split/join and formatted output; the v1.6 additions reverse a value (`/rev`), count non-overlapping occurrences (`/count`) and right-pad to a width (`/pad`, default fill char is a space). Results go to a DEST variable |
| map /set MAPNAME KEY VALUE \| /get MAPNAME KEY DEST \| /has MAPNAME KEY \| /del MAPNAME KEY \| /keys MAPNAME DEST \| /values MAPNAME DEST \| /incr MAPNAME KEY [STEP] \| /size MAPNAME \| /clear MAPNAME | Hash map layered on the flat slot table: keyed set/get/has/del, list keys and (v1.6) values into DEST through the ONE collector, in-place numeric increment (`/incr`, missing key starts at 0, default step 1), count entries, or clear the map |
| trap :label \| trap /on errorlevel\|exit\|int :label \| trap /raise CODE "message" \| trap /clear | Per-frame **one-shot** error handler: install a `:label` handler, subscribe it to explicit events (`/on`, v1.6 — no longer reserved), raise one manually (sets ERRORLEVEL and publishes `TRAP_CODE`/`TRAP_MSG`), or clear it. A line leaving ERRORLEVEL ≥ 2 fires an errorlevel handler and jumps through the existing pending-goto slot; `exit` fires on nonzero `exit /b`, `int` on a foreground break. All events publish `TRAP_CODE`/`TRAP_MSG`. |
| for /D %%v in (set) do cmd | Loop over directory names (wildcards match dirs; literals pass through) |
| for /R [path] %%v in (set) do cmd | Recursively loop over files matching the set under `path` (cwd default; depth cap `P4_CONFIG_DIR_RECURSE_DEPTH_MAX`) |
| while <expr> do cmd | Re-run while a `set /a` expression is nonzero (`EQU NEQ LSS LEQ GTR GEQ` keywords; bare names or `%%n%%` stay live; cap `P4_CONFIG_WHILE_ITER_MAX`) |
| shift | Shift batch arguments left by one position (`shift /n` slides only `%n` onward) |
| pause | Wait for a keypress |
| choice [/C:keys] [/N] [/T:c,secs] [/S] [text] | Wait for one of the listed keys |
| setlocal [enabledelayedexpansion\|disabledelayedexpansion] | Push a copy of the environment; later changes are local (`!VAR!` delayed expansion when enabled; `enableextensions`/`disableextensions` accepted and ignored) |
| endlocal | Pop the most recent setlocal scope (restores variables and the delayed flag) |
| exit [code] | Leave every nested batch file, setting errorlevel |
| exit /b [code] | Leave only the current batch file |
| proc | List every active batch process (script, depth, args, echo state) |
| proc /args \| /name \| /depth \| /errorlevel \| /echo \| /stdin | Report the current batch process's arguments, name (%0), depth, exit code, echo state, or active pipe/`<` input source |
| breadcrumb [/b] | Print the current location trail (`cwd > batch stack > bg slot > modal`); `/b` is one bare machine-readable line |
| ini list <file> | List every `KEY=VALUE` line in an INI file on the SD card |
| ini get <file> <key> | Print the value of `<key>` in an INI file |
| ini set <file> <key> <value> | Create or update `<key>` in an INI file |
| ini del <file> <key> | Remove `<key>` from an INI file (alias `delete`) |
| ini load <file> | Import every `KEY=VALUE` into the environment |
| ini save <file> | Export the whole environment to an INI file |
| appconfig <app> [path\|list\|get\|set\|del] [key] [value] | Per-app settings file `sd:/APPS/<APP>.INI` without hand-rolling parsing |
| ansi <sgr-codes> [text...] | Emit text styled with ANSI SGR codes (reverse video, bold, color) into the transcript |
| menu <item> [item...] | Render a numbered menu and read a numeric choice; ERRORLEVEL = chosen index (0 = cancel) |
| appmode on [/full] [/clear] | Enter app mode: save the screen, optionally full-screen + clear; restored automatically on exit /b |
| appmode off | Restore the saved screen and leave full-screen |
| appmode status | Show whether app mode is active |
| temp | Print the SD temp directory (`sd:/tmp`) |
| temp new [ext] | Create a unique SD-backed temporary file and print its path |
| temp clean | Delete every SD temporary file |
| db create <name> [/cr:XXXX] [/tp:XXXX] [/vr:N] | Create an SD-backed database (Palm-OS style) |
| db list \| db info <name> | List databases / show one database's header |
| db drop <name> | Delete an entire database |
| db open <name> / db close / db current | Set / clear / show the current database |
| db categories <name> list\|set <n> <label>\|clear <n> | Manage the 16 category labels |
| db add [<name>] [/cat:N] [/key:K] [/secret] [text...] | Add a record (or a file's contents); prints the id |
| db get [<name>] <id> [/b] [/reveal] | Read a record; secret payload redacted unless `/reveal` |
| db set [<name>] <id> [/cat:N] [/key:K] [text...] | Update a record (id unchanged) |
| db del [<name>] <id> [/p] | Soft-delete a record (`/p` = permanent) |
| db purge <name> | Physically remove soft-deleted records |
| db count [<name>] [/cat:N] | Count live records |
| db find [<name>] [/cat:N] [/key:K] [/text:P] [/b] | Linear scan; `/b` = bare `id\|cat\|key` |
| db export [<name>] [file] / db import [<name>] [file] | Dump / restore records as text |
| alarm add <YYYY-MM-DD> <HH:MM> [title] [/msg:..] [/daily\|/weekly:mask\|/monthly\|/yearly] [/day:D] [/month:M] [/byw:N\|last] [/beep] [/led] [/run:file.bat] [/silent] | Add an SD-persisted alarm |
| alarm snooze <id> [minutes] | Push the next due time (default 10, max 1440) |
| alarm list [/b] | List events (bare `id\|datetime\|title\|flags\|recur\|action` with `/b`) |
| alarm status | Store summary: count, enabled, next due, checker running |
| alarm enable <id> \| alarm disable <id> | Arm / disarm one event |
| alarm del <id\|all> | Soft-delete one event; `all` wipes the store |
| alarm purge | Physically remove soft-deleted events |
| cal today \| cal next \| cal YYYY-MM | Thin calendar view / next event / month count |
| alias | List every alias |
| alias name | Show one alias |
| alias name=value | Define (or update) an alias; `name=` clears it |
| alias /clear | Clear every alias |
| alias /save [file] | Write the alias table to the SD profile (default `ALIASES.BAT`) |
| alias /load [file] | Reload the alias profile from SD |
| unalias name | Remove one alias |

### alias / unalias — DOSKEY-style macros

Typing an alias at the prompt expands its leading word to the stored value
before the line is parsed, exactly like DOSKEY macros:

```
alias ll=dir /s
ll            ->  dir /s
ll *.txt      ->  dir /s *.txt
alias ls="dir /b"
ls            ->  dir /b
```

- Alias names are case-insensitive (stored uppercase), alphanumeric plus
  `_`, up to `P4_CONFIG_ALIAS_NAME_BYTES`; values up to
  `P4_CONFIG_ALIAS_VALUE_BYTES`; at most `P4_CONFIG_ALIAS_MAX` aliases.
- Expansion happens only at the interactive prompt — **never inside a batch
  file** — so an alias cannot shadow a batch verb (`set`, `call`, `echo`, ...).
- `alias /save` persists the table as `alias name="value"` lines to
  `sd:/ALIASES.BAT` (a batch file). boot.c auto-runs that profile after
  CONFIG.SYS, so saved aliases are restored every boot without editing
  AUTOEXEC.BAT. `alias /load` reloads manually. Values containing a double
  quote are skipped on save so the profile always round-trips.

### bind — USB key bindings (F-keys + Ctrl chords)

Binds a USB HID function key (F1..F12) or a Ctrl+letter chord (`^A`..`^Z`)
to a command line. Pressing the key submits its line onto the command
worker, exactly like typing it. Owned by `components/batch/batch.c` (the
same module as aliases) with the key hook in the shell.

```
bind F5 sysinfo
bind F6 launch tcmd
bind ^G macro play build.bat
bind                 list every bind
bind unbind F6       clear one
bind /clear          clear all
bind /save           persist to sd:/BIND.BAT
bind /load           reload the profile
```

- At most `P4_CONFIG_BIND_MAX` (12) keys shared between F-keys and chords;
  command lines up to `P4_CONFIG_BIND_VALUE_BYTES`. `^C` is reserved for
  the foreground break and can never be bound.
- F-keys fire only while the prompt is idle; chords additionally fire while
  a non-editor modal (dialog/list) owns the screen, so a macro hotkey works
  from anywhere except the editor (which keeps its Ctrl vocabulary) and
  key waits (`term`/`pause`/`choice` keep every key — a remote session
  always receives `^C` and friends). Never inside a batch file.
- `bind /save` writes `bind Fx <line>` / `bind ^X <line>` lines to
  `sd:/BIND.BAT`; boot.c auto-runs it after the alias profile, so saved
  binds restore every boot. Lines containing a double quote are skipped on
  save.

### macro — command macro recorder

Captures submitted command lines for replay as a batch file (the 95LX macro
story, DOSKEY-style recording with batch-file persistence):

```
macro record demo.bat
dir /b
calc 2^10
macro stop             ->  2 line(s) -> sd:/demo.bat
macro play demo.bat
macro status
```

- `macro record [file]` (default `MACRO.BAT`) captures every submitted line
  from both typed surfaces and touch-tap actions; `macro ...` control
  lines are never recorded. The buffer holds `P4_CONFIG_MACRO_BYTES`
  (4 KB); filling it auto-stops with an overflow mark.
- `macro stop` writes the capture atomically; `macro play <file>` runs it
  via `call`; `macro status` shows the state. Combine with chords:
  `bind ^G macro play build.bat` replays on one keypress, from the prompt
  or any non-editor modal.

### set /a — integer arithmetic

Evaluates a 32-bit signed integer expression. With an assignment the result is
stored; without one it is printed. Comparison and logical operators yield `1`
when true and `0` when false, so a boolean can be stored and tested later.
Intermediate overflow wraps (32-bit): scale heap-byte-sized values down
before multiplying — e.g. `set /a unit=%total% / 100` then
`set /a pct=%free% / %unit%` instead of `%free% * 100 / %total%`.

| Precedence | Operators |
|------------|-----------|
| Lowest | `\|\|` logical or |
| | `&&` logical and |
| | `==` `!=` `<` `>` `<=` `>=` comparison (1/0) |
| | `\|` bitwise or |
| | `^` bitwise xor |
| | `&` bitwise and |
| | `<<` `>>` shifts |
| | `+` `-` add, subtract |
| | `*` `/` `%` multiply, divide, remainder |
| | `-` `~` `!` unary minus, bitwise not, logical not |
| Highest | `( )` grouping |

Compound assignments are supported: `+=`, `-=`, `*=`, `/=`, `%=`, `&=`, `|=`,
`^=`, `<<=`, `>>=`.

Numbers may be decimal, `0x` hexadecimal, or leading-zero octal. A bare name
reads an environment variable, and **an undefined variable evaluates to 0**, so
a counter works on first use without initialising it.

```
set /a total=2+3*4          total=14
set /a total=(2+3)*4        total=20
set /a count+=1             Increment, works even when count is undefined
set /a mask=0xF0 << 4       mask=3840
set /a 100/7                Prints 14 without storing anything
set /a x=5==5               x=1   (comparison result)
set /a x=5!=5               x=0
set /a ok=(5>3)&&(2<4)      ok=1  (logical and)
set /a (1||0)               Prints 1
set /a x=17%%5              x=2   (%% is a literal % in a batch file)
```

**Quoting operators that the shell also uses.** `&&`, `||`, `&`, `|`, `<`,
`>` and `<<` / `>>` are command-chain, pipe, or redirection operators at the
shell level, so an expression containing them must be quoted (or the character
escaped) or the line is split before `set /a` runs:

```
set /a "x=5<6"              x=1
set /a "x=(%total%==14)&&(%total%>10)"
set /a "x=6&3"              x=2   (bitwise and)
set /a "x=5^3"              x=6   (^ is the escape character; ^^ inside
                                   quotes is a literal ^)
```

`==` and `!=` contain no shell operator, so they work unquoted (`set /a x=5==5`).
An expression with no assignment (for example `set /a 5==3`) is evaluated and
the result is printed. `set /a x==5` therefore prints the value of the
comparison `x==5` rather than assigning it; write `set /a x=(x==5)` to store
it. Both operands of `&&`/`||` are always evaluated (no short-circuiting),
matching cmd.exe, so `set /a "(0&&1/0)"` reports a divide-by-zero error.

Divide by zero, unbalanced parentheses, and malformed input are reported and
set errorlevel to 1 rather than producing a wrong answer.

### if — numeric comparison keywords

`if` accepts the cmd.exe-style numeric keywords in the form
`if [not] [/i] <operand1> <OP> <operand2> <command>`. The operands are parsed
as decimal integers (a non-numeric operand reads as 0), so the result of a
`set /a` computation can be branched on directly:

| Keyword | Meaning |
|---------|---------|
| `EQU` | equal to |
| `NEQ` | not equal to |
| `LSS` | less than |
| `LEQ` | less than or equal to |
| `GTR` | greater than |
| `GEQ` | greater than or equal to |

```
set /a n=42
if %n% EQU 42 echo n_is_42
if %n% GTR 10 echo n_is_large
if 5 LSS 3 echo never
if not 2 GTR 1 echo never
if abc EQU 0 echo non_numeric_reads_as_zero
```

`/i` is ignored for the numeric form (numbers have no case). The keyword form
is separate from the `==` string comparison, so `if a==b` stays a string test
while `if a EQU b` compares numerically.

**All `if` forms.** `if [not] [/i]` combines with any of these conditions:
`errorlevel N` (true when errorlevel ≥ N), `exist <path>` (file/dir exists),
`defined <name>` (variable is set, cmd.exe parity), the numeric keywords above,
and `"a"=="b"` string tests. An undefined variable in a numeric operand reads
as 0, matching DOS.

**Parenthesized groups.** Any `if` body may be a single-line group, with an
optional `else` group: `if %n% GTR 1 (echo big & exit /b 0) else (echo small)`.
Each group runs through the full pipeline when selected. Groups cannot hold
unbalanced parens; multi-line branches stay `:label` + `goto`/`gosub`
subroutines.

### trap — one-shot error handlers

`trap` installs an error handler for the current batch frame. The batch frame
loop calls `batch_trap_maybe_fire()` after each line: when a line leaves
ERRORLEVEL at 2 or above (the `if errorlevel 2` range) it publishes the failure,
pops the handler and jumps to its label through the **same pending-goto slot
`goto` uses** — no second dispatcher or jump path.

```
trap :recover              rem install a :label handler for this frame
trap /on errorlevel :onerr  rem v1.6: subscribe the handler to explicit events
trap /on errorlevel,exit :onerr
trap /on int :onbreak      rem foreground ^C / Stop
trap /raise 3 "bad input"  rem raise by hand: ERRORLEVEL=3, publish the variables
trap /clear                rem remove the top handler without firing it
```

The handler is **one-shot**: it is consumed before the jump, so a new error
inside the handler cannot re-enter it forever — install it again for another
catch. ERRORLEVEL 0/1 does not fire it. `trap /raise CODE "message"` sets
ERRORLEVEL to CODE and publishes `TRAP_CODE=CODE` and `TRAP_MSG=message`; when a
failing line fires the handler, those two variables hold the line's ERRORLEVEL
and an `errorlevel N` message. `TRAP_MSG` is an **ordinary** variable, while
`ERR`/`ERRMSG` are virtual, read-only slots and are no longer written by
`trap`. `trap_init()` runs from `batch_init()` and resets the per-slot handler
state once at startup. **`trap /on` (v1.6)** installs the handler for the listed
events (`errorlevel`, `exit`, `int`) instead of the implicit errorlevel-only
default; the label must start with `:`, the event list is comma-separated, and
an unknown event is a usage error. `exit` fires on `exit /b N` with a nonzero
code, `int` turns a foreground break into a jump; all publish the same
`TRAP_CODE`/`TRAP_MSG`. See [`batch.md`](batch.md) §11.1 for a full example.

### try :handler / finally :label — scoped cleanup (v1.6)

`try`/`finally` are the scoped form of `trap`, reusing the **same trap scope
stack** (LIFO) with no second exception dispatcher. `try :handler` pushes a
scope and installs its catch label as the one-shot `errorlevel` trap for that
scope; `finally :label` attaches a cleanup label that runs when the scope
unwinds. Nesting is bounded by `BATCH_TRY_SCOPE_MAX`; a cleanup that does not
set its own ERRORLEVEL preserves the failure code that triggered the unwind.

```
try :on_error
finally :cleanup
rem ... body ...
:cleanup
echo cleanup ran (ERRORLEVEL preserved)
goto :continue
:on_error
echo caught %ERRORLEVEL%
:continue
```

- `try` with a missing `:label` is usage (`2`); too many nested scopes is `1`.
- `finally` with no active `try` scope is `1`; success is `0`.
- The catch half is the existing one-shot `trap` (no second handler path), and
  the unwind runs the cleanup label once, LIFO, preserving ERRORLEVEL.

### set /p — prompted input

Prints the prompt and reads a line from the user.

```
set /p name=Enter your name:
set /p answer=Continue? 
```

Backspace edits, ESC cancels, Enter submits. **An empty line leaves the
variable unchanged**, matching DOS. Errorlevel is set to 1 when the input was
cancelled, timed out, or no interactive key source is attached, so a batch file
can branch on it. Over serial the full line is typed naturally and submitted
with Enter.

**Reading a file line (cmd.exe behavior).** When a `< file` redirection or a
pipe stage is active, `set /p` reads one line from that source instead of
prompting:

```
set /p line=< data.txt
echo line %line%
echo hello | set /p v=      ->  v = "hello"
```

The source belongs to exactly this command and is consumed once. An empty line
from the source leaves the variable unchanged, matching the interactive form.

**Timeout.** `set /p NAME=<prompt> /T:secs` prompts with a wait bound: after
`secs` seconds with no input the variable is left unchanged, `set` reports
"no input received" and errorlevel is 1. Without `/T` the default is
`P4_CONFIG_KEY_WAIT_TIMEOUT_MS`. The `/T:secs` token is stripped from the
displayed prompt.

**Password mode.** `set /p NAME=<prompt> /P` collects the line without
echoing it (for passwords and secrets) — Backspace erases silently, ESC
cancels, Enter completes. It combines with `/T:secs`:

```
set /p pass=Password: /P
set /p pin=PIN: /P /T:2
```

### Shared library of batch routines

An external `.bat` can act as a library of callable routines. Each routine is
a `:label` block; `call <file.bat>::<routine> [args]` starts execution at
that label and returns to the caller on `exit /b`, `goto :eof`, or end of
file. The routine receives the arguments as `%1`..`%9`/`%*` and its final
errorlevel propagates to the caller.

```
:add
set /a result = %1 + %2
echo ADD result=%result%
goto :eof

:shout
echo SHOUT %*
goto :eof
```

```
call lib.bat::add 3 4      ->  ADD result=7
call lib.bat::shout hello  ->  SHOUT hello
if errorlevel 2 echo failed
```

Routine calls are **isolated automatically** (variable isolation beyond
`setlocal`): the callee runs in its own environment scope, so a routine's
temporary variables (`result`, `tmp`, ...) never leak into the caller, and the
caller does not have to write `setlocal`/`endlocal`. `call <file.bat>` (whole
file) keeps the shared-environment behavior, matching DOS.

### Local subroutines and computed dispatch (`call :label`, `gosub`, `return`, `on`)

A `:label` block **in the current file** can be entered as a subroutine with
`call :label [args]` or its BASIC-named twin `gosub :label [args]`. The block
runs until `return [code]` (or `exit /b` / `goto :eof` / end of file) and then
execution resumes at the line after the call. `gosub <file.bat>::<routine>`
is the BASIC name for the shared-library call above, and `on … call` is an
alias of `on … gosub`.

`return` outside any `call`/`gosub` scope ends the current frame exactly like
`goto :eof` (so a file can be documented in BASIC terms without changing its
flow). A numeric argument sets errorlevel before returning.

`on` is BASIC's computed jump. The integer expression (evaluated by the same
engine as `set /a`) picks the 1-based target from a comma-separated list; an
out-of-range index **falls through** rather than erroring:

```
set n=2
on %n% goto :one,:two,:three   rem -> jumps to :two
on 1+1 gosub :sub,:sub         rem -> gosub-calls :sub
on 9 goto :a,:b                rem -> 9 is out of range, continues
```

```
:add
set /a sum=%1+%2
echo ADD %sum%
return 0

:main
gosub :add 3 4                 ->  ADD 7
echo sum=%sum%
```

A `goto` to a missing label prints `The system cannot find the batch label
specified - <name>` and **aborts the current batch file** (cmd.exe parity).
A `call`/`gosub`/`on` to a missing label sets errorlevel 1 and **continues**.

### Persistent state (`ini`, `appconfig`, `temp`)

DOS-like apps kept state in environment variables, temporary files, and simple
`KEY=VALUE` INI files. All of it lives on the SD card here.

**`ini`** reads and updates any `KEY=VALUE` file (comment lines starting with
`;`/`#`/`REM` and blank lines are skipped; writes are atomic):

```
ini set settings.ini theme dark
ini set settings.ini volume 70
ini get settings.ini theme        ->  dark
ini list settings.ini             ->  theme=dark / volume=70
ini del settings.ini volume
ini save state.ini                export the whole environment
set MYSTATE=hello
ini save state.ini                save it
set MYSTATE=
ini load state.ini                restore it
```

ERRORLEVEL: 0 ok, 1 missing file/key or I/O error, 2 usage.

**`appconfig`** gives each batch app its own namespaced settings file without
hand-rolling parsing — `sd:/APPS/<APP>.INI` (the `APPS` directory is created
on demand):

```
appconfig myapp set theme ocean
appconfig myapp get theme         ->  ocean
appconfig myapp set sound on
appconfig myapp                   ->  theme=ocean / sound=on
appconfig myapp path              ->  /sdcard/APPS/myapp.INI
appconfig myapp del sound
```

App names must be plain identifiers (no `/`, `\`, `.` or `..`). ERRORLEVEL
0/1/2.

**`temp`** manages SD-backed temporary files under `sd:/tmp`:

```
temp                ->  temp.dir=/sdcard/tmp
temp new csv        ->  temp.path=/sdcard/tmp/_app0.csv
temp new            ->  temp.path=/sdcard/tmp/_app1.tmp
temp clean          ->  temp: cleaned the SD temp directory
```

### Database (`db`) — Palm-OS-style SD record store

`db` is a named, SD-backed record store under `sd:/DBS/<name>.DB/`. Each
database has a header (`HEADER.INI`: name, creator, type, version), 16
categories (`CATEGORIES.INI`), a text index (`INDEX.TXT`), and one
`RECORDS/R<id>.DAT` file per record payload. Records carry a monotonic 32-bit
id (never reused), a 0..15 category, a flags byte, an optional key, and a
text/binary payload. Soft-deleted records stay in the index until `purge`.
All database data lives on the SD card; every write is atomic (temp+rename)
behind a free-space pre-check.

```
db create contacts /cr:APP /tp:CNTC /vr:7   create a database
db list                                     list every database
db info contacts                            header/statistics for one database
db drop contacts                            delete an entire database
db open contacts / db close                 set/clear the current database (RAM)
db current                                  show the current database
db categories contacts list                 list the 16 category labels
db categories contacts set 7 Family         set a category label (empty clears)
db categories contacts clear 7              clear a category label
```

Records:

```
db add contacts /cat:1 /key:alice Alice Smith    add a record; prints its id
db add contacts /cat:2 /secret p4ssw0rd          add a secret (redacted) record
db add contacts notes.txt                        payload from a file's contents
db get contacts 1                                read a record (secret payload
                                                 is redacted unless /reveal)
db get contacts 3 /reveal                        reveal a secret payload
db set contacts 2 /key:robert Robert Brown       update a record (id unchanged)
db del contacts 2                                soft-delete
db del contacts 2 /p                             permanent delete
db purge contacts                                physically remove soft-deleted
db count contacts [/cat:N]                       count live records
db find contacts [/cat:N] [/key:K] [/text:P]     linear scan; prints matches
db find contacts /b                              bare "id|cat|key" for /f
db find contacts /field:city=Paris               field filter (payload k=v)
db find contacts /sort:name                      sort by field (or key/id)
db get contacts 1 /field:name                    read one field of a record
```

**Record fields.** A payload can hold `name=value;name=value` pairs. The
`/field:` and `/sort:` options read them without a schema: `db add contacts
/key:a name=Alice;city=Paris`, then `db find contacts /field:city=Paris
/sort:name`. Names match case-insensitively, surrounding spaces are trimmed,
a value may not contain `;`, and segments without `=` are ignored — so a
fieldless payload (the default) still works and is searchable by `/text:`.
`db get <id> /field:name` prints just that value (bare with `/b`) for a
`for /f`/`set /p` pipeline, and sets ERRORLEVEL 1 when the record has no such
field. Sorting preserves insertion order for equal keys and is capped at
`P4_CONFIG_DB_FIND_MAX` matches.

```
db add contacts /key:b name=Amy /field-style payloads are just text
db find contacts /field:city=Paris /sort:name /b
db get 1 /field:name /b        -> Alice
```

When a current database is set (`db open`), the `<name>` argument is optional
and a bare numeric id is treated as a record id: `db get 5`, `db count`,
`db find /key:x` all use the current database.

Portability:

```
db export contacts [file]    dump live records to a text file
                             (default sd:/DBS/<name>.EXPORT), one per line
db import contacts [file]    append records from an export file (fresh ids)
```

Options can appear anywhere on the line: `/cat:N`, `/key:K`, `/text:P`,
`/cr:XXXX`, `/tp:XXXX`, `/vr:N`, `/secret`, `/reveal`, `/p`, `/b` (bare,
uncoloured, pipe/for-friendly output). ERRORLEVEL: 0 ok/found, 1 not-found /
empty, 2 usage / I/O error, so `db find ... && if not errorlevel 1 (...)` and
`for /f "tokens=1-3 delims=|" %%r in ('db find contacts /b') do ...` both work.
Every `db` operation opens its own guarded SD session and heap-allocates its
buffers (the batch path never gets a large stack local).

### export <db NAME | alarms> <csv|json|txt|vcf|ics> <file>

Portable interchange out of the structured stores through their existing APIs
(`db_find`/`db_get`, `alarm_list`) — no parallel readers. This is the ASCII
counterpart of the native `db export`: the 95LX saved every app file in both a
native and a text form. (`db` takes csv|json|txt|vcf; `alarms` takes
csv|json|txt|ics.)

```
export db contacts csv contacts.csv
export db contacts json contacts.json
export db contacts vcf contacts.vcf
export alarms csv alarms.csv
export alarms txt alarms.txt
export alarms ics alarms.ics
```

- `db` rows are `id,cat,key,payload` (CSV), `{id, cat, key, payload}` (JSON),
  or `#id cat=N key=K` blocks (TXT). Secret payloads ARE included — a backup
  is complete or it is useless. `vcf` writes one vCard 3.0 per record from
  the `k=v` fields (name/tel/email/org/note; FN falls back to the record key,
  NOTE to the whole payload).
- `alarms` rows carry `id,when,title,msg,recur,flags` (CSV/JSON) or a header
  line plus title/message (TXT). `ics` writes one VEVENT per event (floating
  local DTSTART, `RRULE` for daily/weekly recurrences).
- Files are written atomically (temp+rename) behind a free-space pre-check,
  bounded by `P4_CONFIG_DB_EXPORT_MAX_BYTES` (256 KB). CSV uses the same
  RFC-4180 quoting as the `csv` verb; binary payload bytes escape as `\u00XX`
  in JSON and print as `.` in TXT (keep binary records in the native
  `db export` form).

ERRORLEVEL: 0 exported, 1 empty store / over the cap, 2 usage / I-O.

### import db <name> <csv|json|vcf> <file> / import alarms <csv|json|ics> <file>

Portable interchange back into the stores — argument order mirrors `export`,
and the csv/json shapes match `export` output exactly, so an export
round-trips. Records and events always get fresh ids (the exported id column
is ignored); imported alarms arm notify-only and keep ENABLED (FIRED is
cleared).

```
import db contacts csv contacts.csv
import db contacts vcf contacts.vcf
import alarms ics alarms.ics
```

- `csv` accepts the `export` header (`id,cat,key,payload` / `id,when,title,
  msg,recur,flags`) or bare data rows, plus an optional 5th `secret` column
  for `db`. A row must be single-line: payloads holding raw newlines
  round-trip via `json` or the native `db export` form instead (such rows are
  skipped and counted, never truncated).
- `json` parses the `export` array shape (key order and extra keys tolerated;
  `unix` wins over `when` for alarms).
- `vcf` reads vCard 3.0 contacts (FN/N/TEL/EMAIL/ORG/TITLE/NOTE, continuation
  lines unfolded) into `name=..;tel=..;email=..;org=..;note=..` records;
  `;` in values becomes `,` (the `k=v` convention) and binary properties
  (PHOTO/...) are skipped.
- `ics` reads VEVENTs (`DTSTART`, `SUMMARY`, `DESCRIPTION`, `RRULE`
  FREQ=DAILY/WEEKLY with BYDAY); a trailing `Z` (UTC) is read as
  device-local time.
- Rows are capped by `P4_CONFIG_DB_EXPORT_MAX_RECORDS` (db) and the alarm
  store size (alarms); the summary reports `imported` vs `skipped`.

ERRORLEVEL: 0 imported, 1 nothing imported, 2 usage / I-O.

### pim get db <name> | pim get alarms | pim put db <name> <size> [/crc] | pim put alarms <size> [/crc]

Serial CardDAV-lite sync over the shared transfer engine (PIMX framing).
`pim get` renders vCard 3.0 / iCalendar with sync identity and streams one
`PIMX` frame (magic + size + payload + CRC-32, like `send`); `pim put`
receives a stream (like `receive`, same READY/DONE markers) into a temp
file and merges it by uid with newer-wins. `export`/`import` are untouched:
identity lines (`UID`/`REV`/`DTSTAMP`) appear only in the `pim get` stream,
and `import` keeps its fresh-ids behavior.

```
pim get db contacts                  Stream contacts as vCards (PIMX frame)
pim get alarms                       Stream events as iCalendar (PIMX frame)
pim put db contacts 4096 /crc        Receive vCards, merge by UID
pim put alarms 2048                  Receive VEVENTs, merge by UID
```

- `pim get` backfills sync identity once per record/event (random `uid=`
  + `mtime=` in contact payloads, `uid`/`modified` in alarm events) so the
  next render's UIDs are stable; a muted line reports the backfill count
  before framing (the host scans for the `PIMX` magic and skips the text).
- Contacts merge by `UID` with `REV` newer-wins (a missing incoming REV
  never overwrites a timestamped record); events merge by `UID` with
  `DTSTAMP` newer-wins. Unknown uids are created (incoming uid stored);
  known-but-older cards are skipped and counted. Merges preserve the
  record category/key/secret flag and the event flags/action.
- `pim get db` refuses while the device is locked (mirrors `export`) and
  includes secret payloads once unlocked; `pim put` is ungated like `import`.
- The `put` payload is bounded by `P4_CONFIG_PIM_RX_MAX_BYTES` (1 MiB).
- Host side: `tools/pim_sync.py pull|push|sync` keeps a mirror directory
  (one card per `<uid>.vcf`/`<uid>.ics` file) and merges with the same
  newer-wins rule.

ERRORLEVEL: 0 synced, 1 empty store / nothing merged / transfer failed, 2 usage / I-O.

### pim contact|task|today|init — records and agenda (v1.7)

The PIM store also has a direct record surface over the same `pim` core (one
`pim_store_ensure()`-owned store). These subverbs are dispatched before the
sync-form argument check, so the two-arg forms work:

| Form | Meaning |
|------|---------|
| `pim init` | Create/verify the PIM store; prints `pim: store ready`. |
| `pim today` | Print the merged today panel: alarms/calendar events, tasks and notes in one DOS view (`pim_today_text()`). |
| `pim contact list` | List contacts as `[M-PIM-CONTACT] id=.. name=.. phone=.. email=..` rows. |
| `pim contact add <name> [/phone:..] [/email:..] [/org:..] [/note:..]` | Add a contact; prints its new id. |
| `pim contact get <id>` | Print one contact as an `[M-PIM-CONTACT]` row. |
| `pim contact update <id> <name> [/phone:..] ...` | Update a contact (id unchanged). |
| `pim contact del <id>` | Delete a contact; prints `[M-PIM-DEL] id=..`. |
| `pim task list` | List tasks as `[M-PIM-TASK] id=.. title=.. due=.. pri=.. done=..` rows. |
| `pim task add <title> [/due:..] [/pri:0..9]` | Add a task; prints its new id. |
| `pim task get <id>` | Print one task as an `[M-PIM-TASK]` row. |
| `pim task update <id> <title> [/due:..] [/pri:..] [/done:0\|1]` | Update a task. |
| `pim task done <id> <0\|1>` | Flip a task's done flag without losing its other fields. |
| `pim task del <id>` | Delete a task; prints `[M-PIM-DEL] id=..`. |

- List rows are machine-parsable for `for /f`; an empty list prints
  `pim: 0 contact(s)` / `pim: 0 task(s)` and returns ERRORLEVEL `1`.
- `pim contact del` / `pim task del` are soft deletes; the underlying store
  owns the record lifecycle.
- ERRORLEVEL: `0` ok, `1` not found / empty list / delete failed, `2` usage
  (bad id, bad priority, unknown subverb).

### pim net <pull|push|sync> (HTTP CardDAV)

Network CardDAV sync against a collection URL (Nextcloud/SabreDAV-style),
reusing the serial merge core (newer-wins) and the HTTP client core (same
TLS policy as `httpget`: user CA store when loaded, Mozilla bundle
otherwise). `pull` runs PROPFIND Depth:1, GETs every card resource, and
merges; `push` renders local cards with sync identity and PUTs each under
`UID.vcf`; `sync` is pull-then-push. No tombstones in v1: deletions do not
propagate either way.

```
pim net pull https://srv/dav/user/contacts/ alice addressbook /p:s3cret
pim net push https://srv/dav/user/contacts/ alice addressbook /p:s3cret
pim net sync https://srv/dav/user/contacts/ alice addressbook /p:s3cret
```

- The password travels only in the Basic-auth header, never the URL; inline
  `/p:` is history-masked like `crypt`, otherwise the verb refuses (no
  interactive prompt: modal password entry over headless serial is racy).
- Bounded by `P4_CONFIG_PIM_NET_MAX_RESOURCES` (256) resources per run.
- Requires Wi-Fi (`wifi connect` first) and unlocks secrets like `pim get`.

ERRORLEVEL: 0 synced, 1 transport/merge failure, 2 usage.

### sync [status]

Read-only P4Sync handshake for USB desktop sync (the ActiveSync-style
north star in `roadmap.md` §F). Prints one `sync.*` capability snapshot —
proto tag, board, SD/lock state, SDFX/PIMX/BMPX magics, and byte limits —
over the existing serial engine. Store contents are never enumerated here;
the host composes inventory from `dir /b`, `db`, `alarm`, `pkg`, and
`asset`, and transfers through `receive` / `send` / `pim` / `screenshot`.

```
sync                 Same as sync status
sync status          Print the handshake lines + sync: ready
sync bogus           Usage, ERRORLEVEL 2
```

- Machine-readable lines (`sync.proto: p4sync-1`, `sync.board:`,
  `sync.sd:`, `sync.lock:`, `sync.send_magic:`, `sync.pim_magic:`,
  `sync.shot_magic:`, `sync.send_max:`, `sync.rx_max:`,
  `sync.pim_rx_max:`, `sync.inventory_max:`, `sync.free_bytes:`);
  the host asserts the proto tag before any bulk transfer.
- `sync.lock:` mirrors the device-lock secret gate (`locked` refuses
  secret payloads in `db`/`export`/`pim get db`); `sync.sd:` reports
  `mounted`/`absent` and `sync.free_bytes:` is `unavailable` off-card.
- Host side: `tools/p4sync/` (`status|push|pull|shot|full-image`) over the shared
  `p4test` transports; PIM merge stays with `tools/pim_sync.py`. `full-image`
  runs one session — handshake + PIM sync (contacts + alarms into a mirror
  dir) + file provisioning (`--files` → `/sdcard/`) + app inventory + PNG
  screenshot + `image.json` manifest — and exits nonzero on the first failing
  stage.

ERRORLEVEL: 0 printed, 2 usage.

### archive create|extract|list|verify, backup

Unified archive interface supporting two formats:
- **USTAR (`.p4a`)**: store-only POSIX tar with CRC manifest trailer —
  host tar extracts the container fine; `archive verify` checks every
  member against the manifest.
- **ZIP (`.zip`)**: standard ZIP with stored (0) and deflate (8) compression.
  No ZIP64, no encryption, no spanning; CRC-32 per member.

Both formats share the same member model and unified verbs:
`archive create|extract|list|verify`. Format is auto-detected by
extension (`.p4a` = USTAR, `.zip` = ZIP) or by magic bytes.

```
archive create sys.p4a sd:/DBS sd:/ALARMS
archive create data.zip sd:/DOCS sd:/LOGS
archive list sys.p4a
archive list data.zip
archive verify sys.p4a
archive verify data.zip
archive extract sys.p4a sd:/RESTORE
archive extract data.zip sd:/UNZIP
backup sys.p4a
```

- `archive create <file> <path> [paths...]` — streams to `<file>.tmp`,
  then renames over; free space is pre-checked from a size pre-walk.
  Format is auto-detected by extension (`.p4a` = USTAR, `.zip` = ZIP)
  or by magic bytes; USTAR appends `P4CRC.MANIFEST` trailer.
- `archive extract <file> [dest]` (dest defaults to the cwd) — recreates
  directories, writes each member through temp+rename with a per-file
  space guard; USTAR manifest is consumed, never materialized.
- `archive list <file> [/b]` — members with sizes (`/b` bare names).
- `archive verify <file>` — re-hashes every member against the manifest
  (USTAR) or CRC-32 (ZIP); foreign tars without manifest fail honestly.
- `backup <file> [paths...]` — `create` with a friendlier name; bare
  `backup <file>` archives `sd:/DBS` + the alarm store (absent sources
  skipped). (`restore` is NOT aliased — it already means trash-undelete.)
- Transfers reuse the existing verbs: an archive on SD downloads over
  Wi-Fi via `httpd`, pulls via `httpget`, moves over USB-serial via
  `send`/`receive`. Implemented in `components/archive/` (leaf) +
  `components/command/archive_commands.c`, capped by
  `P4_CONFIG_ARCHIVE_MAX_ENTRIES` (512) / `P4_CONFIG_ARCHIVE_CHUNK_BYTES`.

ERRORLEVEL: 0 ok, 1 nothing archived / CRC mismatch, 2 usage / I-O.

### crypt lock|unlock <src> <dst> [/p:pass | /ask]

Password file encryption — the memo-password analogue for the SD card.
AES-256-GCM with a key derived from the password via PBKDF2-HMAC-SHA256
(10 000 iterations, 16-byte salt, 12-byte nonce), implemented on top of the
IDF mbedTLS port in `components/command/crypt_commands.c`.

- `crypt lock secret.txt secret.lock /p:s3cr3t` — seal a file.
- `crypt unlock secret.lock secret.out /p:s3cr3t` — open it.
- `/ask` prompts for the password with no echo (refuses headless); an inline
  `/p:` password is masked in the transcript echo and command history (the
  `wifi connect` precedent).

The envelope is `P4CRYPT1` + salt + nonce + ciphertext + 16-byte tag. Files
stream in 512-byte chunks through small cache-aligned DMA-capable buffers
(hardware esp-aes), so multi-megabyte files never hand PSRAM pointers to
FATFS and the GDMA descriptor array stays tiny. When the DMA pool is too
fragmented for hardware, a self-contained software AES-256-GCM fallback
(`components/swgcm/`) seals/opens the identical format with no DMA needed —
the old bugs.md F23 failure is fixed, so lock/unlock pass on every board with
no suite skip. Writes are atomic; a failed run (or
a tag mismatch) removes the partial. A wrong password and a corrupt file are
reported identically (`wrong password or corrupt file`). The password buffer
and key are zeroed after every run.

```
crypt lock notes.txt notes.enc /ask
crypt unlock notes.enc notes.txt /p:s3cr3t
```

ERRORLEVEL: 0 ok, 1 password/IO failure, 2 usage.

### Alarm / calendar (`alarm`, `cal`) — SD-persisted events

`alarm` is a small, batch-friendly event store backed by the SD card
(`sd:/ALARMS/`): `INDEX.INI` plus one `E<id>.INI` per event (when, title, msg,
flags, recurrence, actions). A single background checker task polls the store
every `P4_CONFIG_ALARM_POLL_MS` (30 s by default) and, when an event is due,
reuses the EXISTING surfaces: the header notification area, the RGB LED, the
speaker, and — for the `/run:` action — the command worker (never the checker
stack). There is no private notification loop. Recurrence is one-shot, daily,
a weekly weekday bitmask, monthly (by day-of-month or by nth weekday), or
yearly.

```
alarm add 2030-01-01 09:00 Standup /msg:Team call /beep /led
alarm add 2030-06-02 08:00 Weekly /weekly:0x7F
alarm add 2030-03-15 09:00 Payday /monthly
alarm add 2030-03-01 09:00 Board /monthly /byw:2      2nd weekday of the month
alarm add 2030-03-01 09:00 Retro /monthly /byw:last   last weekday of the month
alarm add 2030-03-01 09:00 Renew /yearly /month:3 /day:1
alarm add 1970-01-01 00:00:01 Now /beep /run:sd:/APPS/NOTIFY.BAT
alarm list                     list events (enabled/fired + actions + recur)
alarm list /b                  bare "id|YYYY-MM-DD HH:MM|title|flags|recur|action"
alarm status                   count, enabled, next due, checker running
alarm enable <id> | alarm disable <id>
alarm snooze <id> [minutes]    push the next due time (default 10, max 1440)
alarm del <id>                 soft-delete (kept until purge)
alarm del all                  wipe the whole store (fresh id space)
alarm purge                    physically remove soft-deleted events
cal today | cal week | cal next | cal YYYY-MM   calendar grid / week agenda
```

Options may appear anywhere: `/msg:text`, `/daily`, `/weekly:mask` (7-bit
weekday bitmask, bit 0 = Sunday), `/monthly`, `/yearly`, `/day:1..31`,
`/month:1..12`, `/byw:1..5|last` (monthly nth weekday), `/beep`, `/led`,
`/run:file.bat`, `/silent` (suppress sound/LED, header notify only), `/b`.
`/day:`/`/month:`/`/byw:` require `/monthly` or `/yearly`; `/byw:` is
monthly-only and snaps the start date forward to the matching nth weekday.
Monthly by-day skips short months (`/day:31` fires only where a 31st exists);
yearly Feb 29 fires only in leap years. Titles/messages use normal quoting
(`"..."`, `^`). Times are parsed as local `YYYY-MM-DD HH:MM` (timezone-aware
via `mktime`, matching the `date`/`time` commands). ERRORLEVEL: 0 ok,
1 not found / none due, 2 usage / I/O.

`cal YYYY-MM` prints a classic `Su Mo Tu We Th Fr Sa` grid (event days marked
`*`) followed by the event list; `cal week` prints a 7-day agenda. Firing
behaviour: when an event becomes due, the checker marks it fired (one-shot)
or advances it to the next occurrence (recurring), persists, then notifies /
beeps / pulses the LED, and optionally queues `call <file>` onto the command
worker for the `/run:` action. Alarms that become due while the device is
powered off are fired once on the next boot (catch-up, `P4_CONFIG_ALARM_CATCHUP_ON_BOOT`);
light sleep suspends the checker until the device wakes. Accuracy is bounded
by the poll interval plus clock quality (SNTP helps).

### Menu / form primitives (`ansi` + `menu`, with `choice`)

DOS-style interactive apps were built from `choice` (single-key selection)
plus ANSI escape codes (colors, bold, reverse video). The primitives are
rendered in the shell transcript (the display area) and readable from touch,
USB keyboard, or serial.

**`ansi <sgr-codes> [text...]`** wraps the text in `ESC[<codes>m ... ESC[0m`
(the DOS `7m` and bare `7` spellings both work). Codes are the SGR
parameters: `7` reverse video, `1` bold, `31` red, `36` cyan, `90` muted,
`0` reset, or combinations like `1;36`:

```
ansi 1;36m **************************
ansi 1;36m *  P4 APP MENU           *
ansi 7m > SELECTED                  reverse-video highlight
ansi 0m
```

**`menu <item> [item...]`** renders a numbered form and reads a numeric
choice; ERRORLEVEL is the chosen item's 1-based index (0 on cancel / timeout
/ an invalid entry), so a batch app branches with `if errorlevel`:

```
menu "Start game" "Load save" "Settings" "Quit"
2
if errorlevel 2 echo Load save selected
```

`echo.` (the DOS blank-line idiom) is also recognized. A complete menu app
combines the primitives: an `ansi` banner, `echo.` spacing, `echo` items,
and a `choice /C:123` selection — see the `appmenu.bat` example in the
simulation.

### App mode (`appmode`)

A clean way for a batch app to take over the shell and hand it back:

```
appmode on /full /clear      save the screen, hide the shell input widgets,
                             and clear the transcript for a full-screen app
... print the app's full-screen UI (ansi, echo, menu, choice, ...) ...
appmode off                  restore the saved screen
```

`appmode on [/full] [/clear]` saves the current transcript (colours
preserved), optionally hides the input line and scroll buttons (`/full`) and
clears the screen (`/clear`). The on-screen keyboard can still be shown for
app input. `appmode off` restores the saved screen; `appmode status` reports
the state.

**Cleanup on `exit /b`** — if the batch file that entered app mode returns
via `exit /b`, `goto :eof`, or end of file, the saved screen is restored
automatically, so an app can never leave the shell stuck in app mode. Native
apps get the same through `app_mode_enter` / `app_mode_exit` (applib).

### calc — floating-point calculator

`calc` evaluates a floating-point expression and either prints the result or
stores it in an environment variable, giving batch files real math:

```
calc 2^10                  ->  1024
calc 7 MOD 3               ->  1
calc x = sin(30)           ->  x = 0.5        (DEG mode is the default)
calc &HFF + 1              ->  256
calc len('hello')          ->  5
calc hex$(255)             ->  FF
calc /hex 255              ->  &HFF
calc /angle                ->  calc.angle=degrees
calc /rad                  ->  calc.angle=radians
calc cur(27)               ->  3
calc cur(-8)               ->  -2
calc deg(30.1530)          ->  30.258333...    (30°15'30" = 30 + 15/60 + 30/3600)
calc asinh(1)              ->  0.881373587...
calc acosh(2)              ->  1.316957896...
calc atanh(0.5)            ->  0.549306144...
calc bin$(255)             ->  11111111
calc oct$(255)             ->  377
calc valb('FF',16)         ->  255
calc c2f(100)              ->  212
calc in2mm(1)              ->  25.4
calc kg2lb(1)              ->  2.20462262185
```

Grammar: `+ - * / ^` (right-associative power), the BASIC `MOD` keyword, unary
`- +`, parentheses, `&H`/`0x` hex literals, `PI`, `RAN#[(seed)]`, string
literals (`'` or `"`) with `+` concatenation, and environment-variable
references (an undefined variable reads as 0, matching `set /a`).

Functions (BASIC names; `ASIN`/`ACOS`/`ATAN` are accepted for `ASN`/`ACS`/
`ATN`; `ASINH`/`ACOSH`/`ATANH` for `HYP ASN`/`HYP ACS`/`HYP ATN`):

| Function | Meaning |
|----------|---------|
| `ABS` `SGN` | Absolute value; sign (-1/0/1) |
| `INT` `FIX` `FRAC` `ROUND` | Floor; truncate; fractional part; round to N decimals |
| `SQR` `EXP` `LN` `LOG` | Square root; e^x; natural log; base-10 log |
| `SIN` `COS` `TAN` `SINH` `COSH` `TANH` | Trig and hyperbolic trig (current angle mode) |
| `ASN`/`ASIN` `ACS`/`ACOS` `ATN`/`ATAN` | Inverse trig (result in current angle mode) |
| `ASINH` `ACOSH` `ATANH` | Inverse hyperbolic trig (radians) |
| `FACT` `NCR` `NPR` | Factorial; combinations; permutations |
| `MOD(a,b)` | Floor-modulo, result sign follows the divisor |
| `POL` `REC` | Polar↔rectangular; stores both results in the X/Y variables |
| `DMS` `DMS$` | Decimal degrees → D.MMSS number / formatted `Dd MM' SS"` string |
| `DEG` | Sexagesimal `D.MMSS` → decimal degrees (inverse of `DMS`) |
| `CUR` | Cube root |
| `VAL` `VALF` `STR$` `HEX$` | String→number (leading parse); number→string; integer→hex string |
| `BIN$` `OCT$` `VALB` | Integer→binary/octal string; string→number in base 2..36 |
| `C2F` `F2C` `IN2MM` `MM2IN` `LB2KG` `KG2LB` | Unit conversions (temperature, length, mass) |
| `ASC` `CHR$` `LEN` | Char→code; code→char; string length |
| `LEFT$` `MID$` `RIGHT$` | 1-based string slices |
| `UPPER$` `LOWER$` `TRIM$` | Case convert; strip surrounding spaces/tabs |
| `INSTR(text,needle)` `INSTR(start,text,needle)` | 1-based position of `needle` (0 when absent); 3-arg form starts at a 1-based index like `MID$` |
| `REPLACE$(text,old,new)` | Every `old` becomes `new` (empty `old` = unchanged) |
| `PV` `FV` `PMT` `NPER` `RATE` | Time value of money, HP-12C conventions (cash out is negative; optional `fv`/`pv`, `type` 0=end/1=beginning, `RATE` optional guess) |
| `NPV(rate,v0,v1,...)` `IRR(v0,v1,...)` | Net present value; internal rate of return (up to `P4_CONFIG_CALC_ARG_MAX` args) |
| `SLN` `SYD` `DB` | Straight-line / sum-of-years-digits / declining-balance depreciation (`DB` optional first-year `month`) |
| `DATE` `YEAR` `MONTH` `DAY` `DOW` `TODAY` | Epoch-day serials (days since 1970-01-01); `DOW` 0=Sunday..6=Saturday; `TODAY` follows the device clock |
| `DATEADD` `DAYS` `EOMONTH` | Add days; `b-a` in days; last day of the month `months` away |
| `DATEVALUE` `DATESTR` | `'YYYY-MM-DD'`→serial; serial→`'YYYY-MM-DD'` |

`calc /fin` and `calc /date` print the two cheatsheets above at the prompt.

A `NAME=<expr>` assignment stores the result (numbers as a trimmed decimal
string, strings verbatim); `calc /hex` prints an integral result as `&H` hex.
`POL`/`REC` overwrite the X and Y environment variables exactly like the
calculator's BASIC. ERRORLEVEL: 0 ok, 1 domain/syntax/store error, 2 usage.

Batch graphing over `calc` expressions lives in `plot`: world-coordinate
windows, axes, function/polar/parametric curves, data/bar charts, and value
tables rendered onto the `gfx` canvas or the TUI grid.

As with `set /a`, an expression that uses shell syntax (`^ & | < >`) must be
quoted at the prompt so the chain/pipe/redirect splitter does not consume it.

### Line continuation

A trailing `^` joins the next physical line, letting a long command be split
for readability:

```
copy "very long source name.txt" ^
     "very long destination name.txt"
```

Up to 8 lines may be joined. A doubled `^^` at end of line is an escaped
literal caret, not a continuation.

### Batch File Features
- %0 (script name), %1 through %9, and %* (all arguments, from %1 onward) expansion
- `%~[fdpnx]N` argument modifiers: `%~1` strips surrounding quotes, `f` = full
  path, `d` = drive (always empty on FATFS), `p` = directory with trailing
  `/`, `n` = base name without extension, `x` = extension with dot
  (`%~dpnx1` combines them; `s` is accepted and ignored — no short names)
- %VAR% environment variable expansion (names allow letters, digits, `_`, `[`, `]` — `SPR[3]` array slots are ordinary variables)
- `%VAR:~start[,len]%` substrings (negative counts from the end) and `%VAR:old=new%` case-insensitive replacement
- Dynamic pseudo-variables (always win over a user variable of the same name):
  - `%ERRORLEVEL%` — current errorlevel as a decimal string
  - `%DATE%` — current date as `MM-DD-YYYY`
  - `%TIME%` — current time as `HH:MM:SS`
  - `%RANDOM%` — a random integer `0..32767` (cmd.exe parity)
  - `%CD%` — the current working directory
- An undefined `%VAR%` expands to the empty string (cmd.exe parity), so
  `if "%var%"==""` detects an unset variable, and `if defined VAR` checks
  whether a variable has been set.
- `if [not] [/i] defined VAR` — true when `VAR` is set (cmd.exe parity).
- rem and :: comment lines (opaque to end of line: no expansion, chaining,
  pipes, or redirection inside a comment — cmd.exe parity)
- @ line prefix to suppress echo for one line
- echo on/off flow control
- `:label` targets for `goto`, `gosub`/`call :label` and `on`, including the
  implicit `:eof` end-of-file label. A target may be written `:label` or bare
  `label`. At most 128 labels per file, each up to 64 bytes
  (`P4_CONFIG_BATCH_LABEL_MAX` / `P4_CONFIG_BATCH_LABEL_BYTES`); extra labels
  are ignored with a `batch: too many labels` warning, so keep big apps under
  the cap.
- `for %%var in (set) do command` loops over literal tokens or wildcard patterns (for example `for %%F in (*.txt) do echo %%F`)
- `for /L %%v in (start,step,end) do command` numeric loops (negative step counts down; cap `P4_CONFIG_FORL_ITER_MAX`)
- `for /A %%k in (PREFIX) do command` iterates one `PREFIX[...]` array (`%%k` = index, next letter = live value)
- `for /D %%v in (set) do command` directory loops; `for /R [path] %%v in (set) do command` recursive file loops
- `while <expr> do command` condition loops over `set /a` expressions with `EQU NEQ LSS LEQ GTR GEQ` keywords (cap `P4_CONFIG_WHILE_ITER_MAX`; bare names or `%%n%%` stay live per pass)
- `switch <value> <match>:<label> [...] [/d:<label>]` string-match dispatch to a label
- `if <cond> (true-cmd) [else (false-cmd)]` single-line parenthesized groups (multi-line branches stay `:label` + `goto`/`gosub`)
- `!VAR!` delayed expansion inside `setlocal enabledelayedexpansion` (same forms as `%VAR%`; literal otherwise)
- The single-file [`batch.md`](batch.md) spec covers the whole language for app authors and AI agents

### for — loops (interactive and batch)
`for %var in (set) do command` runs `command` once per element of `set`, with
`%var` substituted. `set` is a whitespace-separated token list or a wildcard
pattern expanded against the current directory:

- `for %i in (a b c) do echo ITEM %i` — prints `ITEM a`, `ITEM b`, `ITEM c`
- `for %f in (*.txt) do echo F %f` — runs once per matching `.txt` file
- `for %f in ("*.TXT" "*.BAT") do echo F %f` — a quoted element is one token,
  and each token carrying `*`/`?` is expanded on its own, so both file lists
  are iterated (give each quoted wildcard its own quotes)
- `for %i in (1 2 3) do set /a total=total+%i` — nested commands re-enter the
  pipeline, so pipes/redirection/variables work per-iteration

At the interactive prompt the variable is written `%var`; inside batch files it
is `%%var` (the batch-file escape for a literal `%`). Variable expansion knows
the difference: a `%...%` token is only treated as a reference when it is
name-shaped (no whitespace, quotes, parentheses or `=`), so an interactive
`for %f in (A.TXT) do echo %f` keeps its `%f` instead of pairing the two `%`
and deleting the loop variable. The body may not contain the chain/pipe
operators that the shell splits on before `for` runs.

### for /L — numeric loops

`for /L %%v in (start,step,end) do command` counts from `start` to `end`
inclusively (a negative step counts down), binding each value as decimal
text — cmd.exe parity for game loops and table fills:

```
for /L %%i in (1,1,5) do echo %%i
for /L %%i in (0,1,7) do set SPR[%%i]=0
for /L %%i in (10,-2,0) do echo %%i
```

Bounded by `P4_CONFIG_FORL_ITER_MAX` (100000). A malformed set prints
`for /L: needs (start,step,end) with a nonzero step`.

### for /A — associative-array iteration

`for /A %%k in (PREFIX) do command` iterates one `PREFIX[...]` array in slot
order, binding the index text to `%%k` and the live value to the next letter
(`%%l`), mirroring the `for /f` consecutive-letter convention (use letters
`a`–`y` so the value letter exists):

```
set SPR[0]=10
set SPR[1]=20
for /A %%k in (SPR) do echo %%k=%%l
```

### for /D — directory loops

`for /D %%v in (set) do command` matches directory names instead of file
names (cmd.exe parity): wildcard tokens expand to directories, literal
tokens pass through unverified:

```
for /D %%v in (P*) do echo DIR %%v
```

### for /R — recursive-tree loops

`for /R [path] %%v in (set) do command` walks the tree for files matching
the set (cmd.exe parity; empty set matches everything):

```
for /R %%v in (*.TXT) do echo %%v
for /R APPS %%v in (*.BAT) do echo %%v
```

Walks to `P4_CONFIG_DIR_RECURSE_DEPTH_MAX` (8), emits full paths, caps at
the listing limit, and skips unreadable subdirectories.

### switch — string-match dispatch

`switch <value> <match>:<label> [...] [/d:<label>]` jumps to the first
case-insensitive match (the string twin of `on ... goto`); otherwise the
`/d:` default; otherwise fallthrough with ERRORLEVEL 1. Matches split on
the last `:` so paths survive (`C:\x:lbl`); a missing label aborts like
`goto`. Batch files only:

```
switch %MODE% setup:cfg diag:dg /d:help
```

### while — condition loops

`while <expr> do command` re-runs its body while the `set /a` expression is
nonzero, with the DOS comparison keywords (`EQU NEQ LSS LEQ GTR GEQ`, `if`
parity) so conditions never collide with redirection (`<` is claimed as
input redirect before dispatch — `while n LSS 3`, never `while n<3`):

```
set /a n=0
while n LSS 3 do set /a n=n+1
while %%n%% GTR 0 do set /a n=n-1
```

The condition and body re-expand from pristine text every pass, so bare
names read the live table and `%%n%%` resolves the live value (a single
`%n%` would freeze at its entry value — the pipeline expands once before
the loop starts). Bounded by `P4_CONFIG_WHILE_ITER_MAX` (100000);
ERRORLEVEL 0 done, 1 capped/condition error, 2 usage. Full rules and the
game-loop pattern live in [`batch.md`](batch.md).

### for /f — file-line loops

`for /f` iterates over the lines of a file, binding the requested token indices
to consecutive loop-variable letters:

```
for /f "delims=, tokens=1,2" %%a in (data.csv) do echo A=%%a B=%%b
for /f "skip=1 eol=;" %%l in (notes.txt) do echo %%l
for /f "tokens=1,*" %%k in (pairs.txt) do echo KEY=%%k VAL=%%l
```

Option values are space-separated, so a space cannot appear inside a custom
`delims=` list (it terminates the value — rely on the default space+tab by
omitting `delims`, or split on other characters; e.g. `mem` output parses
with `delims==,b` + a label compare, see `apps/mood/MOOD.BAT`). An empty value
is accepted where it is meaningful: `eol=` disables the terminator and
`skip=` skips nothing (TCMD writes exactly that with the pane cursor at the
top).

The file-set may be an explicit filename, a wildcard (`(*.txt)` processes every
matching file's lines), or empty `()` when a `< file` redirection / pipe stage
is active:

```
type data.txt | for /f "tokens=2" %%t in () do echo %%t
set /p v=< data.txt
```

| Option | Meaning |
|--------|---------|
| `eol=c` | Lines starting with `c` are ignored (comment marker; default `;` like cmd.exe, an explicit empty `eol=` disables the filter) |
| `skip=n` | Skip the first `n` lines |
| `delims=xyz` | Delimiter characters used to split each line (default space+tab) |
| `tokens=a,b,m-n,*` | 1-based token indices to bind to `%%a`, `%%b`, ...; `*` binds the rest of the line |
| `usebackq` | Selects the backquote command form (`` in (`cmd`) `` instead of `in ('cmd')`) |

A single-quoted set runs the inner command and iterates its output — the
cmd.exe mechanism for parsing command output (batch files; the interactive
prompt strips single-quote markup before `for` runs, so prefer files):

```
for /f "tokens=*" %%v in ('echo hello') do echo GOT=%%v
for /f "tokens=2 delims=," %%a in ('db find contacts /b') do echo %%a %%b
```

The inner command runs through the full pipeline with the re-entrant
redirection capture, so its own `>`/`>>` nests correctly; like pipe stages,
its output also remains visible on the transcript. `skip`/`eol`/`delims`/
`tokens` apply exactly as in the file form, lines are capped at
`P4_CONFIG_FORF_LINE_MAX`, and an over-long capture warns instead of
silently truncating.

Each line is read through the same pipeline as a batch line, so variables,
pipes, and redirection work per iteration. This is the mechanism behind the
BASIC `READ`/`DATA`/`INPUT#` verbs.

### Batch process model

A batch file is a command stream, not a separate process, but its I/O and
state model is fully defined so scripts behave predictably:

- **stdout** — every command's transcript output, captured by `>` / `>>`
  redirection (the whole delta the command prints, including `echo`,
  `calc`, `type`, and the text tools). A batch line inherits the redirect a
  caller set up, exactly like DOS.
- **stderr** — not a separate stream: errors are interleaved on the
  transcript (and therefore the redirect). A batch file distinguishes
  failure with ERRORLEVEL, never by parsing stderr.
- **stdin** — the input-redirection slot (a `< file`, a pipe stage, or an
  explicit filename resolved through `storage_resolve_input_source`).
  Consumed by the text tools (`sort`, `find`, `findstr`, `more`, `fc`,
  `comp`), by `for /f` over an empty set, and by `set /p NAME=< file`, which
  reads exactly one line. A batch file is a first-class pipe stage: `echo
  hello | filter.bat` feeds the spool file into the batch's `for /f ... in
  ()` / `set /p` lines, and its own output flows to the next stage or the
  transcript. The interactive key queue is the fallback source for `set /p`,
  `pause`, and `choice` when no redirect is active.
- **argv** — `%0` is the script name, `%1`..`%9` are the caller's
  arguments, and `%*` is everything from `%1` onward. `call` and `call
  :label` push a fresh argument frame; `shift` slides it left.
- **exit code** — `errorlevel`, read by `if errorlevel N` / `&&` / `||` and
  expandable as `%ERRORLEVEL%` (a decimal string, so `set code=%errorlevel%`
  and `if %errorlevel%==5 ...` work). `exit /b [code]` sets it for the
  current process; `call` propagates the callee's final value.
- **process introspection** — `proc` lists every nested batch process and its
  `/args` `/name` `/depth` `/errorlevel` `/echo` `/stdin` forms report the
  current one, so a batch file can branch on its own depth or arguments and a
  user can see what a pipe stage is reading.
- **cwd** — the RAM-only current working directory owned by
  `components/storage/`; `cd`/`chdir` change it, and every relative path in
  the file resolves against it at run time.
- **PATH** — the RAM-only `PATH` environment variable (default `sd:/`),
  used by `shell_resolve_batch_path` to find `.bat` files: the literal
  name, then `name.bat`, then each `;`-separated PATH entry with both forms.
- **environment propagation** — the 64-slot RAM table (`P4_CONFIG_ENV_VAR_MAX`)
  is shared across the whole session. `set NAME=value`, `set /a`, `set /p`,
  and `calc` mutate it; names allow letters, digits, `_`, `[`, `]` (so
  `SPR[3]` array slots are ordinary variables — see [`batch.md`](batch.md));
  `call` hands the full table to the callee; `setlocal`/`endlocal` push and
  pop snapshots (a scope left open is unwound when its frame returns); a
  bare `exit` unwinds every nested frame.
- **errorlevel** — set by `set`/`set /a`/`set /p`/`calc`, `choice`,
  `del`/`rd`/`format`/`disk`, `find`/`findstr`/`fc`/`comp`/`sort`/`more`,
  `ping`/`dns`/`httpget`/`httpd`, `receive`/`send`, and `exit`; read by
  `if errorlevel N`, `&&`, and `||`.
- PATH-based .bat lookup
- Nested calls up to 4 levels deep; `call` forwards arguments and propagates the callee's errorlevel
- setlocal/endlocal scoping up to 8 levels deep, auto-unwound when a file returns
- `set /a` integer arithmetic and `set /p` prompted input
- Trailing `^` line continuation, up to 8 joined lines

### choice

Waits for one of the allowed keys and sets errorlevel to that key's 1-based index.
Unmatched keys are ignored.

| Switch | Meaning |
|--------|---------|
| /C:list | Allowed keys, default `YN`. Example: `/C:YNC` |
| /N | Do not display the key list |
| /T:c,secs | Default to key `c` after `secs` seconds |
| /S | Case-sensitive key matching |

Example: `choice /C:YNC /T:N,10 Overwrite the file` prints
`Overwrite the file [Y,N,C]?` and defaults to `N` after ten seconds.

### notify

`notify [/t:secs] <text>` queues `<text>` in the header notification area for the
duration configured by `P4_CONFIG_HEADER_NOTIFY_TIMEOUT_MS` (or `/t:secs`
seconds when given). Notifications are shown FIFO (depth
`P4_CONFIG_HEADER_NOTIFY_QUEUE`), so a busy center queues a new message rather
than dropping it. `notify -` flushes the queue and clears the center
immediately.

### dialog

`dialog [/t:secs] "title" "message" [button1] [button2]` opens a native modal
dialog that fills the live transcript region (`P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` 80×25 via `windows_enter_editor_mode`/`windows_refresh_editor_surface`; hardware-tested via serial on COM11). With one button the dialog is an OK dialog;
with two buttons the caller gets a binary choice. `/t:secs` auto-cancels the
dialog after `secs` seconds if nobody interacts (like `choice /T`, hardware-tested: `dialog /t:2` → 255 after timeout), so an
unattended batch script cannot hang on a dialog. ERRORLEVEL is `0` for the
first button, `1` for the second button, or `255` for cancel/Esc/timeout. Draw is TUI-aware when a dialog is active.

### list

`list [/t:secs] [/v:NAME] "title" item1 [item2...]` opens a scrollable
native list selector that fills the live transcript region (`P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` 80×25 via `windows_enter_editor_mode`; hardware-tested via serial on COM11, including `/t:secs` timeout). Tap an item (or use Up/Down + Enter on a USB keyboard,
or type the 1-based number on the serial console) to select it. `/t:secs`
auto-cancels after `secs` seconds (hardware-tested: `list /t:2` → 255). ERRORLEVEL is the 0-based index of the
selected item, or `255` for cancel/Esc/timeout. With `/v:NAME` the selected
item's label is stored in the `NAME` environment variable. Fills the transcript region and resizes with rotation/keyboard.

### ask

`ask [/t:secs] [/v:NAME] [/p] "prompt" [default]` opens a native text prompt
that fills the live transcript region (`P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` 80×25; hardware-tested via serial on COM11 — serial line is consumed as the answer). With the on-screen keyboard. `/t:secs` auto-cancels after `secs` seconds (hardware-tested: `ask /t:2` → 1 with `ASK_RESULT`/NAME unchanged on timeout).
The answer is stored in the `ASK_RESULT` environment variable, or in `NAME`
when `/v:NAME` is given. `/p` masks the input (password mode; the mask covers
the on-screen keyboard — serial input still echos). ERRORLEVEL is `0` on OK,
`1` on cancel/Esc/timeout, or `2` for usage errors. Fills transcript region via `windows_enter_editor_mode`.

> **TUI restoration:** the `dialog`/`list`/`ask` dispatcher was fixed (now works interactively at the prompt and in batch files — previously batch-only), and `browse`/`view`/`hexview`/`image`/`form` restore the remaining modals. All 12 ready-made modal surfaces and the editor use the shared modal runtime in `components/modal/`, fill the live transcript region (resizes with display rotation and keyboard visibility), and accept `/t:secs` for unattended timeout.

### form

`form [/t:secs] "title" "Label=type[:arg]:VAR" ...` opens a multi-field modal
editor (the batch-app form primitive) on the shared modal runtime. A field
spec is `Label=type[:arg]:VAR` where `type` is one of:

| type | Meaning | arg |
|------|---------|-----|
| `text` | single-line text field | — |
| `password` | masked text field | — |
| `check` | checkbox (value `1`/`0`) | — |
| `select` | roller list | `a\|b\|c` |
| `range` | slider | `min-max` |

`VAR` is prefilled from the environment when set and receives the accepted
value on OK. OK sets ERRORLEVEL `0`; cancel/Esc/timeout sets `255`; a missing
title or no fields is usage (`2`). Serial input is `ok`/`y` to accept or
`cancel`/`q` to cancel. Example:

```
set theme=amber
form "Preferences" "Theme=select:default|amber|ice|mono:theme" "Lock=check:lock"
```

### mpick — focusable scrollable picker (v1.6)

`mpick /items A|B|C [/title T] [/selected N] [/t:SECS] [/v:VAR]` is a
focusable picker on the ONE modal runtime (not a second surface). An item is
selected with the keyboard/touch focus ring; `/selected N` preselects a 0-based
item. The 0-based index lands in `VAR` (default `MPICK_RESULT`) and becomes the
ERRORLEVEL; cancel/Esc/timeout sets `255` (usage `2`).

### mprog — async progress surface (v1.6)

`mprog /run TITLE [/total N] [/step N] [/tick MS] [/t:SECS] [/v:VAR]` shows a
progress panel that advances from a batch loop without owning the input.
Percentage math is pure and clamped; cancel is distinct from done (the chosen
variable reports one of `done`/`cancel`/`timeout`, ERRORLEVEL `0`/`1`/`255`).
The LVGL/FreeRTOS paint half is the same modal runtime; the state transitions
are host-gated through the real `modal_args.c`.

### mformx — extended form (v1.6)

`mformx /run TITLE SPEC [/accept S] [/cancel S] [/t:SECS] [/v:VAR]` extends
`form` with focus walking across text, password and check fields. Each spec is
`LABEL?` (text), `LABEL!` (password) or `LABEL*` (check); `/accept` and
`/cancel` bind the two actions. Accepted values land in `VAR` with ERRORLEVEL
`0`, cancel/timeout `255`, usage `2`. It uses the shared modal form machinery,
never a private input loop.

### mstack — suspended modal sessions (v1.6)

`mstack /push NAME | /pop | /suspend | /resume | /switch NAME | /top | /list |
/depth | /find NAME | /focus N | /alpha PANEL SCRIM | /clear` manages a stack
of suspended modal sessions used for app switching. Push saves the current
panel/scrim state, switch rotates sessions, and `/alpha` adjusts the panel and
backdrop opacity through the ONE transparency model. The stack lives in the
shared modal runtime; no second window manager, no private event loop.

### screen

`screen run <file.frm>` renders one declarative screen from a flat
`KEY=VALUE` file (same shape as `APPS/<APP>.APPINFO`) through the existing
`dialog` / `list` / `ask` / `form` / `menu` / `browse` / `view` / `hexview` /
`image show` verbs — the file declares, the verbs render, results land in
the same variables with the same ERRORLEVEL.
`screen info <file.frm>` describes the screen without showing UI.

```
title=Network setup
type=form
timeout=60
field0=SSID=text:SSID
field1=Password=password:PASS
field2=DHCP=check:DHCP
```

| Key | Meaning |
|-----|---------|
| `type=` | Required: `dialog` `list` `ask` `form` `menu` `browse` `view` `hexview` `image` |
| `title=` | Screen title (required except `menu`; shown by `screen info`, passed to the verb for `dialog`/`list`/`ask`/`form` — `browse`/`view`/`hexview`/`image` keep the verbs' own titles) |
| `timeout=` | Auto-cancel seconds (same `/t:` semantics) |
| `message=` | `dialog` body (required) |
| `buttons=` | `dialog` buttons as `A\|B` (1–2; default `OK`) |
| `items=` | `list`/`menu` entries as `a\|b\|c` (required, up to 32) |
| `var=` | `list`/`ask`/`browse` result variable (`ask` defaults to `ASK_RESULT`, `browse` to `BROWSE_RESULT`) |
| `prompt=` `default=` | `ask` prompt (required) and default text |
| `password=` | `ask` hides input when `1`/`yes`/`true`/`on` |
| `field0..field11=` | `form` fields as `Label=type[:arg]:VAR` (at least one required) |
| `start=` | `browse` initial directory (default: current directory) |
| `file=` | `view`/`hexview`/`image` file to show (required) |
| `raw=` | `view` passes `--raw` (no Markdown render) when `1`/`yes`/`true`/`on` |

`screen flow <file.flow>` runs a **declarative multi-screen flow**: a flat
`KEY=VALUE` navigation graph whose steps point at `.FRM` files, so a screen
chain needs no hand-written `goto` web. `screen info <file.flow>` lists the
steps and rules (a file is a flow when it has a `flow.start=` key).

```
flow.start=welcome
welcome.screen=WELCOME.FRM
welcome.*=menu
menu.screen=MENU.FRM
menu.var=MENUCHOICE
menu.err:1=wifi
menu.err:2=about
menu.*=end
wifi.screen=WIFI.FRM
wifi.*=menu
about.screen=ABOUT.FRM
about.*=menu
```

- Step keys: `<id>.screen=` (the `.FRM`), `<id>.var=` (value source for
  `val:`), and routing `<id>.err:<n>=`, `<id>.val:<text>=`, `<id>.*=`.
- Rules match in file order (first wins); a target is another step, or
  `end`/`exit` (stop; ERRORLEVEL = the last screen's). No match ends the flow.
- Each step prints a muted `flow: <id>` trace. Stops at
  `P4_CONFIG_SCREEN_FLOW_ITER_MAX` transitions (ERRORLEVEL 1), honors `^C`,
  and refuses an ill-formed graph up front (ERRORLEVEL 1). `screen run` on a
  flow refuses and points at `screen flow`.
- ERRORLEVEL: the last screen's (0/1/2/255 per its verb), or 1 on a bad flow.

```bat
screen flow SETUP.FLOW
echo SSID=%SSID% MODE=%MODE%
```

A multi-screen app can also stay hand-rolled in batch: several `screen run`
calls branched with `if errorlevel` / `goto`. Full format reference in
[`batch.md`](batch.md) §13 / §13.1.

### owner

`owner [show]` prints the device owner identity; `owner name|company|phone
<value>` sets one field. Values persist as `OWNER_*` directives in CONFIG.SYS.
ERRORLEVEL 0 ok / 2 usage.

### security

`security [status]` reports lock state, passcode presence, conceal mode,
auto-lock, and boot-lock. Subcommands:

| Subcommand | Meaning |
|------------|---------|
| `conceal show\|mask\|hide` | private-record policy (`hide` skips them entirely) |
| `setpass` | set/replace the passcode (password modal, confirmed twice) |
| `clearpass` | clear the passcode (asks for the current one) |
| `lock` / `unlock` | lock now / unlock with the passcode |
| `autolock <secs\|off>` | auto-lock after idle |
| `bootlock on\|off` | lock the dispatcher at boot |

The passcode is a PBKDF2-SHA256 salted hash stored as hex in CONFIG.SYS
(`SECURITY_PASS_SALT`/`SECURITY_PASS_HASH`); it is never stored or shown in
cleartext. While locked, only `security`/`unlock`/`help`/`cls`/`clear`/
`version`/`about` run; `db /reveal`, `gfind`, and `export` also honor the
lock/conceal policy. Recovery is deleting the `SECURITY_*` lines on the SD card
(or `config factory`).

### browse

`browse [/t:secs] [/v:NAME] [path]` opens a native file browser modal that fills the live transcript region (`P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` 80×25 via `windows_enter_editor_mode`/`windows_refresh_editor_surface`; hardware-tested via serial on COM11) using the shared modal runtime in `components/modal/` (resizes with rotation and keyboard visibility). The browser starts at `[path]` (default: current directory) and shows directories and files with the shell colour scheme. Touch: tap a file to select, tap a directory to enter, Back to go up; USB keyboard: Up/Down + Enter, Backspace to go up, Esc to cancel; serial console: type the 1-based number or `..` / `q` (hardware-tested). With `/v:NAME` the selected path is stored in the `NAME` environment variable (default `BROWSE_RESULT`). `/t:secs` auto-cancels after `secs` seconds if nobody interacts. ERRORLEVEL is `0` on selection, `1` on cancel/Esc/timeout, or `2` for usage errors.

### view

`view [/t:secs] [--raw] <file>` opens a native pager that fills the live transcript region (`P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` 80×25 via `windows_enter_editor_mode`; hardware-tested via serial on COM11) using the shared modal runtime in `components/modal/`. For text, a paginated read-only preview with scrolling: drag on the transcript, Up/Dn buttons, USB keyboard PageUp/PageDown or arrows, mouse wheel (`P4_CONFIG_TRANSCRIPT_SCROLL_STEP` per notch). Shows the file with line numbers and shell colours; keyboard/serial controls match `browse`. `/t:secs` auto-cancels after `secs` seconds. `.md`/`.markdown`/`.mkd` (and `.html`/`.htm`, via the HTML reader) render rendered-plain (markup stripped, tables aligned) unless `--raw` is given. A print export's form feeds show as a visible `page break` rule. **`.bmp`/`.dib` files open the image viewer** (fit-to-screen, `Esc`/`q`/Close) instead of the text pager — this is routed by the central `components/filetype/` registry. ERRORLEVEL is `0` on close (OK), `1` on cancel/Esc/timeout or a bad image, or `2` for usage or missing file. `draw` is TUI-aware when `view` is active.

### hexview

`hexview [/t:secs] <file>` opens a native hex dump viewer that fills the live transcript region (`P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` 80×25 via `windows_enter_editor_mode`; hardware-tested via serial on COM11) using the shared modal runtime in `components/modal/`. Shows the file as 16-byte rows with hex and ASCII columns (e.g. `00000000  48 65 6C 6C 6F ...  |Hello...|`), scrollable with the same drag/keyboard/wheel controls as `view`. `/t:secs` auto-cancels after `secs` seconds. Keyboard/serial controls match `view`/`browse`. ERRORLEVEL is `0` on close, `1` on cancel/Esc/timeout, or `2` for usage or missing file.

### open

`open [/t:secs] [--raw] <file>` does the right thing per file type (central
registry `components/filetype/`): first an `assoc` mapping wins (the mapped
app launches with the file as `%1`; a mapping to a missing app warns and
falls through), then scripts (`.bat`/`.cmd`) open in the editor
as source (never execute — typing the name runs them), Markdown and HTML
(`.html`/`.htm`) render,
**BMP images (`.bmp`/`.dib`) open the image viewer**, everything else views as
text. Batch-callable with the same ERRORLEVELs as `view`/`edit`. `open` is the
batch-file-friendly way to present a file: `if exist README.MD open README.MD`.

### image

`image` is the scriptable BMP entry point; `view`/`open` route images to the
same viewer through the filetype registry.

| Form | Meaning |
|------|---------|
| `image info <file.bmp>` | Print `image: <path> <W>x<H> <bpp>bpp <top-down\|bottom-up> <bytes>` (single machine-parsable line for `for /f`). Accepts 24-bit and 32-bit `BI_RGB`, either orientation, up to `GFX_IMAGE_MAX_W`×`GFX_IMAGE_MAX_H` and `P4_CONFIG_IMAGE_MAX_BYTES`. |
| `image show [/t:secs] [/vga] <file.bmp>` | The fit-to-screen image viewer (same surface as `view`; `P4_CONFIG_IMAGE_VIEWER_FIT`, `Esc`/`q`/Close, `/t:secs` auto-close). `/vga` (v1.7) decodes through the one `imagefile` decoder and quantises through `gfx_vga_blit_rgb565()` into a private 256-colour indexed canvas presented behind the DOS boxed frame — the same shared quantiser/palette as `gfx vga`, with no second decoder. |

ERRORLEVEL: `0` ok, `1` missing/undecodable file, `2` usage. `image info` is
batch-friendly: `for /f "tokens=2" %%a in ('image info PIC.BMP') do ...`.

### json

`json validate <file>` checks JSON structure and reports `invalid: <msg> at
line L col C` (ERRORLEVEL 1) or `json: valid (N bytes)` (ERRORLEVEL 0).
`json pretty <file>` prints 2-space-indented JSON. Limits: 64 KB files,
nesting depth 64, single JSON value per file (trailing data is an error).

### draw — TUI drawing primitives (hardware-verified on COM11)

`draw` composes on the `80×25` TUI cell buffer (`components/tui/tui.c` `tui_draw_box`/`tui_draw_line`/`tui_fill`/`tui_print_at` via `tui_cell_set` `utf8[4]` `components/tui/tui.h`, `tui_flush` recolor `#RRGGBB` per fg run via `ansi_get_palette_color`). It auto-enters TUI (`tui_init` `components/tui/tui.c` → `windows_enter_tui_mode`) when no TUI/modal surface is active; inside a TUI/modal surface it reuses the active buffer. Every primitive clamps to `P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` (`p4minishell_config.h`), coordinates are 1-based DOS style.

| Form | Meaning |
|------|---------|
| `draw box <x> <y> <w> <h> [single\|double\|rounded] [fg] [bg] [title]` | Draw box border at x,y,w,h with style (default `single`) and optional centered title. Honors style via `SH_BOX_*` UTF-8 (`SH_BOX_TL`/`H`/`V` vs `SH_BOX_TL2`/`H2`/`V2` vs `SH_BOX_TLR`/`TRR`/`BLR`/`BRR`) through `tui_cell_set`; nested boxes form the window stack. |
| `draw line <x1> <y1> <x2> <y2> [fg] [bg]` | Draw H/V line (only horizontal `y1==y2` or vertical `x1==x2`). |
| `draw fill <x> <y> <w> <h> <char> [fg] [bg]` | Fill rect at x,y,w,h with `<char>` (required) using current fg/bg. |
| `draw text <x> <y> <text> [fg] [bg]` | Print text at x,y (UTF-8 aware, respects cell `utf8[4]`). |
| `draw run <x> <y> <text> [/fg COLOR] [/bg COLOR]` (v1.6) | Print a coloured text run; colours accept DOS 0-15, CSS names/`#rrggbb`/`rgb()` or 24-bit `0xRRGGBB` and are quantised through the ONE DOS palette. `has_bg` false keeps the default background. |
| `draw sprite <x> <y> <w> <h> [checker\|ramp]` (v1.6) | Stamp a small procedural sprite into the cell grid (foreground only) through the ONE image-to-cell sampler. |
| `draw bar <x> <y> <w> <pct> [fillch] [emptych] [fg] [bg]` | Progress bar `[fill...empty...]` of width w at x,y, pct clamped 0..100 (defaults `#`/`-`). Redraw with a new pct for animations. |
| `draw table <x> <y> <fg> <bg> "h1\|h2\|..." [row "c1\|c2\|..." ...] [/cursor:N] [/sel:a,b,...]` | Bordered table with T-junctions; first row is the header (bold on TUI). Column widths auto-fit content (max 40 each, table must fit 80 cols, max 16 cols × 32 rows). Short rows pad with empty cells; extra cells glue to the last column. `/cursor:N` (1-based data row, header excluded) renders that row bright-white bold; `/sel:a,b` renders those data rows bold (both clip silently out of range). |
| `draw list <x> <y> <w> <h> <file> [fg] [bg] [/top:N] [/cursor:N] [/sel:a,b] [/title:T] [/count:NAME] [/countonly]` | Renders a file's lines in a bordered, selectable panel — the file-manager primitive (`dir /b > file` + `draw list`). `/top` is the 1-based first line shown (scroll), `/cursor` the 1-based highlighted line (bright), `/sel` marks lines with `*`, `/title` sets the box title. `/count:NAME` publishes the total line count to env var `NAME`; `/countonly` does just that and skips drawing (batch's `set /a` echoes and floods, so this is the non-flooding counter). Off-TUI it prints `>`/`*`-marked plain lines. Caps: 256 lines, 96 bytes/line; an empty file returns ERRORLEVEL `1`. Hardware-verified (`apps/tcmd/TCMD.BAT`). |
| `draw clear [screen\|line\|eol\|eos]` | Clear target (default `screen`): whole grid, cursor line, cursor-to-end-of-line, or cursor-to-end-of-screen. Outside TUI emits the matching ANSI sequence (`ESC[2J`/`ESC[2K`/`ESC[0K`/`ESC[0J`). |
| `draw image <file.bmp> <x> <y> <w> <h>` | Render a BMP into the cell grid at x,y spanning w×h cells (1-based). Each cell is an ASCII glyph from a luminance ramp coloured with the nearest DOS palette entry (foreground only — the TUI label has no per-cell background). Auto-enters TUI; reuses the single decoder in `components/gfx` (`gfx_bmp_decode_scaled_565`). The 80×25 16-color model posterizes the image; use `view` for full color. ERRORLEVEL `0`/`1`/`2`. |
| `draw vga <slot 1..4> <x> <y> <w> <h> <file>` (v1.7) | Opt-in 256-colour accent panel: decode a BMP/PNG/JPEG through the one `imagefile` decoder and quantise through `gfx_vga_blit_rgb565()` into a private indexed canvas, then present it as a backdrop behind the DOS boxed frame at x,y spanning w×h cells. `draw vga <slot> clear` frees the slot. The cell grid and its defaults are untouched until this verb is called. |
| `draw window <id> <x> <y> <w> <h> [title]` | Box with window-stack semantics; `<id>` is accepted and ignored. Requires an active TUI (error `1` otherwise). |
| `draw save` / `draw restore` | Save / restore the TUI cursor (`ESC[s` / `ESC[u]` outside TUI). |
| `draw cursor on\|off` | Show / hide the TUI cursor (`ESC[?25h` / `ESC[?25l` outside TUI). |
| `draw alt-screen on\|off` | Enter / leave the TUI alternate screen (`ESC[?1049h` / `ESC[?1049l` outside TUI). |
| `draw close` | Leave TUI mode (`tui_deinit`); error `1` when no TUI is active. Resets `hold`. |
| `draw refresh` | Re-flush the TUI grid; always succeeds (`0`). The frame-closing verb when `hold` is on. |
| `draw hold on\|off` | Frame coalescing for batch animation loops: `on` suppresses the per-verb `tui_flush()` so N verbs cost one LVGL label rebuild; `off` resumes and flushes. `draw close` resets. Always pair with `draw refresh` per frame (`apps/snake/SNAKE.BAT` pattern). |
| `draw fullscreen on\|off` | Global fullscreen: `on` hides header completely via `windows_set_fullscreen(true)`/`header_set_visible(false)` `components/windows/windows.c`; `off` restores header. Header kept visible by default; dynamic keyboard scaling via `windows_notify_keyboard_visibility`. |

Examples (all pass on COM11 serial without abort/watchdog/overlap, header kept unless fullscreen):
```
draw box 2 2 20 8 single MyBox
draw box 4 4 12 4 double Inner
draw box 1 1 80 25 rounded Full
draw line 1 5 80 5 single
draw fill 10 10 5 3 X
draw text 5 5 Hello
draw text 5 6 Hi 15 1
draw bar 5 8 40 65
draw bar 5 8 40 90 # . 10 1
draw table 5 10 15 1 "Name|Score|Level" "Bob|1250|7" "Ada|980|5"
draw table 2 4 7 0 "Name|Size" "A.BAT|2 KiB" /cursor:1 /sel:1
dir /o:gn /b sd:/ > sd:/tmp/_L.txt
draw list 1 4 39 17 sd:/tmp/_L.txt 15 16 /top:1 /cursor:2 /title:/
draw window 1 10 6 30 10 Nested
draw fullscreen on
draw clear
draw clear line
draw cursor off
draw alt-screen on
```
ERRORLEVEL: `0` ok, `1` TUI-only verb without an active TUI, `2` usage.

Shared-display rule: `draw`, `tui` (except read-only `tui status`), mutating
`color`, `locate`, `anchor`, and `gfx` are refused inside `start` background
jobs with `<verb>: not available in background jobs (shared display)` +
ERRORLEVEL `1` (GFXTOOL-style loud refusal, hardware-verified; bare `color`
and `tui status` stay readable from bg). Modal verbs (`dialog`, `list`,
`ask`, `browse`, `view`, `hexview`) refuse the same way via the modal
runtime. Background jobs do compute/files/net; all display stays foreground.

Colors on `draw` verbs are DOS 0-15 when the value is ≤ 16 (`16` = default),
otherwise 24-bit RGB quantized to the nearest DOS color
(`tui_rgb_to_dos` over the CGA table). So `draw text 1 1 Hi 14 1` is yellow
on blue, and `draw box 2 2 20 8 double 0xFFAA00 0x000000 T` maps orange to
the nearest cell color. Only fg renders on the TUI label today (LVGL recolor
has no per-span background); bg is stored per cell and honored off-TUI.
A literal `#` in cell text (e.g. bar `#` fills) is recolor-escaped by
`tui_flush` — it splits colored runs so LVGL never misparses a tag.

### tui — TUI control

| Form | Meaning |
|------|---------|
| `tui status` | Show the transcript rect, the app viewport the grid is resolved against (keyboard reclaimed), cols/rows, fullscreen state, and the bound cell font (`cell font WxH (slot N of M)` or `(unbound)` when no grid is allocated). `grid fit` resolves the same app viewport it prints. The pixel cell is chosen from the committed cell fonts (`components/tui/tui_fonts.c`, generated by `tools/gen_tui_font.py`) to fit that viewport. |
| `tui stats` | Print TUI frame pacing (see below), machine-readable. |
| `tui stats reset` | Clear the TUI frame stats and reset the target frame rate to `P4_CONFIG_TUI_TARGET_FPS`. |
| `tui stats target <fps\|off>` | Set the target frame rate used to count dropped frames. |
| `tui clear` | Clear TUI grid (same as `draw clear`). |
| `tui fullscreen on\|off` | Per-app fullscreen: `on` hides header (`windows_set_fullscreen`), `off` restores; kept visible by default. |
| `tui refresh` | Re-apply transcript rect via `windows_notify_keyboard_visibility` / `windows_refresh_tui_surface` (call after rotation/keyboard). |
| `tui copy` / `tui select clear` | Copy the pointer selection to the shell clipboard, or clear it. On the page, long-press then drag to select; a tap inside the selection copies it. Works in the browser/TUI page and `html`; the editor has its own selection. |
| `tui dump [from] [to] [/a]` | Read-only text dump of the logical page (1-based rows). `/a` (or `attrs`) appends one `NNN@start-end:fg ...` colour-run line per row, so a suite can assert link/heading colouring without pixels. |
| `tui selftest` | Run pure headless checks (palette spec, glyph coverage, metrics) and report per-group PASS/FAIL with location. Safe in background jobs; zero display dependency. Returns ERRORLEVEL 0 on clean, 1 on any failure. |
| `tui frame status\|diff\|flush\|reset` (v1.6) | Inspect/flush/reset the ONE double-buffered cell frame. `status` reports bound grid + presented/working state; `diff` prints the inclusive 1-based dirty rect; `flush` commits the dirty rect to the LVGL label once; `reset` clears the frame. |
| `tui focus <name\|next\|prev>` (v1.6) | Focus a registered widget by name, or step through the focus ring. Uses the existing pane/focus state; no second window manager. |
| `tui layout <row\|column\|grid> <x> <y> <w> <h> <count> [cols] [gap]` (v1.6) | Pure geometry for item rectangles in a row, column or grid; returns the rect for a 0-based item through the shared widget layer. |
| `tui scroll <name> <viewport> <content> [delta]` (v1.6) | Create/step a named scroll region (viewport/content in rows); offsets clamp to `[0, content-viewport]` through ONE scroll core. |
| `tui route <key>` (v1.6) | Route a key stroke through the existing modal chord resolver and workspace event queue; reports the bound label. No private input loop. |

`tui` and `draw fullscreen` both route to `components/tui/tui.c` `tui_enter_fullscreen`/`tui_exit_fullscreen`; `tui` is the per-app alias, `draw fullscreen` is the global batch verb. Screenshot debug: `grab_screenshot.py --port COM11 --out out.png --crop-transcript` + `capture_tui.py` crops to transcript rect for pixel-perfect verification.

### wig — declarative widget layer (foreground only)

| Form | Meaning |
|------|---------|
| `wig /panel NAME X Y W H [/title T]` | Declare a panel widget (bordered box). |
| `wig /text NAME X Y TEXT` | Declare a text widget showing TEXT. |
| `wig /gauge NAME X Y W /max N` | Declare a gauge (progress bar) with max value N. |
| `wig /button NAME X Y W LABEL /on LABEL` | Declare a button; `/on` binds a batch label. |
| `wig /list NAME X Y W /sel VAR` | Declare a list widget; `/sel` reads selection from env VAR. |
| `wig /clear NAME` | Remove a widget. |
| `wig /render` | Force flush of all widgets to the TUI. |

Widgets are declarative records stored in a fixed-capacity table (`P4_CONFIG_WS_WIDGET_MAX`). The TUI reads the table and renders; widgets write user intent back into a slot or fire a label. All coordinates are 1-based on the 80x25 grid.

### pane — pane stack management (foreground only)

| Form | Meaning |
|------|---------|
| `pane /add NAME X Y W H [/title T]` | Add a named pane at grid rect. |
| `pane /split NAME /h` | Split pane horizontally (top/bottom). |
| `pane /split NAME /v` | Split pane vertically (left/right). |
| `pane /focus NAME` | Set focus to pane NAME. |
| `pane /cycle` | Advance focus to next visible pane (wraps). |
| `pane /hide NAME` | Hide pane (skips render and focus). |
| `pane /close NAME` | Remove pane from stack. |
| `pane /list` | List all pane names. |

Panes are named regions with their own scrollback, border, and title. The focus ring highlights the focused pane. Batch code can query and change focus. All coordinates are 1-based on the 80x25 grid.

### hud — HUD status cells (foreground only)

| Form | Meaning |
|------|---------|
| `hud /add NAME TEXT [/right]` | Add a HUD cell showing TEXT. `/right` right-aligns. |
| `hud /refresh MS` | Set refresh cadence in ms (0 = manual only). |
| `hud /flash NAME N` | Flash cell NAME for N refreshes (transient emphasis). |
| `hud /del NAME` | Remove a HUD cell. |

HUD cells are rendered in a reserved band (row 1) with diff-based redraw — only changed cells are flushed. The HUD is the natural place for transient alerts and live status from named variables.

### key — key bindings and synthetic input

| Form | Meaning |
|------|---------|
| `key /bind KEY LABEL` | Bind a key (F1..F12, CTRL+R, etc.) to a batch label. |
| `key /unbind KEY` | Remove a key binding. |
| `key /inject TEXT` | Inject synthetic input into the shell input stream. |
| `key /mode raw` | Set input mode to raw. |
| `key /mode line` | Set input mode to line (default). |
| `key /mode passthrough` | Set input mode to passthrough. |
| `key /list` | List all key bindings. |

`/inject` makes scripted demos and self-tests possible. Key bindings fire batch labels when the key is pressed.

### tap — touch hotspot binding (foreground only)

| Form | Meaning |
|------|---------|
| `tap /on X Y W H LABEL` | Register a touch hotspot rect mapped to a batch label. |
| `tap /off X Y` | Remove hotspots at (X,Y). |
| `tap /clear` | Clear all hotspots. |
| `tap /list` | Count active hotspots. |

Rectangles are (x, y, w, h) in 1-based grid coordinates. Overlaps resolve to the most recently added (topmost). `wig /button` and `tap /on` coexist with a documented priority rule.

### event — script-visible event multiplexer

| Form | Meaning |
|------|---------|
| `event /wait MS` | Block up to MS milliseconds for an event. ERRORLEVEL 1 on timeout. |
| `event /type IDX` | Get event type at index (key, tap, timer, serial, resize). |
| `event /field IDX FIELD` | Copy event payload to env var FIELD. |
| `event /dispatch` | Run bound handlers for all queued events without blocking. |
| `event /post TYPE PAYLOAD` | Enqueue a synthetic event. |
| `event /clear` | Clear the event queue. |
| `event /count` | Count queued events. |

Events are typed records (key, tap, timer, serial, resize) that scripts can block on with a timeout or dispatch non-blockingly. `while` + `event /wait` replaces polling.

### trace — on-screen diagnostics

| Form | Meaning |
|------|---------|
| `trace /on` | Enable trace output. |
| `trace /off` | Disable trace output. |
| `trace /level none` | Set trace level to none. |
| `trace /level warn` | Set trace level to warn. |
| `trace /level info` | Set trace level to info. |
| `trace /level debug` | Set trace level to debug. |
| `trace /status` | Show trace state. |

Trace turns the TUI into its own debugger — valuable when the serial bridge is busy.

### prompt — enhanced line input

| Form | Meaning |
|------|---------|
| `prompt /text TEXT /var NAME` | Show TEXT as prompt, read line into NAME. |
| `prompt /mask /var NAME` | Read masked input (password) into NAME. |
| `prompt /timeout N /var NAME` | Read line with N ms timeout into NAME. |

Superset of `ask`/`set /p`: default value, masking, timeout, and history reuse.

### mode — mode stack management

| Form | Meaning |
|------|---------|
| `mode /push NAME [/type T] [/map M]` | Push a typed frame with optional keymap. |
| `mode /pop` | Pop the top frame (runs leave guard). |
| `mode /switch NAME` | Pop to a named frame, or push if absent. |
| `mode /top` | Print the top frame name, type, depth. |
| `mode /list` | List all frames on the stack. |
| `mode /count` | Print the frame count. |
| `mode /drop TYPE` | Drop all frames of a given type. |
| `mode /timeout MS` | Set the chord pending timeout. |

Frame types: `normal`, `insert`, `dialog`, `palette`, `macro`. A dialog frame
captures all input; Esc pops it and runs guards. The stack is fixed-depth
(`P4_CONFIG_MODAL_MAX_FRAMES`).

### mbind — per-mode chord bindings

| Form | Meaning |
|------|---------|
| `mbind /map NAME CHORD LABEL` | Bind a chord to a label in map NAME. |
| `mbind /unbind NAME CHORD` | Remove a chord binding. |
| `mbind /leader KEY` | Set the leader key (single char). |
| `mbind /list NAME` | List all bindings in a map. |

Multi-stroke chords are space-separated keys (e.g. `gg`, `leader f`). Chords
resolve longest-match-wins with a timeout. The `m` prefix distinguishes this
from the existing `bind` F-key verb.

### mcmd — named commands

| Form | Meaning |
|------|---------|
| `mcmd /def NAME LABEL [/doc D]` | Define a named command. |
| `mcmd /list` | List all commands. |
| `mcmd /run NAME` | Execute a named command. |
| `mcmd /undef NAME` | Remove a command definition. |

Commands are the unit `mbind`, `palette`, and `mmacro` all target, so a chord
and a typed name reach the same label.

### mdialog — nested blocking dialogs with return values

| Form | Meaning |
|------|---------|
| `mdialog /confirm TEXT [/var V]` | Push a confirm dialog; returns 1/0. |
| `mdialog /input TEXT [/default D] [/var V]` | Push an input dialog. |
| `mdialog /result V` | Copy the last dialog result to V. |

Nested dialogs stack visually as panes and unwind cleanly on cancel. The `m`
prefix distinguishes this from the existing `dialog` modal surface verb.

### guard — transition hooks

| Form | Meaning |
|------|---------|
| `guard /on enter\|leave TYPE LABEL` | Register a guard hook. |
| `guard /off enter\|leave TYPE` | Clear a guard hook. |
| `guard /list` | List all guards. |

A guard is a batch label that runs on mode transition. Non-zero errorlevel
veto cancels the transition (leaves the stack untouched).

### scope — mode-scoped variable bags

| Form | Meaning |
|------|---------|
| `scope /save MODE VAR [VAR ...]` | Snapshot named env vars for a mode. |
| `scope /restore MODE` | Restore saved values. |
| `scope /list MODE` | List scope variables. |
| `scope /clear MODE` | Clear a scope bag. |

Backed by the 64-slot pool; scope tracks its own footprint and errors rather
than evicting a neighbour.

### palette — command palette

| Form | Meaning |
|------|---------|
| `palette /open` | Push a palette frame. |
| `palette /close` | Pop the palette frame. |
| `palette /source NAME` | Set the command source. |

### mmacro — event macro record/replay

| Form | Meaning |
|------|---------|
| `mmacro /record NAME` | Start recording events into a named slot. |
| `mmacro /stop` | Stop recording. |
| `mmacro /replay NAME [N]` | Replay a macro N times (default 1). |
| `mmacro /list` | List recorded macros. |

Recording captures the event stream into a fixed-size array; replay injects
it back through the same execution path.

### pending — chord buffer inspection

| Form | Meaning |
|------|---------|
| `pending /get` | Print the pending chord prefix. |
| `pending /clear` | Clear the pending buffer. |
| `pending /timeout MS` | Set the chord timeout. |

### mstatus — per-mode statusline

| Form | Meaning |
|------|---------|
| `mstatus /set TYPE FORMAT` | Set the statusline format for a frame type. |
| `mstatus /render` | Render the current statusline. |

### repeat — repeat count prefix

| Form | Meaning |
|------|---------|
| `repeat /last [N]` | Repeat the last command N times. |
| `repeat /set N` | Set a count prefix. |
| `repeat /clear` | Clear the repeat count. |

### cancel — unwind modal state

| Form | Meaning |
|------|---------|
| `cancel` | Pop one frame (runs guards). |
| `cancel /to NAME` | Unwind until a named mode. |
| `cancel /all` | Unwind all frames. |
| `cancel /code N` | Unwind all with errorlevel N. |

### buffer — modal text buffer

| Form | Meaning |
|------|---------|
| `buffer /open NAME` | Open a named text buffer. |
| `buffer /close NAME` | Close a buffer. |
| `buffer /list` | List open buffers. |
| `buffer /mode NAME MODE` | Set buffer mode (normal/insert/visual). |

### gfx — pixel canvas for batch games (hardware-verified on COM3)

`gfx` owns one RGB565 canvas (`components/gfx/gfx.c` pure raster, PSRAM
buffer, max 320×240 = 150 KB) shown as an `lv_canvas` in the transcript
region. Raster verbs mutate the buffer; nothing reaches the display until
`gfx show`, so animations compose flicker-free. Every op clips (out-of-bounds
pixels are ignored, never an error).

| Form | Meaning |
|------|---------|
| `gfx init <w> <h>` | Allocate w×h canvas (1..320 × 1..240) and show it, scaled uniformly to **fit (contain) and centre** in the live transcript region (the on-screen keyboard is hidden while the app owns it and restored on close); re-fits on keyboard/orientation changes. Refused when TUI is active (`draw close` first) or inside a `start` background job (shared display, same rule as modal verbs). |
| `gfx close` | Delete the canvas, restore the transcript. |
| `gfx status` | Show canvas dims + PSRAM bytes, or "no canvas open". |
| `gfx stats` | Print canvas frame pacing (see below), machine-readable. |
| `gfx stats reset` | Clear the frame stats and reset the target frame rate to 30 fps. |
| `gfx stats target <fps\|off>` | Set the target frame rate used to count dropped frames. |
| `gfx clear [color]` | Fill the canvas (default black). |
| `gfx pixel <x> <y> <color>` | Plot one pixel. |
| `gfx line <x1> <y1> <x2> <y2> <color>` | Bresenham line. |
| `gfx rect <x> <y> <w> <h> <color> [fill]` | Rectangle outline, or filled with `fill`. |
| `gfx circle <x> <y> <r> <color> [fill]` | Midpoint circle outline (`r=0` plots one pixel), or filled disc with `fill`. |
| `gfx lineaa <x1> <y1> <x2> <y2> <color>` (v1.6) | Coverage anti-aliased line (smooth 1px stroke). |
| `gfx circleaa <cx> <cy> <r> <color>` (v1.6) | Coverage anti-aliased 1px circle outline. |
| `gfx rectaa <x> <y> <w> <h> <color>` (v1.6) | Coverage anti-aliased 1px rectangle outline. |
| `gfx gradient <x> <y> <w> <h> <color0> <color1> [h\|v]` (v1.6) | Linear gradient fill (default horizontal; `v` = vertical) with exact RGB565 endpoints. |
| `gfx hline <x> <y> <w> <color>` | Filled horizontal span (clipped in one call). |
| `gfx vline <x> <y> <h> <color>` | Filled vertical span (clipped). |
| `gfx triangle <x1> <y1> <x2> <y2> <x3> <y3> <color> [fill]` | Triangle outline, or edge-function filled interior with `fill` (degenerate triangles fall back to the outline). |
| `gfx ellipse <cx> <cy> <rx> <ry> <color> [fill]` | Axis-aligned ellipse outline, or filled disc with `fill` (`rx`/`ry` 0 degenerates to a line/pixel). |
| `gfx polygon <color> <fill\|line> <x1> <y1> <x2> <y2> ...` | Closed polygon: `line` outline, or even-odd scanline `fill` (handles concave shapes); at least 3 vertices, at most `GFX_POLY_MAX_PTS` (64). |
| `gfx fill <x> <y> <color>` | 4-way flood fill of the seed pixel's connected color (bounded by the canvas); prints `gfx: filled <n> pixel(s)`. |
| `gfx text [/bg:<color>] [/scale:<n>] <x> <y> <color> <text...>` | Draw 8×8 CP437 text (all remaining words are joined with spaces). When `P4_CONFIG_GFX_FONT_EXTENDED=1` (default), the full CP437 range 0x00-0xFF renders: printable ASCII (0x20-0x7E), box-drawing (0xB3, 0xC9, 0xBB, etc.), accented letters (0x80-0x9F), and symbols (0xB1, 0xF1, 0xF7). Control chars (0x00-0x1F, 0x7F) render as empty. When disabled, only ASCII 0x20-0x7E renders. `/scale:1..16` integer pixel multiplier, `/bg:<color>` fills the glyph cells (else transparent). |
| `gfx show` | Push the buffer to the display. |
| `gfx image [/smooth] <path> [x y [w h]]` | Decode a 24/32-bit `BI_RGB` BMP (either orientation) straight to the target rect and blit it onto the canvas. Defaults to native size aspect-fit to the canvas at 0,0. `/smooth` (v1.7) routes the scaled blit through the one bilinear sampler. Reuses the shared decoder; ERRORLEVEL `1` on a bad file, `2` usage. |
| `gfx load <slot 0..7> <path>` | Ingest a 24/32-bit uncompressed BMP (`BI_RGB`, the exact format `screenshot <file>` writes, at most 64×64) into a sprite slot (PSRAM). Rejects other bit depths, RLE, and oversize art with ERRORLEVEL `1`. |
| `gfx blit <slot> <x> <y> [transparent]` | Stamp a sprite onto the canvas (clipped; needs `gfx show`). Optional transparent color skips matching pixels. ERRORLEVEL `1` when the slot is empty. |
| `gfx blitmany <slot> [/s:N] [/r:deg] [/a:<cols>,<cw>,<ch>] [/smooth] <x1> <y1> [<x2> <y2> ...] [transparent]` | Stamp one sprite at up to `P4_CONFIG_GFX_BLITMANY_MAX` (64) positions in a single command — a whole formation per line for batch games. `/s:1..4` upscales every stamp, `/r:0|90|180|270` rotates clockwise first (refused when the transformed sprite exceeds the canvas). `/a:<cols>,<cw>,<ch>` (v1.6) treats the slot as a sprite sheet and each x/y pair as an atlas cell index; it cannot be combined with `/r:`. `/smooth` (v1.7) routes a scaled `/s:` stamp through the one bilinear sampler instead of nearest-neighbour. A trailing odd token is the transparent color (same as `blit`). |
| `gfx composite <slot> <x> <y> <alpha 0..256> [transparent]` (v1.6) | Alpha-blend a loaded sprite slot onto the canvas as a translucent layer; an optional transparent colour key skips matching source pixels. |
| `gfx gradientstops <x> <y> <w> <h> <h\|v> <n> <color0> <stop0> ...` (v1.7) | Multi-stop RGB gradient (1..8 stops) for high-colour art such as a sky. Colours are RGB888 words, stops are ascending positions in `0..256`, and the fill is painted through the one span raster path. |
| `gfx compositeq <slot> <x> <y> <alpha 0..1024>` (v1.7) | Q10 alpha layer: the same composite blend with 10-bit alpha (0..1024) for smoother translucency than `composite`'s 0..256. |
| `gfx dither <slot> <cols> <rows>` (v1.7) | Ordered-dither the sprite's top-left `cols`×`rows` region into the ONE DOS palette and print the index grid (plus a `unique=` count). The same pure `gfx_dither_to_dos()` core a cell overlay uses, made visible and headless-testable. |
| `gfx tile create|set|draw|free|list ...` | Named tile maps over a loaded sprite sheet: `create <map> <name> <sheet> <cols> <rows> <cw> <ch> [/t:<color>] [/z:<layer>]`, `set <map> <col> <row> <idx> [/f:<h\|v\|r\|->]` (flip/rotate), `draw <x> <y> [map ...]` (no maps draws all by z), `free <map>`, `list`. |
| `gfx particles seed|emit|step|draw|clear ...` | Deterministic bounded particle emitter: `seed <uint32>`, `emit <n> <x> <y> [spread] [color]`, `step [ticks 1..64]`, `draw [x] [y]`, `clear`. |
| `gfx layer bind|dirty|present|visible ...` | Alpha sprite layers composed through the one path: `bind <layer> <sheet> <name> <x> <y> <alpha 0..256> [/z:<n>]`, `dirty <layer> [x y w h]`, `present [all\|<layer>]`, `visible <layer> <on\|off>`. |
| `gfx free <slot>` | Release one sprite slot. |
| `gfx slots` | List live slots as `gfx.slot: <n> <w>x<h>` (batch `for /f`-friendly). |
| `gfx save <path>` | Write the canvas as a 24-bit BMP (same layout `screenshot <file>` produces: shared `screenshot_write_bmp_headers`, guarded SD session, free-space precheck, partial removed on failure). |

**Frame pacing metrics.** `gfx show` and `tui_flush` are the two present
points; each records a timestamp into the pure `gfx_frame_stats_t` core
(`components/gfx/gfx.c`, unit-tested). `gfx stats` / `tui stats` print one
integer-only machine-readable line (newlib-nano has no `printf` float):

```
gfx stats: frames=150 min_us=27862 avg_us=33333 max_us=41000 jitter_us=1800 dropped=1 fps10=300 target_fps=30
tui stats: frames=42 min_us=1238 avg_us=23809 max_us=70123 jitter_us=9000 dropped=0 fps10=420 target_fps=30
```

`frames` counts measured intervals; `jitter_us` is their standard deviation;
`dropped` counts intervals over 150% of `target_us`; `fps10` is the average
rate ×10. `tools/p4test/perf.py:parse_perf_report` parses this into a
`FrameStats` (with a 0..100 smoothness score) and the perf suite asserts on it.

Sprite bank: 8 slots × max 64×64 RGB565 (8 KB each, 64 KB worst case —
SNES-class 16-bit assets; `GFX_SPR_SLOTS`/`GFX_SPR_MAX` in
`components/gfx/gfx.h`). `gfx close` frees the canvas and all sprites, so
sessions never leak PSRAM. Sample art: `apps/push_assets.py` generates
`SHIP.BMP` (48×48) + `BALL.BMP` (16×16) with PIL (no binary blobs in the
repo) and pushes them with CRC manifests, plus `PHOTO.BMP` (96×64) used by the
`picture` reference app (`apps/pics/PICS.BAT`: `view`, `draw image`, `gfx
image`, `image info`). Generic image caps: `GFX_IMAGE_MAX_W/H`
(`components/gfx/gfx.h`) and `P4_CONFIG_IMAGE_MAX_BYTES`. PNG/JPEG decode
(`components/imgdec`, LodePNG/TJpgDec) is capped by
`P4_CONFIG_IMGDEC_MAX_W/H`: a larger image probes as `IMGDEC_FMT_UNKNOWN`, so
the browser falls back to alt text and `image`/`gfx image` report "malformed or
exceeds the decode cap" instead of allocating a huge buffer.

Colors are DOS 0-15 from the CGA table (`tui_dos_color_rgb`, so pixel colors
match TUI cell colors), `16` = black, anything larger is 24-bit RGB hex used
at full RGB565 precision (no quantization — unlike `draw`). Reference apps:
`apps/gfxdemo/GFXTOOL.BAT` (the migrated `-DEMO-BOUNCE` leg: batch `set /a`
ball physics, 240-frame killable loop at ~30 fps, final-frame
`screenshot BOUNCE.BMP` after the loop — the render loop itself never blocks on
I/O; run `launch gfxtool`) — the same workbench also covers every toolkit
primitive plus scaled text and saves `GFXTOOL.BMP`.

The toolkit's text verb uses the built-in 8×8 ASCII font in
`components/gfx/gfx_font.c` (glyphs 0x20..0x7E, generated by
`tools/gen_gfx_font.py` from the public-domain unscii-8 TTF bundled with
LVGL; committed, no runtime font dependency). Advance is
`strlen(text) * 8 * scale` (`gfx_text_width`). The raster primitives are pure
buffer math (no LVGL) and unit-tested in `test/main/test_gfx.c`.

ERRORLEVEL: `0` ok (clipped pixels included), `1` no canvas / already open /
TUI active / background job / no memory / empty slot / unreadable or non-24/32-bit
BMP, `2` usage / bad slot / invalid path.

#### gfx vga — indexed 320x200 Mode 13h canvas (v1.7.0)

`gfx vga` exposes a classic 320x200, 8-bits-per-pixel indexed canvas **inside
the one RGB565 `gfx_surface_t`**: VRAM holds 64,000 palette indices (one byte
per pixel) and a 256-entry RGB888 palette expands those indices into the same
`px` raster the existing presenter already displays. There is no second
surface struct, no LVGL I8 canvas, no second quantiser and no second raster
path — `gfx vga image` routes through the same nearest-colour/Bayer dither
core as `gfx dither`, generalised to 256 entries (ADR-16/17). Every verb
still clips: out-of-bounds pixels are ignored, never an error. The default
RGB565 verbs are unchanged and byte-identical.

| Form | Meaning |
|------|---------|
| `gfx vga init` | Open the indexed canvas: allocate a 320x200 RGB565 surface plus 64 KB PSRAM VRAM, seed palette 0-15 from the one CGA table (`ansi_cga_color`) and 16-255 from the one xterm-256 cube/gray ramp, then show it like `gfx init`. Idempotent — a previous VRAM/surface is freed first. Refused when a canvas is already open, TUI is active, or in a background job. |
| `gfx vga close` | Tear down the indexed canvas and restore the transcript (same teardown as `gfx close`). |
| `gfx vga palette <idx 0..255> <rrggbb>` | Set one RGB888 palette entry. Forces a full palette expansion and a whole-canvas invalidation on the next present, because a pixel shadow diff cannot detect a palette-only edit. `rrggbb` is hex (an optional `0x` prefix is accepted). |
| `gfx vga pixel <x> <y> <idx 0..255>` | Plot one palette index. |
| `gfx vga fill <x> <y> <w> <h> <idx 0..255>` | Filled rectangle of one palette index (clipped). |
| `gfx vga image <slot 0..7> <x> <y>` | Quantise a loaded RGB565 sprite slot into the indexed canvas through the one dither core. |
| `gfx vga present` | Present with the same shadow diff and vsync-staged path as `gfx show` (a palette change forces the full-canvas path once). |
| `gfx vga scale` | Print the largest integer scale (1..3) at which 320x200 fits `BOARD_CFG_LCD_WIDTH` x `BOARD_CFG_LCD_HEIGHT` for the active board. |
| `gfx vga stats` | Print mode, geometry, VRAM bytes, palette entry count and board scale. |
| `gfx vga vsync on\|off` | Toggle direct panel expansion in the vsync hook (default on). With `off`, presents go through the normal staged path. |
| `gfx vga dirty [x y w h]` | Mark a clipped dirty rect for the next present (zero args forces a full frame). |
| `gfx vga column <x> <y> <h> <idx>` | Write one palette-index column through the one raster path. |

The public C API lives in `components/gfx/gfx.h` (`gfx_vga_init/close`,
`gfx_vga_default_palette`, `gfx_vga_palette_set/refresh`,
`gfx_vga_pixel/fill/blit_rgb565`, `gfx_vga_scale_for_board` and the read-only
`gfx_vga_vram`/`gfx_vga_palette` accessors used by host gates). An app may call
`gfx_vga_init(gfx_canvas_surface())` to convert the shared canvas, draw with
the indexed helpers and present with `gfx show`; the gfx session owns teardown
(`gfx close` / `gfx vga close` release VRAM exactly once). ERRORLEVEL: `0` ok,
`1` no indexed canvas / already open / TUI active / background job / empty
slot / no memory, `2` usage / bad index / bad slot.

### gfx3d — fixed-point 3D engine on the one gfx surface (v1.6)

`gfx3d` is a minimal 3D engine whose math is Q16 fixed-point and whose every
pixel goes through the ONE `gfx_surface` raster path and the one DOS palette
(`components/gfx3d/`, verb glue in `components/command/engine3d_commands.c`).
It draws into the open `gfx` canvas — call `gfx show` to present. Coordinates
are integers in world units. All subverbs set ERRORLEVEL `0` ok / `1` state
failure / `2` usage; `init`/`mesh`/`draw` are foreground-only (same
shared-display refusal as `gfx`).

| Form | Meaning |
|------|---------|
| `gfx3d init` | Allocate the engine context in PSRAM (refused when already open). |
| `gfx3d close` | Tear down the engine and its meshes. |
| `gfx3d status` | Print `ready`, mode, cull flag, mesh count, near/far and shade bytes. |
| `gfx3d stats` | Print verts/tris/clipped/culled/drawn/overflow/last-depth counters. |
| `gfx3d camera <ex ey ez tx ty tz ux uy uz>` | Set the eye, target and up vectors. |
| `gfx3d project <fovy> <aspect_n> <aspect_d> <near> <far>` | Set the perspective projection (aspect as a numerator/denominator pair). |
| `gfx3d mesh <name> <color 0..15> <nv> <x y z ...> <nf> <i j k ...>` | Define a named mesh: `nv` vertices (3..`GFX3D_MAX_MESH_VERTS`) then `nf` triangular faces (1..`GFX3D_MAX_MESH_FACES`) as vertex indices. |
| `gfx3d draw <name> [/vga]` | Draw one mesh with the current model/camera/projection, back-face culling and depth sort. `/vga` (v1.7) shades through the 256-colour indexed ramp instead of the 16-colour DOS palette. |
| `gfx3d rotate <x\|y\|z> <degrees>` | Rotate the model matrix about one axis. |
| `gfx3d translate <x y z>` | Translate the model matrix. |
| `gfx3d scale <x y z>` | Scale the model matrix. |
| `gfx3d identity` | Reset the model matrix to identity. |
| `gfx3d light <x y z> [ambient 0..256]` | Set the directional light and ambient term (default 256). |
| `gfx3d mode <solid\|wire> [cull\|nocull]` | Choose filled or wireframe rendering and toggle back-face culling (default `solid cull`). |
| `gfx3d clear [color]` | Clear the canvas (optionally to a DOS colour). |
| `gfx3d vga on\|off` | Opt in to 256-colour shading (query with bare `gfx3d vga`). Only changes while no engine is open, so the injected shade ramp is never built from a stale palette. |

The engine owns no rasterizer, palette or second surface: `gfx3d_init()` takes
the same `gfx_surface_t` the rest of `gfx` uses, and `gfx3d_draw()` feeds the one
`gfx_surface_*` span/fill path. The host gate (`tools/host_engine3d_gate.py`)
compiles the real Q16 core and checks camera/projection, back-face cull, depth
sort and the single raster path.

### plot — world-coordinate graphs, charts, drawings (hardware-verified on COM3)

`plot` is the calculator's graph mode: a thin coordinate layer that renders
math onto the `gfx` pixel canvas (default) or the TUI cell grid
(`plot tui on`). One shared viewport (`xmin..xmax`, `ymin..ymax`, y up) maps
to either target (`components/gfx/gfx_view.c`, pure + unit-tested). Function
sampling evaluates `calc` expressions (`y=f(X)`, `r=f(T)`, `x/y=f(T)`), so the
full `calc` function set, `PI`, and variables work; trig follows the current
`calc` angle mode (`calc /rad` for radian plots). Canvas plots never
auto-show — compose several verbs, then one `gfx show`. Foreground only
(same shared-display refusal as `gfx`/`draw`), except `plot status` (read-only)
and `plot table` (text output, background-safe).

| Form | Meaning |
|------|---------|
| `plot tui on\|off` | Select the render target: TUI cells (`on`, auto-enters TUI like `draw`) or the `gfx` canvas (`off`, needs `gfx init`). |
| `plot window <xmin> <xmax> <ymin> <ymax> [/rect:x:y:w:h]` | Set the world window (canvas rect is 0-based pixels, TUI rect 1-based cells; default is the full surface). |
| `plot auto [func <expr> \| data <file> \| bar <src>] [<xmin> <xmax>]` | Fit the y-range to a source (bare form refits the last plotted source); prints the fitted window. |
| `plot axes [color] [/grid] [/ticks:N]` | Axes at the origin (or window edges) with nice-step ticks + labels; `/grid` adds full grid lines. |
| `plot func <expr> [color] [/samples:N] [/auto]` | Sample `y=f(X)` across the window as a clipped polyline (default samples = view width, cap `P4_CONFIG_PLOT_SAMPLES`); breaks across asymptotes/non-finite. |
| `plot polar <expr> [color] [/samples:N] [/auto]` | `r=f(T)`, T in 0..360 degrees. |
| `plot para <xexpr> <yexpr> [color] [/samples:N] [/auto]` | Parametric curve, T in 0..360 degrees. |
| `plot data <file> [color] [/dots] [/auto]` | `x,y` (comma/space) per line (`#`/`;` comments skipped, cap `P4_CONFIG_PLOT_MAX_POINTS`): polyline, or scatter with `/dots`. |
| `plot bar <file\|v1,v2,..> [color] [/auto]` | Bar chart from one value per line or an inline comma list (baseline at y=0 when in range). |
| `plot table <expr> /from:<a> /to:<b> /step:<s>` | Calculator TABLE listing: `plot.table: <x> <y>` rows (cap `P4_CONFIG_PLOT_MAX_POINTS`). |
| `plot line <x1> <y1> <x2> <y2> [color]` | World-coordinate segment (exact Cohen–Sutherland clip). |
| `plot point <x> <y> [color]` | World-coordinate dot. |
| `plot clear [color]` | Wipe the active surface (canvas fill / whole TUI grid). |
| `plot status` | Target, window, canvas/TUI state, angle mode. |

Sampling binds `X`/`T` through the environment and restores the prior value
afterwards. Multi-word expressions must be quoted (`plot func "x^2 + 1"`;
`^ & | < >` are shell operators). Reference app: `apps/gfxdemo/GFXTOOL.BAT`
(the migrated `-DEMO-PLOT` leg: axes+grid, sin/cos, world line; run
`launch gfxtool`). ERRORLEVEL: `0` ok,
`1` no canvas / background job / domain (no finite values) / unreadable file
/ nothing to fit, `2` usage.

### crc32, asset — file checksums and asset manifests (hardware-verified on COM3)

`crc32 <path>` streams a file through the firmware's single CRC-32 primitive
(`shell_crc32_update`, shared with `receive` transfer verification) and prints
`crc32: <resolved> <HEX>` (zlib parity, verified against host `zlib.crc32`).
ERRORLEVEL `0` ok / `1` unreadable / `2` usage.

`asset check|list <app>` verifies/lists `APPS/<APP>.ASSETS`, a text manifest of
`path=HEXCRC` lines (`#`/`;` comments and blanks skipped, 16 KB cap). `list`
prints `asset: <path> <HEX>` per entry; `check` prints `MISSING`/`MISMATCH`
lines and ends `asset: OK n/m ok` (ERRORLEVEL `0`) or `asset: FAIL n/m ok`
(ERRORLEVEL `1`). Manifests are generated host-side by `apps/push_assets.py`
(PIL sprites + `zlib`, same receive/CRC push path as everything else) and
verified on-device — the whole reference set (`SPR`, `GFXTOOL`, `SNAKE`,
`TCMD`, `ELITE`, `ADVENT`, `NOTES`, `MOOD`) checks `OK`. App names are
`[A-Za-z0-9_-]+`; manifest paths must be SD-relative (no `..`, no leading
`/`). ERRORLEVEL `2` on usage/bad name; an empty manifest prints
`asset: manifest empty (nothing to check)` and returns ERRORLEVEL `1`.

### pkg — packaged SD applications (B1, hardware-verified on COM3)

A *package* is an app shipped as a self-contained, CRC-checked bundle.
Installing it is a verify-then-copy; removing it is a trash (undelete-able)
delete, so `undelete` can recover an uninstalled payload.

- **Installed side** (`sd:/APPS/`): `<APP>.APPINFO` (metadata: `title=`,
  `description=`, `version=`, plus `type=` — `batch` when absent, `hybrid`, or
  `native`, with `abi=`/`arch=`/`entry=`, see [`ABI.md`](ABI.md)) and
  `<APP>.ASSETS` (the `path=HEXCRC` manifest, optionally with one
  `SIGN=<128 hex>` line — the same format and checker as `asset`).
- **Bundle side** (`sd:/PKGS/<APP>/`): `<APP>.ASSETS` (manifest),
  `<APP>.APPINFO` (metadata), and payload files at their install-relative
  paths. A root payload `FOO.BAT` installs to `sd:/FOO.BAT`; a payload
  `sub/x` installs to `sd:/sub/x`. A bundle may also arrive as a single-file
  `sd:/PKGS/<APP>.PKG` ZIP archive whose entries mirror that layout (the
  leading `<APP>/` is optional); `pkg install` unpacks it through the ONE ZIP
  reader and then runs the ordinary directory flow, and `pkg unpack` does only
  the unpack. Bundles are built host-side by `apps/push_pkgs.py` (add
  `--sign NAME.priv.pem` to sign every manifest) or `tools/make_pkg.py` (which
  writes the `.PKG` archive).

| Command | Description |
|---------|-------------|
| `pkg list` | One line per installed app: `APP  title  vVERSION  N file(s)` (` [native]`/` [hybrid]` suffix) |
| `pkg info <app>` | Title/description/version/type (+abi), a `signed:` line, plus each manifest entry as `ok`/`MISSING`/`BAD` |
| `pkg verify <app>` | CRC-check the installed manifest and report its signature verdict (`pkg: OK n/m ok`) |
| `pkg check` | Run the verify check over every installed app and summarise `pkg: n/m package(s) ok` |
| `pkg install <app> [/signed] [/force]` | Two-pass copy of `PKGS/<app>/` (or the `PKGS/<app>.PKG` archive, which is unpacked first): version/dependency gates, then pass 1 verifies CRCs **and** the signature, pass 2 stages backups and installs each file atomically (temp + rename), then the APPINFO and manifest into `APPS/` |
| `pkg unpack <app>` | Unpack `PKGS/<app>.PKG` into `PKGS/<app>/` only (no install) |
| `pkg scan [dir]` | List `.PKG` archives and bundle directories in `dir` (default `PKGS/`) |
| `pkg remove <app>` | Trash every manifest payload plus `<APP>.APPINFO` and `<APP>.ASSETS`; app data is KEPT with a `pkg purge` hint |
| `pkg purge <app>` | `pkg remove` plus app-data cleanup (`data=` entries + `APPS/<APP>.INI`) |
| `pkg outdated` | Installed apps whose staged `PKGS/` bundle is newer (`UPDATE <app> <old> -> <new>`) |
| `pkg key show \| install <file> \| clear` | Manage the trusted ECDSA P-256 public key (`p4sign` NVS store) |

`pkg install` aborts without touching installed files if the bundle needs a
newer firmware (`min_fw=`, always enforced), a `requires=APP>=ver` or
`services=` dependency is missing or too old, the install would be a downgrade
(without `/force`; `/force` skips the downgrade guard only), any bundle
payload is missing or
corrupt (`pkg: install aborted (n bad file(s))`), if the bundle
`type=` is anything but `batch`/`hybrid`/`native`, or if a **present but bad
signature** fails (`pkg: bundle <app> has a BAD signature`). Versions compare
numerically per dot-part (`1.10 > 1.9`; `1.0 == 1.0.0`). A successful install
advertises registration offers from the bundle APPINFO (hints only, never
auto-applied): `alias=` suggests the short name (`alias X="launch APP"` +
`alias /save`), `autostart=true` suggests `startup add APP`. Signing is opt-in:
an unsigned bundle installs (noted `unsigned (CRC-only)`), unless `/signed` or
`P4_CONFIG_PKG_REQUIRE_SIGN=1` refuses it; a signed bundle with no trusted key
warns (or refuses under enforcement). `pkg key install` rejects an off-curve
point; `pkg key clear` confirms first. Hybrid bundles must set `entry=`;
`launch` tags hybrid shims ` [hybrid]`. Native bundles (`type=native`) install
**store-only** — verified and copied, but they run only if linked into the
firmware (`launch` never offers native-only apps). `pkg` reuses the `asset`
manifest parser/checker (`asset_parse_line`, `asset_crc_file`,
`asset_verify_app`) and `shell_fs_copy_file`, so an app name is the same
`[A-Za-z0-9_-]+` rule as `asset`. `pkg info` on a missing manifest prints
`manifest: APPS/<APP>.ASSETS (missing)`. ERRORLEVEL: `0` ok, `1`
missing/corrupt/untrusted/empty-manifest, `2` usage or bad app name. Full
trust rules in [`ABI.md`](ABI.md) §4; Companion UI: **Live System ‣ Packages**
in `apps/companion/SYS.BAT`; HW driver `tools/pkg_test.py`; host signer
`tools/pkg_sign.py`.

### native — signed payload diagnostics (v1.6)

`native` is the read-only diagnostics front door for the opt-in signed native
payload format. It never maps or executes anything.

| Form | Meaning |
|------|---------|
| `native info` / `native status` | Show ABI tag, envelope/loader versions, whether the crypto hooks, trusted key, verifier, API provider and map hook are installed, the supported API mask, the max payload bytes and export count. |
| `native verify <APP>` | Read `NATIVE/<APP>.P4X`, verify magic/version/arch, size bounds, CRC-32, SHA-256 over the ABI canonical bytes and ECDSA P-256 signature, then inspect the fixed export table and required API bits. Prints `verified; api=…; entry=… (not executed)` on success; never executes. |

The app name is restricted to `[A-Za-z0-9_.-]+`; a missing file, bad name,
missing key/verifier or failed trust gate is a non-success verdict. ERRORLEVEL:
`0` verified, `1` missing/unreadable/failed verification, `2` usage.

**Launching** is a separate, single front door: `natrun <APP> [args]` is an
`applib` app registered via `app_register` for the one `.bat` shim to call. It
uses the same run core as `native verify` but, after verification succeeds, maps
the payload with the executable-memory hook and calls the one fixed entry ABI
`int entry(const native_exec_api_t *api, int argc, char **argv)`. The payload's
return value becomes ERRORLEVEL. There is no direct launch from a card path,
no ELF parsing, no relocation, no MMU isolation and no second key store — the
firmware trusts only the single `p4sign` NVS key installed by `pkg key install`.
See [`SECURITY.md`](SECURITY.md) and [`ABI.md`](ABI.md) §4.1.

### store - remote app store (index over HTTP)

`store` is a thin client over the shared networking stack: it fetches a JSON
`apps[]` index, prints it, and installs an entry by streaming its `bpk_url` to
`PKGS/<id>.PKG` and running the ordinary `pkg install`. The index URL is the
compile-time `P4_CONFIG_STORE_INDEX_URL` (empty disables the verb; set it in
`sdkconfig`/`p4minishell_config.h`).

| Command | Description |
|---------|-------------|
| `store url` | Print the configured index URL (or `store: no index URL configured`) |
| `store list` | Fetch the index and print `id  vVERSION  name` per entry |
| `store install <id>` | Download the entry's `bpk_url` to `PKGS/<id>.PKG`, then `pkg install <id>` |

The index shape (the same idea as ESP-Brookesia's store index):

```json
{ "apps": [ { "package_name": "demo", "latest_version": "1.0",
              "app_name": {"en": "Demo"},
              "bpk_url": "https://host/demo.PKG" } ] }
```

Parsing uses the ONE JSON reader (`json_walk`), the download uses
`networking_http_get_stream()`, and the install reuses `pkg install` — there is
no second parser, HTTP client, package format, or dispatcher. ERRORLEVEL: `0`
ok, `1` fetch/parse/download/install failed, `2` usage or bad app name.

### color

`color [fg] [bg]` — DOS `COLOR` parity (hardware-verified on COM11; TUI-aware via `components/tui/tui.c` `tui_set_default_color` and `tui_flush` per-fg recolor). With no arguments prints the current default colours (`color: fg=X bg=Y`). With one or two hex digits (`0`-`F`, case-insensitive) sets the default transcript/TUI colours used for subsequent output, matching DOS `COLOR` semantics (e.g. `color 0A` bright green on black, `color 07` light grey on black, `color 1E` yellow on blue). Values are validated; a missing or invalid colour sets ERRORLEVEL `2`, success sets `0`. The mutating form is refused in background jobs (shared display, ERRORLEVEL `1`); bare `color` reads fine anywhere. The palette itself remains the compiled-in `SH_*` scheme in `components/ansi/ansi_palette.h` via `ansi_get_palette_color` — `color` only selects the default foreground/background pair. TUI grid `P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` 80×25.

### locate

`locate <row> <col>` — DOS `LOCATE` parity (hardware-verified on COM11; TUI-aware via `components/tui/tui.c` `tui_set_cursor`/`tui_get_cursor`). Emits the ANSI cursor-position sequence `ESC[<row>;<col>H` to move the cursor, with `row` clamped to `1..25` and `col` to `1..80` bounded by `P4_CONFIG_TUI_ROWS` / `P4_CONFIG_TUI_COLS` (`p4minishell_config.h`). Used with `echo` and `ansi` to position text in TUI batch apps (e.g. `locate 5 10 && echo Hello`). Row and column must both be present; missing or non-numeric arguments set ERRORLEVEL `2`, success sets `0`. Refused in background jobs (shared display, ERRORLEVEL `1`). Coordinates are 1-based on the `80×25` transcript region (`1024x510`).

### anchor

`anchor <label> <command> [continue_line]` — register a named transcript anchor region bound to a command (`continue_line` accepts `true`/non-zero). Prints `anchor registered: <label> -> <command>`.
Refused in background jobs (shared display). Tapping an anchor runs its
command at once (the immediate-run contract links deliberately do not share).

ERRORLEVEL: `0` ok, `1` background job, `2` usage.

### link — tap-confirm hyperlinks

`link <label> <command...>` prints a hyperlink label (bright cyan + underline,
`SH_LINK`, plus an OSC 8 target for capable serial terminals) and registers
its tap region — the primitive batch apps use to publish clickable actions.
`link list` numbers the active regions; `link open <n>` runs one immediately
(worker-synchronous, preserving errorlevel). Tapping a link never runs it
directly: the first tap previews (`<label> -> <command> (tap again to run)`),
the second tap on the same target executes it on the command worker. Regions
(links and anchors, at most 32) clear on `cls`/`clear`, alt-screen
enter/exit, and `anchor /clear`. Refused in background jobs (shared display).

ERRORLEVEL: `0` ok, `1` background job/no such link, `2` usage.

### complete — Tab matches as runnable links

`complete <partial line>` prints every Tab-completion match for the line as a
tap-confirm hyperlink whose target runs the completed text (same provider as
`Tab` and the ghost hint, so the list can never disagree with the keyboard).
First-token matches target the command word itself; later tokens target the
full reconstructed line. ERRORLEVEL: `0` ok, `1` no matches, `2` usage.

### pause, choice, and more without a keyboard

`pause`, `choice`, and `more` block on a real keypress delivered by the UART console,
a USB keyboard, or the on-screen keyboard. When none of those is attached the commands
fall back to their configured delay (or the first choice) and say so, so a headless
board never stalls a batch file. Every wait is also bounded by a 30-second timeout.

Serial input note: the UART console reader is line-buffered (`fgets`), so over
serial a key must be followed by Enter to reach a key wait (USB/OSK keyboards
deliver raw keys). `choice` is therefore steered as `key+Enter` per step from
a terminal — see `apps/snake/SNAKE.BAT` (`choice /C:wasdq /N /T:%dc%,1` with a
per-direction default so timeouts keep the game moving).

### Writing batch games and TUI apps

Proven patterns (all hardware-verified on COM3; reference apps:
`apps/snake/SNAKE.BAT`, `apps/tcmd/TCMD.BAT`, `apps/elite/ELITE.BAT`,
`apps/gfxdemo/GFXTOOL.BAT`):

- Foreground only: open with `draw hold on` / `gfx init` and branch to a
  clean message on ERRORLEVEL `1` — `start`ed copies refuse loudly.
- One flush per frame: `draw hold on` at entry, compose, `draw refresh`;
  `draw hold off` + `draw close` at every exit (`:end`, `:quit`, death).
- Batch has `NAME[i]` arrays (iterated with `for /A`), `%VAR:~%`/`%VAR:old=new%`
  string forms, `!VAR!` delayed expansion, and 64 env slots
  (`P4_CONFIG_ENV_VAR_MAX`, one ambient `PATH` at boot): indexed slots plus
  packed numbers (`y*64+x`, split only for checks/draws with `set /a`) cover
  snake-class state with room to spare (see [`batch.md`](batch.md) §6).
- `list` serial numbers are 1-based while its ERRORLEVEL is 0-based; `q`
  cancels (255). Count items twice when writing `if errorlevel` chains —
  an off-by-one silently remaps every selection (caught live in TCMD).
- Never put `>` (or backticks) in `rem` comments: redirect parsing runs
  before `rem` sees the line and the "comment" becomes a failed redirect.
- `dir` treats a leading-`/` path as switches (`dir /APPS` parses `/A`),
  so absolute SD paths need the `sd:` prefix or a `cd` first.
- Keep HUDs at rows ≤ 21: the on-screen keyboard covers rows 22+ unless
  hidden; `draw fullscreen on` reclaims the header too.
- Save games as executable `set` lines (`ELITE.SAV` pattern) and reload
  with `call`; verify art/data with `asset check <app>`.
- File managers: `dir /o:gn /b <sd:path> > sd:/tmp/_L.txt`, then
  `draw list … /count:LN /countonly` to size the page (batch's `set /a`
  echoes, so a `for`-loop counter floods) and `draw list … /top:T
  /cursor:C` to draw it. `draw fullscreen on` reclaims the header/keyboard
  rows for a full 80×25 layout; `draw fullscreen off` on exit. Reference:
  `apps/tcmd/TCMD.BAT` (dual panes, j/k move, t pane, o open, x menu,
  s swap, 1/2 root, p snapshot, q quit).

### prompt

`prompt` sets a DOS-style template that drives both the UART console prompt and the
LVGL input line.

| Code | Expands to | Code | Expands to |
|------|------------|------|------------|
| `$p` | Current path | `$g` | `>` |
| `$n` | Drive letter | `$l` | `<` |
| `$d` | Current date | `$b` | `\|` |
| `$t` | Current time | `$q` | `=` |
| `$v` | Firmware version | `$a` | `&` |
| `$s` | Space | `$c` | `(` |
| `$_` | Newline | `$f` | `)` |
| `$$` | `$` | `$e` | ESC (UART only) |
| `$h` | Backspace over the previous character | | |

Codes are case-insensitive. An unknown code renders literally. `prompt` with no argument
shows the stored template and its rendered form; `prompt /?` lists the codes.

Example: `prompt $t $p$g ` renders as `14:32:07 /sdcard/logs> `.

### title [text]

DOS session-title parity. `title` alone reports the stored title (`(none)`
until set); `title <text>` stores it (truncated to `P4_CONFIG_TITLE_BYTES`);
an empty value clears it. The title is session metadata scripts and the host
can read — it is also listed as `title:` by `sysinfo`. Display ownership is
unchanged: the header keeps status, the transcript keeps output.

```
title                  Show the session title
title Adventure game   Store a multi-word title (unquoted words join)
title ""               Clear it
```

### Quoting and escaping

| Form | Meaning |
|------|---------|
| `"text"` | Groups text into one argument. Variables still expand inside. |
| `'text'` | Groups text into one argument literally. Variables do NOT expand. |
| `^c` | Makes the next character literal, including `^&`, `^\|`, `^>`, `^<`, `^"`, `^%`, `^^` |

Quoting and escape markup is removed before a command sees its arguments, so
`echo "hello world"`, `echo 'hello world'`, and `echo hello^ world` all print
`hello world`.

Use quoting when a value may contain spaces or operators:

```
copy "my notes.txt" backup\          Space in a filename
echo "a | b"                         Pipe as data, not a pipeline
echo 'literal %PATH% text'           Percent signs kept verbatim
echo a^&b                            Ampersand as data, not a chain separator
write log.txt "value ^"quoted^""     Escaped quotes inside a quoted run
```

The same rules apply everywhere the shell looks for an operator: redirection targets,
pipe stages, and chain separators.

### Redirection

| Operator | Meaning |
|----------|---------|
| `> file` | Write command transcript output to an SD file (overwrite) |
| `>> file` | Append command transcript output to an SD file |
| `< file` | Read a file as the command's input |
| `> NUL` / `>> NUL` | Discard the output (DOS device; no file is created) |
| `> CON` | Print to the transcript (DOS device; no file is created) |
| `< NUL` / `< CON` | Read end-of-file / read the console |
| `1>`, `2>` | Stream-handle prefixes merge into the one transcript stream (`2>` behaves as `>`; there is no separate stderr) |

All three directions may appear on one line in any order, for example
`sort < unsorted.txt > sorted.txt`. An operator that is quoted or caret-escaped is
treated as data. A bare operator with no target is a syntax error
(ERRORLEVEL 2); a line of only redirections truncates/creates the file.
Pipe stages spool under `sd:/tmp` through the shared temp core.

### Command chaining

| Operator | Meaning |
|----------|---------|
| `a & b` | Run `b` after `a`, regardless of the outcome |
| `a && b` | Run `b` only if `a` succeeded |
| `a \|\| b` | Run `b` only if `a` failed |

Operators mix freely on one line, and up to 8 commands may be chained:

```
cd logs && dir                       List only if the directory change worked
type missing.txt || echo not found   Report only on failure
md backup & copy *.txt backup\       Both run regardless
badcmd || echo fallback              Unknown commands set errorlevel 9009
```

A command counts as failed when it is unrecognized or leaves a new non-zero
errorlevel behind.

A single `|` is the pipe operator, not a chain separator, so a pipeline can be one
link in a chain: `type f.txt | sort && echo sorted`.

Chain splitting happens before variable expansion, so a variable whose value contains
`&` cannot inject an extra command.

### Pipes

`cmd1 | cmd2 | cmd3` chains up to four stages. Each stage spools its output to a
temporary file on SD that the next stage reads, because the shell runs one command at a
time on a single worker task. A `|` inside double quotes is data, not a separator.

Example: `type log.txt | find "error" /I | sort /U`

The text-processing commands (`find`, `more`, `sort`) read the piped or redirected input
whenever no filename argument is supplied.

## DOS-Style Extended Commands

| Command | Description |
|---------|-------------|
| attrib [path] | Show file/directory attributes (R/H/S/A) |
| attrib +R\|-R <file> | Set or clear read-only attribute |
| attrib +H\|-H <file> | Set or clear hidden attribute |
| attrib +S\|-S <file> | Set or clear system attribute |
| attrib +A\|-A <file> | Set or clear archive attribute |
| label | Show current FAT volume label |
| label <name> | Set volume label (max 11 chars) |
| xcopy <src> <dst> [/S] [/E] [/I] [/Y\|/-Y] [/D[:date]] [/H] [/R] [/K] [/C] [/Q] [/T] [/F] [/L] [/A] [/M] [/U] [/P] [/W] [/N] [/V] | Copy files and directory trees with the full DOS 6.x switch set |

`attrib` accepts USB paths (`usb:/`, `u:`/`v:`/`w:`/`x:`) too: showing prints
the target only (`D`/`R` are real, `H`/`S`/`A` print `-`), and only `+R`/`-R`
are settable there (a USB stick has no hidden/system/archive bits; the
read-only flag maps to the VFS write permission). H/S/A on a USB path print a
one-line refusal instead of touching anything.

### Wildcard Support
- `*` matches any sequence of characters
- `?` matches any single character
- Supported in: `dir`, `del`, `copy`
- Example: `dir *.txt`, `del *.bak`, `copy *.c backup\`

## Volume Management

| Command | Description |
|---------|-------------|
| chkdsk [path] [/F] | Report volume capacity; `/F` also verifies every directory is readable |
| scandisk | Alias for `chkdsk` |
| format [/FS:FAT\|FAT32] [/A:size] [/V:label] [/Q] | Reformat the SD card, destroying all data |
| disk list / detail / clean | Physical-disk info, MBR partition table, remove partitions |
| disk create partition primary [size=N] | Create a primary MBR partition (N in MB) |
| disk delete partition N | Delete MBR partition N (1-4) |
| disk active N\|none | Mark MBR partition N bootable, or clear all boot flags |
| disk type N <hex> | Set the MBR partition type byte (e.g. `0C` FAT32 LBA) |
| disk mbr [save <file>\|restore <file>] | Hexdump sector 0, or back up / restore the 512-byte MBR image |
| disk verify [count=N] | Read-scan the surface for bad sectors (read-only) |
| disk geometry | Show C/H/S translation and alignment |
| disk image save\|restore <file> [sectors=N] | Raw sector backup / restore (destructive on restore) |
| disk format [fs=...] [label=...] [au=...] [quick] | diskpart-style format of the volume |

### chkdsk

Reports the volume label, total, used and free space, the allocation unit size,
and the total and free cluster counts.

`/F` additionally walks every directory verifying that each entry can be read,
reporting file and directory counts plus any directory it could not open.
Recursion is bounded to 8 levels.

**The check is read-only.** This firmware never rewrites FAT structures. A card
with genuine corruption should be imaged and repaired on a host machine, so
`chkdsk` reports problems rather than attempting an in-place fix that could make
the damage worse.

```
chkdsk
chkdsk /F
chkdsk logs\ /F
```

### format

Reformats the SD card. **All data is destroyed.**

| Option | Meaning |
|--------|---------|
| /FS:type | Filesystem type: `FAT` or `FAT32`. Both use the standard ESP-IDF
  helper's size-appropriate selection (FAT12/16 for small volumes, FAT32 for
  modern SD cards). `EXFAT` is not available in this firmware build; requesting
  it warns and formats as FAT32 instead. |
| /A:size | Allocation unit (cluster) size in bytes, with an optional K/M suffix
  (e.g. `/A:32K`). Range `P4_CONFIG_FORMAT_ALLOC_UNIT_MIN`..`_MAX`. |
| /V:label | Volume label to apply afterwards, 11 characters or fewer |
| /Q | Accepted for DOS familiarity; the underlying operation is always quick |

The command prints a warning and requires the exact confirmation word
(`P4_CONFIG_DESTRUCTIVE_CONFIRM_WORD`, default `YES`) typed at the prompt
before anything is written. The confirmation is read one key at a time
through the shell's key queue, so the reply never reaches the command
dispatcher. (Over serial, type the whole word — `YES` — and press Enter on
one line; the on-screen keyboard types it naturally.)

If no interactive input source is attached (no UART console and no USB
keyboard) the command **refuses outright** rather than proceeding, so a batch
file can never silently wipe a card. The same exact-word gate protects `disk
clean`, `disk delete partition`, recursive `del /s`, recursive `rd /s`,
`trash empty`, and `trash purge`.

After formatting, the FAT type, label, capacity and allocation unit size are
reported. The card must be initialized (mounted, or left initialized by a prior
`disk` command in the same session); a card the BSP cannot mount after a reboot
must be recovered on a host machine or with `BOARD_CFG_SD_FORMAT_ON_MOUNT_FAIL`.

```
format
format /FS:FAT32 /V:DATA
format /FS:FAT32 /A:64K /V:ROOT
```

### disk

diskpart-style physical-disk and partition management for the SD card.

| Subcommand | Meaning |
|------------|---------|
| disk list | Show the physical disk(s): card name, capacity, sectors, sector size |
| disk detail | Show disk geometry and the MBR partition table (boot flag, type, start, size) |
| disk clean | Remove all MBR partitions (destructive, requires `YES`) |
| disk create partition primary [size=N] | Create a primary FAT32 partition aligned to 1 MiB; `size` in MB (default: rest of card) |
| disk delete partition N | Delete MBR partition N (1-4), destructive, requires `YES` |
| disk active N\|none | Mark MBR partition N bootable (`none` clears all flags), destructive, requires `YES` |
| disk type N <hex> | Set the MBR partition type byte (`0B`/`0C` FAT32, `01`/`04`/`06`/`0E` FAT12/16, `07` NTFS/exFAT, `05`/`0F` extended), destructive, requires `YES` |
| disk mbr [save <file>\|restore <file>] | Hexdump sector 0, or back up / restore the 512-byte MBR image (restore is destructive, requires `YES`) |
| disk verify [count=N] | Read-scan the surface for bad sectors (read-only; Ctrl+C aborts); default is the whole card |
| disk geometry | Show C/H/S translation and alignment |
| disk image save\|restore <file> [sectors=N] | Raw sector backup / restore (restore is destructive, requires `YES`) |
| disk format [fs=FAT32] [label=X] [au=size] [quick] | diskpart-style format of the volume |

The `active`/`type`/`mbr restore`/`image restore` editors and
`clean`/`create`/`delete`/`format` all require the exact `YES` confirmation
word like `format`. `verify` and the `mbr` hexdump are read-only. All `disk`
verbs operate on the SD card; USB sticks are listed by `usb ls` and addressed
as files (`usb:/`, `u:`/`v:`/`w:`/`x:`) rather than raw disks.

After `disk clean` or `disk create partition primary`, run `format` (or
`disk format`) to create the filesystem. `disk clean`/`delete`/`format` require
the exact `YES` confirmation word like `format`.

```
disk list
disk detail
disk clean
disk create partition primary
disk create partition primary size=2048
disk delete partition 1
disk active 1
disk active none
disk type 1 0C
disk mbr
disk mbr save mbr-backup.bin
disk mbr restore mbr-backup.bin
disk verify
disk verify count=16
disk geometry
disk image save card.img sectors=2048
disk image restore card.img
disk format fs=fat32 label=DATA au=32K quick
```

### debug

MS-DOS DEBUG parity for RAM and raw disk sectors. Hex text always prints; on
an interactive console a hexview modal opens as well (press `q` to close it —
serial scripts should pipe/expect accordingly, or run headless from batch
where only the text prints). Destructive writes need the exact `YES` word.

| Form | Meaning |
|------|---------|
| debug mem <addr> [len] | Hexdump RAM at `<addr>` (default 128 bytes, max 256) |
| debug peek <addr> | Print one RAM byte as hex |
| debug poke <addr> <hex..> | Write up to 64 bytes to RAM (YES-gated; readable RAM outside the flash/RTC code windows) |
| debug disk <lba> [count] | Hexdump SD sectors (default 1, max 4): sector 0 is the MBR |

Addresses are hex with an optional `0x` prefix (`4FF01000`, `0x4FF0`); at most
8 digits — longer input is refused rather than wrapped. `peek`/`poke` refuse
anything outside readable RAM, and `poke` additionally refuses the known code
windows (flash, RTC fast memory).

```
debug mem 4FF01000
debug mem 4FF01000 64
debug peek 4FF01000
debug poke 4FF01000 DE AD BE EF
debug disk 0
debug disk 0 2
```

## Boot Scripting

At every boot the firmware looks for CONFIG.SYS and AUTOEXEC.BAT on the SD
card root (components/boot). Missing files are generated once from built-in
templates when P4_CONFIG_BOOT_GENERATE_DEFAULTS is set. With no SD card the
boot path prints a muted "No SD card detected" line on the display and serial
console plus a header notification, instead of being a silent no-op.

The SD card is mounted lazily by the first SD command (`shell_sd_begin()`).
The first mount of each boot fires a one-shot hook
(`storage_register_sd_first_mount_callback`, wired in main to
`boot_on_sd_first_mount`) that generates the default boot files when they are
missing and prints an "SD card ready" welcome. Existing user files are never
touched.

CONFIG.SYS is parsed line-by-line. Blank lines and REM/; comments are
skipped; keywords are case-insensitive. Directives:

| Directive | Effect |
|-----------|--------|
| SET name=value | Set a batch environment variable |
| PATH=dir1;dir2;... | Set the command search PATH |
| PROMPT=template | Set the DOS prompt template |
| ECHO ON\|OFF | Set the batch echo default |
| ROTATE=0\|90\|180\|270 | Set display rotation |
| BRIGHTNESS=0-100 | Set backlight brightness |
| DISPLAY_POWER=ON\|OFF\|SLEEP | Set display power state |
| VOLUME=0-100 | Set speaker volume |
| RGB=r,g,b \| #RRGGBB \| <effect>[,speed] \| OFF \| AUTO,<ON\|OFF> | Set the WS2812 status LED (commas separate arguments) |
| WIFI_SSID=... WIFI_PASSWORD=... | Store auto-connect target (password never echoed) |
| WIFI=ON\|OFF WIFI_AUTOCONNECT=ON\|OFF | Wi-Fi runtime policy |
| BLUETOOTH=ON\|OFF BT_ADVERTISE=ON\|OFF | Hosted BLE policy |
| USB_KEYBOARD=ON\|OFF USB_MOUSE=ON\|OFF | USB HID policy |
| DEVICE=USB | Automount USB MSC drives at boot (`usb:/`, `u:`/`v:`/`w:`/`x:`); anything else warns with the supported list |
| GPIO <n> = OUT [HIGH\|LOW] | Initial level at a safe output pin (reserved pins refused) |
| *any* NAME=VALUE | Any unrecognized KEY=VALUE sets a batch environment variable |

Unknown keywords without a value print a single muted warning and are skipped. AUTOEXEC.BAT
then runs through the normal batch pipeline with full batch power
(if/for/goto/call, pipes, redirection, chaining).

All limits and filenames are configurable in p4minishell_config.h
(P4_CONFIG_BOOT_*) and documented in p4minishell_config.yaml under
boot_scripting.

## Storage Guardrails

Larger file operations check the volume before they start, so a failure is
reported up front instead of leaving a half-written file behind.

- **Free-space precheck** — `copy`, `move`, `write`, and `append` refuse an
  operation that would leave less than 64 KB free. An overwrite credits the
  space the destination already occupies, so replacing a file in place does not
  need double the room.
- **Self-copy protection** — `copy a.txt a.txt` and the equivalent `move` are
  refused. Without this the destination would be opened for truncation and the
  source destroyed before the first read. The comparison is case-insensitive
  because FAT is.
- **Partial-destination cleanup** — if a copy fails mid-transfer the incomplete
  destination is deleted and the removal is reported, so a truncated file never
  masquerades as a complete one.
- **Progress reporting** — copies of files larger than 256 KB report percentage
  progress in 10% steps.
- **Capacity reporting** — `sd info`, `chkdsk`, and the end of every `dir`
  listing show current free space.
- **Attribute preservation** — `copy`, `move`, and `xcopy` carry the source's
  R/H/S/A attributes to the destination, and `xcopy /S` carries them onto the
  directories it creates. Attributes are applied after the data is written,
  because a read-only destination cannot be opened for writing. A failure to
  set them is logged but does not fail an otherwise-complete copy. Copying onto
  an existing read-only file reports `use attrib -R to clear it`.

## Text and Directory Utilities

All of these resolve relative paths against the current directory and run inside a
guarded volume session that follows the path: SD paths use the SD session,
`usb:/`, `usbN:/`, and `u:`/`v:`/`w:`/`x:` paths use the USB slot session (which
also automounts the stick on demand). So `type`, `more`, `find`, `sort`, `fc`,
`comp`, `write`, `append`, `touch`, `move`, `copy`, `dir`, and `tree` all work
on USB drives with no extra steps. Two deliberate limits: the working directory
itself lives on the SD card only (`cd` to a USB path is refused — use absolute
`usb:/` paths), and the trash bin is SD-only (`del`/`rd` on USB delete
directly, DOS-style, with no trash detour).

| Command | Description |
|---------|-------------|
| edit <file> \| edit db <name> <id> \| edit alarm <id> | Open a DOS-style inline text editor (see below; record editing included) |
| spell learn <word> \| spell forget <word> \| spell list user | Manage the spellcheck user dictionary overlay (see Spellcheck) |
| recover [list] \| recover restore <path> \| recover discard <path> \| recover clear | List, restore, or drop editor crash files (see Save / Quit / Reload) |
| find <text> [file] [/I] [/N] [/C] [/V] | Search a file for a literal substring |
| find [path] [/NAME:pat] [/SIZE:spec] [/NEWER:date] [/OLDER:date] [/DIRS] [/B] | Recursively list files by name / size / date |
| findstr [switches] <search> [file...] | Classic DOS text search, literal or regex-lite |
| more [file] | Page a text file, waiting for a key between pages |
| tree [path] [/F] [/A] | Draw a recursive directory outline |

### edit

Opens a modal, touch-first text editor for any byte-preserving file: batch
scripts, `.txt`, `.sys`, or any other extension (`*.*`). `edit <path>` loads the
file (or starts a new buffer when it does not exist); `edit` with no path opens
an unnamed buffer. The editor surface is exactly the size of the shell
transcript (the keyboard stays at the bottom of the screen), and it is fully
usable from the touch keyboard, a USB keyboard, or the serial console. See
[tutorial_edit.md](tutorial_edit.md) for the complete tutorial and
[editor.md](editor.md) for the quick reference.

**Record editing**: `edit db <name> <id>` opens one db record's payload,
`edit alarm <id>` (also `edit alarms <id>`, `edit cal <id>`) opens one alarm
event as its canonical INI text. The
record is staged byte-verbatim into a temp `.txt` file (PLAIN rendering:
CSV rows, `k=v` contact payloads, and INI text all appear as plain text
lines), and saving writes back through the store APIs — `db_set` echoing
category/key/secret exactly, `alarm_set` after re-validating the text with
the same semantics as the file loader. Byte-identical round-trips skip the
store write entirely. Pim sync identity is preserved: editing a synced
contact bumps its `mtime=`, editing a synced event bumps `modified=` (and
a stored event `uid` survives even when the `uid=` line was touched), so
newer-wins protects the device-side edit; CSV grids and plain notes never
carry `uid=` and pass through untouched. Editing a secret record requires
an unlocked device (same gate as `export db`). Any failure after the editor
ran keeps the temp file and prints its path, so edited text is never lost.
ERRORLEVEL is 0 saved/unchanged, 1 not-found/locked/failed, 2 usage.

Options (writerdeck):

| Option | Effect |
|--------|--------|
| `/focus` | Start in **focus / typewriter mode**: the header and on-screen keyboard are hidden and the caret stays vertically centred. Toggle in-session with `Ctrl+Shift+F` / the nav-page `Focus` key / `\focus`. |
| `/template <name>` | Seed a **new** buffer from `sd:/TEMPLATES/<name>.MD` (see [templates](#document-templates)). Ignored for an existing file (never overwritten). |

The status bar shows the live **word count** (`W n`, `P4_CONFIG_EDITOR_WORD_COUNT`)
plus the `FOCUS` and `SPELL` session flags. **Spellcheck** underlines
misspellings from an SD wordlist (`sd:/DICTS/<name>.words`); toggle with the
`Spell` key or `Ctrl+Shift+S` / `\spell` (see [spellcheck](#spellcheck)).

**Syntax highlighting** follows the central file-type registry: `.bat`/`.cmd`,
`.md`, `.json`, and `.html`/`.htm` (tags, attribute names/values, comments,
doctype) each get their syntax shown in the status bar (`bat`/`md`/`json`/
`html`/`txt`). The comment toggle (`Ctrl+/`) uses the syntax's own marker, so
HTML gets `<!-- ... -->` like Markdown. The `Ctrl+P` preview renders Markdown
**and** HTML (via the same HTML reader the viewer uses).

- **Line numbers**: a right-aligned gutter shows each line's 1-based number
  (`P4_CONFIG_EDITOR_LINE_NUMBER_WIDTH_CHARS` digits, muted), and the cursor's
  current line is softly highlighted (`P4_CONFIG_EDITOR_CURRENT_LINE`).
  `Go to line` (`Ctrl+G` / `\g` / nav-page `Goto`) jumps straight to any
  numbered line.

- **Editing**: insert, backspace, Delete (forward), Enter (new line, carrying
  the current indent), Tab
  (spaces to the next tab stop, width `P4_CONFIG_EDITOR_TAB_WIDTH`), Home / End,
  Up / Down, PageUp / PageDown, word navigation (`Ctrl+Left` / `Ctrl+Right`),
  document start/end (`Ctrl+Home` / `Ctrl+End`), delete line (`Ctrl+Y`), and an
  Insert/overwrite toggle (`Insert` / `Ins`). Bracket jump (`Ctrl+B` / `\b`)
  hops between matching parens (nesting-aware, skips strings/comments) and
  `%var%` pairs. Cursor movement is byte-precise
  over tabs and 8-bit characters; files round-trip unchanged (CRLF vs LF is
  preserved, and a trailing newline is only written when the original file had
  one).
- **Selection**: Shift+arrows / Ctrl+A (USB) or long-press-and-drag (touch)
  selects text; Ctrl+C / Ctrl+X / Ctrl+V copy, cut, and paste through the RAM
  clipboard. A background overlay highlights the selection, and a blinking
  block cursor marks the caret.
- **Find / Replace / Go to**: Ctrl+F (or `Find`) searches forward from the
  cursor, wrapping; F3 / Enter repeats the last search; Ctrl+H (or `Rep`)
  replaces one match at a time (Enter repeats); Ctrl+R (or `All`) replaces
  every match in one undo step; Ctrl+T (or `Case`) toggles case sensitivity
  (session, default insensitive); Ctrl+G (or `Goto`) jumps to a
  line number. The search strings are typed into the status bar and cancelled
  with Esc.
- **Undo / Redo**: Ctrl+Z / Ctrl+Shift+Z (USB) or `\u` / `\r` (serial).
  Undo restores the dirty flag too: undoing back to the opened state clears
  the mark, so `\q` quits without a prompt.
- **Save / Quit / Reload**: Ctrl+S / F2 saves to the source path (keeping a
  `<file>.bak` copy of the previous version); Ctrl+O / `SaveAs`
  saves to a new path (unnamed buffers are prompted for a name); Ctrl+L /
  `\l` reloads from disk, discarding edits; Esc / `\q`
  (serial) quits, with a `Y/N` confirmation whenever there are unsaved
  changes. Read-only files (FATFS `+R`) refuse saves with a status message —
  use Save As. Saves are atomic (temp file + rename, shared with the storage
  layer): a failed save leaves the original untouched and keeps your edits in
  memory — there is never a partial destination to remove.
- **Autosave / crash recovery**: while a buffer is dirty the editor spills it
  to `sd:/tmp/edit/` every `P4_CONFIG_EDITOR_AUTOSAVE_SECS` seconds
  (default 30, `0` disables; the first spill lands on the first dirty tick).
  After a crash, power loss, or discarded quit, `recover` lists the crash
  files, `recover restore <path>` writes one back over its original, and
  `recover discard <path>` / `recover clear` drops them. A successful save
  deletes its crash file. Crash files survive `temp clean`; only `recover`
  manages them.
- **Wrap / comment**: Ctrl+W (or `\w`) toggles word wrap for long rows
  (cursor, selection, scroll, and touch all follow visual rows); Ctrl+/
  (or `\co`) toggles line comments over the selection or cursor row
  (`rem ` for batch, `// ` for JSON, `<!-- ... -->` for Markdown and HTML).
- **Status bar**: path, `*` modified flag, `Ln`/`Col`, `INS`/`OVR`, syntax
  (`bat`/`md`/`json`/`txt`), `CRLF` when applicable, `RO` for read-only,
  plus `PREVIEW`/`WRAP` modes.
- **Markdown**: `.md`/`.markdown`/`.mkd` files get Markdown highlighting
  (headings bold, code spans yellow, links cyan+underline, markers green).
  `Ctrl+P` (USB), nav-page `Prev` (touch), or `\p` (serial) toggles a
   read-only rendered preview on the same surface (status shows `PREVIEW`;
   navigation scrolls, edits are discarded, `Ctrl+P`/`\p` returns to source,
   Esc quits). Preview renders Markdown files only (other syntaxes report
   `preview needs a Markdown file`) and refuses documents past 96 KB
   (`too large to preview`). The first render can take tens of seconds after heavy
  transcript use (TTF variant load over the SD bus shares the O6 latency
  tail); the status line shows `rendering preview...` meanwhile.
- **Touch keyboard**: the symbol page (reachable via `1#`) adds a `Nav`
  button that opens a navigation page (Tab, Ins, Del, arrows, Home/End,
  PgUp/PgDn, Find, Next, Rep, All, Case, Goto, Undo, Redo, Save, SaveAs, Quit), and a
  second `Edit` page adds the clipboard and advanced editing (Copy, Cut,
  Paste, SelAll, WordL/WordR word nav, DocTop/DocBot, DelLine, DelEOL). Every editor
  feature is reachable from the touch keyboard alone. Mode switching
  (abc / ABC / 1# / Nav / Edit) is handled by the shell keyboard
  callback.
- **Serial console**: while the editor is open, UART lines are fed to the
  editor (`\q` quit, `\s` save, `\f` find, `\g` go-to-line, `\o` save-as,
  `\u` undo, `\r` redo, `\a` select-all, `\p` preview, `\all` replace-all,
  `\c` case toggle, `\b` match jump, `\co` comment, `\w` wrap, `\l` reload,
  `\spell` toggle, `\spell-add [word]` learn, `\spell-forget <word>`,
  `\spell-ignore [word]`, `\spell-list`;
  any other line is typed).
- **Syntax**: batch `.bat`/`.cmd` files are syntax-highlighted by the batch
  lexer (commands, comments, labels, `%VAR%`, strings, operators); `.json`
  files by the JSON lexer (keys, strings, numbers, literals); Markdown by
  the Markdown lexer. The mapping lives in the central file-type registry
  (`components/filetype/`), shared with the viewer, `launch`, `dir`
  colours, and batch resolution.

Editor limits are `P4_CONFIG_EDITOR_MAX_BYTES` (1 MB) and
`P4_CONFIG_EDITOR_MAX_LINES` (65536); files beyond these are refused with an
error instead of being truncated. The editor is safe against data loss: an
existing file that cannot be loaded never silently opens as an empty buffer.
| fc <file1> <file2> | Compare two text files line by line |
| comp <file1> <file2> [/D] [/A] [/L] [/N=n] [/C] | Classic DOS byte-for-byte comparison |
| sort [file] [/R] [/I] [/U] | Print a file with its lines sorted |

All text tools set a DOS ERRORLEVEL: `find`, `findstr`, and `comp` return 0
when something is found / identical, 1 when not found / different, and 2 on
usage or an error; `more`, `fc`, and `sort` return 0 on success, 1 on
differences / failure, and 2 on usage. This makes `if errorlevel`, `&&`, and
`||` work with every text command.

### find

`find` has two modes. The presence of any discovery switch selects file
discovery; with the classic switches only it is the original text search.

**Text search:** `find <text> [file]`

| Switch | Meaning |
|--------|---------|
| /I | Case-insensitive match |
| /N | Prefix each match with its line number |
| /C | Print only the match count |
| /V | Print the lines that do NOT match |

With no file argument, `find` reads the pending `<` or pipe input source.

Example: `find "timeout" boot.log /I /N`

Redirected output stays machine-readable: `find x f > out` writes the
matches only (no `---------- file` header, no summary); `find /C x f > out`
writes the bare count. Interactive output is unchanged.

**File discovery:** `find [path] [/NAME:pattern] [/SIZE:spec] [/NEWER:date] [/OLDER:date] [/DIRS] [/B]`

Recursively walks the starting directory (default: current directory) and
prints entries that pass every supplied filter.

| Switch | Meaning |
|--------|---------|
| /NAME:pattern | Filename wildcard (e.g. `*.log`, `*config*`). A wildcard in the path argument also splits into directory + pattern, like `dir`. |
| /SIZE:spec | Byte size filter with an optional K/M/G suffix. Use the redirection-safe range syntax `N-M` (range), `N-` (at least), `-M` (at most), or `N` (exact). The comparison forms `>N` / `>=N` / `<N` / `<=N` are also accepted when quoted (bare `>`/`<` are the shell's input/output operators). |
| /NEWER:date | Only entries modified on/after `YYYY-MM-DD` |
| /OLDER:date | Only entries modified on/before `YYYY-MM-DD` |
| /DIRS | Include directories as well as files |
| /B | Bare: full paths only, no colour — redirectable / pipable |

Examples:
```
find /NAME:*.log
find /sdcard /NAME:*config* /SIZE:1K-64K
find /logs /NAME:*.txt /NEWER:2026-01-01 /B
find /DIRS /B
```
Recursion is depth-bounded by `P4_CONFIG_DIR_RECURSE_DEPTH_MAX` and matches are
capped by `P4_CONFIG_FIND_MATCH_MAX` (256), with a clear truncation note.

### more

Prints 20 lines per page (`P4_CONFIG_MORE_PAGE_LINES`), then waits at the
`-- More --` prompt. Enter or Space advances one page; `Q` stops. With no file argument
it reads the pending `<` or pipe input source.

### tree

Recursive directory outline with DOS box-drawing connectors.

| Switch | Meaning |
|--------|---------|
| /F | Include files as well as directories (DOS default is directories only) |
| /A | Use plain ASCII connectors |

Recursion is bounded to 8 levels (`P4_CONFIG_TREE_DEPTH_MAX`) and the total entry count
to 128 (`P4_CONFIG_SD_LIST_LIMIT`).

Example output:

```
Folder PATH listing for volume A:
/sdcard/projects
+---src\
|   +---main.c
|   \---util.c
\---docs\
    \---readme.txt

2 directories, 3 file(s)
```

### fc

Reports each differing line with both files' contents, and flags lines present in only
one file when the lengths differ. Prints `FC: no differences encountered` when the files
match.

### sort

| Switch | Meaning |
|--------|---------|
| /R | Reverse (descending) order |
| /I | Case-insensitive comparison |
| /U | Drop duplicate lines after sorting |

Holds up to 1024 lines (`P4_CONFIG_SORT_LINE_MAX`) and reports when the input is
truncated. With no file argument it reads the pending `<` or pipe input source.

Example: `sort names.txt /I /U > unique.txt`

### findstr

Classic DOS text search. Case-sensitive by default (the opposite of `find`),
with optional limited regular expressions. Reads the pending `<` or pipe input
source when no file is given.

Usage: `findstr [switches] <search> [file...]`

| Switch | Meaning |
|--------|---------|
| /R | Treat the search as a regular expression |
| /C:"string" | A literal search string (space-safe; always literal even with /R) |
| /I | Case-insensitive match |
| /N | Prefix each match with its line number |
| /V | Print the lines that do NOT match |
| /X | Match only whole lines |
| /E | Match only lines that end with the string |
| /B | Match only lines that begin with the string |
| /L | Treat the search literally (default) |
| /S | Recurse into subdirectories |
| /M | Print only the names of files that contain a match |
| /F:file | Read the file list to search from `file` (one path per line) |
| /G:file | Read additional search strings from `file` (one per line) |

Multiple search strings (from `/C:`, `/G:file`, and one bare string) OR
together. The first bare argument is the single search string; any further
bare arguments are files, matching DOS findstr.

**Regex subset** (the engine implements only what DOS findstr supports):
`.` matches any character, `*` matches zero or more of the preceding atom,
`^` / `$` anchor the start / end of the line, `[class]` / `[^class]` /
`[a-z]` are character classes, `\<` / `\>` match word boundaries, and `\c`
escapes a metacharacter as a literal.

When more than one file is searched, each matching line is prefixed with the
filename (plus its line number under `/N`). Works on USB paths (`usb:/`,
`u:`/`v:`/`w:`/`x:`) like every other file verb; `/F:`/`/G:` list files may
live on any volume too.

> **Carets in patterns:** the shell consumes `^c` as a one-character escape
> *everywhere except single quotes* — including inside double quotes. So
> `findstr /R "^find:"` arrives as `find:` (and then correctly reports no
> such file). For regex anchors use a doubled caret (`^^find:`) or single
> quotes (`findstr /R '^find:'`).

Examples:
```
findstr timeout boot.log /I /N
findstr /R "b[0-9]+" config.txt      (the engine's subset has no +; use b[0-9][0-9])
findstr /C:"timeout exceeded" *.log
findstr /S /M error src
findstr /G:patterns.txt file.txt
```

ERRORLEVEL: 0 = at least one match, 1 = no match, 2 = usage / error.

### csv rows|cols|cell|get|set|eval <file> [row col] [/b] [/v:NAME]

Minimal spreadsheet substrate for batch apps: RFC-4180-subset parsing (comma
separators, `"quoted"` fields, `""` escapes) over a guarded SD read, plus
`=EXPR` formula evaluation through the `calc` engine with `R<row>C<col>`
references and range aggregates. The parser core lives in
`components/storage/storage_csv.c`; the verbs are
`components/command/csv_commands.c`.

- `csv rows <file>` / `csv cols <file>` — the first row's field count.
- `csv cell|get <file> <row> <col> [/v:NAME]` — one field (1-based row/col).
- `csv set <file> <row> <col> <value...>` — replace one cell in place
  (ragged rows extend, past-EOF rows append as counted fillers, untouched
  rows stream through byte-for-byte, atomic temp+rename behind a space
  estimate; multi-line or over-wide fields are refused, never corrupted).
- `csv eval <file>` — resolve every `=EXPR` cell iteratively (up to
  `P4_CONFIG_CSV_PASSES` passes, so forward and chained references work) and
  print the grid aligned, or re-quoted CSV under `/b`.

Range aggregates inside `=EXPR` (either corner order, spaces tolerated):
`SUM`/`AVG`/`MIN`/`MAX` over `R1C1:R2C2` fold VAL-semantics numbers
(blanks read as 0, out-of-grid clipped, empty folds to 0) and `COUNT`
tallies non-empty cells.

An explicit file wins; otherwise the active `< file` / pipe source is read
(`set` needs an explicit file). References out of range or non-numeric read
as 0. Cells that never resolve (bad expression or a reference cycle) are
reported as warnings and left as their source text.

```
csv rows prices.csv
csv cell prices.csv 2 3 /v:PRICE
csv set prices.csv 2 3 19.95
csv eval sheet.csv            # aligned
csv eval sheet.csv /b         # machine CSV for another tool
```

A sheet is `a,b,c` newline `x,2,=R2C2*10` newline `p,q,=R2C3+R3C3`;
`=SUM(R2C1:R3C3)` totals a block; `eval` turns the formula cells into their
computed values.

ERRORLEVEL: 0 ok, 1 empty/out-of-range/unresolved, 2 usage.

### gfind

Palm-style global find across the structured stores — the `db` record
databases and the `alarm`/calendar store — plus an **opt-in** scan of text
files (`/files`), so one query searches everything a PDA would.

Usage: `gfind <text> [/b] [/i] [/count] [/cat:N] [/field:k=v] [/db:name]
[/files [/root:path] [/ext:.txt,.md] [/hidden] [/filesonly]] [/noalarms] [/nodb]`

| Switch | Meaning |
|--------|---------|
| `/b` | Bare output (pipe/`for /f` friendly) |
| `/i` | Case-insensitive match |
| `/count` | Print `gfind.db`/`gfind.alarms`/`gfind.files`/`gfind.total` counts instead of rows |
| `/cat:N` | Restrict database matches to category `N` |
| `/field:k=v` | Require a `k=v` payload field to match |
| `/db:name` | Search only the named database (default: all databases) |
| `/files` | Also scan text files (off by default unless `P4_CONFIG_GFIND_SEARCH_FILES_DEFAULT`) |
| `/nofiles` | Force the file scope off (overrides the config default) |
| `/root:path` | File-scope root (default `sd:/`) |
| `/ext:.txt,.md` | File-scope extensions (default: text-bearing kinds from the filetype registry) |
| `/hidden` | Descend into dot directories (`.trash` etc.; off by default) |
| `/filesonly` | One line per matching file instead of per line |
| `/noalarms` | Skip the alarm store |
| `/nodb` | Skip the databases |

The search text is a single positional argument — quote it when it contains
spaces (`gfind "team call"`); more than one positional is a usage error.
Prints `gfind.matches` with the number of matches (unless `/b`). Secret records
are only searched/revealed while the device is unlocked; `conceal hide` skips
them entirely.

The file scope walks the **same shared storage core `findstr /S` uses**
(`storage_walk_files` + `storage_scan_file_lines`, one matcher), skips the
structured-store directories (`P4_CONFIG_GFIND_SKIP_DIRS`: `DBS`, `ALARMS`),
images, and unknown kinds, and is bounded by `P4_CONFIG_GFIND_MAX_FILES` /
`_MAX_FILE_BYTES` / `_MAX_MATCHES`. Bare file rows are
`FILE|<path>|<lineno>|<text>`, alongside the existing `DB|` and `ALARM|` rows.
There is no on-disk search index: search is always live over the stores and
files.

Examples:
```
gfind Standup
gfind /i /b meeting /db:contacts
gfind "todo" /files /root:sd:/NOTES /ext:.txt,.md
gfind budget /files /count
```

ERRORLEVEL: 0 = at least one match, 1 = no match, 2 = usage / error.

### comp

Classic DOS byte-for-byte file comparison.

Usage: `comp <file1> <file2> [/D] [/A] [/L] [/N=number] [/C]`

| Switch | Meaning |
|--------|---------|
| /D | Show byte offsets in decimal |
| /A | Show the differing bytes as ASCII characters |
| /L | Show line numbers instead of byte offsets |
| /N=number | Compare only the first `number` lines |
| /C | Ignore case when comparing |

Reports each mismatch with its offset and both byte values, stopping after
`P4_CONFIG_COMP_MISMATCH_MAX` (10) mismatches with `N mismatches - ending
compare`. Identical files print `Files compare OK`.

ERRORLEVEL: 0 = identical, 1 = different, 2 = usage / error.

## Wi-Fi Commands

| Command | Description |
|---------|-------------|
| wifi status | Multi-line colour-coded report: state, target SSID, SSID, BSSID, channel, RSSI, PHY mode, IPv4, netmask, gateway, DNS, association uptime |
| wifi scan | Scan for nearby access points, sorted by RSSI (strongest first), column-aligned, capped at `P4_CONFIG_WIFI_SCAN_LIMIT` |
| wifi scan /b | Bare scan: one SSID per line, no colour — redirectable, machine-parsable |
| wifi diag | Run full diagnostic: connection state, IP status, network scan |
| wifi connect | Connect using sdkconfig default credentials |
| wifi connect <ssid> <pass> | Connect with runtime credentials (password masked) |
| wifi disconnect | Disconnect current station session |
| wifi known | Show saved networks (SSIDs only — never passwords) with preferred / priority / last-used markers |
| wifi save [ssid] | Save the connected (or given) network to the SD known-list |
| wifi forget <ssid> / wifi delete <ssid> | Remove one saved network |
| wifi forget all / wifi clear known | Clear the entire known-list |
| wifi preferred <ssid> | Mark a saved network as preferred for auto-connect |
| wifi throughput tx <host> [port=N] [mb=N] [udp] | TCP/UDP send bench to `host`; prints Mbit/s (host peer: `tools/wifi_bench.py`) |
| wifi throughput rx [port=N] [mb=N] [udp] | TCP/UDP receive bench; the host connects and sends (same-subnet host required) |
| wifi setup [on/off] | Start/stop the captive-portal Wi-Fi setup (SoftAP + DNS + HTTP page, TX-capped for USB power). Auto-starts on first boot without SD card; auto-stops after `P4_CONFIG_PORTAL_TIMEOUT_SECS` (300 s); the setup page offers a scanned-SSID picker plus manual typing, and submitting joins the network immediately |

### Wi-Fi Behavior
- Boot-time startup in background task (does not block shell UI)
- ESP-Hosted version compatibility gate: compares the C6-reported major against `P4_CONFIG_HOSTED_COMPAT_MAJOR` (3.x froze its public compat macros at the 2.12.6 baseline)
- If the C6 version read fails, the transport is reset (`esp_hosted_deinit()` + init + connect) and the read is retried once before Wi-Fi is declared failed — this recovers the first-RPC SDIO timeout seen on the M5Stack Tab5 without affecting boards where the first read succeeds
- Hosted SDIO link runs at `CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ`: 40000 on the reference board (soak-verified), 10000 on the M5Stack Tab5
- Recovery guidance points to coprocessor/esp32c6_slave or c6ota default; a factory `v2.3.0` C6 (as shipped on the Tab5) needs a one-time standalone flasher first (see `PORTING.md` §6)
- Restores automatically after successful c6ota
- Transcript-facing diagnostics on boot and post-OTA restore

### Persistent Known Wi-Fi Networks
- The known-list is a plain, hand-editable file at `sd:/WIFI.KNOWN` (see
  `P4_CONFIG_WIFI_KNOWN_FILE`), one network per line:
  `SSID|PASSWORD|AUTH|PRIORITY|PREFERRED|LAST_CONNECTED|CONNECT_COUNT`.
- On boot with `WIFI_AUTOCONNECT=ON`, the firmware scans and connects to the best
  visible known network (preferred / highest priority / strongest RSSI), then
  falls back to the classic single-credential path when the list is empty or no
  known network is in range. `WIFI_AUTOCONNECT` remains the master switch.
- Successful connections (`wifi connect`, CONFIG.SYS `WIFI_SSID=`/`WIFI_PASSWORD=`,
  or auto-connect) update the list automatically when the SD card is present.
- When the SD card is absent, ejected, read-only, full, or the file is missing or
  corrupt, every known-list command reports a clear message and sets
  ERRORLEVEL 1; boot and normal operation continue unchanged. Passwords are
  stored in the file but never echoed to the transcript, history, or debug log.

## Connectivity Commands

### ping <host-or-ip> [count]

Classic ICMP echo. Sends `count` echo requests (default 4, hard maximum 10),
prints each reply line and a DOS-style statistics summary, then sets
ERRORLEVEL so batch files can branch:

- **ERRORLEVEL 0** — at least one reply was received (success)
- **ERRORLEVEL 1** — every request timed out, the host did not resolve, or
  Wi-Fi is not started / not connected
- **ERRORLEVEL 2** — usage error (missing or malformed arguments)

```
ping 8.8.8.8
ping 192.168.1.1 5
ping example.com
```

Example output:

```
Reply from 192.168.1.1: bytes=32 time=2ms TTL=64

--- 192.168.1.1 ping statistics ---
    Packets: Sent = 4, Received = 4, Lost = 0 (0% loss),
Approximate round trip times in milli-seconds:
    Minimum = 2ms, Maximum = 4ms, Average = 3ms
```

The command participates fully in the pipeline:

- **Redirection**: `ping 8.8.8.8 > ping.txt` writes the plain-text report to
  an SD file (ANSI colour is stripped for redirected output).
- **Pipes**: `ping 192.168.1.1 | find "Reply"` feeds the reply lines to the
  next stage.
- **Chaining**: `ping 8.8.8.8 && echo network_up`, `ping 10.0.0.1 || echo down`.
- **Batch files / AUTOEXEC.BAT**: `if errorlevel 1 goto nolink` works exactly
  as in DOS; the session runs on its own task and the worker task blocks only
  for a bounded total (`count` × (timeout + interval) + margin), so it never
  hangs.

A count above 10 is clamped with a warning; timings and packet loss are
reported in classic `Sent/Received/Lost` + `Minimum/Maximum/Average` form.

### dns <hostname> (alias nslookup)

Resolves the A records of a hostname through lwIP DNS and prints the IPv4
address list.

```
dns example.com
nslookup example.com
```

- **ERRORLEVEL 0** — resolved at least one A record
- **ERRORLEVEL 1** — could not resolve, or Wi-Fi is not started
- **ERRORLEVEL 2** — usage error

Redirectable and piped like any other command: `dns example.com > dns.txt`.
With this build's lwIP DNS cache (`CONFIG_LWIP_DNS_MAX_HOST_IP=1`) a name
normally resolves to a single A record.

### tcpterm <host> <port> [/t:secs] [text...]

One-shot TCP request/response session (the modern Datacomm: the 95LX spoke
RS-232/modem; this board has no RS-232 peer, so the wire endpoint is TCP). It
resolves the host, connects with a bounded budget, sends one request, half-
closes, and prints the reply. Owned by `components/networking/tcpterm.c`
(the same module that owns `ping`/`dns`/`httpget`).

- `text...` joins as the request payload with `\r` `\n` `\t` `\\` escapes, so
  an HTTP probe reads naturally.
- With no text, the active `< file` or pipe stage feeds the request instead
  (assembled before the call), so `type req.txt | tcpterm host 80` works.
- `/t:secs` sets the idle timeout (default `P4_CONFIG_TCP_IDLE_TIMEOUT_MS`,
  5 s), refreshed per received byte; the connect budget is
  `P4_CONFIG_TCP_CONNECT_TIMEOUT_MS`.
- Replies print sanitized like `httpget` bodies **except** that ESC passes
  through, so a remote terminal's SGR colours render on screen and over
  serial; other control bytes become `.`.
- The session ends with a `[tcpterm: host:port closed, N byte(s) in M out]`
  summary. Requires an active Wi-Fi connection.

```
tcpterm 127.0.0.1 80 /t:10 GET / HTTP/1.0\r\n\r\n
echo "PING" | tcpterm 192.168.1.50 5000
tcpterm example.com 80 "HEAD / HTTP/1.0\r\n\r\n" > head.txt
```

ERRORLEVEL: 0 session completed, 1 resolve/connect/send/Wi-Fi failure, 2 usage.

### httpget <url> [localfile] (alias: wget)

Fetch an `http://` or `https://` URL through the single HTTP owner in
`components/networking` and either print the body to the transcript or save it
to SD. TLS uses the user CA store when loaded, the Mozilla bundle otherwise.
Redirects follow `P4_CONFIG_HTTP_FOLLOW_REDIRECTS`; the body is buffered in PSRAM
up to `P4_CONFIG_HTTP_MAX_BODY_BYTES`. A `user:pass@host` URL enables HTTP Basic
auth. Without a file the body prints bounded (`P4_CONFIG_HTTP_PRINT_BODY_BYTES`)
and sanitized; `httpget url > file` stays redirectable.

Options (any order, before or after the URL):

```
/h:NAME=VALUE     Extra request header (repeatable, max 4)
/post NAME=VALUE  Send an application/x-www-form-urlencoded POST (repeatable)
/stream [file]    Stream the response instead of buffering it
/cookie           Show the persisted cookie jar
/cookie clear     Delete every stored cookie
```

- `/stream` with no file streams to the transcript (bounded like a normal body);
  with a file it writes the response as it arrives, removes a partial file on
  failure, and bypasses the in-RAM body cap.
- The cookie jar is filled automatically from `Set-Cookie` response headers,
  scoped by request host, and replayed as `Cookie` on later requests. It is
  persisted at `sd:/HTTPCOOK.TXT` (one `domain<TAB>name<TAB>value` line per
  cookie) and reloaded lazily, so cookies survive a reboot.
- `/post` and `/stream` are mutually exclusive.

```
httpget http://example.com/ > page.txt
httpget /h:X-Trace=bench http://host/api status.json
httpget /post user=alice /post pass=secret http://host/login
httpget /stream http://host/big.bin
httpget /stream sd:/BIG.BIN http://host/big.bin
httpget /cookie
httpget /cookie clear
```

ERRORLEVEL: 0 on HTTP 2xx, 1 on a network/HTTP failure, 2 on usage.

### download <url> <path> [/resume] [/progress]

Stream an HTTP(S) resource straight to the SD card with progress and resume,
through the ONE HTTP client (`networking_http_get_stream_ex`) and the ONE
guarded SD session (`shell_sd_begin`/`shell_sd_end`). There is no second
downloader.

| Form | Meaning |
|------|---------|
| `download <url> <path>` | Stream `url` to `path` (cwd-relative, resolved like any file verb). With no `path`, the last URL segment is sanitised into the public `P4_CONFIG_DOWNLOAD_DIR_NAME` directory (default `sd:/DOWNLOAD/`). |
| `download <url> <path> /resume` | Send `Range: bytes=<offset>-` and append, continuing an interrupted transfer instead of restarting it. |
| `download <url> <path> /progress` | Print a bounded progress line (written/total bytes) at most every 200 ms. |

- The destination directory is created on demand; a partial file is removed on
  failure so it is never mistaken for a complete one.
- Requires Wi-Fi for an `http(s)` URL; local `sd:` sources are not downloaded.
- ERRORLEVEL: `0` saved, `1` fetch/write failed, `2` usage.

```
download https://example.com/big.zip sd:/DOWNLOAD/big.zip /progress
download https://example.com/big.zip sd:/DOWNLOAD/big.zip /resume
```

### browser [<url> | live <url> | live stream <url> [cap] | back | forward | swipe <back|forward> | key <pageup|pagedown> | links | link <n> | js <id> | form <id> | css | vga <on|off> | canvas vga <id> | audio pcm <rate> <samples...> | gamepad <index> | snapshot save|load <slot> | cache [clear] | bookmark [add|del|list]]

The on-device browser. `browser <url>` fetches an `http(s)` page (same
HTTP/TLS/auth policy as `httpget`, including `user:pass@` Basic auth);
`browser <file>` reads an SD HTML file and renders it with no network at all.
Protocol-relative sources (`//host/path`, as real Wikipedia pages use) resolve
to `https://`. An `https://` load waits (bounded, 5 s) for a sane clock before
the TLS handshake, because certificate validation needs one; if the clock never
syncs the command reports the failure instead of connecting anyway. A page
larger than the `P4_CONFIG_BROWSER_PAGE_MAX_BYTES` fetch budget is refused with
that message, and a network image larger than the 64 KB image budget is skipped
with its alt text.
The page is parsed into a DOM tree, the `<style>` cascade is applied
(tag/class/id/attribute selectors, descendant/child combinators, specificity,
colour/background/alignment/weight/decoration), and **one shared DOM renderer**
lays out headings, paragraphs, nested lists, tables, pre, blockquotes, rules,
links, inline emphasis, and images. Images are fetched/read, decoded through the
**one image path** (BMP in `components/gfx`, PNG and JPEG in `components/imgdec`),
and drawn as a luminance-ramp ASCII grid (`P4_CONFIG_BROWSER_IMAGES`):
each pixel becomes one shade glyph from the shared `ANSI_IMAGE_RAMP` (which never
contains the LVGL recolor delimiter `#`, so no cell can lose its colour), coloured
with the nearest DOS palette entry; alt text is the fallback. Images nested
deeper than the render fetch cap (8 block levels) draw their alt text rather
than running the network stack inside the recursion - article figures sit near
the top and still load. A centered element
(`text-align: center`, inherited from `body`) shifts its whole block into the
page's content column.

**HTML5 subset (WHATWG HTML Living Standard + CSS Backgrounds 3).** This is a
deliberately small, text-mode implementation of the standards, not a claim of
full conformance:

- **`<main>` reader focus:** a fetched page that exposes `<main>` renders that
  subtree, so mobile-site navigation chrome does not consume the 80x25 viewport
  (this is what makes the real Wikipedia ESP32 article reachable).
- **Raw-text `<script>`/`<style>`:** their content is text until the matching
  close tag, so `<`, `>` and tag-like strings inside JS/CSS are not parsed as
  markup. A `<style>` comment is skipped, not folded into the first selector.
- **Nesting cap:** block nesting deeper than 32 is flattened to its text rather
  than recursed per level (the live Wikipedia page exhausted the shell worker's
  28 KB stack at the previous unbounded depth). Content is preserved.
- **CSS backgrounds:** `background-color` (and the colour part of the
  `background` shorthand) on any element, plus `background-image: url(...)` on
  the page. In the cell grid a background is drawn as solid block cells in that
  colour; glyph cells stay text, so content remains readable. The dump marks
  these cells and reads them as spaces, keeping page text copyable. Block fills
  are a TUI feature; ANSI surfaces (editor preview, `print` export, EPUB) keep
  the text colours they already support.
- **Canvas 2D (`<canvas>`):** `getContext('2d')` with `fillStyle`,
  `strokeStyle`, `globalAlpha`, `lineWidth`, `font`, `textAlign`,
  `textBaseline`, `save`/`restore`, `translate`/`scale`/`rotate`/
  `setTransform`/`resetTransform`, `fillRect`/`clearRect`/`strokeRect`,
  `beginPath`/`moveTo`/`lineTo`/`closePath`/`rect`/`arc`/`fill`/`stroke`,
  `fillText`/`strokeText`/`measureText`, and `canvas.width`/`height`. The
  backing store is PSRAM RGBA, capped at 320x200 and two canvases; the bitmap is
  snapshotted into the **same packed cell image** `<img>` uses, then rendered by
  the one DOM renderer. Alpha uses source-over compositing. Images/patterns/
  gradients/clipping/pixel access are present as no-ops or null so a page keeps
  running; they are documented limitations, not silent misrenders.
- **No-JS surfaces:** the editor's HTML preview, `print`-to-HTML and EPUB use
  the single-pass ANSI reader, which never executes scripts. A `<canvas>` there
  shows its **fallback content**, exactly as the HTML spec requires; the same
  page can be checked in the browser (bitmap) and in the reader (fallback text).
  There is one HTML renderer for cells and one ANSI reader for text; canvas and
  images cannot grow a second renderer.

Spec references: WHATWG HTML Living Standard §4.12.5 (the `canvas` element) and
§4.12.5.1 (2D rendering context) for the canvas model; CSS Backgrounds and
Borders Module Level 3 §2/§3 for background colour/image; CSS Color Module
Level 3 for the parsed colour subset. `apps/website/canvas.html` is the live
example and `s22_canvas` is the hardware gate (pixel + text assertions).

In-page JavaScript (`P4_CONFIG_BROWSER_JS`) runs `<script>` blocks and
`onload`/`onclick` handlers through the existing QuickJS engine. The DOM
bindings are `document.getElementById`/`body`/`title`/`write`, element
`textContent`/`innerHTML`/`style`/`getAttribute`/`setAttribute`/
`addEventListener`, `console.log`, and `fetch`; `<canvas>` additionally exposes
`getContext('2d')` and `width`/`height` (see the HTML5 subset above). A
`<button id="x">` with an
`onclick` registers a tappable link that runs `browser js x`.

`browser js <id>` dispatches that element's click handler and re-renders.
`browser links` lists every tappable region on the rendered page, numbered in
page order from 0 (each line is the command a tap would run). `browser link <n>`
follows region `n` synchronously: it resolves a relative `href` against the
current page and runs the resulting `browser ...` command, so a batch script
can read a page and follow a link on the next line. A tap on the glass uses the
same resolver. `#fragment`, `javascript:` and `mailto:` targets have no
navigable page and report an error (`browser: link n has no navigable target`).
`browser css` prints the parsed rules and the computed body/h1/th styles (a
diagnostic). The first render enters TUI mode so the page is visible;
`draw close` (or `tui fullscreen off`) returns to the transcript. After
rendering, `tui dump [from] [to] [/a]` reads the page back cell by cell;
`/a` may appear before or after the row range and appends the per-row colour
runs used by the suites. On a device, `PageUp`/`PageDown` scroll a whole visible
page through the existing `MODAL_KEY_PAGE_UP`/`MODAL_KEY_PAGE_DOWN` constants
and the same viewport/present path as Up/Down — no second scroll state or input
surface.

Caching (both in PSRAM, `components/browser/`):
- **Image cache** — the decoded cell grid per source URL. A hit skips both the
  network fetch and the PNG/JPEG decode, so re-renders and back/forward are cheap.
  A URL that could not be decoded (GIF, broken file, oversized photo) goes into
  a negative cache, so the same spacer image referenced dozens of times is not
  re-fetched per reference.
- **Page cache** — a whole rendered page (cells, link regions, address bar) per
  URL. A hit restores it by `memcpy`: no fetch, no parse, no render. This is what
  makes `browser back` / `browser forward` instant.
- `browser cache` prints the entry counts and byte totals; `browser cache clear`
  empties both. A page that was never rendered is never cached, and a failed fetch
  never evicts the page you were reading.

**Transport honesty and live fetch.** `networking_http_result_t` carries the
effective URL, Content-Encoding and redirect count (cap 6); the post-redirect URL
is the render/link base, browser-like Accept headers are sent, compressed bodies
are refused, a MIME/charset gate accepts UTF-8/Latin-1/CP1252, bounded HTTP error
pages render under a banner, a page with zero renderable cells fails, `<base
href>` is honoured, external scripts/stylesheets are fetched bounded, and
`browser form <id>` POSTs through the existing helper. Every open emits exactly
12 `browser.open.*` verdict lines. `browser live <url>` is the explicit opt-in
for a real network fetch on a `P4_WIFI_LIVE` board: it always refetches (a cache
hit would hide a changed page) and every refusal carries a concrete reason plus
a `browser.open.verdict=fail:reason=...` line. `browser live stream <url> [cap]`
streams the fetched body into the ONE bounded `sd:/BROWSER.LIVE` cache file.

**256-colour presentation.** `browser vga on|off` and `browser canvas vga <id>`
present images, CSS backgrounds and `<canvas>` output through the one
`gfx_vga_blit_rgb565` quantiser into the 256-colour indexed canvas while text
cells stay DOS; the cell-path baselines are unchanged.

**Page input and media.** `browser key pageup|pagedown` scrolls a whole visible
page through the existing `MODAL_KEY_PAGE_UP`/`MODAL_KEY_PAGE_DOWN` constants;
`browser audio pcm <rate> <samples...>` feeds a PCM buffer to page JS and
`browser gamepad <index>` exposes a gamepad; `browser snapshot save|load <slot>`
snapshots and restores the page state.

```
browser http://example.com/
browser http://user:pass@host/private.html
browser sd:/WEB/INDEX.HTML
browser links           # numbered tappable regions
browser link 3          # follow region 3 (relative href resolved here)
browser back
browser forward
browser swipe back      # gesture entry point (also `browser swipe forward`)
browser js go
browser css
browser form login
browser live https://example.com/page.html
browser live stream https://example.com/big.html 262144
browser vga on
browser canvas vga plot
browser key pagedown
browser snapshot save 1
browser snapshot load 1
browser cache
browser cache clear
browser bookmark add bench http://host/page.html
browser bookmark list
browser bookmark del bench
```

- Navigation history keeps the last `P4_CONFIG_BROWSER_HISTORY_MAX` URLs (150).
- Bookmarks keep `P4_CONFIG_BROWSER_BOOKMARK_MAX` name/URL pairs (32).
- Both persist under `sd:/BROWSER.HIST` and `sd:/BROWSER.BOOK`.
- Image cap `P4_CONFIG_BROWSER_IMAGE_MAX_BYTES` (64 KiB); grid
  `..._MAX_WIDTH`/`..._MAX_HEIGHT` (80x40 cells); script cap
  `P4_CONFIG_BROWSER_JS_MAX_BYTES` (16 KiB per page).
- A network fetch requires an active Wi-Fi connection; the failure path prints
  `Failed to fetch URL`. Local paths need no AP.
- The showcase app `apps/browser/BROWSER.BAT` opens `sd:/WEB/INDEX.HTML` (a
  dashboard: CSS table, BMP logo, JS event status) in the browser modal; the
  suite `s20_website` drives and captures the same page for
  [`docs/assets/browser-website.png`](docs/assets/browser-website.png).

ERRORLEVEL: 0 rendered, 1 fetch/parse failure, 2 usage.

### mcp <status|connect|tools|call>

Minimal MCP (Model Context Protocol) client over the shared HTTP transport.
`mcp connect <url> [token]` runs the JSON-RPC `initialize` handshake and the
`notifications/initialized` notification; `mcp tools` runs `tools/list`;
`mcp call <tool> [json]` runs `tools/call` (the JSON is the `arguments`
object). Responses are parsed by the one JSON reader and `error.message` is
surfaced as a failure. `mcp status` reports the session. The optional `token`
is stored for a future bearer header; the current transport uses the
networking TLS/auth policy. ERRORLEVEL: 0 ok, 1 failure, 2 usage.

### js <eval|run|call> ...

Run JavaScript through the embedded engine:

```
js eval <code>                      Evaluate inline code
js run <file.js>                    Run a script from SD
js call <file.js> <fn> [args_json]  Call one exported function
```

The engine exposes the console/UI/FS/network surface documented in `batch.md`
(`print`, `html`, `md`, `rssParse`, `tui.*`, `modal.*`, `batch.*`, `fs.*`,
`sys.*`, `http.get`, `gpio.*`, `audio.*`, `locale.*`, `errors.*`, `event.*`).
Output goes to the transcript, so redirection and pipes work like any other
command.

```
js eval "print('hello')"
js run sd:/SCRIPT.JS
js call sd:/SCRIPT.JS main "{}"
```

ERRORLEVEL: 0 success, 1 script error, 2 usage.

### net status|broker|connect|sub|pub|msg|onmsg|outbox|tls (event service)

Persistent MQTT 3.1.1 service (plaintext LAN, or TLS with `net tls on`): one background task in
`components/networking/netsvc.c` owns a single broker session while Wi-Fi
is associated, and pauses for OTA/sleep teardown. Batch reaches it through
these verbs; native apps through `applib_msg.h`. Inbound messages fan out
over the header plus an alarm-style async batch hook — never a private
loop. Publishes while offline journal to `sd:/NET/OUTBOX/` and flush
oldest-first on reconnect (QoS 1, at-least-once); `$pim/db/<name>` and
`$pim/alarms` payloads merge newer-wins through `components/pim`.

```
net broker mqtt.lan 1883             Remember broker coordinates (NET.INI)
net broker                           Show the stored broker (read-only)
net password                         Store the credential (hidden entry)
net tls on                           Use MQTT over TLS (port stays as set; 8883 is conventional, not automatic)
net tls off                          Back to plaintext (default)
net connect                          Enable the session (lazy task start)
net sub sensors/#                    Subscribe (RAM table, resent on reconnect)
net pub desk/lamp on                 Publish now, or journal when offline
net msg                              Show the last inbound message
net onmsg notify Arrived: $NET_TOPIC  Run a batch line per message
net status                           Session, subscription, TLS, and outbox counts
```

- `net broker <host> [port] [user]` persists coordinates; bare `net broker`
  shows the stored coordinates (read-only, echoed by `net status` as
  `net.broker:`); `net password` reads hidden (never echoed, never stored in
  history). Changing the broker applies on the next connect.
- `net sub <filter>` (`+`/`#` wildcards, at most 8); `net unsub <filter>`;
  `net subs [/b]` lists them.
- `net pub <topic> <text...>` journals first, then sends; the verdict line
  says `live` or `queued`. Bounded by `P4_CONFIG_NET_PUBLISH_MAX_BYTES`
  (16 KiB) and the outbox caps (64 records / 256 KiB).
- `net msg [/b]` prints the last arrival (`/b` emits the bare payload for
  scripts and pipes).
- `net onmsg <line...>` stores a RAM-only batch line run per arrival with
  `$NET_TOPIC`/`$NET_LEN` set; `net onmsg off` clears it. The payload itself
  is fetched with `net msg` inside the hook.
- `net outbox [/b]` reports depth; `net outbox purge` drops it.
- Mutating verbs refuse with `net: paused during OTA` while a C6 OTA owns
  flash; `c6ota` likewise refuses while the service is active
  (`net disconnect` first). Merges honor the device lock (locked drops
  inbound before surfacing).
- Requires Wi-Fi; without a broker the task backs off
  (`P4_CONFIG_NET_BACKOFF_BASE_MS` doubling to `P4_CONFIG_NET_BACKOFF_CAP_MS`).
- TLS (`net tls on`, persisted in NET.INI, shown as `net.tls:`) runs the same
  framing/resubscribe/outbox/pump driver over `esp_tls` with the `httpget` CA
  policy (user CA store when loaded, Mozilla bundle otherwise); plain TCP is
  the default and the fallback. Takes effect on the next connect. Live TLS
  handshakes still need bench time with a real broker (no TLS server was
  reachable from the lab).

ERRORLEVEL: 0 ok/queued, 1 failed (offline store full, no broker, OTA pause), 2 usage.

### chat host|peer|send|poll|log|clear|status|onmsg (board-to-board chat)

Minimal CLI chat between two P4MiniShell boards with **no external AP, broker, cable, or online service**. One board runs a hosted SoftAP (opt-in APSTA exception to the STA-only rule); the other joins via `wifi connect`. Both use the `chat` verb family. Read-only scope — no remote command execution.

```
chat host [ssid]          Start SoftAP host (default SSID: P4MiniShell-Chat)
chat host off             Stop host, restore STA-only mode
chat peer <host-ip>       Join host AP via `wifi connect` (SSID: P4MiniShell-Chat)
chat peer off             Disconnect from host AP
chat send <text...>       Send message to peer (POST /chat)
chat poll                 Fetch new messages since last poll (GET /chat?since=<seq>)
chat log                  Show full local message log
chat clear                Clear inbox and log
chat status               Show host/peer state (AP IP, peer count, seq)
chat onmsg <line>|off     Register /onmsg hook (runs on message receive)
```

Transport: HTTP over the SoftAP link.
- Host: `POST /chat` (raw text body → `ok <seq>`), `GET /chat?since=<seq>` (→ `seq\tfrom_ip\ttext` lines).
- Bounded inbox/log (`P4_CONFIG_CHAT_INBOX_MAX`, `P4_CONFIG_CHAT_LOG_MAX`), monotonic sequence.
- TX power cap (`P4_CONFIG_CHAT_AP_TX_POWER_QDBM` = 52 = 13 dBm) prevents USB brownout (verified 3/3).
- `/onmsg` hook exposes `CHAT_FROM`, `CHAT_TEXT`, `CHAT_LEN` env vars; bare `chat onmsg off` clears.

Examples:
```
chat host on                 (starts APSTA, prints AP IP: 192.168.4.1)
chat peer 192.168.4.1        (peer joins via wifi connect)
chat send hello peer
chat poll
chat log
chat status
chat host off
chat peer off
```

**Read-only scope:** No remote command execution. `/onmsg` hook runs a local batch line with message metadata only. No reverse shell, no remote `exec`.

**Opt-in exception:** `chat host on` temporarily lifts the STA-only Wi-Fi rule (`P4_CONFIG_CHAT_HOST_DEFER_PEER` allows deferred peer). `chat host off` restores STA-only.

ERRORLEVEL: 0 ok, 1 state/failure, 2 usage.

### epub open|close|info|toc|read|next|prev|goto|extract (EPUB e-book reader)

EPUB e-book reader for `.epub` files. Opens ZIP-based EPUB archives, parses OPF
metadata and spine, NCX/nav.xhtml table of contents, and renders chapters via the
HTML-to-ANSI renderer.

```
epub open <file.epub>     Open an EPUB file (closes any open book)
epub close                Close current EPUB
epub info                 Show metadata (title, author, language, etc.)
epub toc                  Show table of contents (with entry numbers)
epub read                 Render current chapter to ANSI
epub next                 Next chapter in reading order
epub prev                 Previous chapter in reading order
epub goto <n>             Go to chapter n (0-based spine index)
epub toc <n>              Jump to TOC entry n
epub manifest             List manifest entries with their extract index
epub extract <n> <file>   Extract resource (image, CSS, font) by manifest index
```

Navigation:
- Chapters follow the OPF spine order (linear reading order).
- TOC entries (from NCX or nav.xhtml) provide hierarchical navigation; a book
  without a TOC reports `epub: no table of contents` instead of failing.
- `epub goto <n>` moves by spine index; `epub toc <n>` jumps by the 0-based
  TOC entry number printed by `epub toc`. Each TOC entry is matched to its
  spine document when the book opens, so the jump lands on the chapter that
  contains it. TOC entries that do not resolve to a spine item are still
  listed but refuse the jump.
- `epub open` selects chapter 1 (spine index 0), so `epub read` works
  immediately after opening; `epub next`/`prev` move sequentially.
- The reader extracts into the card's shared temp directory
  (`storage_temp_dir()/epub`), not a hard-coded `/sd` path, so it works on
  either board and when the card is mounted elsewhere. The command worker
  stack is not used for the chapter/TOC tables.

Examples:
```
epub open sd:/book.epub
epub info
epub toc
epub goto 0
epub read
epub next
epub toc 3
epub close
```

**Read-only scope:** No modification of EPUB files. Resources (images, CSS) can be
extracted to SD card but not modified in-place. Chapter/cover art is decoded
through the ONE `imagefile` decoder and quantised through the one `gfx_vga`
path (`epub_render_chapter_art`), so an image panel uses the same 256-colour
palette as `gfx vga`/`image /vga` — never a second decoder or palette.

### video play|status|stop — bounded frame-sequence playback (v1.6)

`video` plays a sequence of image frames through the ONE `imagefile` decoder
and one TUI sampler; there is no second player or decoder. The source is either
a directory of `.bmp`/`.png`/`.jpg`/`.jpeg` frames (sorted by name) or a
plain-text manifest with one frame path per line (`#`/`;` comments blank lines).

| Form | Meaning |
|------|---------|
| `video play <dir\|manifest> [/fps:N] [/loop] [/tui] [/vga] [/b]` | Play the sequence. `/fps:N` sets the frame rate (bounded), `/loop` repeats, `/tui` presents through the one TUI cell sampler instead of the gfx canvas, `/vga` (v1.7) quantises each frame through the one `gfx_vga` path into the 256-colour indexed canvas, and `/b` prints bare machine status lines. |
| `video status [/b]` | Print `state=... index=... frames=... fps=... played=... loops=...`; `/b` is the bare line for scripts. |
| `video stop` | Request a stop at the next frame boundary. |

- Playback runs on the module's own task; the command returns immediately and
  `video status` reports progress. Frame count, rate and loop are bounded by the
  `P4_CONFIG_VIDEO_*` caps.
- ERRORLEVEL: `0` accepted/playing, `1` playback failure, `2` usage.

```
video play sd:/MOVIES/SCENES /fps:12 /loop
video play sd:/MOVIES/manifest.txt /tui
video status
video stop
```

### rss list|add|remove|enable|interval|refresh|read|open|reset|import|export|set (RSS reader)

RSS 2.0 / Atom 1.0 / JSON Feed reader. Subscriptions live in `sd:/RSS/SUBS.INI`
(one pipe-separated record per feed) and read/unread state in `sd:/RSS/READING`;
both are hand-editable. OPML is the interchange format (`rss import`/`rss export`).

```
rss list                       Show subscriptions: interval, last fetch, title
rss add <name> <url> [user] [token]
                               Subscribe (Basic auth when user/token are given)
rss remove <name>              Unsubscribe
rss enable <name> <on|off>     Include or exclude a feed from polling
rss interval <name> <minutes>  Per-feed poll interval (0 = the CONFIG.SYS default)
rss refresh [name]             Fetch now (every enabled feed when omitted)
rss read <name> [n]            Render an item (n, or the first unread)
rss open <name> [n]            Open an item's link in the browser
rss reset <name>               Mark every item read
rss import <file.opml>         Merge an OPML list (existing names are untouched)
rss export [file.opml]         Write an OPML list (default sd:/RSS/FEEDS.OPML)
rss set <key> <value>          Runtime: autopoll|interval|retention|saveread
```

Storage and state:
- `sd:/RSS/SUBS.INI` holds one `NAME|URL|TYPE|USER|TOKEN|ETAG|MODIFIED|FETCHED|ENABLED|INTERVAL|TITLE`
  record per feed. `FETCHED` is unix seconds; `TYPE` is 0=none, 1=basic, 2=bearer.
- `sd:/RSS/READING` holds `NAME|HASH`, where HASH is a 64-bit FNV-1a of the item
  guid (falling back to the link). Hashing keeps the table bounded at
  `P4_CONFIG_RSS_READ_MAX` entries instead of storing whole guids in RAM.
- Conditional GET is used when the server sends `ETag` or `Last-Modified`, so an
  unchanged feed costs no body download.
- Feed tokens are persisted (the feed needs them) but never printed, logged or
  echoed; `rss list` shows the auth type only. `rss export` writes them to the
  OPML file and says so.

CONFIG.SYS directives (persistent): `RSS_INTERVAL` (minutes, default 60),
`RSS_AUTOPOLL` (ON/OFF, default OFF), `RSS_RETENTION` (items kept, default 200),
`RSS_SAVEREAD` (ON/OFF, default ON). `rss set` changes the same tunables for the
current session only.

Examples:
```
rss add news https://example.com/feed.xml
rss refresh news
rss read news
rss open news 1
rss export
```

ERRORLEVEL: 0 ok, 1 state/failure, 2 usage.

### httpd start | httpd stop | httpd status

Drives the HTTP file server that shares the SD card over the Wi-Fi link.

- `httpd start` — starts the server on `P4_CONFIG_HTTPD_PORT` (80). Refuses
  (ERRORLEVEL 1) when Wi-Fi is not connected.
- `httpd stop` — stops the server.
- `httpd status` — reports state (stopped/running/failed), port, auth on/off,
  docroot, open/max sockets, request count, and SD mount state.

The server maps URL paths onto files under the SD mount point; directories
return an HTML listing (bounded by `P4_CONFIG_HTTPD_LISTING_MAX`), files are
streamed with a Content-Type chosen from the extension, and unknown paths
return 404. `..` path traversal is refused with 400. When
`P4_CONFIG_HTTPD_AUTH_USERNAME` is non-empty, requests must send HTTP Basic
credentials (401 + `WWW-Authenticate` otherwise). The server auto-starts when
the station receives an IP and stops on disconnect
(`P4_CONFIG_HTTPD_AUTOSTART`).

**ERRORLEVEL:** 0 on success, 1 on failure (e.g. `httpd start` without a
connection), 2 on usage.

### netstat

Reports the network state by walking lwIP: the interface list (state, IPv4,
netmask, gateway, MTU, MAC), active TCP connections (local/remote `ip:port`
and state), TCP listeners, and UDP endpoints. Read-only, bounded by
`P4_CONFIG_NETSTAT_ROW_MAX`.

### ipconfig

Reports the full per-interface IP configuration: state, MAC, IPv4, netmask,
gateway, MTU, the default-route marker, and the configured DNS servers.

Examples in a batch file:

```
httpget https://example.com/api/v1/status > srv.json
if errorlevel 1 echo server_down
httpget https://example.com/page.html page.html && echo downloaded
```

**Redirection and pipes.** Output goes through the transcript appenders, so
`httpget url > file` captures the printed header + body and
`httpget url | find "200"` pipes it. For the complete untruncated body, use
the localfile form rather than `>` redirection.

**Config.** `P4_CONFIG_HTTP_TIMEOUT_MS` (default 15 s), 
`P4_CONFIG_HTTP_MAX_BODY_BYTES` (512 KiB PSRAM cap; larger responses are
refused with a clear error), `P4_CONFIG_HTTP_FOLLOW_REDIRECTS` (1 = follow up
to 3 redirects), and `P4_CONFIG_HTTP_USER_AGENT`. All HTTP/TLS code lives in
`components/networking/`; no socket, mbedTLS, or esp_http_client call exists
outside it. Requires an active Wi-Fi connection (`wifi connect` first); with
no connection it prints a clear DOS-style error and sets a non-zero
errorlevel. Timeouts are bounded so the worker task is never hung.

## Bluetooth Commands

| Command | Description |
|---------|-------------|
| bluetooth status | Colour-coded report: hosted readiness, controller, NimBLE, sync, scan, advertising (with active name), C6 firmware version, last error |
| bluetooth scan [limit] | Bounded BLE scan (default 8 s) through hosted NimBLE on C6; prints name + address + RSSI sorted strongest-first, up to `limit` (default 8) |
| bluetooth enable | Initialize the hosted controller + NimBLE host and report readiness (idempotent; scan/advertise also bring it up on demand) |
| bluetooth advertise on [name] | Start non-connectable BLE advertising. `name` is session-only (RAM-only, never persisted); without it the configured default name is used. Re-issuing it while an advert is running stops and restarts it instead of failing |
| bluetooth advertise off | Stop BLE advertising |
| bluetooth connect XX:XX:XX:XX:XX:XX | Connect to a BLE HID keyboard/mouse (BLE central). Discovers the HID service (0x1812), subscribes to reports, and routes keystrokes to the shell input line; the on-screen keyboard hides while connected |
| bluetooth disconnect | Disconnect the current BLE HID device |
| bluetooth mouse on | Echo BLE mouse motion to the transcript (wheel scrolls regardless) |
| bluetooth mouse off | Silence BLE mouse motion echo (default) |
| bluetooth mouse cursor <on\|off> | Track motion with a visible cursor (shared with USB; default off) |
| bluetooth mouse click <on\|off> | Deliver button-1 presses as taps (shared with USB; default off) |
| bluetooth chat on [name] | Start a connectable GATT chat server (service `0xFFF2`: RX `0xFFF3` write, TX `0xFFF4` notify). Reuses the one GATT table; registration happens before NimBLE starts so the handles are real |
| bluetooth chat off | Stop the chat server and disconnect its peer |
| bluetooth chat join XX:XX:XX:XX:XX:XX | Connect as the GATT client, discover the chat service/characteristics, subscribe to TX notifications and become ready to send |
| bluetooth chat send <text> | Send one message to the connected peer (server: notify TX; client: write RX). Capped to the negotiated ATT MTU minus 3 bytes |
| bluetooth chat status | Report server/client role, peer address, MTU, RX/TX handles and message counters |
| bt ... | Alias for bluetooth command family |

> **Architecture (hard rule):** this board is a BLE/USB HID *host* only — it
> uses keyboards and mice, it never becomes one. The only peripheral role is
> the P4MiniShell chat GATT service above; there is no peripheral/device HID
> mode and none is planned.

### Bluetooth Lifecycle
- The hosted controller and NimBLE host initialize once on first use
- Subsequent scan/advertise/connect commands reuse active session
- Hosted NimBLE VHCI on ESP32-C6 over ESP-Hosted SDIO
- The NimBLE host pools are allocated from PSRAM
  (`CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL=y`): internal DRAM is fully committed by the
  display buffers, ESP-Hosted SDIO and the USB host, so the IDF default
  (`..._INTERNAL`) leaves `ble_buf_alloc()` without a contiguous block and the host never
  initializes. Bring-up is retried once (`P4_CONFIG_BT_INIT_RETRIES` /
  `P4_CONFIG_BT_INIT_RETRY_DELAY_MS`) because the C6 BT service shares its SDIO link with
  Wi-Fi
- `bluetooth scan` is always bounded by `P4_CONFIG_BT_SCAN_DURATION_MS`, so it
  always terminates and the worker task never hangs
- `bluetooth connect` acts as a BLE central: it stops any scan/advertising, connects with
  `P4_CONFIG_BLE_CONNECT_TIMEOUT_MS`, negotiates the MTU (`P4_CONFIG_BLE_MTU`), and discovers the
  HID service through the NimBLE GATT client. It prefers the HID Report characteristic (0x2A4D)
  (boot-keyboard interpretation only for exact 8-byte reports; report-protocol
  devices need report-map parsing and are ignored rather than misread), then
  falls back to Boot Keyboard Input (0x2A22) and Boot Mouse Input (0x2A33); the CCC (0x2902) is written to enable
  notifications. Incoming boot-protocol reports are routed to the shell through the same input
  path as USB HID (`bluetooth_keyboard_input` host-ops callback), so a BLE keyboard types into
  the prompt and hides the on-screen keyboard exactly like a wired one. Mouse
  wheel scrolls the transcript through the `bluetooth_mouse_scroll` host op
  (same convention as USB); motion/buttons echo only with `bluetooth mouse on`.
  `bluetooth status` shows the connected device name/address.
- **Board-to-board chat:** `bluetooth chat on` registers the 0xFFF2 service
  (RX 0xFFF3 write, TX 0xFFF4 notify, plus the Device Information/status
  services) and advertises connectably. The services must be added before the
  NimBLE host starts, because `ble_gatts_start()` builds the ATT database
  inside `ble_hs_start`; adding them after sync leaves an empty database. The
  client half discovers the service, subscribes to TX (CCCD 0x2902), exchanges
  MTU (256 on the bench), and writes RX. Incoming messages are printed as plain
  `[bt] ...` text, so a remote `@R` palette sequence cannot inject colours.
  No Wi-Fi, AP, broker or cable is involved.

## USB Commands

| Command | Description |
|---------|-------------|
| usb status | Show USB host, MSC, and HID state (plus the `usb.msc.automount` flag) |
| usb ls [path] | Mount MSC drive at /usb0 and list files |
| usb mount [N] | Mount MSC slot N (`/usbN`); slot 0 when omitted |
| usb keyboard on | Enable transcript echo for HID boot keyboard |
| usb keyboard off | Disable keyboard transcript echo |
| usb mouse on | Enable transcript echo for the HID mouse (coalesced to ~10 lines/s: a 1 kHz mouse must not bury the UI; wheel notches and button edges are immediate) |
| usb mouse off | Disable mouse transcript echo |
| usb mouse desc | Dump the connected mouse's HID report descriptor (hex) for diagnostics |
| usb mouse layout | Print the decoded report map (button/X/Y/wheel byte, bit and width, report ID) |
| usb media layout | Print the Consumer Page (media-key) report map, counters and last usage |
| usb media desc | Dump the captured media-interface report descriptor |
| usb mouse cursor <on\|off> | Track motion with a visible cursor (shared pointer with BLE; default off) |
| usb mouse click <on\|off> | Deliver button-1 presses as taps at the cursor (shared; default off) |
| usb mouse move <x> <y> | Place the cursor at native-panel pixels (clamped; needs cursor on) — serial cursor simulation |
| usb mouse click [ms] | Synthesize one click at the cursor (default 80 ms hold, max 2000; needs click on; refused while a button is held) |
| usb userial status | Report the open CDC-ACM serial device (or none) |
| usb userial open <vid:pid> [baud=..] [data=..] [parity=..] [stop=..] | Open a CDC-ACM/virtual-COM device |
| usb userial close | Close the open device |
| usb userial send <text...> | Write to the device (or the `< file` / pipe source) |
| usb userial recv [/n] | Drain the RX ring (up to `n` bytes) to the transcript |
| usb userial term [/t:secs] [/raw] | VT100 terminal on the TUI grid (ESC exits, idle timeout; /raw = legacy transcript) |

### HID mouse cursor + click (shared USB/BLE pointer)
Both transports feed one display-owned LVGL pointer indev with native-panel
deltas (LVGL rotates them like touch). Motion tracking and button-1 tap
delivery are enabled automatically when a mouse attaches, so a plugged mouse
does not need a command; `usb mouse cursor off` / `usb mouse click off` turn
either off for the session. A tap behaves exactly like a touch tap (modal
buttons, list rows, transcript anchors). The right button is delivered as
Esc: it dismisses a modal/pager/editor and clears the shell input. Cursor and
click are one shared state: `usb mouse` and `bluetooth mouse` toggle the same
switches. `usb status` reports them (`usb.hid.mouse.ptr:
cursor=on click=off x=512 y=300`, native pixels). Cursor size is
`P4_CONFIG_MOUSE_CURSOR_PX`.

The mouse interface runs **report protocol**, and the HID report descriptor is
decoded into the button/X/Y/wheel field map (`components/usb/usb_hid_layout.c`,
host-tested). Boot protocol has no wheel byte at all, so a boot-only host cannot
scroll; the decoded map supports 16-bit axes, report IDs, padding and an 8-bit
wheel. A wheel notch scrolls the transcript regardless of the cursor/click
switches. The right button has no LVGL pointer meaning, so a press edge is
delivered as **Esc** (dismiss a modal/pager/editor, cancel input) instead of
being dropped. `usb mouse desc` dumps the descriptor and `usb mouse layout`
prints the decoded offsets; `usb.hid.mouse.events` counts motion/left/right/
wheel reports for hardware verification.

A composite device can expose a keyboard interface that never types (gaming
mice often do). The on-screen-keyboard auto-hide therefore keys off a **real key
report** (`usb.hid.keyboard.typed: yes`), not mere enumeration, so plugging such
a mouse does not take the OSK away.

**Media keys.** A composite keyboard's Consumer Page (0x0C) interface is
opened alongside the typing interface and decoded as either a 16-bit usage
array or variable one-bit usages (`usb media layout` / `usb media desc`
show the map and descriptor). Volume Up/Down change the speaker volume,
Mute/Unmute restore the previous level, and Play/Pause pauses active
playback or reports that no media is loaded; every action shows a header
notification. Only one keyboard and one media interface are claimed, so a
composite keyboard's extra HID interfaces cannot exhaust the DWC endpoints
(the P4 USB DMA buffers live in PSRAM).

Serial cursor simulation needs no physical mouse: with the switches on,
`usb mouse move <x> <y>` places the cursor (native panel pixels — read them
from `sysinfo`'s `native W x H`, not the logical display size) and
`usb mouse click [ms]` presses/releases at the tracked point through the
same indev (and transcript link hit-testing) as HID reports. The harness
wraps these as `Device.cursor_move/cursor_click` (see [`harness.md`](harness.md)).

### USB MSC drives (`usb:/`, `u:`/`v:`/`w:`/`x:`)

Up to `P4_CONFIG_USB_MSC_MAX_DEVICES` (default 4) USB sticks mount side by
side at `/usb0`..`/usb3`, reachable as `usb:/` (slot 0), `usbN:/`, or the DOS
drive aliases `u:` (slot 0), `v:`, `w:`, `x:`. `usb mount [N]` mounts one slot
on demand; `usb ls [path]` resolves first, so `usb ls v:/logs` just works;
`CONFIG.SYS DEVICE=USB` sets automount so arrivals mount by themselves
(`usb.msc.automount: on` in `usb status`). The whole file-verb surface from
Text and Directory Utilities works on these paths with no extra steps, and
`dir` prints the DOS free-space trailer from the stick itself.

Limits, all deliberate: no working directory on USB (`cd usb:/` is refused —
use absolute paths), trash stays on SD (`del`/`rd` on USB delete directly),
`attrib` on USB only shows/sets `R`, and the raw `disk` family stays SD-only
(sticks are addressed as files, not disks).

### usb userial - USB CDC-ACM serial

Raw serial to external gear (GPS pucks, microcontrollers, scopes, serial
consoles) that presents a CDC-ACM / virtual-COM interface. One open device at
a time. The class driver and RX ring live in `components/usb/userial.c`; the
verbs live in `components/command/userial_commands.c` and use only the byte
API, so the `usb` component stays a leaf.

- `usb userial open 303a:1001 baud=9600 parity=E` — the VID/PID is hex; the
  open blocks up to `P4_CONFIG_USERIAL_OPEN_TIMEOUT_MS` for a matching device,
  then applies the line coding (default 115200 8N1).
- `usb userial send hello` or `type cmd.txt | usb userial send` — inline text
  wins; otherwise the `< file` / pipe source feeds the write.
- `usb userial recv` — drains up to `P4_CONFIG_USERIAL_RING_BYTES`; replies
  print sanitized (ESC passes for remote SGR colours).
- `usb userial term` — VT100 screen on the TUI grid (80x25): remote SGR
  colours, cursor motion (CUP/CUU/CUD/CUF/CUB), erase (ED/EL), save/restore,
  show/hide cursor, and the alt-screen buffer render into the grid, which
  scrolls instead of clamping at the last row. Split escape sequences across
  RX reads are reassembled (`P4_CONFIG_VT100_PENDING_BYTES`). Keys pump to
  the device (Enter goes as CR, ESC exits); the idle timeout (`/t:secs`,
  default `P4_CONFIG_USERIAL_TERM_IDLE_MS`) still applies. `/raw` keeps the
  legacy sanitized-transcript passthrough; `P4_CONFIG_VT100_ENABLE=0` makes
  `/raw` the default. Refuses headless (needs a key source). File transfer
  stays on the existing verbs — `send`/`receive` (USB-serial console) and
  `usb userial send`/`recv` (CDC-ACM device).

ERRORLEVEL: 0 ok, 1 no device/open failure/SD or write error, 2 usage.

### USB Keyboard Auto-Detect
- Plug in a USB HID keyboard to automatically type commands into the shell
- On-screen keyboard is automatically hidden when USB keyboard is detected
- On-screen keyboard is restored when USB keyboard is unplugged
- Full US keyboard layout supported: letters, numbers, symbols, keypad, navigation keys, function keys
- Modifier keys (Shift, Ctrl, Alt, GUI) are tracked for proper character mapping
- Special keys: Enter (submit command), Backspace, ESC (clear line), Tab, arrows (cursor/history), Delete, Home, End
- Use `keyboard show` to force the on-screen keyboard visible even with USB keyboard attached
- Use `keyboard hide` to hide it again; auto-detect resumes on next plug/unplug event

### Foreground break (Ctrl+C / Stop button)
A runaway foreground job (`for` loop, `delay`, runaway batch) stops
cooperatively with `^C`, exactly one message per press:

- **USB Ctrl+C** with no key-wait active requests the break (a running
  command unwinds at the next batch line, `for` body, or 100 ms `delay`
  chunk); at an idle prompt it clears the input line, DOS-style.
- **Input-row Stop button** (touch) shows only while a command runs and
  requests the same break; it stays hidden in editor/app/TUI modes.
- Key-wait sessions own their keys: a remote `term` session still receives
  `^C` (ESC exits), `pause`/`choice`/`menu` answer normally, the editor
  keeps Ctrl+C for copy, and reverse-search keeps its keys.
- One break unwinds the whole foreground job (`delay: stopped` inside
  `delay`, `^C` elsewhere); background jobs still stop via `taskkill`.

## SD Tools

| Command | Description |
|---------|-------------|
| sd | Show SD status and available subcommands |
| sd info | Mount SD; report card metadata, root availability, and filesystem total/used/free |
| sd ls [path] | List directory with full long filenames, entry types, sizes |
| sd stat <path> | Show resolved path, type, size, mode for file/directory |
| sd cat <path> [max_bytes] | Text-safe file preview (1-8192 bytes, non-printable sanitized) |
| sd mount | Mount the SD card, clearing the eject latch so a re-inserted card works without rebooting |
| sd eject / sdeject | Safe unmount before card removal |

## TLS Trust Store Commands

| Command | Description |
|---------|-------------|
| certs [info] | Show trust store status: SD availability, global CA store state, PEM/DER file counts and buffer size |
| certs list | List all certificate files in sd:/CERTS/ |
| certs add <file> | Import a PEM or DER CA certificate into sd:/CERTS/ (DER is validated + converted; store reloads automatically) |
| certs remove <name> | Remove a certificate file from sd:/CERTS/ (the bundle itself is refused; store reloads automatically) |
| certs rebuild | Concatenate everything (PEM as-is, DER converted, bundle skipped) into sd:/CERTS/BUNDLE.PEM |
| certs clear | Clear the loaded trust store from memory (SD files untouched; reboot reloads) |
| certs reload | Re-scan sd:/CERTS and re-load the global CA store |

### TLS Trust Store Lifecycle
- `certs` manages a certificate store on the SD card (sd:/CERTS/) that extends the
  compiled-in Mozilla CA bundle for HTTPS verification.
- At boot, `certs_load_sd_store()` scans sd:/CERTS/, concatenates all .pem files
  and validated+converted .der files (DER is parsed by mbedTLS first; garbage
  is skipped with a warning) into a PSRAM buffer, and registers it with
  mbedTLS via `esp_tls_set_global_ca_store()`. The combined BUNDLE.PEM is
  never ingested back. httpget, c6ota, CardDAV, and MQTT-TLS then prefer this
  user store over the compiled bundle.
- `certs add <file>` copies a PEM or DER certificate into the store and
  reloads automatically (same for `remove`); the reload line reports the new
  counts. `certs rebuild` concatenates everything (PEM as-is, DER converted)
  into BUNDLE.PEM, skipping the bundle itself.
- `certs clear` frees the loaded store from memory *and* releases the mbedTLS
  global CA store (peer verification can never run against freed memory);
  `certs reload` re-scans and re-loads. A reboot also reloads from SD.

## C6 OTA Commands

### c6ota <source>
Perform ESP-Hosted SDIO OTA update for ESP32-C6.

Sources:
- sd:/path/to/firmware.bin - Load image from SD card
- http://host/path or https://host/path - Download then transfer
- default - Auto-load esp32c6_hosted_slave.bin or network_adapter.bin from SD root
  (push the per-board app image there with `apps/push_c6.py <COM_PORT>`; it
  auto-detects the board and writes `sd:/esp32c6_hosted_slave.bin`)

### OTA Flow
1. Validate source and show factory warning if needed (v2.3.0)
2. For HTTP/S: wait for Wi-Fi, download full image
3. Validate ESP-IDF app header (magic 0xE9 + chip ID 0x000D)
4. Prompt: WARNING: This will reboot the C6. Type YES to continue
5. Stop Wi-Fi, keep hosted transport alive
6. Transfer in 1200-byte chunks over SDIO
7. Progress: C6 OTA: XX% (YYYY KB / ZZZZ KB) every 5%
8. Success: C6 OTA completed successfully! Type reboot to activate new firmware.
9. Restore Wi-Fi on failure, request post-OTA restore on success

## BASIC-to-DOS Batch Mapping (FX-870P / VX-4)

The CASIO FX-870P/VX-4 BASIC command surface is provided through the existing
DOS-style batch language. Each verb maps to a DOS command (`calc`, `for /f`,
and `set /p < file` are the new additions that carry the math, file-input, and
string functionality):

| BASIC | DOS mapping |
|-------|-------------|
| ABS, ACS, ASN, ATN, COS, SIN, TAN, HYP, SQR, EXP, LN, LOG, FACT, NCR, NPR, INT, FIX, FRAC, ROUND, SGN, MOD, PI, RAN#, POL, REC, DMS/DMS$, VAL/VALF, STR$, HEX$, ASC, CHR$, LEN, LEFT$/MID$/RIGHT$ | `calc` functions |
| AMP_H (`&H` hex) | `calc &H..` / `0x..` literals |
| ANGLE | `calc /deg` / `calc /rad` / `calc /angle` |
| BEEP | `beep` |
| CHAIN, GOSUB, RETURN | `call`, `call :label`, `goto :eof` |
| CLEAR | `setlocal`/`endlocal` (scope restore) |
| CLS | `cls` / `clear` |
| DATA, READ, RESTORE | `for /f` over a data file; `set /p v=< file` |
| DELETE, KILL | `del` / `erase` |
| EDIT | `edit` |
| END | `exit /b` (end of the current batch file) |
| FILES | `dir` |
| FOR/NEXT | `for %%v in (…) do` (NEXT is the closing `)`) |
| GOTO | `goto` |
| IF/THEN/ELSE | `if cond (cmd) else (cmd)` |
| INPUT | `set /p` |
| INPUT#, LINE INPUT# | `set /p v=< file` / a pipe stage |
| LET | `set NAME=value` |
| LIST | `type file` / `findstr /n "^" file` |
| LOAD | `call file.bat` |
| MERGE | `copy` / `append` / `>>` |
| NAME | `ren` / `rename` |
| ON ERROR, RESUME | `if errorlevel N`, `\|\|`, `if not exist` |
| PRINT | `echo` |
| PRINT#, WRITE# | `write` / `append` / `>` / `>>` |
| REM | `rem` / `::` |
| RUN | invoke the `.bat` by name at the prompt |
| SAVE | `write` / `edit` (persist to SD) |
| STOP | `pause` |
| SYSTEM | `reboot` |
| VARLIST | `set` |
| TRON/TROFF | `echo on` / `echo off` |

Not applicable to this firmware (no stub, no equivalent): `LLIST`/`LPRINT`
(no printer), `MODE` (covered by
`display`/`keyboard`/`power`), `PASS` (no program lock), `DEFCHR$` (LVGL
fonts, not a character LCD). The `debug` family provides `mem`/`peek`/`poke` (YES-gated), so `DEFSEG`/`DEFM`/`PEEK`/`POKE`/`PBLOAD`/`PBGET`
(no memory pokes; hardware access is `gpio read`/`set`), `CALC$`/`CALCJMP`
(internal calculator ROM), `RENUM` (batch has no line numbers), `CONT` (no
program suspension), `VERIFY` (FATFS write verification is not exposed),
`OPEN`/`CLOSE`/`EOF` (batch files auto-open/close; `for /f` handles end of
file), `NEW` (no in-memory program; a fresh shell session), `DSKF` (reported
by `chkdsk`).

## Hardware Commands (verified)

## Runtime Notes

- sd ls shows full long filenames (FATFS LFN, 255-char limit, UTF-8)
- Directory listings bounded to 128 entries per directory
- Directory recursion (`dir /s`, `tree`, `chkdsk /F`) bounded to 8 levels
- sd cat preview bounded to 8192 bytes
- **Recursive walkers keep their per-level buffers on the heap**, not the worker task stack.
  `dir /s`, `tree`, and `chkdsk /F` each release one level's buffer before descending, so
  memory use stays flat with depth and the 28 KB command task stack is never at risk.
- **Free-space guardrails**: writes that would leave under 64 KB free are refused before any
  file is opened, so an overwrite cannot destroy existing contents and then fail
- **`format` requires interactive confirmation** and refuses to run when no key source is
  attached, so it can never execute unattended from a batch file
- **`chkdsk` is read-only** and never rewrites FAT structures
- SD VO4 LDO acquired at 3300 mV before mounts (no ldo warning spam)
- Commands run on worker task (prevents LVGL stack overflow)
- Family commands (wifi, sd, c6ota) receive full unsplit command text
- Serial prompt stateful: no P4Shell> spam during idle polling
- Password masking in transcript and command recall history (applied at both the caller and inside the history store, so no path can persist a Wi-Fi password)
- **Variable expansion & redirection**: Environment variables (`%VAR%`), batch script name (`%0`), batch arguments (`%1`..`%9`), all arguments (`%*`), output redirection (`>` / `>>`), and input redirection (`<`) are handled by `shell_execute_command()` in `components/command/command.c` before dispatch
- Nested execution contexts (`if`, `for`, pipes, batch lines) re-enter the full pipeline, so they inherit variable expansion and redirection
- Redirection captures exactly the transcript delta produced by the command, using
  `shell_transcript_get_length()` before dispatch and `shell_transcript_get_text_from()` after
- Input redirection and pipe stages both publish through one slot in `components/storage/`, so
  `sort < f.txt` and `type f.txt | sort` reach the same code in the text-processing commands
- Pipe stages spool through SD rather than streaming: the shell runs one command at a time on a
  single worker task, so there is no second process to stream into. Every spool file is removed
  on every exit path.
- **Keypress wait**: `pause`, `choice`, and `more` block on a real keystroke from the UART
  console, a USB keyboard, or the on-screen keyboard. While a wait is active every input source
  routes keys to the wait instead of the command line, so an answer is never dispatched as a
  command. Waits are bounded by a 30-second timeout, and fall back to a timed delay when no
  interactive key source is attached.
- **Prompt template**: `prompt` drives both the UART console and the LVGL input line from one
  template. The input line snapshots the prefix it painted, so a template or path change between
  two LVGL events cannot corrupt command extraction.
- **One quote/escape scanner**: the argument tokenizer, redirection parsing, pipe splitting,
  chain splitting, and variable expansion all call the same helpers in `components/shell/`, so
  they can never disagree about whether a character is syntax or data
- **Parse order**: chain separators are found before variable expansion, and expansion runs per
  chain segment. A variable whose value contains `&`, `|`, or `>` therefore cannot inject
  syntax into the line — its contents are always data.
- **Chain success test**: a link succeeds when it was recognized and did not leave a new
  non-zero errorlevel. The outcome is tracked per link rather than re-read from the global
  errorlevel, so a stale value from an earlier line cannot pick the wrong branch.



---

# Source: batch.md

# P4MiniShell Batch App Specification

> **Read this file and you can write batch apps.** It is the single complete
> reference for the `.bat` language that runs on the P4MiniShell firmware
> (ESP32-P4 + ESP32-C6, DOS-shaped shell). For the full shell command surface
> see [`command.md`](command.md); for the native C SDK see [`SDK.md`](SDK.md);
> for architecture see [`documentation.md`](documentation.md); for the
> step-by-step tutorial see [`tutorial_batch.md`](tutorial_batch.md).

- **Version:** v1.7.0 · **Line endings:** CRLF or LF · **Encoding:** UTF-8
  (FATFS long filenames are UTF-8) · **Size:** ≤128 KB runs RAM-resident
  (`P4_CONFIG_BATCH_FILE_MAX_BYTES`); larger files stream from SD with
  identical semantics.

**Marker contract (v1.6 + DOS redesign).** The consolidated 21 reference `.bat`
apps (40 → 21; the deprecated apps were migrated) emit an additive `[M-RICH-*]` block that exercises `str /rev|/count|/pad`, `map
/values|/incr`, `for /K`, `func`/`return <expr>`/`%RESULT%`, `trap /on` and the
new surface verbs. These markers are **additive**: every pre-existing `[M-*]`
marker is preserved, so older suite assertions still match. The host proof is
`python tools/host_apps_gate.py --check` (21 apps, 680 host assertions,
47 honest hardware SKIPs);
hardware-only surfaces are honestly SKIPped. The new marker lines change app
transcripts, so the `tools/appdiff/baseline/*.transcript.txt` goldens await a
board rebaseline.

---

## 1. What a batch app is

A batch app is a plain-text `.bat` file on the SD card. No compilation step.
It runs as a command stream on the single command-worker task (foreground
apps share everything: transcript, the class-tagged RAM environment (64 global + 32 frame-local + 256 array + 64 map = 416 slots), cwd, and
ERRORLEVEL with the whole shell — see §3). A `start`ed background job is
the isolated case: it reads the global environment but `set` lands in a
lazily-allocated job-private overlay (freed at job exit), and its `himem`
blocks are owner-tracked, quota-capped, and freed at exit — so a background
`set`/alloc never leaks into the foreground (no TSRs). Aliases stay global.

**Discovery.** A file becomes an app by living on `PATH` (default `sd:/`),
under `sd:/APPS`, or under `usb:/APPS`, with an optional
`<drive>:/APPS/<NAME>.APPINFO` metadata file. `launch` lists discovered apps
(never shadowing a built-in); `launch <name>` runs one. The boot
`LAUNCH_APP=` CONFIG.SYS directive can auto-launch after `AUTOEXEC.BAT`.

**Drive-aware paths (v1.4.3).** The shell sets `APPDRIVE` (`sd:` or `usb:`),
`APPROOT` (the script's directory) and `APPNAME` while an app runs, so an app
writes `%APPDRIVE%/NOTES` rather than `sd:/NOTES` and keeps its data beside
it on either drive. `apps/push_apps.py --drive usb:` deploys the identical
bundle. A store that must stay on SD (the service registry) is marked as such
in the script. See A5 for the variable table.

**Minimal app (`HELLO.BAT`):**

```bat
@echo off
echo Hello, %1!
exit /b 0
```

Run it: `hello world`, or `launch hello`.

**Hybrid apps (a shim over a C entry).** A batch file is also the launch
contract for apps whose heavy lifting is in C. The shim declares itself with
`type=hybrid` in `APPS/<APP>.APPINFO` and `entry=<name>`, then calls the
linked-in entry by name as if it were a command — the shell dispatches it,
its stdout is the transcript, and its return value is ERRORLEVEL:

```bat
@echo off
rem FRONT.BAT - hybrid shim driving the linked `hello` entry
set MYAPP_MODE=full
hello %*
if errorlevel 1 echo [M-MYAPP] failed
exit /b %ERRORLEVEL%
```

That is the whole mechanism: no new runtime, no `dlopen`. `launch /list` tags
the shim ` [hybrid]`. The frozen contract and the C side live in
[`ABI.md`](ABI.md) and [`tutorial_native.md`](tutorial_native.md).

---

## 2. Lines, echo, comments, continuation

- `@` as the first character suppresses per-line echo for that line;
  `@echo off` silences the file (restored per frame).
- `echo.`, `echo/`, `echo(`, `echo:` print a blank line (DOS parity); with
  text after the separator (`echo.Hello`) that text prints, so portable
  scripts keep their blank-line idioms. The glued text is literal: `echo.on`
  prints `on` and never toggles batch echo (only the exact `echo on` does).
- `rem <text>` and `::` are comments, **opaque to end of line**: `rem a | b`
  never pipes, `rem x > f` never writes. (The comment gate runs before the
  chain/pipe/redirect parsers.)
- A trailing `^` joins the next physical line (bounded by
  `P4_CONFIG_LINE_CONTINUATION_MAX` = 8). An escaped `^^` is a literal caret,
  not a continuation.
- Nesting is capped at 4 levels (`P4_CONFIG_BATCH_DEPTH_MAX`); every nested
  line re-enters the full pipeline (expansion + redirection).

---

## 3. Batch process model (the contract)

| Concern | Definition |
|---------|------------|
| **stdout** | Every command's transcript output; captured by `>` / `>>`. A batch line inherits the caller's redirect. |
| **stderr** | Not a separate stream. Errors interleave on the transcript; failure is signalled by ERRORLEVEL. |
| **stdin** | The storage input-redirection slot: a `< file`, a pipe stage, or an explicit filename. Consumed by text tools (`sort`, `more`, `find`, …), by `for /f` over an empty set, and by `set /p NAME=< file` (one line). The interactive key queue backs `set /p` / `pause` / `choice` when no redirect is active. |
| **argv** | `%0` = script name, `%1`..`%9` = caller arguments, `%*` = everything from `%1`. `call` / `call :label` / `gosub` push a fresh frame; `shift` slides it. |
| **cwd** | RAM-only current directory (storage-owned). Relative paths resolve at run time. |
| **PATH** | RAM-only `PATH` slot (default `sd:/`). Resolution tries the literal name, `name.bat`, then each `;`-separated PATH entry with both forms. |
| **environment** | 416 class-tagged slots (`P4_CONFIG_ENV_VAR_MAX` global 64, plus frame-local, array and map pools), session-global. `set`
/ `set /a` / `set /p` / `calc` mutate it; `call <file>::<routine>` isolates it; `setlocal` / `endlocal`
snapshot/restore it (a scope left open is unwound on frame return). A `start`ed job writes a private overlay instead (see §1). |
| **errorlevel** | Integer exit code. Read with `if errorlevel N` (true when ≥ N) or `%ERRORLEVEL%`; set by commands, `choice` (1-based key index), `exit /b N`, `return N`. |

---

## 4. Quoting, chaining, pipes, redirection

One scanner backs all five surfaces, so they never disagree. Rules:

- `"text"` groups **with** `%VAR%` expansion; `'text'` groups **literally**
  (no expansion); `^c` escapes one character (`^&` `^|` `^>` `^"` `^^` `^%`).
- **Chains:** `&` always runs the next link, `&&` runs on success, `||` runs
  on failure. Splitting happens *before* expansion, so a variable whose value
  contains `&` cannot inject a command.
- **Pipes:** `cmd1 | cmd2 | ...` (up to `P4_CONFIG_PIPE_STAGE_MAX` stages).
  Each stage but the last spools to an SD temp file under `sd:/tmp` (shared
  temp core, boot-cleaned); the next stage reads it. A `.bat` file can sit
  mid-pipeline (stdin via `for /f ... in ()`, `set /p NAME=<`, or a text
  tool; stdout via `echo` / `>`).
- **Redirection:** `>` / `>>` capture stdout (transcript delta), `<` feeds
  stdin. Quote-aware; last occurrence of each direction wins (COMMAND.COM).
  Target paths resolve against the cwd. A bare operator with no target
  (`echo hi >`) is a syntax error (ERRORLEVEL 2). A `0`/`1`/`2` glued
  before the operator is a stream handle and merges into the one transcript
  stream (`2>` behaves as `>`; there is no separate stderr). DOS devices:
  `> NUL` discards, `> CON` prints to the transcript, `< NUL` reads
  end-of-file, `< CON` reads the console. A line of only redirections
  (`> f`) truncates/creates the file.
- A batch file is a valid pipe stage and a valid redirect target/source.

---

## 5. Variables and expansion

Names normalize to upper case; allowed characters: letters, digits, `_`,
`[`, `]`. `set NAME=` (empty) clears the slot. `set` with no args lists the
table. `set NAME` prints one value. Undefined `%VAR%` expands to empty (so
`if "%var%"==""` works).

| Form | Meaning |
|------|---------|
| `%VAR%` | Environment value (empty when undefined). |
| `%APPDRIVE%` `%APPROOT%` `%APPNAME%` | Published by the shell for the running `.bat`: `sd:`/`usb:`, the script's directory, and its stem. Set for a top-level script, restored when it returns; library routines keep the app's values. Apps use `%APPDRIVE%` so the same file runs from SD or USB. |
| `%TUICOLS%` `%TUIROWS%` | The live logical grid to lay out against: 80 columns on every panel, 25 rows landscape, 97 on a 720x1280 portrait panel. Set per frame and restored when the script returns. `apps/APPLIB.BAT` derives every frame from them. |
| `%0` `%1`..`%9` `%*` | Script name / caller args / all args from `%1`. |
| `%%` | Literal `%`. |
| `%ERRORLEVEL%` | Current errorlevel as decimal. |
| `%ERRCODE%` | Last specific error code (from `error_strings.h`) as decimal. |
| `%ERRMSG%` | Short status word from ERRORLEVEL (`success`/`error`/`usage`). Virtual and read-only: `trap` does **not** write it (see `%TRAP_MSG%` below). |
| `%TRAP_CODE%` `%TRAP_MSG%` | Ordinary variables published by a firing `trap` (or by `trap /raise`): the decimal code and the message. Unlike `%ERRCODE%`/`%ERRMSG%` they are normal writable slots, so a script can set or inspect them like any other variable. |
| `%RESULT%` | Ordinary frame-local slot published by `return <expr>` inside a `func NAME [args]` routine. Numeric expressions (including arithmetic on `%1..%9`) produce decimal text; an undefined bare name is returned as text. |
| `%DATE%` `%TIME%` | `MM-DD-YYYY`, `HH:MM:SS` (device clock). |
| `%RANDOM%` | `0..32767`. |
| `%CD%` | Current directory. |
| `%~[f expert][d][p][n][x][s]N` | Argument modifiers: `f` full path, `d` drive (always empty on FATFS), `p` directory with trailing `/`, `n` base name, `x` extension, `s` accepted/ignored. |
| `%VAR:~start[,len]%` | Substring: `start` kept from 0; negative counts from the end; negative `len` drops that many from the end. `%S:~1,3%`, `%S:~-2%`. |
| `%VAR:old=new%` | Replace every (case-insensitive) `old` with `new`. `%P:l=L%`, `%P:o=%` deletes. |
| `!VAR!` | Delayed expansion: same named values and `:~`/`:` forms as `%VAR%`, but resolved at execution time. Only inside a `setlocal enabledelayedexpansion` scope; otherwise literal. `!!` is a literal `!`, `^!` never expands, `'...'` stays literal. |
| `^%` | Literal percent (never expands). |
| `%%k` / `%%l` in `for /K` | Map key bound to `%%k` and its **live** value bound to the next letter (`%%l`); both re-read from the map on every iteration. |
| `'...'` | Single-quoted runs stay fully literal. |

`local NAME=value` is a guarded front door over the one `set` implementation: inside a `call :label` / `gosub` scope it assigns into the existing frame-local slot class (same lifetime as other call-scope temporaries, no new variable table); outside one it refuses with ERRORLEVEL 2.

**`%%` vs `%`:** batch files write `%%v` (the doubled percent is the file
escape); the interactive prompt writes `%v`. The `for` loop variable accepts
both. Inside a batch file, `%%n%%` double-expands one level per nesting pass
(the `call` idiom for indirect/dynamic names, see §6).

**Delayed expansion** (`setlocal enabledelayedexpansion`, restored by
`endlocal` like the variables themselves) makes `!VAR!` read the live table
at execution time instead of parse time — the loop-safe form:

```bat
setlocal enabledelayedexpansion
set /a n=0
while n LSS 3 do set /a n=n+1
echo !n! lives here too
endlocal
```

Without the scope, `!n!` stays literal (so existing `Hello!` text never
breaks). `enableextensions`/`disableextensions` are accepted and ignored
(extensions are always on) so portable scripts parse.

---

## 5b. Rendering a web page (`html`)

`html [/no] <file|url>` renders a page through the same browser page engine
as `browser` (DOM, CSS, JavaScript, images, `<canvas>`, HTTP(S)), with the same
opt-in transparency rules. It is a **blocking modal** by default: the script
waits until Esc/q (or `q`/`close` on the serial console) and the previous
transcript returns. Use `/no` when the app must continue immediately; the
page then stays up until the next command or `appmode` exit. Use
`browser back|forward` for navigation; `html` deliberately skips those verbs.

```bat
html %APPDRIVE%/WEB/INDEX.HTML          rem wait for the user
html /no %APPDRIVE%/WEB/INDEX.HTML      rem render and continue
echo [M-WEB-DONE]
```

`emoji` renders through the same page text path; see `command.md` for the
pack format and the retro default. For a thin batch-facing facade over the same
engine, see `webapp` in §5c.

## 5c. The `webapp` facade (batch-facing page verbs)

`webapp` is an additive scripting surface over the **one** browser/HTML/CSS/JS
engine: every subcommand forwards to an existing verb and returns its
ERRORLEVEL. There is no second renderer, JS runtime, colour model or surface.

| Form | Delegates to | Purpose |
|------|--------------|---------|
| `webapp open [/no] <file\|url>` | `html [/no] ...` | Present a page (blocking modal by default; `/no` continues the script). |
| `webapp dump [from] [to] [/a]` | `tui dump ...` | Read the rendered cell grid back as text (1-based rows); `/a` appends one `NNN@start-end:fg` colour-run line per row — the form the host/board suites assert. |
| `webapp css` | `browser css` | Show the parsed rules and computed styles. |
| `webapp js <code>` | `js eval <code>` | Evaluate code in the existing page JS engine. |

The reference app `apps/showcase/SHOWCASE.BAT` (deployed by
`apps/app_manifest.py`) is a batch front door for a webapp page: its webapp leg
opens `%APPDRIVE%/WEB/RICH.HTML` with `/no`, dumps rows 1-8 with `/a`, prints
`webapp css`, and emits `[M-WEBAPP]` / `[M-WEBAPP-DONE]` / `[M-WEBAPP-SKIP]`
markers. A native payload can be added later behind the same `.bat` front door
(the hybrid pattern in §17).

The functional showcase fixtures (`portal.html`, `dashboard.html`,
`article.html`, `form.html`) are rendered through this same facade into DOS-style
proof screenshots — 80x25 CP437 grid, box-drawn panels, CGA palette, chunky
bitmap font, status bars and keyboard menus. Batch apps are expected to follow
that visual direction with distinct boxed screens; the proofs are host-generated
and checked by `tools/visual_proof_gate.py --check` (board-free pre-gate only).

## 6. Arrays (indexed variables)

Brackets are ordinary name characters, so `NAME[index]` slots just work —
no declaration and no new storage. Array slots come from the class-tagged
environment pool (`SHELL_CLASS_ARRAY`, 256 slots), separate from globals
(`SHELL_CLASS_GLOBAL`, 64), frame-locals (`SHELL_CLASS_FRAME_LOCAL`, 32) and
the map store (`SHELL_CLASS_MAP`, 64), so a runaway array can no longer starve
scalar variables. `slots` prints the per-class used/budget table.

```bat
set SPR[0]=10
set SPR[1]=20
echo %SPR[0]%+%SPR[1]%
set /a SPR[0]+=5
calc SPR[1]*2
```

- Indices are text: `SPR[0]` and `SPR[00]` are different slots. Keep one
  convention (decimal, no leading zeros). Keys may be words too
  (`CFG[theme]=amber`) — anything without spaces/`=`/`%`/`!`.
- Dynamic index: precompute with `for /L` (loop var substitutes textually),
  double-expand (`call echo %%SPR[%%i]%%`), or read live with `!SPR[%i%]!`
  inside a delayed scope.
- Iterate one prefix: `for /A %%k in (SPR) do echo %%k=%%l` binds the index
  to `%%k` and the live value to the next letter (`%%l`), in slot order.
  Use letters `a`–`y` so the value letter exists.
- Works in `set /a` (integer math), `calc` (float math, bare `SPR[1]`
  identifiers), `%VAR%` expansion, and the `%VAR:~%` / `%VAR:old=new%` forms.
- Cleanup: `set SPR[0]=` frees the slot. Arrays draw from the 256-slot
  `SHELL_CLASS_ARRAY` budget; globals, frame-locals and maps have their own
  budgets (64/32/64). `slots` prints each class's used/budget, and exhaustion
  is reported by name ("arrays budget exhausted"). A 22-variable game plus a
  10-element array fits; two such games nested do not.

### 6b. String and map helpers (`str`, `map`)

`str` and `map` are pure verb suites over the class-tagged slot pool; neither
adds a second variable store or parser. `map` keys/values draw from
`SHELL_CLASS_MAP` (64 slots), so a large map cannot starve scalars or arrays.

```
str /len VAR                       str /sub VAR START LEN DEST
str /find VAR NEEDLE [IDX_VAR]     str /upper|/lower|/trim VAR DEST
str /rep VAR OLD NEW DEST          str /split VAR DELIM DEST
str /join VAR DELIM DEST           str /fmt DEST "format" args...
str /rev VAR DEST                  rem reverse the value (v1.6)
str /count VAR NEEDLE [DEST]       rem non-overlapping occurrences (v1.6)
str /pad VAR WIDTH DEST [CHAR]     rem right-pad to WIDTH, default space (v1.6)
```

`/rev`, `/count` and `/pad` are the v1.6 additions. Results go to a DEST slot;
`/count` writes the value to `DEST` (or the current errorlevel when omitted).

```
map /set MAPNAME KEY VALUE         map /get MAPNAME KEY DEST
map /has MAPNAME KEY               map /del MAPNAME KEY
map /keys MAPNAME DEST             map /values MAPNAME DEST   (v1.6)
map /incr MAPNAME KEY [STEP]       map /size MAPNAME
map /clear MAPNAME
```

`/keys` and `/values` share the ONE hash-slot collector, so their results line
up; both fill `DEST[0..n-1]` plus `DEST.__len`. `/incr` does an in-place numeric
increment (a missing key starts at 0, default step 1) and is the counter idiom
used with `for /K`. Both suites set ERRORLEVEL 0 on success, 1 on a missing
map/key or out-of-memory, 2 on usage.

---

## 7. `set /a` integer arithmetic

`set /a NAME=<expr>` evaluates over 32-bit signed integers and stores the
result (also prints `NAME=value`); `set /a <expr>` prints without storing.
Undefined variables read as 0, so `set /a n=n+1` works on first use.
Compound assignment (`+=` `-=` `*=` `/=` `%=` `&=` `|=` `^=` `<<=` `>>=`)
applies against the current value. Precedence follows cmd.exe:
`||`, `&&`, comparisons (`==` `!=` `<` `>` `<=` `>=` → 1/0), `|`, `^`, `&`,
`<<` `>>`, `+` `-`, `*` `/` `%`, unary `-` `~` `!`, parentheses. Literals
accept decimal, `0x` hex, and octal. An expression using `&` `|` `&&` `||`
`<` `>` must be quoted at the shell level (those split first).

---

## 8. `calc` floating-point and string calculator

`calc [NAME=] <expr>` evaluates over doubles/strings, stores into an
environment variable when `NAME=` is given, sets ERRORLEVEL (0 ok,
1 domain/syntax, 2 usage). Strings use `'`/`"` with `+` concatenation;
`&H`/`0x` hex literals; `PI` constant; seeded `RAN#`; undefined variables
read as 0.

- Math: `ABS SGN INT FIX FRAC ROUND SQR EXP LN LOG SIN COS TAN SINH COSH TANH
  ASN ASIN ACS ATN FACT NCR NPR DMS DEG` (+hyperbolic `ASINH ACOSH ATANH`),
  `MOD POL REC` (`POL`/`REC` also store into `X`/`Y`).
- String: `VAL VALF STR$ HEX$ BIN$ OCT$ VALB ASC CHR$ LEN LEFT$ MID$ RIGHT$
  UPPER$ LOWER$ TRIM$ INSTR REPLACE$` (`INSTR` returns a 1-based position or
  0; `INSTR(start,text,needle)` starts at a 1-based index like `MID$`).
- Base/unit: `BIN$ OCT$ VALB C2F F2C IN2MM MM2IN LB2KG KG2LB`.
- Financial (HP-12C signs): `PV FV PMT NPER RATE NPV IRR SLN SYD DB`
  (`calc /fin` cheatsheet); dates over epoch-day serials: `DATE YEAR MONTH DAY
  DOW TODAY DATEADD DAYS EOMONTH DATEVALUE DATESTR` (`calc /date`).
- Modes: `calc /deg|/rad|/angle` (trig angle mode), `calc /hex` (print
  integral result as `&H` hex).
- Sampling hook: `plot` evaluates `calc` expressions over the `X`/`T`
  environment variables (restored afterwards).

---

## 9. `if` conditions

```
if [not] [/i] errorlevel N <cmd>      (true when errorlevel >= N)
if [not] [/i] exist <path> <cmd>
if [not] [/i] defined <name> <cmd>
if [not] [/i] <a> EQU|NEQ|LSS|LEQ|GTR|GEQ <b> <cmd>   (decimal, non-numeric = 0)
if [not] [/i] <a>==<b> <cmd>          (string compare)
```

`/i` = case-insensitive string compare. `not` negates every form. There is no
`if/else` keyword — chain two opposite tests or `goto`.

---

## 10. Loops: `for`, `for /L`, `for /f`, `while`

All loop bodies re-enter the full pipeline per iteration (expansion +
redirection apply inside). `^C` / Stop unwinds every loop. `goto` inside a
body breaks the loop (a pending goto always clears on frame return, so it
cannot leak into the caller).

### 10.1 Classic and wildcard `for`

```
for %%v in (a b c) do <cmd>        :: literal token list
for %%F in (*.txt) do <cmd>        :: wildcard expanded via storage
```

The set is tokenised on whitespace; a quoted element is one token, and each
token that holds `*`/`?` is expanded against the filesystem on its own, so
`("*.TXT" "*.BAT")` yields both lists. `%%v`/`%v` substitutes textually per
iteration. At the prompt, `%v` is the loop variable, not a variable reference:
only a name-shaped `%NAME%` token expands (no whitespace, quotes, parentheses
or `=`), so `for %f in (A.TXT) do echo %f` keeps its `%f`.

### 10.2 Numeric `for /L` (cmd.exe parity)

```
for /L %%i in (start,step,end) do <cmd>
```

Counts inclusively; a negative step counts down. The value binds as decimal
text (`n=%%i` works). Bounded by `P4_CONFIG_FORL_ITER_MAX` (100000).

```bat
for /L %%i in (0,1,7) do set SPR[%%i]=0
for /L %%i in (10,-2,0) do echo %%i
```

### 10.3 `for /D` directories and `for /R` trees (cmd.exe parity)

```
for /D %%v in (prefix*) do <cmd>       :: directory names, not files
for /R [path] %%v in (*.txt) do <cmd>  :: recursive files under path (cwd default)
```

`/D` expands wildcard tokens to directories (literal tokens pass through
unverified, like cmd). `/R` walks to `P4_CONFIG_DIR_RECURSE_DEPTH_MAX` (8),
emits full paths, caps at the listing limit, and skips unreadable
subdirectories; an empty set matches everything (`*`).

### 10.4 `for /f` file-line loops

```
for /f "eol=c skip=n delims=xyz tokens=a,b,m-n" %%v in (file-set) do <cmd>
```

Iterates file lines (or the active `< file` / pipe source when the set is
empty, or a command's captured output with `in ('command')`). Options:
`eol=` (comment marker, default `;` like cmd.exe — an explicit empty `eol=`
disables the filter), `skip=` (leading lines; an empty `skip=` skips nothing),
`delims=` (default space +
tab; empty `delims=` = whole line one token), `tokens=` (1-based indices
bound to consecutive letters `%%a %%b ...`; `*` captures the rest).
The mechanism behind BASIC `READ`/`DATA`/`INPUT#` verbs.

### 10.5 `for /K` map keys

```
for /K %%k in (MAP) do <cmd>
```

Iterates the keys of an existing associative map created with `map /set`.
`%%k` binds the key and the next letter (`%%l`, `%%m`, …) binds the **live**
value for that key, through the same one hash-slot collector used by
`map /keys` and `map /values` — there is no second enumeration path. Keys are
visited in the map's internal order; a missing/empty map iterates zero times.
The body re-enters the full pipeline per key, so `%%k`/`%%l` substitute
textually each pass.

```bat
map /set CFG host p4
map /set CFG port 80
for /K %%k in (CFG) do echo %%k=%%l     rem host=p4 then port=80
map /values CFG VALS                    rem VALS[0]=p4, VALS[1]=80
map /incr CFG hits 1                    rem missing key starts at 0
```

### 10.6 `while` condition loops

```
while <expr> do <cmd>
```

Re-runs the body while the `set /a` expression is nonzero
(comparisons/logic per §7, plus the DOS keywords `EQU NEQ LSS LEQ GTR GEQ`
which read like `if`). Bounded by `P4_CONFIG_WHILE_ITER_MAX` (100000);
ERRORLEVEL 0 done, 1 capped/condition error, 2 usage.

**Live values — read this twice.** The pipeline expands `%VAR%` once before
the loop starts, so `%n%` inside would freeze at its entry value. Two forms
stay live:

```bat
set /a n=0
while n LSS 3 do set /a n=n+1        :: bare names read the table per pass
while %%n%% LSS 3 do set /a n=n+1    :: %% re-expands to the live value
```

Rules: never use a bare `<` `>` `&` `|` in the condition (the pipeline
claims them as redirection/pipes first) — the `LSS`/`GTR`/… keywords exist
for exactly this reason. Body `%`-forms likewise re-expand per pass from
pristine text. Countdown: `while n GTR 0 do set /a n=n-1`.

---

## 11. Subroutines: `call`, `gosub`, `return`, `on`, `goto`, `shift`

- `goto <label>` / `goto :eof` (EOF ends the frame like end-of-file).
  Missing label aborts the frame; labels accept `:name` or bare `name`.
- `call :label [args]` / `gosub :label [args]` run a local block, resume on
  `return [code]` / `exit /b [code]` / `goto :eof` / EOF. Missing target sets
  errorlevel 1 and continues.
- `call <file.bat> [args]` runs another file; `call <file.bat>::<routine>
  [args]` / `gosub <file.bat>::<routine> [args]` run a shared-library routine
  with automatic variable isolation (a library routine's temporaries never
  leak; final errorlevel propagates).
- `on <expr> goto|gosub|call <l1>[,<l2>...]` — BASIC computed dispatch: the
  `set /a` index (1-based) selects a target; out of range falls through.
- `switch <value> <m1>:<l1> [<m2>:<l2> ...] [/d:<label>]` — string-match
  dispatch (the string twin of `on ... goto`): first case-insensitive match
  jumps, else the `/d:` default, else fallthrough with ERRORLEVEL 1. Matches
  split on the last `:` so `C:\x:lbl` works; a missing label aborts like
  `goto`. Only in batch files.
- `if <cond> (true-cmd) [else (false-cmd)]` — single-line parenthesized
  groups: the command (or `&`-chained sequence) runs through the pipeline
  when the condition holds, the `else` group when it does not. Groups cannot
  hold unbalanced parens; multi-line branches stay `:label` + `goto`/`gosub`
  subroutines (see §17).
- `shift` slides `%1`..`%9`. `shift /n` slides only `%n` onward (DOS
  parity), leaving `%0`..`%(n-1)` in place; `/0` is a plain shift.
  `proc` introspects the stack (`/args` `/name` `/depth` `/errorlevel`
  `/echo` `/stdin`); `proc /labels` and `proc /goto` report scanned
  labels / pending goto.
- `exit /b [code]` leaves one file; bare `exit` unwinds every level.

### 11.1 `trap` — one-shot error handlers

`trap` installs a handler that fires on a batch line leaving ERRORLEVEL ≥ 2
(the same range `if errorlevel 2` tests). `trap_init()` runs once from
`batch_init()`, resetting the per-frame handler stacks and allocating the
background-slot table, so no handler survives from a previous run.

```
trap :recover              rem install a :label handler for this frame
trap /raise 3 "bad input"  rem raise one by hand: ERRORLEVEL=3, publish variables
trap /clear                rem remove the top handler without firing it
```

The frame loop calls `batch_trap_maybe_fire()` after each line. On failure it
publishes the code as ordinary variables `TRAP_CODE` (decimal) and `TRAP_MSG`
(the message), **pops the handler** and jumps to its `:label` through the
existing pending-goto slot — the very path `goto` uses, with no second
dispatcher or control-flow mechanism. The handler is **one-shot**: it is
consumed before the jump, so an error inside the handler cannot re-enter it
forever; install it again if the frame needs another catch. A line that leaves
ERRORLEVEL < 2 does not fire it.

`trap /raise CODE "message"` sets ERRORLEVEL to CODE and publishes
`TRAP_CODE=CODE` / `TRAP_MSG=message`; a firing handler overwrites both with the
line's ERRORLEVEL and an `errorlevel N` message. `TRAP_MSG` is an **ordinary**
variable (`set TRAP_MSG=...` works); `ERR` and `ERRMSG` remain virtual,
read-only slots and are no longer written by `trap`.

**`trap /on errorlevel|exit|int :label` (v1.6)** subscribes the handler to one
or more explicit events instead of the implicit errorlevel-only default:

```
trap /on errorlevel :onerr              rem same as `trap :onerr`
trap /on errorlevel,exit :onerr          rem multiple events
trap /on int :onbreak                    rem foreground ^C / Stop
```

The handler label must start with `:` and the event list is comma-separated;
an unknown event or a bare label is a usage error (ERRORLEVEL 2). `exit` fires
on `exit /b N` with a nonzero code, `int` turns a foreground break into a jump
to the handler (headless runs have no injected `^C`, so this path is covered by
the Unity suite rather than by a host fixture). All events publish the ordinary
`TRAP_CODE`/`TRAP_MSG` variables and use the same one-shot pending-goto unwind.

```bat
@echo off
trap :recover
trap /raise 3 "bad input"
echo this line is skipped
exit /b 0

:recover
echo failed with %TRAP_CODE%: %TRAP_MSG%
exit /b 1
```

### 11.2 `func` — named local routines with a return value

```
func NAME [args]        rem call the :NAME block; :NAME optional
return <expr>           rem publish %RESULT% and return
```

`func` is deliberately a thin front door over `call :label`: the same
label-call slot saves the caller's arguments, binds NAME's arguments to
`%1..%9`, and the same pending-goto slot jumps to `:NAME`. Inside a `for`/
`while` body it takes the existing inline path. There is no second dispatcher
or frame stack. `return <expr>` evaluates with the `set /a` expression engine
and stores the result as decimal text in `%RESULT%` in the **frame-local** slot
class (same lifetime as other `call :label` temporaries); an undefined bare name
is returned literally, so `return hello` yields `hello`. `return` outside a
scope still ends the file at top level, and a numeric result also becomes the
ERRORLEVEL.

```bat
func double 21
echo %RESULT%                  rem 42
goto :done

:double
return %1*2

:done
```

---

## 12. Input, choice, menus, modals

- `set /p NAME=<prompt>` (add `/T:secs` timeout, `/P` hidden). Empty input
  leaves the variable unchanged. `set /p NAME=< file` reads one line from a
  redirect/pipe instead of the keyboard (BASIC `INPUT#`).
- `pause`, `choice [/C:keys] [/N] [/T:c,secs] [/S] [text]` (ERRORLEVEL =
  1-based key index), `delay <ms>` (pure deterministic wait — melodies and
  demos; unlike light-sleep `sleep`), `title [text]` (session title:
  bare reports it, empty clears it, also listed by `sysinfo`).
- Native modal surfaces (shared `components/modal/` runtime, never a private
  loop): `dialog`, `list` (serial selection is 1-based, ERRORLEVEL is the
  0-based index, `q` cancels with 255), `ask`, `browse`, `view`, `hexview`,
  `form` (multi-field: text/password/check/select/range, `/t:secs`
  auto-cancel; values prefill from and write back to environment variables),
  `menu` (numbered, ERRORLEVEL = index), `notify` (header notification).
- Every key wait is bounded (`P4_CONFIG_KEY_WAIT_TIMEOUT_MS` unless the
  command defines its own); on a headless board commands fall back to a timed
  path instead of stalling. Serial keys need Enter (line-buffered UART); USB
  and on-screen keyboards deliver raw keys; serial Ctrl+C is a foreground
  break (`abort_cancels` surfaces poll it every 100 ms).
- When a screen is static (same fields every run), declare it once as a
  `.FRM` file instead of hand-rolling the verbs — see §13.
- **Event service:** `net sub <filter>` listens on the shared MQTT session;
  `net onmsg <line...>` runs one batch line per arrival with `$NET_TOPIC` /
  `$NET_LEN` set (the payload itself comes from `net msg`, which is
  redirectable). Like the `alarm` `/run:` hook, the hook fires on the
  command worker — keep it short, queue work with files/`db`, and never
  block on keys or modals inside it. `net pub` journals while offline and
  flushes on reconnect, so a hook script can answer with `net pub` safely.

---

## 13. Declarative screens (`.FRM` files — no hand-rolled modals)

A `.FRM` file is one screen as flat `KEY=VALUE` lines (the same shape as
`APPS/<APP>.APPINFO`). `screen run <file>` renders it through the existing
`dialog` / `list` / `ask` / `form` / `menu` / `browse` / `view` / `hexview` /
`image show` verbs — one implementation per
surface, the file only declares. Results land in the same environment
variables with the same ERRORLEVEL contract as the verbs.
`screen info <file>` describes a screen without showing UI. A multi-screen
app is a batch file: several `screen run` calls branched with
`if errorlevel` / `goto`, exactly like hand-rolled modal sequences.

```ini
title=Network setup
type=form
timeout=60
field0=SSID=text:SSID
field1=Password=password:PASS
field2=DHCP=check:DHCP
```

| Key | Meaning |
|-----|---------|
| `type=` | Required: `dialog` `list` `ask` `form` `menu` `browse` `view` `hexview` `image`. |
| `title=` | Screen title (required except `menu`, which prints its own; `browse`/`view`/`hexview`/`image` keep the verbs' own titles). |
| `timeout=` | Seconds; the surface auto-cancels (same `/t:` semantics). |
| `message=` | `dialog` body (required). |
| `buttons=` | `dialog` buttons as `A|B` (1–2; default `OK`). |
| `items=` | `list`/`menu` entries as `a|b|c` (required, up to 32). |
| `var=` | `list`/`ask`/`browse` result variable (`ask` defaults to `ASK_RESULT`, `browse` to `BROWSE_RESULT`). |
| `prompt=` `default=` | `ask` prompt (required) and default text. |
| `password=` | `ask` hides input when `1`/`yes`/`true`/`on`. |
| `field0..field11=` | `form` fields as `Label=type[:arg]:VAR` (`text`/`password`/`check`/`select` with `a|b|c` / `range` with `min-max`; at least one required). |
| `start=` | `browse` initial directory (default: current directory). |
| `file=` | `view`/`hexview`/`image` file to show (required). |
| `raw=` | `view` skips the Markdown render when `1`/`yes`/`true`/`on`. |

```ini
title=Pick a document
type=browse
timeout=60
start=sd:/DOCS
var=CHOICE
```

```bat
screen run SETUP.FRM
if errorlevel 255 goto cancelled
echo SSID=%SSID% DHCP=%DHCP%
```

### 13.1 Multi-screen flows (`.FLOW` files)

When an app is a chain of screens, `screen flow <file.flow>` runs a
**declarative navigation graph** so you do not hand-write a `goto` web. A
flow is one flat `KEY=VALUE` file (the same INI shape) whose nodes point at
existing `.FRM` files — the flow only routes; the batch file that invoked it
acts on the collected variables and the final ERRORLEVEL.

```ini
flow.start=welcome
flow.title=Network setup

welcome.screen=WELCOME.FRM
welcome.*=menu

menu.screen=MENU.FRM
menu.var=MENUCHOICE
menu.err:1=wifi
menu.err:2=about
menu.*=end

wifi.screen=WIFI.FRM
wifi.*=menu
about.screen=ABOUT.FRM
about.*=menu
```

| Key | Meaning |
|-----|---------|
| `flow.start=` | Required entry step id. |
| `flow.title=` | Optional flow title (shown by `screen info`). |
| `<id>.screen=` | The `.FRM` file the step shows (required per step). |
| `<id>.var=` | Optional env var whose value the `val:` rules match. |
| `<id>.err:<n>=<target>` | Rule: screen ERRORLEVEL equals `n`. |
| `<id>.val:<text>=<target>` | Rule: the step's `var` equals `text` (case-insensitive). |
| `<id>.*=<target>` | Fallback rule (always matches). |

- Rules are evaluated **in file order; first match wins**. A target is another
  step id, or `end`/`exit` (stop; ERRORLEVEL = the last screen's).
- A step with no matching rule ends the flow. Rules with an empty `err:`/
  `val:` never match.
- Step ids are `[A-Za-z0-9_-]+` (no dots); `flow`, `end`, and `exit` are
  reserved.
- `screen flow` prints one muted `flow: <id>` line per step (a trace, and what
  the harness asserts). Stops at `P4_CONFIG_SCREEN_FLOW_ITER_MAX` transitions
  with ERRORLEVEL 1, honors the foreground break (`^C`), and refuses an
  ill-formed graph (missing `flow.start`, unknown step/target, unknown rule
  token) before showing anything.
- `screen info <file.flow>` lists the steps and rules; `screen run` on a flow
  refuses and points at `screen flow`.
- Batch-only in practice: screens are modal, so the flow blocks the worker
  like any `screen run`. Dynamic screen text is not expanded — a `.FRM`'s
  values are literal.

```bat
screen flow SETUP.FLOW
echo last screen errorlevel %ERRORLEVEL%
echo collected SSID=%SSID% MODE=%MODE%
```

## 14. Persistent state, settings, temp files

All state lives on the SD card (atomic temp+rename writes, free-space
prechecks, partial-file cleanup):

- `ini <list|get|set|del|load|save> <file> [key] [value]` — any `KEY=VALUE`
  file; `appconfig <app> ...` — the app's own `sd:/APPS/<APP>.INI`;
  `temp [new [ext] | clean]` — `sd:/tmp` scratch files.
- `alias` / `unalias` (prompt-only expansion, never in batch files;
  `alias /save` → `sd:/ALIASES.BAT`, auto-run at boot), `bind F1..F12`
  (`sd:/BIND.BAT`), `macro record|stop|play|status`.
- `config` is the only runtime writer of CONFIG.SYS (brightness, rotation,
  volume, prompt, Wi-Fi autoconnect, display timeout, OSK/header prefs);
  `history /save|/load` persists recall.

---

## 15. Files, data, and guardrails (what apps may assume)

- DOS verbs with wildcards: `cd dir copy move del ren md rd type write
  append touch attrib label tree xcopy` (full DOS 6.x switch set), `find`
  (text `/I /N /C /V` + discovery `/NAME: /SIZE: /NEWER: /OLDER: /DIRS /B`
  with `N-M`/`N-`/`-M`/`N` size ranges — never bare `>`/`<`, they redirect),
  `findstr`, `more` (`Q` quits), `fc`, `comp`, `sort` (all set ERRORLEVEL
  0/1/2 for `if errorlevel` and `&&`/`||`).
- Every write prechecks free space (in-place overwrites credited),
  refuses self-copy, and removes partial destinations on failure. Use
  `shell_fs_copy_file()` semantics via the verbs — never hand-roll loops.
- `del`/`erase` and `rd /s` recycle into hidden `.trash` (recover with
  `undelete`/`restore`, manage with `trash list|info|restore|purge|empty`);
  `/p`/`/f` delete permanently. Recursive/volume-destructive ops demand the
  exact confirmation word and refuse headless.
- Records: `db` (Palm-OS-style `k=v;k=v` payloads, `/field:` `/sort:`),
  `csv rows|cols|cell|eval` (`=EXPR` via `calc`, `R<row>C<col>` refs),
  `export`/`import` (`csv|json|txt`, plus `vcf`/`ics`), `pim get|put`
  (serial PIM sync over PIMX, merge by uid with newer-wins), `archive`/`backup`
  (USTAR `.p4a` + CRC), `crypt lock|unlock` (AES-256-GCM/PBKDF2, 512-byte
   chunks + `components/swgcm/` software fallback, zeroed secrets, `/p:` masked),
   `alarm`/`cal` (persisted events + `/run:` batch hook), `timer`/`stopwatch`, `gfind` (global find over db + alarms, plus an
  opt-in `/files` text scan, with secret/conceal
  policy), `crc32`, `asset`, `pkg` (CRC-verified `PKGS/<APP>/` bundles;
  install verifies before copying, remove trashes).
- Paths: always resolve user input (cwd-relative, `.`/`..` collapsing);
  never pass raw arguments to `fopen`. Keep one heap block per recursion
  level on the 28 KiB worker stack; never a line-sized stack local (see §17).

---

## 16. Display, TUI, graphics, audio (game kit)

- **TUI grid** (`draw`, `tui`, `color`, `locate`, `anchor`, `link`): a logical
  80×25 cell buffer mapped onto the live transcript region (rotation- and
  keyboard-aware; never pixels). Verbs: `box` (single/double/rounded + title
  + nested window stack), `line`, `fill`, `text`, `bar`, `table`, `list`,
  `window`, `cursor`, `hold` (coalesce flushes), `alt-screen`, `save`,
  `restore`, `close`, `refresh`, `fullscreen`, plus `run`
  (`draw run <x> <y> <text> [/fg COLOR] [/bg COLOR]`) and `sprite`
  (`draw sprite <x> <y> <w> <h> [checker|ramp]`). `tui frame
  status|diff|flush|reset`, `tui focus <name|next|prev>`, `tui layout
  <row|column|grid> ...`, `tui scroll <name> <viewport> <content> [delta]`
  and `tui route <key>` drive the ONE double-buffered cell frame and the
  shared focus/layout/scroll/event seams. `tui stats` reports frame
  pacing. Refused in `start` background jobs and while a gfx canvas is open
  (read-only `plot status` / text-only `plot table` excepted).
- **Hyperlinks** (`link <label> <command...>`, `link list`, `link open <n>`):
  batch apps publish tap-confirm actions in SH_LINK style (bright cyan +
  underline, OSC 8 target for serial terminals). First tap previews the
  target, second tap runs it; `link open` runs synchronously. Regions share
  the 32-slot table with `anchor` and clear on `cls`.
- **GFX canvas** (`gfx ...`, exclusive RGB565 `lv_canvas` + one `gfx show`
  present per frame; never blocking I/O inside a frame loop):
  `init <w> <h>` (≤320×240) / `close` / `status` / `stats` / `clear` /
  `pixel` / `line` / `rect` / `circle` / `hline` / `vline` / `triangle` /
  `ellipse` / `lineaa` / `circleaa` / `rectaa` / `gradient` / `polygon` /
  `fill` / `text` (8×8 bitmap font) / `show` /
  `image <bmp> [x y [w h]]` / `load <slot> <bmp>` (8 slots, max 64x64) /
  `blit <slot> <x> <y> [transparent]` / **`blitmany <slot> [/s:N] [/r:deg]
  [/a:<cols>,<cw>,<ch>] <x1> <y1> [<x2> <y2> ...] [transparent]`** (one command
  stamps up to `P4_CONFIG_GFX_BLITMANY_MAX` = 64 positions — a whole formation
  per line; `/s:1..4` upscales every stamp, `/r:0|90|180|270` rotates clockwise
  first, `/a:` treats the sprite as a sheet of `<cols>` cells of `<cw>x<ch>`
  and the x/y pairs as sheet indices; `/a:` cannot be combined with `/r:`;
  refused when the transformed sprite exceeds the canvas) /
  `composite <slot> <x> <y> <alpha 0..256> [transparent]` (alpha-blend a
  loaded sprite as a translucent layer) / `free` / `slots` / `save`. Close any
  `draw` surface before `gfx init` (a canvas and TUI never compose).
- **Plot** (`plot func|polar|para|data|bar|table|line|point|axes|...`):
  world-coordinate graphs onto canvas or TUI through one shared viewport;
  function sampling binds `calc` over `X`/`T` (restored afterwards). Canvas
  plots never auto-show (compose, then one `gfx show`).
- **Images:** one 24/32-bit BI_RGB decoder; `.bmp`/`.dib` route by
  `filetype`; `view`/`open` (fullscreen viewer), `draw image` (16-color
  glyph ramp), `gfx image` (canvas blit), `image info` (scriptable WxH/bpp).
  Bounded by `P4_CONFIG_IMAGE_MAX_BYTES`.
- **Game-loop pattern** (the migrated `GFXTOOL.BAT` `-DEMO-BOUNCE` leg): `gfx init` once → per frame
  (`set /a` physics in array slots → `gfx clear` → `gfx blitmany` the
  formation → ONE `gfx show`) → `gfx stats` after. Mid-loop `screenshot`
  freezes the loop for seconds — capture once after.
- **Audio:** `beep`, `tone <freq> [ms]`, `wavplay <file>`
  (16-bit PCM mono/stereo 22050/44100 Hz), `audio status|stop|diag`,
  `audio output [auto|speaker|headphones] [/b] [/v:NAME]`,
  `mic level [ms]`, `mic hear <freq> [ms]`, `mic audit [freq]`, `mic selftest`,
  `volume <0-100>`. Single background slot (`audio stop` cuts it); batch
  files never block. First `tone` after boot logs a benign `i2s_common`
  error while still playing (managed-codec open path). Jack-aware scripts
  read the route with `audio output /b` or `/v:ROUTE` (route is `speaker` on
  boards without a jack); `audio output headphones` mutes the speaker amp
  where one exists.
- **Idle/power:** `power idle`, `sleep`, `deepsleep` (timer/GPIO wake —
  touch wake is honestly unavailable), `shutdown`/`poweroff` (PMIC cut on
  Tab5, deep sleep on reference). New input sources must notify activity so
  the idle clock resets; idle-off toggles only the backlight.

---

## 17. App packaging, distribution, testing

- `pkg list|info|verify|check|install <app> [/signed] [/force]|remove <app>|purge <app>|outdated`
  over `PKGS/<APP>/` bundles (`APPINFO` + `.ASSETS` manifests + payloads).
  Install CRC-checks everything before touching installed files and can refuse on a
  bad/missing signature, a downgrade (without `/force`), a `requires=` miss,
  or a `min_fw=` gap; remove recycles but keeps app data (with a `purge`
  hint), `purge` deletes it, `outdated` flags staged newer bundles.
  `pkg key ...` manages the trusted key; sign bundles host-side with
  `tools/pkg_sign.py`.
- **App registration (no registry):** optional APPINFO keys make apps behave —
  `handles=` (extensions for `assoc`/`open`), `setup=` (entrypoint for
  `launch <APP> /setup`), `autostart=`/`alias=` (install hints for
  `startup add` / `alias`), `data=` (uninstall manifest for `pkg purge`),
  `requires=`/`min_fw=` (install gates). Associations live in `sd:/ASSOC.INI`
  (`assoc [.ext[=app]]`, `ftype [app]`); boot apps in `sd:/STARTUP.INI`
  (`startup add|remove|list`, run after AUTOEXEC.BAT, unsupervised —
  supervised TSRs stay in SERVICES.INI). See [`ABI.md`](ABI.md) §3 and
  [`command.md`](command.md) (`assoc`/`startup` sections).
- Hybrid apps (`type=hybrid`) run a `.BAT` shim into a linked C `entry=`;
  native-only payloads are verified data (no SD execution — MCUs have no
  `dlopen`). See [`ABI.md`](ABI.md) and `docs/native_packaging.md`.
  `tools/newapp.py` scaffolds an `applib` component from `samples/whoami/`.
- **Test your app:** `python tools/p4test_run.py <COM> --only s06_batch`
  (120+ language checks) and `--only s14_apps` (reference apps, incl. the
  `appdiff` golden gate — app transcript output must stay byte-stable).
  New language coverage belongs in `tools/suites/s06_batch.py` plus the
  on-board Unity pure-helper tests (`test/main/test_*.c`, run with
  `python tools/unit_run.py <COM>`). A hardware-free pre-gate,
  `python tools/host_batch_run.py --check`, also runs the real `HELLO.BAT`
  fixture through the real interpreter with a POSIX fixture root; it covers a
  small verb subset and never signs off hardware (`harness.md` §2.2).
- **Background loops:** compute-only `while`/`for /L` bodies run fine under
  `start` (own batch context per worker; `taskkill` stops them cooperatively
  — `delay: stopped`). Display verbs refuse there by design (one shared
  canvas/TUI writer): poll sensors, log to `db`, or crunch arrays in the
  background; keep every pixel foreground. `start /wait` joins (returns the
  job's errorlevel), `start /t:secs` auto-kills, bare `start` lists the pool
  (`bg0`..`bgN`, `P4_CONFIG_BG_TASKS` slots), `start /b` emits machine rows
  (`bgN|state|exit|prio|cpu|stack|ovl|himem|line`) for scripts.
- **Task manager:** `suspend <job>` freezes a pool job (deadlines pause,
  held mutexes stay held), `resume <job>` thaws it, `nice <job> <1..3|+n|-n>`
  (`renice` alias) moves its priority inside
  `P4_CONFIG_TMGR_PRIO_MIN/MAX` (pool workers run at +2). `taskkill` wakes a
  suspended job so the stop applies at once. Pool slots only — system tasks
  stay untouchable. The `tmgr_exit`, `tmgr_svc_restart`, and `tmgr_pool_full`
  events let batch code rendezvous instead of polling (`wait tmgr_exit`).
  Reference: `apps/taskmgr/TASKMGR.BAT` (pool/services/events dashboard;
  `taskmgr` verb opens it).
- **Resident services:** `service install <name> <line> [/restart] [/noauto]`
  persists a background line in `sd:/SERVICES.INI`; the supervisor re-starts
  `/restart` services whose jobs die unexpectedly (`taskkill` counts —
  `service stop` is the off switch), bounded per boot, and re-starts autostart
  entries after AUTOEXEC.BAT. `service list|start|stop|remove` manage them.
  Reference: `SVC.BAT` (companion service), `MOODSVC.BAT` (headless heap
  sampler feeding `MOODLAST.INI`), `MEMLOG.BAT` (bounded CSV log).
- **Shared routines and the feature probe:** `APPLIB.BAT` is deployed with the
  apps and called as `gosub APPLIB.BAT::probe`. The probe is opt-in with
  `P4_APP_FEATURES=1`; when set it runs the locale formatter, `js eval`, the
  `browser` usage path and `httpget /cookie`, emitting `[M-FEAT-*]` markers.
  When unset it returns immediately, so the normal app transcript and pace are
  unchanged. `APPLIB.BAT` uses `call :label` internally (same file) and is a
  working example of a shared library beyond the Companion's `LIB.BAT`.
- **Browser showcase:** `apps/browser/BROWSER.BAT` opens `sd:/WEB/INDEX.HTML`
  offline through the `browser app` modal (the one web front door; it replaces
  the retired `WEB.BAT`). `apps/website/` holds the page; `apps/app_manifest.py`
  deploys the `WEB/` site alongside the `.BAT` and `.APPINFO` files. `CHAT.BAT`
  is the board-to-board chat menu over `chat host/peer/send/poll/status`.
- **Job coordination:** `lock <name> [/t:secs]` / `unlock <name>` (named
  mutexes, auto-released at job exit), `signal <name>` / `wait <name> [/t:secs]`
  (sticky events, one signal wakes one waiter). A job's `set` writes go to a
  private overlay (freed at exit — no leaks into the foreground); `himem`
  blocks are owner-tracked and quota-capped the same way. Nothing a job
  allocates outlives it.

---

## 18. Budgets and prohibitions (read before clever ideas)

- **Stacks:** the worker task is 28 KiB (`P4_CONFIG_COMMAND_TASK_STACK` =
  28672) and `batch → pipeline → batch` is
  recursive — deep app nesting (e.g. `launch`ed batch → `while` → `call` →
  `for`) already runs near the edge, so never add a command/line-sized
  stack local on that path: heap-allocate transient buffers (the
  expansion/chain/frame/line buffers and the `launch` path buffers all
  are). The checker task (`alarm`) keeps 8 KB for `snprintf` frames.
- **Heap:** internal DMA RAM is scarce (PSRAM is not DMA here). Large
  buffers prefer PSRAM with internal fallback (`applib` policy: ≥512 B →
  PSRAM first). SD reads never DMA into PSRAM (bounce through internal).
- **Transcript:** up to 64 KB; per-line repaint is O(transcript) — skipped
  while hidden (canvas/TUI/app covers it) with one repaint on reveal.
  `draw hold` coalesces TUI flushes; `for`/`while` defer repaints per loop.
- **Never:** a second dispatcher or dispatch table; reaching past the ops
  tables (`shell_command_ops_t`, `batch_command_ops_t`, `applib_*_ops_t`);
  `shell_bridge_*` trampolines; including `command.h`/`batch.h`/`networking.h`
  from below the layer; a second BMP parser or CRC-32; hardcoded tunables
  (new literal → `P4_CONFIG_*` + YAML twin); private modal loops (new
  surfaces are `modal_surface_t`); unbounded key waits; `portMAX_DELAY`
  modal waits without `abort_cancels`.
- **DOS-shape rule:** new language surface must look like DOS/BASIC
  (`for /L`, `%VAR:~%`, `INSTR`, `blitmany`, `switch`, `!VAR!`) and reuse the
  existing engines (set/a evaluator, calc parser, substitution runner, BMP
  decoder, modal verbs). Nothing is removed: every addition is a new switch,
  function, or verb.

---

## 19. Quick game sketch (arrays + `/L` + `while` + `blitmany`)

```bat
@echo off
rem --- init a 4-alien formation in array slots
for /L %%i in (0,1,3) do set /a AX[%%i]=%%i*40+20
for /L %%i in (0,1,3) do set /a AY[%%i]=30
gfx init 320 240
set /a frame=0
while frame LSS 200 do call :step
gfx save FORM.BMP
gfx close
exit /b 0

:step
set /a frame=frame+1
gfx clear 0
rem (move + stamp the formation; one blitmany per frame)
set /a AX[0]=AX[0]+2
gfx blitmany 0 %AX[0]% %AY[0]% %AX[1]% %AY[1]% %AX[2]% %AY[2]% %AX[3]% %AY[3]%
gfx show
return 0
```

Notes: `%AX[0]%` in the `blitmany` line expands once per `:step` call (fresh
pipeline pass per `call`), so it tracks the array; the `while` condition
uses bare names (§10.5). Cap frames so the loop always terminates; `delay`
paces it deterministically.



---

# Source: web.md

# P4MiniShell browser: information and tutorial

The P4MiniShell browser is a small DOS-style web reader built into the shell.
It parses a bounded HTML subset, applies a CSS subset, runs in-page JavaScript
on QuickJS, and paints the result into the **same 80-column TUI cell grid the
shell uses**. Pages come from the SD card (offline) or from `http://` / `https://`
over the C6's hosted Wi-Fi. There is no second renderer, no second JS runtime and
no separate window manager: `browser`, `html` and the `webapp` facade all drive
the one DOM/CSS/canvas engine.

> **Proof labels in this document.** A **host proof** is generated on a PC from
> the real firmware render path: no board, no network, no hardware sign-off. A
> **live board proof** is a panel capture taken on a device over USB serial.
> The live capture linked below is an **archived v1.4.4 campaign capture**; it
> is not a new v1.6.0 board result. The v1.6 DOS-redesign live recapture is
> still pending (`harness.md` §0/§2.2).

## Wikipedia in our browser

**Host proof** — the saved ESP32 Wikipedia fixture rendered through the one
DOM/CSS/sampler into the DOS grid, first 25 rows only. It is not a live HTTPS
fetch and not the full page the device can hold in PSRAM:

![ESP32 Wikipedia article, first 25 rows, labelled host proof](docs/assets/web/wiki_esp32.png)

**Live board proof (archived v1.4.4 capture)** — the real
`https://en.wikipedia.org/wiki/ESP32` fetched over HTTPS on the device, with
the browser address bar, status header and on-screen input row visible. The
capture predates the v1.6 DOS-redesign markers; it is evidence of an earlier
hardware campaign, **not** v1.6.0 sign-off. The matching `tui dump` transcript
is [`wikipedia_live.txt`](docs/assets/proof/wikipedia_live.txt).

![Live on-device Wikipedia render from the v1.4.4 campaign](docs/assets/proof/wikipedia_live.png)

Both images show the same renderer; only their origin differs. The rest of this
page links the fixtures and tools that reproduce each one.

---

## 1. Opening a page

At the shell prompt:

```text
browser sd:/WEB/INDEX.HTML          # offline page from the SD card
browser https://en.wikipedia.org/wiki/ESP32
browser http://user:pass@host/path  # Basic auth in the URL
browser                             # print the verb summary
```

- Anything that is **not** `http://` or `https://` is treated as a local path
  and read through the guarded storage session (normally `sd:/...`). No network
  is needed.
- `http(s)` fetches go through the one HTTP client; TLS validation needs a
  valid wall clock (`sntp sync` or `date` first). A page larger than the
  2 MB fetch budget is refused with the real reason, not silently truncated.
- Protocol-relative URLs (`//upload.wikimedia.org/...`) are promoted to `https:`
  for both pages and images, which is what the live Wikipedia markup uses.
- `browser` keeps a 150-entry history and 32 bookmarks; both are persisted on
  SD (`sd:/BROWSER.HIST`, `sd:/BROWSER.BOOK`) and held in PSRAM at runtime.
  Back/forward is instant because a rendered-page snapshot is restored from
  the PSRAM page cache instead of being fetched and parsed again.

### `html` and `webapp` — the two facades

| Verb | What it does |
|------|--------------|
| `html <file\|url>` | Renders through the **same** browser engine as a blocking modal; `Esc`/`q` closes and restores the transcript. |
| `html /no <file\|url>` | Same render, non-blocking (the page stays up and the script continues). |
| `applib_html_open()` | Native-app entry point to the same page surface. |
| `webapp open [/no] <file\|url>` | Batch-facing wrapper over `html`. |
| `webapp dump [from] [to] [/a]` | Reads the rendered cell grid through `tui dump` (`/a` adds colour runs). |
| `webapp css` | Shows the computed CSS ruleset and winning cascade rule through `browser css`. |
| `webapp js <code>` | Evaluates JS through `js eval`. |
| `webapp event <id> <click\|load\|input\|change\|submit>` | Dispatches a DOM event to the already-rendered page; no second event registry. |
| `webapp tick` | Runs due JS timers and repaints; reports how many fired. |
| `webapp images` | Prints the last render's image outcomes (see below). |

The shipped batch shim is [`apps/showcase/SHOWCASE.BAT`](apps/showcase/SHOWCASE.BAT)
(its webapp leg), and the richer example page is
[`apps/webapp/RICH.HTML`](apps/webapp/RICH.HTML).

### `browser` verb reference

| Verb | Effect |
|------|--------|
| `browser <url\|file>` | Fetch/render and push onto history. |
| `browser back` / `browser forward` | Move through history (page-cache hit when possible). |
| `browser swipe <back\|forward>` | Batch-callable version of the swipe gesture (left = forward, right = back). |
| `browser links` | List every tappable region with the command a tap would run. |
| `browser link <n>` | Resolve a relative `href` against the current page and follow it synchronously. `#fragment`, `javascript:` and `mailto:` targets are recognised and refused. |
| `browser js <element-id>` | Run an element's `onclick` handler and repaint. |
| `browser css` | Inspect rules, specificity, `!important` and order, plus computed `h1`/`th` colours. |
| `browser cache [clear]` | Report image/page cache usage, or clear both. |
| `browser vga [on\|off]` | Opt the decoded bitmaps into the optional 320x200 / 256-colour canvas. With no argument, prints the mode, blit count and canvas geometry. Text cells, links and the address/status bars are unchanged. |
| `browser live <url>` | Explicit opt-in for a real fetch on a `P4_WIFI_LIVE` board. Refuses with a named reason when the board has no live Wi-Fi path or Wi-Fi is not connected, bypasses the page cache so the verdict reflects the network, and reuses the ONE transport's verdict lines. |
| `browser bookmark [list]` / `add <name> <url>` / `del <name>` | Persisted bookmarks. |
| `browser canvas vga <id>` | Paint the page's `<canvas id>` as ONE 320x200 / 256-colour indexed frame (see §1b). Refuses honestly when no indexed canvas is open. |
| `browser audio pcm <rate> <samples...>` | Feed decoded PCM through the ONE mixer via `audio.pcm()` (see §1c). |
| `browser gamepad <index>` | Read the ONE HID-decoded gamepad slot (see §1e). |
| `browser snapshot save\|load <slot>` | Bounded, versioned page-state snapshot (see §1f). |
| `browser live stream <url> [cap]` | Stream a fetched body into the ONE storage chunk cache with a bytes/cap verdict (see §1d). |

`webapp vga on|off` is the batch-facing spelling: the `webapp` facade
(`apps/showcase/SHOWCASE.BAT` webapp leg) routes it to the same `browser vga`
verb, so there is no second canvas or a second quantiser. The facade still renders through the ONE DOM/CSS/JS engine.
The v1.7.0 additions delegate the same way: `webapp vga full <id>` → `browser
canvas vga`, `webapp gamepad <index>` → `browser gamepad`, and `webapp snapshot
save|load <slot>` → `browser snapshot`. The facade adds no surface of its own.

---

### 1b. Full-frame indexed canvas (`browser canvas vga`)

`browser vga on` keeps the additive tiled *image* presentation. `browser canvas
vga <id>` is the full-frame path: it takes the `<canvas>` registered under the
DOM id on the current page and paints it as one 320x200 frame of palette
indices on the ONE shared gfx canvas. It uses only the blessed gfx contract —
`gfx_vga_vram_mut()` is the mutable-index accessor and the honest "indexed
canvas is open" probe, `gfx_vga_column()` is the only index writer,
`gfx_vga_dirty()` declares the rectangle, and `gfx_present_vsync_subscribe()`
hooks the ONE panel vsync owner for vsync-paced presents. Per-pixel colour uses
the ONE `ansi_cga_nearest()` DOS/CGA palette; there is no second quantiser,
palette, surface, framebuffer stage or task. Transparent/stale pixels are
cleared through the one indexed fill path first.

With no indexed canvas (`gfx vga init` has not run, or the canvas was closed),
the verb prints `browser.canvas.vga=fail:reason=no_indexed_canvas` and returns a
non-zero ERRORLEVEL — it never allocates a private canvas or fakes a frame.
Text, links and CSS colours stay on the one 80x25 DOS cell path; the indexed
frame is an additive presentation. `browser vga off` unsubscribes the vsync
hook without touching anyone else's hook (the owner matches callback + context).

### 1c. Audio in pages (`audio.pcm` / `browser audio pcm`)

`audio.pcm(rate, samples)` takes a JS array of signed 16-bit samples and feeds
it through `audio_mix_stream_pcm(audio_mix_stream_handle(), ...)` — the SAME
mixer, codec and single playback task used by `audio.play()` and `audio mix`.
There is no second audio path, decoder or playback task. Supported rates and
the bounded ring are those of the one stream mixer (8000..48000 Hz); an
unsupported rate or an over-long array returns `false` explicitly. The feed is
bounded to `JS_AUDIO_PCM_MAX` samples so a page cannot allocate an unbounded
buffer. Local/WAV playback stays on the existing `audio.play()` front door,
which already uses the one decoder; the JS binding is the small PCM surface
for synthesized page audio. `browser audio pcm <rate> <samples...>` is the
batch spelling and delegates to the same binding. Silence is never reported as
a success: the binding returns the mixer's honest verdict.

### 1d. Large pages, live fetch and chunked streaming

Offline pages larger than the old whole-file cap are read through the ONE
storage chunk handle — `storage_chunk_open()` / `storage_chunk_read_at()` /
`storage_chunk_close()` — into a heap buffer that goes straight to the ONE HTML
parser; an over-cap file is refused with `browser.chunk=fail:reason=over_cap
bytes=... cap=...`, never truncated into a false success. Small settings files
(history/bookmarks) keep the original whole-file reader.

`browser live <url>` keeps its `P4_WIFI_LIVE` opt-in and named refusal reasons.
`browser live stream <url> [cap]` fetches through the ONE HTTP client
(`networking_http_get_bounded`) and streams the body into a bounded chunk cache
via `storage_chunk_write_at()`, emitting an explicit `bytes/cap` verdict. There
is no second HTTP client and no second filesystem, and WAD/game-specific paths
are forbidden.

### 1e. Raw input and gamepads in pages

The browser subscribes to the ONE TUI raw-input multiplexer
(`tui_raw_input_subscribe`) — no second event loop or HID decoder. Keyboard and
mouse still go through the existing modal path. `webapp gamepad <index>` /
`browser gamepad <index>` read the ONE HID-decoded slot via `app_gamepad_state()`
(shared by USB and Bluetooth). JS `gamepad(index)` returns a minimal
Web-Gamepad-like object with `axis`/`axes`, `buttons`, `connected` and `index`.
A disconnected, fake or out-of-range controller is `connected: false` (or
`null`), never a fabricated connect.

### 1f. Bounded webapp snapshots (`webapp snapshot`)

Small settings stay in `app_ini_*`. A whole page/viewport snapshot is bigger,
so `webapp snapshot save|load <slot>` uses the bounded versioned slots
`app_save_slot_put()` / `app_save_slot_get()` (up to `APP_SAVE_SLOT_MAX_BYTES`,
`APP_SAVE_SLOT_COUNT` slots). Each payload carries a format version, a magic and
a CRC-32 from the ONE CRC core (`storage_crc32_update`), committed atomically
through the existing storage path. A stale version, bad magic, short read or
CRC mismatch prints an explicit `webapp.snapshot=fail:reason=...` verdict and
never loads corrupt state.

### 1g. Microsecond timing and the frame driver

`performance.now()` now reads the ONE clock core at microsecond precision
(`app_now_us()` is installed as the jsengine clock provider in firmware; the
host gate may install a deterministic provider). The returned value is still a
monotonic millisecond count — the fractional part is the microsecond remainder —
so existing `ms` comparisons keep working. `frame(cb)` is a bounded
requestAnimationFrame-style driver that reuses the ONE timer queue as a 16 ms
repeating callback; `frame.cancel(id)` uses the existing cancel path.
`timers.run()` semantics are unchanged.

---

### Responsive images and the one quantiser

`dom_image_best_src()` (the pure selector over the parsed DOM) runs in the
browser's flat image prefetch. It chooses a `<picture><source>` candidate first
(only decodable types), then the node's `srcset`/`sizes`, then a `loading="lazy"`
`data-src`, then `src`. The chosen URL is aliased to the written source before
the ONE loader/cache lookup, so a page with dozens of references makes ONE
fetch and holds ONE decoded entry per reference. Intrinsic width/height from the
decoder are fitted to the 80x40 cell budget; a larger candidate is admitted only
after a real PSRAM allocation probe, never by raising a hardcoded cap blindly.
Every image still produces exactly one `webapp.image kind=/src=/state=` outcome
line (see §2), so a failed decode is never silently dropped.

With `browser vga on`, the decoded RGB565 surface — from `<img>`, CSS
`background-image` and `<canvas>` snapshots alike — is handed to
`gfx_vga_blit_rgb565()` into a deterministic 3-3-2 (256-entry) palette. That is
the ONE quantiser; the cell sampler, the DOS 16-colour palette and all 80x25
text/link geometry stay byte-identical to the default path.

---

## 2. `webapp images` outcome vocabulary

Each report line has this shape:

```text
webapp.image kind=img src=... state=resized native=800x600 fit=80x37 alt=...
webapp: N image outcome(s)
```

| Field | Values / meaning |
|-------|------------------|
| `kind` | `img` (element), `canvas` (bitmap drawn by JS), `background` (CSS `background-image` backdrop). |
| `src` | Resolved source URL, element id for canvas, or `-`. |
| `state` | `ok` (decoded at native cell size), `resized` (decoded then fitted to the page budget), `missing` (load/decode failed; alt text or no backdrop), `fallback` (no bitmap; element fallback content is shown). |
| `native` / `fit` | Native pixel size and the cell grid actually painted. |
| `alt` | Element alt text, or `-`. |

The report is transient page state, capped at 12 lines, and is reset on each
render. It comes from the same `dom_image_report_t` callback the renderer uses,
so there is no second image decoder or second vocabulary. A URL that fails to
decode is recorded as bad and is not refetched on later references.

---

## 3. What the page engine actually supports

### HTML subset

Headings, paragraphs, lists, links, images, tables (`colspan`, box-drawn
borders), `pre`, blockquotes, rules, semantic elements (`main`, `header`,
`nav`, `section`, `footer`, `figure`, `form` …), form inputs/select/button, and
`<canvas>`. `<script>` and `<style>` are treated as raw text, so a `<` inside
JS is not parsed as markup. Inline depth is capped at 24 levels and block
nesting at 32; past the cap the subtree degrades to flat text rather than
overflowing the command worker's stack. Entity decoding is longest-match with
legacy no-semicolon forms and numeric clamps; malformed/truncated markup is
repaired by the bounded parser before rendering. `<main>` gets reader focus so
mobile-site navigation cannot fill the viewport.

### CSS subset

Tag/class/id/attribute selectors, descendant and child combinators,
specificity (`id.class.type`), `!important` and source order; `color`,
`background`/`background-image`, alignment, font weight/decoration, opacity,
`rgba()`/`transparent`, units, gradients, shadows and rounded corners. The
cascade is one ruleset shared with the ANSI reader. A bounded responsive
`display:grid`-style column mapping is supported; **full flexbox/grid layout,
cookies and sessions are not supported by design**. Browser tabs exist
(`browser tab`, up to `P4_CONFIG_BROWSER_TAB_MAX` = 8).

### JavaScript subset

One embedded QuickJS engine with `document.*` access, `addEventListener`,
`onload`/`onclick`, timers, `console.log`, `fetch` and DOM mutation from
scripts. Scripts and handlers run on the one timer pump; JS-created nodes are
rendered through the same DOM tree. The JS heap is capped at 512 KB and a page's
inline script budget is bounded. v1.7.0 adds microsecond `performance.now()`,
the bounded `frame(cb)` / `frame.cancel(id)` animation driver (§1g),
`audio.pcm(rate, samples)` (§1c) and `gamepad(index)` (§1e). All four reuse the
existing runtime, timer queue, mixer and HID path — no second engine, clock,
codec or input loop.

### Canvas 2D

A pure RGBA Canvas 2D core implements fill/stroke, paths, arcs, transforms,
alpha, bitmap text, save/restore, gradients, shadows and rounded rectangles.
The canvas bitmap is snapshotted and mapped through the **same packed cell
image path as `<img>`**; a canvas with no 2D context shows its fallback content.

### DOS presentation

Every surface — shell, `.bat` app, browser page and native app — is drawn by
the one TUI cell renderer:

- 80 columns, 25 visible rows in landscape; a portrait panel turns the extra
  height into more rows while keeping 80 columns where a committed cell fits.
- CP437 box glyphs, a chunky bitmap cell font, the DOS/CGA 16-colour palette,
  an address bar at the top and a status line at the bottom.
- Images and canvas frames are nearest-neighbour sampled to DOS colour cells
  through the one RGB565 → luminance ramp → CGA palette path.
- Colours, `opacity` and `rgba()` are composited once into the DOS cell colour
  so the TUI and ANSI output agree.

---

## 4. Image support (verified from source)

| Format | Ingest path | Decoder | Notes |
|--------|-------------|---------|-------|
| BMP (24/32-bit `BI_RGB`, bottom-up or top-down) | `gfx_bmp_parse_header_ex()` → `gfx_bmp_decode_scaled_565()` in `components/gfx/` | project BMP core | The strict sprite form `gfx load` accepts 24-bit bottom-up. RLE and other bit depths are rejected. |
| PNG | `components/imgdec/` (`imgdec_probe` → `imgdec_decode_scaled`) | LodePNG (the copy LVGL already compiles) | Native dimensions must be within `P4_CONFIG_IMGDEC_MAX_W/H` (512×512) or the image is reported as unknown and falls back to alt text. |
| JPEG | `components/imgdec/` | TJpgDec (the copy LVGL already compiles) | Same native-size cap and fallback behaviour. |
| **WebP** | none | **not supported** | There is no WebP branch in `imgdec_probe()`, no WebP decoder in `components/`, and no WebP string anywhere in the firmware sources. An unsupported source shows its `alt` text. |
| GIF / SVG / AVIF and other web formats | none | not supported | Same honest fallback: alt text / fallback content. |

`components/imagefile/imagefile.c` is the one in-memory decoder: it routes
PNG/JPEG to `imgdec` and BMP to `gfx`, then returns an RGB565 surface.
`browser_load_image()` in `components/command/browser_commands.c` uses it for
both `<img>` and CSS backgrounds, samples the surface into DOS cells and caches
the result by resolved URL. Undecodable URLs are cached as bad so a page with
dozens of references to the same broken image does not refetch it.

**Direct answers:** JPG/JPEG **is** supported. WebP **is not** supported.
WebP is **not needed for the documented Wikipedia proof**: the offline
`wiki_esp32.html` fixture uses BMP images, and the live capture proves the
device renders the real article, whose image URLs are resolved through the
same protocol-relative `upload.wikimedia.org` handling. Format is sniffed from
magic bytes (not the file extension), so PNG/JPEG sources render whether the
URL ends in `.png`, `.jpg` or `.jpeg`. If a site serves only WebP, the image is
not decoded and the page shows its alt text; no WebP decoder is planned for
this firmware.

Licensing note: `imgdec` is a thin wrapper over the PNG/JPEG libraries already
shipped in vendored LVGL; it adds no new third-party source. See
[`licence.md`](licence.md).

---

## 5. Limits and honest degradation

| Limit | Value / behaviour |
|-------|-------------------|
| HTTP page body / SD page file | 2 MB (`P4_CONFIG_HTTP_MAX_BODY_BYTES`); oversized inputs are refused, not truncated. |
| Page buffer | 2000 rows in PSRAM (`P4_CONFIG_TUI_PAGE_ROWS`); 25 visible in landscape, more in portrait. |
| Tables | 16 rows × 8 columns, with `colspan` clamped to the remaining columns (`DOM_TABLE_MAX_ROWS` / `DOM_TABLE_MAX_COLS` in `dom_render.c`). |
| Image source | 64 KB per `<img>`/background (`P4_CONFIG_BROWSER_IMAGE_MAX_BYTES`); native PNG/JPEG dimensions capped at 512×512. |
| Image cell fit | 80×40 cells (`P4_CONFIG_BROWSER_IMAGE_MAX_WIDTH/HEIGHT`); all supported images render, scaled to fit, with no size filter. |
| URL / bookmarks / history | 512-byte URLs; 32 bookmarks; 150 history entries; image reports capped at 12. |
| JS | 512 KB heap, bounded inline script budget, one timer pump. |
| DOM | Node and arena caps in PSRAM; unbounded pages degrade rather than exhausting memory. |
| History/bookmark persistence | `sd:/BROWSER.HIST`, `sd:/BROWSER.BOOK`. |
| Network | Fetch is synchronous on the shell worker by design; the LVGL task keeps the display alive, but shell commands pause until the page is ready. |

---

## 6. Navigation: touch, mouse, keyboard and synthetic `ui`

- **Touch:** tap a link to follow it (the same resolver `browser link <n>`
  uses); drag to scroll the page; long-press then drag to select a cell range;
  tap inside the selection to copy it; swipe right/left for back/forward.
- **Mouse:** wheel scrolls the page; USB/BLE mice can drive an opt-in pointer
  (`usb mouse cursor|click on`), with `usb mouse move <x> <y>` and
  `usb mouse click` as the serial equivalents.
- **Keyboard:** arrow keys move/cursor; `PageUp`/`PageDown` scroll one visible
  page through the same viewport/present path as Up/Down; `Esc`/`q` closes the
  blocking `html` modal. On-screen keyboard keys auto-hide for a physical
  keyboard.
- **Selection:** one shared selection core backs the page, modal pagers and
  transcript scrollback. `ui selection copy|clear` is the script form.
- **Synthetic `ui` verbs** (batch-friendly; set ERRORLEVEL; `/b` bare output,
  `/v:NAME` result) let a script or host driver reproduce gestures without a
  finger: `ui tap <x> <y> [ms]`, `ui longpress <x> <y> [ms]`,
  `ui swipe <x1> <y1> <x2> <y2> [ms] [steps]`, `ui press <x> <y>`,
  `ui move <x> <y>`, `ui release`, `ui target <id> [ms]`,
  `ui key <label> [ms]`, `ui targets [/b] [/v:NAME]`,
  `ui hit <x> <y> [/v:NAME]`, `ui state [/b] [/v:NAME]`. While a modal blocks
  the worker, the console-reader path accepts these same gestures over serial.

---

## 7. Reproduce the proofs

### Offline Wikipedia host proof (no board)

Linux/WSL2 with ESP-IDF v5.5.6 sourced. These commands open no serial port and
are **pre-gates only**:

```powershell
python tools/host_browser_gate.py --check      # real DOM renderer, 18 fixtures
python tools/host_browser_gate.py --self-test  # red canaries; proves the gate can fail
python tools/host_webapp_gate.py --check       # text/colour-run baselines
python tools/make_webapp_proof.py --update     # DOS feature + form proofs (--check / --self-test too)
python tools/visual_proof_gate.py --check      # palette, CP437 borders, ink bands, signatures
python tools/make_web_screenshots.py --check   # committed DOS web proof PNGs
```

Three further common-page fixtures exercise the responsive/indexed path without
changing the 12 existing baselines: `responsive_gallery.html` (srcset + sizes +
lazy), `picture_card.html` (`<picture>` + CSS background) and `canvas_vga.html`
(`<canvas>` + background + img). Their cell-path output is captured as exact
baselines. The gates also check an optional `webapp.vga mode=indexed` line
(320x200 canvas, 256 palette entries, the one `gfx_vga_blit_rgb565` quantiser)
with red canaries for a missing image, a wrong outcome and a duplicate
signature; a renderer that does not emit the line is an explicit **SKIP**, never
a fabricated PASS. A developer can capture a real board run with
[`live_capture.py`](tools/host/fixtures/webapp/live_capture.py); it is opt-in,
needs a serial port and a URL, and can never write into `baseline/` or
`docs/assets/proof/`.

The fixture is [`wiki_esp32.html`](tools/host/fixtures/webapp/wiki_esp32.html);
the rendered proof is [`docs/assets/web/wiki_esp32.png`](docs/assets/web/wiki_esp32.png)
(first 25 rows only). The four DOS showcase pages are
[`portal.html`](tools/host/fixtures/webapp/portal.html),
[`dashboard.html`](tools/host/fixtures/webapp/dashboard.html),
[`article.html`](tools/host/fixtures/webapp/article.html) and
[`form.html`](tools/host/fixtures/webapp/form.html), rendered to
`screenshots/web/` with byte-identical documentation copies under
`docs/assets/web/`. See [`harness.md`](harness.md) §2.2 and
[`tools/README.md`](tools/README.md).

### Live board proof (hardware, when a board is attached)

`tools/p4test_run.py <COM_PORT> --only s21_wikipedia` with
`P4_WIFI_LIVE=1` fetches the real HTTPS article, requires a full render (a
size-cap degradation is not accepted), and stages
`screenshots/proof/wikipedia_live.png`, `web.png` and `wikipedia_live.txt`.
A skipped live leg **fails** the suite. `tools/publish_proof.py` is the only
publish path into `docs/assets/proof/`. The committed
[`docs/assets/proof/wikipedia_live.png`](docs/assets/proof/wikipedia_live.png)
is the archived v1.4.4 result; a v1.6.0 recapture is pending. See
[`harness.md`](harness.md) "Live-browser proof (hard gate)" and
[`docs/assets/README.md`](docs/assets/README.md).

---

## 8. Where to go next

- [`readme.md`](readme.md) — overview, quick start and the screenshot gallery.
- [`docs/apps.md`](docs/apps.md) — reference app gallery with proof origins.
- [`docs/assets/README.md`](docs/assets/README.md) — capture and publish rules.
- [`command.md`](command.md) — full command reference (`browser`, `html`, `webapp`, `ui`).
- [`documentation.md`](documentation.md) — module map, rendering and the one-renderer ADRs.
- [`ai-context.md`](ai-context.md) — image support rules and change discipline.
- [`harness.md`](harness.md) — test ladder and why a host pass is never hardware sign-off.



---

# Source: API.md

# Hosted Module API

This document lists the C API each component exposes to the rest of the
firmware, organized by module and mirroring the headers under `components/`.

> **Current public API reference (v1.7.0).** For the working rules and
> invariants behind these functions see [`ai-context.md`](ai-context.md); for
> integration examples see [`SDK.md`](SDK.md); for the user-facing command
> surface see [`command.md`](command.md). Current verified test baselines live
> in [`test/README.md`](test/README.md).

## Shared integration pattern
- `main/main.c` is the application entry point: boot sequencing, LVGL event callbacks, UI construction, and the c6ota/usb host bridges. It holds no command implementations and no shell state.
- `components/shell` owns the transcript and async buffer, command history, debug log, UART console, the input-line prompt contract, and the system info commands.
- `components/storage` owns the guarded volume sessions (SD + USB slots), persistent mount tracking, path resolution, FATFS conversion, size formatting, DOS wildcard matching, the RAM-only current working directory, the output-redirection writer, and every DOS file command.
- `components/batch` owns the batch engine (file execution, `:label`s, `goto`, `call :label`, `gosub`/`return`/`on`, `for` loops, the `|` pipe operator), the RAM-only environment variables and PATH, variable expansion, errorlevel, and the batch language commands.
- `components/command` owns the single dispatcher, the execution pipeline, output-redirection parsing, the worker task, the hardware commands, the UI query commands, and the remaining system commands.
- `components/ansi` owns the ANSI/VT escape sequence processing: SGR color palette, format string builder, text processing.
- `components/display` owns all display hardware state: rotation, resolution, refresh rate, brightness, power management, and touch handle.
- `components/windows` owns the LVGL screen layout: named regions, dynamic scaling, rotation-aware layout, and consistent styling.
- `components/header` owns the fixed top-bar UI for notifications and passive status display.
- `components/editor` owns the DOS-style `edit` text editor: the byte-preserving document model, the modal LVGL surface (syntax-coloured spans, block cursor, selection overlay, status-bar prompts), and the worker-task session. It is a surface on the shared modal runtime.
- `components/modal` owns the shared modal runtime (`modal.{h,c}`) and the 12 ready-made batch surfaces `dialog`, `list`, `ask`, `browse`, `view`, `hexview`, `image`, `form`, `form-ex`, `picker`, `progress` and the browser `html` surface (`modal_surf.{h,c}` + `components/command/browser_commands.c`), plus the `mpick`/`mprog`/`mformx`/`mstack` picker/progress/form/session-stack verbs. The `edit` editor is the 13th surface on the same runtime.
- `components/led` owns the WS2812 RGB status LED on GPIO26 (espressif/led_strip over RMT), the
  animation task, and the auto status / event notification engine.
- `components/networking` owns hosted Wi-Fi runtime state and also bootstraps the hosted Bluetooth module.
- `components/usb` owns USB Host Library state, USB MSC storage, and USB HID keyboard or mouse debug behavior.
- `components/c6ota` owns the shell-visible ESP32-C6 OTA workflow and depends on `components/networking` for Wi-Fi wait and restore hooks.
- `components/tui` owns the 80x25 TUI cell buffer, the drawing primitives and `tui_flush`; `tui_frame.h` adds the one double-buffered cell renderer/dirty-rect/image sampler and `tui_widgets.h` the focus/layout/scroll/route layer. It is reached by the `draw`/`tui` verbs and by `components/windows`.
- `components/gfx` owns the pure RGB565 raster core (surface/pixel/line/rect/circle/blit plus AA/gradient/atlas/composite/dither), BMP header parse + decode, 565→888 row conversion, and the `gfx_vga_*` indexed Mode 13h canvas. It has no LVGL dependency; the `gfx` command glue is `components/command/gfx_commands.c`.
- `components/db` owns the Palm-OS-style SD record store (`sd:/DBS/<name>.DB`); the `db` command lives in `components/command/db_commands.c`.
- `components/alarm` owns the SD alarm/event store and the single background checker; the `alarm`/`cal` commands live in `components/command/alarm_commands.c`. Events carry optional sync identity (`uid`/`modified`, see `alarm_set()`).
- `components/pim` owns the single vCard 3.0 / iCalendar VEVENT codecs plus sync identity and newer-wins merge (`uid=`/`mtime=` contact payload fields, `pim_db_upsert`/`pim_alarms_upsert`, `pim get` backfill) and the shared PIM store behind `pim contact|task|today|init`; the `pim` verbs live in `components/command/pim_commands.c` and `export`/`import` are thin shells over the add/render paths.
- `components/filetype` owns the one extension→kind registry (batch/markdown/json/text/image/html/xhtml/xml/script) used by the editor, viewer, `launch`, `dir`, and the batch resolver.
- `components/markdown` owns the CommonMark-subset renderer used by the `markdown` verb and `view *.md`, the HTML serializer, the print paginator, the **HTML reader** (`html_read.c`, the inverse serializer) used by `view`/`type` of `.html`/`.htm` and the editor preview, and the unified DOM renderer (`dom_render.c`) + the one CSS colour parser (`css_color.c`) shared by the browser/TUI page.
- `components/font` owns the font registry (roles/sizes/fallbacks), the SD TTF loader, CJK auto-attach, and the theme table.
- `components/boot` owns the `CONFIG.SYS` parser and `AUTOEXEC.BAT` runner (plus default-file generation).
- `components/storage/storage_csv.c` owns the one RFC-4180-subset CSV parser (`csv_split_line`) shared by the `csv` and `export` command bodies; `components/db/` owns the one `k=v` field parser (`db_field_get`).
- `components/networking/tcpterm.c` owns the one-shot TCP terminal (`tcpterm`), with the other lwIP socket surfaces.
- `components/usb/userial.c` owns the lazy CDC-ACM class driver + byte API/RX ring; the `usb userial` verbs live in `components/command/userial_commands.c`.
- `components/clock/clock_timer.c` owns the named stopwatch slots behind `timer`/`stopwatch`.
- `components/gfx/gfx_view.c` owns the world-coordinate viewport (map/clip/nice-step) behind `plot`.
- `components/clock` owns time/SNTP/timezone services and the `date`/`time`/`timezone`/`sntp` verbs.
- `components/audio` owns the codec path (ES8311 on the reference board, ES8388 on the Tab5), volume, output routing, and the background tone/WAV engine (`audio_engine.c`: one Q16 mixer, ADSR, sequencer, SFX bus and ducking); the verbs parse in `components/command/audio_commands.c`. The BSP owns the amp/jack pins; audio owns the route policy.
- `components/applib` is the native-app runtime/ABI library (umbrella `applib.h` over the lean `applib_*.h` headers).
- All modules keep user-visible behavior in the shell transcript or fixed status header instead of returning rich status objects to the caller.

### Dependency direction

```
main  ->  command  ->  batch  ->  storage  ->  shell  ->  ansi, display, windows, header, keyboard, clock
                 modal <- editor
```

No component declares `main` as a requirement. Two registered function tables invert the only
upward dependencies rather than creating include cycles — the same pattern
`components/networking` uses with `networking_host_ops_t`:

| Table | Declared in | Registered by | Lets the lower layer reach |
|-------|-------------|---------------|-----------------------------|
| `shell_command_ops_t` | `shell.h` | `command_init()` | dispatch, cwd, volume, SD mount state, battery |
| `batch_command_ops_t` | `batch.h` | `command_init()` | the full command pipeline for nested lines |

## Shell Core API

Declared in `components/shell/shell.h`.

### Command module hooks

```c
typedef struct {
    void        (*execute_command)(char *command);
    const char *(*get_cwd)(void);
    int         (*get_volume_percent)(void);
    bool        (*sd_is_mounted)(void);
    esp_err_t   (*battery_read)(int *battery_mv, int *percent, int *raw, int *gpio_mv);
    /* External-module accessors (all NULL-checked before use): */
    bool        (*wifi_is_connected)(void);
    bool        (*wifi_get_rssi)(int *rssi_out);
    const char *(*wifi_state_string)(void);
    void        (*append_sysinfo_summary)(void);
    bool        (*bluetooth_is_enabled)(void);
    bool        (*bluetooth_is_connected)(void);
    bool        (*usb_is_connected)(void);
    bool        (*usb_is_keyboard_attached)(void);
    bool        (*bg_jobs_running)(void);
    bool        (*usb_key_to_ascii)(uint8_t key_code, uint8_t modifiers, char *out);
    bool        (*c6ota_is_pending)(void);
    bool        (*c6ota_is_busy)(void);
    void        (*pm_notify_activity)(void);
    int         (*pm_ms_until_idle_off)(void);
    bool        (*time_auto_sync)(void);
    int         (*complete_line)(const char *line, int match_index,
                                 char *out, size_t out_size);
    int         (*ghost_line)(const char *line, char *out, size_t out_size);
} shell_command_ops_t;

void shell_register_command_ops(const shell_command_ops_t *ops);
```
- Registered once by `command_init()`. Passing `NULL` clears the table.
- Every hook is NULL-checked at the call site, so the shell degrades gracefully if used
  before the command module initializes.
- The external-module accessors let `shell.c` read state from the networking, Bluetooth,
  USB, and C6 OTA modules without including their headers, keeping the dependency
  direction one-way.
- `complete_line` backs USB Tab completion: it parses the whole `line` and fills `out` with the
  `match_index`-th match (0-based) for its last word — help-table command names, aliases,
  installed apps, usage-derived subcommands/flags, and SD paths — returning the total match
  count (capped by `P4_CONFIG_COMPLETION_MAX_MATCHES`). Implemented by `command_complete_line()`.
- `ghost_line` backs the inline ghost suggestion (`P4_CONFIG_COMPLETION_GHOST`): it is SD-free
  (command names + usage tokens only) so it can run on every keystroke.
  Implemented by `command_ghost_line()`.

### Semantic output helpers
```c
void shell_print_heading(const char *format, ...);
void shell_print_field(const char *label, const char *format, ...);
void shell_print_field_num(const char *label, long value);
void shell_print_ok(const char *format, ...);
void shell_print_error(const char *format, ...);
void shell_print_warning(const char *format, ...);
void shell_print_muted(const char *format, ...);
void shell_print_usage(const char *format, ...);
```
- Apply the shared palette from `components/ansi/ansi_palette.h`, so commands never choose
  colours themselves. Each emits its own reset and trailing newline.
- The caller's text is rendered with real `vsnprintf` before the colour wrap, so printf
  flags work and a value containing `@` cannot be mistaken for a colour specifier.
- Prefer these over raw `shell_transcript_appendf_ansi()` for headings, labelled fields,
  and the success / error / warning / usage shapes. Use `shell_transcript_appendf_ansi()`
  with `SH_*` macros directly only for composite lines that mix several categories.

### Transcript
```c
void        shell_transcript_append_text(const char *text);
void        shell_transcript_appendf(const char *format, ...);
void        shell_transcript_append_ansi(const char *text);
void        shell_transcript_appendf_ansi(const char *format, ...);
void        shell_schedule_transcript_appendf(const char *format, ...);
void        shell_schedule_transcript_appendf_ansi(const char *format, ...);
void        shell_transcript_reset(void);
void        shell_history_transcript_scroll_to_end(void);
void        shell_force_transcript_scroll_to_end(void);
size_t      shell_transcript_get_length(void);
const char *shell_transcript_get_text_from(size_t offset);
```
- `shell_schedule_transcript_appendf()` is the safe entry point from non-LVGL tasks
  (plain); `shell_schedule_transcript_appendf_ansi()` is the ANSI variant — it
  formats via `ansi_vformat` and the async flush dispatches to
  `shell_transcript_append_ansi` when the staged text contains `ESC` (`ansi_contains_escapes()`),
  otherwise to the plain append. Use the `_ansi` form for any coloured output
  from a non-LVGL task (e.g. networking, `main.c` progress).
- `shell_history_transcript_scroll_to_end()` follows only when the view is near the bottom
  (used after background/async output). `shell_force_transcript_scroll_to_end()` pins the
  view to the newest output regardless of position and is the command-submission path.
- `shell_transcript_get_length()` / `shell_transcript_get_text_from()` let the command
  module capture the output delta produced by a single command for `>` / `>>` redirection.
- `shell_redirect_capture_active()` reports an open capture window so commands
  skip human framing (headers, summaries) from redirected output (`find` uses it).

### Command history
```c
void        shell_store_command_history(const char *command);
void        shell_recall_history(int direction);   /* -1 older, +1 newer */
const char *shell_get_history_draft(void);
void        shell_reset_history_cursor(void);
bool        shell_command_should_store_history(const char *command);
void        shell_format_command_for_transcript(const char *command, char *output, size_t output_size);
size_t      shell_history_get_count(void);
const char *shell_history_get(size_t index);       /* 0 = oldest */
void        shell_history_clear(void);
```
- `shell_command_should_store_history()` returns false for `wifi connect <ssid> <password>`
  and while a C6 OTA confirmation is pending.
- `shell_format_command_for_transcript()` masks the password argument (also for
  `pim net ... /p:<pass>`, same `/p:` convention as `crypt`).
- The history is heap-backed (`strdup`d lines, depth + total-byte cap); the accessors feed
  the `history` command's SD save/load.

### Input line
```c
void shell_input_line_set_text(const char *command_text);
void shell_input_line_reset(void);
void shell_extract_input_text(char *output, size_t output_size);
void shell_input_line_repair_prompt(const char *text);
void shell_input_line_paste(const char *text);
```
- The input line always renders the shell prompt as a literal prefix. These helpers are the
  only place that knows about that contract.
- `shell_input_line_paste()` inserts text at the cursor via `lv_textarea_add_text` (LVGL-locked,
  safe from any task); it is what `paste` calls.

### RAM clipboard
```c
void        shell_clipboard_set(const char *text);
void        shell_clipboard_set_file(const char *path);
const char *shell_clipboard_get(void);
bool        shell_clipboard_is_file(void);
bool        shell_clipboard_copy_transcript(int n_lines);
```
- Shell-core clipboard backing `clip` / `paste`. `shell_clipboard_copy_transcript(n)` copies
  the last n lines of the plain transcript (the same read the `>` redirection path uses).
  The `clip`/`paste` commands in `components/command/` call these and do the file-side work
  (`clip read`, `paste <dest>` copy) with storage helpers.

### Interactive keypress wait
```c
void shell_key_wait_begin(void);
void shell_key_wait_end(void);
bool shell_key_wait_is_active(void);
bool shell_wait_for_key(uint32_t timeout_ms, char *key_out);
bool shell_key_input_available(void);
bool shell_key_wait_submit(char key);
bool shell_read_line(char *output, size_t output_size, uint32_t timeout_ms);
```
- `shell_key_wait_begin()` flushes stale keys and marks the shell as waiting; every input
  source then routes keystrokes into the key queue instead of the command line. Pair it with
  `shell_key_wait_end()` on every return path.
- `shell_wait_for_key()` blocks until a key arrives or the timeout elapses. It returns false
  immediately when no wait is active, so a caller that forgets `begin` cannot hang.
- `shell_key_input_available()` reports whether the UART console is running or a USB keyboard
  is attached. Commands check it first and fall back to a timed path on a headless board.
- `shell_key_wait_submit()` is what the UART reader, the USB HID bridge, and `main.c`'s LVGL
  input-line callback call. It is a no-op when no wait is active.
- `shell_read_line()` collects a whole line, echoing as it types and opening its own keypress
  wait so input never reaches the command dispatcher. Backspace edits, ESC cancels, Enter
  submits. Returns false on cancel, timeout, or when no key source is attached. Backs `set /p`.

### Runtime prompt template
```c
void        shell_prompt_set_template(const char *template_text);
const char *shell_prompt_get_template(void);
const char *shell_prompt_render_plain(void);
void        shell_prompt_reset(void);
```
- One template drives both the UART console prompt and the LVGL input line.
- Supported metacharacters: `$p` path, `$g` `>`, `$l` `<`, `$b` `|`, `$n` drive, `$d` date,
  `$t` time, `$v` version, `$s` space, `$_` newline, `$q` `=`, `$$` `$`, `$a` `&`, `$c` `(`,
  `$f` `)`, `$e` ESC, `$h` destructive backspace. Codes are case-insensitive and an unknown
  code renders literally, both matching COMMAND.COM.
- `shell_prompt_render_plain()` omits `$e` because an LVGL textarea cannot render escapes.
- Passing NULL or an empty string to `shell_prompt_set_template()` restores the default.

### Debug log
```c
void   shell_debug_log_push(const char *tag, const char *message);
void   shell_record_errorf(const char *tag, int error, const char *format, ...);
void   shell_record_warningf(const char *tag, const char *format, ...);
void   shell_record_infof(const char *tag, const char *format, ...);
size_t shell_get_warning_count(void);
size_t shell_debug_get_count(void);
bool   shell_debug_get_entry(size_t index, char *out, size_t out_size);
void   shell_command_debug(void);
int    shell_command_ps(int argc, char **argv);   /* 0 ok, 2 usage; /O: sort */
```
- `shell_command_ps()` implements `ps` / `tasks` / `top`: a read-only FreeRTOS
  task table (name, state, priority, core, stack high-water mark, per-task
  CPU% since the previous sample). It reads a heap-allocated
  `uxTaskGetSystemState()` snapshot capped by `P4_CONFIG_TASK_SNAPSHOT_MAX` and
  never mutates tasks. `/b` emits uncoloured machine-parsable rows; `/O:` sorts
  by `N` name / `C` CPU / `S` stack / `P` priority / `T` state (`-` reverses,
  name tie-break) with `top` defaulting to CPU-descending. Returns an
  ERRORLEVEL the dispatcher records (0 ok / 2 usage).
- Sorting uses `shell_task_row_compare()` (pure, unit-tested): the normalized
  row type is `shell_task_row_t` with the `shell_task_sort_key_t` enum, both in
  shell.h.

### Quoting and escaping
```c
typedef enum { SHELL_QUOTE_NONE, SHELL_QUOTE_DOUBLE, SHELL_QUOTE_SINGLE } shell_quote_state_t;

char *shell_find_unquoted_char(const char *text, char target);
char *shell_find_unquoted_any(const char *text, const char *targets);
bool  shell_has_unquoted_char(const char *text, char target);
char *shell_unescape_in_place(char *text);
```
- One scanner backs the argument tokenizer, redirection parsing, pipe splitting, chain
  splitting, and variable expansion, so those surfaces cannot disagree about syntax versus data.
- Rules: `"text"` groups and still expands variables, `'text'` groups literally with no
  expansion, and `^c` makes any single character literal (`^&`, `^|`, `^>`, `^"`, `^^`).
- `shell_unescape_in_place()` removes the markup once an extent is known. Redirection targets
  and every tokenized argument pass through it, so handlers receive literal values.
- Any new code that searches a command line for an operator must use these rather than a local
  quote check.

### Command chaining
```c
typedef enum {
    SHELL_CHAIN_FIRST,        /* first segment, always runs */
    SHELL_CHAIN_ALWAYS,       /* preceded by &  */
    SHELL_CHAIN_ON_SUCCESS,   /* preceded by && */
    SHELL_CHAIN_ON_FAILURE,   /* preceded by || */
} shell_chain_op_t;

typedef struct {
    char            *command;
    shell_chain_op_t op;
} shell_chain_segment_t;

int shell_split_chain(char *text, shell_chain_segment_t *segments,
                      int max_segments, bool *truncated_out);
```
- Splits on unquoted `&`, `&&`, and `||`. A line with no separator yields one
  `SHELL_CHAIN_FIRST` segment, so callers need no special case.
- A single `|` is deliberately **not** a separator; it is left in place for the pipeline
  splitter, which is what allows a pipeline to be one link in a chain.
- `truncated_out` reports that the line had more separators than `max_segments` allows.
- The command module owns the execution loop and the success test; this function only splits.

### Lifecycle and utilities
```c
void        shell_init(void);
bool        shell_is_initialized(void);
void        shell_uart_console_start(void);
void        shell_header_status_refresh(void);
uint32_t    shell_header_refresh_interval_ms(void);
bool        shell_text_equals_ignore_case(const char *left, const char *right);
char       *shell_trim(char *text);
int         shell_split_args(char *text, char **argv, int max_args);  /* quote/escape aware */
bool        shell_parse_percentage_arg(const char *text, int *percentage_out);
bool        shell_parse_size_arg(const char *text, size_t min, size_t max, size_t *out);
void        shell_join_args(char **argv, int start, int argc, char *out, size_t out_size);
void        shell_header_notify(const char *text, uint32_t timeout_ms);
void        shell_header_notify_level(const char *text, uint32_t timeout_ms,
                                      header_notify_level_t level);
void shell_get_cwd_for_prompt(char *buf, size_t buf_size);
```

`shell_header_status_refresh()` samples cheap status every call but throttles the
expensive telemetry (heap/CPU/battery) to `P4_CONFIG_HEADER_TELEMETRY_PERIOD_MS`,
and does nothing while the display is off by idle. `shell_header_refresh_interval_ms()`
returns the next adaptive poll interval (idle-off wake, busy OTA/bg job, Wi-Fi
bring-up, startup, clock minute boundary, idle-off deadline) for main to apply
with `lv_timer_set_period()`. The policy is the pure, unit-tested `header_refresh.c`.

## Command Module API

Declared in `components/command/command.h`.

### Execution
```c
void shell_execute_command(char *command);        /* expand + redirect + dispatch */
bool shell_execute_command_core(char *command);   /* dispatch only */
void shell_execute_command_async(char *command);  /* queue on the worker task */
bool shell_command_ota_is_pending(void);
```
- `shell_execute_command()` is the full pipeline and the correct entry point for nested
  contexts (`if`, `for`, pipes, batch lines) so they inherit expansion and redirection. The
  batch engine reaches it through `batch_command_ops_t` rather than including `command.h`.
- `shell_execute_command_core()` skips expansion and redirection; use it only when the caller
  has already performed both.
- `shell_execute_command_async()` is what the LVGL input path uses, so heavy commands never
  run on the event-callback stack.

### State accessors
```c
int         command_get_volume_percent(void);
esp_err_t   command_battery_read(int *battery_mv, int *percent, int *raw, int *gpio_mv);

/* Power / idle display-off (components/command) */
void        shell_power_set_idle_timeout(int seconds);
int         shell_power_get_idle_timeout(void);
void        shell_power_notify_activity(void);
void        shell_power_idle_tick(void);
bool        shell_power_deep_wake_gpio_eligible(int gpio);  /* RTC IO check (GPIO0..15 on P4) */
```
- These are the concrete implementations behind two of the `shell_command_ops_t` hooks. The
  `get_cwd` and `sd_is_mounted` hooks are satisfied by `shell_get_cwd()` and
  `storage_sd_is_mounted()` from `components/storage/`. Any output pointer passed to
  `command_battery_read()` may be `NULL`.
- `shell_power_notify_activity()` is also the implementation of the
  `shell_command_ops_t.pm_notify_activity` hook (used by the UART console submit path);
  `shell_power_idle_tick()` runs on the LVGL task from the header-refresh timer.

#### TUI / GFX / asset verbs (split command files)
```c
/* components/command/tui_commands.c */
bool shell_command_draw(int argc, char **argv);   /* box|line|fill|text|bar|table|list|clear|
                                                     window|cursor|hold|alt-screen|save|restore|
                                                     close|refresh|fullscreen */
void shell_command_tui(int argc, char **argv);
void shell_command_color(int argc, char **argv);
void shell_command_locate(int argc, char **argv);
bool shell_command_anchor(int argc, char **argv);
bool shell_command_link(int argc, char **argv);  /* link <label> <cmd...> | list | open <n> */
bool draw_hold_active(void);                      /* `draw hold` state (unit-test hook) */

/* components/command/gfx_commands.c  (raster core: components/gfx/) */
bool shell_command_gfx(int argc, char **argv);    /* init|close|status|clear|pixel|line|rect|circle|
                                                      hline|vline|triangle|ellipse|polygon|fill|text|
                                                      show|load|blit|blitmany|free|slots|save */

/* components/command/screen_commands.c (declarative .FRM screens) */
void shell_command_screen(int argc, char **argv); /* screen run|info <file.frm> | flow <file.flow>;
                                                     run synthesizes argv into the existing dialog/list/ask/form/
                                                     menu/browse/view/hexview/image-show verbs (no second surface) */
int  screen_split_list(const char *text, char delim, char *store, size_t store_size,
                       const char **out, int max);  /* pure `|`-split, unit-tested */

/* storage wildcard family (components/storage/storage.c) */
esp_err_t storage_expand_dirs(const char *pattern, char ***tokens_out,
                              int *count_out);     /* dirs-only (`for /D`) */
esp_err_t storage_expand_recursive(const char *root, const char *name_pattern,
                                   char ***tokens_out,
                                   int *count_out); /* tree walk (`for /R`) */

/* components/command/asset_commands.c */
void shell_command_crc32(int argc, char **argv);
void shell_command_asset(int argc, char **argv);  /* check|list <app> */
uint32_t shell_crc32_update(uint32_t crc, const uint8_t *data, size_t len);  /* one CRC-32 */
uint32_t asset_crc32_data(const uint8_t *data, size_t len);
bool     asset_parse_line(const char *line, char *path_out, size_t path_size, uint32_t *crc_out);
bool     asset_app_ok(const char *app);            /* [A-Za-z0-9_-]+ name rule (shared) */
bool     asset_crc_file(const char *resolved, uint32_t *crc_out);
int      asset_verify_app(const char *tag, const char *app, bool list_only);  /* 0 ok, 1 fail */

/* components/command/pkg_commands.c  (packaged SD apps: PKGS/<APP>/ or
 * PKGS/<APP>.PKG -> APPS/) */
void shell_command_pkg(int argc, char **argv);     /* list|info|verify|check|install [/signed] [/force]|unpack|scan|remove|purge|outdated|key ... */
void pkg_install_app(const char *app, bool require_sign, bool force);  /* store's install entry */
bool pkg_app_name_from_appinfo(const char *filename, char *out, size_t size);  /* pure, unit-tested */
int  pkg_version_compare(const char *a, const char *b);  /* pure, unit-tested: <0/0/>0 */
bool pkg_requires_parse(const char *text, char *app_out, size_t app_size,  /* pure, unit-tested */
                        char *op_out, char *ver_out, size_t ver_size);
int  pkg_services_parse(char *text,                              /* pure, unit-tested */
                        char app_out[][COMMAND_APP_NAME_BYTES],
                        char op_out[][3], char ver_out[][32], int max);

/* components/command/store_commands.c  (remote app store over networking) */
void shell_command_store(int argc, char **argv);   /* url|list|install <id> */

/* Manifest trust (ECDSA P-256 + SHA-256; contract in ABI.md). The pure
 * helpers are unit-tested; the key store uses the `p4sign` NVS namespace. */
typedef enum { PKG_SIGN_NONE = 0, PKG_SIGN_OK, PKG_SIGN_BAD,
               PKG_SIGN_NOKEY, PKG_SIGN_ERROR } pkg_sign_status_t;
#define PKG_SIGN_PUB_BYTES 64   /* raw P-256 X||Y */
#define PKG_SIGN_SIG_BYTES 64   /* raw r||s */
#define PKG_SIGN_HASH_BYTES 32  /* SHA-256 */
bool pkg_is_sign_line(const char *line);
bool pkg_sign_parse(const char *line, uint8_t *sig_out);
int  pkg_sign_canonical(const char *text, char *out, size_t out_size, size_t *len_out);
int  pkg_sign_hash(const uint8_t *msg, size_t msg_len, uint8_t *hash_out);
int  pkg_sign_verify(const uint8_t *msg, size_t msg_len,
                     const uint8_t *sig, const uint8_t *pub);   /* 0 valid */
void pkg_sign_fingerprint(const uint8_t *pub, char *hex_out);
int  pkg_sign_pubkey_load(uint8_t *pub_out);   /* 0 ok, 1 none, 2 NVS/corrupt */
int  pkg_sign_pubkey_save(const uint8_t *pub);
int  pkg_sign_pubkey_clear(void);
pkg_sign_status_t pkg_sign_check_with_key(const char *text, const uint8_t *pub,
                                          char *fingerprint_out);
pkg_sign_status_t pkg_sign_check_manifest(const char *text, char *fingerprint_out);

/* components/command/plot_commands.c  (coordinate layer over gfx canvas / TUI) */
bool shell_command_plot(int argc, char **argv);    /* tui|window|auto|axes|func|polar|para|
                                                      data|bar|table|line|point|clear|status */
```
- `gfx`, `plot`, and the mutating `draw`/`tui`/`color`/`locate`/`anchor` verbs REFUSE inside a `start`
  background job (shared display) with ERRORLEVEL `1` — except read-only
  `plot status` and text-only `plot table`, which are background-safe.
- `strutil_crc32_update()` (components/strutil, pure, unit-tested) is the firmware's single
  CRC-32 (shared by `receive` framing, the `crc32`/`asset` verbs, and `himem crc`);
  `shell_crc32_update()` is its thin command-layer wrapper. Start the accumulator at
  `0xFFFFFFFF` and invert at the end (zlib parity).
- `draw table`/`draw list` use `tui_draw_table_ex()` and `tui_table_parse_cursor()` /
  `tui_table_parse_sel()` (see the TUI Module API).

### Gfx raster core (`components/gfx/`)
Pure, LVGL-free RGB565 buffer math (`gfx.c`, unit-tested headless) plus a committed
8x8 ASCII font (`gfx_font.c`, generated by `tools/gen_gfx_font.py` from the
public-domain unscii-8 TTF):
```c
uint16_t gfx_rgb_to_565(uint32_t rgb);
bool gfx_surface_alloc(gfx_surface_t *s, int w, int h);
void gfx_surface_free(gfx_surface_t *s);
void gfx_surface_clear(gfx_surface_t *s, uint16_t color);
void gfx_surface_pixel(gfx_surface_t *s, int x, int y, uint16_t color);
uint16_t gfx_surface_get(const gfx_surface_t *s, int x, int y);
void gfx_surface_line(gfx_surface_t *s, int x1, int y1, int x2, int y2, uint16_t color);
void gfx_surface_rect(gfx_surface_t *s, int x, int y, int w, int h, uint16_t color, bool fill);
void gfx_surface_circle(gfx_surface_t *s, int cx, int cy, int r, uint16_t color, bool fill);
void gfx_surface_hline(gfx_surface_t *s, int x, int y, int w, uint16_t color);
void gfx_surface_vline(gfx_surface_t *s, int x, int y, int h, uint16_t color);
void gfx_surface_triangle(gfx_surface_t *s, int x1, int y1, int x2, int y2,
                          int x3, int y3, uint16_t color, bool fill);
void gfx_surface_polygon(gfx_surface_t *s, const int *xy, int n, uint16_t color, bool fill);
void gfx_surface_ellipse(gfx_surface_t *s, int cx, int cy, int rx, int ry, uint16_t color, bool fill);
int  gfx_surface_flood_fill(gfx_surface_t *s, int x, int y, uint16_t color);   /* pixels filled */
int  gfx_surface_text(gfx_surface_t *s, int x, int y, const char *text,
                      uint16_t color, uint16_t bg, bool use_bg, int scale);     /* advance width */
int  gfx_text_width(const char *text, int scale);
void gfx_surface_blit(gfx_surface_t *dst, const gfx_surface_t *src, int x, int y,
                      bool use_transparent, uint16_t transparent);
void gfx_565_to_888_row(uint8_t *dst, const uint16_t *src, int w);
bool gfx_bmp_parse_header_ex(const uint8_t *buf, size_t len, gfx_bmp_info_t *out,
                             int max_w, int max_h);   /* 24/32-bit, either orientation */
bool gfx_bmp_parse_header(const uint8_t *buf, size_t len, gfx_bmp_info_t *out); /* strict 24-bit bottom-up */
bool gfx_image_surface_alloc(gfx_surface_t *s, int w, int h);  /* up to GFX_IMAGE_MAX */
bool gfx_bmp_decode_scaled_565(const uint8_t *buf, size_t len, const gfx_bmp_info_t *info,
                               int dst_w, int dst_h, gfx_surface_t *out);
bool gfx_bmp_decode_565(const uint8_t *buf, size_t len, const gfx_bmp_info_t *info, gfx_surface_t *out);
void gfx_surface_blit_scaled(gfx_surface_t *dst, const gfx_surface_t *src, int x, int y,
                             int dw, int dh, bool use_transparent, uint16_t transparent);
void gfx_bmp_fit(int src_w, int src_h, int max_w, int max_h, int *out_w, int *out_h);
extern const uint8_t gfx_font8x8[GFX_FONT_GLYPHS][GFX_FONT_H];  /* index = ch - 0x20 */
```
- All raster ops clip (out-of-bounds writes are ignored, never an error); `gfx_surface_get`
  returns 0 outside. `gfx_surface_flood_fill` grows a PSRAM seed stack and returns the pixel
  count; `gfx_text_width` is `strlen(text) * GFX_FONT_W * scale`.
- `gfx_bmp_parse_header_ex` accepts 24/32-bit BI_RGB with positive (bottom-up) or negative
  (top-down) height within `max_w`x`max_h`; the strict `gfx_bmp_parse_header` is the sprite
  wrapper (24-bit bottom-up, `GFX_SPR_MAX`). `gfx_bmp_decode_scaled_565` decodes straight to a
  target size (the source is never materialized), and `gfx_bmp_fit` is the single
  never-upscaling aspect-fit used by the viewer/TUI/canvas. All pure and unit-tested.

### Indexed Mode 13h canvas (`gfx_vga_*`, v1.7)

One 320x200 8bpp VRAM plane and one 256-entry palette live inside the same
`gfx_surface_t`; the palette expands indices into the ONE `px` raster the
existing presenter displays. There is no second surface struct, no second
quantiser and no second raster path.

```c
bool     gfx_vga_init(gfx_surface_t *s);                 /* 320x200 RGB565 + 64 KB VRAM + palette */
void     gfx_vga_close(gfx_surface_t *s);                /* NULL-safe; releases VRAM exactly once */
uint32_t gfx_vga_default_palette(unsigned idx);          /* CGA 0-15, then the cube/gray ramp */
void     gfx_vga_palette_set(gfx_surface_t *s, unsigned idx, uint32_t rgb888);
void     gfx_vga_refresh(gfx_surface_t *s);              /* expand VRAM through the palette */
void     gfx_vga_pixel(gfx_surface_t *s, int x, int y, uint8_t idx);
void     gfx_vga_fill(gfx_surface_t *s, int x, int y, int w, int h, uint8_t idx);
void     gfx_vga_blit_rgb565(gfx_surface_t *s, const gfx_surface_t *src, int x, int y);
int      gfx_vga_scale_for_board(int panel_w, int panel_h, int max_scale);
uint8_t *gfx_vga_vram(gfx_surface_t *s);                 /* read-only views for host gates */
uint8_t *gfx_vga_vram_mut(gfx_surface_t *s);
const uint32_t *gfx_vga_palette(const gfx_surface_t *s);
void     gfx_vga_dirty(gfx_surface_t *s, int x, int y, int w, int h);
bool     gfx_vga_dirty_rect(const gfx_surface_t *s, int *x, int *y, int *w, int *h, bool *full);
void     gfx_vga_dirty_clear(gfx_surface_t *s);
void     gfx_vga_column(gfx_surface_t *s, int x, int y, int h, uint8_t idx);
```

- `gfx_vga_init` seeds palette 0-15 from the one CGA table (`ansi_cga_color`)
  and 16-255 from the existing xterm-256 cube/gray ramp, then marks one full
  dirty frame. A palette write forces a whole-canvas invalidation on the next
  present (a pixel shadow diff cannot detect a palette-only edit).
- `gfx_vga_blit_rgb565` is the ONE quantiser shared by `gfx vga image`,
  `image /vga`, `draw vga`, `video /vga`, `gfx3d vga` and the browser; it maps
  an RGB565 sprite through the same nearest-colour/Bayer dither core as
  `gfx dither`, generalised to 256 entries.
- `gfx_vga_scale_for_board` computes the largest integer scale (1..3) at which
  320x200 fits the active panel; the present path keeps the existing shadow
  diff and vsync-staged present. The host proof is
  `tools/indexed_proof_gate.py --check` (raw index digest + 256 palette slots).

### Image decode (`components/imgdec/imgdec.c`)
PNG (LodePNG) + JPEG (TJpgDec) — the two decoders LVGL already compiles — to a
scaled RGB565 buffer, the same contract as `gfx_bmp_decode_scaled_565`. There is
one PNG decoder and one JPEG decoder in the firmware:
```c
typedef enum { IMGDEC_FMT_UNKNOWN = 0, IMGDEC_FMT_BMP, IMGDEC_FMT_PNG, IMGDEC_FMT_JPEG } imgdec_format_t;
typedef struct { uint16_t *pixels; int width; int height; } imgdec_image_t;
imgdec_format_t imgdec_probe(const uint8_t *data, size_t len, int *native_w, int *native_h);
bool imgdec_decode_scaled(const uint8_t *data, size_t len, int dst_w, int dst_h, imgdec_image_t *out);
void imgdec_free(imgdec_image_t *img);
```
- `imgdec_probe` sniffs the format and reads the native PNG/JPEG dimensions
  without decoding; `imgdec_decode_scaled` composites PNG alpha onto white and
  scales to RGB565 (nearest neighbour). The native decode is capped by
  `P4_CONFIG_IMGDEC_MAX_W/H`; the scaled output is PSRAM.

### Plot viewport (`components/gfx/gfx_view.c`)
World-coordinate mapping shared by the canvas and TUI plot targets (pure,
headless-safe, unit-tested). The integer rect is origin-agnostic, so the same
code drives 0-based canvas pixels and 1-based TUI cells:
```c
void gfx_view_set(gfx_view_t *v, double xmin, double xmax, double ymin,
                  double ymax, int px, int py, int pw, int ph);
bool gfx_view_map(const gfx_view_t *v, double x, double y, int *sx, int *sy);
void gfx_view_point(const gfx_view_t *v, gfx_surface_t *s, double x, double y,
                    uint16_t color);
bool gfx_view_clip_line(const gfx_view_t *v, double x1, double y1, double x2,
                        double y2, int *ax, int *ay, int *bx, int *by);
bool gfx_view_line(const gfx_view_t *v, gfx_surface_t *s, double x1, double y1,
                   double x2, double y2, uint16_t color);
double gfx_view_nice_step(double range, int ticks);  /* 1/2/5x10^n */
```
- Window edges land exactly on the border indices (`(pw-1)`/`(ph-1)` scaling);
  rasters narrower than 2 wide/tall are degenerate (map/clip return false).
- Clipping is Cohen–Sutherland with trivial-reject first, so fully-outside
  segments return false and no giant coordinates reach the rasterizer.

### Shared canvas/draw accessors (`command.h`, for `plot`)
```c
uint16_t gfx_canvas_parse_color(const char *s, uint16_t fallback);  /* gfx_commands.c */
bool     gfx_canvas_is_open(void);
gfx_surface_t *gfx_canvas_surface(void);  /* NULL when closed */
bool     draw_require_foreground(const char *verb);  /* tui_commands.c */
uint8_t  draw_color_arg(const char *s, uint8_t fallback);
void     draw_maybe_flush(void);  /* hold-aware TUI flush */
```

### Theme registry (`components/font/theme.c`)
Pure data + selection (no LVGL/IO), unit-tested:
```c
const theme_t *theme_current(void);          /* active; never NULL */
const theme_t *theme_get(const char *name);  /* case-insensitive; NULL if unknown */
int  theme_builtin_count(void);
const theme_t *theme_builtin_at(int index);  /* NULL out of range */
bool theme_set(const char *name);            /* false leaves the active theme unchanged */
int  theme_active_index(void);
```
- `theme_t` holds the chrome colors (screen/transcript/input-row/keyboard bg, accent/body/
  muted/warn text, header panel tints, modal border/title/message) and the font roles.
- The command layer (`shell_command_theme`) drives `theme list|show|set [/save]`; applying a
  theme calls `windows_refresh_theme()`, `keyboard_refresh_theme()`, and
  `header_refresh_theme()`. Modal surfaces read `theme_current()` when they open. Persistence
  is the `theme` key in `sd:/APPS/SHELL.INI` (restored by `font_restore_saved()`).

### Responsive header (`components/header/`)
Measurement-driven layout with no overlap on any resolution or rotation:
```c
/* Pure policy, no LVGL/IO (header_layout.c), unit-tested: */
void header_layout_compute(header_layout_t *out, int avail_w, int gap,
                           const int status_w[HEADER_LEVEL_COUNT],
                           const int sys_w[HEADER_LEVEL_COUNT],
                           int center_min);
/* Widgets + live policy (header.c): */
int  header_get_height(void);            /* single height authority */
void header_set_mode(header_mode_t mode);
header_mode_t header_get_mode(void);
const char *header_mode_name(header_mode_t mode);
bool header_mode_parse(const char *text, header_mode_t *out);
void header_relayout(void);              /* safe from any task */
void header_get_metrics(header_metrics_t *out);  /* wanted vs actual widths */
/* Shell surface (header_commands.c): */
void shell_command_header(int argc, char **argv);  /* [status]|mode|show|hide */
void header_restore_saved(void);                   /* SHELL.INI header_mode */
```
- Every render measures the live labels and fits the three panels into the
  real content width (full → abbreviations → dynamic font step → notification
  yields → panel dropped, in that order); panels get explicit absolute
  geometry and the notification label is pinned to its container width.
- `font_restore_saved()` reports success; a failed first-mount restore re-arms
  via `storage_sd_first_mount_reset()` so the next mount retries instead of
  skipping the boot restore.

### Background jobs (`start` / `taskkill`)
```c
void shell_command_start(int argc, char **argv);      /* pooled worker, PSRAM stack */
void shell_command_taskkill(int argc, char **argv);   /* wakes suspended jobs to stop */
```
- Lives in `components/command/command.c`. Pool size `P4_CONFIG_BG_TASKS`; workers are created
  suspended at init with PSRAM stacks via `xTaskCreateStatic` and resumed per `start`.
- Cooperative kill: `batch_bg_request_kill()` sets a flag polled per batch line and every 100 ms of
  `delay`. `start` is refused while a C6 OTA is pending; `c6ota` is refused while a job runs.

### Task manager (`suspend` / `resume` / `nice` / `taskmgr`, pool slots only)
```c
int  command_tmgr_clamp_priority(int prio);   /* into [TMGR_PRIO_MIN, TMGR_PRIO_MAX], pure */
bool command_tmgr_parse_priority(const char *text, int current, int *out);  /* 1..3|+n|-n, pure */
bool shell_task_runtime_for_handle(void *task, uint32_t *runtime_out, uint32_t *total_out);
size_t batch_bg_overlay_bytes(int slot);      /* env overlay footprint */
uint32_t batch_bg_deadline_ms(int slot);      /* auto-kill deadline or 0 */
bool batch_bg_slot_in_use(int slot);
```
- Verbs are `static` in `components/command/command.c` next to `taskkill`
  (SDK kind table: other → command.c static); only the pure priority helpers
  are public (declared in `command.h`, unit-tested). Freeze/thaw/priority apply
  to pool slots only — validated per call, system tasks untouchable, so
  `ps`/`tasks`/`top` stay read-only. `suspend` refuses its own slot;
  `taskkill` resumes a suspended job so the stop applies at once.
- Per-slot CPU% is anchored at spawn (`tmgr_acct_*` in command.c) and diffed
  against `shell_task_runtime_for_handle()` (one shared snapshot walk with
  `ps` — never two implementations). Stack high-water reads
  `uxTaskGetStackHighWaterMark()` per handle; overlay/himem/pending bytes
  come from the owning components. Well-known events
  (`P4_CONFIG_TMGR_EVENT_EXIT/_SVC_RESTART/_POOL_FULL`) reuse `sync.c`.
- `launch` path buffers (`batch_path`, APPS candidates) are heap-allocated:
  they persist for the whole app run and the worker stack is already near
  the edge under deep batch nesting (bugs.md F41).

### App registration (`assoc` / `ftype` / `startup`, `launch /setup`)
```c
bool shell_launch_app(const char *name);
bool shell_launch_app_with_args(const char *name, const char *args);  /* launch <app> <args> */
bool shell_app_known(const char *name);  /* launch-discovery hit, shared by assoc/startup/boot */
bool command_assoc_normalize_ext(const char *text, char *out, size_t out_size);  /* pure */
assoc_arg_form_t command_assoc_split_arg(const char *text, char *ext_out, size_t ext_size,
                                         char *app_out, size_t app_size);        /* pure */
bool assoc_lookup_app(const char *path, char *app_out, size_t app_size);
```
- Verbs are `static` in `components/command/command.c` (`assoc`/`ftype` beside
  `apps`, `startup` beside `launch`); only the pure assoc parsers plus the
  shared queries are public (declared in `command.h`, unit-tested).
  Extension→app pairs live in `sd:/ASSOC.INI` and startup entries in
  `sd:/STARTUP.INI`, both through the shared `storage_ini` core (same shape
  as SERVICES.INI — no new parser, no new store). `open` consults
  `assoc_lookup_app()` (never executable types) before its viewer fallback;
  `launch <app> /setup` passes `/setup` as `%1` (apps branch to `:setup`).
  `boot_run_startup_apps()` (`components/boot/boot.c`) runs STARTUP.INI in
  file order after AUTOEXEC.BAT + the LAUNCH_APP offer, before services.

### Persistent settings (`config` command)
`components/command/config_cmd.c` implements `config` (declared in `config_cmd.h`):
```c
void shell_command_config(int argc, char **argv);
int  config_directive_get(const char *text, const char *key, char *out, size_t out_size);
bool config_directive_upsert(char *text, size_t cap, const char *key, const char *value);
bool config_directive_remove(char *text, size_t cap, const char *key);
```
- The directive helpers are pure text functions (unit-tested, no I/O): they read, upsert
  (replace-all + append), and remove `KEY=value` lines in a CONFIG.SYS text buffer while
  preserving comments, blank lines, and unknown directives.
- `config` is the ONLY runtime writer of CONFIG.SYS. It persists brightness/rotation/volume/
  prompt/wifi-autoconnect/display-timeout plus the `OSK` and `HEADER` boot prefs through the
  owning modules' public APIs, and `config factory` deletes CONFIG.SYS, AUTOEXEC.BAT,
  WIFI.KNOWN, ALIASES.BAT, and HISTORY.TXT after a destructive confirmation.

### Lifecycle
```c
void command_init(void);           /* storage_init() + batch_init(), then registers both ops tables */
bool command_is_initialized(void);
```
- `command_init()` brings up `components/storage/` and `components/batch/` before registering
  `batch_command_ops_t` and `shell_command_ops_t`, so no dispatch can observe uninitialized state.

## Audio Module API

Declared in `components/audio/audio.h`. All audio logic lives in `components/audio/audio.c`
(codec init, speaker volume, and the background playback task); the `beep`/`tone`/`wavplay`/
`audio`/`volume` commands in `components/command/` only parse arguments and call these.
```c
esp_err_t audio_init(void);
bool audio_play_tone(int freq_hz, uint32_t duration_ms);   /* false = audio busy */
bool audio_play_wav(const char *resolved_path);            /* false = audio busy */
void audio_stop(void);
bool audio_busy(void);
bool audio_playback_started(void);                         /* true once streaming */
esp_err_t audio_set_volume(int percent);
int  audio_get_volume(void);
typedef enum { AUDIO_OUTPUT_AUTO, AUDIO_OUTPUT_SPEAKER, AUDIO_OUTPUT_HEADPHONES } audio_output_mode_t;
esp_err_t audio_set_output_mode(audio_output_mode_t mode);
audio_output_mode_t audio_get_output_mode(void);
audio_output_mode_t audio_effective_route(void);
bool audio_amp_should_enable(audio_output_mode_t mode, bool hp_inserted,   /* pure: amp only while playing */
                             bool hp_supported, bool playing);
void audio_headphone_state(bool *inserted_out, bool *supported_out);
bool audio_output_parse(const char *text, audio_output_mode_t *out);
const char *audio_output_name(audio_output_mode_t mode);
bool audio_wav_params_ok(uint16_t audio_format, uint16_t channels,
                         uint32_t sample_rate, uint16_t bits, uint32_t data_size);
esp_err_t audio_mic_level(uint32_t duration_ms, int *rms_out, int *peak_out);
esp_err_t audio_hiss_selftest(uint32_t sample_ms, int *rms_on_out, int *peak_on_out,
                              int *rms_off_out, int *peak_off_out);
esp_err_t audio_mic_hear(uint32_t freq_hz, uint32_t duration_ms,         /* Goertzel tone detect */
                         int *tone_rms_out, int *total_rms_out);
esp_err_t audio_mic_audit(uint32_t freq_hz, uint32_t sample_ms,          /* end-to-end speaker proof */
                          int *tone_rms_out, int *total_rms_out,
                          int *room_rms_out, int *room_tone_out);
esp_err_t audio_speaker_diag(void);                                     /* Tab5 ES8388 reg dump */
void audio_mic_accumulate(const int16_t *samples, size_t count,             /* pure stats */
                          int64_t *sum_sq_out, int *peak_out);
void audio_mic_stats_finish(int64_t sum_sq, uint64_t sample_count, int peak,
                            int *rms_out, int *peak_out);
void audio_mic_goertzel_feed(const int16_t *samples, size_t count,           /* pure detector */
                             uint32_t sample_rate, uint32_t freq_hz, double state[3]);
int audio_mic_goertzel_finish(const double state[3], uint64_t sample_count);
```
- Playback is stereo 16-bit (tones synthesized at `P4_CONFIG_TONE_SAMPLE_RATE_HZ`,
  WAVs at file rate with mono upmixed) in heap chunks with a short fade.
  Playback is background and single-slot; `audio_stop()` is also
  called by `sleep`/`deepsleep`. `command_set_volume()` / `command_get_volume_percent()` in
  command.c are thin wrappers over `audio_set_volume()` / `audio_get_volume()`.
- Output routing: `audio_set_output_mode()` records AUTO (speaker unless headphones are
  detected) / SPEAKER / HEADPHONES; the amp itself is gated to the playback window only
  (mute-at-boot invariant — enabled after open, muted before close, never on while idle —
  so volume/mode changes at rest stay silent). The pure `audio_amp_should_enable()`
  predicate owns that policy. Boards without a jack report unsupported and always resolve
  to the speaker. The pure `audio_output_parse()` / `audio_route_resolve()` /
  `audio_wav_params_ok()` / `audio_mic_*()` helpers are unit-tested in
  `test/main/test_audio.c`.
- Microphone: `audio_mic_level()` records `P4_CONFIG_MIC_*`-bounded audio at
  `P4_CONFIG_MIC_SAMPLE_RATE_HZ` through `bsp_audio_codec_microphone_init()`
  (share-rate, so it may run during a playback; `ESP_ERR_NOT_SUPPORTED` with
  no mic input); `audio_hiss_selftest()` compares amp-on vs amp-off mic
  levels and always leaves the amp off; `audio_mic_hear()` adds the Goertzel
  tone detector and `audio_mic_audit()` the lag-immune end-to-end speaker
  proof (streaming handshake, best-of-3). The vendored
  `audio_codec_data_i2s.c` carries a duplex park/unpark patch (see
  `tools/managed_patches.patch`): a record parks TX for the duplex clocks and stands it down
  on stop, or the next playback open reconfigures a running channel and fails.

## Storage Module API

Declared in `components/storage/storage.h` and `components/storage/storage_commands.h`.

### SD session
```c
typedef struct { bool mounted_here; } shell_sd_session_t;

esp_err_t shell_sd_begin(shell_sd_session_t *session);
void      shell_sd_end(shell_sd_session_t *session, const char *operation);
bool      storage_sd_is_mounted(void);
void      storage_register_sd_first_mount_callback(void (*callback)(void));
void      shell_command_sd_eject(void);
void      shell_command_sd_mount(void);
```
- `shell_sd_begin()` is the only mount path in the firmware. It returns `ESP_OK` when the card is
  usable, `ESP_ERR_INVALID_STATE` when the card was explicitly ejected, or the BSP mount error.
- The mount is persistent: `shell_sd_end()` deliberately does not unmount. It exists so every
  command has a symmetric cleanup point. Only `shell_command_sd_eject()` tears the mount down.
- Every `shell_sd_begin()` must have a matching `shell_sd_end()` on every return path.
- `storage_register_sd_first_mount_callback()` installs a one-shot callback invoked once per boot
  the first time the card mounts (startup, or a freshly-inserted card mounted by the first SD
  command). `main.c` wires it to `boot_on_sd_first_mount()`, which generates default boot files
  and prints the first-run welcome.
- `shell_command_sd_mount()` clears the eject latch and mounts, so a card re-inserted after
  `sdeject` works without rebooting.

### Path resolution and conversion
```c
esp_err_t   shell_sd_resolve_path(const char *input, char *output, size_t output_size);
esp_err_t   shell_fs_resolve_path(const char *input, char *output, size_t output_size);
esp_err_t   shell_resolve_target_from_source(const char *source_path, const char *target_input,
                                             char *target_path, size_t target_path_size);
esp_err_t   shell_sd_stat_path(const char *path, struct stat *st);
esp_err_t   shell_sd_fresult_to_esp_err(FRESULT result);
esp_err_t   shell_sd_vfs_to_fatfs_path(const char *vfs_path, char *fatfs_path, size_t size);
bool        shell_path_has_directory_component(const char *path);
bool        shell_path_has_extension(const char *path, const char *extension);
```
- `shell_sd_resolve_path()` resolves against the SD root; `shell_fs_resolve_path()` resolves
  against the current working directory and collapses `.` and `..`.
- `shell_sd_vfs_to_fatfs_path()` is required for listings because the direct FATFS API exposes
  long file names and the 8.3 alternate name that POSIX `dirent` does not.

### Formatting, matching, and cwd
```c
void        shell_sd_format_size(uint64_t size_bytes, char *output, size_t output_size);
const char *shell_sd_entry_type(const struct stat *st);
bool        shell_wildcard_match(const char *pattern, const char *name);
const char *shell_get_cwd(void);
void        storage_set_cwd(const char *absolute_path);
void        shell_fs_print_cwd(void);
```

### Shared file operations
```c
esp_err_t shell_fs_copy_file(const char *source_path, const char *dest_path);
esp_err_t storage_copy_attributes(const char *source_path, const char *dest_path);
esp_err_t shell_list_directory_path(const char *normalized_path);
esp_err_t shell_print_file_text(const char *normalized_path);
esp_err_t shell_write_redirect_output(const char *path, const char *text, bool append_mode);
```
- Each opens and closes its own guarded SD session.
- `shell_write_redirect_output()` is what the command pipeline calls for `>` and `>>`.
- `storage_copy_attributes()` carries R/H/S/A between two files. `shell_fs_copy_file()` calls
  it automatically after the data is written, so every copy path inherits it; call it directly
  only when copying something the shared helper does not handle, such as a directory.

### Volume capacity and guardrails
```c
typedef struct {
    uint64_t total_bytes;
    uint64_t free_bytes;
    uint64_t used_bytes;
    uint32_t cluster_bytes;
    uint32_t total_clusters;
    uint32_t free_clusters;
} storage_space_info_t;

esp_err_t storage_get_space_info(storage_space_info_t *info_out);
bool      storage_check_free_space(uint64_t needed_bytes, uint64_t reclaim_bytes,
                                   const char *operation);
bool      storage_paths_are_same(const char *left, const char *right);
uint64_t  storage_get_file_size(const char *resolved_path);
```
- `storage_get_space_info()` opens its own guarded session, so the caller does not need one.
  Backed by `f_getfree()`; handles both FATFS sector-size build configurations.
- `storage_check_free_space()` enforces `P4_CONFIG_STORAGE_FREE_MARGIN_BYTES`. Pass the size of
  a destination about to be truncated as `reclaim_bytes` so an in-place overwrite is not
  charged twice. Prints the refusal message itself and returns false. When the capacity query
  fails it returns true rather than blocking a legitimate write on a diagnostic failure.
- `storage_paths_are_same()` compares two already-resolved paths case-insensitively, matching
  FAT. Every copy-like command must call it before opening the destination for truncation.
- Any new command that writes a file must use these; see the rules in `ai-context.md`.

### Input redirection
```c
void        storage_set_input_redirect(const char *resolved_path);
const char *storage_get_input_redirect(void);
void        storage_clear_input_redirect(void);
esp_err_t   storage_resolve_input_source(const char *argument, char *output, size_t output_size);
```
- One slot serves both the `<` operator and each `|` pipe stage, so `sort < f.txt` and
  `type f.txt | sort` reach the same code path in the text-processing commands.
- `storage_resolve_input_source()` prefers an explicit filename argument and falls back to the
  pending redirection, returning `ESP_ERR_NOT_FOUND` when neither exists.
- The slot belongs to exactly one command. `shell_execute_command()` clears it after dispatch,
  including when the dispatch fails.

### DOS file commands
Declared in `storage_commands.h`; all are called directly by the dispatcher.
```c
void shell_command_cd(int argc, char **argv);
void shell_command_dir(int argc, char **argv);
void shell_command_tree(int argc, char **argv);
void shell_command_copy(int argc, char **argv);
void shell_command_move(int argc, char **argv);
int  shell_command_del(int argc, char **argv);   /* 0 ok, 1 fail/cancelled, 2 usage */
void shell_command_rename(int argc, char **argv, const char *verb);
void shell_command_mkdir(int argc, char **argv);
int  shell_command_rmdir(int argc, char **argv); /* 0 ok, 1 fail/cancelled, 2 usage */
void shell_command_type_file(int argc, char **argv);
void shell_command_write_file(int argc, char **argv, bool append_mode);
void shell_command_touch(int argc, char **argv);
void shell_command_attrib(int argc, char **argv);
void shell_command_label(int argc, char **argv);
int  shell_command_xcopy(int argc, char **argv);  /* full DOS 6.x switch set; 0/1/2 */
int  shell_command_find(int argc, char **argv);    /* text search /I /N /C /V + recursive file discovery /NAME: /SIZE: /NEWER: /OLDER: /DIRS /B; 0/1/2 */
int  shell_command_findstr(int argc, char **argv); /* literal + regex-lite, /R /C /I /N /V /X /E /B /L /S /M /F /G; 0 found / 1 none / 2 usage */
int  shell_command_more(int argc, char **argv);    /* keypress paging, Q quits; 0/1/2 */
int  shell_command_fc(int argc, char **argv);      /* 0 identical, 1 differences, 2 usage */
int  shell_command_comp(int argc, char **argv);    /* byte compare /D /A /L /N /C; 0 identical, 1 different, 2 usage */
int  shell_command_sort(int argc, char **argv);    /* /R /I /U; 0/1/2 */
void shell_command_sd(char *command);   /* receives the original unsplit line */

void shell_command_chkdsk(int argc, char **argv);  /* [path] [/F] */
int  shell_command_format(int argc, char **argv);  /* [/FS:FAT|FAT32] [/A:size] [/V:label] [/Q]; 0/1/2 */
int  shell_command_disk(char *command);            /* diskpart-style; 0/1/2 */

/* Recycle bin. `undelete` is aliased to `restore`; `trash` to `recycle`. */
int  shell_command_undelete(int argc, char **argv);   /* restore <name|index> */
int  shell_command_trash(int argc, char **argv);      /* list|info|restore|purge|empty */

/* Pure helpers exposed for the unit tests (findstr regex engine and comp
 * byte comparison). No I/O; declared in storage_commands.h. */
int  shell_fsre_search(const char *pattern, const char *text, bool icase, int *end_out);
bool shell_findstr_match_line(const char *pattern, bool is_regex, const char *line,
                              bool icase, bool beg, bool end, bool whole);
bool shell_comp_first_diff(const uint8_t *a, size_t an, const uint8_t *b, size_t bn,
                           bool icase, size_t *pos, uint8_t *va, uint8_t *vb);
```
- `shell_command_dir()` accepts `/W` `/P` `/S` `/B` `/L` `/A:attrs` `/O:order`, buffers each
  level on the heap for sorting, and closes with per-directory counts, a `/S` grand total, and
  free space.
- `shell_command_chkdsk()` is read-only: it reports capacity and, with `/F`, verifies every
  directory is readable. It never rewrites FAT structures.
- `shell_command_format()` requires the exact `P4_CONFIG_DESTRUCTIVE_CONFIRM_WORD` through the
  shell key queue and refuses when `shell_key_input_available()` is false. `/FS:` accepts
  `FAT`/`FAT32` (size-appropriate auto-selection via `esp_vfs_fat_sdcard_format_cfg`; `EXFAT`
  is not available in this build and warns, falling back to FAT32), `/A:` sets the cluster
  size, `/V:` sets the label, `/Q` is accepted for DOS familiarity.
- `shell_command_disk()` is the diskpart-style family: `list`, `detail`, `clean`,
  `create partition primary [size=N]`, `delete partition N`, `format`. It routes to the
  volume services in `storage.c`, which are parameterized by `storage_volume_t` so a future
  USB OTG MSC volume can be added without changing the command surface.
- `shell_command_xcopy()` implements the full DOS 6.x switch set and walks directory trees
  with one heap block per recursion level (`P4_CONFIG_DIR_RECURSE_DEPTH_MAX` bound), never
  re-entering itself. Overwriting prompts when interactive and falls back to silent `/Y`
  behaviour when headless, so batch files are unaffected.
- `shell_command_findstr()` and `shell_command_comp()` are the classic DOS text tools; their
  pure matcher helpers (`shell_fsre_search`, `shell_findstr_match_line`, `shell_comp_first_diff`)
  are exposed for the unit tests.
- All text tools (`find`, `findstr`, `more`, `fc`, `comp`, `sort`) and `xcopy` return an int
  ERRORLEVEL (0 ok / found / identical, 1 not found / differences, 2 usage) that the batch
  dispatcher records, so `if errorlevel` and `&&` / `||` work uniformly.
- `shell_command_del()` / `shell_command_rmdir()` move entries into the recycle bin by
  default (`/p`/`/f` delete permanently); `/s` recursion is gated by the exact confirmation
  word. `shell_command_undelete()` restores one entry; `shell_command_trash()` runs the
  `list`/`info`/`restore`/`purge`/`empty` subcommands. `del`, `rd`, `format`, `disk`,
  `undelete`, and `trash` return 0/1/2 (success/failure-cancelled/usage) that the batch
  dispatcher records as ERRORLEVEL.
- `shell_command_tree()` accepts `/F` (include files) and `/A` (ASCII connectors), recurses to
  `P4_CONFIG_TREE_DEPTH_MAX`, and buffers each directory level on the heap.
- `find`, `more`, and `sort` read the pending input-redirection source when no filename
  argument is supplied.
- All of them resolve relative paths and run inside a guarded volume session that
  follows the resolved path: SD paths take the SD session, `usb:/`, `usbN:/`,
  and `u:`/`v:`/`w:`/`x:` paths take the USB slot session (which automounts on
  demand). Dual-path verbs (`fc`, `comp`, `move`) follow the non-SD side. The
  trash bin, `label`, `vol`, `xcopy`, `findstr` file operands, and the raw `disk`
  family stay SD-only by design.
- `shell_command_attrib()` is FATFS-based on SD and stat/chmod-based on USB
  (show synthesizes `D`/`R`, only `+R`/`-R` are settable there).
- `shell_command_debug()` is the MS-DOS DEBUG surface (`mem`/`peek`/`poke`/`disk`;
  hex text always, hexview modal when interactive). Its parsers
  (`shell_debug_parse_hex_addr`, `shell_debug_parse_hex_byte`) and guards
  (`shell_debug_addr_readable`, `shell_debug_addr_writable`) are pure and
  unit-tested; the poke guard refuses known code windows (flash IROM, RTC fast
  memory) because on ESP32-P4 the IRAM0/DRAM0 window is unified and
  `esp_ptr_executable()` would refuse all RAM.
- Free space never uses `statvfs` (absent from ESP32 newlib): SD uses
  `storage_get_space_info()`, USB uses `esp_vfs_fat_info()` on the slot base
  via `storage_volume_free_bytes()`; `storage_check_free_space_at()` gates
  writes per destination volume.

### Disk and partition services (storage.c)
```c
typedef enum {
    STORAGE_VOLUME_SD = 0,   /* /sdcard (sd:/) */
    STORAGE_VOLUME_USB0,     /* /usb0, drive u: */
    STORAGE_VOLUME_USB1,     /* /usb1, drive v: */
    STORAGE_VOLUME_USB2,     /* /usb2, drive w: */
    STORAGE_VOLUME_USB3,     /* /usb3, drive x: */
    STORAGE_VOLUME_COUNT
} storage_volume_t;

storage_volume_t storage_volume_of_vfs_path(const char *vfs_path);  /* resolved paths; NULL/SD default */
esp_err_t storage_volume_session_begin(storage_volume_t vol, shell_sd_session_t *session);
void storage_volume_session_end(storage_volume_t vol, shell_sd_session_t *session, const char *operation);
const char *storage_volume_media_name(storage_volume_t vol);
esp_err_t storage_volume_free_bytes(const char *vfs_path, uint64_t *free_out);

esp_err_t storage_disk_get_info(storage_volume_t vol, storage_disk_info_t *out);
esp_err_t storage_disk_read_mbr(storage_volume_t vol, storage_mbr_t *out);
esp_err_t storage_mbr_decode_sector(const uint8_t sector[512], storage_mbr_t *out);  /* pure, unit-tested */
esp_err_t storage_disk_clean(storage_volume_t vol);
esp_err_t storage_disk_create_primary_partition(storage_volume_t vol, uint64_t size_bytes);
esp_err_t storage_disk_delete_partition(storage_volume_t vol, unsigned partition_index);
esp_err_t storage_disk_set_active(storage_volume_t vol, int partition_1based);        /* 1..4, 0 clears */
esp_err_t storage_disk_set_partition_type(storage_volume_t vol, unsigned partition_index, uint8_t type);
esp_err_t storage_disk_read_sectors(storage_volume_t vol, uint32_t start_lba, uint8_t *out, uint32_t count);
esp_err_t storage_disk_write_sectors(storage_volume_t vol, uint32_t start_lba, const uint8_t *data, uint32_t count);
esp_err_t storage_disk_verify(storage_volume_t vol, uint32_t max_sectors,
                          uint32_t *bad_out, uint32_t *done_out,
                          storage_disk_progress_fn_t progress);
esp_err_t storage_disk_image_save(storage_volume_t vol, const char *image_path,
                                  uint32_t max_sectors, uint32_t *sectors_out,
                                  storage_disk_progress_fn_t progress);
esp_err_t storage_disk_image_restore(storage_volume_t vol, const char *image_path,
                                     uint32_t *sectors_out,
                                     storage_disk_progress_fn_t progress);
esp_err_t storage_format_volume(storage_volume_t vol, const storage_format_opts_t *opts);
const char *storage_get_fat_type(void);
```
- `storage_format_volume()` uses `esp_vfs_fat_sdcard_format_cfg()` (unmount, format, remount),
  applies the requested label, and reports FAT type/geometry.
- `storage_disk_*` read and write the MBR partition table through `sdmmc_read_sectors` /
  `sdmmc_write_sectors` on the BSP card handle, unmounting the FATFS volume
  (`f_mount(NULL, "0:", 0)`) first so no stale partition cache survives.
- Every function opens its own guarded SD session; callers do not need one.

### Recycle bin (storage.c + trash.c)
Declared in `storage.h`; the `trash_*` implementations live in `components/storage/trash.c`.
```c
bool storage_trash_enabled(void);
const char *storage_trash_path(void);
esp_err_t storage_trash_delete_file(const char *resolved_path, bool permanent);
esp_err_t storage_trash_delete_pattern(const char *resolved_dir, const char *pattern,
                                       bool recursive, bool permanent, int *deleted_out);
esp_err_t storage_trash_remove_tree(const char *resolved_path, bool permanent);
esp_err_t storage_trash_restore(const char *name_or_index);
esp_err_t storage_trash_purge(const char *name_or_index);
esp_err_t storage_trash_empty(void);
esp_err_t storage_trash_list(void);
esp_err_t storage_trash_info(void);
void storage_trash_enforce_limits(void);
```
- `storage_trash_delete_file()` / `storage_trash_remove_tree()` move a file or whole tree into
  the hidden `.trash` folder (renaming to a unique `<epoch>_<name>` and writing a `.meta`
  side-car first, so a failed rename leaves the original intact). `permanent` unlinks
  instead. `storage_trash_delete_pattern()` matches a DOS wildcard, optionally recursing
  (never into `.trash` itself).
- `storage_trash_restore()` renames an entry back to the original path, recreating missing
  parent directories and returning `ESP_ERR_INVALID_STATE` rather than overwriting an
  occupied destination. Entries resolve by unique name, original path, basename, or 1-based
  index.
- `storage_trash_enforce_limits()` purges the oldest entries first when the byte / age /
  entry-count caps (`P4_CONFIG_TRASH_MAX_*`) are exceeded; every public operation calls it.
- All I/O runs inside guarded SD sessions; `ESP_ERR_NOT_SUPPORTED` is returned when the
  recycle bin is disabled and `ESP_ERR_INVALID_ARG` when a path is inside `.trash`.

### Lifecycle
```c
void storage_init(void);          /* resets cwd to the SD mount point and clears mount tracking */
bool storage_is_initialized(void);
```

### INI-style persistent state + temp files (storage_ini.c)
```c
int  storage_ini_get_value(const char *text, const char *key, char *out, size_t out_size);
bool storage_ini_upsert(char *text, size_t cap, const char *key, const char *value);
bool storage_ini_remove(char *text, size_t cap, const char *key);

esp_err_t storage_ini_file_get(const char *path, const char *key, char *value, size_t value_size);
esp_err_t storage_ini_file_set(const char *path, const char *key, const char *value);
esp_err_t storage_ini_file_delete(const char *path, const char *key);
esp_err_t storage_ini_file_foreach(const char *path,
                                   bool (*cb)(const char *key, const char *value, void *ctx),
                                   void *ctx);
esp_err_t storage_write_text_file(const char *path, const char *text);
esp_err_t storage_temp_path(char *buf, size_t size, const char *ext);
esp_err_t storage_temp_cleanup(void);
```
- Pure `KEY=VALUE` line editors on a text buffer (comment/blank aware) and
  file-level INI operations on the SD card through guarded sessions (atomic
  temp+rename writes, parent-directory creation, free-space guardrail).
- `storage_temp_path` creates a unique temp file under `sd:/tmp`;
  `storage_temp_cleanup` empties the temp directory. All storage lives on the
  SD card. The batch `ini` / `appconfig` / `temp` commands and the applib
  state group share this core; the `config` command's `config_directive_*`
  helpers are thin wrappers over `storage_ini_get_value/upsert/remove`.

## TUI Module API (`components/tui/` + `components/modal/`)

Declared in `components/tui/tui.h` (leaf: `REQUIRES shell, windows, ansi, display`). Logical `P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` `80×25` (`p4minishell_config.h`) heap cell buffer (`utf8[4]` `tui_cell_t`) mapped to the live transcript region `1024x510` via `windows_enter_tui_mode`/`windows_refresh_tui_surface`/`windows_notify_keyboard_visibility` (`components/windows/windows.c`). Font: extended `unscii_16` in-place (`managed_components/lvgl__lvgl/src/font/lv_font_unscii_16.c`, 384 glyphs U+2500-U+257F/U+2600-U+26FF, cmaps 3, `CONFIG_LV_FONT_UNSCII_16=y` `sdkconfig.defaults`).

```c
typedef struct {
    char    utf8[4];   /**< UTF-8 sequence, NUL-terminated (box chars are 3 bytes). */
    uint8_t fg;        /**< DOS 0-15 foreground (16 = default). */
    uint8_t bg;        /**< DOS 0-15 background (16 = default). */
    uint8_t attr;      /**< Bitmask: 1=bold,2=dim,4=italic,8=underline. */
} tui_cell_t;  /* components/tui/tui.h */

bool tui_init(void);                          /* alloc PSRAM cells, enter windows TUI mode, clear+flush */
void tui_deinit(void);                        /* delete label, exit TUI mode, free cells */
bool tui_is_active(void);
void tui_clear(void);                         /* ED 2J with default colors via tui_cell_set */
void tui_clear_line(int mode);                /* EL 2K: 0 from cursor, 1 to cursor, 2 entire */
void tui_set_cursor(int row, int col);        /* 1-based clamped to 80×25 */
void tui_get_cursor(int *row_out, int *col_out);
void tui_save_cursor(void); void tui_restore_cursor(void); /* SCP/RCP */
void tui_set_cursor_visible(bool visible);    /* DECTCEM */
void tui_putc(char ch);                       /* at cursor advancing with wrap, \\n/\\r honored */
void tui_print_at(int col, int row, const char *text, uint8_t fg, uint8_t bg); /* UTF-8 codepoint loop */
void tui_draw_box(int x, int y, int w, int h, const char *style, uint8_t fg, uint8_t bg, const char *title);
                                             /* x,y,w,h 1-based clamped, style single/double/rounded via SH_BOX_* UTF-8 + tui_cell_set, title centered with spaces, interior cleared — window stack via nested boxes */
void tui_draw_line(int x1, int y1, int x2, int y2, const char *style, uint8_t fg, uint8_t bg);
                                             /* H/V only, style single/double/heavy via SH_BOX_H/V/H2/V2/HL/VL */
void tui_fill(int x, int y, int w, int h, char ch, uint8_t fg, uint8_t bg);
void tui_set_default_color(uint8_t fg, uint8_t bg); /* 16 = default, backs color */
void tui_get_default_color(uint8_t *fg_out, uint8_t *bg_out);
void tui_alt_enter(void); void tui_alt_leave(void); /* ESC[?1049h/l save/restore heap copy */
void tui_flush(void);                         /* coalesce per fg run, emit #RRGGBB per run via ansi_get_palette_color (PowerShell palette, no duplicate), lv_label recolor on s_tui_label */
void tui_refresh_surface(void);               /* windows_refresh_tui_surface + flush on rotation/keyboard */
void tui_enter_fullscreen(void); void tui_exit_fullscreen(void); bool tui_is_fullscreen(void);
                                             /* hide/restore header via windows_set_fullscreen/header_set_visible, keep header visible by default, dynamic keyboard scaling via windows_notify_keyboard_visibility */
void tui_bound_cell_info(int *cell_w, int *cell_h, int *index_out); /* bound cell W/H/slot (index = -1 when unbound), NULL-safe */
int tui_selftest_palette(const char **fail_out);  /* palette spec + double-glyph set sanity, headless; returns failures (0 = clean) */
int tui_selftest_coverage(const char **fail_out); /* glyph coverage + advance match across all committed cell fonts, headless */
int tui_selftest_metrics(const char **fail_out);  /* internal metrics sanity (cell count, grid dims), headless */
int tui_selftest_check(const char **fail_out);    /* aggregate: palette + coverage + metrics */
void tui_draw_bar(int x, int y, int w, int pct, char fill_ch, char empty_ch, uint8_t fg, uint8_t bg);
void tui_draw_image(int x, int y, int w, int h, const gfx_surface_t *img);  /* nearest-DOS-colour cells */
void tui_draw_table(int x, int y, int ncols, const int *widths, int nrows,
                    const char *const *cells, bool header, uint8_t fg, uint8_t bg);
void tui_draw_table_ex(int x, int y, int ncols, const int *widths, int nrows,
                       const char *const *cells, bool header, uint8_t fg, uint8_t bg,
                       int cursor_data_row, uint32_t sel_mask);
int  tui_table_total_width(int ncols, const int *widths);
int  tui_table_parse_cursor(const char *s, int n_data_rows);
uint32_t tui_table_parse_sel(const char *s, int n_data_rows);
uint8_t tui_rgb_to_dos(uint32_t rgb); uint32_t tui_dos_color_rgb(uint8_t index);

/* Page snapshots - the browser back/forward cache's storage unit */
void *tui_page_shot_capture(void);                 /* owned PSRAM blob, NULL when no page is up */
bool tui_page_shot_restore(const void *blob);      /* false on NULL, no viewport, or a grid mismatch */
void tui_page_shot_release(void *blob);            /* NULL-safe */

/* Modal surfaces (components/modal/modal_surf.h) - eight on one shared runtime */
int modal_dialog_run(const char *title, const char *message,
                     const char *button1, const char *button2, uint32_t timeout_ms);
int modal_list_run(const char *title, const char **items, int count, uint32_t timeout_ms);
int modal_ask_run(const char *prompt, const char *default_text, bool password,
                  uint32_t timeout_ms, char *result, size_t result_size);
int modal_filebrowser_run(const char *path, uint32_t timeout_ms, char *result, size_t result_size);
int modal_viewer_run(const char *title, const char *path, uint32_t timeout_ms);
int modal_viewer_run_raw(const char *title, const char *path, uint32_t timeout_ms, bool raw);
int modal_image_run(const char *title, const char *path, uint32_t timeout_ms, bool fit);
int modal_image_run_vga(const char *title, const char *path, uint32_t timeout_ms, bool fit, bool vga);
int modal_hexview_run(const char *title, const char *path, uint32_t timeout_ms);
int modal_hexview_run_buf(const char *title, const uint8_t *data, size_t len,
                          uint32_t base_addr, uint32_t timeout_ms);
int modal_form_run(const char *title, modal_form_field_t *fields, int count, uint32_t timeout_ms);
int modal_form_run_ex(const char *title, modal_form_field_t *fields, int count,
                      const char *accept_label, const char *cancel_label,
                      uint32_t timeout_ms, int *out_focus);
int modal_picker_run(const char *title, const char **items, int count, int initial,
                     uint32_t timeout_ms, int *out_selected);
int modal_progress_run(const char *title, const char *label, uint32_t total,
                       uint32_t tick_ms, uint32_t step, uint32_t timeout_ms);
```

- The 12 ready-made modal surfaces are `dialog`, `list`, `ask`, `browse`
  (`modal_filebrowser_run`), `view` (`modal_viewer_run[_raw]`), `hexview`,
  `image` (`modal_image_run[_vga]`), `form` (`modal_form_run[_ex]`),
  `form-ex`, `picker`, `progress` and the browser `html` surface; the
  `mpick`/`mprog`/`mformx`/`mstack` batch verbs add the picker, progress,
  extended-form and session-stack surfaces on the same runtime, and the `edit`
  editor is the 13th surface.
- `tui_draw_bar` and `tui_draw_image` are the cell primitives behind
  `draw bar`/`draw image`; `tui_draw_table_ex` carries the cursor/selection
  state for `draw table`/`draw list`.

- `tui_draw_box`/`tui_draw_line` honor style and title via `tui_cell_set` (`components/tui/tui.c`) with full UTF-8 `SH_BOX_*`; `tui_flush` (`components/tui/tui.c`) renders fg/bg via `lv_label` recolor `#RRGGBB` per fg run using `ansi_get_palette_color`.
- `tui status` (command layer) reports `transcript rect`, the `app viewport` the grid is resolved against, `cols/rows`, `fullscreen`, `grid fit`, and `cell font WxH (slot N of M)` or `(unbound)`, `tui clear`/`tui fullscreen on|off`/`tui refresh`/`tui selftest` dispatch here.
- `draw` batch verb (`components/command/command.c`) auto-enters TUI via `tui_init` when no TUI/modal surface is active, otherwise reuses the active buffer; batch verbs `draw box`/`line`/`fill`/`text`/`clear`/`window`/`fullscreen` map directly to these primitives.
- Prompt fixed: `main/main.c` input line and `components/modal/modal_surf.c` `ask` placeholder use `shell_prompt_render_plain()` (`components/shell/shell.c`); screenshot debug loop `grab_screenshot.py --port COM11 --out out.png --crop-transcript` + `capture_tui.py` crops to transcript rect for pixel-perfect verification.

## Colour, alpha and emoji APIs (v1.4.3)

Three small leaf APIs own the rendered-UI decisions; every surface calls them
instead of keeping its own table.

### `components/markdown/css_color.h`

```c
typedef struct { uint8_t r, g, b, a; } css_rgba_t;   /* a: 0 transparent .. 255 */

bool      css_color_parse(const char *text, css_rgba_t *out);
             /* #rgb #rgba #rrggbb #rrggbbaa, rgb()/rgba() (0-255 or %),
              * `transparent`, basic named colours; false = unsupported */
uint8_t   css_color_to_dos(const css_rgba_t *color); /* nearest CGA index, 16 = none */
css_rgba_t css_color_from_dos(uint8_t dos);
css_rgba_t css_color_blend(css_rgba_t fg, css_rgba_t bg, uint8_t alpha);
```

`js_canvas_rgba_t` is a typedef of `css_rgba_t`; `js_canvas_parse_color()`
delegates here, and `dom_css_color()` is a DOS-index wrapper. The classic
palette itself is `ansi_cga_color(uint8_t)` / `ansi_cga_nearest(uint32_t)`
(`components/ansi/ansi.h`); `tui_dos_color_rgb()` delegates to it.

### `components/font/emoji_core.h`

```c
bool     emoji_is_codepoint(uint32_t cp);    /* emoji-presentation ranges */
bool     emoji_is_modifier(uint32_t cp);     /* ZWJ, VS15/16, keycap, skin tones */
uint32_t emoji_dos_glyph(uint32_t cp);       /* CP437 fallback codepoint, 0 = none */
size_t   emoji_fallback_utf8(uint32_t cp, char out[5]);
size_t   emoji_utf8_encode(uint32_t cp, char out[5]);
size_t   emoji_utf8_decode(const char *text, uint32_t *cp_out);
```

`font_get()` chains a per-role glyph-remapping link built on this core, so
LVGL labels get the fallback automatically. TUI/HTML text calls
`emoji_fallback_utf8()` (`tui_print_at`) or the `dom_render` hooks.

### `components/emoji/emoji.h`

```c
void emoji_pack_init(void);        /* lazy: sd:/EMOJI/EMOJI.INI then usb:/ */
void emoji_pack_reload(void);
void emoji_pack_free(void);
int  emoji_pack_count(void);
const char *emoji_pack_source(void);            /* "sd", "usb", "" */
bool emoji_pack_lookup(uint32_t cp, char *path, size_t path_size, int *cells);
const gfx_surface_t *emoji_pack_image(uint32_t cp, int *cells);
     /* cells*8 x 8 RGB565, owned by a 4-slot PSRAM cache; NULL on miss */
```

### Surface additions

- `dom_render_ops_t`: `fill_bg(ctx,...,bg,alpha)`, `base_bg`,
  `put_emoji(ctx,col,row,seq,len,&cells)` and
  `emoji_fallback(ctx,seq,len,buf)` (all optional; the markdown leaf stays
  dependency-free).
- DOM nodes: `fg_alpha`, `bg_alpha`, `opacity` (255 defaults). `opacity`
  multiplies the subtree; `background-color: transparent` sets `bg_alpha = 0`.
- `tui.h`: `tui_page_bg_rect(col,row,w,h,bg,alpha)`,
  `tui_page_draw_image(col,row,w,h,surf)`,
  `tui_set_background_alpha(uint8_t)` / `tui_get_background_alpha()`,
  `tui_selection_copy()` / `tui_selection_clear()` (the pointer-selection
  clipboard entry points used by the tap and `tui copy`).
- `modal_surf.h`: `modal_surf_set_alpha(panel_alpha, scrim_alpha)` /
  `modal_surf_get_alpha()`.
- `storage_path.h`: `storage_shell_path(path, out, size)` maps a VFS path back
  to `sd:/`/`usb:/` (used to publish `APPROOT`).

### `components/imagefile/imagefile.h`

```c
bool imagefile_decode_mem(const uint8_t *data, size_t len, int w, int h,
                          gfx_surface_t *out);
     /* The one in-memory image decoder: BMP via gfx, PNG/JPEG via imgdec.
      * Lives in its own leaf because gfx must stay LVGL-free for the host
      * lane; consumers own `out` (gfx_surface_free). */
```

### LVGL colour emoji

```c
/* font.h - upward inversion: command_init() registers the pack lookup. */
typedef bool (*font_emoji_image_cb_t)(uint32_t cp, int px,
                                      const lv_image_dsc_t **image);
void font_set_emoji_image_source(font_emoji_image_cb_t cb);

/* emoji.h - the pack side. */
bool emoji_pack_entry_at(int index, uint32_t *cp, char *file, size_t size,
                         int *cells);
const lv_image_dsc_t *emoji_pack_lvgl_image(uint32_t cp, int px);
     /* RGB565 descriptor owned by the 4-slot PSRAM cache; valid for the
      * immediate draw. NULL = not in the pack. */
```

`font_get()`'s emoji link asks the registered callback first and falls back to
the retro CP437 glyph. The image is drawn by LVGL's normal image path from the
descriptor, so there is no filesystem driver and no second decoder.

The retro glyph map belongs to the explicit visual direction: screens are laid
out on an 80x25 CP437 cell grid with box-drawn panels, the DOS/CGA palette, a
chunky bitmap cell font, status bars and keyboard menus. These are presentation
conventions on the existing `tui`/`font`/`ansi` APIs, not new surfaces; the
host proof PNGs are labelled and checked by `tools/visual_proof_gate.py --check`
(a board-free pre-gate, never hardware sign-off).

### Blocking HTML surface and native apps

```c
/* command.h */
int  browser_html_show(const char *target);   /* 0 rendered+closed, 1 error */

/* applib_ui.h - native apps reach it without command/browser headers. */
typedef struct { bool (*open_html)(const char *target); } applib_ui_ops_t;
void applib_register_ui_ops(const applib_ui_ops_t *ops);
bool applib_html_open(const char *target);
```

`html` calls `browser_html_show()`; `/no` calls the non-blocking
`browser_load_url()` path instead. `command_init()` registers the applib hook.

## Batch Module API

Declared in `components/batch/batch.h`.

### Command pipeline hook
```c
typedef struct {
    void (*execute_command)(char *command);
} batch_command_ops_t;

void batch_register_command_ops(const batch_command_ops_t *ops);
```
- Registered once by `command_init()`. Passing `NULL` clears the table.
- Every nested context (`if` bodies, `for` bodies, pipe stages, batch file lines) runs through
  this hook so it inherits variable expansion and output redirection. The hook is NULL-checked;
  if it is unset the batch engine prints an explicit message instead of crashing.

### Environment and expansion
```c
const char *shell_env_get(const char *name);
esp_err_t   shell_env_set(const char *name, const char *value);
void        shell_expand_variables(const char *input, char *output, size_t output_size);
```
```c
void shell_expand_substring(const char *value, int start, bool has_len, int len,
                            char *out, size_t out_size);
void shell_expand_replace(const char *value, const char *old, const char *new_str,
                          char *out, size_t out_size);
```
- Names are normalized to upper case and must be alphanumeric plus underscore
  plus `[`/`]` (indexed `NAME[i]` array slots). Setting an empty
  or `NULL` value clears the slot. `shell_env_set()` returns `ESP_ERR_NO_MEM` when all 64 slots
  (`P4_CONFIG_ENV_VAR_MAX`) are used.
- `shell_expand_variables()` handles `%VAR%`, `%0` (script name), `%1`..`%9` (the caller's
  arguments), `%*` (every argument from `%1` onward), `%%` → `%`, the DOS string
  forms `%VAR:~start[,len]%` / `%VAR:old=new%` (pure helpers above), and the dynamic
  pseudo-variables `%DATE%` (`MM-DD-YYYY`), `%TIME%` (`HH:MM:SS`), `%RANDOM%`
  (`0..32767`), `%CD%` (current directory), and `%ERRORLEVEL%`. An **undefined `%VAR%`
  expands to the empty string** (cmd.exe parity), so `if "%var%"==""` works. Single-quoted
  runs stay literal and `^%` is a literal percent. With no active batch frame
  `%0`/`%1`..`%9`/`%*` expand to empty.

### Arithmetic expressions
```c
bool shell_expr_evaluate(const char *expression, int32_t *result_out, const char **error_out);

/* --- Aliases (DOSKEY-style macros) --- */
const char *shell_alias_get(const char *name);
esp_err_t shell_alias_set(const char *name, const char *value);
int shell_alias_count(void);
bool shell_alias_get_by_index(int index, char *name_out, size_t name_size,
                              char *value_out, size_t value_size);
bool batch_alias_expand_command(const char *command, char *out, size_t out_size);
void shell_command_alias(int argc, char **argv);
void shell_command_unalias(int argc, char **argv);
```
- Recursive-descent evaluator over 32-bit signed integers with cmd.exe precedence:
  `||`, `&&`, comparisons `== != < > <= >=` (each yielding 1/0), then `|`, `^`, `&`,
  `<< >>`, `+ -`, `* / %`, unary `- ~ !`, and parentheses.
- A bare identifier reads an environment variable; an undefined name evaluates to 0, as in
  DOS. Numbers accept decimal, `0x` hex, and leading-zero octal.
- Returns false with a static reason in `error_out` on divide by zero, `INT32_MIN / -1`
  overflow, unbalanced parentheses, a malformed number, or trailing characters.
- Backs `set /a`, including its compound assignment operators. The `&`/`|`/`&&`/`||` levels
  never swallow a shell chain separator; an expression using `&&`/`||`/`&`/`|`/`<`/`>` must be
  quoted at the shell level.

### Calculator (`calc` command, components/batch/calc.c)
```c
typedef struct { bool is_string; double num; char str[P4_CONFIG_CALC_STR_BYTES]; } calc_value_t;
bool calc_evaluate(const char *expression, calc_value_t *result_out, const char **error_out);
bool calc_angle_is_degrees(void);
void calc_set_angle_mode(bool degrees);
void calc_format_number(double value, char *out, size_t size);
int shell_command_calc_line(const char *line);
```
- `calc_evaluate` is a pure recursive-descent evaluator over double/fixed-string values with
  the FX-870P/VX-4 functions (ABS, SIN/COS/TAN, SINH/COSH/TANH, ASINH/ACOSH/ATANH,
  ASN/ACS/ATN, SQR, EXP, LN, LOG, FACT, NCR, NPR, INT, FIX, FRAC, ROUND, MOD, PI,
  RAN#, POL, REC, DMS/DMS$, DEG, CUR, VAL/VALF, STR$, HEX$, ASC, CHR$, LEN,
  LEFT$/MID$/RIGHT$), `&H`/`0x` hex literals, string concatenation with `+`, and
  env-var references (undefined reads as 0). `POL`/`REC` store their two results
  in the X/Y environment variables.
- `shell_command_calc_line` is the batch verb (ERRORLEVEL 0/1/2); the dispatcher feeds it the
  raw unsplit line so quoted string arguments survive the shell tokenizer.

### `for /f` helpers
```c
typedef struct { const char *start; size_t len; } shell_forf_tok_t;
typedef struct {
    char delims[P4_CONFIG_FORF_DELIMS_BYTES];
    int  token_list[P4_CONFIG_FORF_TOKEN_MAX];
    int  token_count;
    int  skip;
    char eol;
    bool star;
    bool usebackq;
} shell_forf_options_t;
void shell_forf_options_default(shell_forf_options_t *opts);
bool shell_forf_parse_options(const char *text, size_t len, shell_forf_options_t *opts);
int  shell_forf_split_line(const char *line, const char *delims,
                           shell_forf_tok_t *tokens, int max_tokens);
```
- Pure option parser / line splitter behind `for /f "eol=c skip=n delims=xyz tokens=a,b,m-n"
  %%v in (file-set) do cmd`; `tokens=` replaces the default token 1, `*` binds the rest of the
  line. Unit-tested in test/main/test_calc.c.

### Errorlevel
```c
int  batch_get_errorlevel(void);
void batch_set_errorlevel(int level);
```
- `choice` sets it to the 1-based index of the chosen key; `if errorlevel N` reads it.
- `set /a` and `set /p` set it to 1 on failure and 0 on success.

### Batch engine
```c
bool      shell_resolve_batch_path(const char *command_name, char *resolved_path, size_t size);
esp_err_t shell_execute_batch_file(const char *path, int argc, char **argv);
void      shell_execute_pipe(char *command);
```
- `shell_resolve_batch_path()` tries the literal name, then `<name>.bat`, then each
  `;`-separated PATH entry with both forms.
- `shell_execute_batch_file()` returns `ESP_ERR_INVALID_STATE` past 4 nesting levels and
  `ESP_ERR_NOT_FOUND` when the file cannot be opened. On return it unwinds any `setlocal`
  scope the file left open and resolves the pending `exit` stop mode. A file at or below
  `P4_CONFIG_BATCH_FILE_MAX_BYTES` (131072) is loaded into a PSRAM RAM image and executed via
  `shell_frame_fgets`/`tell`/`seek` (byte-for-byte `fgets` semantics), keeping `goto` loops off
  the SD card; larger files stream from the SD.
- `shell_execute_pipe()` splits on unquoted `|` into up to `P4_CONFIG_PIPE_STAGE_MAX` stages,
  spools each stage but the last to its own file, hands it to the next stage through the
  storage input-redirection slot, and removes every spool file on every exit path.

### Background task slots (`start` pool)
```c
int  batch_bg_alloc(void);                 /* claim a free slot (>= 1) or -1 */
void batch_bg_bind(int slot);              /* the worker binds itself on entry */
void batch_bg_release(int slot);           /* release when the worker exits */
void batch_bg_request_kill(int slot);      /* cooperative stop request */
bool batch_bg_kill_requested(void);        /* polled per batch line and per 100 ms of delay */
int  batch_bg_current_slot(void);          /* 0 foreground, N bg slot N */
void batch_bg_set_deadline(int slot, uint32_t deadline_ms);  /* start /t:secs */
void batch_bg_poll_timeout(void);          /* enforce deadline at poll points */
bool batch_bg_is_background(void);         /* true on a pooled worker */
```
- The main worker owns slot 0; each `start`ed job owns one of the pool (size
  `P4_CONFIG_BG_TASKS`). Each slot carries its own batch context, errorlevel, goto state,
  `setlocal` depth, and `%*` scratch (`batch_task_ctx_t`), plus a lazily-allocated
  job-private env overlay (`bg_env`, `P4_CONFIG_BG_ENV_SLOTS` slots, freed at release)
  and an auto-kill deadline. Release also frees the slot's `himem` blocks.

### Extended memory (`himem`, components/batch/himem.c)
```c
int   himem_alloc(size_t size, int slot);  /* zeroed PSRAM block, handle or -1 */
esp_err_t himem_free(int h, int slot);     /* owner or foreground; locked refuses */
int   himem_lock(int h, int slot);         /* lock guard count, or -1 */
int   himem_unlock(int h, int slot);       /* remaining count, or -1 */
esp_err_t himem_peek(int h, size_t off, size_t n, const uint8_t **p, size_t *len);
esp_err_t himem_fill(int h, int slot, uint8_t b, size_t off, size_t n);
himem_handle_info_t himem_describe(int h); /* used/size/owner/locked snapshot */
size_t himem_slot_bytes(int slot);         /* quota accounting */
void  himem_free_owned(int slot);          /* job-exit cleanup (locks die too) */
uint64_t himem_parse_size(const char *t);  /* decimal/0x/K|M, 0 = invalid */
int   himem_parse_handle(const char *t);   /* decimal handle, -1 = invalid */
void  shell_command_himem(int argc, char **argv);  /* info|alloc|free|lock|unlock|
                                                      fill|load|save|crc */
```
- `himem crc` folds bytes through the single `strutil_crc32_update()` (moved
  there from `serial_commands.c`; `shell_crc32_update()` is now its thin
  wrapper, so serial framing, `crc32`/`asset`, and `himem` share one CRC).

### Batch synchronization (`lock`/`unlock`/`signal`/`wait`, components/batch/sync.c)
```c
esp_err_t sync_mutex_lock(const char *name, uint32_t timeout_ms, int slot);
esp_err_t sync_mutex_unlock(const char *name, int slot);
void  sync_release_owned(int slot);      /* job-exit cleanup */
esp_err_t sync_event_signal(const char *name);
esp_err_t sync_event_wait(const char *name, uint32_t timeout_ms, int slot);
bool  sync_name_ok(const char *name);    /* charset rule, pure */
void  shell_command_lock/unlock/signal/wait(int argc, char **argv);
```
- One mutex + one event table (PSRAM, lazy), owner-tracked, auto-released at
  job exit. Blocking waits poll in 100 ms chunks (kill/deadline/abort stay
  responsive). `wait` auto-clears on take: one signal wakes exactly one waiter.

### Resident services (components/batch/svc.c)
```c
void  batch_register_bg_ops(const batch_bg_ops_t *ops);  /* command_init once */
int   svc_count(void);
svc_entry_t svc_describe(int index);     /* used/name/line/restart/auto/state */
esp_err_t svc_install(const char *n, const char *line, bool restart, bool auto_start);
esp_err_t svc_remove(const char *name);  /* refused while running */
esp_err_t svc_start(const char *name);   /* marks supervised */
esp_err_t svc_stop(const char *name);    /* admin stop: never restarted */
void  batch_svc_boot(void);              /* autostart after AUTOEXEC.BAT */
void  batch_svc_tick(void);              /* supervisor: reap + restart */
void  batch_svc_init(void);              /* state reset (timer is lazy) */
void  svc_slot_released(int slot);       /* job-exit hook */
void  shell_command_service(int argc, char **argv);
```
- Registry `sd:/SERVICES.INI` via shared `storage_ini` (`file_set/delete/foreach/get`).
  Supervisor is an own FreeRTOS timer created lazily on first supervision (never
  in the boot heap window); service lines live in PSRAM (never BSS — 32 KB of
  `.bss` starved the command worker exactly like bugs.md F34). Every restart
  fires `tmgr_svc_restart` + WARN notify; parking posts ERR.

### Batch language commands
```c
void shell_command_set(int argc, char **argv);   /* also handles /a and /p */
void shell_command_path(int argc, char **argv);
void shell_command_echo(int argc, char **argv);
void shell_command_call(int argc, char **argv);
void shell_command_gosub(int argc, char **argv);   /* BASIC twin of call :label */
void shell_command_return(int argc, char **argv);  /* leave a call/gosub scope */
void shell_command_on(int argc, char **argv);      /* on <expr> goto|gosub <a,b,...> */
void shell_command_if(int argc, char **argv);
void shell_command_for(int argc, char **argv);    /* classic + /f + /L + /A + /D + /R */
bool shell_forl_parse(const char *set, int32_t *start_out, int32_t *step_out,
                      int32_t *end_out);   /* pure (start,step,end) parser */
int  shell_fora_collect(const char *prefix, char names[][P4_CONFIG_ENV_NAME_BYTES],
                        int max);          /* pure PREFIX[...] collector */
const char *shell_switch_select(const char *value, char **cases, int count);  /* pure match:label */
void shell_command_switch(int argc, char **argv);  /* switch string dispatch (goto twin of on) */
void shell_command_while(int argc, char **argv);  /* while <expr> do cmd (0/1/2) */
void shell_while_translate_keywords(const char *cond, char *out, size_t out_size);  /* pure EQU..GEQ map */
bool shell_delayed_expansion_enabled(void);  /* !VAR! flag for the current task */
void shell_set_delayed_expansion(bool enabled);
void shell_command_goto(int argc, char **argv);
void shell_command_shift(int argc, char **argv);
void shell_command_pause(int argc, char **argv);      /* blocks on a real keypress */
void shell_command_choice(int argc, char **argv);     /* /C:list /N /T:c,secs /S */
void shell_command_setlocal(int argc, char **argv);   /* pushes an environment snapshot */
void shell_command_endlocal(int argc, char **argv);   /* pops the snapshot */
void shell_command_exit(int argc, char **argv);       /* exit [/b] [code] */
int  shell_command_calc_line(const char *line);       /* `calc` (see "Calculator" above) */
```
- `pause` and `choice` use the shell core's key queue and fall back to a timed path when
  `shell_key_input_available()` is false.
- `setlocal` / `endlocal` maintain a stack of full environment snapshots up to
  `P4_CONFIG_SETLOCAL_DEPTH_MAX`. Snapshotting the whole table means a restore correctly
  reverts creations, modifications, and deletions in one step.
- `exit /b [code]` leaves one batch file; a bare `exit [code]` unwinds every nested level.
- `if` supports `[not] errorlevel N` (true when errorlevel ≥ N), `[not] exist <path>`
  (files and directories), `[/i] [not] "a"=="b"` (case-insensitive with `/i`), the cmd.exe
  numeric keywords `[not] a EQU|NEQ|LSS|LEQ|GTR|GEQ b` (operands parsed as decimal,
  non-numeric reads as 0), and `not` for each form. `goto :eof` jumps to the end of the
  current batch file, unwinding its open setlocal scopes. `call` propagates the called
  script's final errorlevel to the caller. `call :label`/`gosub :label` enter a local
  `:label` and resume at the next line on `return`/`exit /b`/`goto :eof`; `on <expr>
  goto|gosub|call <label>[,<label>...]` dispatches on the 1-based `set /a` result
  (out of range falls through). A `goto` to a missing label aborts the frame; a missing
  `call`/`gosub`/`on` target sets errorlevel 1 and continues.
- Pure control-flow helpers are exposed for unit tests (used by the executor, not
  duplicated): `batch_label_is_line`, `batch_label_extract`, `batch_on_parse`,
  `batch_on_select`.
- `set /p NAME=< file` (and a pipe stage) reads one line from the active input-redirection
  source instead of the interactive key queue; `for /f` iterates file lines with the
  `eol=`/`skip=`/`delims=`/`tokens=` options (see "`for /f` helpers" above).

### Lifecycle
```c
void batch_init(void);          /* clears the environment, sets PATH=sd:/, resets errorlevel */
bool batch_is_initialized(void);
```

## Applib Module API (components/applib, native-app runtime)

The stable runtime surface native apps link against. Depends only on `shell`,
`clock`, `storage`, `db`, `tui`, and the FreeRTOS/heap/esp_timer IDF components; it never includes
`networking.h` (Wi-Fi state routes through `applib_net_ops_t`). The headers
are lean: each service group declares its functions in its own
`applib_*.h` (`applib_console.h`, `applib_mem.h`, `applib_time.h`, `applib_net.h`,
`applib_input.h`, `applib_state.h`, `applib_ui.h`, `applib_app.h`, `applib_env.h`,
`applib_db.h`, `applib_tui.h`), and the umbrella `applib.h` includes all of them.

### Console output (applib_console.h) (stdout = transcript = the redirection layer)
```c
int  app_printf(const char *format, ...);
int  app_vprintf(const char *format, va_list args);
int  app_printf_ansi(const char *format, ...);
int  app_vprintf_ansi(const char *format, va_list args);
void app_print_heading(const char *format, ...);
void app_print_field(const char *label, const char *format, ...);
void app_print_ok(const char *format, ...);
void app_print_error(const char *format, ...);
void app_print_warning(const char *format, ...);
void app_print_muted(const char *format, ...);
void app_print_usage(const char *format, ...);

/* Menu/form primitive: text wrapped in ANSI SGR codes (reverse, bold, color). */
int  app_print_styled(const char *sgr_codes, const char *format, ...);
```
- Output lands on the transcript, which `>`/`>>` capture around a command
  dispatch, so an app's stdout participates in redirection and pipes.

### Memory allocation policy + error reporting (applib_mem.h)
```c
void  *app_alloc(size_t size);
void  *app_calloc(size_t count, size_t size);
void  *app_realloc(void *ptr, size_t size);
char  *app_strdup(const char *s);
char  *app_strndup(const char *s, size_t n);
void   app_free(void *ptr);
void   app_report_error(const char *tag, int error, const char *format, ...);
void   app_report_warning(const char *tag, const char *format, ...);
void   app_report_info(const char *tag, const char *format, ...);
```
- Blocks of `P4_CONFIG_APPLIB_PSRAM_THRESHOLD_BYTES` or more prefer PSRAM
  (`heap_caps` SPIRAM) with an internal-heap fallback; smaller blocks use the
  internal heap. All calls return NULL on failure; `app_free` matches any
  `app_*` allocation.

### Time / timers / sleep / system information (applib_time.h)
```c
time_t    app_time(void);
struct tm app_time_local(void);
struct tm app_time_utc(void);
uint32_t  app_uptime_sec(void);
int64_t   app_now_ms(void);
void      app_delay_ms(uint32_t ms);
bool      app_time_synced(void);
void      app_uptime_formatted(char *buf, size_t buflen);
void      app_sysinfo(char *buf, size_t buflen);
```

### Networking helpers (applib_net.h) (Wi-Fi state via the registered ops table)
```c
typedef struct {
    bool (*wifi_is_connected)(void);
    bool (*wifi_get_rssi)(int *rssi_out);
    const char *(*wifi_state_string)(void);
} applib_net_ops_t;
void        applib_register_net_ops(const applib_net_ops_t *ops);
bool        app_wifi_is_connected(void);
int         app_wifi_get_rssi(void);
const char *app_wifi_state_string(void);
```
- `command_init()` registers the table with `networking_*` wrappers; every
  hook is NULL-checked, so the helpers degrade gracefully before registration.

### Messaging helpers (applib_msg.h) (event-service pub/sub via the registered ops table)
```c
typedef struct {
    int  (*msg_publish)(const char *topic, const uint8_t *payload, size_t len);
    int  (*msg_subscribe)(const char *filter);
    bool (*msg_connected)(void);
} applib_msg_ops_t;
void applib_register_msg_ops(const applib_msg_ops_t *ops);
bool app_msg_publish(const char *topic, const char *text);
bool app_msg_subscribe(const char *filter);
bool app_msg_connected(void);
```
- `command_init()` registers the table with `netsvc_*` wrappers; every hook is
  NULL-checked, so the helpers return false before registration. Publishing
  journals to the SD outbox when offline (at-least-once); native apps never
  touch sockets or `networking.h`.

### Input with timeout (applib_input.h)
```c
bool app_wait_key(uint32_t timeout_ms, char *key_out);
bool app_read_line(char *buf, size_t size, uint32_t timeout_ms);
bool app_read_password(char *buf, size_t size, uint32_t timeout_ms);
int  app_menu(const char *title, const char **items, int count, uint32_t timeout_ms);
```
- Bounded keypress / line reads for native apps, backed by the shell key
  queue (the primitive behind `pause` / `choice /T` / `set /p /T`). Both
  return false immediately on a headless board (no interactive key source)
  instead of stalling.
- `app_read_password` reads a line without echoing (password mode, the app
  equivalent of `set /p /P`).
- `app_menu` renders a numbered form in the transcript and returns the chosen
  1-based index (0 on cancel / timeout / invalid entry), the app-side
  equivalent of the batch `menu` command.

### Persistent state (applib_state.h)
```c
bool app_ini_get(const char *path, const char *key, char *value, size_t value_size);
bool app_ini_set(const char *path, const char *key, const char *value);
bool app_ini_delete(const char *path, const char *key);
bool app_temp_path(char *buf, size_t size, const char *ext);
bool app_temp_cleanup(void);
```
- INI-style `KEY=VALUE` config files on the SD card (`app_ini_*`) and
  SD-backed temporary files (`app_temp_*`, under `sd:/tmp`), wrapping the
  shared `storage_ini.c` core (the same mechanics the batch `ini` /
  `appconfig` / `temp` commands use). All storage lives on the SD card.

### App mode + notifications (applib_ui.h)
```c
bool app_mode_enter(bool full_screen);
bool app_mode_exit(void);
void app_notify(const char *text);
```
- `app_mode_enter` / `app_mode_exit` save the current screen, optionally hide
  the shell input widgets for a full-screen app surface, and restore the saved
  screen on exit. Wraps the shared shell app-mode primitives (the batch
  `appmode` command is its batch-side equivalent; the batch variant also
  auto-restores on `exit /b`).
- `app_notify(text)` shows `text` in the header notification area for the
  configured notify timeout. Passing `NULL` or an empty string clears the
  current notification.

### Native-app ABI (applib_app.h + applib_env.h)

A native app is a C function with the signature `app_main_t` registered via
`app_register()`. Once registered it becomes a shell command: the dispatcher
invokes it with `argc`/`argv` (`argv[0]` = the app name) after every built-in
and `.bat` lookup fails, and the return value becomes ERRORLEVEL (branchable
with `if errorlevel N` from batch). This is the native equivalent of the batch
contract (`%0..%9`/`%*`, the env table, the storage cwd).

```c
/* applib_app.h — the app entry point + registry */
typedef int (*app_main_t)(int argc, char **argv);
bool app_register(const char *name, const char *description, app_main_t entry);
bool app_find(const char *name);
bool app_dispatch(int argc, char **argv, int *errorlevel_out);
bool app_get(int index, char *name_out, size_t name_size,
             char *desc_out, size_t desc_size);

/* applib_env.h — the process environment (through a registered ops table) */
typedef struct {
    const char *(*get_env)(const char *name);
    esp_err_t   (*set_env)(const char *name, const char *value);
    const char *(*get_cwd)(void);
} applib_env_ops_t;
void applib_register_env_ops(const applib_env_ops_t *ops);

const char *app_env_get(const char *name);
bool        app_env_set(const char *name, const char *value);
const char *app_get_cwd(void);
```

- `app_register()` caps the app name at `P4_CONFIG_APP_NAME_BYTES` and the
  description at `P4_CONFIG_APP_DESC_BYTES`; the table holds up to
  `P4_CONFIG_APP_MAX` apps. Returns `false` when the table is full or the
  arguments are invalid.
- `app_dispatch()` runs the matching app and reports its return value through
  `errorlevel_out`; `command_init()` calls it from the shell dispatcher.
- `app_env_get`/`app_env_set` read and write the shell's shared RAM
  environment table (the same one `set`/`set /p`/`calc` use), and
  `app_get_cwd` returns the storage-owned current directory. They are routed
  through `applib_env_ops_t`, registered by `command_init()` with
  `shell_env_get`/`shell_env_set`/`shell_get_cwd`, so `applib` stays a leaf.
- The `apps` shell command lists the registered apps.
- Sample: `main/native_apps.c` registers `hello`, which echoes its argv and
  reads cwd + PATH.

## ANSI/VT Module API

The ANSI module (`components/ansi/`) provides SGR (Select Graphic Rendition) escape sequence processing for colored terminal output. It owns the 16-color palette, format string builder, and ANSI text processing state machine.

### Lifecycle
- `void ansi_init(void)` — Initialize the color palette from `p4minishell_config.h`. Called once during `shell_init()`.
- `bool ansi_is_initialized(void)` — Check if the ANSI module is initialized.

### Color Palette
- `uint32_t ansi_get_palette_color(ansi_color_index_t index)` — Get a palette color by index.
- `uint32_t ansi_get_default_fg(void)` / `uint32_t ansi_get_default_bg(void)` — Get default foreground/background colors.
- `void ansi_set_palette_color(ansi_color_index_t index, uint32_t color)` — Modify a palette entry at runtime.

### Format String Builder
- `int ansi_format(char *dst, size_t dst_size, const char *format, ...)` — Build an ANSI-formatted string with `@`-prefixed color/attribute specifiers.
- `int ansi_vformat(char *dst, size_t dst_size, const char *format, va_list args)` — Variadic version.

### Text Processing
- `void ansi_process_text(const char *text, ansi_segment_fn_t segment_fn, void *user_data)` — Parse ANSI escape sequences and emit plain-text segments with style state.
- `int ansi_strip_to_plain(char *dst, size_t dst_size, const char *src)` — Strip all ANSI escape sequences, returning plain text only.
- `bool ansi_contains_escapes(const char *text)` — Check if text contains ANSI escape sequences.

### Quick Formatters
- `int ansi_fg_text(char *dst, size_t dst_size, int fg_code, const char *text)` — Wrap text in foreground color SGR codes.
- `int ansi_fg_bg_text(char *dst, size_t dst_size, int fg_code, int bg_code, const char *text)` — Wrap text in foreground + background SGR codes.
- `int ansi_attr_text(char *dst, size_t dst_size, int attr_code, const char *text)` — Wrap text in attribute SGR codes.

### Semantic Palette (`ansi_palette.h`)

The single source of truth for what colour each category of shell output uses. Named
macros expand to the `@`-specifiers below, so no command picks a colour by hand.

| Macro | Category | Macro | Category |
|-------|----------|-------|----------|
| `SH_HEAD` | Section heading | `SH_VAL` | Important value |
| `SH_SUBHEAD` | Sub-heading | `SH_NUM` | Number / size / percent |
| `SH_LBL` | Field label | `SH_PATH` | Path or filename |
| `SH_TEXT` | Body text | `SH_STR` | Quoted string |
| `SH_MUTE` | Muted / timestamp | `SH_PROMPT` | Prompt accent |
| `SH_OK` / `SH_OK_HI` | Success | `SH_CMD` | Command name |
| `SH_ERR` / `SH_ERR_HI` | Error | `SH_USAGE` | Usage syntax |
| `SH_WARN` / `SH_WARN_HI` | Warning | `SH_DESC` | Help description |
| `SH_DIR` | Directory entry | `SH_NET_UP` / `SH_NET_DOWN` | Wi-Fi state |
| `SH_FILE` | File entry | `SH_BT` | Bluetooth |
| `SH_EXE` | Executable entry | `SH_USB_UP` / `SH_USB_DOWN` | USB state |
| `SH_SIZE` / `SH_TIME` | Listing size / time | `SH_OTA` | OTA accent |
| `SH_LINK` | Hyperlink (`@C@U`) | `SH_RST` | Reset |
| `SH_BOLD` | Bold | | |

The macros are plain string literals, so the header adds no dependencies and the ansi
module remains a leaf. Colours are compile-time defaults; there is no runtime theming.

**Specifier traps the palette exists to hide**: `@k` is pure black and nearly invisible
on the default background — muted text must use `@K`. `@B` is bold, not blue. `@E` is
bright red. `@L` is bright blue.

### Shell Integration
- `void shell_transcript_append_ansi(const char *text)` — Append ANSI-formatted text to transcript (strips ANSI for LVGL, passes through to UART).
- `void shell_transcript_appendf_ansi(const char *format, ...)` — Append printf-style ANSI-formatted text to transcript. Honours printf flags, width, precision, and `l`/`ll` modifiers.
- OSC 8 hyperlinks (`ESC ] 8 ;; <target> ST <label> ESC ] 8 ;; ST`, `ANSI_OSC8_OPEN_FMT` /
  `ANSI_OSC8_CLOSE` in `components/ansi/ansi.h`) — dropped by every parser
  (`ansi_process_text`, `ansi_process_text_ex`, `ansi_strip_to_plain`), so the
  label alone reaches LVGL spans, plain buffers, redirect captures, and the
  harness strip; capable serial terminals render a native link from the UART
  mirror. Emit only through the shell link helpers below.

### Hyperlinks (`components/shell/shell.h`, regions shared with `anchor`)
- `void shell_link_register(label, command)` / `void shell_transcript_append_link(label, command)` —
  confirm-gated region + `SH_LINK` styled OSC 8 label (one call prints and registers).
- `int shell_link_count(void)` / `bool shell_link_get(i, &label, &command)` /
  `bool shell_link_gate_get(i, &confirm)` — dense active-region enumeration (`link list`, `ui links`).
- `bool shell_link_hit_test(x, y, &action, &label, &confirm)` — region hit with gate.
- `bool shell_link_tap_command(command, label)` — first tap previews, second tap executes (worker async).
- `bool shell_link_fire(command, label, confirm)` — one fire path for taps and `ui link`.
- `void shell_link_clear_pending(void)` / `bool shell_link_pending_get(...)` — armed preview (`ui state link=`).

### ANSI Format Specifiers
| Specifier | SGR Code | Meaning |
|-----------|----------|---------|
| `@R` | 0 | Reset all attributes |
| `@B` | 1 | Bold on |
| `@D` | 2 | Dim on |
| `@I` | 3 | Italic on |
| `@U` | 4 | Underline on |
| `@k` | 30 | Foreground black |
| `@r` | 31 | Foreground red |
| `@g` | 32 | Foreground green |
| `@y` | 33 | Foreground yellow |
| `@b` | 34 | Foreground blue |
| `@m` | 35 | Foreground magenta |
| `@c` | 36 | Foreground cyan |
| `@w` | 37 | Foreground white |
| `@K` | 90 | Foreground bright black |
| `@Rr` | 91 | Foreground bright red |
| `@G` | 92 | Foreground bright green |
| `@Y` | 93 | Foreground bright yellow |
| `@L` | 94 | Foreground bright blue |
| `@M` | 95 | Foreground bright magenta |
| `@C` | 96 | Foreground bright cyan |
| `@W` | 97 | Foreground bright white |

## Window Manager API

The window manager (`components/windows/`) is the central layout controller for the LVGL shell UI. It owns the screen region partitioning, dynamic scaling, and consistent styling. All LVGL screen-level widgets are created and owned by this module.

### Lifecycle
- `esp_err_t windows_init(void)` — Build all UI windows on the LVGL screen. Must be called after `display_init()`.
- `void windows_deinit(void)` — Tear down all windows. Calls `header_deinit()` internally.
- `bool windows_is_initialized(void)` — Check if the window manager is initialized.

### Window Object Accessors
- `lv_obj_t *windows_get_transcript(void)` — Scrollable command output (LVGL span group)
- `void windows_set_transcript_text(const char *text)` — Set transcript from ANSI text
  (parses it into per-colour spans; the rebuild is deferred to the LVGL task)
- `void windows_set_transcript_text_len(const char *text, size_t len)` — Length-aware variant used
  by the transcript append/trim paths so no `strlen`/`snprintf("%s")` scans the 64 KB buffer
- `void windows_apply_transcript_height(void)` — Rebound the transcript to its computed slot
- `void windows_scroll_transcript_to_end(void)` — Follow to the bottom only when near it
- `void windows_force_scroll_transcript_to_end(void)` — Jump to the bottom unconditionally
  (command submission); the next repaint consumes the one-shot force-follow flag
- `void windows_scroll_transcript_by(int32_t pixels)` — Scroll by a pixel delta (positive =
  toward newer output). Must run on the LVGL task.
- `void windows_scroll_transcript_to_top(void)` — Jump to the oldest retained output
- `lv_obj_t *windows_get_input_line(void)` — Single-line command entry textarea
- `lv_obj_t *windows_get_keyboard(void)` — On-screen LVGL keyboard
- `lv_obj_t *windows_get_prev_button(void)` — Previous history button
- `lv_obj_t *windows_get_next_button(void)` — Next history button
- `lv_obj_t *windows_get_scroll_up_button(void)` — Transcript scroll-up button (input row)
- `lv_obj_t *windows_get_scroll_down_button(void)` — Transcript scroll-down button (input row)
- `lv_obj_t *windows_get_input_row(void)` — Input row container
- `lv_obj_t *windows_get_screen(void)` — Active LVGL screen

### Dimension & Scaling
- `lv_coord_t windows_get_display_width(void)` — Current display width from display.c
- `lv_coord_t windows_get_display_height(void)` — Current display height from display.c
- `lv_coord_t windows_scale_height_percent(int pct, lv_coord_t min, lv_coord_t max)` — Scale height as percentage of display height
- `lv_coord_t windows_scale_width_percent(int pct, lv_coord_t min, lv_coord_t max)` — Scale width as percentage of display width
- `window_rect_t windows_get_rect(window_region_t region)` — Get bounding rectangle for a named region

### Styling
- `lv_color_t windows_get_color(const char *name)` — Get color by semantic name (`bg_screen`, `bg_transcript`, `bg_input_row`, `bg_keyboard`, `text`, `text_muted`)
- `const lv_font_t *windows_get_terminal_font(void)` — Get the terminal font

### Helpers
- `void windows_show_boot_banner(const char *message)` — Show boot message in transcript
- `void windows_reset_input_line(const char *prompt)` — Reset input line to prompt

### Thread Safety
All LVGL object creation/destruction must happen on the LVGL task. Public accessors return raw LVGL object pointers — callers must use from LVGL task context or via `lv_async_call`.

## Display API

The display manager (`components/display/`) is the central controller for all display hardware. It owns rotation, resolution, refresh rate, brightness, power state, and touch handle management. All display-related shell commands route through this module.

### Initialization & Lifecycle

- `esp_err_t display_init(void)`
  - Initialize the display manager and physical display hardware.
  - Wraps `bsp_display_start_with_config()` with `BOARD_CFG_*` values.
  - Turns on backlight by default. Returns `ESP_FAIL` if display init fails.

- `void display_deinit(void)`
  - Deinitialize the display manager (resets internal state tracking).
  - Does NOT power off the display hardware.

- `bool display_is_initialized(void)`
  - Returns true if `display_init()` completed successfully.

- `lv_display_t *display_get_lvgl_handle(void)`
  - Get the LVGL display handle for direct LVGL operations.

- `void *display_get_touch_handle(void)`
  - Get the touch handle for direct touch operations.

- `void display_register_ui_rebuild_callback(void (*rebuild_fn)(void))`
  - Register a callback invoked via `lv_async_call` after rotation changes.
  - The shell registers `shell_build_ui()` here so the display manager can trigger full UI rebuilds.

- `void display_schedule_ui_rebuild(void)`
  - Schedule the registered UI rebuild on the LVGL task via `lv_async_call`. Safe from any task
    context; used when a runtime setting that changes the layout (e.g. `config HEADER=OFF`) takes
    effect.

### Rotation Control

- `display_rotation_t display_get_rotation(void)`
  - Get the current display rotation (0, 90, 180, or 270).

- `esp_err_t display_set_rotation(display_rotation_t rotation)`
  - Apply a new display rotation. Triggers LVGL software rotation, touch controller remapping, and schedules UI rebuild via registered callback.

- `esp_err_t display_rotation_parse(const char *str, display_rotation_t *rotation_out)`
  - Parse a rotation string ("0", "90", "180", "270") into `display_rotation_t`.

- `const char *display_rotation_to_string(display_rotation_t rotation)`
  - Get the rotation as a human-readable string.

- `lv_display_rotation_t display_rotation_to_lvgl(display_rotation_t rotation)`
- `display_rotation_t display_rotation_from_lvgl(lv_display_rotation_t lvgl_rotation)`
  - Convert between display manager and LVGL rotation enums.

### Resolution

- `display_resolution_t display_get_resolution(void)`
  - Get current effective resolution accounting for rotation.

- `display_resolution_t display_get_native_resolution(void)`
  - Get native panel resolution (1024x600).

### Refresh Rate

- `display_refresh_config_t display_get_refresh_config(void)`
  - Get current refresh rate configuration (estimated ~60 Hz from panel timing).
  - Dynamic refresh-rate changes are not supported on the current panels; the
    former `display_set_refresh_rate()` entry point was removed rather than
    left returning `ESP_ERR_NOT_SUPPORTED`.

### Brightness

- `int display_get_brightness(void)`
  - Get current backlight brightness percentage (0-100).

- `esp_err_t display_set_brightness(int percent)`
  - Set backlight brightness via BSP PWM path. Returns `ESP_ERR_INVALID_ARG` if out of range.

### Power Management

- `display_power_state_t display_get_power_state(void)`
  - Get current display power state (on/sleep/off).

- `esp_err_t display_set_power_state(display_power_state_t state)`
  - Set display power state. Controls backlight on/off.

- `esp_err_t display_sleep(void)` / `esp_err_t display_wake(void)`
  - Convenience functions for sleep/wake transitions.

- `int display_get_touch_int_gpio(void)`
  - Get the touch controller interrupt GPIO actually in use, from the live panel
    driver config (`GPIO_NUM_NC` when the interrupt line is not a real IRQ on this
    unit, e.g. the Tab5 BSP straps GPIO23 low on ILI9881C+GT911 revisions). Used by
    the power module so `sleep` arms/reports touch wake per fitted hardware.

### Display Info & Diagnostics

- `display_info_t display_get_info(void)`
  - Get comprehensive display information (resolution, rotation, refresh, brightness, timing, buffer config, panel/touch driver names).

- `void display_print_info(void (*print_fn)(const char *format, ...))`
  - Print formatted display info through a caller-provided print function (e.g., `shell_transcript_appendf`).

### Thread Safety

All display manager state is protected by a `portMUX_TYPE` spinlock. Public API functions use `portENTER_CRITICAL`/`portEXIT_CRITICAL` for atomic access. LVGL operations are dispatched via `lv_async_call` when called from non-LVGL task contexts.

## Clock API

The clock component (`components/clock/`) owns the C-library system clock, the
timezone, the SNTP client, and the `date`/`time`/`timezone`/`sntp` command
bodies. It is a leaf (shell -> clock).

### Clock core (`clock.c`)
```c
void        time_init(void);
void        time_start_sntp(void);
void        time_force_resync(void);
bool        time_is_initialized(void);
bool        time_is_synchronized(void);
struct tm   time_get_local(void);
struct tm   time_get_utc(void);
time_t      time_get_unix(void);
uint32_t    time_get_uptime_sec(void);
void        time_get_uptime_formatted(char *buf, size_t buflen);
const char *time_get_formatted(void);
const char *time_get_formatted_utc(void);
void        time_set_timezone(const char *tz_string);
const char *time_get_timezone(void);
const char *time_get_timezone_label(void);
void        time_set_utc_offset(int offset_seconds, const char *label);
const char *time_get_ntp_server(void);
```
- `time_get_formatted()` / `time_get_formatted_utc()` return `YYYY-MM-DD
  HH:MM:SS` in local / UTC time. `time_get_uptime_formatted()` renders
  `Xd HH:MM:SS` (days omitted when zero).
- `time_set_timezone()` accepts a POSIX TZ string; the local time re-renders
  immediately. `time_force_resync()` stops and restarts the SNTP client for an
  immediate exchange against `P4_CONFIG_NTP_SERVER`.
- `time_set_utc_offset(seconds, label)` is the automatic-timezone path: it
  builds the POSIX TZ string from a network-detected UTC offset (positive =
  east) and keeps `label` (an IANA name) for `time_get_timezone_label()`.
  `time_is_set()` is true after SNTP or any manual set at/after
  `P4_CONFIG_CLOCK_VALID_EPOCH`.

### Clock command surface (`clock_commands.c`)
```c
void clock_command_date(int argc, char **argv);
void clock_command_time(int argc, char **argv);
void clock_command_sntp(int argc, char **argv);
void clock_command_timezone(int argc, char **argv);
```
Dispatched from `command.c`. The bodies live in the clock component and render
through `clock_host_ops_t`, registered by `command_init()`:
```c
typedef struct {
    void (*emit_text)(const char *text);
    void (*print_heading)(const char *text);
    void (*print_field)(const char *label, const char *value);
    void (*print_ok)(const char *text);
    void (*print_error)(const char *text);
    void (*print_warning)(const char *text);
    void (*print_muted)(const char *text);
    void (*print_usage)(const char *text);
    void (*record_error)(const char *domain, esp_err_t error, const char *message);
    void (*record_warning)(const char *domain, const char *message);
    bool (*equals_ignore_case)(const char *left, const char *right);
} clock_host_ops_t;
void clock_register_host_ops(const clock_host_ops_t *ops);
```
- `clock_register_host_ops(NULL)` clears the table; every entry is NULL-checked,
  so the command surface degrades gracefully before registration.

## Header API

All `header_update_*()` functions are **safe to call from any task context** (LVGL task, shell worker, timer callback, interrupt handler). They:
1. Update internal state immediately (atomic bool/int writes)
2. Schedule an LVGL async render callback
3. Fall back to synchronous `header_render()` if async dispatch fails or allocation fails

- `void header_init(void)`
  - Call once after LVGL is ready and before the transcript widgets are created.
  - Builds the fixed non-scrollable top bar, scales its height from the active display resolution, and places status icons left-to-right with the notification area in the center.
  - System panel (MEM | CPU | BAT) is on the far right, all dynamically linked to FreeRTOS runtime stats.

- `void header_set_visible(bool visible)` / `bool header_get_visible(void)`
  - Show or hide the whole header bar. The flag survives `header_deinit()`/`header_init()`,
    so a bar hidden by `config HEADER=OFF` stays hidden across a UI rebuild. The window manager
    reports a zero-height header region while hidden (transcript expands). The caller schedules
    the relayout via `display_schedule_ui_rebuild()` after a runtime toggle.

- `void header_update_status(void)`
  - Request a header re-render from the currently cached state.
  - Useful after a batch of `header_update_*` calls when the caller wants one final refresh point.

- `void header_notify(header_notify_level_t level, const char *text, uint32_t timeout_ms)`
  - Queue a notification in the center of the fixed header with "!" icon prefix.
  - Notifications are shown FIFO (depth `P4_CONFIG_HEADER_NOTIFY_QUEUE`); a busy
    center queues a new alert instead of dropping it, and overflow drops the
    oldest *queued* entry. An empty `text` flushes the queue and clears the center
    (`notify -`); `timeout_ms == 0` shows the message until the next notification.
  - `level` drives the color and icon: `HEADER_NOTIFY_INFO` (normal),
    `WARN` (amber), `ERR` (red).
  - The queue mechanics are pure and unit-tested in `header_notify_queue.c`.
  - Uses LVGL async dispatch so callers can invoke it from shell worker tasks or other non-LVGL contexts.

- `void header_set_notification(const char *text, uint32_t timeout_ms)`
  - Thin INFO wrapper over `header_notify()` kept for the original callers.

- `void header_update_batch(const header_batch_t *in)`
  - Set every header field at once (Wi-Fi, battery, BT, USB, SD, heap, CPU,
    task count, uptime, `clock_text`, `c6ota_busy`, `bg_jobs_running`) and
    schedule exactly one async render. `in` is copied (including `clock_text`),
    so the caller's buffers may be transient.
  - `clock_text` (e.g. `"14:05"` or `"--:--"`) is shown, muted, in the center
    when no notification is displayed. `c6ota_busy`/`bg_jobs_running` drive the
    conditional `A` activity indicator.

- `void header_update_wifi(bool connected, int rssi)`
  - Update the Wi-Fi status indicator. Words style: `WiFi HI/MID/LOW/WEAK/OFF`.
    Glyph style: `W` colored by tone. Classification and thresholds live once in
    `components/header/header_status.c`.
  - State set immediately; render happens via async dispatch or direct fallback.

- `void header_update_battery(int percent, bool adc_ready)`
  - Update the battery icon, bar, and percentage label. Clamped to 0-100.
  - When `adc_ready` is false, shows a muted `B`/`BAT N/C` (battery always visible).
  - State set immediately; render happens via async dispatch or direct fallback.

- `void header_update_bluetooth(bool enabled, bool connected)`
  - Update the Bluetooth indicator (words `BT ON/IDLE/OFF`; glyph `BT`:
    green connected, amber ready/idle, red off).
  - State set immediately; render happens via async dispatch or direct fallback.

- `void header_update_usb(bool connected)`
  - Update the USB indicator (words `USB ON/OFF`; glyph `U` green/red).
  - State set immediately; render happens via async dispatch or direct fallback.

- `void header_update_sd(header_sd_state_t state)`
  - Update the SD indicator with persistent state (words `SD NO/INS/ON/ERR`;
    glyph `S`: green mounted, amber inserted, red error, muted none).
  - State set immediately; render happens via async dispatch or direct fallback.

- `void header_register_status_action(header_status_action_cb_t cb)`
  - Register the long-press handler for a status indicator. The callback receives
    a `header_status_kind_t` and is expected to run the matching full status
    command; the header stays a passive leaf with no command knowledge. Tapping
    an indicator shows a one-line detail in the notification area without calling
    this hook. Safe before `header_init()`; `NULL` clears it.

- `const char *header_status_glyph(header_status_kind_t kind)` /
  `header_tone_t header_status_*_tone(...)` (`components/header/header_status.h`)
  - Pure, LVGL-free classification: the compact glyph and the semantic tone
    (muted/ok/warn/err) for every indicator. `header.c` maps the tone onto the
    active theme color. This is the single source of the Wi-Fi label and of the
    memory/CPU/battery healthy-warn-critical thresholds, and it is unit-tested.

- `void header_update_mem(uint32_t free_heap_bytes, uint32_t total_heap_bytes)`
  - Update the memory display (MEM/MEM LOW + formatted size) from real-time FreeRTOS heap stats.
  - State set immediately; render happens via async dispatch or direct fallback.

- `void header_update_cpu(int cpu_percent, uint32_t task_count)`
  - Update the CPU usage bar and percentage label from real-time FreeRTOS runtime stats.
  - Clamped 0-100; warning color above P4_CONFIG_HEADER_CPU_WARN_PCT (85%).
  - State set immediately; render happens via async dispatch or direct fallback.

- `void header_update_uptime(uint32_t uptime_seconds)`
  - Update the uptime counter (used internally for formatting).
  - State set immediately; render happens via async dispatch or direct fallback.

- `void header_force_render(void)`
  - Force a synchronous header re-render. Call only from LVGL task context.

- `void header_deinit(void)`
  - Deinitialize the header bar, releasing all widgets and resetting state.
  - Call before rebuilding the UI after display rotation or resolution change.
  - Must be called from LVGL task context only.

- `void (*notify_header)(const char *text, uint32_t timeout_ms)` inside `networking_host_ops_t`
  - Optional host callback used by the networking module to surface live Wi-Fi notices directly in the fixed header without moving header ownership into `components/networking`.

## Host callback surface
`components/networking` and `components/networking/bluetooth.c` share the same host callback table:

- `typedef struct networking_host_ops_t`
  - `void (*transcript_append_text)(const char *text)`
  - `void (*schedule_transcript_append_text)(const char *text)`
  - `void (*record_error)(const char *tag, esp_err_t error, const char *message)`
  - `void (*record_warning)(const char *tag, const char *message)`
  - `void (*record_info)(const char *tag, const char *message)`

`main/main.c` fills this table once and passes it to `networking_init(...)`. `components/networking` stores it and forwards the same callbacks into `bluetooth_init(...)`.

## Networking API
- `void networking_init(const networking_host_ops_t *ops)`
  - Registers the shared shell callback surface.
  - Initializes hosted Bluetooth through `bluetooth_init(...)`.
  - Starts the normal boot-time Wi-Fi restore flow once.

- `esp_err_t networking_handle_wifi_command(char *command)`
  - Entry point for shell-level `wifi ...` command dispatch. Returns `esp_err_t`
    so the command layer maps it onto ERRORLEVEL: ESP_OK = success,
    ESP_ERR_NOT_FOUND = known-list unavailable (no SD card or file),
    ESP_ERR_INVALID_ARG = usage, other = I/O error.

- `void networking_wifi_status(void)`
  - Prints the colour-coded association + IP report (SSID, BSSID, channel, RSSI,
    PHY mode, IPv4, netmask, gateway, DNS, association uptime).
- `void networking_wifi_scan(bool bare)`
  - Prints the RSSI-sorted scan report. `bare=true` emits uncoloured SSID lines
    for redirection / pipes.
- `void networking_wifi_diag(void)`
- `void networking_wifi_disconnect(void)`
  - Shell-facing Wi-Fi helpers used when the parser wants explicit subcommand entry points.

#- `void networking_wifi_set_boot_autoconnect(bool enabled)` /
  `bool networking_wifi_get_boot_autoconnect(void)`
  - Set/read whether the Wi-Fi watchdog retries the stored target SSID (the CONFIG.SYS
    `WIFI_AUTOCONNECT=` policy and the `config WIFI_AUTOCONNECT` setting).

## Event service (`netsvc.h` + `mqtt_codec.h`)
```c
/* mqtt_codec.h: pure MQTT 3.1.1 packet codec (no I/O, unit-tested). */
int  mqtt_encode_connect(uint8_t *out, size_t cap, const mqtt_connect_args_t *args);
int  mqtt_encode_subscribe(uint8_t *out, size_t cap, uint16_t pkt_id, const char *filter, uint8_t qos);
int  mqtt_encode_unsubscribe(uint8_t *out, size_t cap, uint16_t pkt_id, const char *filter);
int  mqtt_encode_publish(uint8_t *out, size_t cap, const char *topic, const uint8_t *payload,
                         size_t payload_len, uint8_t qos, uint16_t pkt_id, bool retain);
int  mqtt_encode_puback(uint8_t *out, size_t cap, uint16_t pkt_id);
int  mqtt_encode_pingreq(uint8_t *out, size_t cap);
int  mqtt_encode_disconnect(uint8_t *out, size_t cap);
int  mqtt_decode_header(const uint8_t *p, size_t avail, uint8_t *type_out, uint8_t *flags_out,
                        uint32_t *rem_out, size_t *hdrlen_out);
int  mqtt_decode_connack(const uint8_t *body, size_t len, uint8_t *rc_out);
int  mqtt_decode_publish(const uint8_t *body, size_t len, uint8_t flags, mqtt_view_t *topic_out,
                         uint16_t *pkt_id_out, mqtt_view_t *payload_out);
int  mqtt_decode_suback(const uint8_t *body, size_t len, uint16_t *pkt_id_out,
                        uint8_t *granted, size_t granted_cap);
bool mqtt_topic_matches(const char *filter, const char *topic);

/* netsvc.h: the ONE persistent MQTT service (one lazy task). */
typedef struct {
    void (*execute_async)(char *command);   /* /onmsg hook */
    bool (*can_reveal_private)(void);       /* lock gate */
    esp_err_t (*set_env)(const char *name, const char *value);
    bool (*ota_active)(void);               /* pause during OTA */
} netsvc_host_ops_t;
void netsvc_register_host_ops(const netsvc_host_ops_t *ops);
void netsvc_ensure_init(void);
bool netsvc_is_connected(void);
bool netsvc_is_active(void);
esp_err_t netsvc_set_broker(const char *host, int port, const char *user);
esp_err_t netsvc_set_password(const char *password);
esp_err_t netsvc_set_tls(bool enabled);
bool netsvc_get_tls(void);
esp_err_t netsvc_connect(void);
esp_err_t netsvc_disconnect(void);
esp_err_t netsvc_subscribe(const char *filter);
esp_err_t netsvc_unsubscribe(const char *filter);
esp_err_t netsvc_publish(const char *topic, const uint8_t *payload, size_t len);
bool netsvc_last_msg(char *topic_out, size_t topic_size, uint8_t *payload_out,
                     size_t *payload_len_inout, size_t payload_cap);
esp_err_t netsvc_set_onmsg(const char *line);
int netsvc_outbox_count(void);
esp_err_t netsvc_outbox_purge(void);
const char *netsvc_state_string(void);
int netsvc_sub_count(void);
bool netsvc_sub_get(int index, char *out, size_t out_size);
uint32_t netsvc_backoff_ms(unsigned attempt, uint32_t base_ms, uint32_t cap_ms);
int netsvc_outbox_encode(const char *topic, const uint8_t *payload, size_t len,
                         uint8_t qos, char *out, size_t out_size);
int netsvc_outbox_decode(const char *rec, size_t rec_len, char *topic_out, size_t topic_size,
                         const uint8_t **payload_out, size_t *payload_len_out, uint8_t *qos_out);
```
- The codec is pure and fully unit-tested (`test_netsvc.c`). The service is
  MQTT with a pluggable transport: plain TCP by default, TLS when the NET
  profile selects it (`net tls on`, persisted; port stays as configured). The
  TLS path runs the same framing/resubscribe/outbox/pump driver over
  `esp_tls` with the `httpget` CA policy (user CA store when loaded, Mozilla
  bundle otherwise); plain TCP keeps the previous select+send/recv loops.
  Selection applies on the next connect. Journals every publish to
  `sd:/NET/OUTBOX/` before the wire (at-least-once), and pauses while Wi-Fi
  is down or an OTA owns flash. Inbound
  `$pim/db/<name>` and `$pim/alarms` payloads merge newer-wins through
  `components/pim/`; delivery reaches batch only through `execute_async`.

## Persistent known networks (`wifi_known.h`)
```c
void networking_wifi_known_init(const networking_host_ops_t *ops);
esp_err_t networking_wifi_known_load(void);
esp_err_t networking_wifi_known_save(void);
int networking_wifi_known_count(void);
bool networking_wifi_known_get(int index, networking_wifi_known_entry_t *out);
esp_err_t networking_wifi_known_upsert(const char *ssid, const char *password,
                                       int authmode, bool mark_connected);
esp_err_t networking_wifi_known_remove(const char *ssid);
esp_err_t networking_wifi_known_clear(void);
esp_err_t networking_wifi_known_set_preferred(const char *ssid, bool preferred);
int networking_wifi_known_pick_visible(const wifi_ap_record_t *records, uint16_t count);
esp_err_t networking_wifi_known_list(void);
void networking_wifi_known_record_connect(const char *ssid, const char *password);
```
- Loads / saves the known-network list on the SD card (`P4_CONFIG_WIFI_KNOWN_FILE`)
  through the guarded storage session API. Every operation is failure-tolerant:
  no card / mount failure / missing or corrupt file / read-only or full disk
  degrades to an empty list or a non-OK return, never a crash, freeze, or hang.
  The file is written atomically (temp + rename, with remove-and-retry for the
  FATFS overwrite case) with the storage free-space pre-check and partial-file
  cleanup. Passwords are stored in the file but never printed.
- `networking_wifi_known_pick_visible()` selects the best visible known network
  (preferred / highest priority / strongest RSSI) for boot auto-connect.

- `esp_err_t networking_wifi_ping(const char *host, int count)`
  - Classic ICMP echo over the lwIP `esp_ping` session. `count <= 0` selects the
    default (4); values above the hard cap (10) are clamped. Returns ESP_OK when at
    least one reply was received so the dispatcher can map it onto ERRORLEVEL.
- `esp_err_t networking_wifi_dns_lookup(const char *hostname)`
  - Resolves A records through lwIP `getaddrinfo` and prints the IPv4 list.
    Returns ESP_OK when at least one record resolved.

- `esp_err_t networking_http_get(const char *url, networking_http_result_t *result)`
- `void networking_http_result_free(networking_http_result_t *result)`
  - The `httpget` / `wget` engine: a simple HTTPS or HTTP GET over the same
  `esp_http_client` stack c6ota uses. Buffers the body in PSRAM up to
  `P4_CONFIG_HTTP_MAX_BODY_BYTES`, follows redirects per config, prints the
  response header with semantic colours, and returns the body for the
  command layer to print or save to SD. Returns ESP_OK on an HTTP 2xx;
  the caller maps the return value onto ERRORLEVEL. A `user:pass@` URL
  prefix enables HTTP Basic auth. An internal quiet mode suppresses the
  transcript output for background callers.
- `esp_err_t networking_http_request(method, url, req_content_type, req_body, req_len, depth, auth_user, auth_pass, result)`
  - The general core behind `networking_http_get` (which delegates with GET):
  arbitrary method (PROPFIND/PUT/GET for CardDAV), request body, Depth
  header, and explicit Basic-auth credentials (base64 inside; passwords never
  travel in URLs). WebDAV 207 Multi-Status counts as success alongside 2xx.
  Always quiet; same TLS/timeout/redirect/body-cap policy as GET.

- `esp_err_t networking_time_detect(int *offset_seconds_out, char *iana_out, size_t iana_size)`
  - Auto-detects the local timezone over the network (no hardcoded zone) by
    quietly fetching `P4_CONFIG_TIMEZONE_URL` and parsing the IANA name + UTC
    offset (seconds, positive = east). Must run with Wi-Fi connected and must
    NOT run on the LVGL task (it blocks up to the HTTP timeout). Drives the
    clock's `time_set_utc_offset()` from the command layer's `timesync` task.

- `esp_err_t networking_httpd_start(void)`
- `esp_err_t networking_httpd_stop(void)`
- `void networking_httpd_status(void)`
- `bool networking_httpd_is_running(void)`
- `void networking_httpd_maybe_autostart(void)`
- `void networking_httpd_maybe_stop(void)`
  - The `httpd` file server: serves the SD card over the Wi-Fi link with the
    `esp_http_server` driver (directory listings, file streaming, optional
    Basic auth, path-traversal rejection). Lifecycle is tied to Wi-Fi events
    via `maybe_autostart()` / `maybe_stop()`; `start` refuses without a
    connection. All limits come from `P4_CONFIG_HTTPD_*`.

- `void networking_netstat(void)`
- `void networking_ipconfig(void)`
  - The `netstat` / `ipconfig` diagnostics: read lwIP state (interfaces, DNS
    servers, TCP/UDP PCBs) read-only under the TCP/IP core lock and print the
    report to the transcript. Redirectable and pipable like every command.

- `const char *networking_wifi_state_string(void)`
- `networking_wifi_state_t networking_wifi_state(void)`
- `esp_err_t networking_wifi_last_error(void)`
- `bool networking_wifi_is_connected(void)`
- `bool networking_wifi_get_rssi(int *rssi_out)`
- `void networking_append_sysinfo_summary(void)`
  - Status helpers used by the shell, the header status bar, `sysinfo`, and `debug`.
  - `networking_wifi_get_rssi()` returns false when not associated or the query fails,
    leaving `*rssi_out` untouched. It exists so no consumer needs to call
    `esp_wifi_sta_get_ap_info()` directly.

### Ownership rule

Every `esp_hosted_*`, `esp_wifi_*`, `esp_netif_*`, NimBLE, lwIP-connectivity (ping / DNS),
and esp_http_client / esp_http_server / mbedTLS / TLS call in the firmware lives inside
`components/networking/` (`http_server.c` owns the server, `netdiag.c` owns the lwIP
diagnostics). The sanctioned exceptions are `components/c6ota/`, which drives
`esp_hosted_slave_ota_*` and its own esp_http_client download because co-processor firmware
update is its entire purpose, and `components/certs/`, which parses DER certificates
with mbedTLS because the trust store is its entire purpose. Anything else that needs networking state uses the accessors
above; if a needed value is missing, add an accessor rather than reaching into the driver.

Only the official Espressif path is used: `espressif/esp_hosted` for the transport and
`espressif/esp_wifi_remote` for the Wi-Fi API.

### Initialization order

`networking_init()` starts a background task that runs this sequence. The order is
load-bearing and documented in `networking.h`:

```
esp_hosted_init()
  -> esp_hosted_connect_to_slave()
  -> version compatibility gate
  -> nvs_flash_init()            (erase-and-retry on a corrupt partition)
  -> esp_netif_init()
  -> esp_event_loop_create_default()
  -> esp_netif_create_default_wifi_sta()
  -> esp_wifi_init()             (via esp_wifi_remote)
  -> event handler registration
  -> esp_wifi_set_mode(WIFI_MODE_STA)
  -> esp_wifi_start()
```

Hosted NimBLE is initialized separately and lazily by `bluetooth.c`. The default
runtime is STA; SoftAP is compiled in (`CONFIG_ESP_WIFI_SOFTAP_SUPPORT=y` /
`CONFIG_WIFI_RMT_SOFTAP_SUPPORT=y`) and enabled only by the opt-in
captive-portal (`wifi setup on`) and board-to-board-chat (`chat host on`)
APSTA flows, both TX-capped.

- `esp_err_t networking_wifi_wait_for_ota(void)`
- `bool networking_wifi_is_starting(void)`
- `void networking_wifi_capture_restore_state(networking_wifi_restore_state_t *restore_state)`
- `esp_err_t networking_wifi_shutdown(void)`
- `esp_err_t networking_wifi_restore_after_ota_failure(const networking_wifi_restore_state_t *restore_state)`
- `void networking_wifi_request_post_ota_restore(const networking_wifi_restore_state_t *restore_state)`
  - OTA-support helpers consumed by `components/c6ota`.

## Bluetooth API
- `void bluetooth_init(const networking_host_ops_t *ops)`
  - Receives the same host callback surface used by networking.
  - Keeps Bluetooth transcript and debug behavior aligned with the Wi-Fi module.

- `void bluetooth_handle_command(char *command)`
  - Entry point for shell-level `bluetooth ...` command dispatch.

- `void bluetooth_status(void)`
- `void bluetooth_scan(int limit)`
  - Bounded scan (P4_CONFIG_BT_SCAN_DURATION_MS); prints devices sorted by RSSI.
    `limit <= 0` selects the configured default cap.
- `void bluetooth_advertise(bool enable, const char *name)`
  - `name` is a session-only advertising name (RAM-only, never persisted); NULL
    or empty falls back to the configured default device name.
  - Starting while an advert is already running stops and restarts it instead of
    failing with `EALREADY`; this is also how `bluetooth gatt on` switches a
    non-connectable advert to a connectable one.
- `static esp_err_t bluetooth_ensure_ready_once(void)`
  - One hosted bring-up attempt: firmware-version gate, controller bring-up,
    `nimble_port_init()`, GAP service init, then host-task creation verified with
    `xTaskGetHandle("nimble_host")` (`esp_nimble_enable()` discards the
    `xTaskCreatePinnedToCore()` result, so a failure would otherwise look like
    success). `bluetooth_ensure_ready()` wraps it with one bounded retry
    (`P4_CONFIG_BT_INIT_RETRIES`, `P4_CONFIG_BT_INIT_RETRY_DELAY_MS`).
- Focused Bluetooth helpers for shell subcommands.

- `esp_err_t bluetooth_connect(const char *addr_str)`
  - Acts as a BLE central for an external HID keyboard/mouse. Parses a
    `XX:XX:XX:XX:XX:XX` address, stops any scan/advertising, connects, negotiates
    the MTU, and discovers the HID service (0x1812) through the NimBLE GATT client.
    Incoming reports are routed to the shell input path. Returns
    `ESP_ERR_INVALID_STATE` when already connected, `ESP_ERR_INVALID_ARG` for a
    malformed address, or `ESP_ERR_NOT_SUPPORTED` when NimBLE is disabled.
- `void bluetooth_disconnect(void)`
  - Terminates the current BLE HID connection (no-op when none).
- `bool bluetooth_is_device_connected(void)`
  - True when a BLE HID peripheral is attached and able to send reports. Distinct
    from `bluetooth_is_connected()` (NimBLE host sync); the on-screen-keyboard
    auto-hide uses this via `command_physical_keyboard_present()`.

- `bool bluetooth_is_enabled(void)`
- `bool bluetooth_is_connected(void)`
  - Read-only state helpers used by the header status refresh in `components/shell/` to show hosted BLE readiness without moving Bluetooth ownership out of this module.

- `networking_host_ops_t.bluetooth_keyboard_input(uint8_t key_code, uint8_t modifiers, bool pressed)`
  - Host callback invoked from the NimBLE task when a BLE HID report arrives; filled
    by `main.c` with `shell_usb_keyboard_input` so BLE and USB keyboards share one
    input path.
- `networking_host_ops_t.bluetooth_mouse_scroll(int32_t pixels)`
  - Host callback for the BLE mouse wheel (same pixels convention as USB);
    filled by `main.c` with `usb_host_scroll_transcript`. Mouse motion echo
    is a local `bluetooth mouse on|off` flag; the wheel always scrolls.
- Host-only HID is architecture, not a gap: the board uses keyboards/mice
  (BLE central + USB host) and never becomes one — no peripheral/device HID
  mode exists or is planned.

## RSS reader API (`components/rss/`)

- `esp_err_t rss_parse(const char *data, size_t len, rss_feed_t *feed)`
  - Pure: parses RSS 2.0 / Atom 1.0 / JSON Feed, auto-detecting the format. The
    feed owns a PSRAM item array released with `rss_feed_free()`.
- `void rss_feed_free(rss_feed_t *feed)`
- `esp_err_t rss_fetch(const char *url, const rss_subscription_t *sub, rss_feed_t *feed,
  char *etag_out, size_t etag_out_size, char *last_modified_out, size_t lm_out_size)`
  - One conditional GET. Returns `RSS_ERR_NOT_MODIFIED` on HTTP 304. On success
    `etag_out` / `last_modified_out` receive the validators to persist (the
    timestamp is rendered as an IMF-fixdate for `If-Modified-Since`), and the
    caller releases the parsed feed with `rss_feed_free()`.
- `const char *rss_format_name(rss_format_t format)`

Store (`rss_store.h`) — the single owner of subscriptions and read state:
- `void rss_store_init(const networking_host_ops_t *ops)` — copies the host table.
- `esp_err_t rss_store_load(void)` / `esp_err_t rss_store_save(void)`
- `int rss_store_count(void)` / `bool rss_store_get(int index, rss_subscription_t *out)`
  / `int rss_store_find(const char *name)`
- `esp_err_t rss_store_add/remove/update(const rss_subscription_t *sub)`, plus
  `rss_store_set_enabled` / `rss_store_set_interval`.
- `esp_err_t rss_store_fetch(const char *name, rss_feed_t *feed)` — with
  `feed == NULL` the parsed feed becomes the session cache; the poller always
  passes its own feed so it never races a reader.
- `rss_item_t *rss_store_cached_item(const char *name, int want, int *index_out)`
  - An owned, PSRAM-allocated deep copy of one cached item (`rss_item_t` is ~11 KB,
    far too big for a command-worker frame that a nested batch would multiply).
- `int rss_store_cached_unread(const char *name)`
- `bool rss_store_is_read(const char *name, const char *guid)` /
  `void rss_store_mark_read(...)` / `int rss_store_unread_count(...)` /
  `esp_err_t rss_store_reset_read(const char *name)`
- `bool rss_store_apply_directive(const char *key, const char *value)` /
  `bool rss_store_render_directive(const char *key, char *out, size_t out_size)`
  - The one parser for `RSS_INTERVAL` / `RSS_AUTOPOLL` / `RSS_RETENTION` /
    `RSS_SAVEREAD`, shared by the `config` table and the boot directive handler.
- `void rss_store_start_poller(void)` / `void rss_store_stop_poller(void)` /
  `bool rss_store_poller_running(void)`
- `esp_err_t rss_store_export(const char *path)` /
  `esp_err_t rss_store_import(const char *path, int *added)`
- Pure record editors (unit-tested): `rss_store_name_ok`,
  `rss_store_parse_record`, `rss_store_render_record`, `rss_store_parse_read_line`,
  `rss_store_format_time`.
- OPML interchange (`rss_opml.c`): `rss_opml_parse` / `rss_opml_write`.

## LED API
- `void led_init(void)`
  - Creates the WS2812 strip on `P4_CONFIG_LED_GPIO` (espressif/led_strip over RMT) and
    starts the animation task. Idempotent; on failure every API returns
    `ESP_ERR_INVALID_STATE`. Called early from `main.c` (before boot scripting so a
    CONFIG.SYS `RGB=` directive can drive the LED).
- `bool led_is_initialized(void)`
- `esp_err_t led_set_color(uint8_t red, uint8_t green, uint8_t blue)`
- `esp_err_t led_set_hex(uint32_t rgb)` — packed `0xRRGGBB`.
- `esp_err_t led_off(void)`
- `esp_err_t led_set_effect(led_effect_t effect, uint8_t speed)` — rainbow/breath/pulse/blink.
- `esp_err_t led_set_auto_status(bool enable)`
- `void led_get_state(led_state_t *out)`
- `void led_notify(led_event_t event)` — push a transient event colour; Wi-Fi state events
  become the persistent status colour in auto mode.
- `led_effect_t led_effect_from_name(const char *name)` / `const char *led_effect_name(...)`
  - The `rgb` shell command (in `components/command/command.c`) and the CONFIG.SYS `RGB=`
    directive drive the LED through this API. `networking` pushes Wi-Fi/HTTP events via
    `led_notify()`; `main.c` fires the boot confirmation flash.

## USB API
- `void usb_init(void)`
  - Call once during boot after `networking_init(...)` so the USB module can install the shared host library and both class drivers.

- `void usb_handle_command(char *command)`
  - Entry point for shell-level `usb ...` command dispatch.
  - Preserves the same transcript-first behavior used by the other modular shell families.

- `void usb_status(void)`
  - Prints transcript-visible host, MSC, and HID state.

- `void usb_msc_mount(void)`
  - Mounts the slot-0 MSC device (`/usb0`) with `msc_host_vfs_register(...)`.

- `void usb_msc_mount_slot(int slot)`
  - Mount one MSC slot (`/usb0`..`/usbN`, up to `P4_CONFIG_USB_MSC_MAX_DEVICES`).
    No-op when already mounted; reports when no device is connected.

- `bool usb_msc_slot_connected(int slot)` / `bool usb_msc_slot_mounted(int slot)`
  - Per-slot state used by the resolver automount and the `dir`/`usb ls` errors.

- `void usb_msc_set_automount(bool enable)` / `bool usb_msc_get_automount(void)`
  - Automount flag set by CONFIG.SYS `DEVICE=USB`; shown as `usb.msc.automount:`
    in `usb status`. Connected-but-unmounted slots mount on the connect event.

- `void usb_msc_ls(const char *path)`
  - Lists files from `usb:/...`, `/usb0/...`, or a relative USB-root path.
  - Keeps directory output bounded and user-facing so it matches the existing SD command feel.

- `void usb_hid_keyboard_enable(void)`
- `void usb_hid_keyboard_disable(void)`
- `void usb_hid_mouse_enable(void)`
- `void usb_hid_mouse_disable(void)`
  - Toggle transcript echo for attached HID boot devices without changing the rest of the shell input path.

- `bool usb_is_connected(void)`
- `bool usb_is_mounted(void)`
- `bool usb_is_keyboard_attached(void)`
- `bool usb_is_mouse_attached(void)`
  - Read-only state helpers used by the header status refresh in `components/shell/`.

- `void usb_register_keyboard_input_callback(usb_keyboard_input_cb_t cb)`
  - Register a callback to receive USB keyboard input events (press/release with key code and modifiers).
  - The shell registers `shell_usb_keyboard_input()` here for CLI injection.

- `bool usb_key_to_ascii_full(uint8_t key_code, uint8_t modifiers, char *out)`
  - Convert a USB HID key code and modifiers to an ASCII character.
  - Supports full US keyboard layout: letters, numbers, symbols, keypad, with modifier-aware shifted characters.

- `const char *usb_key_name_full(uint8_t key_code)`
  - Get a human-readable name for any USB HID key code (F1-F12, arrows, navigation, etc.).

## Captive portal API (`components/portal/`)
- `esp_err_t portal_start(void)` / `esp_err_t portal_stop(void)` / `bool portal_is_active(void)`
  - SoftAP + DNS catch-all + HTTP setup page; `wifi setup on|off` drives these.
    `set_config(AP)` must run after `set_mode(APSTA)` (ESP_ERR_WIFI_MODE
    otherwise). AP TX power is capped (`P4_CONFIG_PORTAL_AP_TX_POWER_QDBM`,
    saved/restored) because full-power beacons brownout-reboot USB-powered boards.
- `bool portal_should_autostart(void)` / wired in `main.c` after `networking_init()`
  - First-run predicate (no SD + no known networks); the SD-present-but-offline
    case stays manual.
- `void portal_request_stop(void)` / `bool portal_should_stop(void)` (also true past
  `P4_CONFIG_PORTAL_TIMEOUT_SECS`) / `void portal_request_connect_after_stop(ssid, pw)` /
  `void portal_connect_pending_after_stop(void)`
  - Deferred stop + STA join: teardown always runs on the event-loop task
    (private event + one-shot timer wake it), then the stashed credentials join
    exactly once via `networking_wifi_connect_to()`.
- `bool networking_wifi_connect_to(ssid, password)` — async STA join entry (same
  task path as `wifi connect`), used by the portal post-submit join.
- `size_t portal_html_escape(in, out, size)` — SSID escaping for the page (pure, unit-tested).
- The setup page offers a scanned-SSID `<datalist>` picker (blocking STA scan per
  page view, HTML-escaped, empty on failure) plus manual typing.

## TLS trust store API (`components/certs/`)
- `esp_err_t certs_load_sd_store(void)` / `esp_err_t certs_reload(void)` /
  `void certs_clear(void)` / `bool certs_is_loaded(void)` /
  `esp_err_t certs_rebuild_bundle(void)` / `void certs_get_store_info(...)`
  - PEM concatenated as-is; DER validated (`parse_der`) and converted to PEM in
    memory; the combined BUNDLE.PEM is never ingested back. `clear` also
    releases the mbedTLS global CA store. `add`/`remove` verbs auto-reload.
- `esp_err_t certs_der_to_pem(der, len, pem_out, cap, len_out)` — pure DER→PEM
  (unit-tested with a real CA cert; note `mbedtls_pem_write_buffer` emits the
  header unterminated, so the `\n` rides in the header argument).
- `bool certs_name_equals_ci(a, b)` — whole-name compare (local on purpose:
  the shared shell string helper lives outside certs' dependencies; extension
  checks reuse `shell_path_has_extension`).

## PIM CardDAV API (`components/pim/pim_carddav.c`)
- Pure, unit-tested engine behind `pim net pull|push|sync`; HTTP I/O lives in
  the command layer on `networking_http_request`, merging reuses the serial
  `pim_vcf_merge_stream` core, rendering reuses `pim_db_render_vcf_uid`.
  No tombstones in v1 (documented).
- `int pim_carddav_scan_multistatus(xml, len, cb, ctx)` — namespace-tolerant
  `<response>` scan yielding (href, etag); `int pim_carddav_split_cards(...)`,
  `size_t pim_carddav_card_uid(...)` (tolerates `UID;params`), `bool
  pim_carddav_join_url(...)`, `bool pim_carddav_uid_safe(...)`.

## Keyboard API (External Input Mode)

- `void keyboard_set_external_input(bool enabled)`
  - Enable/disable external input mode. When enabled, on-screen keyboard auto-hides.
  - Used by the shell when a USB keyboard is detected/removed.

- `bool keyboard_is_external_input_enabled(void)`
  - Query whether external input mode is active.

- `void keyboard_force_visible(void)`
  - Force on-screen keyboard to stay visible even when external input is enabled.

- `void keyboard_clear_force_visible(void)`
  - Clear force-visible override; re-evaluate auto-hide based on external input state.

## Editor API (components/editor)

The `edit` command is a modal surface: the LVGL view owns the transcript
region while open, and the worker task owns file I/O. All `editor_doc_*`
mutators run on the LVGL task; only load/save touch the filesystem.

### Document lifecycle
```c
editor_doc_t *editor_doc_new(const char *path);   /* "" = unnamed */
editor_doc_t *editor_doc_load(const char *path);   /* NULL on failure */
void          editor_doc_free(editor_doc_t *doc);
void          editor_doc_pick_syntax(editor_doc_t *doc);
bool          editor_file_missing(const char *resolved_path);
esp_err_t     editor_doc_save(editor_doc_t *doc, const char *path);
void          editor_doc_set_path(editor_doc_t *doc, const char *path);
```
- `editor_doc_load` refuses (returns NULL) files over
  `P4_CONFIG_EDITOR_MAX_BYTES` / `P4_CONFIG_EDITOR_MAX_LINES`; callers must
  treat a NULL on an *existing* file as a hard error (see `editor_file_missing`)
  rather than opening an empty buffer.
- `editor_doc_save` writes through a guarded SD session and removes its
  partial destination on failure; CRLF/LF and a trailing newline round-trip
  exactly.

### Accessors and cursor
```c
size_t  editor_doc_line_count(const editor_doc_t *doc);
size_t  editor_doc_line_length(const editor_doc_t *doc, size_t row);
const char *editor_doc_line_text(const editor_doc_t *doc, size_t row);
size_t  editor_doc_cursor_row(const editor_doc_t *doc);
size_t  editor_doc_cursor_col(const editor_doc_t *doc);
bool    editor_doc_is_modified(const editor_doc_t *doc);
```
Cursor movement: `editor_doc_cursor_left/right/up/down/home/end`,
`editor_doc_cursor_word_left/right`, `editor_doc_cursor_doc_home/end`,
`editor_doc_toggle_overwrite`.

### Editing
```c
void editor_doc_insert_char(editor_doc_t *doc, char ch);
void editor_doc_insert_bytes(editor_doc_t *doc, const char *bytes, size_t len);
void editor_doc_newline(editor_doc_t *doc);
void editor_doc_backspace(editor_doc_t *doc);
void editor_doc_delete(editor_doc_t *doc);
void editor_doc_tab(editor_doc_t *doc);
void editor_doc_delete_line(editor_doc_t *doc);
void editor_doc_delete_to_eol(editor_doc_t *doc);
```
- `editor_doc_insert_bytes` is the raw, no-undo, never-overwrite path (paste);
  mutators that want undo call `editor_doc_undo_mark()` first or record their
  own snapshot internally.

### Selection
```c
void editor_doc_selection_begin(editor_doc_t *doc);
void editor_doc_selection_extend(editor_doc_t *doc);
bool editor_doc_has_selection(const editor_doc_t *doc);
void editor_doc_selection_clear(editor_doc_t *doc);
void editor_doc_selection_bounds(const editor_doc_t *doc, ...);
bool editor_doc_selection_copy(const editor_doc_t *doc);
void editor_doc_selection_delete(editor_doc_t *doc);
bool editor_doc_selection_cut(editor_doc_t *doc);
void editor_doc_select_all(editor_doc_t *doc);
void editor_doc_paste(editor_doc_t *doc);
```
- Copy/cut use the shell's RAM clipboard (`shell_clipboard_*`), so editor and
  shell share one clipboard. Multi-line selections copy with the file's own
  EOL style.

### Undo / Redo
```c
void editor_doc_undo_mark(editor_doc_t *doc);  /* snapshot before an edit */
void editor_doc_undo(editor_doc_t *doc);
void editor_doc_redo(editor_doc_t *doc);
```

### Find / Replace (pure)
```c
bool editor_doc_find_next(const editor_doc_t *doc, const char *needle,
                          size_t needle_len, size_t start_row, size_t start_col,
                          bool case_sensitive, bool wrap, size_t *out_row, size_t *out_col);
bool editor_doc_replace_next(editor_doc_t *doc, const char *needle,
                             size_t needle_len, const char *replacement,
                             size_t repl_len, bool case_sensitive,
                             size_t *out_row, size_t *out_col);
```
- `find_next` never mutates the document; `replace_next` replaces one match
  per call from the cursor and leaves the caret past the replacement so a
  repeated call walks the file.

### Batch lexer
```c
size_t editor_lex_batch(const char *text, size_t len,
                        editor_syntax_run_t *runs, size_t capacity);
size_t editor_lex_markdown(const char *text, size_t len,
                           editor_syntax_run_t *runs, size_t capacity);
size_t editor_lex_json(const char *text, size_t len,
                       editor_syntax_run_t *runs, size_t capacity);
size_t editor_lex_html(const char *text, size_t len,
                       editor_syntax_run_t *runs, size_t capacity);
```
- The three non-batch lexers share `editor_syntax_run_t` and the one emit
  helper; `editor_doc_pick_syntax` maps a path through the `filetype` registry
  to `EDITOR_SYNTAX_{PLAIN,BATCH,MARKDOWN,JSON,HTML}`.

### Session (worker task)
```c
esp_err_t editor_session_run(const char *path, int *errorlevel);
esp_err_t editor_session_run_opts(const char *path,
                                  const editor_session_opts_t *opts,
                                  int *errorlevel);
bool      editor_session_is_active(void);
```
- `editor_session_run_opts` adds the writerdeck modifiers: `opts->focus` starts
  in focus/typewriter mode and `opts->template_name` seeds a new buffer from
  `sd:/TEMPLATES/<name>.MD`. `editor_session_run` is the plain wrapper (NULL
  options).
- `editor_session_run` blocks the worker until the user quits; the view
  signals saves/quits through the `editor_control_t` event group.
- `editor_control_t.save_as_path` carries a Save-As target: when non-empty the
  worker saves there and re-titles the document.

### Document word count (writerdeck)
```c
size_t editor_doc_word_count(const editor_doc_t *doc);
```
- Whitespace-delimited word count across the whole document; pure and
  never mutating. Backs the editor status bar's `W n` and is unit-tested.

### Offline spellcheck (writerdeck)
```c
bool   editor_spell_load(const char *name);   /* sd:/DICTS/<name>.words */
void   editor_spell_unload(void);
bool   editor_spell_ready(void);
size_t editor_spell_word_count(void);
bool   editor_spell_ok(const char *word, size_t len);
size_t editor_spell_utf8(const char *s, size_t avail, unsigned long *cp_out);
bool   editor_spell_is_letter(unsigned long cp);
bool   editor_spell_is_cjk(unsigned long cp);
bool   editor_spell_is_joiner(unsigned long cp);
bool   editor_spell_token_ok(const char *word, size_t len);
```
- Loads a wordlist once per session into PSRAM (a pool plus a sorted pointer
  index) and binary-searches it. With no list loaded, the checks return true
  so nothing is ever flagged. Bounded by `P4_CONFIG_SPELL_*`; lookups accept
  any token length. The `utf8`/`is_letter`/`is_cjk`/`is_joiner` helpers are
  the single UTF-8-aware tokenizer shared by the core and the view (pure,
  unit-tested): `token_ok` passes whole-word hits and contractions whose
  parts hit, and never flags CJK/digit/`_`/`non-ASCII-Latin` tokens.
```c
bool   spell_user_load(void);                    /* sd:/DICTS/user.words */
void   spell_user_unload(void);
size_t spell_user_count(void);
bool   spell_user_learn(const char *word, size_t len);
bool   spell_user_forget(const char *word, size_t len);
size_t spell_user_list(char *buf, size_t size);  /* NULL buf measures */
bool   spell_ignore(const char *word, size_t len);
void   spell_ignored_clear(void);
size_t spell_ignored_count(void);
```
- The user overlay (`sd:/DICTS/user.words`, same one-per-line format, learned
  via `spell learn` / the editor `AddWord` key) is a second pool+index
  consulted before the base list; the session ignore list is an in-memory set
  consulted first. Base words are never removable. Overlay file writes are
  immediate (append on learn, atomic rewrite on forget); lookups stay
  allocation-free after load.

### View (LVGL task)
```c
bool editor_view_open(editor_doc_t *doc, editor_control_t *control);
void editor_view_close(void);
bool editor_view_is_open(void);
bool editor_view_is_preview(void);
bool editor_view_is_focus(void);
bool editor_view_handle_usb_key(uint8_t key_code, uint8_t modifiers, char ascii);
bool editor_view_handle_osk(const char *label);
void editor_view_notify_saved(bool ok);
void editor_view_scroll_by(int32_t pixels);
void editor_view_set_quit_requested(void);
void editor_view_set_save_requested(void);
```
- `editor_view_get_state()` reports the session flags (`preview`, `wrap`,
  `focus`, `spell`) for `ui state` and tests.

### Shell bridge hooks (in `shell_command_ops_t`)
The shell core and UART reader reach any active native modal surface through
three NULL-checked hooks registered by `command_init()`. The editor, `dialog`,
`list`, and `ask` all route through this shared layer:
```c
bool (*modal_is_active)(void);
bool (*modal_handle_usb_key)(uint8_t key_code, uint8_t modifiers, char ascii);
bool (*modal_handle_serial_line)(const char *line);
```
- `modal_handle_serial_line` returns true when the line was consumed so serial
  text is never misrouted to the command dispatcher while a modal surface is
  open.

## Modal runtime and native surfaces (`components/modal/`)

Shared session loop + input routing for native modal surfaces that take over
the shell display area.

```c
/* Runtime */
esp_err_t modal_surface_run(const modal_surface_t *surface, void *ctx, int *errorlevel);
bool modal_runtime_is_active(void);
const char *modal_runtime_active_name(void);
bool modal_runtime_handle_usb_key(uint8_t key_code, uint8_t modifiers, char ascii);
bool modal_runtime_handle_serial_line(const char *line);

/* Ready-made surfaces for batch apps */
int modal_dialog_run(const char *title, const char *message,
                     const char *button1, const char *button2,
                     uint32_t timeout_ms);
int modal_list_run(const char *title, const char **items, int count,
                   uint32_t timeout_ms);
int modal_ask_run(const char *prompt, const char *default_text, bool password,
                  uint32_t timeout_ms, char *result, size_t result_size);
```

- `modal_dialog_run` — message box with up to two buttons. Returns `0` for
  `button1`, `1` for `button2`, `-1` for cancel/Esc/timeout.
- `modal_list_run` — scrollable list selector. Returns the 0-based selected
  index or `-1` for cancel/timeout.
- `modal_ask_run` — text prompt with on-screen-keyboard and USB-keyboard
  support. `password` masks the input when true. Writes the answer into
  `result` and returns `0` on OK, `-1` on cancel/timeout.
- All three take a `timeout_ms` (0 = wait forever); on timeout they close as
  a cancel.

## Markdown API (`components/markdown/`)

```c
void   markdown_set_auto(bool on);
bool   markdown_get_auto(void);
size_t markdown_display_width(const char *s);
size_t markdown_strip_ansi(const char *src, char *dst, size_t dst_size);
bool   markdown_render_line(const char *line, char *out, size_t out_size);
size_t markdown_render_doc(const char *md, char *out, size_t out_size);
size_t markdown_render_html(const char *md, char *out, size_t out_size);
size_t markdown_render_html_page(const char *md, const char *title,
                                 char *out, size_t out_size);
size_t markdown_render_print(const char *text, const char *title,
                             int cols, int rows,
                             char *out, size_t out_size);
size_t markdown_expand_form_feeds(const char *src, char *dst, size_t dst_size);

/* HTML reader (html.h) - the inverse of markdown_render_html */
size_t html_render_ansi(const char *html, char *out, size_t out_size);
```
- `markdown_render_doc` emits ANSI SGR for on-device rendering (the single
  implementation for the transcript, viewer, and editor preview).
- `markdown_render_html` (writerdeck) serializes the HTML body fragment
  (kept for embedding).
- `markdown_render_html_page` (writerdeck) wraps that body in a standalone
  `<!DOCTYPE html>` reader page (embedded CSS, escaped `<title>`) for
  `markdown export ... html`.
- `markdown_render_print` (writerdeck) lays plain text out in fixed pages
  (`cols` x `rows`, `title   Page N` header, form feed between pages) for
  `markdown export ... print`. All are separate output formats and never
  affect the ANSI path; each NUL-terminates and truncates safely.
- `markdown_expand_form_feeds` replaces each `\f` (the print page separator)
  with a visible `page break` rule for on-screen viewing; the on-disk bytes
  are unchanged.
- `html_render_ansi` (html_read.c) is the **only** HTML reader: it renders
  `.html`/`.htm` to ANSI SGR for the viewer, `type`, and the editor preview
  (headings, nested lists, tables, pre/code, blockquotes, links, images,
  entities; `head`/`script`/`style`/comments skipped). The caller reuses
  `markdown_strip_ansi()` for plain surfaces. Bounded by
  `P4_CONFIG_HTML_RENDER_MAX_BYTES`.

### Unified DOM renderer (`dom_render.h`)

```c
typedef struct { int width; int height; uint8_t *pixels; } dom_image_t;

typedef struct {
    void (*put_cell)(void *ctx, int col, int row, const char *utf8,
                     uint8_t fg, uint8_t bg, uint8_t attr);
    void (*put_link)(void *ctx, int x, int y, int w, int h, const char *url);
    void (*put_ansi)(void *ctx, const char *text);
    bool (*load_image)(void *ctx, const char *src, dom_image_t *out);
    void *ctx;
    int cols, rows;
    bool tui;              /* true: cells; false: ANSI */
    bool ansi_links;       /* append " (url)" after link text */
    const char *base_url;
} dom_render_ops_t;

void dom_render_tree(dom_tree_t *tree, const dom_render_ops_t *ops);
```
- One layout engine for the browser's TUI page and ANSI surfaces; it never
  parses HTML/CSS and never touches SD/network. The caller supplies the image
  loader (the browser resolves/fetches/decodes via `gfx`; the markdown leaf
  stays a leaf).
- Styles come from `dom_node_t` (fg/bg/bold/italic/underline/align/font_scale),
  computed by `css_compute_styles()` (tag/class/id/attribute selectors,
  descendant/child combinators, specificity, inline `style=` last).
- Block constructs: headings, paragraphs/divs, nested ul/ol, tables, pre,
  blockquote, hr, images. Inline: text, a, strong/b, em/i, u, code, span, br,
  button (with a `browser js <id>` link).

## MCP API (`components/mcp/include/mcp.h`)

```c
typedef struct {
    char url[256], token[128], server_name[64], server_version[64];
    int next_id;
    bool connected, initialized;
} mcp_client_t;

void      mcp_init(mcp_client_t *client);
esp_err_t mcp_connect(mcp_client_t *client, const char *url, const char *token);
esp_err_t mcp_list_tools(mcp_client_t *client, char *out, size_t out_size);
esp_err_t mcp_call_tool(mcp_client_t *client, const char *tool,
                        const char *args_json, char *out, size_t out_size);
size_t    mcp_build_request(int id, const char *method, const char *params_json,
                            char *out, size_t out_size);
```
- MCP is JSON-RPC 2.0. Requests go through `networking_http_request(POST)`;
  responses are walked by the one `json_walk()` reader. `initialize`,
  `notifications/initialized`, `tools/list`, and `tools/call` are implemented.
  The command surface is `mcp status|connect|tools|call`
  (`components/command/mcp_commands.c`). `token` is reserved for a future
  bearer header.

## Font API (`components/font/`)

```c
typedef enum { FONT_ROLE_TERMINAL, FONT_ROLE_UI, FONT_ROLE_READING,
               FONT_ROLE_COUNT } font_role_t;
const lv_font_t *font_get(font_role_t role);
bool font_set(font_role_t role, const char *name);
bool font_restore(const char *terminal, const char *ui, const char *reading);
```
- `FONT_ROLE_READING` (writerdeck) is the proportional/serif face for the
  `view` viewer and the editor Markdown preview; only `FONT_ROLE_TERMINAL`
  enforces the monospace rule. `windows_get_reading_font()` returns the
  resolved reading chain.

## Browser cache API (`components/browser/`)

Two bounded LRU caches in PSRAM (`browser_cache.h`). The browser command layer is
the only consumer; a hit on either cache skips work that would otherwise cost a
network round-trip, a parse or a decode.

```c
void browser_cache_init(void);   /* idempotent; allocates the entry tables in PSRAM */

/* Decoded images, keyed by source URL */
bool browser_image_cache_get(const char *url, dom_image_t *out);
bool browser_image_cache_put(const char *url, const dom_image_t *img);
void browser_image_cache_clear(void);
int  browser_image_cache_count(void);
size_t browser_image_cache_bytes(void);

/* Rendered pages, keyed by URL or sd: path */
bool browser_page_cache_get(const char *url);
bool browser_page_cache_put(const char *url);
void browser_page_cache_clear(void);
int  browser_page_cache_count(void);
size_t browser_page_cache_bytes(void);
```

- `browser_image_cache_get()` hands back an **owned** pixel buffer (release it
  with `free()`, exactly as the renderer expects); the cache keeps its own copy.
- A failed store commits nothing: the slot is only published once its payload
  exists, so a cache entry is never visible half-populated.
- The page cache stores `tui_page_shot_t` blobs (see the TUI API); restoring one
  is a `memcpy` and is refused when the grid does not match the live viewport.
- Both entry tables are PSRAM-allocated: at `IMAGE_CACHE_MAX` x ~532 bytes the
  image table alone would be ~136 KB of `.bss`, which the P4's internal DRAM
  cannot afford.

## DOM arena API (`components/markdown/dom_arena.h`)

Parsed DOM nodes come from a bounded bump arena in PSRAM, so a page costs a few
256 KB blocks instead of a `calloc` per node.

```c
dom_arena_t *dom_arena_create(void);
void         dom_arena_destroy(dom_arena_t *arena);
void        *dom_arena_alloc(dom_arena_t *arena, size_t size);  /* NULL when exhausted */
size_t       dom_arena_used(const dom_arena_t *arena);
size_t       dom_arena_max_request(void);
```

- `dom_arena_alloc()` returns 8-byte-aligned memory and NULL once
  `P4_CONFIG_DOM_ARENA_LIMIT_BYTES` is reached or the request exceeds
  `dom_arena_max_request()`; the caller (`dom_node_new_in()`) then falls back to a
  plain `calloc`.
- `dom_node_new_in(arena, type)` is the arena-aware constructor used by
  `dom_parse()`. Nodes taken from an arena carry `arena != NULL`; `dom_node_free()`
  **unlinks** them (their memory returns with the arena) and only frees
  individually-owned nodes. Never call `free()` on a node with `arena != NULL`.
- `dom_free()` releases individually-owned nodes (JS-created) first, then destroys
  the arena.

## Shell USB Keyboard Bridge

- `void shell_usb_keyboard_input(uint8_t key_code, uint8_t modifiers, bool pressed)`
  - Handle a USB keyboard input event for CLI injection.
  - Dispatches to LVGL task via `lv_async_call` for safe input line manipulation.
  - Supports: printable characters, Enter (submit), Backspace, ESC (clear), Tab, arrows (cursor/history), Delete, Home, End.

## Display HID Mouse Pointer (`components/display/display.c`)

```c
esp_err_t display_mouse_cursor_enable/disable(void);   /* default off */
bool display_mouse_cursor_enabled(void);
esp_err_t display_mouse_click_enable/disable(void);     /* default off */
bool display_mouse_click_enabled(void);
void display_mouse_report(int dx, int dy, uint8_t buttons);  /* native deltas, bit 0 = left */
void display_mouse_position(int32_t *x_out, int32_t *y_out); /* native pixels */
esp_err_t display_mouse_place(int32_t x, int32_t y);  /* absolute, clamped; needs cursor on */
esp_err_t display_mouse_click_pulse(uint32_t hold_ms); /* press now, LVGL-task release; needs click on */
void usb_mouse_cursor_enable/disable(void);  /* transcript confirmations */
void usb_mouse_click_enable/disable(void);
```
- One shared LVGL pointer indev (USB in `components/usb/usb.c` + BLE in
  `components/networking/bluetooth.c` forward boot-report deltas only; all
  state lives here). Reports carry native-panel deltas — LVGL rotates pointer
  coordinates itself, like touch — clamped to the native resolution.
- x/y/pressed use a blocking mutex (a spinlock deadlocks the moment the
  worker and the LVGL read timer overlap on one core: task watchdog,
  measured). The plain bool switches are atomic and lock-free. Indev create
  lives under the LVGL port mutex on the enable path; the indev is parked
  (disabled), never deleted, and the cursor box is shown/hidden, never
  destroyed (the indev cursor-object lifecycle wedges the worker, measured).
- Cursor box moves via coalesced `lv_async_call` using
  `lv_display_rotate_point()` (the same mapping taps use); it lives on the
  top layer, is never clickable, and never appears in screenshots (active
  screen only). Cursor size `P4_CONFIG_MOUSE_CURSOR_PX`.

## C6 OTA API
- `void c6ota_init(void)`
  - Call once during boot after the shell transcript path is ready.
  - Resets module-owned OTA state, including pending confirmation and in-progress tracking.

- `void c6ota_perform(const char *source)`
  - Starts the shell-visible `c6ota` flow for `sd:/...`, `/sdcard/...`, `http://...`, `https://...`, or `default`.
  - Preserves the established behavior: source validation, factory warning, exact YES confirmation text, background OTA execution, Wi-Fi stop or restore handling, live progress output, and final success or failure reporting.
  - Passing `NULL` or an unsupported source emits the existing usage text instead of changing shell behavior.

- `void c6ota_register_progress_callback(void (*cb)(int percent, const char *msg))`
  - Registers an optional callback that receives transcript-formatted OTA messages from the module.
  - `percent` is `0..100` for live progress updates.
  - Negative `percent` values are reserved for non-progress shell integration messages so the shell can preserve the same synchronous or asynchronous transcript behavior after the refactor.

- `bool c6ota_try_handle_input(const char *input)`
- `bool c6ota_is_busy(void)`
- `bool c6ota_is_confirmation_pending(void)`
  - Shell-integration helpers used by `components/command/` (confirmation flow) and `components/shell/` (`sysinfo` state) to keep those concerns outside the OTA implementation details.

## Behavioral contract
- Public shell command surfaces remain `wifi ...`, `bluetooth ...`, `usb ...`, and `c6ota <sd:/path/to/firmware.bin|http[s]://host/path.bin|default>`.
- Wi-Fi and Bluetooth continue to report user-facing state through the shared transcript and debug hooks.
- USB continues that same transcript-first contract and mounts MSC storage at `/usb0` instead of changing the existing SD path.
- OTA confirmation text remains `WARNING: This will reboot the C6. Type YES to continue`.
- OTA success text remains `C6 OTA completed successfully! Type reboot to activate new firmware.`.
- OTA progress text remains `C6 OTA: XX% (YYYY KB / ZZZZ KB)`.
- OTA continues to validate ESP-IDF app-image magic `0xE9` and ESP32-C6 chip ID `0x000D` before transfer.

## Additive v1.6 APIs

These are new seams on existing engines; none replaces an earlier API or adds
a second implementation of a renderer, loader, palette or event model.

### Gfx toolkit (`components/gfx/gfx.h`)

- `void gfx_surface_lineaa(gfx_surface_t *s, int x1, int y1, int x2, int y2, uint16_t color)` — coverage anti-aliased line.
- `void gfx_surface_circleaa(...)` / `void gfx_surface_rectaa(...)` — coverage anti-aliased 1px outlines.
- `void gfx_surface_gradient(gfx_surface_t *s, int x, int y, int w, int h, uint16_t c0, uint16_t c1, bool vertical)` — linear RGB565 fill.
- `void gfx_surface_blit_atlas(gfx_surface_t *dst, const gfx_surface_t *sheet, int cell, int cols, int cw, int ch, int x, int y, bool transparent)` — one sprite-sheet cell.
- `void gfx_surface_composite(gfx_surface_t *dst, const gfx_surface_t *src, int x, int y, int alpha)` and `gfx_surface_composite_keyed(..., uint16_t transparent)` — alpha blend, optionally keyed.
- Exact RGB565 expectations are shared with `test/main/test_gfx.c` and
  `tools/host/fixtures/gfx/expected.json`.

### TUI frame and widgets (`components/tui/tui_frame.h`, `tui_widgets.h`)

- `tui_frame_t` / `tui_frame_bind()` / `tui_frame_set()` / `tui_frame_clear()` — caller-owned double-buffered cell grids (no allocation, no LVGL).
- `tui_frame_diff()` / `tui_frame_diff_rect()` -> `tui_dirty_t` — inclusive 1-based bounding rect of changed cells; `tui_frame_commit()` publishes working to presented.
- `tui_frame_render_span()` / `tui_frame_render_full()` — the ONE recolor-markup formatter; `tui_frame_render_runs()` emits `tui dump /a`-style runs. `tui_frame_markup_cap()` sizes the buffer.
- `tui_rgb_to_dos()` / `tui_frame_set_rgb()` / `tui_256_rgb()` / `tui_frame_256_to_dos()` — the ONE DOS palette quantiser plus an xterm-256 index decoder (an index decoder, not a second parser).
- `tui_sample_image_cells()` with `tui_pixel_sink_t` / `tui_frame_sprite_sink()` / `tui_frame_draw_sprite()` — the ONE image-to-cell sampler shared by grid, page and sprite paths.
- Live bridge (implemented in `tui.c`): `tui_live_frame()`, `tui_live_frame_dirty()`, `tui_draw_sprite()`, `tui_print_rgb()`.
- `tui_layout_rect()` (row/column/grid pure geometry), `tui_scroll_clamp()` / `tui_scroll_step()`, `tui_focus_wrap()`; shared state in `tui_widget_focus_add/set/step/current/count/clear`, `tui_widget_get_label`, `tui_scroll_region_add/step/get/remove`, `tui_widgets_route_key/tap`, `tui_widgets_activate_focused()` — all over the existing pane/modal/event state.

### Signed native payload (`components/nativepay/`, `components/nativeexec/`)

- `native_pay_parse()` / `native_pay_check()` / `native_pay_status_name()` — pure envelope parse and trust verdict over exact canonical bytes; `native_pay_set_crypto_ops()` / `native_pay_set_trusted_key()` install the mbedTLS hooks and the single key.
- `native_exec_abi_validate()` / `native_exec_plan()` / `native_exec_inspect()` — structural and fully verified inspection into `native_exec_plan_t`; `native_exec_api_supported()` checks the required API mask.
- `native_exec_set_api()` / `native_exec_set_map_ops()` install the boot provider and executable-memory seam; `native_exec_launch()` is the only verify → map → call → unmap path. `native_exec_status_name()` gives stable diagnostics.
- `native_exec_api_t` / `native_exec_entry_t` — the stable versioned API table and single entry ABI. No ELF, relocation, MMU or second dispatcher.

### HTML5/CSS/JS additions (`components/markdown/`, `components/jsengine/`)

- `css_color.h` — one `css_gradient_t` parser shared by CSS `linear-gradient()` and Canvas `createLinearGradient()`, plus opacity/shadow/radius parsing; `css.c` adds semantic/forms/grid/table-colspan handling and extended selectors/units in the one DOM/CSS pass.
- `js_canvas.h` — `js_canvas_gradient_parse/at`, `js_canvas_set_gradient/clear_gradient`, `js_canvas_fill_gradient_rect`, `js_canvas_fill_rounded_rect`, `js_canvas_set_shadow/clear_shadow` and the shadow getters/setters. The pure rasterizer remains the only canvas core; the JS bindings in `js_canvas_js.c` and the browser's pixel-to-cell conversion are unchanged in shape.
- `webapp` verbs `event`/`tick` route through the existing DOM event dispatcher and JS timer queue; no new runtime.

### Modal surfaces (`components/command/modal_commands.c`, `components/modal/`)

- `shell_command_mpick()`, `shell_command_mprog()`, `shell_command_mformx()`, `shell_command_mstack()` — thin command surfaces over the shared modal runtime; session stack, focus/progress/form state and transitions live in `modal.c` / `modal_args.c` (pure, host-gated). No second window manager.

## Hardware module APIs (v1.4.3)

These leaf modules back the M5Stack Tab5 hardware support; all are safe to call on
boards that lack the hardware (they degrade to a benign error).

### IMU (`components/imu/include/imu.h`)
```c
esp_err_t imu_init(void);              /* probe + configure the BMI270, start the sampler */
void      imu_deinit(void);
bool      imu_available(void);
esp_err_t imu_read(imu_sample_t *out); /* accel (m/s^2), gyro (deg/s), pitch/roll, orientation */
imu_orientation_t imu_orientation_from_sample(const imu_sample_t *s); /* pure */
int       imu_orientation_rotation_deg(imu_orientation_t o);          /* pure: 0/90/180/270 */
void      imu_set_rotation_callback(imu_rotation_cb_t cb, void *user);
esp_err_t imu_set_auto_rotate(bool enable);   /* off by default */
bool      imu_auto_rotate_enabled(void);
```
- The module never calls into `display`; the owner installs the rotation sink, so
  there is no layering cycle.

### Camera (`components/camera/include/camera.h`)
```c
esp_err_t camera_init(void);            /* power the rail + esp_video_init (retried) */
void      camera_deinit(void);
bool      camera_available(void);
esp_err_t camera_capture_bmp(const char *path, int *w_out, int *h_out);
```
- BMP only (via `components/imagefmt/`); the still path is split into reusable
  open/queue/dequeue primitives for a future preview.

### Battery gauge (`components/power_monitor/include/power_monitor.h`)
```c
esp_err_t power_monitor_init(void);
bool      power_monitor_available(void);
esp_err_t power_monitor_read_sample(int *mv, int *soc, int *ma, int *mw, bool *charging);
esp_err_t power_monitor_battery_read(int *mv, int *soc, bool *charging);
power_monitor_charge_t power_monitor_classify_charge(int pack_mv, int current_ma); /* pure */
const char *power_monitor_charge_name(power_monitor_charge_t state);               /* pure */
```
- Read-only measurement; charging is gated once at boot by
  `board_bsp_charge_enable(true)` (Tab5 only).

### Image format (`components/imagefmt/include/imagefmt.h`)
```c
int  imagefmt_write_bmp_header(uint8_t *buf, uint32_t width, uint32_t height);
void imagefmt_rgb565_to_bgr24(const uint16_t *src, uint8_t *dst, size_t pixels);
```
- Shared by `screenshot`, `gfx save`, and `camera snap`.

### Tab5 keyboard (`components/tab5kbd/tab5kbd.h`)
```c
esp_err_t tab5kbd_init(void);
bool      tab5kbd_is_ready(void);
esp_err_t tab5kbd_set_rgb(uint8_t r, uint8_t g, uint8_t b);
esp_err_t tab5kbd_set_rgb_index(uint8_t index, uint8_t r, uint8_t g, uint8_t b);
esp_err_t tab5kbd_get_rgb_index(uint8_t index, uint8_t *r, uint8_t *g, uint8_t *b);
esp_err_t tab5kbd_set_brightness(uint8_t percent);
```

### Crypt file core (`components/command/command.h`, `crypt_commands.c`)
```c
int crypt_derive_key(const char *pass, const uint8_t *salt, uint8_t *key_out);
int crypt_encrypt_mem(const uint8_t *in, size_t len, const char *pass,
                      uint8_t *out, size_t out_size, size_t *out_len);
int crypt_decrypt_mem(const uint8_t *in, size_t len, const char *pass,
                      uint8_t *out, size_t out_size, size_t *out_len);
```
- `P4CRYPT1` envelope (salt + nonce + ciphertext + tag), PBKDF2-SHA256 key,
  512 B streaming chunks; software AES-256-GCM fallback in
  `components/swgcm/include/sw_gcm.h` (`sw_gcm_*`) seals the identical format
  (bugs.md F23, fixed in v1.2.1).

### New shell command hooks
- `int shell_command_pim(int argc, char **argv)` (`pim get|put`; PIMX framing over the shared serial engine)
- `int shell_command_sync(int argc, char **argv)` (`sync [status]`; read-only P4Sync `sync.*` handshake snapshot, `sync_commands.c`)
- `int shell_command_net(int argc, char **argv)` (`net status|broker|...`; thin shell over the MQTT event service, `netsvc_commands.c`)
- `int shell_command_edit_db(const char *dbname, const char *id_arg, bool focus, const char *template_name)` and `int shell_command_edit_alarm(const char *id_arg, bool focus, const char *template_name)` (`edit db|alarm` record editing over temp `.txt` staging; `edit_record_commands.c`)
- `esp_err_t alarm_event_render(const alarm_event_t *e, char *buf, size_t size)` / `esp_err_t alarm_event_parse(const char *text, uint32_t id, alarm_event_t *out)` (canonical event text; single shared core with the file saver/loader; `ALARM_EVENT_TEXT_BYTES` render cap)
- `bool pim_payload_bump_mtime(char *buf, size_t cap, time_t now)` (in-place `mtime=` bump for uid-carrying payloads; CSV/plain pass through byte-identical)
- `void shell_execute_imu_command(int argc, char **argv)` (`imu`)
- `void shell_execute_rgb_command(int argc, char **argv)` now accepts `rgb <1|2> ...`
- `void shell_command_shutdown(int argc, char **argv)` (`shutdown` / `poweroff`)
- `bool (*physical_keyboard_present)(void)` in `shell_command_ops_t`: USB HID **or**
  connected Bluetooth HID **or** the Tab5 keyboard; drives OSK auto-hide.
- `header_status_wifi_tone()` maps the unknown-RSSI sentinel to the connected
  tone (pure, unit-tested).
---

## Library component APIs (rss / json / zip / archive / cas / chat / epub / math_disp)

Each of these is a leaf-ish library under `components/`, reached through
`components/command/`'s verb files; the verb bodies live with the command
module, the logic with the library.

### components/rss (`rss.h`)

- `esp_err_t rss_parse(const char *data, size_t len, rss_feed_t *feed)` — RSS 2.0
  and Atom 1.0 (Expat) and JSON Feed (`components/json`), auto-detected. On
  `ESP_OK` the feed owns an item array released with `rss_feed_free()`.
- `void rss_feed_free(rss_feed_t *feed)` — releases the item array and zeroes.
- `const char *rss_format_name(rss_format_t format)`.
- `esp_err_t rss_fetch(const char *url, const rss_subscription_t *sub, rss_feed_t *feed, char *etag_out, size_t etag_out_size, char *last_modified_out, size_t lm_out_size)`
  — conditional GET plus Basic/Bearer auth through `networking_http_get_ex()`.
  Returns `RSS_ERR_NOT_MODIFIED` for HTTP 304.

### components/json (`json.h`)

- `bool json_validate_text(...)`, `size_t json_pretty_text(...)`.
- `bool json_walk(const char *text, size_t len, json_visit_fn visit, void *ctx, char *err, size_t err_size)`
  — every scalar in document order with its dotted path (`items.0.title`).
- `size_t json_unescape_span(const char *src, size_t len, char *out, size_t out_size)`.

### components/zip (`zip.h`)

- `zip_open` / `zip_close` / `zip_get_count` / `zip_get_entry` / `zip_find_entry`
  / `zip_extract_entry` / `zip_extract_all` / `zip_list`, plus the pure header
  parsers `zip_parse_local_header` / `zip_parse_central_dir` / `zip_parse_eocd`
  and `zip_path_safe`. The reader is read-only.

### components/archive (`archive.h`)

- `archive_create` / `archive_extract` / `archive_list` / `archive_verify`
  (USTAR `.p4a`); the ZIP branches delegate to `components/zip`.

### components/cas (`cas.h`)

- `cas_expr_new` / `cas_expr_free` / `cas_expr_clear`, `cas_parse`,
  `cas_simplify` / `cas_expand` / `cas_factor`, `cas_diff` / `cas_integrate` /
  `cas_solve` / `cas_series`, `cas_eval_num` / `cas_eval_at`,
  `cas_get_node_at_cursor`, `cas_to_string`.

### components/networking (additive)

- `esp_err_t networking_http_get_ex(const char *url, const networking_http_header_t *headers, size_t header_count, const char *auth_user, const char *auth_pass, const char *bearer_token, networking_http_result_t *result)`
  — GET with custom request headers, Basic/Bearer auth, and 304-as-success.
  `networking_http_get()` and `networking_http_request()` keep their signatures.


---

# Source: documentation.md

# P4MiniShell Technical Documentation

This is the technical reference for how P4MiniShell is built: the module
layout, the boot sequence, the data flow, and the rules each subsystem
follows. It is aimed at developers extending or porting the firmware.

If you are new, start with [`readme.md`](readme.md) (what it is and how to run
it) and [`tutorial_getting_started.md`](tutorial_getting_started.md). To add
code, see [`SDK.md`](SDK.md); for the command surface, see
[`command.md`](command.md); for the API, see [`API.md`](API.md); for the
working rules, see [`ai-context.md`](ai-context.md).

- **Version:** v1.7.0 · **Target:** ESP32-P4 + ESP32-C6 · **ESP-IDF:** v5.5.6
- **UI:** LVGL 9.6.0~1 / esp_lvgl_port 2.9.0, JD9165 1024x600 + GT911 touch
- **License:** MIT (see [`licence.md`](licence.md))

## System overview

P4MiniShell is a layered embedded application: one process, one LVGL UI, and a
single command pipeline connect everything.

1. `app_main()` (`main/main.c`) runs `shell_init()` and `command_init()` first
   (the 28 KiB command worker needs one contiguous internal-RAM block), then
   `display_init()`, the window manager and shell UI, and finally the background
   subsystems (boot script, networking, USB, clock).
2. The SD card mounts first; the boot script (`CONFIG.SYS` / `AUTOEXEC.BAT`)
   runs before the ESP-Hosted C6 transport starts, because the card and the C6
   share the SDMMC host and its DMA-capable internal buffers.
3. The shell owns the transcript (an LVGL span group) and the input line. The
   UART console and the on-screen/USB keyboards all feed the same pipeline.
4. Commands run on a dedicated worker task. The pipeline handles quoting,
   variable expansion, redirection, pipes, and chaining before dispatch.
5. Subsystems push state to the header/LED/notification surfaces; the header's
   adaptive timer resamples telemetry off the LVGL task.

The dependency direction is strictly one way; the only upward dependencies are
inverted through small function tables (see [Layering](#layering) below).

## Module map

```
main/main.c                     App entry point, LVGL event callbacks, UI construction, host bridges
p4minishell_config.h/.yaml      Centralized tunables (C source of truth + documentation)
boards/<name>/board_config.h/.yaml  Board profile: pins, display timing (jc1060p470c + m5stack_tab5)
components/ansi/                ANSI/VT SGR processing, 16-colour palette, format builder, semantic palette
components/display/             Display manager (rotation, resolution, refresh, brightness, power)
components/windows/             Window manager (screen layout, dynamic scaling, styling, surface modes)
components/keyboard/            Keyboard manager (LVGL keyboard, modes, capabilities, external input)
components/shell/               Shell core (transcript, history, debug log, UART console, input line, sysinfo)
components/storage/             SD sessions, path resolution, FATFS conversion, cwd, DOS file/volume commands
  storage_nav.c / storage_files.c / storage_disk.c / storage_text.c / storage_fam.c
  storage_ini.c                 Shared INI/settings + temp-file core
  storage_csv.c                 RFC-4180-subset CSV parser (shared by `csv` and `export`)
  trash.c                       Recycle bin
components/batch/               Batch engine (labels, for/for /f, pipes, env, PATH, aliases, binds)
  batch_expr.c / calc.c         Integer-expression evaluator + floating-point calculator
components/boot/                CONFIG.SYS parser + AUTOEXEC.BAT runner + default-file generation
components/browser/             Browser memory caches: PSRAM image cache + rendered-page back/forward cache
components/command/             Command dispatch, worker task, pipeline, and the split *_commands.c verb files (incl. download_commands.c)
components/applib/              Native-app runtime library (transcript stdout, memory, time, input, state, ABI)
components/modal/               Shared modal runtime + ready-made surfaces (dialog/list/ask/browse/view/hexview/image/form, plus mpick/mprog/mformx/mstack sessions)
components/editor/              `edit` editor: byte-preserving document model + LVGL surface + focus/spell/templates
components/tui/                 TUI 80x25 cell buffer + draw primitives + tui_flush; tui_frame.h (one double-buffered renderer/dirty-rect/sampler) + tui_widgets.h (focus/layout/scroll/route)
components/gfx/                 RGB565 raster core + BMP parse/decode/scale + 8x8 font + plot viewport + AA/gradient/atlas/composite toolkit
components/imgdec/              PNG (LodePNG) + JPEG (TJpgDec) decode to scaled RGB565
components/filetype/            Central extension -> kind registry
components/markdown/            CommonMark-subset renderer (ANSI) + HTML serializer + print paginator + HTML reader + unified DOM renderer (TUI/ANSI) + css_color.c (the one CSS RGBA parser)
components/jsengine/            QuickJS engine + DOM/FS/shell bindings + Canvas 2D RGBA rasterizer (js_canvas) + HID-free HTML5 subset glue
components/mcp/                 MCP (Model Context Protocol) JSON-RPC client (networking + json)
components/nativepay/           Pure signed-envelope verifier (canonical bytes, CRC, SHA-256, hook-based ECDSA)
components/nativeexec/          The ONE fixed-ABI native payload loader (inspect/plan/launch, no ELF/MMU/second dispatcher)
components/font/                Font registry (roles/sizes/fallbacks), SD TTF loader, CJK attach, themes,
                                emoji_core.c (retro DOS map) + the LVGL glyph-remap fallback link
components/emoji/               Third-party EMOJI/ packs: INI index, shared image decode, PSRAM cell/LVGL-glyph caches
components/imagefile/           The one in-memory BMP/PNG/JPEG -> scaled RGB565 decoder (gfx BMP + imgdec PNG/JPEG)
components/db/                  Palm-OS-style SD record store (sd:/DBS/<name>.DB)
components/alarm/               SD alarm store + single background checker (sd:/ALARMS)
components/pim/                 Single vCard/iCalendar codecs + sync identity/newer-wins merge (pim_doc/parse/store/vcard/ical)
components/audio/               ES8311 codec path + background tone/WAV playback engine + mic diagnostics
components/clock/               Time/SNTP/timezone services + date/time/timezone/sntp + named timers
components/header/              Fixed top status bar (layout/status/notify/refresh pure helpers + widgets)
components/led/                 Status LED driver + auto status/event engine (WS2812 or the Tab5 keyboard's two LEDs)
components/tab5kbd/             M5Stack Tab5Keyboard: HID input + two RGB LEDs (expansion I2C)
components/power_monitor/       Tab5 INA226 pack gauge (read-only measurement + charge classification)
components/imu/                 BMI270 accel/gyro (vendored Bosch driver) + orientation/auto-rotate
components/camera/              M5Stack Tab5 MIPI-CSI camera via esp_video (BMP still capture)
components/imagefmt/            Shared BMP header writer + RGB565->BGR24 (screenshot/gfx/camera)
components/networking/          Sole owner of ESP-Hosted + esp_wifi_remote, BLE, HTTP client/server, netdiag, persistent MQTT event service (netsvc + pure mqtt_codec)
components/usb/                 USB host (MSC storage at /usb0 + HID keyboard/mouse + lazy CDC-ACM serial)
components/c6ota/               ESP32-C6 firmware OTA via ESP-Hosted SDIO
components/json/                The ONE JSON reader: validate / pretty / json_walk (dotted-path visitor) / escape decode
components/zip/                 The ONE ZIP reader: open/close/get_entry/find_entry/extract/list + pure header parsers
components/archive/             USTAR (.p4a) + ZIP (.zip) create/list/extract/verify; delegates ZIP to components/zip
components/cas/                  Exact-rational CAS core (parse/simplify/expand/factor/diff/integrate/solve/series), no GPL giac
components/chat/                Board-to-board chat transport: SoftAP host + bounded HTTP server + singleton host API
components/epub/                EPUB reader: ZIP-based archives, OPF/NCX/nav (Expat) parsing, HTML-to-ANSI chapters
components/math_disp/           Natural-display math: parse/edit/layout/render + serialize+evaluate via calc
components/rss/                 RSS 2.0 / Atom 1.0 / JSON Feed reader: rss_parse + rss_fetch (conditional GET + auth), sd:/RSS subscription store + read state, OPML exchange, background poller
samples/whoami/               Sample native app component (`whoami`, applib-only)
coprocessor/esp32c6_slave/      ESP32-C6 hosted slave firmware project
```

The command module's verb bodies live in focused files under
`components/command/` (`tui_commands.c`, `gfx_commands.c`, `image_commands.c`,
`plot_commands.c`, `serial_commands.c`, `periph_commands.c`,
`power_commands.c`, `audio_commands.c`, `font_commands.c`, `md_commands.c`,
`json_commands.c`, `asset_commands.c`, `pkg_commands.c`, `store_commands.c`,
`download_commands.c`, `db_commands.c`,
`alarm_commands.c`, `config_cmd.c`, `gfind_commands.c`, `csv_commands.c`,
`export_commands.c`, `import_commands.c`, `pim_commands.c`,
`sync_commands.c`, `netsvc_commands.c`,
`edit_record_commands.c`, `crypt_commands.c`, `userial_commands.c`,
`security_commands.c`, `header_commands.c`, `ui_commands.c`,
`imu_commands.c`, `screen_commands.c`, plus the pure `gfx_surface_rotate_cw()`
in `components/gfx/gfx.c` behind `gfx blitmany /r:`).

`netsvc` (`components/networking/netsvc.c`, pure codec `mqtt_codec.c`) is the
persistent event service: one lazy task owns a single MQTT session over a
pluggable transport (plain TCP, or TLS via `esp_tls` when the NET profile
selects it with `net tls on`), publishes journal-first through the SD
outbox, merges `$pim/...` arrivals
through `components/pim/`, and delivers to batch only through the registered
`netsvc_host_ops_t` async hook (the `/onmsg` line). Batch drives it with the
`net` verbs (`netsvc_commands.c`); native apps use `applib_msg.h`. `sync`
(`sync_commands.c`) is the read-only USB-sync handshake (`sync.*` snapshot).

`crypt` (`crypt_commands.c`) streams files in 512-byte chunks: hardware
esp-aes over small cache-aligned DMA buffers, with a self-contained software
AES-256-GCM fallback (`components/swgcm/`) in the identical envelope format —
no suite skip (bugs.md F23, fixed in v1.2.1).

## Rendering: colour, alpha and emoji (v1.4.3)

Three rules keep the visual surfaces consistent; each has exactly one
implementation.

**The visual direction they serve (in progress).** Screens target a modern take
on retro MS-DOS: an 80x25 CP437 cell grid, box-drawn panels, the DOS/CGA
palette, a chunky bitmap cell font, status bars and keyboard menus. The goal is
information density and smooth keyboard/touch interaction, not web-style cards
or gradients. This is a discipline on top of the shipped engines — the one cell
renderer/sampler, one CSS colour parser/DOS palette, one cell font and one
input/event path — with no second UI toolkit. The 19 webapp fixtures under
`tools/host/fixtures/webapp/` are rendered through that same DOM/CSS/JS engine;
twelve of them are committed as 1024x600 host proofs in `screenshots/web/` with
byte-identical copies in `docs/assets/web/` (`portal`, `dashboard`, `article`,
`form`, `docs_article`, `news_list`, `search_results`, `product_detail`,
`login_form`, `status_dashboard`, `blog_thread`, `wiki_esp32`); the feature and
form detail proofs (`docs/assets/web-features.png`, `docs/assets/webapp-forms.png`)
use the same DOS presentation. All are 1024x600
host proofs with a `HOST PROOF - NOT A DEVICE CAPTURE` footer, checked by
`tools/visual_proof_gate.py --check` (red canaries via `--self-test`) — a
board-free pre-gate, never hardware sign-off (`harness.md` §0/§2.2).

**One colour parser.** `components/markdown/css_color.c` parses every colour
string the firmware understands (`#rgb`, `#rgba`, `#rrggbb`, `#rrggbbaa`,
`rgb()`/`rgba()` with numbers or percentages, `transparent`, basic named
colours) into `css_rgba_t`. HTML, the Canvas 2D context (`js_canvas_rgba_t`
is an alias of `css_rgba_t`) and the TUI all call it. The classic CGA/DOS
16-colour table and the nearest-colour search live in
`ansi_cga_color()`/`ansi_cga_nearest()`; `tui_dos_color_rgb()` delegates, so
a cell colour, a `gfx` pixel and a CSS colour quantise identically.

**One alpha model.** A DOM node carries `fg_alpha`, `bg_alpha` and
`opacity`; the cascade multiplies `opacity` down the subtree and
`inherit_styles()` copies the colour alpha with the colour. `dom_render`
threads the result through its sinks:

- text: a cell holds one opaque DOS colour, so translucent text is
  composited **once** over the effective background (`css_color_blend` +
  `ansi_cga_nearest`) before the cell/ANSI sink sees it. TUI cells and ANSI
  output therefore agree on what `rgba()` text looks like.
- backgrounds: a CSS block background is a real LVGL rectangle behind the
  cell label; its alpha becomes `bg_opa` (`tui_page_bg_rect(..., alpha)`).
  `transparent` (alpha 0) draws no rectangle, so the page/surface behind
  shows through. The default is opaque.
- modals: `modal_surf_set_alpha(panel, scrim)` is the single runtime setting.
  `launch` applies an app's APPINFO `alpha=`/`scrim=` for its lifetime (the
  TUI surface uses `tui_set_background_alpha()`), then restores 255/0.

**One emoji core.** `components/font/emoji_core.c` answers "is this emoji?"
and "which retro DOS/CP437 glyph stands in?" with a curated table plus
deterministic range defaults. Two adapters consume it:

- TUI/HTML: `tui_print_at()` and the browser's `dom_render` hooks blit an
  optional pack image (`components/emoji/`, decoded by `imgdec` and sampled
  by the one cell-ramp sampler shared with `draw img`) or emit the retro
  glyph. Zero-width modifiers (ZWJ, VS16, skin tones) are consumed.
- LVGL: `font_get()` inserts a glyph-remapping font link between the role's
  primary font and the FontAwesome fallback. With a pack installed the link
  returns an RGB565 `lv_image_dsc_t` from the pack's PSRAM cache (drawn by
  LVGL's own image path, no filesystem driver, no second decoder). Without a
  pack it substitutes the retro map's CP437 stand-in, which the LVGL chrome can
  only draw if the TUI font covers that codepoint - verified in v1.4.3 as a
  solid/empty box for some symbols (e.g. U+2605 in the transcript) while the
  TUI page draws a real star. App titles therefore stay ASCII in transcripts
  and lists; emoji in a `draw box` header, the browser page or a pack-backed
  glyph render correctly. `command_init()` wires the pack lookup in through
  `font_set_emoji_image_source()` because font cannot require storage (the
  upward-inversion rule).

Limits are deliberate and documented: single codepoints only (ZWJ
sequences, flags and skin tones fall back to their components). A malformed
or missing pack is not an error.

**Page interaction (v1.4.3).** The browser/TUI page is a cell grid, so LVGL
text selection does not apply. One transparent overlay over the grid captures
pointer input and implements the page gestures: vertical drag and the wheel
scroll the page (one row per cell), long-press then drag selects a cell range
(highlight rectangles over the glyphs), and a tap inside the selection copies
it to the shell clipboard (`tui copy` / `tui select clear` are the script
equivalents). The editor keeps its own drag/keyboard selection. The web budget
is 2 MB per page and 2000 page rows in PSRAM. Images are never dropped for
being large: BMP/PNG/JPEG all render as cell art, and a CSS `background-image`
is tiled behind the text (coalesced into a few rectangles, so a solid or banded
backdrop covers the whole page).

**Text selection everywhere (v1.4.3).** Selection is one shared core
(`components/selection`): a drag range (anchor cell + focus cell), a
copy-from-provider step that asks the surface for one cell of its own text (so
no surface keeps a second copy), one clipboard commit sink installed by the
shell (`shell_clipboard_set` + the "selection copied" notice), and the
highlight paints. The gesture is the same everywhere - long press arms the
range, dragging extends it, a tap inside copies, a tap outside clears - and the
serial equivalent is `ui selection copy|clear` (claimed while a modal owns the
screen, like `ui tap`).

Granularity follows each surface's text model:

- the TUI/browser page selects a cell range of its grid (highlight rectangles
  over the glyphs) - unchanged behaviour, now on the shared core;
- the transcript scrollback selects whole visible rows (its rows are laid out
  by LVGL word wrapping, so a character inside a wrapped row has no stable
  address without a second text model); the text comes from the same row table
  the renderer draws, ANSI-stripped on demand;
- the `view` / `hexview` pagers select an exact character range: the touch
  point resolves through LVGL's own label metrics, so the copy and the
  highlight are character-accurate even for the proportional reading font;
- `browse` rows select their entry name (a list has rows, not columns).

The editor keeps its own drag/keyboard selection.

## v1.6 additive seams and ADRs

All v1.6 work extends existing engines; nothing is replaced and no second
implementation is introduced. The architecture records three new decisions
([`architecture.md`](architecture.md) ADR-15..17):

- **One native loader path (ADR-15).** `components/nativepay` is a pure
  verifier over the ABI §4.1 canonical bytes (corrected in v1.6);
  `components/nativeexec` is the only component that maps and calls a verified
  payload. `components/command/native_commands.c` installs the single `p4sign`
  key plus the crypto/API/map hooks, and the `native` verb and `natrun` app are
  two front doors over one run core. No ELF parser, relocator, MMU claim,
  second dispatcher or second key store; only a `.bat` shim launches a payload.
- **One renderer (ADR-16).** The gfx toolkit adds AA/gradient/atlas/composite
  primitives to the one RGB565 raster core; `tui_frame.h` owns the one
  double-buffered cell renderer, dirty-rect diff and image sampler, and
  `tui_widgets.h` adds focus/layout/scroll/route over the existing pane/modal
  state; HTML5/CSS/JS (forms, semantics, grid, colspan, CSS units/selectors/
  gradients/opacity, JS timers/events/console, canvas gradients/shadows) stays
  in the one DOM/CSS/canvas engine. `webapp` and `draw run`/`sprite` are
  facades. Host render gates compile those same production files.
- **One event model (ADR-17).** Key chords, taps, focus, modal sessions, batch
  `trap /on` and webapp `event`/`tick` all reuse the modal chord resolver,
  hotspot table, workspace event queue and pending-goto slot. No private input
  loop, mode stack or notification loop.

Host-only backends are test-only (`test/host/`, `tools/host/`) and report honest
"unavailable" verdicts; a host gate pass is never hardware sign-off
([`harness.md`](harness.md) §0/§2.2).

## Expanded subsystems (v1.7.0)

Every new facade is a thin batch-callable front door over the ONE component that
already owns the capability. Nothing below adds a second driver, decoder,
renderer, raster path, dispatcher or settings core — that would violate ADR-4
and the Hard Rules in [`ai-context.md`](ai-context.md). Where a pure core needs
board state it calls an accessor the owner already exports; a subsystem that
cannot answer reports `unavailable` rather than inventing a value.

| Facade | Source | Delegates to the ONE existing owner |
|--------|--------|-------------------------------------|
| `os pm\|drv\|io\|fs\|disk\|net\|mem\|sec\|ver\|pwr [/b]` | `components/command/os_commands.c` | FreeRTOS task list, batch start pool, `board_caps`/GPIO table, USB/SD/serial/input, `storage` capacity, `p4heap`/`heap_caps`, `pkg`/security trust. Read-only; `unavailable` + ERRORLEVEL 1; `/b` machine rows. |
| Power / sleep | `components/command/power_commands.c`, `config_cmd.c` | The existing power/sleep arming in `power_commands.c`, the header idle tick and `display_set_power_state()`. Stale deepsleep timer disabled, wake-source leakage cleared, `DISPLAY_TIMEOUT` 64-bit-clamped before narrowing; pure `shell_power_clamp_idle_seconds`. |
| `audio mix\|sfx\|seq\|env\|gain\|meter` | `components/audio/audio_engine.c`, `components/command/audioengine_commands.c` | One codec + one playback task in `components/audio/`; Q16 mixer, ADSR, sequencer, SFX bus and ducking produce deterministic offline PCM. Legacy `beep`/`tone`/`wavplay` still ride the same owner. BMDS ideas re-expressed, no code copied (`licence.md`). |
| `video play\|status\|stop`, `epub …`, `archive …` | `components/video/**`, `components/epub/**`, `components/archive/**` | ONE `imagefile` decoder and ONE TUI sampler for video frames; pure EPUB nav/TOC core over the existing ZIP/HTML readers; one USTAR/CRC core with machine rows. No second decoder, player or archive format. |
| `gfx3d …` | `components/gfx3d/**`, `components/command/engine3d_commands.c` | Q16 math (BMDS ideas, no copied code) and every pixel through the ONE `gfx_surface` raster path and the one DOS palette — the same surface the rest of `gfx` uses. |
| `reg [/b] …` | `components/command/reg_commands.c` | The one `storage_ini.c` `KEY=VALUE` core and its atomic temp+rename write path; `/b` uncoloured rows. |
| `lib [/b] …` | `components/command/lib_commands.c` | Shared batch/applib routines from `sd:/APPS/LIBS.INI` through the existing `call <file.bat>::<routine>` library-call path — **not** native dynamic linking, no `dlopen`. |
| `try :catch` / `finally :cleanup` | `components/batch/**` | The one trap scope stack with LIFO unwind and preserved ERRORLEVEL; no second exception dispatcher. |
| `browser <url>`, `browser live`, `browser form`, `browser vga` | `components/command/browser_commands.c`, `components/command/browser_verdict.h` | The ONE DOM/CSS/JS engine and ONE `networking` HTTP path; the post-redirect URL is the render base, a MIME/charset gate + bounded error pages make a failed fetch honest, and the pure verdict header emits exactly 12 `browser.open.*` lines. `browser live` is the named `P4_WIFI_LIVE` board opt-in; `browser vga` uses the one indexed quantiser. |
| `gfx vga`, `draw vga`, `image /vga`, `video /vga`, `gfx3d vga`, `browser vga` | `components/gfx/gfx.c` (`gfx_vga_*`), `components/command/{gfx,tui,image,video,engine3d}_commands.c`, `components/modal/modal_surf.c`, `vga_adapter.h` | ONE 320x200 8bpp VRAM plane + ONE 256-entry palette (CGA 0-15, then the existing cube/gray ramp) inside the ONE `gfx_surface` raster path; the same `gfx_vga_blit_rgb565` quantiser serves every surface. No second rasterizer, palette or decoder. |
| `pim contact\|task\|today\|init` | `components/command/pim_commands.c`, `components/pim/` | The one PIM store and vCard/iCalendar codecs; `pim today` merges alarm/cal/tasks/notes into one DOS panel. No second store. |
| `csv … /eval`, SHEET/CALC | `components/storage/storage_csv.c`, `components/batch/calc.c`, `components/command/csv_commands.c` | The ONE CSV parser and the ONE `calc` evaluator; A1 refs and bounded recalculation with `#CYCLE!`/`#VALUE!` cells, no second spreadsheet engine. |
| QuickJS host (`host_js`) + firmware JS | `components/jsengine/`, `tools/host_js_gate.py` | The ONE QuickJS engine; the host tier runs real inline scripts/click handlers/timers/canvas in CI, and the firmware gains repeating `setInterval`, one Promise `fetch`, single-fire document listeners and the missing Canvas 2D methods. No second JS runtime. |
| `mcp …`, power/sleep extensions, USB MSC host | `components/mcp/`, `components/command/power_commands.c`, `components/usb/` | MCP sends one Bearer header through the existing networking caller-header seam; power/USB use the existing power arming and USB host state model. Physical USB attach is an explicit SKIP, never a fake PASS. |
| CAS/ZIP/math stub cleanup | `components/cas/`, `components/zip/`, `components/math_disp/` | Bounded series + linear solving, a real ZIP writer through the ONE zip core, all ANSI math render node kinds, and an honest "not implemented" LVGL math path. No second implementation. |
| `download <url> <path> [/resume] [/progress]` | `components/command/download_commands.c` | The ONE `networking_http_get_stream_ex` client and the ONE guarded SD session; `/resume` sends a `Range:` header and appends. No second downloader. |
| PIM hub, SHEET, CALC, GFXTOOL apps | `apps/**`, [`docs/apps.md`](docs/apps.md) | Batch-first reference apps over the existing `csv`/`calc`/`pim`/`gfx`/`modal` surfaces; additive `[M-RICH-*]` markers, no new runtime. |

**Batch / SD-app compatibility contract.** All of the above are ordinary verbs:
they set an ERRORLEVEL (0 success / 1 unavailable or not found / 2 usage) so
`if errorlevel`, `&&`/`||` and `trap` work unchanged, and every `/b` form emits
uncoloured machine rows suitable for `for /f`, pipes and redirect. SD-app
conventions are unchanged: apps keep their data beside the shim via
`%APPDRIVE%`/`%APPROOT%`, `launch` reads `APPINFO` from SD or USB, and the
batch library-call and INI cores stay on the guarded SD session. The facades
are registered through the same `shell_command_ops_t` /
`batch_command_ops_t` inversion as every other command family, so the shell and
batch engines never include the command layer. Their gates compile or drive the
shipped code and are board-free pre-gates only — hardware sign-off on the two
boards is still pending (`harness.md` §0/§2.2).

## Configuration system

All tunable values are centralized in `p4minishell_config.h`, organized by
subsystem with `P4_CONFIG_`-prefixed macros. The companion
`p4minishell_config.yaml` documents every value with type, description, and
range. Backward-compatible `SHELL_*`, `NETWORKING_*`, `BLUETOOTH_*`,
`HEADER_*`, `C6OTA_*`, and `USB_*` aliases are defined in each source file that
needs them.

Three configuration sources exist, each with a distinct role:

- `p4minishell_config.h` - C-level tunable values (buffer sizes, limits, colours, stack sizes)
- `board_config.h` - hardware pin assignments and display timing (from the
  active `boards/<name>/board_config.yaml` profile; default
  `boards/jc1060p470c/`, also `boards/m5stack_tab5/`)
- `sdkconfig` - ESP-IDF build configuration (Kconfig-driven)

## Architecture

### Layering

Component dependencies flow strictly one way:

```
main  ->  command  ->  batch  ->  storage  ->  shell  ->  ansi, display, windows, header, keyboard, clock
```

Two registration tables invert the only upward dependencies:

- `shell.c` needs a few services that the command layer owns (command dispatch, current working
  directory, speaker volume, SD mount state, battery telemetry). Rather than creating a
  dependency cycle, `command_init()` registers a `shell_command_ops_t` function table with
  `shell_register_command_ops()`. The `get_cwd` and `sd_is_mounted` hooks point at the
  `components/storage/` implementations; the shell core never learns that.
- `batch.c` needs the full command pipeline for every nested line it runs (`if` bodies, `for`
  bodies, pipe stages, batch file lines) so those inherit variable expansion and output
  redirection. `command_init()` registers a `batch_command_ops_t` table with
  `batch_register_command_ops()`.

Both mirror the `networking_host_ops_t` pattern used by `components/networking`. Every hook is
NULL-checked, so the shell and the batch engine degrade gracefully if used before
`command_init()` runs.

**External-module accessors.** `shell.c` also needs state from the networking, Bluetooth, USB,
and C6 OTA modules (for the header status refresh and the `debug` command). Rather than including
those modules' headers — which would make the shell core depend on every subsystem — the shell
reads that state through function pointers in `shell_command_ops_t`. The accessors
(`wifi_is_connected`, `wifi_get_rssi`, `wifi_state_string`, `append_sysinfo_summary`,
`bluetooth_is_enabled`, `bluetooth_is_connected`, `usb_is_connected`, `usb_is_keyboard_attached`,
`bg_jobs_running`, `usb_key_to_ascii`, `c6ota_is_pending`, `c6ota_is_busy`,
`pm_notify_activity`, `pm_ms_until_idle_off`) are all registered by `command_init()`.
Every hook is NULL-checked before use, so a missing module simply skips that status line.

### Application Layer (main/main.c)

Intentionally thin (~400 lines). It owns only:

- **Boot sequencing**: `shell_init()`, `command_init()`, `display_init()`, UART console,
  UI construction, then the c6ota, networking, usb, and clock modules
- **LVGL event callbacks**: transcript focus, input line (submit, prompt repair, history keys),
  history buttons, and on-screen keyboard events
- **UI construction**: `shell_build_ui()`, also registered with the display manager as the
  rotation rebuild callback
- **Header refresh timer**: an LVGL timer that calls `shell_header_status_refresh()`
- **Host bridge callbacks**: the `c6ota_host_*` and `usb_host_*` symbols those components
  declare `extern`; ESP-IDF requires them to be defined in the app component

It contains no command implementations, no shell state, and no forward declarations for
local functions.

### Shell Core (components/shell)

Owns the shell's runtime surface and output plumbing:

**File layout.** The component is five translation units, split so the pure
logic can run without a board (`harness.md` §2.2):

- `shell.c` — the view and console: LVGL transcript label, click regions,
  scroll, the USB-Serial/JTAG bridge, the input line, recall, the debug
  command and the system-info verbs.
- `shell_core.c` — hardware-free state: text helpers and the quote/escape
  statement scanner, the command-history store/search (with password masking),
  the abort/busy flags and the help registry.
- `shell_transcript.c` — the transcript model: scrollback buffers, ANSI text
  assembly, output-redirection capture and the RAM clipboard. It reaches the
  view only through the optional `shell_transcript_sink_t` that `shell.c`
  registers in `shell_init()`; with no sink it runs text-only.
- `shell_print.c` — the semantic print helpers. They are hardware-free because
  they end in the model's `shell_transcript_append_ansi()`.
- `shell_log.c` — the debug-log ring, the warning counter and
  `shell_record_{error,warning,info}f`. It schedules transcript output through
  the model's optional `on_schedule` sink, so it needs no LVGL either.

Objects crossing a seam are defined once and declared in
`shell_core_internal.h` / `shell_transcript_internal.h`; neither internal
header is part of the public API (`shell.h` is unchanged).

- **Transcript system**: Scrollable LVGL span group backed by a 65536-byte ANSI buffer
  (`P4_CONFIG_TRANSCRIPT_BYTES`, PSRAM) with overflow protection. Appends track the buffer length
  (`s_transcript_len`/`s_transcript_ansi_len`) and a scrollback **epoch** (bumped whenever the
  buffer head moves: reset/trim/truncation), so no `strlen` scan is needed per line and the
  render detects truncation in O(1); the
  memory-pressure guard trims the oldest scrollback (keeping the newest three quarters) and a
  `[history truncated]` / `[history trimmed under memory pressure]` marker is inserted. New output
  auto-follows the view only while it is
  near the bottom (`P4_CONFIG_TRANSCRIPT_SCROLL_FOLLOW_PX`); submitting a command forces a
  jump to the newest output so the user always sees the result of what they ran.
- **Transcript render pump** (bugs.md F26): the command worker stages the raw ANSI text plus the
  epoch into the window manager's PSRAM buffer under a dedicated **staging mutex** (lock order
  PORT outer, STAGE inner) and wakes the LVGL task; the widget work — incremental span parse,
  height sizing, one layout pass, follow-scroll — runs on the LVGL task from a coalescing
  apply timer (`P4_CONFIG_TRANSCRIPT_APPLY_TICK_MS`). The append path never takes the LVGL port
  lock, so a long render cannot stall command execution. Explicit synchronization points
  (screenshot, key waits, visible-again repaint — via `shell_transcript_flush_now()`) run
  `windows_transcript_sync_apply()` under the port lock and
  see a current screen. Hidden-state checks (`windows_transcript_is_hidden()`) read a shadow
  flag maintained by `windows_shell_spans_set_hidden()`, never raw LVGL object state.
- **Memory-pressure auto-trim**: the LVGL span objects that render the scrollback carry
  per-span overhead in the internal (DMA-capable) heap, which is shared with the WiFi/SDIO
  transport. When free internal RAM drops below
  `P4_CONFIG_TRANSCRIPT_INTERNAL_TRIM_BYTES` (4096 in v0.35.1, trim keeps 1/4 and guards trim-below-10KB), `shell_transcript_guard_internal()` (called at
  every command start and before every append, under the LVGL port lock) drops the oldest
  portion of the scrollback and frees its spans synchronously, so a tiny stdio allocation can
  never abort the board mid-command (see bugs.md M6, M19).
- **Async transcript buffer**: Thread-safe 512-byte staging buffer for background-task output (1024→512 in v0.35.1),
  flushed via `lv_async_call`. Oldest bytes are dropped first when full, so the newest module
  output always reaches the user. The buffer is drained into a heap copy (never a line-sized
  stack buffer — it can be 2 KB) before the LVGL append so no LVGL work runs inside a critical
  section. Before the UI exists (`windows_get_transcript()` is NULL — unit tests, early boot)
  the flush runs synchronously instead of through `lv_async_call`, so an uninitialized LVGL
  heap is never touched.
- **ANSI output**: `shell_transcript_append_ansi()` strips escape sequences for the LVGL
  textarea and forwards the raw sequences to the serial console for native rendering
- **Semantic print helpers**: `shell_print_heading()`, `shell_print_field()`,
  `shell_print_field_num()`, `shell_print_ok()`, `shell_print_error()`,
  `shell_print_warning()`, `shell_print_muted()`, and `shell_print_usage()` wrap the ANSI
  append with the palette from `components/ansi/ansi_palette.h`. Each emits its own reset and
  newline, so a command never has to think about colour. They render the caller's text with
  real `vsnprintf` before wrapping, so a value containing '@' cannot be misread as a specifier.
- **Command history**: heap-backed recall buffer (`P4_CONFIG_COMMAND_HISTORY_DEPTH`, capped at
  `P4_CONFIG_HISTORY_TOTAL_BYTES`) with password masking for `wifi connect`, Up/Down recall, and
  the `history` command for SD save/load (`P4_CONFIG_HISTORY_PROFILE`).
  Masking is applied both at the caller (`shell_command_should_store_history()`) and inside
  `shell_store_command_history()` so no path can persist a password.
- **Serial console bridge**: stdin/stdout routed through the same shell path as the touch UI,
  with LVGL locking and a submission mutex
- **Input line**: Owns the prompt-prefix contract — `shell_input_line_set_text()`,
  `shell_input_line_reset()`, `shell_extract_input_text()`,
  `shell_input_line_repair_prompt()` (which restores the prompt after a keyboard backspace
  deletes into it), and `shell_input_line_paste()`. The line and the whole command pipeline
  accept up to `P4_CONFIG_COMMAND_BYTES` (4096); every command-sized transient buffer is
  heap-allocated so the worker/UART/LVGL stacks stay small. USB Tab runs completion through the
  `shell_command_ops_t.complete_line` hook (help-table commands/aliases/apps, usage-derived
  subcommands/flags, and SD paths, `P4_CONFIG_COMPLETION_MAX_MATCHES` cap); the inline ghost
  suffix uses the SD-free `ghost_line` hook (`P4_CONFIG_COMPLETION_GHOST`).
- **Debug log**: 5-entry circular buffer surfaced via the `debug` command. Errors are also
  echoed to the transcript so on-screen users see failures without running `debug`.
- **RAM clipboard** (`clip` / `paste`): a shell-core clipboard (`P4_CONFIG_CLIPBOARD_BYTES`)
  holding text (copied transcript lines via `shell_clipboard_copy_transcript`, literal text via
  `clip <text>`, or a text file via `clip read`), or a file reference (`clip file`) that
  `paste <dest>` copies. `paste` injects the clipboard into the input line at the cursor via
  `shell_input_line_paste()` (`lv_textarea_add_text`). The commands live in
  `components/command/` and call the `shell.h` clipboard API; all are batch-safe,
  redirectable, and set an ERRORLEVEL.
- **Interactive keypress queue**: `shell_key_wait_begin()` / `shell_wait_for_key()` /
  `shell_key_wait_end()` let `pause`, `choice`, and `more` block on a real keystroke. All three
  input sources (UART console reader, USB HID bridge, LVGL on-screen keyboard) feed the queue
  through `shell_key_wait_submit()`, and every source suppresses command-line handling while a
  wait is active so an answer is never dispatched as a command. Waits are bounded by
  `P4_CONFIG_KEY_WAIT_TIMEOUT_MS`, and `shell_key_input_available()` lets commands fall back to  a timed delay on a headless board.
- **Line input**: `shell_read_line()` collects a typed line through the key queue, echoing as
  it goes. Backspace edits, ESC cancels, Enter submits. Backs `set /p`.
- **UART console line assembly**: the console reader (`shell_uart_console_task`) uses
  line-buffered `fgets` on unbuffered stdin, and USB-Serial-JTAG delivers one logical line
  across several reads (its RX FIFO is 64 bytes). The task assembles fragments until a line
  terminator (or the 256-byte command buffer fills) before submitting, so a long command is
  never split into two. During an active key wait the first newly-read character is still
  answered immediately, without waiting for the terminator. When a native modal surface is
  active the worker is blocked, so the reader first offers the line to
  `shell_command_ops_t.modal_console_command` (the streaming `screenshot` runs here), then to
  the modal's own serial handler, and only then queues it to the worker. `shell_uart_console_rx_begin/end`
  skip their `vTaskSuspend/Resume` when the console task is the caller (the reader running a
  capture), so the task never suspends itself; a worker-side `receive`/`send` still freezes the
  reader as before.
- **DOS prompt template engine**: `shell_prompt_set_template()` stores the template the
  `prompt` command supplies; `shell_prompt_render_plain()` expands `$p $g $l $b $n $d $t $v $s
  $_ $q $$ $a $c $f $e $h` against live state. One template drives both the UART console prompt
  and the LVGL input line. The input line snapshots the prefix it painted so a template or path
  change between two LVGL events cannot corrupt command extraction.
- **System info commands**: `help`, `sysinfo`, `version`, `about`, `mem`, `debug`
- **Task introspection** (`ps` / `tasks` / `top`): read-only FreeRTOS task listing from a
  heap-allocated `uxTaskGetSystemState()` snapshot (capped by `P4_CONFIG_TASK_SNAPSHOT_MAX`).
  Prints name, state, priority, core, stack high-water mark, and per-task CPU% (diffed from the
  previous sample via `ulRunTimeCounter`). The snapshot array lives on the heap so the 8 KB
  command-worker stack is never at risk; `/b` emits uncoloured rows for pipes. `dir /O:`-style
  sorting (`/O:N|C|S|P|T`, `-` reverses; `top` defaults to CPU descending) sorts normalized
  heap rows with the same qsort comparator pattern, and the pure `shell_task_row_compare()`
  helper is unit-tested. All three verbs set an ERRORLEVEL (0 ok / 2 usage).
- **Header CPU sparkline**: the header system panel shows a small LVGL chart of the recent CPU
  samples (bars amber above `P4_CONFIG_HEADER_CPU_WARN_PCT`), replacing the single-value bar
  when `P4_CONFIG_HEADER_CPU_GRAPH` is set; the ring advances on the periodic header refresh.
- **Header status refresh**: Batches every header field (including the clock text and
  the OTA/bg-job activity flags) into one async render to avoid flicker; also drives
  USB keyboard auto-detect and SD insert/remove notifications. Cheap status is read
  every adaptive tick while heap/CPU/battery telemetry is throttled to
  `P4_CONFIG_HEADER_TELEMETRY_PERIOD_MS`, and the whole pass is skipped while the
  display is off by idle.
- **Adaptive header poll**: `shell_header_refresh_interval_ms()` (shell) feeds
  `header_refresh_interval_ms()` (pure, `components/header/header_refresh.c`) and
  main reschedules its single header timer. `shell_power_ms_until_idle_off()`
  bounds the idle interval so the display-off deadline is never missed.
- **Quote and escape scanner**: `shell_find_unquoted_char()`, `shell_find_unquoted_any()`,
  `shell_has_unquoted_char()`, and `shell_unescape_in_place()`. One implementation backs five
  surfaces — the argument tokenizer, redirection parsing, pipe splitting, chain splitting, and
  variable expansion — so they can never disagree about whether a character is syntax or data.
  Rules: `"text"` groups with expansion, `'text'` groups literally, `^c` escapes one character.
- **Chain splitting**: `shell_split_chain()` divides a line on unquoted `&`, `&&`, and `||`
  into `shell_chain_segment_t` entries. A single `|` is deliberately left in place so the
  pipeline splitter still sees it, which is what lets a pipeline be one link in a chain.
- **Utilities**: `shell_trim()`, `shell_split_args()` (quote- and escape-aware, strips markup),
  `shell_text_equals_ignore_case()`, `shell_parse_percentage_arg()`, `shell_parse_size_arg()`,
  `shell_join_args()`
- **Modal surface routing**: `shell_command_ops_t.modal_is_active` /
  `modal_handle_usb_key` / `modal_handle_serial_line` route USB and serial input
  to whichever native modal surface is active (editor, `dialog`, `list`, `ask`).
  The shell core does not know which surface is open; it only checks the shared
  modal hook.
- **USB keyboard injection**: `shell_usb_keyboard_input()` dispatches HID events into the
  input line via `lv_async_call`; while a modal surface is active the key goes
  to the modal hook instead.
- **HID mouse pointer**: USB (`components/usb/usb.c`) and BLE (`components/networking/bluetooth.c`)
  boot-mouse parsers forward native deltas + button byte to `display_mouse_report()`;
  all state (one shared LVGL pointer indev, cursor box, x/y/pressed under a blocking
  mutex) lives in `components/display/display.c`. Wheel always scrolls the transcript;
  cursor/click tracking is opt-in (`usb|bluetooth mouse cursor|click on`, default off)
  and a tap behaves like a touch tap. See `command.md` (HID mouse cursor + click).

### Portal Module (components/portal)

Captive-portal Wi-Fi setup for first-run without an SD card:

- **SoftAP mode**: switches to APSTA (`WIFI_MODE_APSTA`) *before*
  `set_config(AP)` (the reverse order fails with ESP_ERR_WIFI_MODE) so the
  device can still scan and connect while the AP is active; switches back to
  `WIFI_MODE_STA` when the portal shuts down. `wifi setup on|off` serializes
  against the background boot init through the init-task claim.
- **RF TX cap**: AP beacons at full power brownout-reboot USB-powered boards
  (verified on hardware), so the portal caps TX power
  (`P4_CONFIG_PORTAL_AP_TX_POWER_QDBM`, saved/restored on stop).
- **DNS server**: minimal UDP server on port 53 that responds to all queries
  with the device's AP IP address (captive-portal DNS redirect)
- **Captive portal HTTP**: serves an embedded HTML page (flash-resident, works
  without SD) that collects SSID + password, offering a scanned-SSID picker
  (blocking STA scan per page view, HTML-escaped, degrades to manual typing)
  alongside the text field; Android/Apple/Windows captive-
  portal probes are redirected via 302; the form POST saves to the known-
  network list, stashes a post-stop STA join, and triggers portal shutdown
- **First-run auto-start**: `portal_should_autostart()` returns true when the
  SD card is not mounted and no known networks are cached (wired in `main.c`
  after `networking_init()`); manual control via
  `wifi setup on/off`; auto-stops after `P4_CONFIG_PORTAL_TIMEOUT_SECS`
- **Deferred stop**: the HTTP handler sets a flag; a private event + one-shot
  timer wake the event-loop task, which runs `portal_stop()` so netif/wifi
  operations are serialised, then the stashed STA join exactly once
- **Config**: `P4_CONFIG_PORTAL_*` (AP SSID, open/WPA2, channel, max
  connections, TX cap, timeout, HTTP port)

### Storage Module (components/storage)

Owns everything that sits between the shell commands and the SD card. Split across several files:

**`storage_path.c` — pure path layer (hardware-free)**
`shell_get_cwd()` / `storage_set_cwd()`, `shell_sd_resolve_path()`,
`shell_fs_resolve_path()`, `shell_resolve_target_from_source()`, the
`shell_path_has_*` predicates and the USB drive-letter/slot helpers. It performs
no VFS/FATFS/driver calls, so the host lane compiles it; `storage.h` includes
`storage_path.h` and keeps only the VFS/FATFS declarations.

**`storage.c` — services and state**

- **Guarded sessions**: `shell_sd_begin()` / `shell_sd_end()` are the single SD
  mount path (plus the volume-aware `storage_volume_session_begin/end()`,
  which take the SD session for SD paths and ensure-mount USB slots), so a
  failure can never leak mounted state or dereference missing card metadata. The mount is
  persistent — only `sd eject` / `sdeject` tears it down. Mounting updates the header SD icon.
- **Mount tracking**: `storage_sd_is_mounted()` reports the persistent flag rather than calling
  `stat()`, which only succeeds while the card is already mounted. An eject latch blocks
  auto-remount until the user asks for it.
- **Path resolution**: `shell_sd_resolve_path()` (SD-rooted), `shell_fs_resolve_path()`
  (cwd-relative with `.` / `..` collapsing), and `shell_resolve_target_from_source()` (DOS
  destination-relative-to-source semantics for `ren` and `move`)
- **FATFS conversion**: `shell_sd_vfs_to_fatfs_path()` and `shell_sd_fresult_to_esp_err()`. The
  direct FATFS API is used for listings because it exposes long file names (MAX_LFN=255) and
  the 8.3 alternate name, which the POSIX dirent path does not surface.
- **Formatting and matching**: `shell_sd_format_size()` (B/KiB/MiB/GiB), `shell_sd_entry_type()`,
  and `shell_wildcard_match()` (case-insensitive DOS `*` and `?`)
- **Current working directory**: RAM-only, rooted at the SD mount point. `shell_get_cwd()`,
  `storage_set_cwd()`, and `shell_fs_print_cwd()` (which renders the root as `\`).
- **Shared file helpers**: `shell_fs_copy_file()`, `shell_list_directory_path()` (bounded to 128
  entries), and `shell_print_file_text()` (non-printable bytes rendered as `.`)
- **Output redirection writes**: `shell_write_redirect_output()` for the `>` and `>>` operators
- **Input redirection slot**: `storage_set_input_redirect()` /
  `storage_resolve_input_source()` / `storage_clear_input_redirect()`. Both the `<` operator and
  each pipe stage publish here, so `sort < f.txt` and `type f.txt | sort` reach one code path in
  the text-processing commands. The slot belongs to exactly one command and is cleared after
  dispatch, including when the dispatch fails.
- **Volume capacity**: `storage_get_space_info()` returns total, used, and free bytes plus the
  allocation unit size and cluster counts via `f_getfree()`. Handles both FATFS sector-size
  build configurations.
- **Write guardrails**: `storage_check_free_space()` refuses an operation that would leave less
  than `P4_CONFIG_STORAGE_FREE_MARGIN_BYTES` free, crediting any space the destination already
  occupies so an in-place overwrite does not need double the room. When the capacity query
  itself fails the write is allowed to proceed rather than blocking on a diagnostic failure.
  `storage_paths_are_same()` backs the self-copy guard, which prevents `copy a.txt a.txt` from
  truncating the source before the first read.
- **Copy semantics**: `shell_fs_copy_file()` prechecks free space, refuses a self-copy, reports
  progress above `P4_CONFIG_COPY_PROGRESS_THRESHOLD`, and removes the partial destination when
  a write fails so a truncated file never looks complete.
- **Attribute preservation**: `storage_copy_attributes()` carries R/H/S/A from source to
  destination. Called from `shell_fs_copy_file()`, so all five copy call sites inherit it.
  Applied after the write, because a read-only destination cannot be opened for writing, and
  treated as non-fatal since the data is already correct. `xcopy /S` also applies it to the
  directories it creates.

**DOS file and text commands** (implemented in `storage_nav.c` / `storage_files.c` /
`storage_text.c`; their shared declarations live in `storage_commands.h`)

- Navigation and listing: `cd`/`chdir`, `dir`. The listing supports the full DOS option set —
  `/W` wide, `/P` paged, `/S` recursive, `/B` bare, `/L` lowercase, `/A` attribute filter, and
  `/O` sort order — alongside the existing wildcard filtering and `[SFN]` display. Each level
  is buffered so entries can be sorted before printing; the buffer is bounded by
  `P4_CONFIG_DIR_SORT_ENTRY_MAX` and recursion by `P4_CONFIG_DIR_RECURSE_DEPTH_MAX`.
- Volume management: `chkdsk`/`scandisk` reports capacity and cluster geometry, with `/F`
  walking every directory to verify readability. The scan is read-only by design: the firmware
  never rewrites FAT structures, so a genuinely corrupt card is reported rather than modified.
  `format` reformats through `esp_vfs_fat_sdcard_format_cfg()` (honouring `/FS:FAT|FAT32`,
  `/A:size` cluster size, `/V:label`, and `/Q`) behind the exact confirmation word, collected
  through the shell key queue, and refuses when no interactive source is attached.
- Recycle bin: `del`/`erase` and `rd /s` move matching files and whole directory trees into a
  hidden `.trash` folder (with a `.meta` side-car recording the original path) instead of
  deleting them; `undelete`/`restore` and `trash restore` rename entries back to their
  original location (recreating parent directories, never overwriting), and
  `trash list|info|purge|empty` manage the bin. `/p`/`/f`/`/permanent` bypass the bin and
  delete outright. Byte/age/entry-count limits purge the oldest entries first, and
  `del /s`/`rd /s`/`trash purge`/`trash empty` are gated by the exact confirmation word.
  `dir` hides hidden/system entries by default, so `.trash` stays out of listings unless a
  bare `dir /A` asks for everything. `del`, `rd`, `format`, `disk`, `undelete`, and `trash`
  return a real ERRORLEVEL (0/1/2).
- Disk and partitions: the `disk` family (`list`, `detail`, `clean`, `create partition
  primary [size=N]`, `delete partition N`, `active`, `type`, `mbr [save|restore]`,
  `verify [count=N]`, `geometry`, `image save|restore`, `format`) manages the MBR partition
  table through `sdmmc_read_sectors`/`sdmmc_write_sectors` on the BSP card handle, unmounting
  the FATFS volume first. The volume services in `storage.c` are parameterized by
  `storage_volume_t` (`STORAGE_VOLUME_SD` plus `STORAGE_VOLUME_USB0..3`), so the file verbs
  work unchanged on USB MSC sticks (`usb:/`, `usbN:/`, `u:`/`v:`/`w:`/`x:`) while raw disk
  access stays SD-only by design. `dir`'s free-space trailer and the write precheck query
  USB free space through `esp_vfs_fat_info()` (newlib has no `statvfs`).
- Machine debugging: `debug mem|peek|poke|disk` (MS-DOS DEBUG parity; hex text always,
  hexview modal when interactive; `poke` is YES-gated and refuses known code windows).
- Recursive directory tree: `tree [path] [/F] [/A]` with DOS box-drawing connectors, bounded by
  `P4_CONFIG_TREE_DEPTH_MAX` and the 128-entry listing cap. Each directory level is buffered on
  the heap rather than the worker-task stack, so a wide directory cannot overflow it.
- File manipulation: `copy`, `move`, `del`/`erase`, `ren`/`rename`, `md`/`mkdir`, `rd`/`rmdir`,
  `type`, `write`, `append`, `touch`, `undelete`/`restore`, `trash`/`recycle`
- Extended DOS tools: `attrib` (R/H/S/A via `f_stat`/`f_chmod`), `label` (via
  `f_getlabel`/`f_setlabel`), `xcopy` (recursive with `/S`)
- Text utilities: `find` (classic text search `/I /N /C /V` plus a recursive
  file-discovery mode `/NAME:`, `/SIZE:`, `/NEWER:`, `/OLDER:`, `/DIRS`, `/B` — mode is
  selected automatically by the presence of a discovery switch), `findstr`
  (literal or DOS-subset regex search, case-sensitive by default,
  `/R /C /I /N /V /X /E /B /L /S /M /F /G`), `more` (keypress paging with
  `Q` to quit), `fc` (DOS-style differing-line report), `comp` (byte compare
  with `/D /A /L /N /C`), `sort` (qsort-based, `/R /I /U`,
   1024-line capacity with a single leak-free release path). All resolve relative paths and run
  inside a guarded volume session that follows the path (SD or USB slot, automounting on
  demand), and all read the pending input-redirection source when no
  filename is supplied. The trash bin stays SD-only; the working directory lives on SD
  (`cd` to USB is refused — use absolute `usb:/` paths). The discovery walker reuses the `dir /s` FATFS primitives, keeps each
  recursion level in one heap block, is depth-bounded by `P4_CONFIG_DIR_RECURSE_DEPTH_MAX`, and
  caps matches at `P4_CONFIG_FIND_MATCH_MAX` (256). `find`, `findstr`, and `comp` return a DOS
  ERRORLEVEL (0 found / identical, 1 not found / different, 2 usage), and `more`, `fc`, and
  `sort` return 0/1/2 too, so `if errorlevel` and `&&`/`||` work with every text command.
- **Shared content-search core:** `storage_walk_files()` (the recursive search
  tree walk) and `storage_scan_file_lines()` (the line loop) in
  `components/storage/storage_text.c` are the ONE implementation of "read
  files under a root and inspect their lines". `findstr /S` and `gfind /files`
  both use them with the pure matcher `shell_findstr_match_line()`. There is
  no on-disk search index — search is always live, so it can never go stale.
  `gfind` is otherwise a thin orchestrator over `db_find`/`db_list` and
  `alarm_list`.
- Recursive copy: `xcopy` supports the full DOS 6.x / WinXP switch set
  (`/S /E /I /Y /-Y /D[:date] /H /R /K /C /Q /T /F /L /A /M /U /P /W /N /V`)
  and walks trees with one heap block per recursion level, never re-entering
  the command, so the 28 KiB worker stack is safe. Overwriting asks at the
  prompt when interactive and falls back to `/Y` (silent) when headless.
- SD command family: `sd info|ls|stat|cat|eject`, bounded to 128 listing entries and an 8192-byte
  `sd cat` preview
- **Persistent state + temp files** (`storage_ini.c`): the pure INI line editors
  (`storage_ini_get_value` / `storage_ini_upsert` / `storage_ini_remove`) are the single
  `KEY=VALUE` text editor (the `config` command's `config_directive_*` are thin wrappers);
  `storage_ini_file_*` read/update/iterate INI files through guarded SD sessions with atomic
  temp+rename writes and on-demand parent-directory creation; `storage_write_text_file`
  writes any text file atomically; `storage_temp_path` / `storage_temp_cleanup` keep temp
  files under `sd:/tmp`. All storage lives on the SD card. Shared by the `config`/`ini`/
  `appconfig`/`temp` commands and the applib state group — never re-implemented elsewhere.
  `storage_replace_file()` is the single temp+rename primitive (used by the text writer
  and the editor save/autosave paths); `storage_recovery_dir()` resolves the editor
  crash-file directory, which `storage_temp_cleanup()` deliberately spares.

### Batch Module (components/batch)

Owns the whole `.bat` interpreter and the RAM-only environment:

- **Batch execution**: `shell_execute_batch_file()` pushes a frame (echo state, argument copies,
  parent pointer, label table, file handle) and runs the file line by line. Nesting is capped at
  4 levels. `@` suppresses per-line echo; `rem` and `::` are comments.
  The frame and the line buffer are **heap-allocated**. The frame carries the argument copies
  and the label table, which together are far larger than the command worker task's 28 KiB stack
  can hold across nested calls; keeping this recursive function's stack frame small is what
  makes the full nesting depth safe.
- **Batch path resolution**: `shell_resolve_batch_path()` tries the literal name, the name with
  `.bat` appended, then each `;`-separated PATH entry with both forms
- **Labels and jumps**: The label table is built with a full-file scan on load
  (`P4_CONFIG_BATCH_LABEL_MAX` = 128 targets, names up to
  `P4_CONFIG_BATCH_LABEL_BYTES` = 64 bytes), so `goto`, `call :label`, `gosub`
  and `on` are an `fseek()` across the file; a target may be written `:label` or
  bare `label`. `goto :eof` is an implicit end-of-file label: it ends the current
  frame exactly like reaching the end of the file, unwinding any open setlocal
  scopes. A pending goto is always cleared when a frame returns, so a
  `goto`/`goto :eof` issued from inside a `for` or `if` body in a called script
  cannot leak into the caller's line loop. `call :label`/`gosub :label` push a
  label-call scope resumed by `return`/`exit /b`/`goto :eof`; `on <expr> gosub|goto`
  dispatches on a 1-based `set /a` index (out of range falls through). A `goto` to
  a missing label aborts the frame, while a missing `call`/`gosub`/`on` target sets
  errorlevel 1 and continues (cmd.exe parity). `rem`/`::` comments are opaque to
  end of line (`shell_comment_line()` runs before the chain/pipe/redirect parsers).
- **`for` loops**: `for %%var in (set) do command` with per-iteration `%var` substitution.
  The set is either a space-separated literal token list (`for %%I in (a b c) do echo %%I`)
  or a single wildcard pattern (`for %%F in (*.txt) do echo %%F`), which is expanded through
  the storage layer's `storage_expand_wildcard()`. The loop body is expanded into a
  heap-allocated buffer because the loop re-enters the command pipeline on the recursive
  batch path. `for /f "eol=c skip=n delims=xyz tokens=a,b,m-n" %%v in (file-set) do cmd`
  iterates over a file's lines (or the active `< file`/pipe source when the set is empty):
  the pure `shell_forf_parse_options` / `shell_forf_split_line` helpers parse the DOS
  options and split each line without mutating it, token indices bind to consecutive
  loop-variable letters (`%%a %%b ...`), and a `*` captures the rest of the line. This is
  the mechanism behind the BASIC `READ`/`DATA`/`INPUT#` verbs.
- **Numeric `for /L` loops**: `for /L %%v in (start,step,end) do cmd` counts
  inclusively (negative step counts down) through the pure `shell_forl_parse()`
  helper, binding each value as decimal text via the classic substitution
  runner. Bounded by `P4_CONFIG_FORL_ITER_MAX`.
- **Associative `for /A` loops**: `for /A %%k in (PREFIX) do cmd` iterates one
  `PREFIX[...]` through the pure `shell_fora_collect()` helper, binding the
  index to `%%k` and the live value to the next letter.
- **Directory / recursive loops**: `for /D` matches directory names through
  the dirs-only `storage_expand_dirs()` (same core as the file wildcard);
  `for /R [path]` walks the tree for files through `storage_expand_recursive()`
  (single open FATFS handle per level, heap name lists, depth cap
  `P4_CONFIG_DIR_RECURSE_DEPTH_MAX`, listing-limit cap, unreadable
  subdirectories skipped).
- **`switch` dispatch**: `switch <value> <m>:<l> [...] [/d:<label>]` jumps on
  the first case-insensitive match through the pure `shell_switch_select()`
  helper (split on the last colon), else the `/d:` default, else fallthrough;
  the jump reuses the `goto` machinery.
- **Delayed expansion**: `!VAR!` (same token forms as `%VAR%` via the shared
  `shell_expand_token_text()`) resolves only under a `setlocal
  enabledelayedexpansion` scope; the flag is per-task with one saved value per
  open scope, restored by `endlocal` and the frame-return unwind.
- **`while` condition loops**: `while <expr> do cmd` re-runs its body while the
  `set /a` expression is nonzero. The condition and body re-expand from
  pristine text every pass (bare names read the live table, `%%n%%` resolves
  the live value), and the DOS keywords `EQU NEQ LSS LEQ GTR GEQ` translate via
  the pure `shell_while_translate_keywords()` so conditions never collide with
  `<` input redirection. Bounded by `P4_CONFIG_WHILE_ITER_MAX`.
- **Multi-stage pipes**: `shell_execute_pipe()` splits on unquoted `|` into up to
  `P4_CONFIG_PIPE_STAGE_MAX` stages. Each stage but the last spools to its own file, and the
  next stage reads it through the storage input-redirection slot. Spooling rather than streaming
  is the correct model here: the shell runs one command at a time on a single worker task, so
  there is no second process to stream into. Every spool file is removed on every exit path.
- **Environment variables**: 64 RAM-only slots (`P4_CONFIG_ENV_VAR_MAX`), names
  normalized to upper case and restricted to alphanumerics plus underscore plus
  `[`/`]` (so `SPR[3]` array slots are ordinary variables). PATH is one of
  these slots and defaults to `sd:/`. A `start`ed background job reads this
  global table but writes a lazily-allocated job-private overlay
  (`P4_CONFIG_BG_ENV_SLOTS` slots, empty value shadows the global); the
  overlay is discarded when the job exits, so background `set` never leaks
  into the foreground (aliases stay global — a shared service, like the
  filesystem).
- **`setlocal` / `endlocal` scoping**: a stack of full environment snapshots
  (`P4_CONFIG_SETLOCAL_DEPTH_MAX` = 8). Snapshotting the whole table is the honest approach for a
  fixed-size array: restoring it reverts creations, modifications, and deletions in one step. A
  scope a batch file leaves open is unwound when that frame returns, so a child cannot leak
  variables into its caller and no snapshot allocation is ever lost.
- **Variable expansion**: `shell_expand_variables()` handles `%VAR%`, `%0` (script name),
  `%1`..`%9` (the caller's arguments), `%*` (every argument from `%1` onward), `%%` → `%`,
  and the dynamic pseudo-variables `%DATE%` (`MM-DD-YYYY`), `%TIME%` (`HH:MM:SS`),
  `%RANDOM%` (`0..32767`), `%CD%` (current directory), and `%ERRORLEVEL%`. An undefined
  `%VAR%` expands to the empty string (cmd.exe parity) so the DOS `if "%var%"==""` idiom
  works; single-quoted runs stay literal and `^%` is a literal percent. The DOS
  string forms `%VAR:~start[,len]%` (substring, negative counts from the end)
  and `%VAR:old=new%` (case-insensitive replace-every) run through the pure
  `shell_expand_substring()` / `shell_expand_replace()` helpers over the same
  named-value resolution, so `%TIME:~0,2%` agrees with `%TIME%`.
- **`if` forms**: `if [not] [/i] errorlevel N`, `if [not] [/i] exist <path>`,
  `if [not] [/i] defined <name>`, the numeric keywords (`EQU NEQ LSS LEQ GTR GEQ`), and
  `==` string tests. An undefined variable in a numeric operand reads as 0 (DOS parity).
- **Aliases (DOSKEY-style macros)**: `shell_alias_get`/`shell_alias_set` drive a RAM-only table
  (`P4_CONFIG_ALIAS_MAX` slots, case-insensitive names). `batch_alias_expand_command()` replaces
  the leading word of an interactive command line with the alias value before parsing; it is
  suppressed inside batch files so an alias cannot shadow a batch verb. `alias`/`unalias`
  manage the table, and `alias /save` persists it as `alias name="value"` lines to
  `sd:/ALIASES.BAT`, which boot.c auto-runs after CONFIG.SYS (`alias /load` reloads manually).
- **Errorlevel**: `batch_get_errorlevel()` / `batch_set_errorlevel()`, consumed by `if errorlevel N`
  and set by `choice` to the 1-based index of the chosen key. `call` propagates the called
  script's final errorlevel back to the caller, matching DOS.
- **Stop modes**: `batch_stop_mode_t` distinguishes `exit /b` (leave one file) from a bare
  `exit` (unwind every nested level). The executor and `for` loops both honor it.
- **Background jobs**: `start` resumes a pooled worker (`bg0`.., `P4_CONFIG_BG_TASKS` slots,
  PSRAM stacks) through the normal pipeline; stops stay cooperative (`taskkill` flag,
  batch line loop + `delay` chunks). `start /wait` joins (foreground polls, Ctrl+C breaks
  the wait only), `start /t:secs` arms an auto-kill deadline enforced at the same poll
  points, bare `start` lists the pool, `start /b` emits machine rows for scripts. A job's final errorlevel is published before its
  running flag clears, closing the join race. Nothing a job allocates outlives it: the
  env overlay and its `himem` blocks die at job exit (no TSRs).
- **Task manager**: `suspend`/`resume`/`nice` (`components/command/command.c`,
  pool slots only — system tasks untouchable, `ps` stays read-only) plus
  per-slot CPU% (anchored at spawn, `shell_task_runtime_for_handle()` shares
  the one snapshot walk with `ps`), stack/overlay/himem accounting, and the
  `tmgr_exit`/`tmgr_svc_restart`/`tmgr_pool_full` rendezvous events
  (`components/batch/sync.c` namespace). `taskkill` wakes a suspended job so
  the stop applies at once. Reference UI: `apps/taskmgr/TASKMGR.BAT`.
- **Extended memory**: `himem` (`components/batch/himem.c`) is XMS-style handle blocks
  over the single p4heap PSRAM allocator (`P4_CONFIG_HIMEM_HANDLES` handles,
  `P4_CONFIG_HIMEM_MAX_BYTES` each, zeroed at alloc, blocks never move so locks guard
  free). `alloc`/`free`/`lock`/`unlock`/`fill`/`load`/`save`/`crc` (sizes take decimal,
  `0x`, DOS `K`/`M`); `crc` folds through the single `strutil_crc32_update()`. Handles
  record their owner slot: one bg job's holdings are capped by
  `P4_CONFIG_HIMEM_JOB_QUOTA_BYTES` and freed at job exit, locked or not.
- **Batch synchronization**: `lock`/`unlock`/`signal`/`wait` (`components/batch/sync.c`)
  are one mutex table + one event table (PSRAM, lazy). Blocking waits poll in 100 ms
  chunks (kill/deadline/abort stay responsive); `wait` auto-clears so one signal wakes
  one waiter. Owner-tracked, auto-released at job exit — a dead job never wedges a mutex.
- **Resident services**: `service` (`components/batch/svc.c`) persists named lines in
  `sd:/SERVICES.INI` (shared storage_ini core), supervises them on an own FreeRTOS timer
  (created lazily — never in the boot heap window), and re-starts autostart entries after
  AUTOEXEC.BAT with boot privilege (before the dispatcher lock). Restart-on-unexpected-exit
  (taskkill included) within a per-boot budget, then parked; `service stop` is the off
  switch. The pool runs jobs from `components/command/` through the registered
  `batch_bg_ops_t` table (same one-way pattern as the pipeline hooks).
- **Arithmetic expressions**: `shell_expr_evaluate()` is a recursive-descent evaluator over
  32-bit signed integers. Precedence follows cmd.exe: `||` then `&&` then the comparisons
  `== != < > <= >=` (each yielding 1/0) then `|`, `^`, `&`, `<< >>`, `+ -`, `* / %`, unary
  `- ~ !`, and parentheses. Backs `set /a`, including its compound assignment operators
  (`+=` through `>>=`). An undefined variable evaluates to 0, matching DOS, which is what lets
  `set /a n=n+1` work on first use. `shell_expr_find_assignment()` splits `NAME[OP]=expr` while
  skipping the `=` of `==`/`!=`/`<=`/`>=`, so comparisons inside the expression are not mistaken
  for the assignment. The `&`, `|`, `&&` and `||` handlers refuse to consume a chain separator
  that survives as shell syntax, and an expression using those operators must be quoted at the
  shell level (unquoted `&&`/`||`/`&`/`|`/`<`/`>` are split first).
- **Numeric `if` comparisons**: `shell_command_if()` recognises the cmd.exe keywords
  `EQU`, `NEQ`, `LSS`, `LEQ`, `GTR`, `GEQ` between two operands (`if %n% GTR 5 echo ...`),
  parsed as decimal with non-numeric operands reading as 0. This is a separate branch from the
  `==` string comparison.
- **Prompted input**: `set /p` reads a line through the shell core's `shell_read_line()`. An
  empty line leaves the variable unchanged, as in DOS. When a `< file` redirection or a pipe
  stage is active (`storage_resolve_input_source`), `set /p NAME=< file` reads one line from
  that source instead of the interactive key queue, matching cmd.exe — the BASIC
  `INPUT#`/`LINE INPUT#` surface.
- **`calc` calculator**: `calc [NAME=] <expr>` (components/batch/calc.c) evaluates a
  floating-point expression over `double` / fixed-string values with a recursive-descent
  parser, stores the result in an environment variable when `NAME=` is given, and sets
  ERRORLEVEL (0 ok / 1 domain|syntax / 2 usage). The grammar adds the FX-870P/VX-4 math and
  string functions (`ABS SGN INT FIX FRAC ROUND SQR EXP LN LOG SIN COS TAN SINH COSH TANH
  ASN/ASIN ACS/ACOS ATN/ATAN FACT NCR NPR DMS DMS$ VAL VALF STR$ HEX$ ASC CHR$ LEN LEFT$
  MID$ RIGHT$ MOD POL REC`), `&H`/`0x` hex literals, the `PI` constant, a seeded `RAN#`
  generator, string literals (`'`/`"`) with `+` concatenation, and env-var references
  (undefined reads as 0). `calc /deg|/rad|/angle` set/query the trig angle mode;
  `calc /hex` prints an integral result as `&H` hex. `POL`/`REC` store their two results in
  the X/Y environment variables, the calculator's documented side effect.
- **Line continuation**: a trailing `^` joins the next physical line, bounded by
  `P4_CONFIG_LINE_CONTINUATION_MAX`. An odd-caret-count rule distinguishes a continuation from
  an escaped `^^`. The label scanner applies the same rule, so a continued line cannot
  register a phantom `:label`.
- **Batch language commands**: `set` (with `/a` and `/p`, including the `< file` source
  form and an optional `/T:secs` prompt timeout), `calc`, `path`, `echo` (including the
  `echo.` blank-line idiom), `call`
  (including `call <file.bat>::<routine>` shared-library calls with automatic
  variable isolation), `if`
  (with `errorlevel N` — true when errorlevel ≥ N, `exist <path>`, `/i` case-insensitive
  string comparison, and `not` for all three), `for` (classic and `for /f`), `goto`
  (including `goto :eof`), `call :label`/`gosub`/`return`/`on` (local subroutines and
  BASIC computed dispatch), `shift`, `proc` (process-stack introspection), `ini`
  (persistent `KEY=VALUE` files, import/export the environment), `appconfig` (per-app
  settings file `sd:/APPS/<APP>.INI`), `temp` (SD-backed temporary files), `ansi`
  (menu/form primitive: emit text styled with SGR codes), `menu` (numbered form returning
  the chosen index as ERRORLEVEL),
  `pause`, `choice`, `setlocal`, `endlocal`, `exit`, `delay <ms>` (a pure
  deterministic wait, unlike light-sleep `sleep`), `notify` (header
  notification), and the native modal surfaces `dialog` / `list` / `ask`
  (rendered by `components/modal/`, returning results via ERRORLEVEL and
  variables). `pause` and `choice` block on a real keystroke through the
  shell core's key queue.
- **Nested execution**: every nested line goes back through the full command pipeline via
  `batch_command_ops_t`, so it inherits variable expansion and redirection
- **Batch process model**: a batch file runs as a command stream on the single worker task
  (no process isolation). Its contract is fully defined: **stdout** is the transcript delta
  captured by `>`/`>>`; **stderr** is not a separate stream (errors interleave and failure is
  signalled by ERRORLEVEL); **stdin** is the storage input-redirection slot consumed by the
  text tools, `for /f` over an empty set, and `set /p NAME=< file` (the interactive key
  queue backs `set /p`/`pause`/`choice` when no redirect is active); **argv** is `%0`..`%9`/
  `%*` with `call`/`shift`; **cwd** is the storage-owned current directory; **PATH** is the
  batch-owned environment slot used by `shell_resolve_batch_path()`; and **environment
   propagation** is the shared 64-slot RAM table mutated by `set`/`set /a`/`set /p`/`calc`
  and scoped by `setlocal`/`endlocal` (auto-unwound on frame return). See `command.md`
  "Batch process model" and `SDK.md` "Batch process model" / "Authoring and deploying batch
  files" for the full authoring and deployment rules.

### Applib Module (components/applib)

A leaf component that formalizes the native-app runtime contract (the four
"Runtime services to define" from the roadmap). Its public API is organized
as lean headers — an app includes only the groups it uses; the umbrella
`applib.h` includes all of them:

- **Console output API** (`applib_console.h`): `app_printf`/`app_printf_ansi`
  and the semantic `app_print_*` helpers map an app's stdout onto the shell
  transcript, which is the redirection layer — an app invoked inside a command
  dispatch is captured by `>`/`>>` exactly like a built-in command.
- **Memory allocation policy + error reporting** (`applib_mem.h`):
  `app_alloc`/`app_calloc`/`app_realloc`/`app_strdup`/`app_strndup`/`app_free`
  implement the shared policy (blocks of
  `P4_CONFIG_APPLIB_PSRAM_THRESHOLD_BYTES` or more prefer PSRAM with an
  internal-heap fallback); `app_report_error`/`app_report_warning`/
  `app_report_info` route into the shell debug log.
- **Time / timers / sleep / sysinfo** (`applib_time.h`): `app_time`,
  `app_time_local`/`app_time_utc`, `app_uptime_sec`, `app_now_ms`,
  `app_delay_ms`, `app_time_synced`, `app_uptime_formatted`, `app_sysinfo`
  over the clock component.
- **Networking helpers** (`applib_net.h`): `app_wifi_is_connected`/
  `app_wifi_get_rssi`/`app_wifi_state_string` read Wi-Fi state through the
  registered `applib_net_ops_t` table (registered by `command_init()`), so
  applib never includes `networking.h`.
- **Input with timeout** (`applib_input.h`): `app_wait_key(timeout_ms, &key)`
  and `app_read_line(buf, size, timeout_ms)` give native apps bounded
  keypress/line reads (the primitive behind `pause` / `choice /T` / `set /p
  /T`), returning false on a headless board instead of stalling.
- **Persistent state** (`applib_state.h`): `app_ini_get`/`app_ini_set`/
  `app_ini_delete` read and update `KEY=VALUE` INI files on the SD card and
  `app_temp_path`/`app_temp_cleanup` manage SD-backed temporary files, all
  wrapping the shared `storage_ini.c` core (no duplicated file parsing).
- **App mode + notifications** (`applib_ui.h`): `app_mode_enter`/`app_mode_exit`
  wrap the shell-core screen save/restore primitives (shared with the batch
  `appmode` command), and `app_notify` routes header notifications through the
  same path as the batch `notify` command.
- **Native-app ABI** (`applib_app.h` + `applib_env.h`): an `app_main_t`
  function registered with `app_register()` becomes a shell command that
  receives `argc`/`argv` (`argv[0]` = app name) and returns an ERRORLEVEL a
  batch file can branch on. `app_env_get`/`app_env_set` read/write the shell's
  shared RAM environment table and `app_get_cwd` returns the storage cwd,
  routed through the `applib_env_ops_t` table registered by `command_init()`
  (env is batch-owned, cwd is storage-owned — applib never includes
  `batch.h`). The `apps` shell command lists registered apps; `main/native_apps.c`
  registers the reference `hello` sample.

The module depends only on `shell`, `clock`, `storage`, and the FreeRTOS/
heap/esp_timer IDF components. `components/command` requires it to register
the networking and environment hooks; native apps link `applib` instead of
reaching into module internals.

### App launch model and package trust

The app/package contract is frozen in [`ABI.md`](ABI.md); the code follows it:

- **One launch path.** `launch` discovers `*.bat` on PATH + `sd:/APPS` and
  executes through `shell_execute_batch_file()`. A `type=hybrid` bundle is a
  shim that calls a linked-in `app_main_t` (registered via `app_register`,
  dispatched after built-ins and `.bat`), so a C app gets a batch front door
  with no new runtime. `type=native` is dev/test-only. Nothing executes code
  from the SD card (no `dlopen`/MMU); `.P4X`/`.bin` payloads are verified data.
- **Package trust.** `pkg_commands.c` owns the trust core (`pkg_sign_*`):
  canonical manifest bytes, ECDSA P-256 + SHA-256 verification against a raw
  public key in the `p4sign` NVS namespace (`pkg key ...`), and the
  enforcement policy (`P4_CONFIG_PKG_REQUIRE_SIGN`, `pkg install /signed`).
  `asset_verify_app()` reports the verdict but delegates the crypto, so there
  is one signature implementation. Bad signatures refuse before any copy;
  unsigned bundles keep the CRC-only contract unless enforcement is on.
- **Package delivery.** Bundles are `PKGS/<APP>/` directories or single-file
  `PKGS/<APP>.PKG` ZIP archives (`pkg_unpack_archive()` via the ONE ZIP reader,
  `components/zip`); `pkg install` unpacks the archive and then runs the
  ordinary directory flow, `pkg unpack` does only the unpack, and `pkg scan`
  lists both forms. Installs are staged: existing destinations are backed up
  under `PKGS/.installing/<APP>/`, each file is replaced atomically (temp +
  rename), and the backups are restored on failure. `store_commands.c` adds a
  remote app-store client (`store url|list|install`) that downloads an index
  entry to `PKGS/<id>.PKG` and installs it through `pkg_install_app()`.

### Command Module (components/command)

Owns the dispatcher, the execution pipeline, and the commands that are not tied to the
filesystem or the batch language:
- **Execution pipeline**: `shell_execute_command()` splits the line into chain segments, then
  for each segment expands variables (through `components/batch/`), parses redirection,
  publishes any `<` source to `components/storage/`, dispatches, and captures the transcript
  delta for `>` / `>>`
- **Chain execution**: `&` always runs the next link, `&&` runs it on success, `||` on failure.
  Splitting deliberately happens *before* expansion and runs per segment, so a variable whose
  value contains `&` cannot inject a command — the same ordering COMMAND.COM uses. Success is
  tracked per link rather than re-read from global errorlevel, so a stale value cannot select
  the wrong branch. An unrecognized command sets errorlevel 9009.
- **Heap-backed line buffers**: the expansion and chain buffers are heap-allocated because this
  function sits on the batch recursion path — a batch file re-enters the pipeline for every
  line, and stack buffers here would overflow the worker task at nesting depth.
- **Dispatcher**: `shell_execute_command_core()` — 156 distinct `argv[0]` spellings (aliases included) with family routing
  (wifi, bluetooth, usb, c6ota, sd) that receive the original unsplit command text
- **Serial file transfer** (`receive` / `send`, plus the `screenshot` stream)
  and **serial PIM sync** (`pim get` / `pim put`):
  binary host<->device transfer over the USB-Serial/JTAG console. Both directions
  suspend the console reader (`shell_uart_console_rx_begin/end`) so the raw byte
  stream is never mistaken for command lines. `receive` is ACK-paced against the
  device's small RX ring and supports an optional CRC-32 trailer; `send` streams
  SD files (or byte ranges, or a `send /diag` report) framed as a 4-byte magic +
  4-byte little-endian size + payload. `pim get` reuses the same framed engine
  with the `PIMX` magic (`P4_CONFIG_PIM_SYNC_MAGIC`); `pim put` reuses the
  `receive` upload protocol (same READY/DONE markers, temp file, CRC trailer).
  All share `serial_write_frame_header()` and write payloads through
  `usb_serial_jtag_write_bytes()` in chunks, bypassing the console VFS's CRLF
  translation so binary data is byte-exact. All commands set ERRORLEVEL for
  batch use. File-transfer tunables live in `P4_CONFIG_SERIAL_*`, sync tunables
  in `P4_CONFIG_PIM_*`.
- **HTTP CardDAV sync** (`pim net pull|push|sync`, `components/pim/pim_carddav.c`
  + `networking_http_request`): PROPFIND/GET/PUT against a collection URL with
  Basic auth, reusing the serial merge core (newer-wins) and renderers; pure
  multistatus/card/UID/URL helpers are unit-tested, no tombstones in v1.
- **P4Sync full-image** (`tools/p4sync full-image`): one session composing the
  handshake, PIM mirror sync (reusing `tools/pim_sync.py`), file provisioning,
  app inventory, screenshot, and an `image.json` manifest.
- **Worker task**: `shell_execute_command_async()` creates a dedicated FreeRTOS task so heavy
  commands never run on the LVGL event-callback stack
- **Redirection parsing**: a quote-aware two-pass scan handling `>`, `>>`, and `<` in any order
  on one line. The first pass locates every unquoted operator before any is overwritten; the
  second writes a terminator over each, which simultaneously ends the preceding text and
  terminates the previous target. The last occurrence of each direction wins, matching
  COMMAND.COM.
- **Quote-aware pipe detection**: `shell_command_has_pipe()` so `echo "a | b"` is not mistaken
  for a pipeline
- **Hardware controls**: Backlight PWM, display rotation with touch remapping, battery
  telemetry (EV ADC divider; Tab5 INA226 gauge with charge classification), charging enabled
  at boot on the Tab5, ES8311 codec volume, light-sleep requests, and `shutdown`/`poweroff`
  (PMIC latch on the Tab5, deep sleep on the EV board) — display operations are routed through
  `components/display/`.
- **IMU** (`imu`): the Tab5 BMI270; `imu [read]` prints accel/gyro + orientation and publishes
  `IMU_*` environment variables, `imu rotate on|off` toggles tilt-based display rotation. Lives
  in `components/imu/` with the dispatch in `components/command/imu_commands.c`.
- **Camera** (`camera`): the Tab5 SC202CS MIPI-CSI sensor through the managed
  `espressif/esp_video` stack; `camera init` + `camera snap <file.bmp>` write a 24-bit BMP
  (BMP only). Lives in `components/camera/`.
- **Basic audio** (`beep`, `tone <freq> [ms]`, `wavplay <file>`, `audio status|stop|diag`,
  `audio output [auto|speaker|headphones]`, `mic level|hear|audit|selftest`,
  `volume [<0-100>]`): stereo tones are synthesized in heap
  chunks and WAVs (16-bit PCM mono/stereo at
  22050/44100 Hz, played at file rate with mono upmixed) stream from SD, both through the
  board codec (ES8311 on the reference board, ES8388 on the Tab5; stereo 16-bit). All
  audio logic — codec init, speaker volume, output routing, microphone
  diagnostics, and the
  background `audio_play` task — lives in `components/audio/` (`audio.h`/`audio.c`); the
  commands only dispatch from `components/command/` and call the `audio.h` API. One sound plays
  at a time (`audio stop` cuts it short) so batch files never block, and every audio command
  sets an ERRORLEVEL. The speaker amp is gated to the playback window only
  (mute-at-boot invariant: idle output is always silent, so a powered but
  clockless codec cannot hiss). `volume` and the boot `VOLUME=` directive drive the codec output level,
  which all playback rides on. `audio output` selects the route (AUTO = speaker unless
  headphones are detected; applied at the next open, or live mid-play); it persists via `config
  AUDIO_OUTPUT=` (boot `AUDIO_OUTPUT=` directive re-applies it). `mic level`
  records the mic (room floor, share-rate so it may run during a playback),
  `mic hear` detects a tone band, `mic audit` proves the speaker end-to-end
  and `mic selftest` compares amp-on vs amp-off
  mic levels to prove the speaker path is hiss-free; `audio diag` dumps the
  live codec registers on the Tab5.
- **Peripheral toolkit** (`pwm`, `freq`, `adc`, `i2c`, `spi`): LEDC PWM/square waves on
  timers 0/2/3 sharing the backlight's XTAL clock; one-shot ADC reads with SOC channel-map
  enumeration; an I2C scanner/peek-poke that reuses the BSP shared bus handle (or a temporary
  bus on custom pins) via normal device transactions; and SPI master transactions
  (`spi loopback`/`peek`/`poke`) on SPI3 with caller-supplied pins routed through the GPIO
  matrix, so they never claim the IOMUX SPI2 pins that overlap the board's I2C/I2S/SDIO lines.
  The C6 hosted link and the SD card live on the SDMMC controller (not a SPI host), so SPI is
  independent of them (verified on hardware with the C6 running). Every command gates its pins
  through `shell_pin_is_reserved()` (the critical entries of the board GPIO table), so active
  I2C/I2S/SDIO/display/SD lines can never be repurposed.
- **Status LED(s)** (`rgb`): `components/led/led.c` owns the status LED(s) — a WS2812 strip on
  GPIO26 (espressif/led_strip over RMT), or the Tab5 keyboard's two LEDs over I2C when
  `BOARD_CFG_RGB_VIA_TAB5KBD` is set — a small animation task, and a mutex-protected state
  engine. It renders solid colours, effects (`rainbow`/`breath`/`pulse`/`blink`/`solid`), and
  transient event notifications on top of a persistent status colour. On the two-LED board the
  primaries are independently addressable (`rgb 1|2 <r> <g> <b>`; LED1 = status, LED2 = CPU gauge, perceptual green/yellow/orange/red ramp, until explicitly overridden).
  The `rgb` command lives in `components/command/command.c` (hardware verbs), the Wi-Fi/HTTP
  event hooks are pushed from `components/networking`, and `main.c` fires the boot confirmation
  flash. GPIO26 is a reserved critical line in the board pin table.
- **UI query commands**: `display info|resolution|refresh|power`, `keyboard show|hide|toggle|status`,
  `windows info` — implemented in `command_ui.c` to keep `keyboard.h` and `windows.h` out of
  `command.c`
- **System commands**: `reboot`, `clear`/`cls`, `prompt`, `date`, `time`
- **App discovery + launch**: `launch` (and `apps`) in `command.c` discover
  `.bat` apps on PATH + `sd:/APPS`, read optional `APPINFO` metadata
  (`sd:/APPS/<name>.APPINFO`), and run the chosen one via the batch engine. The
  discovery table is heap-allocated (a stack-resident table overflows the
  worker stack once a launched batch re-enters the dispatcher per line). The
  boot flow's `LAUNCH_APP=` CONFIG.SYS directive offers to launch an app after
  AUTOEXEC.BAT. App registration without a registry: `assoc`/`ftype`
  (`sd:/ASSOC.INI`, extension→app for `open` dispatch), `startup`
  (`sd:/STARTUP.INI`, one-shot boot apps run after AUTOEXEC.BAT + the
  LAUNCH_APP offer, before services), `launch <app> /setup` (`%1=/setup`
  convention), and APPINFO `handles=`/`setup=`/`autostart=`/`alias=`/`data=`/
  `requires=`/`min_fw=` keys (see `command.md`, `ABI.md` §3).
- **Screenshot command**: `screenshot`/`scr`/`capture` — captures the LVGL screen as a BMP image, streams to serial with magic markers or saves to SD card
- **GPIO management**: Pin table with board roles; reads allowed on all pins, writes restricted
  to pins marked safe
- **Module startup**: `command_init()` runs `storage_init()` and `batch_init()`, then registers
  `batch_command_ops_t` and `shell_command_ops_t`
- **Telemetry for the header**: `command_battery_read()` and `storage_sd_is_mounted()` are
  published to the shell core through the operations table

### Display Module (components/display)

Central display controller owning all display hardware state and operations:

- **Rotation control**: 0/90/180/270 degree rotation with automatic GT911 touch remapping
- **Resolution queries**: Native panel resolution (1024x600) and current effective resolution (accounting for rotation)
- **Refresh rate**: Query current refresh rate (~60 Hz from panel timing); dynamic rate change API exists but is noted as not supported on JD9165 panel
- **Backlight brightness**: 0-100% PWM brightness control through BSP LEDC path
- **Power management**: Display on/sleep/off power state transitions with backlight control
- **Idle display-off** (`power idle` + CONFIG.SYS `DISPLAY_TIMEOUT=`): the backlight turns
  off after N idle seconds and wakes on touch, USB keyboard/mouse, or a serial command.
  Because idle-off only drops the backlight, the shell state is untouched and wake is a clean
  backlight-on. Tracked in the power module (`shell_power_notify_activity` /
  `shell_power_idle_tick`, fed by the header-refresh LVGL timer and the input injection
  points), with `P4_CONFIG_POWER_IDLE_DISPLAY_OFF_SECS` (0 = disabled) as the default.
- **Sleep wake sources** (assembled in `power_commands.c`): the timer always wakes;
  light sleep additionally arms the user GPIO `P4_CONFIG_POWER_WAKE_GPIO`, the touch
  interrupt when the fitted panel wires one (`P4_CONFIG_POWER_WAKE_TOUCH`, read from the
  live panel driver via `display_get_touch_int_gpio()`), and the Tab5Keyboard interrupt
  (`P4_CONFIG_POWER_WAKE_KEYBOARD`). Touch wake is revision-dependent: the Tab5 keeps
  GPIO23 as the ST7123/ST7121 interrupt but straps it low and reports NC on ILI9881C+GT911
  units, and the JC1060P470 reference wires no touch interrupt — all reported honestly.
  Deep sleep wakes only from an RTC IO (GPIO0..GPIO15 on the ESP32-P4) or the timer, so
  `shell_power_deep_wake_gpio_eligible()` gates the user GPIO and the touch/keyboard
  interrupts can never wake it.
- **Display diagnostics**: Comprehensive `display_info_t` struct with all timing, buffer, and config data
- **Thread safety**: State variables protected by critical sections; LVGL operations dispatched via `lv_async_call`
- **UI rebuild callback**: Registered callback invoked after rotation changes to trigger full UI rebuild
- **Touch handle**: Lazy acquisition of GT911 touch handle from BSP; cached for rotation remapping
- **Public API**: `display_init()`, `display_set_rotation()`, `display_get_rotation()`, `display_set_brightness()`, `display_get_brightness()`, `display_get_resolution()`, `display_get_info()`, `display_set_power_state()`, `display_sleep()`, `display_wake()`, `display_register_ui_rebuild_callback()` (dynamic refresh-rate changes are not supported; the former setter was removed, not stubbed)

### Window Manager (components/windows)

Central layout manager owning the LVGL screen region partitioning and dynamic scaling:

- **Named regions**: HEADER, TRANSCRIPT, INPUT_ROW, KEYBOARD - each with computed bounding rectangles
- **Resolution-aware scaling**: All dimensions derived from display.c's current resolution
- **Rotation-aware**: Recalculates layout on rotation change via the display manager's UI rebuild callback
- **Consistent styling**: All colors accessed through semantic names via `windows_get_color()`
- **Font management**: Centralized terminal font selection via `windows_get_terminal_font()`
- **Lifecycle**: `windows_init()` builds all UI regions; `windows_deinit()` tears down before rotation rebuild
- **Public accessors**: Individual window objects accessible via getter functions for event callback registration
- **Works with display.c**: Queries `display_get_width()`/`display_get_height()` for current resolution
- **Delegates to header.c**: Header region creation delegated to `header_init()`/`header_deinit()`
- **Scrollable transcript**: The TRANSCRIPT region is a scrollable container holding a span
  group sized to its exact content height. New output follows the view only when it is near
  the bottom (`P4_CONFIG_TRANSCRIPT_SCROLL_FOLLOW_PX`); `windows_force_scroll_transcript_to_end()`
  pins the next repaint to the bottom (used on command submission), and
  `windows_scroll_transcript_by()` / `windows_scroll_transcript_to_top()` page it from the
  input-row `Up`/`Dn` buttons, the USB keyboard PageUp/PageDown, and the USB mouse wheel.
  The incremental span append keeps the render cost bounded, and an explicit-content-height
  child avoids the LVGL scrollable-container-with-LV_SIZE_CONTENT layout loop.
- **Editor surface**: the modal `edit` editor renders into the SAME transcript
  container, which stays visible at the transcript-region height while the
  editor hides the shell span group inside it. This keeps the editor area
  exactly as large as the shell transcript and the keyboard at the bottom (LVGL
  flex skips hidden children, so hiding the container would collapse it).
  `windows_refresh_editor_surface()` re-applies the region height on entry and
  keyboard show/hide; `windows_debug_editor_layout()` and
  `windows_editor_surface_height_ok()` make the geometry visible/verifiable.

### Header Module (components/header)

Passive, display-only module that owns the fixed top bar:

- Non-scrollable LVGL flex-row container
- Resolution-scaled height (display_height / 15, clamped 32-56px)
- Status icons (left-to-right): Wi-Fi, Bluetooth, USB, SD, plus a conditional
  activity indicator `A` (shown only while a C6 OTA or a background job runs)
- System panel (far right): MEM (free heap), CPU (bar + percentage), BAT (bar + percentage)
- Two status styles (`P4_CONFIG_HEADER_STATUS_STYLE`): verbose **words**
  (`WiFi HI`, `USB ON`, `SD ON`) or compact colored **glyphs** (`W BT U S A` and
  `M C B`) that hand the reclaimed width to the notification area. Both styles
  color by state: green healthy, amber degraded, red off/failed, muted absent.
- State classification is pure and centralized in `components/header/header_status.c`
  (glyph + tone + thresholds; the Wi-Fi HI/MID/LOW/WEAK label, the memory/CPU/battery
  healthy-warn-critical thresholds, and the on/off/error rules all live there once).
  `header.c` owns the widgets and maps the tone to `theme.text`/`warn`/`err`/`text_muted`.
- Center area shows the local clock (`time_format_hm()`, `"--:--"` until SNTP sync)
  when idle, and the active notification otherwise.
- Notifications are queued FIFO with a severity (`header_notify_queue.c`, pure and
  unit-tested); `header_notify(level, text, timeout)` colors info/warn/error, and an
  empty text flushes the queue. The queue reuses one persistent display timer.
- The poll cadence is adaptive: the pure `components/header/header_refresh.c`
  chooses the next interval from the situation (idle display-off wake, OTA/bg job,
  Wi-Fi bring-up, startup, clock minute boundary, idle-off deadline); `shell`
  assembles the inputs and `main` reschedules its single timer. Expensive
  telemetry is separately throttled by `P4_CONFIG_HEADER_TELEMETRY_PERIOD_MS`.
- Tap an indicator to show a one-line detail in the notification area; long-press
  runs the full status command through `header_register_status_action()`, registered
  by `command_init()` (the header stays a command-free leaf).
- Battery always visible — shows "BAT N/C" when ADC is not connected
- All system panel values dynamically linked to FreeRTOS runtime statistics
- CPU usage calculated from FreeRTOS idle task runtime counter deltas
- All public functions use LVGL async dispatch (safe from any task context)
- SD icon shows persistent state (NO/INS/ON/ERR)

### Clock Module (components/clock)

Leaf component that owns the C-library system clock, the timezone, the SNTP
client, and the time/date shell commands:

- **Clock API** (`clock.c`): `time_init()`, `time_start_sntp()`,
  `time_force_resync()`, `time_is_initialized()`, `time_is_synchronized()`,
  `time_get_local()`, `time_get_utc()`, `time_get_unix()`,
  `time_get_uptime_sec()`, `time_get_uptime_formatted()`,
  `time_get_formatted()`, `time_get_formatted_utc()`,
  `time_format_hm()` + the pure `clock_format_hm_snapshot()`, `time_is_set()`,
  `time_set_timezone()`, `time_get_timezone()`, `time_get_timezone_label()`,
  `time_set_utc_offset()`, `time_get_ntp_server()`.
  `time_is_set()` is true after an SNTP sync OR a manual `date`/`time` set
  (unix time at or above `P4_CONFIG_CLOCK_VALID_EPOCH`), which is what the
  header clock uses to choose between a real time and `--:--`.
- **Automatic timezone** (no hardcoded zone): `time_set_utc_offset(seconds, label)`
  builds the POSIX TZ string from a network-detected UTC offset ("UTC-2" for +2h,
  "UTC-5:30" for +5:30) and keeps the IANA label for display. The lookup itself is
  `networking_time_detect()` (components/networking, the sole HTTP owner) driven by
  the command layer's `timesync` task (`command_time_auto_sync`), which is kicked
  off once Wi-Fi associates and re-runs every `P4_CONFIG_TIMEZONE_RESYNC_SECS` so
  DST and travel stay correct. It NEVER runs on the LVGL task.
  SNTP uses `P4_CONFIG_NTP_SERVER`; the timezone is a POSIX TZ string
  (`P4_CONFIG_TIMEZONE_BYTES` max). `time_start_sntp()` is designed to run once
  lwIP is ready; `time_force_resync()` (used by `sntp sync`) restarts the
  client for an immediate exchange.
- **Command surface** (`clock_commands.c`): the `date`, `time`, `timezone`, and
  `sntp`/`ntpsync` command bodies live here. The clock component stays a leaf
  (shell -> clock), so the commands render through a `clock_host_ops_t` table
  registered by `command_init()`; each entry maps one-to-one onto the shell
  print/record helpers, keeping the on-screen output identical to a command in
  `command.c`. The table is NULL-checked, so the surface degrades gracefully
  before registration.
- **`date` / `time`** with no argument print the full clock panel (local, UTC,
  Unix timestamp, timezone, uptime, NTP sync status); the DOS-style set forms
  (`date MM-DD-YYYY`, `time HH:MM[:SS]`) update the C-library clock via
  `settimeofday`. `timezone [TZ]` shows or sets the POSIX TZ string.
  `sntp|ntpsync [sync]` shows NTP status or forces a re-sync.

### ANSI/VT Module (components/ansi)

Provides SGR (Select Graphic Rendition) escape sequence processing for colored terminal output:

- **16-color palette**: PowerShell-inspired color scheme with standard and bright variants
- **SGR parsing**: Full ESC[...m sequence parser with state machine tracking
- **Text attributes**: Bold, dim, italic, underline, blink, reverse, hidden, strikethrough
- **Format string builder**: `ansi_format()` with `@`-prefixed color/attribute specifiers
- **ANSI-to-plain stripping**: `ansi_strip_to_plain()` for plain text/history; the on-screen
  transcript keeps the ANSI and renders per-colour spans (`lv_spangroup`) via `ansi_process_text()`
- **UART pass-through**: Raw ANSI codes forwarded to serial terminal for native rendering
- **Configurable palette**: All 16 colors configurable via `P4_CONFIG_ANSI_*` macros
- **Runtime palette modification**: `ansi_set_palette_color()` for dynamic color changes
- **Thread safety**: Palette is read-only after init; runtime modifications not thread-safe by design
- **Semantic palette** (`ansi_palette.h`): the single source of truth for what colour each
  category of shell output uses. Defines named `SH_*` macros — `SH_HEAD`, `SH_LBL`, `SH_OK`,
  `SH_ERR`, `SH_WARN`, `SH_MUTE`, `SH_VAL`, `SH_NUM`, `SH_PATH`, `SH_DIR`, `SH_FILE`, `SH_EXE`,
  `SH_LINK` (hyperlinks: bright cyan + underline), and the subsystem accents — that expand
  to the `@`-specifiers above. Commands compose output from these names rather than choosing
  colours, so the shell is consistent by construction and a palette change is a one-file edit.
  The macros are plain string literals, so the header adds no dependencies and the ansi module
  stays a leaf. OSC 8 hyperlink sequences (`ESC ] 8 ;; ...`) are dropped by every ANSI parser,
  so only the label reaches LVGL spans, plain buffers, and redirect captures.
- **Full printf compatibility**: `ansi_format()` passes captured specifiers to `snprintf`
  verbatim, so flags, width, precision, and `l`/`ll` length modifiers all behave as in printf.
  Column-aligned reports such as `chkdsk` and `dir` depend on this.

### Networking Module (components/networking)

The single owner of every ESP-Hosted and esp_wifi_remote call in the firmware. Only the
official Espressif path is used — `espressif/esp_hosted` for the transport and
`espressif/esp_wifi_remote` for the Wi-Fi API — with no custom RPC, no alternative
transport, and no re-implemented control plane.

**Ownership rule**: no `esp_hosted_*`, `esp_wifi_*`, `esp_netif_*`, or NimBLE call may
appear outside `components/networking/`. The one sanctioned exception is
`components/c6ota/`, which drives `esp_hosted_slave_ota_*` because co-processor firmware
update is its entire purpose. Consumers that need networking state — the header bar,
`sysinfo`, `debug`, and the command handlers — use the module's status helpers.

**Canonical initialization order.** `networking_wifi_start_runtime()` performs these
steps in exactly this order; the order is load-bearing, not stylistic:

1. `esp_hosted_init()`
2. `esp_hosted_connect_to_slave()` — the SDIO link must exist first, because
   `esp_wifi_init()` is the esp_wifi_remote shim and has no peer until the slave is up
3. Version compatibility gate — refuse to continue on a mismatched C6, since proceeding
   produces failures far harder to diagnose
4. `nvs_flash_init()` with erase-and-retry — `esp_wifi_init()` persists calibration there
5. `esp_netif_init()`
6. `esp_event_loop_create_default()`
7. `esp_netif_create_default_wifi_sta()`
8. `esp_wifi_init()` via esp_wifi_remote
9. Event handler registration
10. `esp_wifi_set_mode(WIFI_MODE_STA)` — station only, always
11. `esp_wifi_start()`

Hosted NimBLE is brought up separately and lazily by `bluetooth.c`, which receives the
same host callback surface during `networking_init()`.

**Default STA runtime** is enforced at two levels: the code always sets `WIFI_MODE_STA`, and
the default runtime is station-only; `CONFIG_ESP_WIFI_SOFTAP_SUPPORT` /
`CONFIG_WIFI_RMT_SOFTAP_SUPPORT` are compiled in for the captive portal and
`chat host on` (board-to-board APSTA). Neither is enabled at boot by default. The AP path is enabled only by those opt-in flows so
the AP path is not compiled in. Both symbols matter because esp_wifi_remote mirrors the
Wi-Fi Kconfig under its own `WIFI_RMT_` prefix.

- **Wi-Fi startup**: Background task on boot, version compatibility gate against C6 firmware
- **Hosted transport**: ESP32-C6 over SDIO (CLK=18 CMD=19 D0=14 D1=15 D2=16 D3=17, reset GPIO54)
- **Version gate**: Reads C6 hosted firmware version after SDIO link up; refuses Wi-Fi init if major/minor mismatch
- **Event handling**: WIFI_EVENT and IP_EVENT handlers for connection state tracking; the
  STA_CONNECTED handler also records `s_wifi_associated_at_us` so `wifi status` can report
  association uptime
- **Command dispatch**: `wifi status|scan [/b]|diag|connect|disconnect` with password masking,
  plus the persistent known-network commands `wifi known|save|forget|clear known|preferred`
  (all set ERRORLEVEL via the `esp_err_t` returned by `networking_handle_wifi_command()`).
  `wifi status` prints a multi-line colour-coded report (SSID, BSSID, channel, RSSI, PHY mode
  + bandwidth, IPv4, netmask, gateway, DNS, uptime); `wifi scan` returns results sorted by RSSI
  in aligned columns capped at `P4_CONFIG_WIFI_SCAN_LIMIT`, and `wifi scan /b` emits bare SSID
  lines that stay uncoloured so redirected output is machine-parsable.
- **Known Wi-Fi networks** (`wifi_known.c`): a persistent list of previously-used networks on
  the SD card (`sd:/WIFI.KNOWN`, plain text, hand-editable). The in-memory cache is loaded and
  saved through the guarded storage session API (`shell_sd_begin`/`shell_sd_end`) and tolerates
  failure at every step — no SD card, mount failure, missing/corrupt file, read-only or full
  disk all degrade to an empty list / non-OK return without crashing or blocking boot. The file
  is rewritten atomically (temp + rename) with the storage free-space pre-check and
  partial-file cleanup. On boot with `WIFI_AUTOCONNECT=ON`, the background task scans and
  connects to the best visible known network (preferred / highest priority / strongest RSSI),
  falling back to the classic single-credential path when the list is empty. Successful
  connections auto-update the list when `P4_CONFIG_WIFI_KNOWN_AUTOSAVE` is set. Passwords are
  stored in the file but never printed to the transcript, history, or debug log.
- **Ping**: `networking_wifi_ping()` runs a classic ICMP echo over the lwIP `esp_ping` session
  (this module is the sole owner of the lwIP surface). Resolves the target with `getaddrinfo`,
  prints reply lines and a DOS-style statistics summary, and returns an `esp_err_t` the
  dispatcher maps onto ERRORLEVEL. The session runs on its own task; the worker task blocks for
  a strictly bounded total (`count` x (timeout + interval) + margin).
- **DNS**: `networking_wifi_dns_lookup()` resolves A records through lwIP `getaddrinfo` and
  prints the IPv4 list (bounded by `P4_CONFIG_DNS_RESULT_LIMIT`), also errorlevel-aware.
- **HTTP client (`httpget` / `wget`)**: `networking_http_get()` performs a simple HTTPS or
  HTTP GET over `esp_http_client` (the same stack c6ota uses for firmware downloads), with
  the certificate bundle attached for `https://`, a bounded timeout, redirects following
  `P4_CONFIG_HTTP_FOLLOW_REDIRECTS`, the User-Agent from `P4_CONFIG_HTTP_USER_AGENT`, and the
  body buffered in PSRAM up to `P4_CONFIG_HTTP_MAX_BODY_BYTES`. It prints the response header
  (status / content-type / size) with semantic colours and returns the body for the command
  layer to print or save to SD; the return value maps onto ERRORLEVEL (0 = HTTP 2xx). A
  `user:pass@` URL prefix enables HTTP Basic auth (`networking_http_url_has_userinfo()`).
  The same fetch core has a quiet (no-transcript) mode used by
  `networking_time_detect()`, which resolves the local UTC offset + IANA zone for
  the clock's automatic timezone detection (`P4_CONFIG_TIMEZONE_URL`).
- **HTTP file server (`httpd`)**: `components/networking/http_server.c` is the sole owner of
  the `esp_http_server` surface. It serves the SD card (`BSP_SD_MOUNT_POINT`) with HTML
  directory listings, file streaming through a heap read buffer, optional Basic auth
  (`P4_CONFIG_HTTPD_AUTH_*`, constant-time compare of the decoded `Authorization` header),
  and `..` path-traversal rejection. Lifecycle is tied to Wi-Fi events: the
  `networking_httpd_maybe_autostart()` hook fires on `IP_EVENT_STA_GOT_IP` and
  `networking_httpd_maybe_stop()` on `WIFI_EVENT_STA_DISCONNECTED`. Resource limits
  (`P4_CONFIG_HTTPD_*`) bound sockets, backlog, task stack, timeouts, block size, and the
  listing cap. Output goes through the networking host ops like every other module file.
- **Network diagnostics (`netstat` / `ipconfig`)**: `components/networking/netdiag.c` walks
  the lwIP `netif_list`, the DNS servers (`dns_getserver`), and the TCP/UDP PCB lists
  (`tcp_active_pcbs`, `tcp_tw_pcbs`, `tcp_listen_pcbs`, `udp_pcbs`) read-only under the
  TCP/IP core lock (`LOCK_TCPIP_CORE()` when `LWIP_TCPIP_CORE_LOCKING`, no-op otherwise),
  capped by `P4_CONFIG_NETSTAT_ROW_MAX`.
- **Event service (`net`)**: `components/networking/netsvc.c` owns the ONE persistent client
  connection — a single lazy task speaking MQTT 3.1.1 (pure packet codec `mqtt_codec.c`,
  plaintext LAN). It connects with keepalive + backoff reconnect, resubscribes its RAM
  filter table, flushes the SD outbox (`sd:/NET/OUTBOX/`) oldest-first on PUBACK, and leaves
  the session idle (not torn down) while Wi-Fi is down or an OTA owns flash. Inbound
  `$pim/db/<name>` / `$pim/alarms` payloads merge newer-wins through `components/pim/`
  (lock-gated, size-capped); all other topics reach batch through the registered
  `netsvc_host_ops_t.execute_async` hook (the `/onmsg` line, with `$NET_TOPIC`/`$NET_LEN`)
  and the last-message slot (`net msg`). Broker state is public API in `netsvc.h`; the verbs
  live in `components/command/netsvc_commands.c` and native apps use `applib_msg.h`.
- **OTA hooks**: `networking_wifi_wait_for_ota()`, `networking_wifi_shutdown()`, capture/restore state
- **Boot restore**: Automatic Wi-Fi restore after normal boot and after successful `c6ota`
- **Diagnostics**: Transcript-facing status + scan output via `wifi diag`
- **Status accessors**: `networking_wifi_is_connected()`, `networking_wifi_state()`,
  `networking_wifi_state_string()`, `networking_wifi_last_error()`, and
  `networking_wifi_get_rssi()`. The RSSI accessor is what keeps the header status bar
  from calling `esp_wifi_sta_get_ap_info()` directly; it also skips the driver query
  entirely when disconnected, avoiding a needless SDIO round trip each refresh.

### Bluetooth Module (components/networking/bluetooth.c)

Owns hosted NimBLE Bluetooth on ESP32-C6:

- **NimBLE VHCI**: Bluetooth HCI transport over ESP-Hosted SDIO
- **Controller lifecycle**: Stateful - `bluetooth enable` initializes once, subsequent commands reuse
- **BLE scan**: Passive scanning with device name resolution. A scan run is bounded by
  `P4_CONFIG_BT_SCAN_DURATION_MS` (passed as the `ble_gap_disc` duration) so it always
  terminates; results are collected, sorted by RSSI strongest-first, and printed as an aligned
  `NAME  ADDRESS  RSSI` report capped by `P4_CONFIG_BT_SCAN_LIMIT` (or the optional per-run
  limit).
- **BLE advertising**: Non-connectable advertising. `bluetooth advertise on [name]` accepts a
  session-only advertising name stored in `s_bluetooth_state.session_advertise_name` (RAM-only,
  never persisted); without one the configured default device name is used. Issuing it while an
  advert is already running stops and restarts it — NimBLE rejects a second
  `ble_gap_adv_start()` with `EALREADY` — which is also how `bluetooth gatt on` switches a
  running non-connectable advert to a connectable one.
- **Host memory and lifecycle**: the NimBLE host pools come from PSRAM
  (`CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL=y`). The P4's internal DRAM is fully committed by
  the LVGL/display buffers, the ESP-Hosted SDIO transport and the USB host, so the IDF default
  (`..._INTERNAL`) leaves `ble_buf_alloc()` without a contiguous block and
  `nimble_port_init()` fails. Bring-up gets one bounded retry
  (`P4_CONFIG_BT_INIT_RETRIES`, `P4_CONFIG_BT_INIT_RETRY_DELAY_MS`) because the C6 BT service
  shares its SDIO link with Wi-Fi and can still be settling; the host task creation is verified
  through `xTaskGetHandle("nimble_host")`.
- **BLE HID host**: `bluetooth connect XX:XX:XX:XX:XX:XX` acts as a BLE central for external HID
  keyboards/mice. It stops any scan/advertising, connects (`P4_CONFIG_BLE_CONNECT_TIMEOUT_MS`),
  negotiates the MTU (`P4_CONFIG_BLE_MTU`), and discovers the HID service (0x1812) through the
  NimBLE GATT client (typed `ble_gatt_disc_svc_fn`/`ble_gatt_chr_fn`/`ble_gatt_dsc_fn` callbacks).
  It prefers the HID Report characteristic (0x2A4D) and falls back to Boot Keyboard Input
  (0x2A22); the CCC (0x2902) is written to enable notifications. Incoming reports arrive as
  `BLE_GAP_EVENT_NOTIFY_RX`, are parsed as USB-HID-compatible boot keyboard reports (modifiers in
  byte 0, up to 6 key codes in bytes 2-7), and press/release deltas are routed to the shell through
  the `networking_host_ops_t.bluetooth_keyboard_input` callback — the same `shell_usb_keyboard_input`
  path USB HID uses, so a BLE keyboard types into the prompt and auto-hides the on-screen keyboard.
  `bluetooth disconnect` terminates the connection; `bluetooth_is_device_connected()` reports
  whether a HID peripheral is attached (distinct from `bluetooth_is_connected()`, which only means
  the NimBLE host is synced).
- **RSS reader**: RSS 2.0 / Atom 1.0 / JSON Feed parsing plus conditional GET
  (`If-None-Match` / `If-Modified-Since`) and Basic/Bearer auth. Subscriptions persist in
  `sd:/RSS/SUBS.INI`, read/unread state in `sd:/RSS/READING` (a bounded 64-bit hash table),
  and OPML is the interchange format. The verb surface is `rss list|add|remove|enable|
  interval|refresh|read|open|reset|import|export|set`; item bodies render through the one
  HTML-to-ANSI path the browser uses. An opt-in background poller (`RSS_AUTOPOLL`, stack in
  PSRAM) refreshes due feeds, and `RSS_INTERVAL` / `RSS_RETENTION` / `RSS_SAVEREAD` tune it.
- **Browser memory caches**: `components/browser/` keeps two bounded LRU caches in
  PSRAM — a decoded-image cache (keyed by source URL, one hit skips the fetch *and*
  the PNG/JPEG decode) and a rendered-page cache (cells + link regions + address bar,
  restored by memcpy). `browser cache [clear]` reports and clears them.
- **Browser memory budget** (all large regions are PSRAM; internal DRAM stays the
  scarce resource):

  | Region | Where | Size |
  |--------|-------|------|
  | HTML source buffer | heap (PSRAM-backed) | ≤ `P4_CONFIG_HTTP_MAX_BODY_BYTES` (512 KB) |
  | DOM arena | PSRAM | ≤ `P4_CONFIG_DOM_ARENA_LIMIT_BYTES` (4 MB), 256 KB blocks |
  | DOM node cap | — | `P4_CONFIG_DOM_MAX_NODES` (20 000) |
  | CSS ruleset | PSRAM | ~28 KB |
  | Image source buffer | heap | ≤ 64 KB |
  | Image decode grid | heap | 80 × 40 B = 3.2 KB |
  | Image cache | PSRAM | 256 × 3.2 KB ≈ 819 KB |
  | Page cache | PSRAM | 6 × ~112 KB ≈ 672 KB |
  | History | PSRAM | 150 × 512 B = 75 KB |
  | Bookmarks | PSRAM | 32 × 576 B = 18 KB |
  | Canvas RGBA (2 max) | PSRAM | 2 × 320 × 200 × 4 B ≈ 512 KB |
  | **Total** | | **≈ 2 MB typical, ≤ 6.7 MB worst case, of the 32 MB pool** |
- **HTML5 subset (browser + one renderer)**: the browser's `dom_render.c` is the
  only cell renderer. It now handles `<main>` reader focus, raw-text
  `<script>`/`<style>`, a 32-level nesting cap (deeper subtrees flatten to
  text), CSS backgrounds (`background-color`, `background` colour,
  `background-image` page backdrop) and `<canvas>` bitmaps. Canvas 2D lives in
  `components/jsengine/js_canvas.c` (pure RGBA software rasterizer, host-tested)
  with the QuickJS bindings in `js_canvas_js.c`; the browser snapshots the
  bitmap into the same packed cell image `<img>` uses. No-JS surfaces (editor
  preview, print-to-HTML, EPUB) keep the single-pass ANSI reader and show a
  canvas's fallback content, per the HTML spec. Backgrounds are solid block
  cells in the TUI grid (marked so dumps read them as spaces); ANSI surfaces
  keep text colours only. The supported API and its WHATWG/CSS Backgrounds 3
  references are listed in [`command.md`](command.md#browser-url--back--forward--swipe-backforward--js-id--css--cache-clear--bookmark-addlistdel-).
- **Board-to-board BLE chat**: the one GATT table also carries service 0xFFF2
  (RX 0xFFF3 write, TX 0xFFF4 notify). `bluetooth chat on` registers it before
  the NimBLE host starts and advertises connectably; the peer `chat join`s,
  discovers, subscribes and writes RX. Messages are capped to MTU-3 and printed
  as plain text so remote palette escapes cannot inject colours. No Wi-Fi, AP,
  broker or cable is used.
- **Status reporting**: Colour-coded report of controller readiness, NimBLE sync state,
  advertising state (with active name), connected HID device (name/address), C6 firmware version,
  and last error
- **Shared callbacks**: Uses same `networking_host_ops_t` as Wi-Fi module

### USB Module (components/usb)

Owns ESP-IDF USB Host Library with two class drivers:

- **MSC (Mass Storage Class)**: VFS/FATFS registration at `/usb0`, mount on demand.
  Enumeration (`msc_host_install_device()`) runs with `s_usb_lock` released — it performs
  blocking SCSI transfers, and holding the module lock across them stalls every other USB
  operation behind one slow stick.
- **HID (Human Interface Device)**: Keyboard, mouse and media keys with opt-in transcript echo.
  Pointing devices run **report protocol** and their report descriptor is decoded
  (`usb_hid_layout.c`, host-tested) into button/X/Y/wheel offsets, so 16-bit axes,
  report IDs, padding and the wheel work; boot protocol has no wheel byte at all.
  A wheel notch always scrolls the transcript; the right-button edge is delivered
  as Esc (dismiss/cancel, clears the shell input) instead of being dropped.
  Cursor tracking and button-1 taps auto-enable on attach (`usb mouse cursor|click
  off` disables them for the session). Echo is coalesced to ~10 Hz so a 1 kHz
  mouse cannot bury the UI; `usb mouse desc|layout` dump the descriptor and map
  and `usb.hid.mouse.events` counts real reports.
- **Media keys**: a composite keyboard's Consumer Page (0x0C) interface is claimed
  alongside the typing interface and decoded as a 16-bit usage array or variable
  one-bit usages (`usb media layout|desc`). Volume Up/Down, Mute/Unmute and
  Play/Pause act on the audio module and raise a header notification. Only one
  keyboard and one media interface are claimed, preventing extra HID interfaces
  from exhausting DWC endpoints.
- **USB keyboard auto-detect**: Automatically detects USB HID keyboard on plug-in; routes keystrokes to CLI input line via `shell_usb_keyboard_input()` bridge
- **Full US key map**: 60+ USB HID key codes including symbols, keypad, navigation, function keys, and modifier-aware shifted characters
- **On-screen keyboard auto-hide**: hidden only after a USB keyboard interface has
  actually sent a key (`usb_keyboard_input_seen()`), not merely enumerated. A
  composite mouse with a macro-key collection therefore does not take the OSK away;
  the keyboard is restored on detach.
- **External input mode API**: `keyboard_set_external_input()`, `keyboard_force_visible()`, `keyboard_clear_force_visible()`
- **Input callback**: `usb_register_keyboard_input_callback()` for shell CLI integration
- **Public key mapping**: `usb_key_to_ascii_full()`, `usb_key_name_full()` for external consumers
- **Command family**: `usb status|ls|keyboard on|off|mouse on|off|desc|layout|cursor <on|off>|click <on|off>|move <x> <y>|click [ms]` (cursor/click share one display-owned pointer with BLE; `usb status` reports `usb.hid.mouse.ptr` and counters; `move`/`click [ms]` simulate the pointer over serial for the harness)
- **USB DMA memory**: the P4 USB-DWC transfer descriptors and URB buffers are
  allocated from PSRAM (`CONFIG_USB_HOST_DWC_DMA_CAP_MEMORY_IN_PSRAM=y`); the
  internal DRAM left by the display/hosted radio otherwise makes the first HID
  pipe allocation fail with `HCD Pipe alloc error: ESP_ERR_NO_MEM`.
- **Bounded output**: Directory listings and file previews mirror SD command style
- **Transcript integration**: Uses dedicated host bridge functions in main.c

### TLS Trust Store Module (components/certs)

Manages a certificate store on the SD card and loads user-provided CAs into the
mbedTLS global CA store:

- **SD certificate store**: PEM and DER files in `sd:/CERTS/`; auto-created on
  first boot; `certs` command manages add/remove/rebuild/reload/clear
- **Global CA store**: `certs_load_sd_store()` scans the CERTS directory,
  concatenates PEM files into a PSRAM buffer, and registers the result with
  `esp_tls_set_global_ca_store()`. httpget and c6ota prefer this user store
  and fall back to the compiled-in Mozilla certificate bundle.
- **Boot hook**: `boot_on_sd_first_mount()` calls `certs_load_sd_store()` so
  the trust store is ready before any HTTP client runs.
- **Bundle rebuild**: `certs rebuild` concatenates all .pem files into
  `sd:/CERTS/BUNDLE.PEM` for fast loading.
- **Command family**: `certs info|list|add|remove|rebuild|clear|reload`

### C6 OTA Module (components/c6ota)

Owns the full ESP32-C6 firmware update workflow:

- **Source parsing**: `sd:/path`, `/sdcard/path`, `http[s]://url`, or `default`
- **Default resolution**: LFN-safe SD root lookup for `esp32c6_hosted_slave.bin` or `network_adapter.bin`
- **HTTP download**: Uses `esp_http_client` with Wi-Fi readiness wait
- **Image validation**: ESP-IDF app magic `0xE9` + ESP32-C6 chip ID `0x000D`
- **Factory warning**: C6 firmware `v2.3.0` requires one-time standalone tool first
- **Confirmation flow**: Exact prompt `WARNING: This will reboot the C6. Type YES to continue`
- **Transfer**: 1200-byte chunks over ESP-Hosted SDIO in Wi-Fi-off mode
- **Progress**: `C6 OTA: XX% (YYYY KB / ZZZZ KB)` every 5%
- **Wi-Fi management**: Stop before transfer, restore on failure, request post-OTA restore on success
- **Hosted transport**: Kept alive during transfer (no `esp_hosted_deinit()` to avoid assert)

### Modal Runtime (components/modal)

Shared session loop and input-routing layer for every native modal surface
that takes over the shell display area. The editor was the first surface;
`dialog`, `list`, `ask`, `browse`/`filebrowser`, `view`, and `hexview` are
built on the same runtime (v0.35.0: 6 surfaces).

- **`modal.c`** owns the active surface pointer, the event group used for
  open/service/close handoffs, and the USB/serial input dispatch. Only one
  surface is active at a time; the shell core routes input through the generic
  `shell_command_ops_t.modal_*` hooks rather than surface-specific hooks.
- **`modal_surf.c`** provides ready-made batch-accessible surfaces:
  - `dialog` — one- or two-button message box (ERRORLEVEL 0/1/255).
  - `list` — scrollable selector returning a 0-based index (or the label via
    `/v:NAME`).
  - `ask` — text prompt with on-screen and USB keyboard support; stores the
    answer in `ASK_RESULT` (or `/v:NAME`), with `/p` password masking.
  - `browse` (`filebrowser`) — SD file picker (`BROWSE_RESULT`/`/v:NAME`, 0/1).
  - `view` — text viewer pager for SD files (20 lines/page); `.bmp`/`.dib`
    route to the image viewer and `.md`/`.html` render (through the markdown
    renderer / HTML reader, ANSI stripped) via the `components/filetype/`
    registry. `--raw` keeps the source.
  - `image` — fit-to-screen BMP/PNG/JPEG viewer (`image show`/`view`/`open`):
    reuses the one image path (`components/gfx` BMP, `components/imgdec`
    PNG/JPEG), decodes straight to a fit-to-screen RGB565 `lv_canvas` (source
    never materialized), `Esc`/`q`/Close. `image show /vga` presents through the
    one indexed 256-colour canvas.
  - `hexview` — 16-byte hex dump pager for SD files.
  - **One image path:** BMP is owned by `components/gfx/`; PNG and JPEG by
    `components/imgdec/` (LodePNG / TJpgDec, the decoders LVGL already
    compiles). A caller routes by `imgdec_probe()`'s format, never by a local
    magic-byte sniff, and never adds a second decoder for any of the three.
  - All accept `/t:secs` to auto-cancel: each surface starts a FreeRTOS
    one-shot timer in `open` that fires `MODAL_EVENT_CLOSE_REQUEST`, so an
    unattended batch script can never hang on a dialog.
  - **Declarative screens:** `screen run <file.frm>` (in
    `components/command/screen_commands.c`) renders one flat-`KEY=VALUE`
    screen through the existing verbs — dialog/list/ask/form/menu/browse/
    view/hexview/image-show via argv synthesis,
    so no surface is implemented twice. `screen info` describes without UI.
  - **Declarative flows:** `screen flow <file.flow>` walks a flat
    `KEY=VALUE` navigation graph whose steps point at `.FRM` files, so a
    multi-screen app needs no hand-written `goto` web. Routing is the pure
    `screen_flow_select()` (file-order first match on `*`/`err:`/`val:`),
    bounded by `P4_CONFIG_SCREEN_FLOW_ITER_MAX` and honoring the foreground
    break. Each step calls `shell_command_screen()` for its `.FRM`, so screen
    rendering stays in exactly one place.
  - **Screen capture:** a modal blocks the command worker for its whole
    lifetime, so the bare `screenshot` command is handled by the console-reader
    task instead — `shell_command_ops_t.modal_console_command` (registered by
    `command_init()`) is tried before the surface's serial handler, and runs the
    streaming capture (`shell_command_screenshot`) on the reader task. This is
    what lets the host capture an open modal. Only the no-argument form is
    claimed; `screenshot <file>` still queues to the worker.
  - `surf_create_container()` scrolls the new panel into view because the
    surface aliases the scrollable transcript container; without it a transcript
    scrolled to its newest output would leave the panel off-screen above the
    viewport.

### TUI Module (`components/tui` + `windows` + `ansi` + font)

Hardware-verified on COM11 (v0.35.1, final TUI state: flash, boot `1024x510` transcript rect, extensive serial `draw`/`color`/`locate`/`dialog`/`list`/`ask`/`browse`/`view` with no abort/watchdog/overlap):

- **Cell buffer** (`components/tui/tui.h` `tui_cell_t { char utf8[4]; uint8_t fg/bg/attr; }`, `components/tui/tui.c` `tui_cell_set` via `strncpy`): logical grid starts at `P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` (`80×25` `p4minishell_config.h`, DOS parity) and follows the panel aspect at runtime (`tui_get_cols()`/`tui_get_rows()`: 80 columns kept while a committed cell fits them, extra height becomes rows); it is a heap cell buffer (PSRAM preferred, `heap_caps_malloc MALLOC_CAP_SPIRAM`) with fg/bg/attribute per cell. Clamped to the logical grid, never to pixels; each cell holds full UTF-8 (3-byte box glyphs). Previously `utf8[2]` truncated box draws — fixed to `utf8[4]`.
- **Drawing primitives** (`components/tui/tui.c` `tui_draw_box`, `components/tui/tui.c` `tui_draw_line`, `components/tui/tui.c` `tui_fill`, `components/tui/tui.c` `tui_print_at`): `tui_draw_box` honors `single`/`double`/`rounded` via `SH_BOX_*` UTF-8 (`SH_BOX_TL`/`TR`/`BL`/`BR`/`H`/`V` vs `SH_BOX_TL2`/`H2`/`V2` vs `SH_BOX_TLR`/`TRR`/`BLR`/`BRR`) and optional centered title; `tui_draw_line` honors `single`/`double`/`heavy`; interior cleared; all via `tui_cell_set`.
- **Flush / color** (`components/tui/tui.c` `tui_flush`): coalesces cells by fg, emits `#RRGGBB ` prefix per fg run using `ansi_get_palette_color` (`components/ansi/ansi.c`) PowerShell palette (no duplicate palette), wraps run UTF-8 and `#` suffix, rows joined by `\n`, set via `lv_label_set_text` on `s_tui_label` (`lv_label_set_recolor true`) under `lvgl_port_lock`. Default fg 16 emits no tag. `tui_set_default_color` (`components/tui/tui.c`) backs `color`; `tui_set_cursor` (`components/tui/tui.c`) backs `locate`.
- **Live region mapping**: TUI uses its own `s_tui_container`/`s_tui_label` inside `windows_enter_tui_mode()`/`windows_exit_tui_mode()` (`components/windows/windows.c`). The transcript container is an **app surface** (see "App surfaces" below): the window manager pins it to the surface origin, drops its padding, suppresses transcript follow-to-bottom and auto-hides the on-screen keyboard while the app owns it. `tui_apply_layout()` (`components/tui/tui.c`) maps the live logical grid (80 columns where a committed cell fits them, with extra panel height as rows, chosen by the pure `tui_grid_resolve()`) onto the live transcript region by picking the largest committed cell font that fits (`components/tui/tui_fonts.c`, generated by `tools/gen_tui_font.py`: 12x24 for fullscreen, 12x20 windowed, plus 10x16/8x12/8x8 fallbacks), sizing the label to the exact grid and centring it (glyph-aware centering: each cell font's advance is measured and the grid is pixel-centered; title background is an overlay label synced at flush); it re-runs on keyboard show/hide, fullscreen and rotation via the window manager's surface-layout callback, reflowing the grid in place when the panel aspect changes. Header kept visible by default; `tui_enter_fullscreen`/`tui_exit_fullscreen` (`components/tui/tui.c`) call `windows_set_fullscreen`/`header_set_visible` to hide the header completely when fullscreen. `tui status` reports the transcript rect, the app viewport the grid is resolved against, live cols/rows, fullscreen, and bound cell font `WxH (slot N of M)` or `(unbound)`.
- **Fullscreen**: global `draw fullscreen on|off` and per-app `tui fullscreen on|off` both route to `tui_enter_fullscreen`/`tui_exit_fullscreen`; `windows_is_fullscreen()` guards state. Keyboard scaling remains dynamic via `windows_notify_keyboard_visibility` even when header is hidden.
- **Prompt**: all inputs honor `shell_prompt_render_plain()` (`components/shell/shell.c`): `main/main.c` input line echo `SHELL_PROMPT` → `shell_prompt_render_plain()`, `components/modal/modal_surf.c` `ask` placeholder + `keyboard_bind_textarea` (`components/keyboard/keyboard.c`), shell echo situational color (`SH_PROMPT`). `PROMPT=` template (`$p $g` etc) renders everywhere.
- **Font** (`managed_components/lvgl__lvgl/src/font/lv_font_unscii_16.c`, `sdkconfig.defaults` `CONFIG_LV_FONT_UNSCII_16=y`): extended `unscii_16` in-place with box-drawing U+2500-U+257F (128 glyphs) and symbols U+2600-U+26FF (256 glyphs), 384 glyphs total, cmaps 3, no duplication (previously the `-r` range duplicated the two blocks). `windows_get_terminal_font()` returns this font for the shell transcript. The TUI grid does **not** use it: it uses the generated cell fonts in `components/tui/tui_fonts.c` so the logical grid (80 columns, panel-derived rows) scales to the live region (the terminal font is fixed at 16 px and cannot fit 80 columns). **Double-glyph set corrected**: the `SH_BOX_*2` and `SH_BOX_*R` macros now map to true CP437 doubles (U+2550–U+256C), not duplicated singles; validated by `tui selftest` (palette + coverage + metrics).
- **Selftest**: `tui selftest` runs three pure headless check groups (`tui_selftest_palette`, `tui_selftest_coverage`, `tui_selftest_metrics`) and reports per-group PASS/FAIL with location; safe in background jobs, zero display dependency. Unit tests `test_tui_selftest_*_clean` pin clean results on both boards.
- **Batch TUI verbs**: `draw box`/`line`/`fill`/`text`/`bar`/`table`/`list`/`image`/`clear`/`window`/`cursor`/`hold`/`alt-screen`/`fullscreen`, `color`, `locate` compose on the cell buffer; the exclusive `gfx` RGB565 canvas (`pixel`/`line`/`rect`/`circle`/`show`/`image`/`load`/`blit`/`save`) and `browse`/`view`/`image`/`hexview` round out the surfaces. `draw table`/`draw list` add cursor + selection rows. `browse`/`view`/`hexview` are native pagers on the shared modal runtime (`components/modal/modal_surf.c`). `draw` auto-enters TUI (`components/tui/tui.c` `tui_init` via `windows_enter_tui_mode`) when no TUI/modal surface is active. Alt-screen `ESC[?1049h/l` save/restore is honoured when `P4_CONFIG_TUI_ALT_SCREEN` is set (`components/tui/tui.c`).
- **Screenshot debug loop** (`grab_screenshot.py --port COM11 --out out.png --crop-transcript` + `capture_tui.py`): `tui status` shows transcript rect, `grab_screenshot.py` crops to it for pixel-perfect TUI verification (used during hardware bug hunting alongside `windows_debug_editor_layout`).
- **Page-shot model** (`components/tui/tui_page_shot.c`): the rendered page a browser back/forward restores is an opaque PSRAM blob (cell grid + link regions + address bar, versioned by dimensions and carrying its own total size). The model is hardware-free and reaches the live page only through the optional `tui_page_shot_view_ops_t` the view registers (`browser_cache.c` stores these blobs); `tui.c` keeps the live page, its lifecycle and the LVGL plumbing. The host lane compiles it, so `test_browser_cache` covers the cache blob accounting on a PR.
- **Essential features implemented**: window stack (nested `tui_draw_box` with title), fullscreen (global + per-app header hide), color (`tui_flush` per-fg recolor), prompt (unified `shell_prompt_render_plain`), screenshot debug; hardware tested without overlap (header kept unless fullscreen, TUI does not overlap shell text), no watchdog, no abort.
- Surfaces render into the dedicated TUI container and restore on `tui_deinit`/`windows_exit_tui_mode`.
- **Workspace layer** (`components/tui/tui_pane.{h,c}`): named panes with focus ring, declarative widgets, HUD region with diff rendering, and script-visible event multiplexer on the live TUI grid (80 columns on every supported panel). All fixed-capacity (no dynamic allocation). Rendering writes through `tui_draw_box`/`tui_print_at`/`tui_draw_bar` into the cell buffer, then `tui_flush()` pushes to LVGL. The command layer resolves env vars and passes concrete values into the workspace layer (leaf layering: workspace never calls `shell_env_get`/`shell_execute_command`). Verbs: `wig` (widgets), `pane`, `hud`, `key`, `tap`, `event`, `trace`, `prompt`. `draw /flip` is the compositing entry point. `theme /hud` sets the HUD band palette. 17 `P4_CONFIG_WS_*` config macros.
- **Modal layer** (`components/tui/tui_modal.{h,c}`): typed mode frame stack, multi-stroke keymaps with leader keys, nested blocking dialogs with return values, mode-scoped state bags with transition guards, and macro record/replay. All fixed-capacity. Label execution and env access routed through command-layer callbacks (`modal_layer_init()`). Verbs: `mode`, `mbind`, `mcmd`, `mdialog`, `guard`, `scope`, `palette`, `mmacro`, `pending`, `mstatus`, `repeat`, `cancel`, `buffer`. 18 `P4_CONFIG_MODAL_*` config macros.

#### App surfaces (foreground TUI + gfx viewport)

A foreground batch app (the TUI cell buffer or the `gfx` RGB565 canvas) owns the transcript region through the window-manager **app surface** API (`components/windows/windows.h`: `windows_enter_app_surface()` / `windows_exit_app_surface()` / `windows_get_app_viewport()` / `windows_set_surface_layout_cb()` / `windows_refresh_app_surface()`):

- **Placement**: the transcript container is scrollable and normally parked at the bottom of the scrollback, which draws any child above the viewport. Entering the app surface pins the container to the surface origin, drops its padding and suppresses transcript follow-to-bottom (`windows.c`) so the app is visible immediately (V9). Leaving it restores the shell surface.
- **Keyboard**: the on-screen keyboard is auto-hidden on entry and restored on exit if it was visible, so the app gets the full region; showing it again re-runs the surface layout (V9).
- **Scaling**: the surface registers a layout callback that re-maps it to `windows_get_app_viewport()` on every keyboard/fullscreen/rotation change. The TUI re-maps its `80x25` grid to the region (cell fonts, above); the `gfx` canvas is scaled with a uniform "contain" `lv_image_set_scale` and centred (V10).
- **Rotation**: the display rebuild path (`main.c` `shell_build_ui`) calls `command_close_foreground_surfaces()` after `shell_request_abort()`, so an open app is closed gracefully (with a shell errorlevel) instead of being destroyed underneath its owner; the UI then rebuilds at the new resolution.

### Editor Module (components/editor)

Implements the DOS-style `edit` command as a reusable modal surface on the
shared modal runtime (see SDK.md, "Modal app surfaces").

- **`editor_doc.c`** owns the byte-preserving document model: heap lines with
  exact lengths, CRLF/LF EOL tracking, cursor/selection state, snapshot
  undo/redo (`P4_CONFIG_EDITOR_UNDO_DEPTH`), word navigation, delete
  line/EOL, pure find/replace helpers, the four syntax lexers
  (`editor_lex_batch` / `_markdown` / `_json` / `_html`, all sharing
  `editor_syntax_run_t` and one emit helper), `editor_format_line_number`, the
  USB/label key maps and the word-count helper. It is hardware-free: the host
  lane compiles it, and `test_editor.c` drives it.
- **`editor.c`** is the board half: the guarded SD load/save (atomic
  temp+rename via `storage_replace_file()`, `.bak` kept — a failed save leaves
  the original untouched), the DMA bounce-buffer loader, the dirty-buffer
  autosave spill to `sd:/tmp/edit/`, template seeding, and the modal session on
  the command worker (load, open the view via `lv_async_call`, service save
  requests, wait for quit — file I/O never runs on the LVGL task).
- **`editor_spell.c`** is the pure spellcheck core (wordlist sets, lookups,
  tokenizer, session ignore list, validation); **`editor_spell_sd.c`** carries
  the two SD-backed overlay writes (`spell learn` / `spell forget`).
- **`editor_view.c`** owns the LVGL surface. It renders one row per document
  line into a dedicated span group (with syntax colours applied through the
  per-syntax lexers `editor_lex_batch` / `editor_lex_markdown` /
  `editor_lex_json` / `editor_lex_html`, all sharing `editor_syntax_run_t` and
  one emit helper, and a right-aligned line-number gutter via the pure
  `editor_format_line_number` helper), draws a blinking block cursor, a
  current-line highlight bar, and a selection background overlay, and
  implements an inline status-bar prompt system for Find / Replace /
  Go-to-Line / Save-As / Open / quit-confirmation. The cursor, selection, and
  touch mapping are offset by the gutter width so the caret stays byte-aligned
  with the document. A per-row cumulative width table (built with
  `lv_font_get_glyph_width`) maps byte columns to pixels and back in O(log n),
  keeping the caret and touch mapping aligned with the rendered rows. The pure
  `editor_osk_key_from_label()` table is the single label→`editor_key_t` mapper
  shared by the touch handler and `test_editor.c`, and the view selects the OSK
  Nav page on open (`editor_view_open`) and the letters page for text prompts,
  restoring Nav on commit/cancel.
- **Layout integration**: `windows_enter_editor_mode()` aliases the transcript
  container as the editor surface and the input row becomes a status bar.
  The view hides the shell's own span group
  (`windows_shell_spans_set_hidden()`) while open and restores it on close.
- **Input routing**: the editor is a surface on the shared modal runtime in
  `components/modal/`. USB keys and serial lines reach it through the generic
  `shell_command_ops_t.modal_is_active` / `modal_handle_usb_key` /
  `modal_handle_serial_line` hooks; serial lines are forwarded verbatim with the
  verbs `\q \s \f \g \o \open \u \r \all \c \b \co \w \l \p \a`. The
  keyboard's single `LV_EVENT_VALUE_CHANGED` handler in `main.c` owns mode
  switching (`abc`/`ABC`/`1#`/`Nav`) and routes every button to the shell
  input line or the active modal surface.
- **Safety**: an existing file that cannot be loaded is refused with an error
  (never opened as an empty buffer); Esc confirms before discarding unsaved
  changes; rotation during a session closes the view cleanly.
- **Large files / PSRAM**: the document and its caches (line text, line array,
  undo snapshots, width/wrap caches, span scratch, preview) go through
  `editor_mem_alloc/realloc/free` (PSRAM first). Rendering is windowed to
  `P4_CONFIG_EDITOR_RENDER_ROWS` rows with a full-height spacer holding the
  scroll range; SD load/save stream through a small internal `MALLOC_CAP_DMA`
  bounce buffer because PSRAM is not DMA-capable on this P4 build.
- **Tests**: `test/main/test_editor.c` exercises the document model and the
  batch lexer without hardware (the line-cap test builds its document with one
  multi-line insert so it stays linear).

## Hardware Configuration

### Pin Assignments

| Function | GPIO | Notes |
|----------|------|-------|
| I2C SDA | 7 | Shared bus for GT911 touch and peripherals |
| I2C SCL | 8 | Shared clock |
| I2S DOUT | 9 | Audio codec data out |
| I2S LCLK | 10 | Word-select clock |
| I2S DSIN | 11 | Audio codec data in |
| I2S SCLK | 12 | Bit clock |
| I2S MCLK | 13 | Master clock |
| SDIO D0 | 14 | ESP32-C6 hosted data lane 0 |
| SDIO D1 | 15 | ESP32-C6 hosted data lane 1 |
| SDIO D2 | 16 | ESP32-C6 hosted data lane 2 |
| SDIO D3 | 17 | ESP32-C6 hosted data lane 3 |
| SDIO CLK | 18 | ESP32-C6 hosted clock |
| SDIO CMD | 19 | ESP32-C6 hosted command |
| Power Amp | 20 | Speaker amplifier enable |
| LCD Backlight | 23 | JD9165 panel backlight PWM |
| LCD Reset | 27 | JD9165 panel hardware reset |
| Battery ADC | 53 | Battery divider sense input (2:1) |
| C6 Reset | 54 | ESP32-C6 hosted reset/enable |

### Display Timing

| Parameter | Value |
|-----------|-------|
| Resolution | 1024 x 600 |
| Pixel Clock | 80 MHz |
| H Sync | 1344 |
| H BP | 160 |
| H FP | 160 |
| V Sync | 635 |
| V BP | 23 |
| V FP | 12 |
| MIPI DSI Lanes | 2 |
| DSI Bitrate | 1000 Mbps (macro), 550 Mbps (runtime) |

### Storage

- **SD Card**: FATFS at `/sdcard`, LFN with 255-char limit, heap-backed buffers.
  On the M5Stack Tab5 the card IO rail is the P4 on-chip LDO_VO4 (channel 4,
  3.3 V); the BSP owns that channel and supplies the SDMMC `sd_pwr_ctrl_drv_t`
  itself (`board_bsp/src/bsp_storage.c`), rather than letting IDF acquire the
  channel at 0 mV and log a spurious voltage-range warning.
- **USB MSC**: VFS/FATFS at `/usb0`, mounted on demand
- **SPIFFS**: Partition `storage` at `/spiffs`, 7 MB

## Build System

### CMake Structure

- Root `CMakeLists.txt`: Sets `EXTRA_COMPONENT_DIRS` for managed components and the project's own
  components (`ansi`, `batch`, `command`, `display`, `keyboard`, `shell`, `storage`, `clock`,
  `windows`, plus `samples/whoami`), selects the board profile
  (`-DP4_BOARD=`, default `jc1060p470c`), and stages that profile's
  `board_config.h`
- `main/CMakeLists.txt`: Registers `main.c` and `p4minishell.c` with component dependencies
- `components/command/CMakeLists.txt`: Requires `batch` and `storage` in addition to `shell`
- `components/batch/CMakeLists.txt`: Requires `shell` and `storage`
- `components/storage/CMakeLists.txt`: Requires `shell`, `header`, the BSP, and `fatfs`
- `components/networking/Kconfig.projbuild`: Defines the `P4MINISHELL_WIFI_DEFAULT_*` options
  (lives with its only consumer so any project including the component gets the symbols)
- `test/CMakeLists.txt`: Standalone unit-test project. Pins `IDF_TARGET` to `esp32p4`, stages
  the active `boards/<name>/board_config.h` and `p4minishell_config.h` into the generated config directory the same way
  the firmware project does, and lists every shared component directory including `storage`
  and `batch`.
- Component `CMakeLists.txt` files: Standard `idf_component_register()` for each module

A new component under `components/` must be added to BOTH the root `CMakeLists.txt` and
`test/CMakeLists.txt`, or one of the two projects will fail to resolve it.

### sdkconfig Profile

- Target: `esp32p4`
- Flash: 16 MB, QIO mode
- Optimization: Size (`-Os`)
- PSRAM: Enabled, 200 MHz, XIP from PSRAM disabled
- ESP-Hosted: SDIO host interface, 4-bit bus (slot 1), reset GPIO 54
- Wi-Fi: STA by default (SoftAP compiled in for the opt-in portal/chat APSTA flows), WPA2, nano newlib, warn-level logging
- FATFS: LFN heap-backed, 255 chars, UTF-8 encoding
- Power: Light sleep enabled (`CONFIG_PM_ENABLE`)
- Console: USB-Serial-JTAG
- **ESP-IDF**: v5.5.6

## Runtime Constraints

- ESP-Hosted reset policy: `SLAVE_RESET_ON_EVERY_HOST_BOOTUP` (required for this hardware)
- PSRAM XIP mapping disabled (prevents flash/PSRAM overflow at link)
- Upstream LVGL sample applications are not built (image budget)
- STA-only default Wi-Fi; SoftAP is compiled in and enabled only by `wifi setup on` / `chat host on` (APSTA, TX-capped). WPA3 and enterprise remain unsupported
- Heap-backed FATFS LFN buffers (not stack)
- SD VO4 LDO explicitly acquired at 3300 mV before mounts
- No `esp_hosted_deinit()` before OTA (causes assert on esp32p4)
- Command execution on dedicated worker task (not LVGL input callback stack)
- Original command text preserved for family handlers (wifi, sd, c6ota)
- Password masking in transcript and command history
- SD directory listings bounded to 128 entries
- `sd cat` preview bounded to 8192 bytes
- **PSRAM first for UI scratch (v1.4.3).** Non-DMA UI state belongs in the
  32 MB PSRAM pool: emoji pack glyphs (TUI and LVGL caches), browser image and
  page caches, TUI page buffers, the modal runtime's macro/map/command/scope
  tables (29 KB of `.bss`, now one lazily-allocated PSRAM block), and the
  Natural Display layout grid (was an 81 KB internal `.bss`, now one PSRAM
  singleton; the valid path also leaked a second copy per render, fixed). On
  the JC1060P470C build this took static DIRAM from 396,950 bytes used /
  48,442 free (89.1%) to **286,174 used / 159,218 free (64.2%)**, with the
  image size unchanged; internal DRAM stays reserved for DMA descriptors,
  stacks, LVGL draw buffers and latency-critical paths. `tools/size_budget.py`
  enforces the recorded ceiling (+4 KB headroom) from
  `tools/harness/verify.py`.

### Boot Scripting (components/boot)

DOS-style boot configuration that runs at every boot before the interactive
prompt. Owned by components/boot (boot.c, boot.h), kept deliberately
small and free of private-state access.

- **Startup:** boot_run_startup() is called once from app_main after all
  modules (storage, batch, command, display, networking, usb) are initialized.
- **File handling:** looks for CONFIG.SYS and AUTOEXEC.BAT on the SD root.
  Missing files are generated once from built-in templates when
  P4_CONFIG_BOOT_GENERATE_DEFAULTS is set. Safe no-op with no SD card.
- **CONFIG.SYS parser:** line-oriented, case-insensitive, skips blank lines and
  REM/; comments. Classic directives: SET, PATH=, PROMPT=, ECHO ON|OFF.
  Modern: ROTATE=, BRIGHTNESS=, DISPLAY_POWER=, VOLUME=, WIFI_SSID=,
  WIFI_PASSWORD=, WIFI_AUTOCONNECT=, WIFI=ON|OFF, BLUETOOTH=ON|OFF,
  BT_ADVERTISE=ON|OFF, USB_KEYBOARD=ON|OFF, USB_MOUSE=ON|OFF,
  GPIO <n> = OUT [HIGH|LOW]. Unknown KEY=VALUE lines set a batch environment
  variable; unknown keywords without a value warn once and are skipped.
- **Application:** hardware directives execute their command-line equivalent
  through the batch pipeline (batch_boot_execute_command()), reusing existing
  validation. State-only directives use module accessors
  (networking_wifi_set_boot_credentials,
  networking_wifi_set_boot_autoconnect, batch_set_default_echo). Wi-Fi password
  is never echoed/logged. GPIO directives
  delegate to the existing gpio set safety check.
- **AUTOEXEC.BAT:** runs through the normal batch pipeline
  (shell_execute_batch_file()), cwd = SD root. Non-zero errorlevel is a warning.
- **Configurability:** all limits and names in p4minishell_config.h
  (P4_CONFIG_BOOT_*), documented in p4minishell_config.yaml under
  boot_scripting.

## Testing and frame metrics

- **Frame pacing.** The pure `gfx_frame_stats_t` core in `components/gfx`
  (`gfx_frame_stats_reset/sample/set_target_fps/avg_us/jitter_us/fps/format`)
  is the one timing implementation. Both present points sample it:
  `gfx show` (`components/command/gfx_commands.c`) and `tui_flush`
  (`components/tui/tui.c`). `gfx stats` / `tui stats` render the shared
  integer-only line parsed by `tools/p4test/perf.py`. There is no second
  timing path and no floating point in the firmware report (newlib-nano).
- **Host test framework.** `tools/p4test/` owns the serial session
  (`session.DeviceSession`), assertions (`asserts.Checklist`), streaming
  screenshots (`screenshot.capture` + a `Bmp` pixel model), SD transfers
  (`sdbridge`), performance helpers (`perf`), the `device.Device` facade, and
  the suite `runner`. Hardware suites live in `tools/suites/` and run with
  `tools/p4test_run.py`. The destructive reset/format paths drive the EXISTING
  firmware `config factory` and `format` commands; nothing is duplicated on the
  host.
- **P4Sync host companion.** `tools/p4sync/` (agent CLI + JSON-lines bridge)
  and the Windows WPF client `apps/p4sync_gui/` are consumers of that one
  harness: they reuse the same `DeviceSession`, `sdbridge`, `pim_sync` and
  screenshot path and add no second serial/framing/merge implementation and no
  firmware verb. The GUI is only a JSON client; credentials stay in the OS.
  The board-free gate is `tools/p4sync_gate.py --check` (51 checks; 22
  red canaries with `--self-test`). See
  [`tools/p4sync/README.md`](tools/p4sync/README.md) and
  [`apps/p4sync_gui/README.md`](apps/p4sync_gui/README.md); a mock pass is a
  pre-gate, never hardware sign-off (`harness.md` §0/§2.2).
- **Autonomous dogfooding.** `tools/dogfood.py` + `tools/p4test/agent.py` run a
  seedable policy that exercises the shell, files, apps, modals and animation
  surfaces, screenshots every action, and journals anomalies (panic, timeout,
  blue DSI-underrun frame, blank frame, static streak, heap decline) plus a
  Markdown report under `screenshots/dogfood/<run>/`.



---

# Source: SDK.md

# Hosted Module SDK Guide

How to extend and integrate P4MiniShell. This is the practical companion to the
[`API.md`](API.md) reference: it explains the dependency model, the
registration tables, the modal/native-app patterns, and how to add commands,
files, and boot hooks.

- **Version:** v1.7.0 (ESP-IDF v5.5.6)
- **Working rules and invariants:** [`ai-context.md`](ai-context.md)
- **Architecture:** [`documentation.md`](documentation.md)
- **User-facing commands:** [`command.md`](command.md)

Current stack/memory baselines live in `p4minishell_config.h` (documented in
`p4minishell_config.yaml`); current verified test baselines live in
[`test/README.md`](test/README.md).

## Architecture
- `main/main.c` is the application entry point: boot sequencing, LVGL event callbacks, UI construction, and the c6ota/usb host bridges. It contains no command implementations and no shell state.
- `components/shell` owns the transcript and async buffer, command history, debug log, UART 
console, the input-line prompt contract, the interactive keypress queue, the DOS prompt template engine, the boot 
banner, the system info commands, and the read-only FreeRTOS task introspection (`ps` / `tasks` / `top` via
  `shell_command_ps()`). It is split into `shell.c` (view and console), `shell_core.c`
  (hardware-free state and the statement scanner), `shell_transcript.c` (the transcript
  model behind an optional sink) and `shell_print.c` (output formatting). Put new
  hardware-free helpers in the core files so the host lane can compile them
  ([`harness.md`](harness.md) §2.2); hardware never belongs in `shell_core.c` or
  `shell_transcript.c`.
- `components/storage` owns the guarded SD session, persistent mount tracking, path resolution, FATFS conversion, size formatting, DOS wildcard matching, the RAM-only current working directory, the output-redirection writer, every DOS file command, and the hidden `.trash` recycle bin (`trash.c`) that `del`/`rd /s` move entries into and `undelete`/`trash` manage.
- `components/batch` owns the batch engine (file execution, `:label`s, `goto`, `call :label`,
  `gosub`/`return`/`on` computed dispatch, `switch` string dispatch, `for` loops incl. `for /f`/`/L`/`/A`/`/D`/`/R` and `while`, `!VAR!` delayed expansion, the
  `|` pipe operator), the RAM-only environment variables and PATH, variable expansion, errorlevel, the
  batch language commands, the `calc` float calculator (`calc.c`), and the DOSKEY-style alias table (`alias` / `unalias`, prompt-only
  expansion, SD persistence via `alias /save`).
- `components/command` owns the single dispatcher, the execution pipeline, output-redirection parsing, the worker task, the hardware commands, and the remaining system commands. The display/keyboard/windows UI query handlers live in `components/command/command_ui.c`.
- `components/ansi` owns ANSI/VT SGR escape sequence processing, 16-color palette, and format string builder.
- `components/display` owns all display hardware state: rotation, resolution, refresh rate, brightness, power management, and touch handle.
- `components/windows` owns the LVGL screen layout: named regions, dynamic scaling, rotation-aware layout, and consistent styling.
- `components/header` owns the fixed top-bar LVGL widgets for notifications plus Wi-Fi, battery, Bluetooth, USB, and SD status. Its pure classification (`header_status.c`) maps Wi-Fi/Bluetooth/USB/SD/memory/CPU/battery into tones; a connected-but-unknown-RSSI Wi-Fi link maps to the connected tone, not an error.
- `components/led` owns the status LED(s) and the auto status/event engine: a WS2812 strip on GPIO26, or the M5Stack Tab5 keyboard's two independently addressable LEDs when `BOARD_CFG_RGB_VIA_TAB5KBD` routes the frame to `components/tab5kbd`.
- `components/tab5kbd` owns the M5Stack Tab5Keyboard (expansion I2C, HID input into the shell key path, and the two RGB LEDs).
- `components/power_monitor` owns the Tab5 INA226 pack gauge (read-only measurement) and the pure charge-state classifier; charging itself is gated once at boot by `board_bsp_charge_enable(true)`.
- `components/imu` owns the Tab5 BMI270 (vendored Bosch driver): samples, gravity-based orientation, and opt-in tilt auto-rotate via an installed rotation callback.
- `components/camera` owns the Tab5 SC202CS MIPI-CSI camera through the managed `espressif/esp_video` stack (BMP still capture).
- `components/imagefmt` owns the shared BMP header writer + RGB565->BGR24 used by `screenshot`, `gfx save`, and `camera snap`.
- `components/editor` owns the DOS-style `edit` text editor: a byte-preserving
  document model (`editor.c`), a modal LVGL surface with syntax-coloured
  spans, a block cursor, a selection overlay, and status-bar prompts
  (`editor_view.c`), and a worker-task session that keeps file I/O off the
  LVGL task. It is now a surface on the shared modal runtime in
  `components/modal/`; file I/O still runs on the command worker task.
- `components/modal` owns the shared modal runtime (`modal.c`) and the
  ready-made batch surfaces `dialog`, `list`, and `ask` (`modal_surf.c`).
  It generalises the editor pattern into one session loop + input-routing
  layer used by every native modal surface.
- `components/applib` owns the native-app runtime library (`applib.h`): the
  formal app `printf`/stdout contract mapped onto the transcript (the
  redirection layer), the shared memory-allocation policy and debug-log error
  reporting, time/timer/sleep/system-info helpers, and Wi-Fi state accessors
  that route through the registered `applib_net_ops_t` table. It is a leaf
  (depends on `shell`, `clock`, `storage`, `db`, `tui` and `p4heap`, plus the FreeRTOS/heap/esp_timer IDF
  components) and never includes `networking.h`.
- `components/networking` owns hosted Wi-Fi runtime state, boot restore, diagnostics, OTA
  restore hooks, and the persistent known-network list (`wifi_known.c`, `sd:/WIFI.KNOWN`).
  The known-list module performs all SD I/O through the guarded storage session API
  (`shell_sd_begin` / `shell_sd_end`) and degrades to an empty list on any SD failure.
- `components/networking/bluetooth.c` owns the hosted NimBLE control path for Bluetooth commands.
- `components/usb` owns ESP-IDF USB Host Library bring-up, MSC VFS registration at `/usb0`, and HID keyboard or mouse debug echo.
- `components/c6ota` owns the ESP32-C6 OTA workflow and uses `components/networking` when it needs Wi-Fi readiness or restore behavior.

### Dependency direction

```
main  ->  command  ->  batch  ->  storage  ->  shell  ->  ansi, display, windows, header, keyboard, clock
                 modal <- editor
        leaves:  tui, gfx, filetype, markdown, font, db, alarm, audio, boot, c6ota, networking, usb, led, applib
```

No component may declare `main` as a requirement. When a lower layer needs something an upper
layer owns, extend the matching operations table rather than adding an include:

| Need | Table to extend | Declared in |
|------|-----------------|-------------|
| `components/shell` needs a command-owned service | `shell_command_ops_t` | `shell.h` |
| `components/batch` needs the command pipeline | `batch_command_ops_t` | `batch.h` |

See "Inverting an upward dependency" below.

## Required boot-time integration
1. Include `shell.h`, `command.h`, `ansi.h`, `display.h`, `windows.h`, `header.h`, `networking.h`, `bluetooth.h`, `usb.h`, and `c6ota.h` where those modules are orchestrated.
2. Call `shell_init()` to bring up the transcript, debug log, boot timestamp, and ANSI palette (it calls `ansi_init()` for you).
3. Call `command_init()`. It brings up `storage_init()` (current working directory, SD mount tracking) and `batch_init()` (environment table, `PATH=sd:/`, errorlevel), then registers `batch_command_ops_t` with the batch engine and `shell_command_ops_t` with the shell core. This must follow `shell_init()`. Do not call `storage_init()` or `batch_init()` yourself; both are idempotent but `command_init()` owns the ordering. Shell + command come before display on purpose: the 28 KiB worker needs one contiguous internal-RAM block and display/LVGL bring-up eats it first (bugs.md F34).
4. Call `display_init()` to initialize the display hardware and LVGL port.
5. Register the UI rebuild callback with `display_register_ui_rebuild_callback(shell_build_ui)` so rotation changes trigger full UI rebuilds.
6. Call `shell_uart_console_start()` to bring up the serial console task.
7. Call `windows_init()` (from `shell_build_ui()`) to build the LVGL shell surface (header, transcript, input row, keyboard). TUI surfaces (`dialog`/`list`/`ask`/`browse`/`view`/`hexview`) need no separate init — they reuse the shared modal runtime and `windows_enter_editor_mode()` / `windows_refresh_editor_surface()` to map the logical `P4_CONFIG_TUI_COLS`×`ROWS` (`80×25`) grid onto the live transcript region.
8. Call `c6ota_init()` once after the transcript path is ready, then register the OTA progress callback with `c6ota_register_progress_callback(...)`.
9. Build a single `networking_host_ops_t` callback table backed by the shell transcript and debug-history functions, then call `networking_init(&host_ops)`.
10. Call `usb_init()` after `networking_init(&host_ops)`, then `usb_register_keyboard_input_callback(...)`.
11. Call `time_init()` for timezone setup. Start SNTP once lwIP is up with
    `time_start_sntp()`, or let the user force it with `sntp sync`
    (`time_force_resync()`). The `date`/`time`/`timezone`/`sntp` commands live in
    the clock component and render through `clock_host_ops_t` — register it with
    `clock_register_host_ops()` from `command_init()`.
12. Start a periodic LVGL timer that calls `shell_header_status_refresh()`.

## Inverting an upward dependency
`components/shell` must never include `command.h`, and `components/batch` must never include
`command.h`. To expose an upper-layer service downward:

1. Add the function pointer to the matching ops struct (`shell_command_ops_t` in
   `components/shell/shell.h`, or `batch_command_ops_t` in `components/batch/batch.h`).
2. Implement the function in the owning module and add it to the static table inside
   `command_init()`. The implementation does not have to live in `command.c` — the `get_cwd`
   and `sd_is_mounted` hooks point straight at `components/storage/`.
3. In the consuming module, call it through the stored table and NULL-check first so the
   module still works before `command_init()` runs.

```c
/* components/command/command.c */
void command_init(void)
{
    static const shell_command_ops_t shell_ops = {
        .execute_command    = shell_execute_command,
        .get_cwd            = shell_get_cwd,            /* components/storage */
        .get_volume_percent = command_get_volume_percent,
        .sd_is_mounted      = storage_sd_is_mounted,    /* components/storage */
        .battery_read       = command_battery_read,
    };
    static const batch_command_ops_t batch_ops = {
        .execute_command = shell_execute_command,
    };

    if (s_initialized) {
        return;
    }

    storage_init();
    batch_init();

    batch_register_command_ops(&batch_ops);
    shell_register_command_ops(&shell_ops);

    s_initialized = true;
}
```

```c
/* components/batch/batch.c — every nested line goes through the hook */
static void batch_run_nested(char *command)
{
    if (command == NULL) {
        return;
    }

    if (s_command_ops.execute_command == NULL) {
        shell_transcript_append_text("batch: command pipeline is not available yet\n");
        shell_record_warningf("batch", "Nested execution attempted before command_init()");
        return;
    }

    s_command_ops.execute_command(command);
}
```

## Modal app surfaces (the `edit` pattern)

`edit` was the first native "app" that runs on top of the shell core. Since
v0.33.0 the pattern is generalised in `components/modal/`: a single shared
runtime owns the session loop and input routing, and surfaces only implement
open/service/close + input handlers. A modal app surface takes over the
transcript region and the input row,
captures every input source, and yields the shell back cleanly when it
closes. The pieces an app needs:

1. **A `modal_surface_t` descriptor.** The surface provides `open`, `service`,
   `close`, `handle_usb_key`, and `handle_serial_line` callbacks. The runtime
   creates the event group, calls `open`, services custom bits, and tears the
   surface down on `MODAL_EVENT_CLOSE_REQUEST`.
2. **A worker/LVGL split.** The surface's session runs on the command worker
   task inside `modal_surface_run()`. File I/O and waits happen there; the
   LVGL surface is opened with `lv_async_call` and every widget operation
   stays on the LVGL task. A `lv_async_call` failure path frees everything and
   returns an error, so a dead LVGL heap can never be touched.
3. **The window-manager handoff.** `windows_enter_editor_mode()` hides the
   shell input widgets and aliases the transcript container as the app
   surface; `windows_exit_editor_mode()` restores them. The app hides the
   shell's span group (`windows_get_transcript_spans()`), mounts its own
   content, and re-shows the shell output on close.
3. **Ops-table input routing.** The shell core and UART reader reach the app
   through `shell_command_ops_t` hooks (the editor registers
   `editor_is_active`, `editor_handle_usb_key`, `editor_handle_serial_line`).
   The single keyboard `LV_EVENT_VALUE_CHANGED` handler in `main.c` owns mode
   switching and routes every OSK button either to the shell input line or to
   the active app. Serial lines are forwarded to the app verbatim so text
   typed on UART is never misrouted to the dispatcher.
4. **Guarded SD I/O.** All file access goes through
   `shell_sd_begin`/`shell_sd_end`, prechecking free space and removing a
   partial destination on a failed write (the same guardrails as `copy`).
5. **A stateful status bar.** The input row becomes the app's status line; an
   inline prompt system (Find/Replace/Go-to/Save-As/confirm) reuses that bar
   instead of popping dialogs.
6. **Graceful close.** Quit signals the worker through the session event
   group; the worker tears the view down and waits for the LVGL callback
   before freeing the document. A rotation rebuild closes the view and wakes
   the worker instead of leaving dangling widgets.
7. **Pure logic, unit tested.** The document model (lines, cursor, selection,
   undo, find/replace) is LVGL-free and covered by `test/main/test_editor.c` —
   the same "pure logic in the module, hardware on the board" split the text
   tools use.

Built-in surfaces in `components/modal/modal_surf.c` — `dialog`, `list`, `ask`,
`browse`/`filebrowser`, `view`, and `hexview` (6 surfaces) — are exposed as
batch commands and demonstrate the contract. A third-party `.app` can register
its own `modal_surface_t` instead of duplicating the session/input plumbing.

**Declarative screens and flows** (`components/command/screen_commands.c`):
`screen run <file.frm>` renders one flat-`KEY=VALUE` screen by synthesizing the
verb's argv (so no surface is implemented twice); `screen flow <file.flow>`
routes a navigation graph over `.FRM` nodes via the pure
`screen_flow_select()` (file-order first match on `*`/`err:`/`val:`), bounded
and `^C`-aware. Both reuse the ready-made modal surfaces — an app that needs a
screen chain should declare it, not hand-roll `goto` or a new modal.

### TUI Integration

The TUI layer is live and hardware-verified (flash to COM11, boot `1024x510` transcript rect, extensive serial verification of `draw box single/double/rounded` with title + nested window stack, `draw line`/`fill`/`text`/`clear`/`window`, `draw fullscreen on|off` + `tui fullscreen on|off`, `color`/`locate`, `dialog`/`list`/`ask` with timeout + serial input, `browse`/`view`; no abort/watchdog/overlap, header kept unless fullscreen) for batch apps:

- **Logical grid** (`components/tui/tui.h` `tui_cell_t utf8[4]`, `components/tui/tui.c` `tui_cell_set`): `P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` (`80×25` `p4minishell_config.h`) heap cell buffer (PSRAM `MALLOC_CAP_SPIRAM`, `utf8[4]` holds full 3-byte box UTF-8 `SH_BOX_*` single `SH_BOX_TL`/`H`/`V` double `SH_BOX_TL2`/`H2`/`V2` rounded `SH_BOX_TLR`/`TRR`/`BLR`/`BRR`) with fg/bg/attribute per cell, mapped to the *live* transcript region `1024x510` via `windows_enter_tui_mode()` / `windows_refresh_tui_surface()` / `windows_notify_keyboard_visibility` (`components/windows/windows.c`). The pixel rect follows rotation and on-screen-keyboard visibility; the logical grid is clamped to `80×25`, never to pixels. `P4_CONFIG_TUI_*` is the single source of truth. `tui status` shows `rect 1024x510 cols 80 rows 25`.
- **Font** (`managed_components/lvgl__lvgl/src/font/lv_font_unscii_16.c`, `sdkconfig.defaults` `CONFIG_LV_FONT_UNSCII_16=y`): extended `unscii_16` in-place with box-drawing U+2500-U+257F and symbols U+2600-U+26FF (384 glyphs, cmaps 3, no duplication); `windows_get_terminal_font()` returns it for `s_tui_label` (`lv_label_set_recolor true`).
- **Batch TUI verbs** (`components/tui/tui.c` `tui_draw_box` honors style+title, `components/tui/tui.c` `tui_draw_line`, `components/tui/tui.c` `tui_flush`): `draw box` single/double/rounded with title + nested window stack, `draw line`/`fill`/`text`/`clear`/`window`, `draw fullscreen on|off` (global) + `tui fullscreen on|off` (per-app, header hidden completely via `windows_set_fullscreen`/`header_set_visible` `components/windows/windows.c`, kept visible by default, dynamic keyboard scaling via `windows_notify_keyboard_visibility`); `color` (`tui_set_default_color`) / `locate` (`tui_set_cursor`) compose on the cell buffer; `ansi`/`menu` SGR codes share `components/ansi/ansi.c` (CSI parsing) and `tui_flush` coalesces per-fg-run `#RRGGBB ` recolor via `ansi_get_palette_color` PowerShell palette (no duplicate). `draw` auto-enters TUI (`tui_init` `components/tui/tui.c`) when no TUI/modal surface is active.
- **Gfx canvas + toolkit** (`components/gfx/gfx.c` pure RGB565 raster + `gfx_font.c` 8x8 ASCII font; glue in `components/command/gfx_commands.c`): the `gfx` verb (`init`/`close`/`status`/`clear`/`pixel`/`line`/`rect`/`circle`/`hline`/`vline`/`triangle`/`ellipse`/`polygon`/`fill`/`text`/`show`/`image`/`load`/`blit`/`free`/`slots`/`save`) drives an exclusive `lv_canvas`; the pure `gfx_surface_*` API (`components/gfx/gfx.h`, see `API.md`) is headless and unit-tested. Refused in `start` background jobs and while TUI is active.
- **BMP image support** (`components/gfx/gfx.c` single decoder; glue `components/command/image_commands.c`, `tui_commands.c`, `gfx_commands.c`; viewer `components/modal/modal_surf.c` `modal_image_run`): one 24/32-bit BI_RGB decoder (either orientation) and one nearest scaler drive three surfaces — `view`/`open`/`image show` (fit-to-screen full-color modal viewer), `draw image <file> <x> <y> <w> <h>` (`tui_draw_image`, 16-color luminance-ramp glyphs), and `gfx image <path> [x y [w h]]` (canvas blit). `image info` gives scriptable WxH/bpp. The source is decoded straight to the target (`gfx_bmp_decode_scaled_565`), bounded by `P4_CONFIG_IMAGE_MAX_BYTES` and `GFX_IMAGE_MAX_W/H`; `.bmp`/`.dib` are routed by `components/filetype/`. `PHOTO.BMP` + `apps/pics/PICS.BAT` are the reference.
- **Plot coordinate layer** (`components/command/plot_commands.c` + `components/gfx/gfx_view.c`, pure viewport math): the `plot` verb (`tui`/`window`/`auto`/`axes`/`func`/`polar`/`para`/`data`/`bar`/`table`/`line`/`point`/`clear`/`status`) renders world-coordinate math onto the `gfx` canvas or the TUI grid through one shared `gfx_view_t`; function sampling reuses `calc_evaluate()` over the X/T env vars (restored afterwards), so `calc` itself stays display-free and the command layer keeps the layering (command requires `gfx` + `batch`). Canvas plots never auto-show (compose, then one `gfx show`); TUI plots flush through `draw_maybe_flush` (so `draw hold` coalesces them). Foreground-only like `gfx`, except read-only `plot status` and text-only `plot table`.
- **UI themes** (`components/font/theme.c`, pure): `theme_t` + `theme_current`/`theme_get`/`theme_builtin_at`/`theme_set` over four built-ins (`default`/`amber`/`ice`/`mono`). The command layer applies a switch live via `windows_refresh_theme()`, `keyboard_refresh_theme()`, and `header_refresh_theme()`; `windows_get_color()` and the header macros read `theme_current()`. Persisted as the `theme` key in `sd:/APPS/SHELL.INI`.
- **Responsive header** (`components/header/header_layout.c`, pure policy + `header.c` widgets): every render measures the live labels and fits status/notification/system panels with no overlap on any resolution or rotation — abbreviations, dynamic font step, bounded scrolling notification, uptime indicator; `header_get_height()` is the single height authority used by the header and the window manager. Driven by the `header` verb (`status`, `mode auto|full|compact [/save]`, `show|hide`), CONFIG.SYS `HEADER_MODE=`, and `SHELL.INI` persistence with boot restore.
- **Prompt** (`main/main.c` `shell_prompt_render_plain()` `components/shell/shell.c`, `components/modal/modal_surf.c` `ask` placeholder + `keyboard_bind_textarea`): all inputs honor the DOS prompt template (`PROMPT=` `$p $g` etc) with situational color (`SH_PROMPT`).
- **Screenshot debug loop** (`grab_screenshot.py --port COM11 --out out.png --crop-transcript` + `capture_tui.py`, `tui status`): crops to transcript rect for pixel-perfect verification (used during hardware bug hunting). It also captures open modals: the bare streaming `screenshot` is handled by the console-reader task via `shell_command_ops_t.modal_console_command` because a modal blocks the command worker.
- **Modal surfaces for TUI**: `browse`/`view`/`image`/`hexview` are `modal_surface_t` surfaces on the same runtime — they hide the shell span group, mount their own content, and restore on close. New full-screen surfaces MUST be `modal_surface_t` descriptors (never a private loop) and MUST use the `windows_enter_tui_mode` handoff pattern (or `windows_set_fullscreen` for fullscreen) and MUST be routed through the generic `shell_command_ops_t.modal_*` hooks. A new surface that mounts its own container should use `surf_create_container()` (which scrolls the panel into view over the scrollable transcript). The streaming `screenshot` MUST stay reachable while any surface is open: it is dispatched through `shell_command_ops_t.modal_console_command`, not the blocked worker.
- **TUI SDK**: `components/applib/applib_tui.h` is now a thin re-export of `components/tui/tui.h`
  (there is no separate `tui_create` API). Native apps drive the same 80x25 cell buffer as the
  batch `draw` verbs. Included via the `applib.h` umbrella.

## applib — the native-app runtime

`components/applib` is the stable runtime surface a native app links against.
It is organized as **lean, focused headers** — an app includes only the groups
it uses (the umbrella `applib.h` pulls all of them in):
`applib_console.h`, `applib_mem.h`, `applib_time.h`, `applib_net.h`,
`applib_input.h`, `applib_state.h`, `applib_ui.h`, `applib_app.h`,
`applib_env.h`, `applib_db.h`, `applib_tui.h`. It depends only on `shell`,
`clock`, `storage`, `db`, `tui`, and the FreeRTOS/heap/
esp_timer IDF components, so apps never reach into shell/clock/networking
internals. The service groups:

1. **Console output** (`applib_console.h`) — `app_printf` / `app_vprintf` /
   `app_printf_ansi` / `app_vprintf_ansi`, the semantic helpers
   (`app_print_heading`, `app_print_field`, `app_print_ok`,
   `app_print_error`, `app_print_warning`, `app_print_muted`,
   `app_print_usage`), and `app_print_styled(sgr_codes, ...)` (menu/form
   primitive: text wrapped in ANSI SGR codes such as reverse video, bold, or
   colour). An app's stdout is the transcript, which is the redirection layer:
   an app invoked inside a command dispatch is captured by `>` / `>>` exactly
   like a built-in command.
2. **Memory + error reporting** (`applib_mem.h`) — `app_alloc`/`app_calloc`/
   `app_realloc`/`app_strdup`/`app_strndup`/`app_free` implement the shared
   policy: blocks of `P4_CONFIG_APPLIB_PSRAM_THRESHOLD_BYTES` (512) or more
   prefer PSRAM with an internal-heap fallback; smaller blocks use the
   internal heap. Every call returns NULL on failure — check it.
   `app_report_error`/`app_report_warning`/`app_report_info` route
   diagnostics into the shell debug log.
3. **Time, timers, sleep, sysinfo** (`applib_time.h`) — `app_time`,
   `app_time_local`/`app_time_utc`, `app_uptime_sec`, `app_now_ms`,
   `app_delay_ms`, `app_time_synced`, `app_uptime_formatted`, `app_sysinfo`.
4. **Networking state** (`applib_net.h`) — `app_wifi_is_connected`,
   `app_wifi_get_rssi`, `app_wifi_state_string` read through the registered
   `applib_net_ops_t` table. `command_init()` registers the hooks; every hook
   is NULL-checked, so the helpers degrade to safe defaults before
   registration.
5. **Messaging** (`applib_msg.h`) — `app_msg_publish(topic, text)`,
   `app_msg_subscribe(filter)`, and `app_msg_connected()` publish/subscribe
   through the persistent MQTT event service via the registered
   `applib_msg_ops_t` table (NULL-checked; false before registration).
   Publishing journals to the SD outbox when offline — apps never touch
   sockets. Use this for live events; use `applib_db.h`/`applib_state.h` for
   stored data.
5. **Input with timeout** (`applib_input.h`) — `app_wait_key(timeout_ms,
   &key)`, `app_read_line(buf, size, timeout_ms)`, and
   `app_read_password(buf, size, timeout_ms)` give apps bounded keypress /
   line / password reads (the primitives behind `pause` / `choice /T` / `set
   /p /T` / `set /p /P`), returning false on a headless board instead of
   stalling, and `app_menu(title, items, count, timeout_ms)` renders a
   numbered form and returns the chosen index (0 on cancel).
6. **Persistent state** (`applib_state.h`) — `app_ini_get` / `app_ini_set` /
   `app_ini_delete` read and update `KEY=VALUE` INI files on the SD card and
   `app_temp_path` / `app_temp_cleanup` manage SD-backed temporary files
   (under `sd:/tmp`), all wrapping the shared `storage_ini.c` core.
7. **App mode** (`applib_ui.h`) — `app_mode_enter(full_screen)` /
   `app_mode_exit()` save and restore the screen (and optionally hide the
   shell input widgets for a full-screen app surface), the same primitives
   the batch `appmode` command uses.

When another layer needs a service an app should see, extend the matching
`applib_*.h` header (declare it once, in exactly one header) and implement it
in `components/applib` (or route it through an ops table when the owner lives
higher in the stack), then add the component to the root and test
`CMakeLists.txt` `EXTRA_COMPONENT_DIRS`.

## App launch model and package trust (v1.2)

The app/package contract is frozen in [`ABI.md`](ABI.md). In short:

- **Every app launches through a `*.bat` shim.** A `type=hybrid` shim drives a
  linked-in `app_main_t` (registered via `app_register`, named by `entry=`); a
  `type=native` bundle is dev/test-only (linked and dispatched by name); a
  `type=batch` app is the shim itself. There is no SD code execution.
- **Manifests may be signed.** `pkg_commands.c` owns the trust core
  (`pkg_sign_check_manifest`, `pkg_sign_verify`, `pkg_sign_canonical`, the
  `p4sign` NVS key store). `asset_verify_app` reports the verdict but never
  re-implements the crypto. The host signs with `tools/pkg_sign.py`
  (`apps/push_pkgs.py --sign`), and the device trusts one raw P-256 public key
  installed with `pkg key install`.
- **Bundles are directories or archives.** A bundle is `PKGS/<APP>/` or a
  single-file `PKGS/<APP>.PKG` ZIP archive (`tools/make_pkg.py`,
  `apps/push_pkgs.py --pkg`); `pkg install` unpacks the archive through the ONE
  ZIP reader (`components/zip`), `pkg unpack` does only the unpack, and
  `pkg scan` lists both. Installs are staged: existing destinations are backed
  up under `PKGS/.installing/<APP>/`, each file is replaced atomically (temp +
  rename), and the backups are restored on failure. Additive `services=`
  metadata declares dependencies enforced at install; `store_commands.c` adds
  a remote app-store client (`store url|list|install`) that downloads an index
  entry to `PKGS/<id>.PKG` and installs it via `pkg_install_app()`.
- **Extending it:** new metadata keys are optional and additive; a breaking
  change to the entry ABI or a metadata key bumps `P4_CONFIG_NATIVE_ABI`, and
  `ABI.md` / `docs/native_packaging.md` / the changelog move together.

## Signed native payload seams (v1.6, additive)

The opt-in `.P4X` capability adds **one** loader path and no new app model.
Extend it through these seams only:

- `components/nativepay/` — the **pure verifier**: envelope parse, bounds,
  CRC-32, SHA-256 over the ABI §4.1 canonical bytes, and hook-based ECDSA P-256.
  It never reads a file, maps memory or calls an entry. A missing verifier or
  key is an explicit non-success verdict (`native_pay_check()` reports it).
- `components/nativeexec/` — the **single loader**: `native_exec_plan()` /
  `native_exec_inspect()` for diagnostics, `native_exec_launch()` for the one
  verify → API-bit check → map → entry call → unmap sequence. The fixed export
  table (`P4EX`, version, count, u32 offsets) is validated without forming a
  function pointer; the entry ABI is
  `int entry(const native_exec_api_t *api, int argc, char **argv)`.
- `components/command/native_commands.c` — the **only boot wiring**: installs
  the mbedTLS SHA-256/ECDSA hooks, the single `p4sign` key loaded through
  `pkg_sign_pubkey_load()`, the executable-memory map hook and the versioned
  API table. The `native` verb and the `natrun` app are two thin front doors
  over `native_run_app()`; no other command may launch a payload.
- **Rules.** No ELF parser, relocator, MMU claim, second dispatcher, second key
  store or second package format. `apps/` shims remain the only front door,
  install-time manifest trust is unchanged, and board execution still needs
  on-device proof. Host fixtures (`tools/host/fixtures/native/`) are test-only
  keys and payloads, never device trust material ('SECURITY.md').

## Rendering and event seams (v1.6, additive)

- **Gfx** (`components/gfx/gfx.h`): add primitives to the one RGB565 raster
  core (`gfx_surface_lineaa`/`circleaa`/`rectaa`, `gfx_surface_gradient`,
  `gfx_surface_blit_atlas`, `gfx_surface_composite[_keyed]`). Exact RGB565
  values are asserted by `test/main/test_gfx.c` and mirrored in
  `tools/host/fixtures/gfx/expected.json`; never reimplement a raster op in a
  command or a host gate.
- **TUI** (`components/tui/tui_frame.h`, `tui_widgets.h`): `tui_frame_*` owns
  the double-buffered grid, dirty-rect diff, the one cell renderer and the one
  image sampler; `tui_widgets_*` owns focus, pure layout geometry, scroll
  regions and key/tap routing through the existing modal chord/hotspot/event
  seams. `tui frame|focus|layout|scroll|route` and `draw run|sprite` are thin
  verbs over them. No second window manager, colour parser or palette.
- **Modal** (`components/command/modal_commands.c`): `mpick`, `mprog`,
  `mformx` and `mstack` register surfaces on the shared modal runtime; add
  state transitions to `components/modal/modal_args.c` (pure, host-gated) and
  keep the LVGL/FreeRTOS half in `modal.c`/`modal_surf.c`.
- **Webapp** (`components/command/webapp_commands.c`): `event` and `tick`
  delegate to the page engine's one DOM event dispatcher and JS timer queue.
  Host render gates compile the shipped DOM/CSS/TUI cores; a pass is a
  pre-gate only (harness.md 2.2).

**Visual direction for app authors (in progress).** Build screens as a modern
take on retro MS-DOS: an 80x25 CP437 cell grid, box-drawn panels, the DOS/CGA
palette, a chunky bitmap cell font, status bars and keyboard menus. Prefer
dense, keyboard-driven dashboards over web-style cards and gradients; use the
`draw`/`tui` verbs, the shared font/palette and the one modal input path, and
give each app a distinct screen identity. Web pages rendered through `webapp`/
`html` land in the same grid, so keep their captions and proofs labelled as
host-generated (`tools/visual_proof_gate.py --check`, board-free pre-gate only).

## Batch-callable subsystem verbs (v1.6, additive)

These are ordinary verbs registered through the one dispatcher — never a second
command loop. Each is a thin front door over a component that already owns the
capability; see [`documentation.md`](documentation.md) §Expanded subsystems.

| Verb family | Owning source | Notes |
|-------------|---------------|-------|
| `os pm\|drv\|io\|fs\|disk\|net\|mem\|sec\|ver\|pwr [/b]` | `components/command/os_commands.c` | Read-only facade over existing accessors. `/b` emits uncoloured machine rows; `unavailable` is explicit, never invented. |
| `power …`, `sleep`, `deepsleep`, `shutdown` | `components/command/power_commands.c`, `config_cmd.c` | One wake-arming path; pure `shell_power_clamp_idle_seconds`; `DISPLAY_TIMEOUT` 64-bit-clamped before narrowing. |
| `audio mix\|sfx\|seq\|env\|gain\|meter` | `components/command/audioengine_commands.c` → `components/audio/audio_engine.c` | One codec/playback task, Q16 mixer, ADSR, sequencer, SFX bus, ducking; legacy `beep`/`tone`/`wavplay` preserved. |
| `video play <dir\|manifest> [/fps:N] [/loop] [/tui] [/b] \| status [/b] \| stop` | `components/command/video_commands.c` → `components/video/**` | One `imagefile` decoder and one TUI sampler; `/b` machine rows. |
| `gfx3d init\|close\|status\|camera\|mesh\|draw\|rotate\|translate\|scale\|light\|mode\|project\|clear\|stats\|identity` | `components/command/engine3d_commands.c` → `components/gfx3d/**` | Q16 math, all pixels through the one `gfx_surface` path and one DOS palette. |
| `epub …`, `archive …` | `components/command/*_commands.c` → `components/epub/**`, `components/archive/**` | Pure EPUB nav/TOC core; one USTAR/CRC core with machine rows. |
| `reg [/b] list\|get\|set\|del` | `components/command/reg_commands.c` | One `storage_ini.c` core, atomic writes; `/b` uncoloured machine rows. |
| `lib [/b] list\|info\|load` | `components/command/lib_commands.c` | Shared batch/applib routines from `sd:/APPS/LIBS.INI` through `call <file.bat>::<routine>` — **not** native dynamic linking; `/b` machine rows. |
| `try :catch`, `finally :cleanup` | `components/batch/**` | Existing trap scope stack, LIFO unwind, preserved ERRORLEVEL. |

**ERRORLEVEL conventions.** Every family above calls `batch_set_errorlevel()`:
`0` = success, `1` = unavailable / not found / operational failure, `2` = usage
or bad argument (the same DOS-style scale the file and text tools use). The `os`
facade uses `0` ok / `1` unavailable / `2` usage; `reg` and `lib` use `0`/`1`/`2`.
A subsystem that cannot answer reports `unavailable` explicitly rather than a
success-looking empty value, so `if errorlevel`, `&&`/`||` and `trap` behave
predictably. `try`/`finally` unwind the trap scopes LIFO and preserve the
ERRORLEVEL of the protected block unless the cleanup deliberately changes it.
Every `/b` form is machine output: uncoloured, one record per line, safe for
`for /f`, pipes and `>`/`>>` redirects — never decorate it with `SH_*` colours.
These surfaces are board-free host-gated; a pass is a pre-gate only
(`harness.md` §0/§2.2), not hardware sign-off.

## Writerdeck surfaces (v1.2.0)

The writing features are additive surfaces on the existing editor, markdown,
and font modules — no new app model:

- **Editor** (`components/editor/`): `editor_session_run_opts()` carries
  `focus` and `template_name`; `editor_doc_word_count()` is the pure word
   counter; `editor_spell_*` is the offline checker (wordlist read through an
  internal DMA bounce buffer — never DMA into PSRAM), extended by the
  `spell_user_*` overlay and the session ignore list (`spell_ignore*`). A new
  editor action is one `editor_key_t` value + a `case` in the key handler + an
  OSK label + a serial verb, exactly like `EDITOR_KEY_WRAP_TOGGLE` (see
  `EDITOR_KEY_SPELL_ADD`); actions that touch SD must route through a worker
  `EDITOR_EVENT_*` bit, never run file I/O on the LVGL/UART tasks.
- **Crypto-adjacent native code:** the Tab5 DMA heap fragments over a busy
  session, so any DMA consumer must request explicit small DMA buffers and
  handle NULL with a PSRAM/software fallback — never DMA into PSRAM (PSRAM is
  not DMA-capable here). See the `crypt` precedent: 512 B chunks +
  `components/swgcm` software AES-256-GCM fallback (bugs.md F23, fixed in
  v1.2.1) and the central `components/p4heap/` policy.
- **Markdown** (`components/markdown/`): `markdown_render_doc` stays the single
  ANSI renderer; `markdown_render_html` (body fragment) plus
  `markdown_render_html_page` (`<!DOCTYPE html>` reader-CSS wrapper, the
  `markdown export ... html` target) and `markdown_render_print`
  (fixed-page, `print`) are separate output formats for the `markdown export`
  verb. The same component owns the **HTML reader** (`html_render_ansi()`),
  the inverse of `markdown_render_html`, used by `view`/`open`/`type` and the
  editor preview; `markdown_expand_form_feeds()` renders a `print` export's
  page breaks visibly. To add a document format, extend this component — never
  add a second Markdown/HTML parser, and classify files through
  `components/filetype/` rather than a local extension check.
- **Browser DOM renderer** (`components/markdown/dom_render.c`): the browser's
  TUI page and ANSI surfaces share `dom_render_tree(tree, ops)`. `ops` supplies
  the cell/link sinks (TUI) or the ANSI sink, an optional image loader, a canvas
  loader, the background fill, and a page-background loader; the markdown leaf
  never touches SD/network. CSS is computed by `css.c`
  (tag/class/id/attribute, descendant/child, specificity, inline last); the
  browser's `browser_load_image` resolves/fetches/decodes via `gfx` (BMP) and
  `components/imgdec` (PNG/JPEG; `imgdec_probe()` routes by format, never by a
  local magic-byte sniff), and maps to DOS cells. `<canvas>` bitmaps are
  produced by `components/jsengine/js_canvas.c` (pure RGBA software rasterizer,
  host-tested; QuickJS bindings in `js_canvas_js.c`) and snapshotted into the
  **same packed cell image** `<img>` uses. A no-JS surface leaves `load_canvas`
  unset and gets the element's fallback content. `components/browser` owns only
  the PSRAM caches (decoded-image cache, rendered-page shot) built on the
  hardware-free `tui_page_shot` model. To add a layout construct, extend
  `dom_render.c`; do not add a second browser renderer, decoder or canvas path.
- **MCP** (`components/mcp/`): `mcp_build_request()` is the JSON-RPC builder;
  `mcp_connect/list_tools/call_tool` use `networking_http_request(POST)` and
  `json_walk`. The `mcp` command lives in `components/command/mcp_commands.c`.
  Add MCP methods here, never a second HTTP client or JSON parser.
- **Fonts** (`components/font/`): `FONT_ROLE_READING` is the third role
  (proportional/serif allowed, `DejaVuSerif` vendored); the viewer and editor
  preview use `windows_get_reading_font()`, cell-metric surfaces stay on
  `FONT_ROLE_TERMINAL`.

## Rendering surfaces (v1.4.3)

Three small APIs cover emoji, colour/alpha and drive-aware app paths. They are
leaves; consume them, never fork them:

- `components/markdown/css_color.h` - the one CSS colour parser
  (`css_color_parse`, `css_color_to_dos`, `css_color_blend`). The Canvas 2D
  colour type aliases it; `dom_css_color` is a DOS-index wrapper.
- `components/font/emoji_core.h` - emoji detection plus the retro DOS/CP437
  fallback. The LVGL font chain and `tui_print_at` both call it. Optional
  colour packs (`components/emoji/emoji.h`) are decoded by the shared
  `imgdec`/`gfx` path and drawn by the one cell sampler.
- Surface knobs: `tui_set_background_alpha()` (whole TUI page),
  `modal_surf_set_alpha(panel, scrim)` (modal panels and backdrop), and the
  `dom_render_ops_t` emoji/alpha hooks for a custom presenter.
- Pages: `html` is a blocking modal (Esc/q closes); `html /no` and `browser`
  stay non-blocking. Native apps call `applib_html_open()`; command registers
  it through `applib_ui_ops_t`, so applib keeps its leaf contract.
- App paths: `storage_shell_path()` maps a VFS path back to `sd:/`/`usb:/`;
  the shell publishes `APPDRIVE`/`APPROOT`/`APPNAME` for batch apps, and
  `launch` reads `APPINFO` from either drive. Native apps that need their own
  data location should resolve it the same way rather than hardcoding `sd:/`.

Defaults are opaque and message-free: alpha 255, scrim 0, no emoji pack. A
native surface that opts into transparency must restore the defaults when it
returns (that is what `launch` does for batch apps).

## Networking ownership

Every `esp_hosted_*`, `esp_wifi_*`, `esp_netif_*`, NimBLE, and HTTP call belongs in
`components/networking/`. The one sanctioned exception is `components/c6ota/`, which
drives `esp_hosted_slave_ota_*` because co-processor firmware update is its purpose.

Two more modules extend the same ownership boundary:
- `components/networking/http_server.c` owns the `esp_http_server` surface (the `httpd`
  SD file server). It serves files through guarded storage sessions
  (`shell_sd_begin`/`shell_sd_end`) and VFS `opendir`/`fopen`/`fread`, and its lifecycle
  is driven by the Wi-Fi event hooks `networking_httpd_maybe_autostart()` /
  `networking_httpd_maybe_stop()`.
- `components/networking/netdiag.c` owns the lwIP diagnostics (`netstat` / `ipconfig`).
  It walks `netif_list`, the DNS servers, and the TCP/UDP PCB lists read-only under
  `LOCK_TCPIP_CORE()` when core locking is enabled. Never iterate or modify PCBs from
  another context without the lock.
- `components/networking/netsvc.c` (+ the pure `mqtt_codec.c`) owns the ONE persistent
  client connection: a single lazy task speaking MQTT 3.1.1 (plaintext LAN). It journals
  publishes to `sd:/NET/OUTBOX/` (journal-first, at-least-once) and delivers inbound
  events to batch only through the registered `netsvc_host_ops_t.execute_async` hook;
  native apps go through `applib_msg.h`. Never add a second socket owner or a second
  inbound notification loop; `$pim/...` merges reuse `components/pim/`.
- `components/led/led.c` owns the WS2812 RGB status LED on GPIO26 (espressif/led_strip over
  RMT) and the animation task. `networking` pushes Wi-Fi/HTTP events with `led_notify()`;
  the `rgb` command (in `components/command`) and the CONFIG.SYS `RGB=` directive drive it.
  It is a leaf, so `command`, `networking`, and `main` can all depend on it.

When another layer needs networking state, add an accessor rather than reaching into the
driver:

```c
/* Correct: the module owns the driver call and the disconnected fast path. */
int rssi = P4_CONFIG_HEADER_RSSI_UNKNOWN;
(void)networking_wifi_get_rssi(&rssi);

/* Wrong: an esp_wifi_* call outside components/networking/. */
wifi_ap_record_t ap;
if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) { rssi = ap.rssi; }
```

Only the official Espressif path is permitted: `espressif/esp_hosted` for transport and
`espressif/esp_wifi_remote` for the Wi-Fi API. Do not add custom RPC, an alternative
transport, or a re-implemented control plane.

The initialization order inside `networking_wifi_start_runtime()` is load-bearing —
hosted transport, then slave connect, then the version gate, then NVS, then netif and
the event loop, then `esp_wifi_init()`, then STA mode and start. Transport before NVS
matters so a dead or mismatched C6 reports as a transport fault rather than surfacing
later as a confusing Wi-Fi init error.

## Shared host callback model
`networking_host_ops_t` is the common host-to-module bridge for Wi-Fi and Bluetooth:

```c
static const networking_host_ops_t host_ops = {
    .transcript_append_text = shell_transcript_append_text,
    .schedule_transcript_append_text = shell_networking_schedule_text,
    .record_error = shell_networking_record_error,
    .record_warning = shell_networking_record_warning,
    .record_info = shell_networking_record_info,
};
```

- `networking_init(...)` stores this table.
- `networking_init(...)` also calls `bluetooth_init(&s_host_ops)`, so Bluetooth uses the same transcript and debug hooks automatically.
- `c6ota` uses dedicated host bridge functions plus a progress callback registration step, rather than consuming `networking_host_ops_t` directly.
- `components/usb` also uses dedicated host bridge functions, mirroring the transcript and debug behavior already used by `c6ota`.
- The `c6ota_host_*` and `usb_host_*` bridge functions are implemented in `main/main.c`, and the `shell_networking_*` adapters in `main/p4minishell.c`. They live in the app component because ESP-IDF resolves those `extern` symbols from there; they are thin one-line adapters onto the `components/shell` API and contain no logic.
- `components/header` is display-only and is updated through its public `header_update_*` calls rather than consuming the transcript callback surface directly.
- Wi-Fi also uses the `notify_header` host callback for immediate header notices on key connection lifecycle events, while USB and `c6ota` use their dedicated host bridge functions for the same purpose.

## Command dispatch integration
All of this lives in `components/command/command.c`; the list documents the contract rather than
work the integrator has to perform.

1. `wifi ...` commands route to `networking_handle_wifi_command(...)`.
2. `bluetooth ...` / `bt ...` commands route to `bluetooth_handle_command(...)`.
3. `usb ...` commands route to `usb_handle_command(...)`.
4. `c6ota ...` requests route to `c6ota_perform(source)`.
5. Family handlers receive the original unsplit command text, because they re-tokenize it themselves.
6. Before any command lookup, raw input passes through `c6ota_try_handle_input(...)` so pending `YES` or `NO` responses stay in the OTA confirmation path.
7. `shell_command_should_store_history()` calls `c6ota_is_confirmation_pending()` to keep confirmation replies out of command history.
8. `c6ota_is_busy()` is used by `sysinfo` to report OTA state.

### Adding a new command
1. Pick the owning module by domain:

   | Command kind | File | Visibility |
   |--------------|------|------------|
   | Filesystem / SD | `components/storage/storage_nav.c` / `storage_files.c` | declare in `storage_commands.h` |
   | Batch language | `components/batch/batch.c` (+ `components/batch/batch_expr.c` for `set /a`, `components/batch/calc.c` for `calc`) | declare in `batch.h` / `calc.h` |
   | Storage verbs | `components/storage/storage_nav.c` / `storage_files.c` / `storage_disk.c` / `storage_text.c` / `storage_fam.c` | declare in `storage_commands.h` |
   | Audio verbs (legacy) | `components/command/audio_commands.c` | declare in `command.h` |
   | Audio engine verbs | `components/command/audioengine_commands.c` → `components/audio/audio_engine.c` | declare in `command.h` |
   | OS diagnostics facade | `components/command/os_commands.c` | declare in `command.h` (pure region between `OS_PURE_DECL` markers) |
   | Registry / shared library | `components/command/reg_commands.c`, `lib_commands.c` | declare in `command.h` |
   | Video / 3D | `components/command/video_commands.c`, `engine3d_commands.c` | declare in `command.h` |
   | TUI / modal verbs | `components/command/tui_commands.c` | declare in `command.h` |
   | Declarative screens | `components/command/screen_commands.c` (`screen run|info`, INI reader + argv synthesis into the existing verbs) | declare in `command.h` |
   | Peripheral toolkit | `components/command/periph_commands.c` | declare in `command.h` |
   | Power / display / battery | `components/command/power_commands.c` | declare in `command.h` |
    | Screenshot / serial | `components/command/serial_commands.c` | declare in `command.h` |
    | Serial PIM sync | `components/command/pim_commands.c` (identity/merge in `components/pim/`) | declare in `command.h` |
    | System info | `components/shell/shell.c` | declare in `shell.h` (`debug save` is the exception: command-layer file I/O in `command.c`, mirroring `history /save`) |
   | Hardware, UI query, other system | `components/command/command.c` | keep `static` |

2. Implement the handler there. Handlers outside `command.c` must be non-`static` and declared
   in that module's public header so the dispatcher can call them; handlers inside `command.c`
   stay `static` with a forward declaration in the block at the top of the file.
3. Add the dispatch arm to `shell_execute_command_core()` in `components/command/command.c`.
   That is the only dispatcher — never add a second one.
4. If the new module needs a component it does not already require, add it to that component's
   `CMakeLists.txt` `REQUIRES`, and add the component directory to `test/CMakeLists.txt`.
5. Add the usage line to `shell_command_help()` in `components/shell/shell.c`.
6. Document it in `command.md`, including the "Where Commands Live" table.
7. Put any new literal (buffer size, limit, delay) in `p4minishell_config.h` as a `P4_CONFIG_*`
   macro and document it in `p4minishell_config.yaml`.

Nested execution contexts (`if`, `for`, pipes, batch lines) must re-enter the full pipeline, not
`shell_execute_command_core()`, so the nested line still gets variable expansion and output
redirection. Inside `components/batch/` that means calling through
`batch_command_ops_t.execute_command`; elsewhere it means calling `shell_execute_command()`.

Any new command that touches the SD card must open a guarded session with `shell_sd_begin()` and
close it with `shell_sd_end()` on every return path, and must resolve user-supplied paths through
`shell_fs_resolve_path()` rather than passing the raw argument to `fopen()`.

### Adding a command that writes files

Writes need three guardrails. Skipping any of them risks data loss:

```c
/* 1. Refuse a self-copy. Opening the destination with "wb" truncates it,
 *    so without this check `copy a.txt a.txt` destroys the source. */
if (storage_paths_are_same(source_path, dest_path)) {
    shell_transcript_append_text("mycmd: source and destination are the same file\n");
    return;
}

/* 2. Precheck capacity BEFORE opening the destination. The second argument
 *    credits the space a truncated destination gives back. */
if (!storage_check_free_space(source_bytes, storage_get_file_size(dest_path), "mycmd")) {
    return;   /* The refusal message is already printed. */
}

/* 3. On a write failure, remove the partial destination. A truncated file
 *    that looks complete is worse than no file at all. */
if (fwrite(...) != expected) {
    fclose(dest);
    (void)unlink(dest_path);
    shell_transcript_appendf("mycmd: write failed, removed the partial %s\n", dest_path);
    return;
}

/* 4. If this is a copy, carry the attributes AFTER closing the destination.
 *    Doing it earlier fails, because a read-only file cannot be written. */
fclose(dest);
(void)storage_copy_attributes(source_path, dest_path);
```

Prefer `shell_fs_copy_file()` over rolling your own loop: it already does all four steps.

### Adding a destructive volume command

Anything that can lose user data must be unattended-proof:

```c
/* Shared helper in storage_disk.c used by format, disk clean/delete,
 * recursive del/rd, and trash empty/purge. Collects the exact confirmation
 * word through the key queue and refuses when nobody can answer. */
if (!shell_confirm_destructive("mycmd", "WARNING: ...", detail_lines)) {
    return;   /* return 1: cancelled counts as a non-zero ERRORLEVEL */
}

shell_transcript_appendf("Type %s to continue: ", P4_CONFIG_DESTRUCTIVE_CONFIRM_WORD);
/* Collect the word through the key queue so the reply never reaches the
 * command dispatcher. See shell_confirm_destructive() for the loop. */
```

Over serial each key of the confirmation word must be sent on its own line (the
UART console submits one key per line to the key queue); the on-screen keyboard
types the word naturally. Serial commands now run on the command worker task,
so the UART console stays free to read the reply while a key wait is active.

Integrity tools must stay read-only. This firmware does not rewrite FAT structures: report a
problem and let the user repair the card on a host, rather than risking an in-place "fix" that
makes the damage worse.

### Adding a recursive directory walker

Recursive walkers multiply their stack frame by `P4_CONFIG_DIR_RECURSE_DEPTH_MAX` on the shared
28 KiB worker stack. A `FF_DIR`, a `FILINFO`, and a path buffer together exceed 700 bytes, so
declaring them as locals overflows the stack before the depth limit is reached. Put the whole
per-level state in one heap block and release it before descending:

```c
struct level_scratch {
    char    fatfs_path[P4_CONFIG_SD_PATH_BYTES];
    FF_DIR  dir;
    FILINFO info;
} *scratch = calloc(1, sizeof(*scratch));

/* ... read this level, collect the subdirectory names ... */

free(scratch);          /* Release BEFORE recursing. */
scratch = NULL;

for (i = 0; i < subdir_count; i++) {
    my_walk(child_path, depth + 1, ctx);
}
```

`shell_dir_list_one()`, `shell_tree_walk()`, and `shell_chkdsk_walk()` all follow this shape.

The `xcopy` walker (`shell_xcopy_walk`) follows the same rule; it must never
re-enter the `xcopy` command for subdirectories — that is how the old recursive
copy stacked frames.

**Searching file contents** has one shared implementation in
`components/storage/`: `storage_walk_files()` (tree walk) and
`storage_scan_file_lines()` (line loop), both used by `findstr /S` and
`gfind /files`. Never add a second walker, line scanner, or on-disk index —
search every caller through these two functions.

### Pure, unit-testable text logic

The findstr regex engine and the comp byte-comparison core have no I/O and
are declared in `storage_commands.h` so `test/` can exercise them directly:
`shell_fsre_search()`, `shell_findstr_match_line()`, and
`shell_comp_first_diff()`. When adding a text filter, keep the matcher pure
and expose it the same way instead of burying the logic behind the transcript.

The `ps`/`tasks`/`top` `/O:` sort comparator follows the same rule:
`shell_task_row_compare()` (declared in `shell.h`) is a pure function over
the normalized `shell_task_row_t` rows and is unit-tested. New sort keys are
one enum value plus one `case` in the comparator and the `/O:` parser.

The same rule covers non-text logic: the modal `/t:`/`/v:` option parsers
(`modal_parse_timeout_arg()` / `modal_parse_var_arg()`, declared in
`modal_surf.h`), the power seconds/wake-cause helpers and the BMP header
writer (declared in `command.h`), and the history file round-trip
(`shell_history_save_lines()` / `shell_history_load_lines()`, declared in
`shell.h`). When an option parser is copy-pasted at three or more call
sites, extract it once and unit-test it (`test_modal.c` is the example).

### Power idle integration

To treat a new input source as shell activity (so it resets the `power idle`
clock and wakes a dimmed display), call `shell_power_notify_activity()` from
the input-injection point. The UART path routes through the
`shell_command_ops_t.pm_notify_activity` hook, so keep the dependency one-way;
USB and touch wake through main.c and the LVGL indev scan in
`shell_power_idle_tick()`. Idle-off must only toggle the backlight via
`display_set_power_state()` — never halt the panel or touch shell state.

Sleep wake is separate and assembled in `power_commands.c`
(`shell_power_arm_light_wake()` / `shell_power_arm_deep_wake()`); do not add a
second arming path. Light sleep can wake from any IO, so it arms the user GPIO,
the touch interrupt (read from the live panel driver via
`display_get_touch_int_gpio()`, never the compile-time pin macro), and the
Tab5Keyboard interrupt. Deep sleep wakes only from an RTC IO (GPIO0..GPIO15 on
the ESP32-P4); `shell_power_deep_wake_gpio_eligible()` gates it. Report wake
availability honestly per board/revision rather than promising a source the
hardware does not wire.

### Audio playback

All audio lives in `components/audio/` (`audio.h`). To play a tone or WAV,
call `audio_play_tone()` / `audio_play_wav()` — they post a request to the
component's background task and return immediately; check `audio_busy()` to
avoid the single-slot refusal, and `audio_stop()` to cancel. The command layer
(`components/command/command.c`) only parses `beep`/`tone`/`wavplay`/`audio`/
`mic`/`volume` and calls these — do not reimplement codec or playback logic there.
Chunk buffers stay on the heap, never on the audio task's stack. To query or
set where playback goes, use `audio_get_output_mode()` /
`audio_effective_route()` / `audio_headphone_state()` and
`audio_set_output_mode()` — never drive amp or expander pins directly; the
BSP owns the pins (`bsp_audio_speaker_enable`, `bsp_audio_headphone_detected`)
and `components/audio` owns the route policy.

### Clipboard

The RAM clipboard is shell-core state (`components/shell/`): use
`shell_clipboard_set()` / `shell_clipboard_set_file()` to store text or a file
reference, `shell_clipboard_get()` / `shell_clipboard_is_file()` to read it,
`shell_clipboard_copy_transcript(n)` to grab the last n transcript lines, and
`shell_input_line_paste()` to insert into the input line. New clipboard verbs
should dispatch from `components/command/` and call the `shell.h` API, keeping
file work in the command layer — never add clipboard state to command.c.

### Long command lines, completion, and history

Command lines are up to `P4_CONFIG_COMMAND_BYTES` (4096); any new function on
the worker/UART/LVGL path must heap-allocate command-sized locals (never a
`SHELL_COMMAND_BYTES` array on the stack). Tab completion routes through
`shell_command_ops_t.complete_line` (the SD-free inline ghost uses `ghost_line`)
— the providers stay in command.c and touch the SD via storage. The help table
is the single source of command names. History is heap-backed with
`shell_history_get_count/get/clear`; the `history /save`/`/load`/`/search`
verbs and — with `P4_CONFIG_HISTORY_AUTOSAVE` — the boot load and debounced
autosave write `P4_CONFIG_HISTORY_PROFILE` through the guarded storage session
(atomic temp + rename).

### Colouring command output

Never choose a colour at the call site. Use the semantic helpers for the common shapes,
and the `SH_*` palette macros for composite lines:

```c
#include "ansi_palette.h"

/* Common shapes: the helper picks the colour and adds the reset and newline. */
shell_print_heading("System Information");
shell_print_field("SSID:", "%s", ssid);
shell_print_field_num("Channel:", channel);
shell_print_ok("connected");
shell_print_error("wifi: connect failed (%s)", esp_err_to_name(err));
shell_print_warning("wifi: weak signal");
shell_print_usage("Usage: wifi connect <ssid> <password>");

/* Composite lines mixing several categories. */
shell_transcript_appendf_ansi(SH_LBL "battery:" SH_RST " " SH_NUM "%d%%" SH_RST "\n", pct);

/* Wrong: hand-picked specifier, and @k is nearly invisible. */
shell_transcript_appendf_ansi("@kbattery: %d%%@R\n", pct);
```

Two rules that are easy to get wrong:

- **Apply colour after width formatting.** Escape bytes count toward `strlen()`, so
  colouring a cell before padding it silently breaks column alignment. Format the text to
  width first, then wrap the finished string.
- **Leave machine-readable output uncoloured.** `dir /b` and anything destined for a
  redirect or a pipe stage must stay plain so the next command can parse it.

Adding a new category means adding a macro to `components/ansi/ansi_palette.h`, not
inlining a specifier.

### Finding operators in a command line

Never hand-roll a quote check. Five surfaces already agree on what counts as syntax, and a
local scan will miss single quotes and caret escapes:

```c
/* Correct: honors "..." , '...' , and ^c */
if (shell_has_unquoted_char(line, '|')) { ... }

char *op = shell_find_unquoted_any(line, "><");

/* Wrong: misses 'a | b' and a^|b */
if (strchr(line, '|') != NULL) { ... }
```

Strip markup with `shell_unescape_in_place()` once an extent is known, never by hand.
`shell_split_args()` already does this for every argument it produces.

### Stack budget on the dispatch path

`shell_execute_batch_file()`, `shell_execute_command()`, and `shell_execute_command_core()`
form a recursive cycle: a batch file re-enters the pipeline once per line, and nesting
multiplies every frame by `P4_CONFIG_BATCH_DEPTH_MAX`. The whole cycle shares the
`P4_CONFIG_COMMAND_TASK_STACK` (28672 bytes = 28 KiB) worker task stack.

Do not add a line-sized or larger local buffer to any function on that cycle:

```c
/* Wrong on the recursion path: 768 bytes x 4 nesting levels */
char work[P4_CONFIG_BATCH_LINE_BYTES * 2];

/* Correct: heap-allocated, freed on every exit path */
char *work = malloc(P4_CONFIG_BATCH_LINE_BYTES * 2);
if (work == NULL) {
    shell_record_errorf("shell", ESP_ERR_NO_MEM, "Out of memory");
    return false;
}
...
free(work);
```

The same applies to structures stored per batch frame: a field sized at the full command
width multiplies by the slot count. Sizing 32 label slots at 256 bytes each produced an 8 KB
table and a stack-overflow crash, fixed in v0.19.0.

After changing anything on that path, confirm the frame size from the disassembly rather than
by inspection:

```sh
riscv32-esp-elf-objdump -d build/esp-idf/batch/CMakeFiles/__idf_batch.dir/batch.c.obj
# read the "addi sp,sp,-N" in the function prologue
```

### Adding a command that reads piped or redirected input

Text-processing commands must accept their input from three places interchangeably: an explicit
filename, a `<` redirection, and a `|` pipe stage. Resolve all three with one call:

```c
char resolved[P4_CONFIG_SD_PATH_BYTES];
esp_err_t error = storage_resolve_input_source(argc >= 2 ? argv[1] : NULL,
                                               resolved, sizeof(resolved));
if (error == ESP_ERR_NOT_FOUND) {
    shell_transcript_append_text("mycmd: no input file given and no input redirection active\n");
    return;
}
```

Never add a per-command input argument or read the slot directly; the shared helper is what
keeps `mycmd f.txt`, `mycmd < f.txt`, and `type f.txt | mycmd` on one code path.

### Adding a command that waits for a keypress

Check for an interactive source first so a headless board falls back instead of stalling, then
bracket the wait so input routing is always restored:

```c
if (!shell_key_input_available()) {
    /* Bounded fallback: no UART console and no USB keyboard is attached. */
    vTaskDelay(pdMS_TO_TICKS(P4_CONFIG_PAUSE_DELAY_MS));
    return;
}

shell_key_wait_begin();
{
    char key = '\0';

    if (!shell_wait_for_key(P4_CONFIG_KEY_WAIT_TIMEOUT_MS, &key)) {
        shell_transcript_append_text("mycmd: timed out waiting for a key\n");
    }
}
shell_key_wait_end();   /* Required on every return path. */
```

Never call `shell_wait_for_key()` with an unbounded timeout, and never leave a wait open: while
one is active every input source stops accepting commands.

## Batch process model

A batch file runs as a command stream on the single command worker task, but
its I/O and state contract is fully defined (see also `command.md`, "Batch
process model"):

| Concern | Definition |
|---------|------------|
| stdout | Every command's transcript output, captured by `>` / `>>`. A batch line inherits the caller's redirect. |
| stderr | Not a separate stream. Errors interleave on the transcript (and the redirect); failure is signalled by ERRORLEVEL. |
| stdin | The storage input-redirection slot (a `< file`, a pipe stage, or an explicit filename). Consumed by the text tools via `storage_resolve_input_source()`, by `for /f` over an empty set, and by `set /p NAME=< file` (one line). The interactive key queue backs `set /p`/`pause`/`choice` when no redirect is active. |
| argv | `%0` = script name, `%1`..`%9` = caller arguments, `%*` = everything from `%1`. `call`/`call :label`/`gosub :label` push a fresh frame; `shift` slides it. |
| cwd | RAM-only current working directory owned by `components/storage/` (`storage_set_cwd()` / `shell_get_cwd()`); relative paths resolve against it at run time. |
| PATH | RAM-only `PATH` environment variable (default `sd:/`); `shell_resolve_batch_path()` tries the literal name, `name.bat`, then each `;`-separated PATH entry with both forms. |
| environment | The 64-slot RAM table is session-global; `set`/`set /a`/`set /p`/`calc` mutate it, `call` hands it to the callee, `setlocal`/`endlocal` snapshot/restore it (a scope left open is unwound when its frame returns). |
| errorlevel | `batch_get_errorlevel()` / `batch_set_errorlevel()`, read by `if errorlevel N` and `&&`/`||`. |

There is no process isolation: the file shares the worker task, the
environment table, and the transcript with the whole shell. Batch files are
therefore a scripting surface, not an app ABI — native apps use the modal
app-surface pattern above.

Batch files are first-class **pipe processes**: a stage's output is spooled
through an SD temp file and the next stage reads it via
`storage_resolve_input_source()` / `storage_get_input_redirect()`, so a `.bat`
can sit in the middle of a pipeline (`echo x | filter.bat | findstr ...`)
reading its stdin with `for /f ... in ()` or `set /p NAME=<` and writing its
stdout through `echo`/`>`/`>>`. The redirection capture is re-entrant, so an
outer `>`/`>>` on a pipeline still receives the whole output. The process
itself is introspectable with `proc` (`/args` `/name` `/depth`
`/errorlevel` `/echo` `/stdin`) and the current exit code expands as
`%ERRORLEVEL%`.

**Shared libraries of batch routines** give scripts the same modularity
applib gives native apps: `call <file.bat>::<routine> [args]` loads an
external `.bat` and starts it at `:routine`, returning on `exit /b` /
`goto :eof` / EOF. Routine calls run in an automatically-pushed environment
scope (variable isolation beyond `setlocal`), so a library routine's
temporary variables never leak into the caller; its arguments arrive as
`%1`..`%9`/`%*` and its final errorlevel propagates. The BASIC names
`gosub <file.bat>::<routine>` and `gosub :label` (with `return`) are
equivalent, and `on <expr> goto|gosub|call <label>[,<label>...]` dispatches
on a computed 1-based index (out of range falls through). See `command.md`
("Shared library of batch routines") for the authoring pattern.

**Persistent state** for batch apps is provided by the `ini`, `appconfig`,
and `temp` commands (all storage on the SD card), backed by the same
`storage_ini.c` core applib wraps. `ini` reads/updates any `KEY=VALUE` file
and imports/exports the environment; `appconfig <app>` gives an app its own
`sd:/APPS/<APP>.INI` settings file without hand-rolling parsing; `temp`
creates and cleans SD-backed temporary files (`sd:/tmp`). A batch app keeps
state exactly the way DOS apps did: environment variables, temp files, and a
simple INI settings file.

**Palmtop-parity verbs** available to batch apps (see `command.md` for the
full syntax): `timer`/`stopwatch` for timing with `/v:NAME`, `calc` unit/base
functions (`BIN$`/`OCT$`/`VALB`/`C2F`/`IN2MM`/`LB2KG` and inverses), `csv
rows|cols|cell|eval` for a spreadsheet-lite grid with `=EXPR`/`R1C1` formulas,
`crypt lock|unlock` for AES-256-GCM file encryption, `export <db|alarms>
<csv|json|txt|vcf|ics>` for interchange, `edit db <name> <id>` /
`edit alarm <id>` for in-place record editing (CSV-safe, sync-stamp
preserving), `pim get|put` for serial PIM sync
(uid/newer-wins merge), `tcpterm` for one-shot TCP, `usb userial` for
external serial, `bind F1..F12` for function-key macros, and `db /field:`
`/sort:` for fielded record queries. The reference app
`apps/showcase/SHOWCASE.BAT` (palmtop leg) demonstrates them end to end.

## Authoring and deploying batch files

Batch files are plain text stored on the SD card; there is no compilation
step. Host-side rules that make a file behave correctly on the firmware:

- **Encoding and line endings.** UTF-8 text (FATFS is configured for UTF-8
  long file names). Both CRLF and LF line endings are accepted by the batch
  reader; files round-trip through `edit` byte-preserving.
- **Extension and placement.** A file must be named `*.bat` (any folder).
  Invoke it by name at the prompt (`myscript.bat` or `myscript`), or by
  PATH (`path sd:/scripts;...`). `AUTOEXEC.BAT` on the SD root runs at boot.
- **Line and size limits.** Each line is capped at
  `P4_CONFIG_BATCH_LINE_BYTES` (384); a trailing `^` joins up to
  `P4_CONFIG_LINE_CONTINUATION_MAX` (8) physical lines into one logical
  line. Up to `P4_CONFIG_BATCH_LABEL_MAX` (128) `:label` targets per file,
  labels capped at `P4_CONFIG_BATCH_LABEL_BYTES` (64) bytes; a `goto`/`call`/
  `gosub`/`on` target may be written `:label` or bare `label`.
- **Arguments.** `%0`..`%9` and `%*`; `shift` slides them. At most
  `P4_CONFIG_BATCH_ARGS_MAX` (9) arguments are captured.
- **Quoting and escaping.** `"text"` groups with expansion, `'text'` groups
  literally, `^c` escapes one character, `%%` is a literal `%` inside a
  batch file. Any line using `&`/`|`/`<`/`>` as *shell* syntax must be
  written carefully — a lone `&`/`|` splits the chain/pipeline before the
  command runs, so arithmetic `set /a` and `calc` expressions using those
  operators must be quoted.
- **Environment hygiene.** Variables are capped at `P4_CONFIG_ENV_VAR_MAX`
  (64) with names `[A-Za-z0-9_\[\]]` (upper-cased; `NAME[i]` indexed arrays
  are ordinary slots); a `setlocal` block that creates variables should
  close with `endlocal` so the 64-slot table is not exhausted by long
  scripts. Game loops use `for /L`, `while`, and `gfx blitmany` — see the
  single-file authoring spec [`batch.md`](batch.md).
- **Validation before deploying.** Run the file once under `echo on` (or
  `tron`-style line-by-line) from the UART console, check the ERRORLEVEL of
  each step with `if errorlevel`, and keep a copy on the host — the shell
  is a runtime, not an editor for recovery (though `edit` can fix a broken
  file in place).

There is no binary packaging step for batch files: writing the `.bat` to the
card (via the shell's `write`/`append`, `edit`, or copying from a host) is
the whole deployment flow. `alias /save` and `history /save` write the same
kind of plain-text batch-compatible profiles (`ALIASES.BAT`, `HISTORY.TXT`)
through the guarded storage session.

## Example boot integration
```c
static void shell_header_status_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    /* The shell core batches every header field into one async render,
     * and also drives USB keyboard auto-detect and SD notifications. */
    shell_header_status_refresh();
}

static void shell_c6ota_progress(int percent, const char *msg)
{
    if (msg == NULL || msg[0] == '\0') {
        return;
    }
    /* percent == -1 marks a synchronous message that must land immediately;
     * everything else arrives from the OTA worker task and is staged. */
    if (percent == -1) {
        shell_transcript_append_text(msg);
    } else {
        shell_schedule_transcript_appendf("%s", msg);
    }
}

void app_main(void)
{
    /* 1. Shell core, then the command module (which registers its ops
     * table) — BEFORE display_init(): the 28 KiB command worker needs one
     * contiguous internal-RAM block and display/LVGL bring-up eats it first
     * (Tab5 bricks otherwise, bugs.md F34). Never reorder this. */
    shell_init();
    command_init();

    /* 2. Display manager (see main/main.c app_main for the real sequence) */
    if (display_init() != ESP_OK) {
        return;
    }

    /* 3. Rotation rebuild hook and the serial console */
    display_register_ui_rebuild_callback(shell_rebuild_ui_callback);
    shell_uart_console_start();

    /* 4. Window manager builds the LVGL shell surface */
    bsp_display_lock(0);
    shell_build_ui();          /* calls windows_deinit() + windows_init() */
    bsp_display_unlock();

    /* 5. Modules */
    c6ota_init();
    c6ota_register_progress_callback(shell_c6ota_progress);

    networking_init(&(networking_host_ops_t){
        .transcript_append_text = shell_transcript_append_text,
        .schedule_transcript_append_text = shell_networking_schedule_text,
        .transcript_append_ansi = shell_transcript_append_ansi,
        .record_error = shell_networking_record_error,
        .record_warning = shell_networking_record_warning,
        .record_info = shell_networking_record_info,
        .notify_header = shell_header_notify,
    });

    usb_init();
    usb_register_keyboard_input_callback(shell_usb_keyboard_cb);

    time_init();

    /* 6. Periodic header refresh */
    bsp_display_lock(0);
    shell_header_status_refresh();
    lv_timer_create(shell_header_status_timer_cb, P4_CONFIG_HEADER_REFRESH_PERIOD_MS, NULL);
    bsp_display_unlock();
}
```

## Example input line integration
The LVGL input line always renders the shell prompt as a literal prefix. Use the
`components/shell` helpers rather than manipulating the textarea text directly.

```c
static void shell_input_line_event_cb(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);

    if (code == LV_EVENT_VALUE_CHANGED) {
        lv_obj_t *il = windows_get_input_line();
        const char *text = il != NULL ? lv_textarea_get_text(il) : NULL;
        /* No-op while the prompt prefix is intact. */
        shell_input_line_repair_prompt(text);
        return;
    }

    if (code == LV_EVENT_READY) {
        char command[P4_CONFIG_COMMAND_BYTES];
        char transcript_command[P4_CONFIG_COMMAND_BYTES];

        shell_extract_input_text(command, sizeof(command));
        shell_format_command_for_transcript(command, transcript_command, sizeof(transcript_command));
        shell_transcript_appendf("%s%s\n", P4_CONFIG_SHELL_PROMPT, transcript_command);

        if (shell_command_should_store_history(command)) {
            shell_store_command_history(command);
        }
        shell_reset_history_cursor();
        shell_input_line_reset();

        /* Async so heavy commands never run on the LVGL callback stack. */
        shell_execute_command_async(command);

        /* Jump to the output of the submitted command even when the user was
         * reading earlier history. Use shell_history_transcript_scroll_to_end()
         * instead for background/async output, which only follows when the view
         * is already near the bottom. */
        shell_force_transcript_scroll_to_end();
    }
}
```

## ANSI/VT color integration notes
- The ANSI module (`components/ansi/`) is initialized automatically by `shell_init()`.
- Command output MUST use the semantic palette in `components/ansi/ansi_palette.h` through
  `shell_transcript_appendf_ansi()`: `SH_HEAD`, `SH_LBL`, `SH_OK`, `SH_ERR`, `SH_WARN`, `SH_MUTE`,
  `SH_VAL`, `SH_NUM`, `SH_PATH`, etc. Never pick a raw `@`-specifier at a call site.
- The palette maps onto the standard 16 colors: bright green headings, cyan labels, green success,
  red errors, yellow warnings, bright magenta numbers, grey muted text.
- The ANSI palette is configurable via `P4_CONFIG_ANSI_*` (and the `SH_*`) macros in
  `p4minishell_config.h` / `ansi_palette.h`.
- LVGL transcript is a span group (`lv_spangroup`) that renders the ANSI colours as per-span
  text colours; UART console receives the raw ANSI for native terminal rendering.
- Never hardcode ANSI escape sequences in command output — use the `SH_*` palette macros.
- Available low-level format specifiers (already wrapped by the `SH_*` macros): `@R` (reset),
  `@B` (bold), `@D` (dim), `@I` (italic), `@U` (underline), `@k`-`@w` (standard FG colors),
  `@K`-`@W` (bright FG colors).

## USB keyboard integration notes
- USB keyboard auto-detection runs in the periodic header status refresh timer.
- When a USB HID keyboard is attached, `keyboard_set_external_input(true)` hides the on-screen keyboard.
- When detached, `keyboard_set_external_input(false)` restores the on-screen keyboard.
- USB keystrokes are routed to the shell CLI via `shell_usb_keyboard_input()` bridge.
- The bridge uses `lv_async_call` to safely manipulate the input line from the LVGL task context.
- Full US keyboard layout is supported: letters, numbers, symbols, keypad, navigation, function keys.
- Modifier keys (Shift, Ctrl, Alt, GUI) are tracked for proper shifted character mapping.
- Users can force the on-screen keyboard visible via `keyboard_force_visible()` / `keyboard_clear_force_visible()`.
- `usb_key_to_ascii_full()` and `usb_key_name_full()` are available for external key mapping.

## Window manager integration notes
- The window manager (`components/windows/`) OWNS all LVGL screen-level widgets.
- `windows_init()` must be called after `display_init()` and from the LVGL task context.
- `windows_deinit()` must be called before rebuilding the UI after rotation.
- All window objects are accessed via `windows_get_*()` accessors — never stored as static variables.
- Window region dimensions are computed dynamically from display resolution via `windows_scale_height_percent()` and `windows_scale_width_percent()`.
- All styling uses semantic color names via `windows_get_color()`.
- The window manager delegates header creation to `header_init()`/`header_deinit()`.
- The window manager queries display resolution from `display_get_width()`/`display_get_height()`.

## Display manager integration notes
- The display manager (`components/display/`) OWNS all display hardware state.
- `display_init()` must be called first, before any LVGL UI construction.
- `display_register_ui_rebuild_callback()` must be called after `display_init()` so rotation changes trigger full UI rebuilds.
- All display operations (brightness, rotation, power, info) go through the display manager's public API.
- The display manager handles touch handle acquisition and rotation remapping internally.
- `display_get_lvgl_handle()` is available if direct LVGL access is needed (e.g., for `lv_display_get_vertical_resolution()`).
- `display_get_info()` provides comprehensive diagnostics for `sysinfo` output.
- Thread safety: all display manager state is protected by critical sections; safe to call from any task context.
- Dynamic refresh rate change is noted as not supported on the current JD9165 panel (fixed 80 MHz pixel clock).
- The display manager does NOT own LVGL widgets or UI layout — that remains the shell's responsibility.

## Header integration notes
- The header is passive and display-only. It must not own Wi-Fi, Bluetooth, USB, SD, or battery runtime behavior.
- All `header_update_*()` functions are safe to call from any task context.
- State is set immediately (atomic bool/int writes); render is scheduled via LVGL async dispatch.
- If async dispatch fails, a synchronous `header_render()` fallback ensures the widget updates.
- Read Wi-Fi RSSI through `networking_wifi_get_rssi()` (never call `esp_wifi_sta_get_ap_info()`
  outside `components/networking/`); battery through the shell ADC helper.
- `header_notify(level, text, timeout)` is async-safe (uses LVGL async dispatch
  internally) and queues into a fixed FIFO (`header_notify_queue.c`); a busy center
  does not drop a new alert. `header_set_notification()` is the INFO wrapper.
  An empty text flushes the queue (`notify -`). Use `shell_header_notify_level()`
  to pass a severity (info/warn/error) from a leaf.
- Header is non-scrollable, resolution-scaled, left-to-right status icons; the
  center shows the clock when idle and the active notification otherwise.
- Status indicators have two styles (`P4_CONFIG_HEADER_STATUS_STYLE`): verbose words
  (`WiFi HI`, `USB ON`) or compact colored glyphs (`W BT U S` / `M C B`) that return
  the reclaimed width to the notification area. Both styles color by state.
- The `A` activity indicator appears only while a C6 OTA or a background job runs;
  its inputs come through `shell_command_ops_t` (`c6ota_is_busy`, `bg_jobs_running`).
- The header poll is adaptive (`P4_CONFIG_HEADER_REFRESH_*`): the pure
  `components/header/header_refresh.c` chooses the next interval from the
  situation, the shell assembles the inputs, and main reschedules its one timer.
  Expensive telemetry is separately throttled by
  `P4_CONFIG_HEADER_TELEMETRY_PERIOD_MS`; never call `uxTaskGetSystemState()` at
  the fast poll rate.
- State classification (glyph, tone, thresholds) lives once in the pure
  `components/header/header_status.c`; `header.c` maps the tone onto a theme color
  (`theme.text` = green, `theme.warn` = amber, `theme.err` = red, `theme.text_muted`
  = absent). Never re-derive a threshold or pick a color at a call site.
- Tap an indicator to show a one-line detail in the notification area. The shell
  registers a long-press handler with `header_register_status_action()` (called by
  `command_init()`) that runs the matching `wifi|bluetooth|usb|sd|mem|top|battery`
  status command; the header itself never depends on the command module.
- SD indicator shows persistent state (NO/INS/ON/ERR): green mounted, amber inserted,
  red error, muted none.
- Battery is ALWAYS visible — shows "BAT N/C" with muted styling when ADC is not connected.
- Memory (MEM), CPU (CPU bar + %), and Battery (BAT bar + %) are in the system panel on the far right.
- All system panel values (MEM, CPU, BAT) are dynamically linked to FreeRTOS runtime statistics.
- `header_update_battery(int percent, bool adc_ready)` — pass adc_ready=false to show N/C state.
- `header_update_mem(uint32_t free_heap, uint32_t total_heap)` — real-time heap from FreeRTOS.
- `header_update_cpu(int percent, uint32_t task_count)` — real-time CPU from runtime stats.
- `header_update_uptime(uint32_t seconds)` — system uptime in seconds.
- CPU usage is calculated from FreeRTOS idle task runtime counter deltas (CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS).
- Falls back to heap-ratio approximation when runtime stats are unavailable.

## Example command dispatch
This is the shape of `shell_execute_command_core()` in `components/command/command.c`.
Note that the module-routed handlers receive `command` (the original unsplit line), not the
tokenized `argv`, because each of them re-parses its own subcommand grammar.

```c
bool shell_execute_command_core(char *command)
{
    char *argv[P4_CONFIG_COMMAND_ARGV_MAX];
    char *trimmed = shell_trim(command);
    int argc;

    /* A pending OTA confirmation swallows the line before any command lookup,
     * so a stray "YES" is never dispatched as a shell command. */
    if (c6ota_try_handle_input(trimmed)) {
        return true;
    }

    if (strchr(trimmed, '|') != NULL) {
        shell_execute_pipe(trimmed);
        return true;
    }

    argc = shell_split_args(trimmed, argv, P4_CONFIG_COMMAND_ARGV_MAX);
    if (argc == 0) {
        return false;
    }

    if (shell_text_equals_ignore_case(argv[0], "wifi")) {
        networking_handle_wifi_command(command);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[0], "bluetooth") ||
        shell_text_equals_ignore_case(argv[0], "bt")) {
        bluetooth_handle_command(command);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[0], "usb")) {
        usb_handle_command(command);
        return true;
    }

    if (shell_text_equals_ignore_case(argv[0], "c6ota")) {
        c6ota_perform(argc >= 2 ? argv[1] : NULL);
        return true;
    }

    /* ... remaining built-ins ... */

    /* Fall through to batch file execution, then report unknown. */
    return false;
}
```

## OTA-specific runtime flow
1. Validate the requested source and queue the exact YES confirmation prompt.
2. For HTTP or HTTPS, wait for Wi-Fi readiness through `networking_wifi_wait_for_ota()` and download the full image first.
3. Validate the ESP-IDF app header and ESP32-C6 chip ID.
4. Capture the current Wi-Fi restore state through `networking_wifi_capture_restore_state(...)`.
5. Stop Wi-Fi completely for OTA, keep the hosted transport alive, and switch into Wi-Fi-off OTA mode.
6. Transfer the image over `esp_hosted_slave_ota_begin/write/end/activate` with the existing fixed chunk size and progress formatting.
7. Request post-OTA Wi-Fi restore on success, or restore Wi-Fi immediately after failures.

## Error reporting expectations
- `networking`, `bluetooth`, and `c6ota` are shell-oriented modules. They report meaningful state through transcript text and debug-history hooks rather than through a large return-value API.
- `usb` follows the same shell-oriented rule: MSC mount or listing and HID enable or disable state stay transcript-visible instead of introducing a separate structured shell protocol.
- OTA failures may include ESP-IDF names such as `ESP_ERR_INVALID_ARG`, `ESP_ERR_INVALID_STATE`, `ESP_ERR_INVALID_SIZE`, `ESP_ERR_NOT_FOUND`, `ESP_ERR_NOT_SUPPORTED`, `ESP_ERR_NO_MEM`, and `ESP_FAIL`.
- Caller code should not rewrite module-owned shell messages if behavior compatibility matters.

## Host-side integration (P4Sync)

External desktop/agent clients do **not** extend the firmware: they consume the
existing USB harness from the host. `tools/p4sync/` exposes the same operations
as an agent-friendly CLI and a JSON-lines bridge (`one request per stdin line`,
`one JSON response or event per stdout line`), reusing `DeviceSession`,
`sdbridge` (SDFX), `pim_sync` (PIMX) and screenshot capture. Do not add a second
serial implementation, framing engine, device-side index or new firmware verb
to serve a host tool — add a verb to `command` only when the firmware itself
needs it, and expose it through the bridge's shared `data` schema.

- The Windows 11 WPF client in `apps/p4sync_gui/` is a pure JSON client (BCL +
  platform SDK, no NuGet packages); it never opens a port or parses a device
  frame. Credentials belong to the OS (Windows Credential Manager), not the repo.
- Protocol compatibility is a hard refusal on an unmatched `sync.proto` tag or
  missing capability; `limit.screenshot` is optional but strictly parsed when
  advertised. Transport and merge rules stay in the shared harness.
- Board-free verification: `python tools/p4sync_gate.py --check` (51 checks),
  `--self-test` (22 red canaries), `--parity` (65), plus `dotnet build apps/p4sync_gui/P4SyncGui.sln
  -c Release` and `dotnet run --project apps/p4sync_gui/tests/P4SyncBridge.Tests`
  on Windows. These are CI pre-gates, not hardware sign-off (`harness.md` §0/§2.2).
- Full contract: [`tools/p4sync/README.md`](tools/p4sync/README.md) and
  [`apps/p4sync_gui/README.md`](apps/p4sync_gui/README.md).

## Compatibility rules
- Keep the ESP-Hosted dependency aligned with the current project baseline in `main/idf_component.yml`, and keep `test/main/idf_component.yml` pinned to the same versions.
- Preserve the existing shell-visible command surfaces for `wifi`, `bluetooth`, `usb`, and `c6ota`.
- Preserve the exact OTA confirmation, progress, success, and failure strings.
- Do not reintroduce pre-OTA `esp_hosted_deinit()` on this esp32p4 baseline.
- Keep `c6ota default` aligned with the long-filename-safe SD lookup for `esp32c6_hosted_slave.bin` and `network_adapter.bin`.
- Never add `main` to a component's `REQUIRES` list; that inverts the layering. Use a registered operations table instead.
- Never add `command` to the `REQUIRES` list of `shell`, `storage`, or `batch`, and never add `batch` to `storage`. Those are the same inversion one layer down; use `shell_command_ops_t` or `batch_command_ops_t`.
- Never add bridge trampolines that forward a call from one layer to an implementation in another. Move the implementation to the owning module.
- When a component gains a new dependency, add its directory to `EXTRA_COMPONENT_DIRS` in `test/CMakeLists.txt` so the unit-test project keeps building. A brand-new component must also be added to the root `CMakeLists.txt`.
- Keep `shell_execute_command_core()` the only dispatcher. New commands add a dispatch arm there and put the implementation in the module that owns the domain.


---

# Source: file_support.md

# P4MiniShell File Format Support

Complete reference of all file formats supported by P4MiniShell, including viewing, editing, rendering, and processing capabilities.

---

## Document Formats

| Extension | Format | View | Edit | Render | Notes |
|-----------|--------|------|------|--------|-------|
| `.txt` | Plain Text | ✅ | ✅ | ✅ | Full syntax highlighting in editor |
| `.md` / `.markdown` | Markdown | ✅ | ✅ | ✅ | Full CommonMark + extensions (tables, fenced code, task lists) |
| `.html` / `.htm` | HTML | ✅ | ✅ | ✅ | ANSI-rendered in transcript, syntax highlighted in editor |
| `.epub` | EPUB e-book | ✅ | ❌ | ✅ | ZIP-based, OPF/NCX/nav parsing, chapter navigation |
| `.json` | JSON | ✅ | ✅ | ✅ | Validation, pretty-print, query via `json` command |
| `.csv` | CSV | ✅ | ✅ | ✅ | Grid view, `=EXPR` evaluation, `csv` command verbs |
| `.ini` | INI | ✅ | ✅ | ✅ | Section/key editing, `ini` command verbs |
| `.xml` | XML / XHTML | ✅ | ✅ | ✅ | Rendered through the browser DOM (`components/markdown/dom_xml.c`) |
| `.yaml` / `.yml` | YAML | ✅ | ✅ | ⚠️ | View/edit only, no rendering |

---

## Image Formats

| Extension | Format | View | Edit | Render | Notes |
|-----------|--------|------|------|--------|-------|
| `.bmp` | BMP | ✅ | ❌ | ✅ | 24/32-bit BI_RGB, top-down/bottom-up, fit-to-screen decode |
| `.png` | PNG | ✅ | ❌ | ✅ | Native decode via `imgdec` (LodePNG), scaled to RGB565; also used by emoji packs |
| `.jpg` / `.jpeg` | JPEG | ✅ | ❌ | ✅ | Native decode via `imgdec` (TJpgDec), scaled to RGB565; also used by emoji packs |
| `.gif` | GIF | ⚠️ | ❌ | ⚠️ | Via external tools only |

**Legend:** ✅ = Full support, ⚠️ = Partial/External, ❌ = Not supported

---

## Archive Formats

| Extension | Format | Create | Extract | List | Verify | Notes |
|-----------|--------|--------|---------|------|--------|-------|
| `.p4a` | USTAR (POSIX tar) | ✅ | ✅ | ✅ | ✅ | CRC manifest trailer, host tar compatible |
| `.zip` | ZIP | ✅ | ✅ | ✅ | ✅ | Stored (0) + Deflate (8), CRC-32 per member; created by `components/zip/zip_writer.c` |
| `.epub` | EPUB (ZIP-based) | ❌ | ✅ | ✅ | ✅ | OPF/NCX/nav parsing, chapter rendering |
| `.tar` | USTAR tar | ⚠️ | ✅ | ✅ | ⚠️ | Via archive command if .p4a |

**Operations:**
- `archive create <file> <paths...>` — Create archive (auto-detect format by extension)
- `archive extract <file> [dest]` — Extract with safety checks
- `archive list <file> [/b]` — List contents (bare names with `/b`)
- `archive verify <file>` — CRC/checksum verification
- `backup <file> [paths...]` — System backup (USTAR only, defaults to DBS + alarms)

---

## Code & Script Formats

| Extension | Format | View | Edit | Run | Syntax Highlight |
|-----------|--------|------|------|-----|------------------|
| `.bat` | Batch | ✅ | ✅ | ✅ | ✅ |
| `.py` | Python | ✅ | ✅ | ❌ | ✅ |
| `.c` / `.h` | C/C++ | ✅ | ✅ | ❌ | ✅ |
| `.cpp` / `.hpp` | C++ | ✅ | ✅ | ❌ | ✅ |
| `.js` | JavaScript | ✅ | ✅ | ✅ | ✅ | Run with `js run <file.js>` |
| `.json` | JSON | ✅ | ✅ | ❌ | ✅ |
| `.lua` | Lua | ✅ | ✅ | ❌ | ✅ |
| `.sh` | Shell | ✅ | ✅ | ❌ | ✅ |
| `.md` | Markdown | ✅ | ✅ | ❌ | ✅ |
| `.html` | HTML | ✅ | ✅ | ❌ | ✅ |
| `.css` | CSS | ✅ | ✅ | ❌ | ✅ |
| `.ini` | INI | ✅ | ✅ | ❌ | ✅ |

**Batch execution:** `launch <name>`, `start ( ... )`, `for`/`while`/`if`/`switch` control flow

---

## Data & Config Formats

| Extension | Format | Purpose | Tools |
|-----------|--------|---------|-------|
| `.ini` | INI config | App/device config | `ini` command, `appconfig` |
| `.csv` | CSV data | Tabular data | `csv` grid/eval, `db` import/export |
| `.json` | JSON | Data interchange | `json validate/pretty`, `db` import/export |
| `.vcard` / `.vcf` | vCard | Contacts | `pim` sync |
| `.ics` / `.ical` | iCalendar | Calendar events | `pim` sync, `alarm` |
| `.pem` / `.der` | X.509 certs | TLS trust store | `certs` command |
| `.p4a` | USTAR archive | Backups | `archive`, `backup` |
| `.zip` | ZIP archive | General archives | `archive` |
| `.rss` / `.atom` / `.xml` (feed) | RSS 2.0 / Atom 1.0 | Syndication feeds | `components/rss` (`rss_parse`, `rss_fetch`) |
| `.json` (feed) | JSON Feed 1.x | Syndication feeds | `components/rss` (parsed through `components/json`) |

---

## Executable & Firmware Formats

| Extension | Format | Purpose | Tools |
|-----------|--------|---------|-------|
| `.bin` | Binary firmware | OTA updates | `c6ota`, `send`/`receive` |
| `.elf` | ELF executable | Debugging | `addr2line` via host |
| `.p4a` | P4MiniShell archive | Backup/restore | `archive`, `backup` |

---

## Emoji Packs (v1.4.3)

| Path | Format | Meaning |
|------|--------|---------|
| `EMOJI/EMOJI.INI` | INI (shared core) | Index: `HEXCODEPOINT=FILE`, optional `HEXCODEPOINT.cells=1|2` |
| `EMOJI/*.BMP` | BMP | Pack glyph, decoded by `imgdec`/`gfx` and drawn as cell-ramp pixels |
| `EMOJI/*.PNG` | PNG | Same, with alpha composited by the shared decoder |

The pack lives at the root of SD or USB (SD wins). No pack is required: the
firmware's built-in retro MS-DOS/CP437 map is the default look. Single
codepoints only; ZWJ sequences, flags and skin tones fall back to their
components.

## Font Formats

| Extension | Format | Support | Notes |
|-----------|--------|---------|-------|
| `.ttf` | TrueType | ✅ | SD card fonts, `font set reading <name>` |
| `.otf` | OpenType | ⚠️ | May work if TTF-compatible |
| `.bdf` | Bitmap | ⚠️ | Limited support |
| `.fnt` | Custom | ✅ | Built-in `unscii_16`, `montserrat_14` |

---

## Audio Formats

| Extension | Format | Play | Record | Notes |
|-----------|--------|------|--------|-------|
| `.wav` | WAV (PCM) | ✅ | ✅ | `wavplay`, `mic` |
| `.mp3` | MP3 | ❌ | ❌ | Not supported |
| `.ogg` | Ogg Vorbis | ❌ | ❌ | Not supported |

---

## Special Formats

| Extension | Format | Purpose | Support |
|-----------|--------|---------|---------|
| `.p4a` | USTAR backup | System/user backups | Full |
| `.epub` | EPUB e-book | Reading | Read + render |
| `.zip` | ZIP archive | General archiving | Create/extract/verify/list |
| `.p4a` | USTAR | System backups | Create/extract/verify |

---

## Command Summary by Format

| Format | View | Edit | Render | Extract | Create | Verify |
|--------|------|------|--------|---------|--------|--------|
| Text (`.txt`) | `type`, `more` | `edit` | — | — | `write`, `append` | — |
| Markdown (`.md`) | `type`, `view` | `edit` | `markdown export` | — | `edit` | — |
| HTML (`.html`) | `type`, `view` | `edit` | `type` (auto) | — | `edit` | — |
| Markdown (`.md`) | `type`, `view` | `edit` | `markdown export` | — | `edit` | — |
| EPUB (`.epub`) | `epub read` | — | `epub read` | `epub extract` | — | `epub info` |
| ZIP (`.zip`) | `archive list` | — | — | `archive extract` | `archive create` | `archive verify` |
| USTAR (`.p4a`) | `archive list` | — | — | `archive extract` | `archive create`, `backup` | `archive verify` |
| Markdown (`.md`) | `type`, `view` | `edit` | `markdown export` | — | `edit` | — |
| JSON (`.json`) | `type`, `json pretty` | `edit` | `json pretty` | — | `write` | `json validate` |
| CSV (`.csv`) | `type`, `csv rows` | `edit` | `csv eval` | — | `write` | — |
| BMP (`.bmp`) | `view` | — | `view` (fit) | — | `gfx image` | — |
| JSON (`.json`) | `type`, `json pretty` | `edit` | `json pretty` | — | `write` | `json validate` |

---

## Rendering Pipeline

```
File → Detect format → Select renderer → Output
         ↓
    ┌────┴────┐
    │         │
 Text/Markdown  HTML/EPUB    Image     Archive
    │            │            │          │
 markdown.c  html_read.c    gfx/        archive.c
  (renderer)  (renderer)   imagefmt.c  (USTAR/ZIP)
    │            │            │          │
    └────┬─────┴────┬───────┴────┬─────┘
         │          │            │
         ▼          ▼            ▼
    ANSI SGR    ANSI SGR    RGB565      File list
    sequences   sequences   canvas    + metadata
         │          │            │          │
         └──────────┴────────────┴──────────┘
                    │
                    ▼
            Transcript / Display
```

---

## Configuration

All format limits are configurable via `p4minishell_config.h` / `p4minishell_config.yaml`:

| Config | Default | Description |
|--------|---------|-------------|
| `P4_CONFIG_HTML_RENDER_MAX_BYTES` | 256 KiB | Max HTML render size |
| `P4_CONFIG_MD_EXPORT_MAX_BYTES` | 256 KiB | Max Markdown export |
| `P4_CONFIG_IMAGE_MAX_BYTES` | 4 MiB | Max BMP image size (covers the Tab5's 1280x720 screenshot with headroom) |
| `GFX_IMAGE_MAX_W` / `GFX_IMAGE_MAX_H` | 1280 / 1280 | Fit-to-screen RGB565 target caps (`components/gfx/gfx.h`) |
| `P4_CONFIG_IMGDEC_MAX_BYTES` | 1 MiB | Max PNG/JPEG file the image path ingests |
| `P4_CONFIG_IMGDEC_MAX_W` / `P4_CONFIG_IMGDEC_MAX_H` | 512 / 512 | Native PNG/JPEG decode pixel cap |
| `P4_CONFIG_VGA_W` / `P4_CONFIG_VGA_H` | 320 / 200 | Indexed Mode 13h canvas geometry |
| `P4_CONFIG_ARCHIVE_MAX_ENTRIES` | 512 | Max archive members |
| `P4_CONFIG_ARCHIVE_CHUNK_BYTES` | 4 KiB | Archive I/O chunk size |
| `P4_CONFIG_CHAT_INBOX_MAX` | 32 | Chat inbox message cap |
| `P4_CONFIG_CHAT_LOG_MAX` | 128 | Chat log message cap |

---

## Adding New Formats

To add a new file format:

1. **Detector:** Add to `filetype.c` `filetype_of()` with extension + magic bytes
2. **Renderer:** Implement in appropriate component (`markdown`, `html`, `gfx`, `archive`, `epub`)
3. **Command verbs:** Add to appropriate `*_commands.c` with help/completion
4. **Documentation:** Update this file (`file_support.md`) and `command.md`
5. **Tests:** Add unit tests in `test/main/test_<format>.c`
6. **Config:** Add `P4_CONFIG_*_MAX_BYTES` etc. to config header/YAML

---

## Version History

- **v1.7.0** - Mode 13h-style indexed canvas surfaces: `gfx vga`, `draw vga`,
  `image /vga`, `video /vga`, `gfx3d vga` and `browser vga` present BMP/PNG/JPEG
  art through one 320x200 8bpp VRAM plane and one 256-entry palette inside the
  one RGB565 surface (`gfx_vga_*`), with no second decoder or palette. EPUB
  chapter art uses the same quantiser. No new file format was added; the image
  caps are unchanged (`GFX_IMAGE_MAX_W/H` 1280x1280, `P4_CONFIG_IMAGE_MAX_BYTES`
  4 MiB, `P4_CONFIG_IMGDEC_MAX_W/H` 512x512, `P4_CONFIG_IMGDEC_MAX_BYTES` 1 MiB).
- **v1.4.3** - emoji packs (`EMOJI/EMOJI.INI` + BMP/PNG) and the built-in
  retro fallback; CSS alpha (`rgba()`, `transparent`, `opacity`) in HTML and
  the canvas; PNG/JPEG rows corrected (native decode has shipped since the
  `imgdec` round).

| Version | Date | Changes |
|---------|------|---------|
| 1.7 | 2026-11-28 | Indexed Mode 13h canvas surfaces over the one RGB565 raster path (`gfx vga` + the opt-in `/vga` surfaces); no new file formats |
| 1.0 | 2026-10-12 | Initial: Text, Markdown, HTML, BMP, USTAR, ZIP, EPUB |
