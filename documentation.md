# P4MiniShell Technical Documentation

This is the technical reference for how P4MiniShell is built: the module
layout, the boot sequence, the data flow, and the rules each subsystem
follows. It is aimed at developers extending or porting the firmware.

If you are new, start with [`readme.md`](readme.md) (what it is and how to run
it) and [`tutorial_getting_started.md`](tutorial_getting_started.md). To add
code, see [`SDK.md`](SDK.md); for the command surface, see
[`command.md`](command.md); for the API, see [`API.md`](API.md); for the
working rules, see [`ai-context.md`](ai-context.md).

- **Version:** v1.8.0 · **Target:** ESP32-P4 + ESP32-C6 · **ESP-IDF:** v5.5.7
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
  storage_csv.c                 Shared RFC-4180 CSV core (split/quote/read/next/write; `csv`, `import`/`export`, spreadsheet and vault)
  trash.c                       Recycle bin
components/batch/               Batch engine (labels, for/for /f, pipes, env, PATH, aliases, binds)
  batch_expr.c / calc.c         Integer-expression evaluator + floating-point calculator
components/boot/                CONFIG.SYS parser + AUTOEXEC.BAT runner + default-file generation
components/browser/             Browser memory caches: PSRAM image cache + rendered-page back/forward cache
components/command/             Command dispatch, worker task, pipeline, and the split *_commands.c verb files (incl. download_commands.c)
components/applib/              Native-app runtime library (transcript stdout, memory, time, input, state, ABI)
components/modal/               Shared modal runtime + ready-made surfaces (dialog/list/ask/browse/view/hexview/image/form, plus mpick/mprog/mformx/mstack sessions)
components/editor/              `edit` editor: byte-preserving document model + LVGL surface + focus/spell/templates
components/tui/                 TUI 100x30 cell buffer + draw primitives + tui_flush; tui_frame.h (one double-buffered renderer/dirty-rect/sampler) + tui_widgets.h (focus/layout/scroll/route)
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
on retro MS-DOS: a 100x30 CP437 cell grid, box-drawn panels, the DOS/CGA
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
| `vault …` | `components/vault/`, `components/p4crypto/`, `components/command/vault_commands.c`, `components/storage/storage_csv.c` | The ONE encrypted vault (AES-256-GCM records, PBKDF2-SHA256 KEK, header/index/record integrity) and the ONE CSV import/export path; `export-csv` is the explicit, YES-gated plaintext escape hatch. |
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
shipped code and are board-free pre-gates only — the on-board suites and the
v1.7.0–1.7.3 hardware records are the authority (`harness.md` §0/§2.2).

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

Intentionally thin (~980 lines). It owns only:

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

**File layout.** The component is seven translation units, split so the pure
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
- `shell_debug.c` — the structured debug-event ring and its formatters.
- `locale.c` — locale-aware date/time/number formatting.

Objects crossing a seam are defined once and declared in
`shell_core_internal.h` / `shell_transcript_internal.h`; neither internal
header is part of the public API (`shell.h` is unchanged).

- **Transcript system**: Scrollable LVGL span group backed by a 65536-byte ANSI buffer
  (`P4_CONFIG_TRANSCRIPT_BYTES`, PSRAM) with overflow protection. Appends track the buffer length
  (`s_transcript_len`/`s_transcript_ansi_len`) and a scrollback **epoch** (bumped whenever the
  buffer head moves: reset/trim/truncation), so no `strlen` scan is needed per line and the
  render detects truncation in O(1); the
  memory-pressure guard trims the oldest scrollback silently (keeping the newest three
  quarters; the on-screen marker was removed in v1.4.1). New output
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
- **Windowed span materialization and scroll fast path**: only the rows overlapping the viewport
  (± `P4_CONFIG_TRANSCRIPT_WINDOW_MARGIN_PX`, capped at `P4_CONFIG_TRANSCRIPT_WINDOW_ROWS`) are
  materialized as spans; a full-height invisible spacer keeps the scroll extent. A dense window that
  would exceed `P4_CONFIG_TRANSCRIPT_MAX_SPANS` is re-rendered as one plain span, so the internal-heap
  budget holds without dropping rows. During a fling the window is drawn as one plain span per row
  (SCROLL events are throttled to `P4_CONFIG_TRANSCRIPT_SCROLL_REBUILD_MS` and the trailing rebuild runs
  from the apply timer); full colour is restored after `P4_CONFIG_TRANSCRIPT_SCROLL_COLOR_MS` of scroll
  idle. LVGL's refresh period is 16 ms (`CONFIG_LV_DEF_REFR_PERIOD`) instead of the 33 ms default,
  because the P4 software-rotates every flush and the 30 fps cap made scrolling feel jerky.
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
- **Dispatcher**: `shell_execute_command_core()` — 273 distinct `argv[0]` spellings (aliases included) with family routing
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
- **Refresh rate**: Query current refresh rate (~60 Hz from panel timing); dynamic rate changes are not supported on the JD9165 panel (the setter was removed in v1.7.0, bugs.md C5)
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
built on the same runtime (v0.35.0: 6 surfaces; now 12 ready-made surfaces
plus the editor).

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

- **Cell buffer** (`components/tui/tui.h` `tui_cell_t { char utf8[4]; uint8_t fg/bg/attr; }`, `components/tui/tui.c` `tui_cell_set` via `strncpy`): logical grid starts at `P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` (`100×30` `p4minishell_config.h`, DOS parity) and follows the panel aspect at runtime (`tui_get_cols()`/`tui_get_rows()`: 80 columns kept while a committed cell fits them, extra height becomes rows); it is a heap cell buffer (PSRAM preferred, `heap_caps_malloc MALLOC_CAP_SPIRAM`) with fg/bg/attribute per cell. Clamped to the logical grid, never to pixels; each cell holds full UTF-8 (3-byte box glyphs). Previously `utf8[2]` truncated box draws — fixed to `utf8[4]`.
- **Drawing primitives** (`components/tui/tui.c` `tui_draw_box`, `components/tui/tui.c` `tui_draw_line`, `components/tui/tui.c` `tui_fill`, `components/tui/tui.c` `tui_print_at`): `tui_draw_box` honors `single`/`double`/`rounded` via `SH_BOX_*` UTF-8 (`SH_BOX_TL`/`TR`/`BL`/`BR`/`H`/`V` vs `SH_BOX_TL2`/`H2`/`V2` vs `SH_BOX_TLR`/`TRR`/`BLR`/`BRR`) and optional centered title; `tui_draw_line` honors `single`/`double`/`heavy`; interior cleared; all via `tui_cell_set`.
- **Flush / color** (`components/tui/tui.c` `tui_flush`): coalesces cells by fg, emits `#RRGGBB ` prefix per fg run using `ansi_get_palette_color` (`components/ansi/ansi.c`) PowerShell palette (no duplicate palette), wraps run UTF-8 and `#` suffix, rows joined by `\n`, set via `lv_label_set_text` on `s_tui_label` (`lv_label_set_recolor true`) under `lvgl_port_lock`. Default fg 16 emits no tag. `tui_set_default_color` (`components/tui/tui.c`) backs `color`; `tui_set_cursor` (`components/tui/tui.c`) backs `locate`.
- **Live region mapping**: TUI uses its own `s_tui_container`/`s_tui_label` inside `windows_enter_tui_mode()`/`windows_exit_tui_mode()` (`components/windows/windows.c`). The transcript container is an **app surface** (see "App surfaces" below): the window manager pins it to the surface origin, drops its padding, suppresses transcript follow-to-bottom and auto-hides the on-screen keyboard while the app owns it. `tui_apply_layout()` (`components/tui/tui.c`) maps the live logical grid (80 columns where a committed cell fits them, with extra panel height as rows, chosen by the pure `tui_grid_resolve()`) onto the live transcript region by picking the largest committed cell font that fits (`components/tui/tui_fonts.c`, generated by `tools/gen_tui_font.py`: 12x24 for fullscreen, 12x20 windowed, plus 10x16/8x12/8x8 fallbacks), sizing the label to the exact grid and centring it (glyph-aware centering: each cell font's advance is measured and the grid is pixel-centered; title background is an overlay label synced at flush); it re-runs on keyboard show/hide, fullscreen and rotation via the window manager's surface-layout callback, reflowing the grid in place when the panel aspect changes. Header kept visible by default; `tui_enter_fullscreen`/`tui_exit_fullscreen` (`components/tui/tui.c`) call `windows_set_fullscreen`/`header_set_visible` to hide the header completely when fullscreen. `tui status` reports the transcript rect, the app viewport the grid is resolved against, live cols/rows, fullscreen, and bound cell font `WxH (slot N of M)` or `(unbound)`.
- **Fullscreen**: global `draw fullscreen on|off` and per-app `tui fullscreen on|off` both route to `tui_enter_fullscreen`/`tui_exit_fullscreen`; `windows_is_fullscreen()` guards state. Keyboard scaling remains dynamic via `windows_notify_keyboard_visibility` even when header is hidden.
- **Prompt**: all inputs honor `shell_prompt_render_plain()` (`components/shell/shell.c`): `main/main.c` input line echo `SHELL_PROMPT` → `shell_prompt_render_plain()`, `components/modal/modal_surf.c` `ask` placeholder + `keyboard_bind_textarea` (`components/keyboard/keyboard.c`), shell echo situational color (`SH_PROMPT`). `PROMPT=` template (`$p $g` etc) renders everywhere.
- **Font** (`managed_components/lvgl__lvgl/src/font/lv_font_unscii_16.c`, `sdkconfig.defaults` `CONFIG_LV_FONT_UNSCII_16=y`): extended `unscii_16` in-place with box-drawing U+2500-U+257F (128 glyphs) and symbols U+2600-U+26FF (256 glyphs), 384 glyphs total, cmaps 3, no duplication (previously the `-r` range duplicated the two blocks). `windows_get_terminal_font()` returns this font for the shell transcript. The TUI grid does **not** use it: it uses the generated cell fonts in `components/tui/tui_fonts.c` so the logical grid (80 columns, panel-derived rows) scales to the live region (the terminal font is fixed at 16 px and cannot fit 80 columns). **Coverage (v1.7.3):** the generated cell fonts cover ASCII 0x20-0x7F, ISO-8859-1 letters 0xA0-0xFF, general punctuation 0x2000-0x206F, box drawing 0x2500-0x257F, geometric shapes 0x25A0-0x25FF and symbols 0x2600-0x26FF (`tools/gen_tui_font.py` RANGES, regenerated from unscii-8), and the browser `dom_presentation` passes Latin-1 letters and geometric shapes to the cell sink instead of `?`. **Double-glyph set corrected**: the `SH_BOX_*2` and `SH_BOX_*R` macros now map to true CP437 doubles (U+2550–U+256C), not duplicated singles; validated by `tui selftest` (palette + coverage + metrics).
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
- **Scaling**: the surface registers a layout callback that re-maps it to `windows_get_app_viewport()` on every keyboard/fullscreen/rotation change. The TUI re-maps its `100x30` grid to the region (cell fonts, above); the `gfx` canvas is scaled with a uniform "contain" `lv_image_set_scale` and centred (V10). `gfx show` diffs against a shadow copy to invalidate only the changed rectangle; the direct DPI **VSYNC partial-present staging** writes that dirty rectangle straight into the scanned framebuffer and is enabled only on an unrotated display (logical geometry == native framebuffer). On rotated displays it falls back to LVGL's rotated flush path (v1.7.3 V34: the staged path smeared logical-stride rows across the native framebuffer and produced the bounce ghosting/streaks).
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
- **ESP-IDF**: v5.5.7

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
  The board-free gate is `tools/p4sync_gate.py --check` (64 checks; 25
  red canaries with `--self-test`; 78 with `--parity`) and the typed `diag`
  command runs the `p4diag` board diagnostics over the bridge. See
  [`tools/p4sync/README.md`](tools/p4sync/README.md) and
  [`apps/p4sync_gui/README.md`](apps/p4sync_gui/README.md); a mock pass is a
  pre-gate, never hardware sign-off (`harness.md` §0/§2.2).
- **Autonomous dogfooding.** `tools/dogfood.py` + `tools/p4test/agent.py` run a
  seedable policy that exercises the shell, files, apps, modals and animation
  surfaces, screenshots every action, and journals anomalies (panic, timeout,
  blue DSI-underrun frame, blank frame, static streak, heap decline) plus a
  Markdown report under `screenshots/dogfood/<run>/`.
