# P4MiniShell - AI Context

Working agreement for AI-assisted development on P4MiniShell. Read it before
changing anything. It is the "how we work" companion to the "what the code
does" reference in [documentation.md](documentation.md).

---

## 0. Ground rules for agents

- **Never commit, push, amend, or force-push unless the user explicitly asks.**
  When asked: inspect `git status`/`git diff`/recent log, stage only intended
  files, and write a concise message in the repo's style.
- **Always fix any bug you find, even if unrelated to the current task.** A
  known failure is never acceptable to leave behind. If it truly cannot be
  fixed now, report it and land a clearly-scoped follow-up, but the default is
  to fix it immediately.
- **Read [`schematics.md`](schematics.md) before ANY task that touches hardware**
  (pins, buses, I2C addresses, display/touch, audio, storage, power/battery,
  sensors, buttons, LEDs, IO expanders, expansion headers, or board bring-up).
  It is the detailed per-board hardware reference for `jc1060p470c` and
  `m5stack_tab5` (features, pinouts, device addresses, power tree, expander
  maps). Never guess a pin or address from a schematic or re-derive it from
  code: the board_config is the machine source of truth and `schematics.md` is
  the human/agent one — keep both in sync, and update `schematics.md` in the
  same change whenever a pin/signal/device changes.
- **A change is finished only when:** the firmware **and** `test/` build with
  zero errors and zero warnings, the on-board unit suite is green, and the
  affected hardware behaviour is verified on the board. Reflash the main
  firmware after running the test app. When the change touches a source the
  host lane compiles (`test/host/`, the hardware-free translation units in
  `components/shell`, `components/clock`, `components/header`,
  `components/font`, or the real interpreter sources in `components/batch`
  linked through the host-only bridge), `tools/host_unit_run.py --static` and
  `tools/host_gen_runner.py --check` must be green too — but a host pass is
  never hardware sign-off (`harness.md` §2.2).
- **Config values are never hardcoded.** All tunables live in
  `p4minishell_config.h`, mirrored in `p4minishell_config.yaml`. Hardware pins
  live in `boards/<name>/board_config.h` / `.yaml` (default
  `boards/jc1060p470c/`, selected by `-DP4_BOARD=`); build options in `sdkconfig`.
- **No `// AI:` comments.** Write plain descriptive comments. The sanctioned
  machine-readable form is the tag block in
  [`docs/comment-tags.md`](docs/comment-tags.md)
  (`@module`/`@layer`/`@domain`/`@provides`/`@status`/`@test`/`@hard-rule`);
  a `// AI:` marker is still a release-blocking defect. Replace any that exist.
- **Docs follow code.** Update them in the same change (see Documentation
  Updates below).
- **Third-party code is only taken from a repo that actually ships a licence
  file.** A README claim is not a grant: verify the licence file exists in the
  tree (GitHub's API reports `"license": null` when none is detected). For an
  unlicensed repo, take *ideas and architecture only* and re-express them in our
  own code — copyright protects expression, not design — and record the source in
  `licence.md`. Never copy a file, a function body, or a table verbatim from a
  repo whose licence cannot be shown.

## 0.1 Agent breadcrumbs, false-green guard, and machine-readable comments

Three host-side systems make the tree navigable and keep "green" honest. They
are additive; they do not replace this document.

- **Breadcrumbs.** [`AGENTS.md`](AGENTS.md) is the orientation entry point;
  [`BREADCRUMBS.md`](BREADCRUMBS.md) + `breadcrumbs.json` are the generated
  module map (layer/domain/provides/tests/rules and a per-file trail).
  `python tools/breadcrumbs.py --for <path>` prints one file's trail. Every
  component's primary header carries the machine-readable tag block documented
  in [`docs/comment-tags.md`](docs/comment-tags.md). Dependencies stay in each
  component's `CMakeLists.txt` `REQUIRES`; never copy them into a comment.
- **Activity trail.** `python tools/agent_trail.py record ...` appends to
  `.agent/trail.jsonl` (git-ignored); `list`/`summary`/`export-md` read it.
  Record one short entry per task so the next agent can follow the work.
- **False-green guard.** `python tools/green_guard.py` rejects assertion-free
  Unity tests, declared-but-never-run tests, test files missing from the test
  `CMakeLists.txt`, zero-check `Checklist` suites, and tautological assertions.
  The p4test runner also treats a zero-assertion `Checklist`/`SuiteResult` as a
  failure. `python tools/p4test_run.py --static` runs the guards without
  hardware; `--guard` runs them before a hardware run.
- **On-device trail.** The `breadcrumb` verb prints the live location trail
  (`cwd > batch stack > bg slot > modal`); `/b` is one machine-readable line.

Regenerate the committed manifests after changing tags or components:
`python tools/comment_index.py --write` then `python tools/breadcrumbs.py --write`.

## 1. Project snapshot

**v1.8.0 encrypted-vault + renderer-integrity release.** The v1.7.0 line shipped
the signed native payload (`components/nativeexec`, launched only by a `.bat`
shim through `natrun`), AA/gradient/atlas/composite gfx, batch
`func`/`return`/`for /K`/`trap`/`str`/`map`, HTML5/CSS/JS, the TUI cell frame and
modal surfaces, the consolidated reference apps (29 launchables incl. the
COMPANION/PIM modules) and `[M-RICH-*]` markers. v1.7.1 fixed cold power-on
(V33: runtime GDB stub off by default) and v1.7.2 closed every open `bugs.md`
entry. v1.7.3 adds the board-diagnostics layer (`tools/p4diag/`: panel truth,
display, TUI conformance + serial-mirror alignment, gfx conformance +
ghost-free present, layout, soak, apps sweep over all 29 `.bat` apps; suites
`s31`-`s34`; 98 host gates / 46 canaries), the rotated-display gfx ghosting fix
(V34), TUI/HTML Latin-1 rendering (V35), the bounce demo fix (V36), the audit
2.4 UI/gfx/display burn-down (V37) and the P4Sync diagnostics workbench (`diag`
command, module split, GUI Diagnostics page). v1.8.0 adds the device-rooted
encrypted credential vault (`components/p4crypto` + `components/vault`:
AES-256-GCM records under a PBKDF2-HMAC-SHA256-wrapped DEK; `vault` with
encrypted `P4VEXP1` and browser-CSV interchange, RFC 6238 `totp` and a bounded
failed-open backoff), the shared CSV core (`components/storage/storage_csv.c`),
BLE HID device typing (`components/usb/hid_type.c`) behind a bounded key FIFO,
the Tab5 ANSI-colour and scroll fixes (F49/F50), the 256-deep key queue (F47)
and `p4sync flash`. On-board Unity is 888/0/2 on both boards; the three-sweep
F27 gate is closed. Everything host-side is a pre-gate; the on-board suites
remain the authority (`harness.md` §0/§2.2). See [`changelog.md`](changelog.md)
and [`architecture.md`](architecture.md) ADR-15..17.

| Field | Value |
|-------|-------|
| Name | P4MiniShell |
| Version | **v1.8.1** (`p4minishell_config.h` version macros; config header/yaml are updated by the build owner, not the docs pass) |
| Type | Embedded shell + application framework (palmtop / PDA / writerdeck) |
| Target | ESP32-P4 (host) + ESP32-C6 (co-processor over ESP-Hosted SDIO) |
| Framework | ESP-IDF v5.5.7 |
| UI | LVGL 9.6.1 / esp_lvgl_port 2.9.3; reference: JD9165 1024x600 + GT911; Tab5: ILI9881C/ST7123 720x1280 + integrated touch |
| License | MIT (Copyright (c) 2026 Stoian Alexandru); vendored Tab5 BSP and `tools/font_subset.py` are Apache-2.0 (see `licence.md`) |
| Boards | `boards/jc1060p470c/` (reference, ESP32-P4 Function EV Board) and `boards/m5stack_tab5/` (M5Stack Tab5); serial port `<COM_PORT>` (e.g. `COM3`/`COM6` during development) |

Recent changes are recorded in [`changelog.md`](changelog.md). Known quirks and
the bug-campaign log live in [`bugs.md`](bugs.md).

- **LVGL 9.6.0~1 upgrade (2026-11-18, builds green and hardware-verified on both boards in v1.4.3):**
  - Pin bumped in `main/idf_component.yml` (esp_lvgl_port 2.9.0 unchanged; it
    accepts `lvgl >=8,<10`). Because the four patched components are vendored
    via `EXTRA_COMPONENT_DIRS`, the component manager treats them as *local*
    components and will not fetch a new LVGL: the vendored
    `managed_components/lvgl__lvgl` tree is replaced by the 9.6.0~1 registry
    archive by hand, then the patches are re-applied.
  - 9.6 moved the public headers to `include/lvgl/` (root `lvgl.h` still
    works), deprecated the generic flag API, and made Kconfig the single
    config source. A stale 9.5 `sdkconfig.<board>` keeps
    `LV_ASSERT_HANDLER_INCLUDE="assert.h"` and emits one `#warning` per
    translation unit - delete the generated sdkconfig once.
  - Measured (jc1060p470c): flash +21,658 B, static DIRAM +152 B, LVGL
    archive +19,893 B. The extended `unscii_16` font was rebuilt for 9.6 and
    lost a duplicated 12,288-byte bitmap copy, which is why `.rodata` fell.
  - No `lv_draw_buf`/image-decoder change was needed: LodePNG still returns an
    `lv_draw_buf_t` from `lodepng_decode32`, so `components/imgdec` is
    untouched.

- **Browser dashboard + MCP round (2026-11-01, HW-verified on COM3/COM6):**
  - The browser now uses ONE DOM renderer (`components/markdown/dom_render.c`)
    for the TUI page and ANSI. `dom.c` decodes entities and stores
    `style`/`onclick`/`onload`; `css.c` supports tag/class/id/attribute
    selectors, descendant/child combinators, specificity, and inherits
    colour/emphasis; `dom_set_style` parses colour names/#rgb/#rrggbb/rgb() to
    DOS 16-colour indices. `browser_render_html` keeps the page tree for event
    dispatch (`browser js <id>`); `browser css` is the diagnostic.
  - Images: `browser_load_image` resolves the src against the page URL,
    fetches (HTTP) or reads (SD), decodes with `gfx_bmp_parse_header_ex` /
    `gfx_bmp_decode_scaled_565`, maps to DOS via `tui_rgb_to_dos`, and the
    renderer draws one luminance-ramp glyph per pixel (the TUI label renders
    foreground only; the shared `ANSI_IMAGE_RAMP` excludes the LVGL recolor
    delimiter `#`, which would otherwise be drawn in the base colour).
    `tui_draw_image` uses the same ramp, so there is no second one.
  - In-page JS: `<script>`/`onload`/`onclick` run on the existing `jsengine`;
    `js_dom.c` exposes `document.getElementById`/`body`/`title`/`write`,
    element `textContent`/`innerHTML`/`style`/attributes, `addEventListener`,
    `console.log`, `fetch`. `P4_CONFIG_BROWSER_JS`/`_IMAGES` gate it.
  - MCP: new `components/mcp/` leaf (JSON-RPC over `networking`, parsed by
    `json`) + `mcp status|connect|tools|call`; `test_mcp.c` covers the request
    builder.
  - `tui_flush` now maps cell colours through `tui_dos_color_rgb()` (DOS, not
    ANSI, palette order).
  - Tests: unit suite 617 on both boards; `s17_browser` 15/15, `s20_website`
    6/6, fast gate green; `docs/assets/browser-website.png` refreshed.

- **Extended ASCII / CP437 support (2026-10-12, HW-targeted):**
  - 8x8 gfx_font.c now covers full CP437 range 0x00-0xFF (256 glyphs) instead of printable ASCII 0x20-0x7E (96 glyphs). Generated by 	ools/gen_gfx_font.py from unscii-8 TTF.
  - gfx_surface_text renders extended CP437 (box-drawing U+2500-U+257F, accented letters, symbols) when P4_CONFIG_GFX_FONT_EXTENDED=1 (default); control chars (0x00-0x1F, 0x7F) render empty; ASCII 0x20-0x7E always render.
  - Editor USB input accepts extended ASCII 0x20-0xFF (editor_view_handle_usb_key); CHR$/ASC in calc already supported 0-255.
  - hexview ASCII column shows extended chars (0x80-0xFF) via strutil_format_hex_row when extended font enabled.
  - New config P4_CONFIG_GFX_FONT_EXTENDED (default 1) toggles extended glyph rendering; font array always 256 entries but 0x00-0x1F/0x80-0xFF empty when disabled.
  - Config in p4minishell_config.h + p4minishell_config.yaml; unit tests added: 	est_gfx_font_extended, 	est_cas_asc_extended_ascii, 	est_cas_chr_extended_ascii.
- **Bring-up round (2026-10-13, HW-verified on COM3/COM6):** the tree had
  never linked. Root cause: `components/shell/shell.c` kept the transcript
  click-region table as `char command[P4_CONFIG_COMMAND_BYTES]` inline, so
  `s_click_regions[32]` was ~131 KB of `.bss`. `sram_low` is only 0x2CBD0
  (183 KB) AND aliases both `iram_text_seg` and `dram_seg`, so IRAM text plus
  this table left no room to place `.sbss` inside the gp window; ld reported
  `--enable-non-contiguous-regions discards section .sbss.*` (~19 KB dropped,
  including FreeRTOS/lwIP BSS). The command is now a heap (PSRAM-first)
  pointer owned per slot. Bulk tables stay OUT of .bss — the standing rule.
- **Stale build directory across IDF installs is a hard failure, not a
  warning:** a `build*/` produced by a different `IDF_PATH`
  (here `C:/esp/v5.5.5` vs `C:/esp/v5.5.3`) fails at the bootloader subproject
  with "source ... does not match ... used to generate cache". The fix is a
  clean build directory; never hand-edit the cache.
- **zlib/expat left the IDF core in v5.x and must be declared.** Without
  `espressif/zlib` and `espressif/expat` in `main/idf_component.yml` (and
  staged in the standalone test project's `EXTRA_COMPONENT_DIRS`), CMake
  aborts with "Failed to resolve component 'zlib'". They are managed
  components, not IDF builtins.
- **`shell_command_entry_t` is the shared argv-verb sub-table row** for the
  `chat`/`epub`/`cas`/`math` families (`command.h`). It did not exist while
  four families used it. A family's sub-commands MUST live in
  `components/command/`, never in the owning library component (the CAS command
  surface sat in `components/cas` and included `command.h`, inverting the
  layering into a cycle).
- **Unity's `TEST_CASE(desc, tag)` self-registers.** Test files using it
  (`test_cas.c`, `test_chat.c`, `test_epub.c`) must NOT also be listed as
  `RUN_TEST(...)`: the macro emits `test_func_<n>` plus a registration
  constructor, so a hand-written `extern void test_<desc>(void)` never
  resolves. Classic `void test_x(void)` + `RUN_TEST` stays the other form.
- **`networking_http_get_ex()` is the conditional-GET entry point** (custom
  request headers + Basic/Bearer auth + 304-as-success). `networking_http_get()`
  and `networking_http_request()` keep their exact signatures. A 304 has no
  body; the RSS reader reports it as its own `RSS_ERR_NOT_MODIFIED`.
- **Config is two-tier.** Compile-time capacities and buffer sizes live in
  `p4minishell_config.h`/`.yaml`; behavioural tunables live in CONFIG.SYS
  (the `config` table in `config_cmd.c` + the boot dispatcher). A struct member
  cannot be sized at runtime, so "everything in CONFIG.SYS" only ever means the
  tunables.
- **`components/json` is the ONE JSON reader** (`json_validate_text`,
  `json_pretty_text`, `json_walk`, `json_unescape_span`); the `json` verb and
  the RSS JSON-Feed path both use it. `components/zip` is the ONE ZIP reader
  and `strutil_crc32_update` the ONE CRC-32; `archive` and `epub` both delegate.
- **The gfx 8x8 font is generated, and CP437 is not Latin-1.**
  `tools/gen_gfx_font.py` maps `0x00-0xFF` through an explicit CP437 table
  (`chr()` would yield Latin-1 and blank `0x80-0x9F` and the box-drawing
  range). unscii-8 lacks `U+2310`/`U+2219`, which are drawn from documented
  substitutes. The table MUST have `GFX_FONT_GLYPHS` (256) entries — a short
  initializer zero-fills and silently shifts every glyph.

### Notable findings (filesystem / DOS-parity campaign, 2026-10-05, HW-verified)

- **ESP32-P4 SRAM is unified for `esp_ptr_*`:** `SOC_IRAM_* == SOC_DRAM_*`
  (`0x4FF00000..0x4FFC0000`), so `esp_ptr_executable()` is true for every RAM
  byte (and for PSRAM via the SPIRAM branch). Never use it as a "not code"
  test on this target — `debug poke`'s guard did and could never succeed
  (fixed: refuse only flash IROM / mask ROM / RTC fast memory,
  `shell_debug_addr_known_code()`). Task stacks may live in PSRAM (a stack
  address failed `esp_ptr_byte_accessible` in unit tests); probe DRAM (`.bss`)
  or accept it.
- **No `statvfs` on ESP32 newlib** (header absent from IDF 5.5.5 entirely):
  query FAT free space via `esp_vfs_fat_info()` on the slot base
  (`storage_volume_free_bytes()`), never via POSIX `statvfs`.
- **`strtoul` wraps on 32-bit long:** hex parsers must cap digit length first
  (8 for addresses, 2 for bytes) or `100000000` reads as valid. Fixed in the
  DEBUG parsers; apply the same guard to any new hex input.
- **Aliases win over builtins:** shipped `alias comp=COMPANION.BAT` silently
  replaced the DOS `comp` verb (removed from all four `apps/*/ALIASES.BAT`;
  `p4` remains the short name). Never add an alias matching a builtin name.
- **`find` search output is not redirect-clean:** the `---------- path` header
  (bypasses `/V`) and the `find: N match(es)` summary both land in `>`
  redirects. Use `findstr` (no header on single files) for machine-readable
  filtering, and never build a file with `find ... > file` in a probe without
  checking what landed in it.
- **`findstr` "pattern as path" is really caret escapes:** the shell consumes
  `^c` everywhere except single quotes, so `"^find:"` arrives as `find:`.
  Use `^^` in double quotes or single quotes for regex anchors.
- **`debug disk` opens the hexview modal on interactive consoles** (serial
  included) after printing the text; serial scripts must send `q` afterwards.
  Batch/headless runs print text only.
- **Boot order is load-bearing:** `shell_init()` + `command_init()` run before
  `display_init()` in `app_main()` because the 28 KiB command worker needs
  one contiguous internal-RAM block and display/LVGL bring-up eats it first
  (Tab5 bricked deterministically at a 32 KiB worker: 95,943 free / 32,756
  largest vs 32,768 needed). Never move display init above them; never shrink
  the worker stack without high-water proof under deep TUI load; never put the main worker on
  a PSRAM stack (it runs OTA flash writes, during which PSRAM is
  inaccessible).
- **AP beacons brownout USB-powered boards:** full-power SoftAP TX rebooted
  the reference board 3/3 within seconds (`E BOD`). The portal caps TX power
  (`P4_CONFIG_PORTAL_AP_TX_POWER_QDBM`, restored on stop). Any new always-on
  RF mode needs the same treatment or bench proof.
- **`esp_wifi_set_config(AP)` requires APSTA mode first** (ESP_ERR_WIFI_MODE
  otherwise); `wifi setup on|off` must hold the init-task claim (background
  boot init races `esp_wifi_init`).
- **`mbedtls_pem_write_buffer` emits the header unterminated:** pass the `\n`
  inside the header argument, or the PEM parses nowhere (`-0x2780` from the
  global CA store).
- **Modal password prompts are unusable headless:** `modal_ask_run` over a
  quiet serial link resolves nondeterministically (silent prompt, orphaned
  worker until its timeout). Security-sensitive verbs take inline `/p:`
  (history-masked like `crypt`) and refuse without it — no secure-prompt
  fallback.
- **Host-only HID is architecture:** the board uses keyboards/mice (BLE
  central + USB host) and never becomes one. No peripheral/device HID work,
  ever.
- **Dedup policy (same-file vs cross-component):** merge same-file twin
  helpers into one (`shell_xcopy_basename`, certs ext matcher); across
  components, reuse only through declared dependencies
  (`shell_path_has_extension` via storage.h) and otherwise keep a documented
  mirror with cross-links (boot-mouse parsers, VFS enumerators) rather than
  inventing a dependency or a homeless shared file.
- **mbedTLS sniffs PEM-vs-DER by `buf[len-1] == '\0'`** (`x509_crt_parse`):
  any length passed to `esp_tls_set_global_ca_store()` MUST include the NUL
  terminator, or PEM input is DER-parsed and fails `-0x2180`. File-loaded
  buffers need `len+1` with a guaranteed terminator byte (certs over-sizes
  its heap buffer by one for exactly this).
- **Bench networks are hostile/filtered — probe before assuming:** the `camera`
  LAN and the phone hotspot both allow DNS + ICMP + HTTP:80 only (443/1883/
  8883 RST; TLS ClientHello gets a fatal alert). Board↔dev-PC routing is NOT
  guaranteed (camera LAN↔PC unrouted; hotspot NAT isolated). Verify every new
  bench path with `tcpterm <host> <port>` + `httpget` before designing around
  it. `test.mosquitto.org` uses a private CA (even desktop stores reject it) —
  fetch `mosquitto.org.crt` for live tests.
- **Double-glyph set in ansi_palette.h duplicated singles (F38):** the
  `SH_BOX_*2` / `SH_BOX_*R` macros copied single-glyph bytes instead of the
  true CP437 doubles (U+2550–U+256C). `tui_draw_box` with `double`/`rounded`
  rendered single lines. Fixed by replacing all 8 macro byte sequences with
  correct UTF-8 and adding inline codepoint comments; validated by `tui selftest`
  (unit `test_tui_selftest_palette_clean`) on both boards. Any glyph-table
  extension must be codepoint-annotated and selftest-covered.
- **`menu` is not a duplicate of `list` (modal audit, 2026-10-07):** `menu`
  (`batch.c`) is an inline transcript numeric menu (1-based ERRORLEVEL, 0 on
  cancel, no surface) while `list` is a modal surface (0-based index). Do not
  "merge" them — the contracts differ by design.
- **`screen run` covers file-backed surfaces (2026-10-07):** `type=browse|view|
  hexview|image` synthesize argv into the existing verbs (browse takes
  `start=`/`var=`; view/hexview/image take `file=`, view takes `raw=`).
  No new surfaces, no second router; flows route them unchanged.
- **Image caps must cover the largest panel's screenshots (F39, 2026-10-07):**
  the Tab5 screenshot (1280x720, ~2.7 MB) exceeded `GFX_IMAGE_MAX_W/H` and
  `P4_CONFIG_IMAGE_MAX_BYTES`, breaking the screenshot→view round-trip only
  on that board. Now 1280x1280 / 4 MiB. Any new panel whose screenshot is
  bigger needs the caps revisited, not a per-board special case.
- **Host serial probing lessons (2026-10-07, COM3/COM6 USB-Serial-JTAG):**
  always log probe output to a file (`python -u ... > log`, never rely on
  piped `Select-Object -Last` across a tool timeout); keep probe sessions
  short (a fresh `Shell` per handful of commands — long sessions intermittently
  stall host-side while the board stays healthy); clean SD fixtures with
  `del /p` (plain `del` litters `.trash`, and `trash purge`/`empty` are
  YES-gated through the key queue, unscriptable over serial — `trash restore`
  + `del /p` is the scriptable path).
- **DOS memory/process model (2026-10-08, himem round):** extended memory is
  `himem` handle blocks over the ONE p4heap allocator (never a second heap);
  the CRC such features need already exists — `strutil_crc32_update()` in the
  strutil leaf, `shell_crc32_update()` stays a thin wrapper for its old
  callers. Bg-job isolation = env overlay (sparse, lazy, per-slot; aliases
  stay global) + himem owner/quota/auto-free. `menu`-style: `start` bare
  lists jobs rather than growing a `jobs` verb. `start /wait` publishes the
  job EL before clearing running (join without a lock).
- **TSR/concurrency round (2026-10-08): services + sync + 4 slots.**
  `service` registry (`sd:/SERVICES.INI`, storage_ini core) + supervisor
  (own FreeRTOS timer, LAZY — creating it in batch_init starved the command
  worker exactly like F34); restart-on-unexpected-exit incl. taskkill, stop
  is the off switch, per-boot park budget; boot hook runs with boot privilege
  (pre-lock, like AUTOEXEC). `lock`/`unlock`/`signal`/`wait` in batch/sync.c
  (PSRAM tables, lazy; auto-release at job exit; wait auto-clears).
  Pool 1→4 with `P4_CONFIG_BG_EAGER_TASKS` (2): measured that 4 eager tasks
  brick the 12 KB Wi-Fi block — lazy slots create on first claim (same
  suspend/resume-notify mechanism, verified). Bulk tables (batch ctx pool,
  himem, sync, svc mirror+lines) live in PSRAM, never BSS — audit BSS growth
  against the boot heap window from now on.
- **Harness prompt semantics (2026-10-08, hard-won):** `Shell.run()` returns
  early ONLY on a bare-prompt line match — any command whose output does not
  end with one consumes the FULL timeout. Durations from run() prove NOTHING
  about board speed; use raw timestamped reads (arrival times) for latency
  claims, and board-side `timer` single-line chains (no host gaps) for board
  durations. Related: `&` chains split on the FOREGROUND before `start` sees
  them — bg multi-step jobs belong in .BAT files, never inline `&` chains.
- **s14 ADVENT/TCMD in full-suite runs (2026-10-08, open):** moves + TCMD
  quit fail only with the full prefix (inputs dispatched as shell = game not
  at ask); standalone and standalone-suite-functions all green (ADVENT 8/8,
  ask routing, 58 ms/200 set-a). Suspect modal-open/input races under suite
  pacing (H7 class) and/or worker-busy queueing after heavy apps — never
  established as firmware; do not "fix" working modal/serial code for it
  without a reproduction in isolation. s14's own service checks all pass.
- **Bench Wi-Fi creds stay runtime-only** (`wifi connect`, history-masked);
  never `wifi save` / CONFIG.SYS. Successful connects auto-save into
  WIFI.KNOWN — `wifi forget` them when done. Same for NET.INI broker/tls keys
  (`ini del`) and CERTS test files.
- **Watchdog retry storms drown manual commands:** a stale target's backoff
  flood can bury a new `wifi connect`'s output (tail-slice illusion, not a
  hang). Reboot to a quiet stack, or `wifi disconnect` + wait, before judging
  a connect attempt. No code change: the design self-heals via target
  snapshot.
- **Radicale 3.x bench notes** (`tools/radicale_fixture.py`): rights types are
  `authenticated/owner_only/owner_write/from_file` (no `allow_all`; use
  htpasswd + owner_only), cold start takes ~60 s on Windows, duplicate UIDs
  across filenames 409-conflict (probe with a throwaway UID), MKCOL needs
  auth headers too.
- **Task-manager round (2026-10-10, HW-verified):** `launch` path buffers
  (`batch_path` + APPS candidates) must be heap-allocated — they persist for
  the whole app run and the 32 KB worker stack already runs at ~31 KB under
  deep batch nesting (`launch` → batch → `while` → `call` → `for`); the
  stack-resident ~1.3 KB was the last straw that panicked MOOD launched but
  not run direct (bugs.md F41). Same rule as chain buffers.
- **FreeRTOS parks indefinite-block waits on the suspended list:** a pool
  worker parked in `ulTaskNotifyTake(portMAX_DELAY)` reports `SUS` in `ps`
  (as does a never-launched pool task) — that is normal, not wedged; slot
  flags (`start` states) stay authoritative and relaunch (resume) is the
  designed wake path. Do not "fix" SUS pool tasks.
- **Spinlocks between worker and LVGL task deadlock:** a `portENTER_CRITICAL`
  guard shared by the command worker and the ever-firing LVGL indev read
  timer wedges the board the moment both sides overlap on one core (task
  watchdog, measured) — use a blocking mutex with bounded takes (drop, never
  stall, on the fast paths) for cross-task input state.
- **Never manage the LVGL indev cursor object:** `lv_indev_set_cursor()` +
  later detach/delete wedges the worker on real hardware (task watchdog,
  measured across many toggle cycles); show/hide a plain box moved via
  coalesced `lv_async_call` with `lv_display_rotate_point()` (the taps' own
  mapping) and park the indev with `lv_indev_enable(false)` instead of
  deleting it.
- **`delay` clamps to `P4_CONFIG_DELAY_MAX_MS` (10 s):** `start delay 30000`
  finishes in 10 s. Suite victims that must outlive a flow need an endless
  `delay 10000` loop file (s06 `P4VICT.BAT`, s14 inline `TMGRVICT.BAT`); a
  `suspend`ed job's countdown freezes, which accidentally saved the first
  victim design — do not rely on it.
- **`hard_reset()` over USB-Serial-JTAG does not reboot this board** (no boot
  logs after it); serial `reboot` does. "Fresh boot" probe claims must show
  boot text, or stale pool/SD state contaminates the run (an ancient
  suspended job haunted a full day of task-manager debugging, bugs.md F42).
- **App-registration round (2026-10-11, HW-verified):** no registry — a
  Windows-style hive would duplicate six working INI stores, so registration
  is conventions + keys over the one `storage_ini` core. `shell_app_known()`
  (launch discovery) is the one installed-app query shared by `assoc`
  validation, `startup` validation, and the boot startup runner — never
  per-caller scans. `pkg remove` must snapshot `data=` before trashing
  metadata (the warning reads the APPINFO `remove` deletes; s06 caught it).
  Unmapped `open` opens the viewer modal (owns input until `q`): suite
  drivers dismiss it like `debug disk`. `ftype` bare only sees apps with a
  `.BAT` shim (launch discovery); APPINFO-only entries are invisible.
- **Suite victims need endless delay loops** (`delay` clamps to 10 s):
  s06 `P4VICT.BAT`, s14 inline `TMGRVICT.BAT`. Rule of thumb: never assert
  on a delay-spawned job past 10 s of flow.
- **Tab5 SDIO is slow enough to matter for races:** `suspend` can freeze a
  job inside an SD session (transient boost priority 23 visible in `nice`
  output); suite assertions must match confirmed targets (`-> 3`), never
  sampled starts.
- **App-registration round (2026-10-10, HW-verified):** no registry — a
  Windows-style hive would duplicate six working INI stores (appconfig,
  APPINFO, SERVICES.INI, NET.INI, CONFIG.SYS, `db`). Registration is
  conventions + keys over the one `storage_ini` core: `sd:/ASSOC.INI`
  (ext→app, `assoc`/`ftype`), `sd:/STARTUP.INI` (boot apps, run
  AUTOEXEC→LAUNCH_APP→STARTUP→services, unsupervised by design — never
  merge with the service supervisor), APPINFO `handles/setup/autostart/
  alias/data/requires/min_fw` (additive metadata, no ABI bump).
  `shell_app_known()` (launch discovery) is the one installed-app query
  shared by `assoc`, `startup`, and boot — never per-caller scans.
- **`pkg remove` must snapshot `data=` before trashing metadata:** the
  kept-data warning reads the installed APPINFO, which remove deletes —
  read first, warn after (a real bug caught by s06, fixed same change).
- **Unmapped `open` opens the viewer modal** (owns input until `q`): suite
  drivers must dismiss it like any modal; the marker-timeout signature is
  identical to a hang, so check `ftype`/mapping state first when `open`
  "hangs" in a suite.
- **Suite victims need endless loops, and `/force` is downgrade-only:**
  `delay` clamps to 10 s (`P4_CONFIG_DELAY_MAX_MS`); `pkg install /force`
  skips the downgrade guard but never `requires=`/`min_fw=` (compatibility,
  not preference).
- **Virtual slots / recycled temporaries round (2026-10-14):** `%TIME%`,
  `%DATE%`, `%RANDOM%`, `%ERR%`, `%ERRMSG%`, `%VERSION%`, `%BOARD%`, `%SERIAL%`
  are now computed on read and never stored in the named slot table (zero RAM
  cost). Purely-numeric names (%1..%9 scratch) are rejected by `set` since the
  expansion engine owns them. `set X=` already freed; virtual-name refusal in
  `shell_env_set()` (`ESP_ERR_NOT_SUPPORTED`) guarantees the named table never
  holds a virtual name. Firmware + test build clean.
- **Spillover Tier PSRAM / class-tagged slot pool (2026-10-14):** the single
  `P4_CONFIG_ENV_VAR_MAX` slot table is now a class-tagged pool split into
  named classes, each with its own budget and exhaustion error:
  `SHELL_CLASS_GLOBAL` (64, `set`/`set /a`/`set /p`), `SHELL_CLASS_FRAME_LOCAL`
  (32, call/gosub temporaries), `SHELL_CLASS_ARRAY` (256, `NAME[i]`),
  `SHELL_CLASS_MAP` (64, reserved). A runaway array can no longer starve
  scalar variables. New `shell_env_route_class()` decides the class at
  allocation time; `shell_env_find_free_slot_class()` allocates per-class;
  `shell_env_class_info()` reports usage per class. New `slots` verb prints
  the per-class used/budget table. Per-class exhaustion errors are reported
  by name ("arrays budget exhausted", "globals budget exhausted"). Firmware +
  test build clean. Config macros: `P4_CONFIG_ENV_VAR_MAX`,
  `P4_CONFIG_ENV_FRAME_LOCAL_SLOTS`, `P4_CONFIG_ENV_ARRAY_SLOTS`,
  `P4_CONFIG_ENV_MAP_SLOTS`, `P4_CONFIG_ENV_POOL_TOTAL`.
- **New batch verbs round (2026-10-14):** `dim` (bounds-checked array
  dimensioning with C pointer-like semantics, `batch_dim.c`), `str` (string
  operation suite, `batch_str.c`), `map` (associative key→value store,
  `batch_map.c`), `trap` (structured error handling, `batch_trap.c`). New
  `until` verb (negated `while`). `break` / `continue` work inside `for` and
  `while` bodies. `set /a` gains `**` power, `>>>` logical right shift,
  `cond ? a : b` ternary, `NAME?=expr` default-assign. `%RANDOM(min,max)%`
  bounded random. `dim` pointer semantics: `/ref PTR ARR` creates a reference,
  `/get /set` dereference through pointer (1D or 2D). Multi-dimensional arrays
  stored linearly with `__rows`/`__cols` bookkeeping. All opt-in; existing
  scripts unaffected. Firmware + test build clean.

## 2. Repository map

```
main/            app entry, boot sequencing, LVGL event callbacks, host bridges
AGENTS.md        agent orientation entry point (read this first)
BREADCRUMBS.md   generated module map; breadcrumbs.json is the machine form
comment-index.json  generated manifest of the header tags
docs/comment-tags.md  the machine-readable comment vocabulary
p4minishell_config.h/.yaml   central tunables (C source of truth + documentation)
boards/<name>/board_config.h/.yaml  board profile: pins, display timing (jc1060p470c + m5stack_tab5, see PORTING.md)
boards/<name>/board_bsp/            staged `board_bsp` component (thin wrapper or vendored BSP)
components/      one directory per subsystem (see the Module Layering Rules)
samples/         out-of-tree-style native app components (whoami + newapp.py output)
test/            standalone Unity test project (runs on the P4 target)
apps/            on-SD reference apps (*.bat) + host push tools
tools/           host-side serial/screenshot/SD drivers and hardware test suites
coprocessor/     ESP32-C6 hosted slave firmware project
```

Key layering (dependencies flow one way):

```
main -> command -> batch -> storage -> shell -> (ansi, display, windows,
                                                header, keyboard, clock)
```

The only upward dependencies are inverted through registration tables
(`shell_command_ops_t`, `batch_command_ops_t`, `applib_*_ops_t`,
`networking_host_ops_t`). Never add a bridge trampoline across a layer.

## 3. Build, flash, and test

```powershell
# One-time per shell: source ESP-IDF (adjust the path to your install)
$env:IDF_PATH = "<path-to-esp-idf-v5.5.7>"
. $env:IDF_PATH\export.ps1

# Keep the build warning-free on a fresh configure: the reference board BSP is
# intentionally vendored under managed_components/ and added as an
# EXTRA_COMPONENT_DIR, which the component manager otherwise reports as an
# "unexpected" managed file (IDF's documented switch).
$env:IDF_COMPONENT_SUPPRESS_UNKNOWN_FILE_WARNINGS = "1"

# Firmware (replace <COM_PORT> with your board's port)
idf.py build
idf.py -p <COM_PORT> flash monitor

# Unit tests (standalone project; black screen is expected - serial only)
cd test; idf.py build flash; cd ..
python tools/unit_run.py <COM_PORT>     # capture Unity summaries from the board

# Host unit lane (hardware-free pre-gate; Linux/WSL2, also the CI host-unit job)
python3 tools/host_gen_runner.py --check
python3 tools/host_unit_run.py --build  # build + run + parse
python3 tools/host_unit_run.py --static # manifest/orphan/case-count gates

# Host hardware suites (one or two boards in parallel, fail-fast, tiers)
python tools/p4test_run.py --boards COM3,COM6 --tier fast --fail-fast
# Full release gate: python tools/p4test_run.py --boards COM3,COM6 --tier full --fail-fast --retry 1
```

- Pass your port explicitly or set `P4_PORT`. Host tools take `port=` / `--port` / `P4_PORT`, or a
  trailing `<COM_PORT>` argument.
- `tools/shell_session.open_port()` pre-sets DTR/RTS low **before** `open()` so
  opening the port does not reset the board. Never open a raw `serial.Serial`.
  Use `shell_session.hard_reset()` when a fresh boot is required — it resets
  with `esptool --after watchdog_reset`, because a plain RTS hard reset
  intermittently leaves these USB-JTAG boards not running (bugs.md F42).
- After flashing the test app, always reflash the main firmware.

## 4. Bugs and known quirks

[`bugs.md`](bugs.md) is the bug-campaign log and reporting template. **Read it
before starting bug hunting.** It holds:

- severity definitions and the repro / root-cause / fix / verification template;
- a **Known quirks / by design** list — behaviours that look like bugs but are
  intentional (for example: `pwd` is not a command; `list` selection is 1-based
  while its ERRORLEVEL is 0-based; serial key waits need Enter). Do not "fix"
  these without first checking the list. (The suite-coverage matrix lives in
  `harness.md`; known flakes are documented there too.)

When you find a bug, add an entry to `bugs.md` (or a new section if the campaign
has moved on) with the same structure, and mark it FIXED only once verified on
hardware. Bugs that are fixed are removed when a new campaign starts, so
`bugs.md` always reflects what is still open.

## 5. Diagnostics with a webcam (screen and LED)

Some failures are visual and leave no trace on the serial console. Two host
tools use a webcam to observe the device; prefer them over guessing.

**Screen glitches / "BSOD" (`tools/display_glitch_watch.py`)**

- Detects the MIPI-DSI bridge underrun that paints the whole panel blue
  (a "BSOD" flash) by tracking `mean(blue) - mean(red)` over a panel ROI and
  saving peak-frame JPEG proofs.
- Runs on system Python with OpenCV (`cv2`). Typical flags: `--calibrate`,
  `--preview`, `--roi`, `--index`, `--device`, `--reset`, `--stress`
  (`--stress` drives the firmware `display stress on|off` reproducer).
- Camera defaults to the Lorgar (DirectShow index 1) at 1280x720 with an
  auto-scaled ROI. Calibrate first after moving the camera.
- Use it to reproduce a display fault, confirm the fix, and attach a proof
  frame. This is how the O9 DSI-underrun "BSOD" was root-caused.

**Status LED (`tools/led_watch.py`)**

- Locates the WS2812 LED by cycling colours, then builds an
  exposure-invariant (channel-ratio) colour table and verifies the solids, the
  effects (`rainbow`/`breath`/`pulse`/`blink`), the auto-status colours, the
  `httpd start` transient blue pulse, and the boot flash.
- Usage: `python tools/led_watch.py COM3 [--camera N]`.
- Use it whenever a change touches `components/led/`, the `rgb` command, Wi-Fi
  status colours, or the boot flash.

**Still screenshots (transcript / TUI / modals)**

- `tools/harness/grab_screenshot.py --port COM3 --out out.png --crop-transcript`
  captures the live screen (including open modals and the `edit` editor) via the
  streaming `screenshot` BMPX protocol.
- `tools/harness/capture_tui.py` drives TUI regression captures.
- Convert BMP to PNG with Pillow to view. Treat screenshot pixel geometry as
  approximate near edges (a known wrap artifact); assert layout through
  `header status` / `tui status` metrics instead.
- **Visual-bug workflow:** reproduce -> capture (still or camera) -> assert the
  pixels/colour/geometry in a host driver -> fix -> re-capture and keep the
  proof.

## Configuration Rules
- ALL tunable values MUST live in p4minishell_config.h, never hardcoded in source
- p4minishell_config.yaml MUST be updated whenever a config value changes
- Use P4_CONFIG_* macros for new code; SHELL_* aliases exist for backward compatibility
- USB HID key codes are standard USB HID usage table values and stay local to usb.c
- boards/<name>/board_config.h remains the hardware-pin source of truth (GPIO assignments, display timing)
- sdkconfig remains the ESP-IDF build-configuration source of truth

## Source Code Rules

### Hard Rules
- **NEVER duplicate. Every capability has exactly ONE implementation.** Before
  writing anything, find and use the existing one (search the tree, read the
  owning component, check `API.md`). Do not add a second parser, matcher,
  scanner, walker, decoder, CRC, registry, dispatcher, or search path, and do
  not copy a helper into a new file "to avoid a cross-component include" — add
  the include, extend the existing API, or refactor the existing implementation
  so both callers share it. If a new feature seems to need its own version,
  make the existing one general instead. Never propose or implement a duplicate
  (for example, an on-disk search index beside the existing scanners, a second
  BMP/JSON/CSV parser, a second command dispatcher, or a parallel asset/manifest
  checker). Duplication is a review-blocking defect, not a shortcut.
  The rendered-UI concerns are the ones most tempting to fork, so they are
  spelled out: **one** CSS colour/alpha parser (`components/markdown/css_color.c`,
  canvas and DOM call it), **one** classic CGA/DOS palette + nearest-colour
  (`ansi_cga_*`), **one** emoji core (`components/font/emoji_core.c`, with the
  TUI/HTML and LVGL adapters consuming it), **one** image-to-cell sampler
  (`tui_sample_image`, shared by `draw img` and emoji packs), and **one** HTML
  page engine (the `browser` path; `html` is an entry point, not a renderer).
  Clarifying pointers for the v1.6 subsystem facades (these restate the rule,
  they do not add a new one): **one raster path** — `gfx3d` Q16 math feeds the
  one `gfx_surface` path and one DOS palette, never a second rasterizer;
  **one decoder** — `video` uses the one `imagefile` decoder and one TUI
  sampler, never a second player; **one codec** — the audio engine owns the
  single codec/playback task and mixer, with legacy verbs as front doors;
  **one ini core** — `reg` uses the one `storage_ini.c` atomic write path;
  **one batch library-call path** — `lib` resolves routines through
  `call <file.bat>::<routine>` over `sd:/APPS/LIBS.INI`, not native dynamic
  linking; **one trap scope stack** — `try`/`finally` reuse the existing trap
  stack with LIFO unwind and preserved ERRORLEVEL. See
  [`documentation.md`](documentation.md) §Expanded subsystems and
  [`architecture.md`](architecture.md) ADR-15..17.
- **Always fix any issue or bug that is found, even if it is unrelated to the
  current task.** A known failure is never acceptable to leave behind: never
  ignore or suppress it, never mark it "out of scope" and move on. Fix it in
  the same change, or, if it genuinely cannot be fixed now, report it
  explicitly and land a clearly-scoped follow-up — but the default is to fix it
  immediately. This includes failing unit tests, build warnings, crashes,
  memory/documentation drift, and latent use-after-free/dangling-pointer bugs
  spotted while working nearby.
- Every change is finished only when: firmware **and** `test/` build with zero
  errors and zero warnings, the on-board unit suite is green
  (`tools/unit_run.py COM3`), and the affected hardware behaviour is verified
  on the board. Reflash the main firmware after any test-app run.
- **No false green.** Every test must assert something (or use Unity's explicit
  `TEST_PASS()` for a survival test), every declared test must be `RUN_TEST`-ed,
  and every host suite must record at least one check. `tools/green_guard.py`
  enforces the static side and the p4test runner treats a zero-assertion suite
  as a failure.
- **Host bridges are test-only; the host lane stays a pre-gate.** The host lane
  compiles the **real** interpreter (`components/batch/batch.c` and its pure
  verb siblings), with `test/host/main/host_batch_bridge.c` supplying only the
  link-time symbols the firmware provides from command/storage/UI and reporting
  "unavailable" for board-only calls. A host bridge stub must **never** become
  fake hardware behaviour in production code: it lives in `test/host`, is never
  compiled into a firmware image, and a host pass still signs off nothing about
  hardware (`harness.md` §0 and §2.2). Grow the lane by splitting hardware out
  of mixed components or by honest host-only bridges — never by stubbing
  hardware in `components/`.
- **Facades delegate to the one engine; host render gates stay pre-gates.** The
  `webapp` verb (`components/command/webapp_commands.c`) is a thin batch-facing
  facade: `open` → `html`, `dump` → `tui dump`, `css` → `browser css`, `js` →
  `js eval`. It adds no second renderer, JS runtime, colour model or surface —
  extend the existing engines, never a parallel webapp implementation. The
  host-only `tools/host_webapp_gate.py` drives `tools/host/main/host_webapp_render.c`
  over fixtures in `tools/host/fixtures/webapp/` against the firmware's shared
  DOM/CSS/render core; it opens no serial port and its pass is a pre-gate only,
  never hardware sign-off (`harness.md` §0 and §2.2).
- **Host-only backends must never fake success or become firmware code.** The
  POSIX fixture root behind `host_batch_bridge.c::host_batch_fs_init(root)` and
  the additive `batch_io_ops_t.file_open` / `stat_path` hooks is installed only
  by the standalone `test/host/main/host_batch_run.c` probe; it maps `/sdcard`
  onto a real host directory and returns real files or real errors. Without an
  explicit root every service fails honestly — no invented card, file, key or
  success — and lines needing full `command.c` dispatch are reported as
  unsupported on that lane, not simulated. This code lives in `test/host`, is
  never compiled into firmware, and both host pre-gates
  (`tools/host_batch_run.py`, `tools/host_webapp_gate.py`) stay pre-gates only;
  the on-device suites remain authoritative (`harness.md` §0 and §2.2).
- **No second loader, no second renderer, no second event model.** The signed
  native payload path has exactly ONE loader (`native_exec_launch()` in
  `components/nativeexec`), reached only by the `natrun` `.bat` app front door
  and the `native` diagnostics verb; `components/nativepay` is a pure verifier
  that never reads a file or transfers control. Never add a second loader, ELF
  parser, relocator, address space, dispatcher or key store: the only trust key
  is the `p4sign` NVS key installed with `pkg key install`. Likewise, HTML/CSS/
  canvas pages go through the ONE DOM/CSS/canvas engine (`components/markdown`
  + `components/jsengine`), TUI cells through the ONE frame renderer/sampler
  (`tui_frame.h`), colours through the ONE CSS colour parser and ONE DOS
  palette, and input through the ONE modal chord/tap/event path. `webapp`,
  `draw run`, `tui frame` and the new modal verbs are thin facades, not new
  runtimes.
- **One visual direction, not a second UI toolkit.** Every screen follows a
  modern take on retro MS-DOS: a 100x30 CP437 cell grid, box-drawn panels, the
  DOS/CGA palette, a chunky bitmap cell font, status bars and keyboard menus.
  Prefer denser information and smooth keyboard/touch interaction over web-style
  cards and gradients; keep using the one cell renderer/sampler, the one CSS
  colour parser and DOS palette, and the one input/event path. Host-rendered
  proof PNGs are labelled `HOST PROOF - NOT A DEVICE CAPTURE` and checked by
  `tools/visual_proof_gate.py --check` (red canaries with `--self-test`). That is
  a board-free pre-gate only, never hardware sign-off (`harness.md` §0/§2.2).
- **Host-only backends never fake hardware or firmware behaviour.** Every
  host gate (`host_batch_run.py`, `host_webapp_gate.py`, `host_tui_gate.py`,
  `host_modal_gate.py`, `gfx_toolkit_test.py --host`, the native payload
  checker, `make_web_screenshots.py` and `visual_proof_gate.py`) compiles or
  drives the real shipped translation units and the one shared pixel model.
  Fixture
  roots, POSIX I/O hooks and generated harnesses live in `test/host/` or
  `tools/host/`; a missing root/key/backend is an honest failure or an explicit
  "unavailable" verdict, never an invented card, file, key, pixel or success.
  A host pass is a pre-gate only and can never be written up as hardware
  sign-off (`harness.md` §0 and §2.2).
- **P4Sync is hard-tied to the firmware contract.** The host capability registry
  (`tools/p4sync/capabilities.py`) is the single source of truth for the
  firmware's printed `sync.*` keys and `sync.features`. Every new `sync.*`
  capability key or feature must be added there in the same change; the bridge
  and the GUI `CommandRegistry` mirror it, and `tools/p4sync_gate.py --parity`
  is the pre-gate that fails on any drift (unknown key, missing feature, a
  command with no handler, or a GUI/host mismatch).
  `tools/p4sync_release_gate.py --check` additionally verifies the shipped
  `p4sync-windows-x64-<version>.zip` documents every command and matches the
  release digests. A host-only P4Sync pass is never hardware sign-off
  (`harness.md` §0/§2.2).

### Comments
- All major sections need descriptive comments explaining purpose and behavior
- Use Doxygen-style @file, @brief, @param for public APIs
- Section markers should describe what follows, not just repeat function names
- NEVER use `// AI:` prefix in comments; use plain descriptive text
- Existing `// AI:` comments must be replaced with equivalent descriptive text

### Audit and Hardening Rules
- Before every release: scan all source files for `// AI:` comments and replace them
- Build must produce ZERO errors and ZERO warnings on target toolchain
- No build artifacts in repository; .gitignore must cover build/, sdkconfig, and generated files
- All hardcoded strings must reference p4minishell_config.h macros
- Public API functions must have Doxygen documentation in their header files
- Cross-component calls must go through documented bridge functions (p4minishell.h)
- Semaphore/mutex acquisition must always have a corresponding release path
- Buffer operations must bounds-check before memcpy/snprintf
- NULL pointer checks required before dereference in all public API functions
- All `lv_async_call` return values must be checked; free payload on failure
- All `lv_textarea_get_text()` return values must be NULL-checked before use
- Forward declarations without implementations are a critical bug; never commit them

### Header Bar Rules
- All `header_update_*()` functions MUST update internal state immediately before scheduling async render
- Header state writes (bool/int) are atomic on this platform and safe from any task context
- If LVGL async dispatch fails (lv_async_call returns error), fall back to synchronous header_render()
- If allocation fails for the async payload, fall back to synchronous header_render()
- SD indicator shows persistent state (NO/INS/ON/ERR)
- Wi-Fi tone: disconnected is always ERR, but **associated with an unknown RSSI**
  (`P4_CONFIG_HEADER_RSSI_UNKNOWN`; the hosted `get_ap_info` RPC returns 0) maps to OK,
  never ERR — otherwise the indicator is stuck red while connected.
- Status classification (glyph, tone, Wi-Fi label, and the memory/CPU/battery
  healthy/warn/critical thresholds) MUST live ONLY in `header_status.c` (pure,
  unit-tested). Never re-derive a threshold, re-classify a state, or pick a raw
  color in `header.c` or any command file; `header.c` maps the tone to
  `theme.text`/`warn`/`err`/`text_muted`. `P4_CONFIG_HEADER_STATUS_STYLE` selects
  words vs the compact colored glyphs; both styles share the same classification.
- Tap/long-press detail: the header owns the gestures and self-summarizes on tap
  from its cached state; long-press calls the shell handler registered through
  `header_register_status_action()` (registered by `command_init()`). The header
  stays a command-free leaf — never include command/batch headers in it.
- Notifications MUST go through the pure `header_notify_queue.c` FIFO (single
  source of order/overflow/clear). `header_notify()` takes a severity
  (info/warn/error) that colors the message; `header_set_notification()` is the
  INFO wrapper. Never add a second notification slot or timer: the header owns
  ONE persistent, paused display timer (`repeat_count=-1`, never auto-freed, so
  the O7 freed-timer hazard cannot recur) that `header_init()` creates and
  `header_deinit()` deletes. Blank text flushes the queue (`notify -`).
- The idle center shows the local clock from `time_format_hm()`; a displayed
  notification always takes precedence. Do not add a second clock widget.
- The `A` activity indicator is conditional (hidden when nothing runs) and fed
  by `c6ota_busy`/`bg_jobs_running` in `header_batch_t`; hidden items MUST
  contribute zero width in `header_measure_sides()` (mirror LVGL flex, which
  skips hidden children).
- The header poll cadence MUST come from the pure `header_refresh.c` policy
  (`header_refresh_interval_ms()`), assembled by the shell and applied by main's
  single timer. Expensive telemetry (heap/CPU task snapshot/battery) MUST stay
  throttled to `P4_CONFIG_HEADER_TELEMETRY_PERIOD_MS` AND MUST run off the LVGL
  task (the pinned `sheltlm` sampler) — never call `uxTaskGetSystemState()` on
  the LVGL/render task at any rate. That full task-list walk suspends scheduling
  long enough to delay the MIPI-DSI bridge DMA refill ISR, which underruns the
  panel and paints the whole screen blue (the "BSOD"). `shell_sample_cpu_percent()`
  uses `ulTaskGetIdleRunTimeCounter()` + `esp_timer` deltas instead; only the
  on-demand `ps`/`top` commands use the full snapshot. `uxTaskGetSystemState()`
  is also unsafe during an OTA (PSRAM unavailable). The idle interval MUST be
  bounded by the idle-display-off deadline (`shell_power_ms_until_idle_off()`)
  and may not skip the clock minute.
- Battery is ALWAYS visible — shows "BAT N/C" with muted styling when ADC is not connected
- System panel (MEM | CPU | BAT) is on the far right, all dynamically linked to FreeRTOS runtime stats
- header_update_battery(int percent, bool adc_ready) — pass adc_ready=false for N/C display
- header_update_mem(uint32_t free_heap, uint32_t total_heap) — real-time from heap_caps
- header_update_cpu(int percent, uint32_t task_count) — real-time from FreeRTOS runtime stats
- header_update_uptime(uint32_t seconds) — system uptime from esp_timer_get_time()
- Touch init failure must not prevent header rendering (BSP touch is optional)
- Header layout is responsive and measurement-driven (`header_layout.c` pure policy + `header.c` widgets): never hardcode panel widths — measure live label widths, run the policy, set explicit absolute panel geometry; the notification label must be pinned to its container width; prefer `header_get_height()` over local height math
- `header_render()` must release the LVGL port lock on EVERY exit path

### Image Support Rules
- PNG and JPEG have exactly ONE implementation each, in `components/imgdec/`
  (LodePNG / TJpgDec — the decoders LVGL already compiles, so there is no
  second PNG/JPEG decoder in the firmware). `imgdec_probe` sniffs the format
  and native size; `imgdec_decode_scaled` scales to RGB565 (PSRAM) like
  `gfx_bmp_decode_scaled_565`. Never add a second PNG/JPEG decoder, and never
  enable LVGL's own PNG/JPEG decoders for the same path. The native decode is
  capped by `P4_CONFIG_IMGDEC_MAX_W/H`; a caller routes by `imgdec_probe()`'s
  format, never by re-sniffing magic bytes locally.
- There is exactly ONE BMP implementation: `gfx_bmp_parse_header_ex` /
  `gfx_bmp_decode_scaled_565` / `gfx_bmp_fit` / `gfx_surface_blit_scaled` in
  `components/gfx/`. Never add a second BMP parser, decoder, or scaler, and
  never re-derive aspect math at a call site. The strict sprite wrapper
  `gfx_bmp_parse_header` (24-bit bottom-up, `GFX_SPR_MAX`) MUST keep its exact
  behavior — `gfx load` and `test_gfx.c` depend on it.
- Supported ingest: 24-bit and 32-bit BI_RGB, bottom-up or top-down. Reject
  RLE, other bit depths, and dimensions beyond `GFX_IMAGE_MAX_W/H` or
  `P4_CONFIG_IMAGE_MAX_BYTES`. Decode straight to the target size; never
  materialize a large native surface.
- Routing is by the `components/filetype/` registry (`.bmp`/`.dib` =
  `FILETYPE_IMAGE`): `view`/`open` route images to the shared `image`
  modal surface; do not hand-roll extension checks.
- The viewer is a `modal_surface_t` on the shared runtime (`modal_image_run` in
  `modal_surf.c`), not a private loop. The TUI path is `tui_draw_image`
  (single cell-map); the canvas path is `gfx image`. All three call the same
  gfx decoder.
- New image surfaces/verbs are additive; never remove `gfx load`/`blit`/`save`
  or the screenshot BMP path.

### Icon / Boot Splash Rules
- The author's master icon is `icon/icon.png` (16384x16384, ~70 MB) and is
  **git-ignored**; never commit it. Two committed derivatives are generated by
  `tools/make_icon.py` (re-run after replacing the master):
  `icon/icon-512.png` (referenced by `readme.md`) and
  `main/assets/icon_splash.c` + `.h` (a 256x256 RGB565 `lv_image_dsc_t`).
  Generated assets are committed (like `components/gfx/gfx_font.c`); do not
  hand-edit them.
- The boot splash is an opaque overlay (no alpha format) flattened onto the
  default theme screen colour by the generator. It is shown once by
  `main.c`'s `shell_splash_maybe_show()` from `shell_build_ui()`, dismissed by
  a one-shot timer (`P4_CONFIG_SPLASH_MS`) or a tap, and survives UI rebuilds.
- The overlay MUST live on `lv_screen_active()` (as its topmost child), not
  `lv_layer_top()`: the streaming `screenshot` snapshots the active screen only,
  so a top-layer splash would be invisible to it. `windows_deinit()` calls
  `lv_obj_clean(screen)` on every rebuild, so the splash code clears its
  overlay pointer there and re-creates the overlay while the window is open
  (never leave a dangling overlay pointer for the timer).
- Splash tunables live in `p4minishell_config.h` (`P4_CONFIG_SPLASH_ENABLE`,
  `P4_CONFIG_SPLASH_MS`) and `p4minishell_config.yaml`.

### Module Layering Rules
- Component dependencies flow ONE WAY: `main` -> `command` -> `batch` -> `storage` -> `shell` -> (`ansi`, `display`, `windows`, `header`, `keyboard`, `clock`). `components/modal/` is a shared runtime used by `editor` and by the batch `dialog`/`list`/`ask` commands; it is reached through `command`/`batch`, never from `shell`.
- Leaf components below the shell: `components/tui/` (100x30 cell buffer + draw primitives, reached by `draw`/`tui` in `components/command/tui_commands.c` and by `windows`), `components/gfx/` (pure RGB565 raster + general 24/32-bit BMP parser/decoder + scaled decode + nearest scaling + aspect-fit + blit + B2 toolkit primitives + 8x8 font `gfx_font.c`, no LVGL; reached by `components/command/gfx_commands.c`, `image_commands.c`, `components/tui/`, and `components/modal/`), `components/filetype/` (extension→kind registry), `components/markdown/`, `components/font/` (registry + SD TTF + CJK + theme registry `theme.c`), `components/db/`, `components/alarm/`, `components/pim/` (single vCard/iCalendar codecs + sync identity/merge; REQUIRES only db, alarm, p4heap; never prints/parses commands), `components/audio/`, `components/boot/`, `components/clock/`, `components/strutil/` (shared case-insensitive compare + arg split leaf), `components/mcp/` (MCP JSON-RPC client over networking + json; no second HTTP/JSON implementation).
- `components/applib/` is the native-app runtime library (the shell SDK
  surface). It is a leaf: REQUIRES only `shell`, `clock`, `storage`, `db`, `tui` (for the
  shared INI / temp-file state mechanics, the same guarded-SD pattern the
  `edit` app uses), and the FreeRTOS/heap/esp_timer IDF components. It MUST
  NOT include `networking.h`, `command.h`, or `batch.h`. Its public API is
  split into lean headers (`applib.h` is an umbrella over `applib_console.h`,
  `applib_mem.h`, `applib_time.h`, `applib_net.h`, `applib_input.h`,
  `applib_state.h`, `applib_ui.h`, `applib_app.h`, `applib_env.h`, `applib_db.h`, `applib_tui.h`) so an app
  includes only the groups it uses; declare each
  function in exactly one header. Wi-Fi state is read through the registered
  `applib_net_ops_t` table, which `command_init()` populates with
  `networking_*` wrappers; every hook is NULL-checked so the helpers degrade
  gracefully before registration. The environment table and cwd are read
  through the registered `applib_env_ops_t` table (`command_init()` registers
  `shell_env_get`/`shell_env_set`/`shell_get_cwd`) — applib never includes
  `batch.h` and never reaches into storage internals. The native-app ABI
  (`applib_app.h`) is the entry/registration contract: an `app_main_t` app is
  `app_register`ed, the shell dispatcher runs it via `app_dispatch` (after
  built-ins and `.bat` lookup), and its return value becomes ERRORLEVEL. New
  apps MUST go through `app_register`, never a private dispatcher branch.
  The launch/entry contract is frozen in [`ABI.md`](ABI.md): every app
  launches through a `*.bat` shim (pure batch, `hybrid` shim driving a linked
  `entry=`, or `native`-linked for dev/test); there is NO SD code execution.
  Do not add a second entry path.
- `.bat` app discovery (`launch`, `components/command/command.c`) scans the
  command PATH + `sd:/APPS` for `*.bat` and reads optional APPINFO metadata
  from `sd:/APPS/<name>.APPINFO`. The discovery table MUST be heap-allocated —
  a stack-resident table overflows the command-worker stack once the launched
  batch re-enters the dispatcher per line (a real crash found in bring-up). A
  batch app is made discoverable by placing it in a PATH dir or `sd:/APPS` and
  (optionally) adding an APPINFO file; `launch` never shadows a built-in or a
  PATH-resolved `.bat`. Hybrid shims (`type=hybrid`) are tagged ` [hybrid]`;
  discovery order and menu numbering MUST stay stable (scripts parse `/list`).
  Input helpers (`app_wait_key`,
  `app_read_line`) wrap the shell key queue with a caller timeout and MUST
  return false on a headless board rather than stalling. The persistent-state
  helpers (`app_ini_*`, `app_temp_*`) wrap the storage core and keep ALL
  storage on the SD card. UI helpers (`app_mode_enter`, `app_mode_exit`,
  `app_notify`) live in `applib_ui.h` and route through the shell-core
  primitives. New runtime services for native apps belong in the matching
  `applib_*.h` (or an ops table when the owner lives higher in the stack). A new component under `components/` must be added to BOTH the root
  `CMakeLists.txt` `EXTRA_COMPONENT_DIRS` and `test/CMakeLists.txt`.
  (`samples/` app components wire to the root project only — the test
  project never links apps.)
- `components/db/` is the Palm-OS-style SD record store (`db.{h,c}`). It is a
  LEAF below `storage`: it REQUIRES only `storage`, `esp_timer`, `freertos`
  (plus the board header for `BSP_SD_MOUNT_POINT`), never includes
  `batch.h`/`command.h`, and never prints or parses commands — the `db`
  command lives in `components/command/db_commands.c`. ALL database data lives
  on the SD card (`sd:/DBS/<name>.DB/`: HEADER.INI, CATEGORIES.INI,
  INDEX.TXT, RECORDS/R<id>.DAT). Every operation MUST: open its own guarded
  SD session; pre-check free space (reclaiming the old file's size on
  overwrite); write atomically (temp + rename, removing the partial on
  failure); and heap-allocate every record/command-sized buffer — never a
  large stack local (the batch path re-enters the dispatcher per line). Read
  payload sizes from `stat`, NOT `fseek(SEEK_END)+ftell` (the FATFS VFS does
  not report a correct size that way). Index lines use a `-` sentinel for an
  empty key so the parser is unambiguous. The `db` command prints `/b` output
  without ANSI colour and sets ERRORLEVEL 0/1/2 so `for /f` and `if errorlevel`
  work. The applib surface (`applib_db.h`) wraps the core with NULL-checked
  `app_db_*` bool wrappers. A corrupt/missing `HEADER.INI` yields `next_id == 0`:
  `db add` MUST derive the next id from the surviving index and rewrite
  `record_count` from the index count, never blind-assign id 1 (bugs.md F7).
- `components/alarm/` is the SD-persisted alarm/event store + one background
  checker task. It is a LEAF: REQUIRES only `shell`, `clock`, `storage`,
  `led`, `audio`, `freertos`, `esp_timer` (plus the board header). It NEVER
  includes `command.h`/`batch.h`; the `/run:` batch action is queued onto the
  command worker through `alarm_host_ops_t.execute_async` (registered by
  `command_init()`), and the `alarm`/`cal` commands live in
  `components/command/alarm_commands.c`. ALL event data lives on the SD card
  (`sd:/ALARMS/`), every write is atomic behind a free-space pre-check, and
  the checker posts ONLY to the existing surfaces (`shell_header_notify`,
  `led_notify`, `audio_play_tone`, the queued `call`). There is no private
  notification loop. The checker task stack MUST stay generous
  (P4_CONFIG_ALARM_TASK_STACK 8192): newlib's `snprintf` frame used to render
  event files/notifications is ~1.5 KB and combined with the tick's
  event/path locals a smaller stack overflows (a real crash found in
  bring-up). Event-file names are `E<6 digits>.INI` (11 chars — the directory
  scan checks this exactly). `alarm del all` wipes the store and resets the
  id space; individual deletes never reuse ids.
- `components/led/` is a LEAF status/notification engine (WS2812 on
  `P4_CONFIG_LED_GPIO` over RMT). `led_notify()` MUST keep the persistent
  `s_status_frame` current for Wi-Fi status events (`WIFI_CONNECTING` /
  `CONNECTED` / `DISCONNECTED`) even while the auto layer is off — otherwise
  `rgb auto on` shows a stale colour (the event only flashed transiently). In
  manual mode status events still flash transiently. The module never queries
  other subsystems; consumers push `led_notify()` events. `tools/led_watch.py`
  is the webcam verifier (locate + exposure-invariant colour classification).
- `components/shell/` MUST NOT depend on `components/command/`. When the shell core needs a
  command-owned service, add it to `shell_command_ops_t` in `shell.h` and register it from
  `command_init()` via `shell_register_command_ops()`
- `components/batch/` MUST NOT depend on `components/command/`. When the batch engine needs the
  full command pipeline (nested `if`/`for`/pipe/batch lines), route it through
  `batch_command_ops_t` in `batch.h`, registered from `command_init()` via
  `batch_register_command_ops()`
- `components/storage/` MUST NOT depend on `components/batch/` or `components/command/`. It is
  the lowest shell-facing layer and only calls into `components/shell/` and `components/header/`
- Every `shell_command_ops_t` and `batch_command_ops_t` hook MUST be NULL-checked before use;
  both modules must degrade gracefully if called before `command_init()`
- No component may declare `main` as a requirement; that is a layering inversion
- Bridge trampolines (`shell_bridge_*`) are FORBIDDEN. Put the implementation in the owning
  module instead of forwarding across a layer boundary.
- `components/shell/` MUST NOT include `networking.h`, `bluetooth.h`, `usb.h`, or `c6ota.h`.
  External-module state is read through the `shell_command_ops_t` accessors (wifi_*,
  bluetooth_*, usb_*, c6ota_*). If a needed value is missing, add an accessor to the ops
  table rather than reaching into the driver.

### Shell Core Rules
- ALL transcript output MUST go through `shell_transcript_append_text()` / `shell_transcript_appendf()` from `components/shell/`
- ANSI-colored transcript output MUST go through `shell_transcript_append_ansi()` / `shell_transcript_appendf_ansi()` using `@`-prefixed format specifiers
- ANSI color palette is defined in `p4minishell_config.h` via `P4_CONFIG_ANSI_*` macros; never hardcode ANSI color values
- Command output MUST use the semantic palette in `components/ansi/ansi_palette.h`. Never pick
  a raw `@`-specifier at a call site: use `SH_HEAD`, `SH_LBL`, `SH_OK`, `SH_ERR`, `SH_WARN`,
  `SH_MUTE`, `SH_VAL`, `SH_NUM`, `SH_PATH`, and the rest.
- For the common shapes prefer the helpers over hand-built format strings:
  `shell_print_heading()`, `shell_print_field()`, `shell_print_field_num()`,
  `shell_print_ok()`, `shell_print_error()`, `shell_print_warning()`,
  `shell_print_muted()`, `shell_print_usage()`. Each emits its own reset and newline.
- `@k` is pure BLACK and is nearly invisible on the default background. Muted text MUST use
  `SH_MUTE` (`@K`, bright black). This was a real readability bug fixed in v0.22.0.
- Other specifier traps: `@B` is bold not blue, `@E` is bright red, `@L` is bright blue
- Apply colour AFTER any width or padding calculation. Escape bytes count toward `strlen()`,
  so colouring before padding silently breaks column alignment in listings and reports.
- Machine-readable output (`dir /b`, redirected pipeline stages) MUST stay uncoloured
- Adding a new colour category means adding a macro to `ansi_palette.h`, never inlining a
  specifier. The palette is compile-time only: no runtime theming or user configuration.
- Plain transcript appends mirror to UART; ANSI appends must NOT mirror the stripped copy or
  every colored line prints twice on the serial console
- The on-screen transcript is an LVGL span group (`lv_spangroup`), not a textarea. Coloured
  output reaches it through `windows_set_transcript_text[_len]()` (in `components/windows/`),
  which STAGES the raw ANSI text (plus the shell's scrollback epoch) and defers the widget work
  to the LVGL task's coalesced apply timer (`P4_CONFIG_TRANSCRIPT_APPLY_TICK_MS` +
  `lvgl_port_task_wake`). Staging takes only the window manager's staging mutex — the command
  worker must NEVER take the LVGL port lock on the append path, or it serializes behind every
  render (bugs.md F26). Lock order is always PORT outer, STAGE inner. Explicit consumers of a
  current screen (screenshots, key waits, visible-again repaints) go through
  `shell_transcript_flush_now()` → `windows_transcript_sync_apply()` under the port lock.
  Never call LVGL textarea APIs on the transcript, and never rebuild spans from a non-LVGL
  task outside that pump. The scrollback epoch changes only when the buffer head moves
  (reset/trim/truncate) and forces the rebuild; unchanged epochs apply the new tail only.
  Hidden-state checks (`windows_transcript_is_hidden()`) read a shadow flag maintained by
  `windows_shell_spans_set_hidden()` — never raw LVGL flags — so they are safe from any task.
- The transcript span group's per-span overhead lives in the internal DMA-capable heap. If the
  internal heap runs low (`P4_CONFIG_TRANSCRIPT_INTERNAL_TRIM_BYTES`), the shell auto-trims the
  oldest scrollback — keeping the newest three quarters (half only under severe pressure) — and
  frees the spans, via `shell_transcript_guard_internal()` at
  every command start and before every append — this is REQUIRED to prevent stdio-lock OOM
  aborts on long sessions. Do not bypass the trim; if you add a large internal-heap consumer,
  keep it out of the internal heap (PSRAM) or the sweep will abort.
- The SDMMC SD-card host MUST carry a cached DMA buffer: `storage_sd_ensure_dma_buffer()` sets
  `bsp_sdcard->host.dma_aligned_buffer` at mount (from `P4_CONFIG_SD_DMA_BUFFER_BYTES`). Without
  it, per-transaction DMA allocation fails (`allocate_dma_buf: not enough mem`) once the internal
  heap fragments — every SD command goes down. Keep `shell_sd_begin()` calling it on every path.
- Boot-time internal RAM is the scarce resource, and PSRAM is NOT `MALLOC_CAP_DMA` on this P4 build
  (`dma_spi=0`), so `MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA` requests fall back to internal RAM. The
  central allocator is `components/p4heap/` (PSRAM-first bulk, explicit small DMA, bulk PSRAM-or-fail;
  plain `malloc()` is PSRAM-first via `sdkconfig.defaults:171-172`
  `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=0` + `RESERVE_INTERNAL=0`). New
  tasks whose work never runs with the flash cache disabled SHOULD use
  `xTaskCreate*WithCaps(..., MALLOC_CAP_SPIRAM)` (and `vTaskDeleteWithCaps` if they self-delete) to
  keep the boot peak low. Tasks that may touch host flash/NVS (the command worker, the Wi-Fi
  bring-up task) or are timing-critical (LVGL) MUST stay on internal stacks. See `bugs.md` O8.
- `header_schedule()` (components/header/header.c) does NOT free the async payload: the caller owns
  it and frees it if scheduling fails, and the async callback frees it on success. Freeing in the
  helper double-frees at every caller and corrupts the heap free list (the O7 LVGL timer-list
  panic). Keep the ownership rule one-sided when touching header async paths.
- The UART transcript mirror (`shell_uart_console_write_text`) MUST write through the driver API
  (`usb_serial_jtag_write_bytes`), not `printf`/VFS: the IDF VFS write drops the whole line when the
  SOF connection monitor reports a false disconnect under load (the O3 single-output loss). It must
  also expand LF to CRLF itself (the VFS did) and only stop on a *persistent* disconnect
  (`P4_CONFIG_UART_MIRROR_DISCONNECT_GRACE_MS`) so on-device no-host use does not block.
- The mirror MUST stay strictly NON-BLOCKING per segment: do not add a retry loop around its
  `usb_serial_jtag_write_bytes` calls. The mirror and the console reader share
  `s_uart_console_lock`, so retrying a full TX ring stalls the reader (dropped *incoming* commands)
  and, under sustained host backpressure, wedges the P4 USB-Serial/JTAG peripheral (measured on the
  Tab5). Binary `send`/`screenshot` frames DO need completion: they go through
  `shell_uart_console_write_bytes()`, which completes partial writes under
  `P4_CONFIG_UART_WRITE_TOTAL_MS` (the host is actively reading the frame).
- The host framing reader (`tools/p4test/session.py:read_binary_frame`) scans for the magic before
  the size header; it must tolerate interleaved log text (never assume the next bytes are the magic).
- Host tooling: `shell_session.open_port()` pre-sets `dtr=False`/`rts=False` before `open()` so it
  never resets the board (setting DTR after open is too late — O4). Anything that needs a fresh boot
  calls `shell_session.hard_reset()`; do not reintroduce raw `serial.Serial(...)` opens.
- Hosted SDIO clock is per-board: `CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ=40000`
  on the reference board (adopted v0.38.0; the 10 MHz value it replaced was a
  conservative early-bring-up default, not a signal-integrity requirement —
  soak-gated with 20 clean boots + 20-min concurrent Wi-Fi+SD soak, 0 stalls +
  full suite; ~11 vs 7.9 Mbit/s host→device, 4.4 vs ~1.6 device→host measured
  with `wifi throughput` + `tools/wifi_bench.py`) and **10000 on the M5Stack
  Tab5** (40 MHz crashes on Wi-Fi assoc there; the first hosted RPC after a
  fresh connect is retried once via a transport reset — see `PORTING.md` §6 and
  `bugs.md` F6). `BOARD_CFG_HOSTED_SDIO_*` must mirror the matching
  `CONFIG_ESP_HOSTED_HOST_SDIO_*` (build-time `_Static_assert` in
  `components/networking/`). `CONFIG_LWIP_TCP_WND_DEFAULT`/
  `CONFIG_LWIP_TCP_SND_BUF_DEFAULT` are 32768 (raised from 5760 in v0.38.1) so the window is not the
  bottleneck. `tools/regression.py` runs the whole host suite in one command.
- The transcript is a scrollable CONTAINER with a **windowed row model**
  (`bugs.md` F26): the scrollback bytes stay whole in the PSRAM staging buffer,
  a `P4_CONFIG_TRANSCRIPT_ROW_CAP`-deep row table records each line's byte
  offset / wrapped height / ANSI foreground, and a full-height transparent
  **spacer** child sets the container's scroll range. Only the rows overlapping
  the viewport (plus `P4_CONFIG_TRANSCRIPT_WINDOW_MARGIN_PX`) are materialized
  as spans, re-filled on scroll events and on the apply — so both the apply and
  the draw are O(viewport), not O(scrollback). The span group and its hidden
  measure scratch must serve an explicit pixel height (never `LV_SIZE_CONTENT`):
  a content-sized child inside a scrollable container makes
  `lv_obj_update_layout()` loop forever (the `scr->scr_layout_inv` while-loop),
  freezing the LVGL task. An explicit height keeps the widgets in
  `LV_SPAN_MODE_FIXED`, so layout converges in one pass while the container
  scrolls through the spacer; the scratch must stay hidden (so it never widens
  the scroll extent) with the default `line_space` (measurement reads it from
  the group style).
- Transcript follow policy: new output pins the view to the bottom only when the view is within
  `P4_CONFIG_TRANSCRIPT_SCROLL_FOLLOW_PX` of the bottom. Submitting a command
  (`shell_force_transcript_scroll_to_end()`) sets a one-shot force-follow flag so the command's
  output is always visible; the flag is consumed by the next apply so later background output
  reverts to near-bottom following. Scrolling is available from the input-row `Up`/`Dn` buttons,
  USB keyboard PageUp/PageDown (`windows_scroll_transcript_by()`), and the USB mouse wheel
  (routed to the LVGL task through the `usb_host_scroll_transcript()` bridge in main.c).
- ALL debug logging MUST use `shell_record_errorf()` / `shell_record_warningf()` / `shell_record_infof()`
- Command history MUST use `shell_store_command_history()` / `shell_recall_history()`
- UART console MUST use `shell_uart_console_start()` / `shell_uart_console_write_text()`
- `shell_uart_console_write_text()` drops the console mirror (and the prompt) when
  `usb_serial_jtag_is_connected()` is false, so an untethered USB-Serial-JTAG TX path can never
  block the command worker on backpressure. The on-screen transcript is unaffected, and the mirror
  still works when a host is attached.
- Transcript length is TRACKED, never rescanned: `s_transcript_len` / `s_transcript_ansi_len` are
  updated by every append/reset/trim and returned by `shell_transcript_get_length()` /
  `shell_transcript_get_ansi_length()` (O(1)). The label path calls
  `windows_set_transcript_text_len()` so no `strlen` / `snprintf("%s")` scans the 64 KB buffer.
  Any new writer of these buffers MUST keep the tracked length in sync.
- The transcript staging copy is O(buffer) per scheduled repaint (the span rebuild itself is
  incremental; see the span-group rule above). It MUST be skipped while the transcript is hidden
  (`windows_transcript_is_hidden()` — a gfx canvas, TUI, or full-screen app covers it), or canvas
  apps slow down as the buffer grows (each line copying up to 64 KB). The header poll repaints
  once when it becomes visible again (`shell_transcript_repaint_if_pending`).
- The UART console task assembles partial reads: USB-Serial-JTAG delivers one logical line across
  several reads (its RX FIFO is 64 bytes), so a read without a line terminator is NOT a complete
  command. Buffer the fragment and keep reading. During a key wait, forward the first newly-read
  character immediately (do not wait for the terminator).
- A modal surface blocks the command worker, so the streaming `screenshot` MUST be handled by the
  console-reader task via `shell_command_ops_t.modal_console_command` (tried BEFORE
  `modal_handle_serial_line`, only when `modal_is_active()`), not dispatched to the worker. The
  handler claims only the exact bare `screenshot`/`scr`/`capture` tokens and calls the ONE
  `shell_command_screenshot` implementation with `argc == 1`; never add a second capture path.
  Because the reader is the caller, `shell_uart_console_rx_begin/end` MUST skip `vTaskSuspend/Resume`
  when called from the console task (`xTaskGetCurrentTaskHandle()`), or it self-suspends forever;
  the worker-side `receive`/`send` suspend path is unchanged.
- `surf_create_container()` (components/modal) MUST `lv_obj_scroll_to_view()` its panel: modal
  surfaces alias the scrollable transcript container, so a transcript scrolled to its newest output
  would otherwise leave the panel off-screen above the viewport (invisible on the device and in a
  screenshot). The editor renders into the span group and does not use this helper.
- Input line text MUST go through `shell_input_line_set_text()` / `shell_input_line_reset()` /
  `shell_extract_input_text()`; never manipulate the prompt prefix directly
- System info commands (help, sysinfo, version, about, mem, debug) live in `components/shell/`
- Interactive keypress waits MUST use `shell_key_wait_begin()` / `shell_wait_for_key()` /
  `shell_key_wait_end()`. Every `begin` needs a matching `end` on every return path.
- Every keypress wait MUST be bounded. Pass `P4_CONFIG_KEY_WAIT_TIMEOUT_MS` unless the command
  defines its own timeout, and check `shell_key_input_available()` first so a headless board
  falls back to a timed path instead of stalling.
- Input sources (UART reader, USB HID bridge, LVGL input line) MUST check
  `shell_key_wait_is_active()` and route to `shell_key_wait_submit()` instead of the command
  line while a wait is running
- The UART console reader forwards the WHOLE freshly-read line into the key queue during a
  wait (not just its first character), so confirmation words (`YES`) and `set /p` values can
  be typed on one serial line. This is safe because `shell_key_wait_begin()`/`end()` reset the
  queue, so strays from one-key waits (`pause`/`choice`/`more`) are flushed before the next
  prompt. Keep the forwarding bounded by `P4_CONFIG_KEY_QUEUE_DEPTH`.
- The UART console reader treats a raw ETX (`0x03`) as the foreground break: it drops the
  partial line and calls `shell_request_abort()` (so serial Ctrl+C cancels a stuck command).
  Native modal surfaces on the shared runtime set `modal_surface_t.abort_cancels` (all the
  ready-made dialog/list/ask/form/browse/view/image/hex/form-ex/picker/progress ones and the
  browser `html` surface) and `modal_surface_run()` polls
  the abort on a 100 ms wait. The editor leaves it false (it owns a quit confirmation). Do not
  make a ready-made surface wait on `portMAX_DELAY` (bugs.md F10).
- The prompt is a runtime template owned by `components/shell/`. Never hardcode the prompt
  string in a new surface; call `shell_prompt_render_plain()` (plain) or let
  `shell_uart_console_print_prompt()` handle the colored form.
- `shell_input_line_set_text()` snapshots the prefix it paints. Extraction and repair compare
  against that snapshot, never against a freshly rendered prompt.
- The async transcript buffer MUST be drained into a local copy before appending; never hold
  `s_async_transcript_lock` across an LVGL call
- The async transcript flush scratch is heap-allocated (it can be up to
  `P4_CONFIG_ASYNC_TRANSCRIPT_BYTES`, which is too large for the main task stack). Before the UI
  exists (`windows_get_transcript()` returns NULL — unit tests, very early boot) the flush runs
  synchronously instead of via `lv_async_call`, so an uninitialized LVGL heap is never touched.
- Overlapping array slots MUST use `memmove()`, never `snprintf()` (triggers `-Werror=restrict`)
- `shell_transcript_append_internal()`, `shell_transcript_reset()`,
  `shell_history_transcript_scroll_to_end()`, and `shell_input_line_set_text()` all call LVGL
  functions internally. These functions MUST acquire `lvgl_port_lock(0)` around their LVGL
  sections when called from non-LVGL tasks. The mutex is recursive, so the LVGL event path,
  async transcript flush callback, and UART-console command path — which already hold the
  lock — nest without deadlock. The lock is only taken when the LVGL port is initialized
  (guarded by transcript/input-line non-NULL checks).

### Command Rules
- `main.c` must contain NO command implementations
- There is exactly ONE dispatcher: `shell_execute_command_core()` in `components/command/command.c`.
  Never add a second dispatch table.
- The command line is up to `P4_CONFIG_COMMAND_BYTES` (4096). NEVER declare a
  `SHELL_COMMAND_BYTES`-sized local in a function on the worker/UART/LVGL tasks — heap-allocate
  transient command-sized buffers (see the UART console line, submit copies,
  `shell_input_line_set_text`/repair, the mask/recall buffers, and the worker-queue
  `command_request_t`). The batch-line buffer (`P4_CONFIG_BATCH_LINE_BYTES`) is a separate,
  smaller surface.
- Tab completion routes through `shell_command_ops_t.complete_line` (registered by
  `command_init`): the provider parses the whole line — first token completes help-table command
  names, aliases, installed apps and `.bat` files; later tokens complete the command's usage
  tokens, app/bundle names and SD paths, capped by `P4_CONFIG_COMPLETION_MAX_MATCHES`. The help
  table is the single source of command names (there is no `shell_builtin_commands[]`); a new
  command becomes completable as soon as it has a help entry. Keep the provider in
  `components/command/` (it touches the SD via storage); the shell only calls the hook.
- Inline ghost completion uses the separate SD-free `ghost_line` op (`P4_CONFIG_COMPLETION_GHOST`)
  and draws the muted suffix after the caret on the shell input line only; Right/Tab accepts it.
- Recall history is heap-backed (`char **` of `strdup`'d lines) with depth
  `P4_CONFIG_COMMAND_HISTORY_DEPTH` and a total-byte cap `P4_CONFIG_HISTORY_TOTAL_BYTES`; never
  revert to a fixed `[depth][COMMAND_BYTES]` grid. `history /save`/`/load`/`/search` write/read the
  `P4_CONFIG_HISTORY_PROFILE` through the guarded storage session; with
  `P4_CONFIG_HISTORY_AUTOSAVE` it is auto-loaded at the first SD mount and auto-saved (5 s
  debounced on `shell_history_generation()`) with a flush on `reboot`. The Ctrl+R reverse search
  and `history /search` share `shell_history_search_matches()`; `history /search` skips its own
  command line so the query cannot self-match.
- Command implementations live with the module that owns their domain:
  - Filesystem verbs (`cd`, `dir`, `copy`, `move`, `del`, `ren`, `mkdir`, `rmdir`, `type`,
    `write`, `append`, `touch`, `attrib`, `label`, `xcopy`, `find`, `findstr`, `more`, `tree`,
    `fc`, `comp`, `sort`, `sd`, `undelete`, `restore`, `trash`, `recycle`) ->
    `components/storage/` (`storage_nav.c` / `storage_files.c` / `storage_text.c` /
    `storage_disk.c` / `storage_fam.c` / `trash.c`; shared declarations in
    `storage_commands.h`)
  - `xcopy` implements the full DOS 6.x switch set (`/S /E /I /Y /-Y /D[:date] /H /R /K /C /Q
    /T /F /L /A /M /U /P /W /N /V`); its recursive walker keeps each level's state in ONE heap
    block and must never re-enter the command. `findstr` and `comp` are separate commands
    (never split `find`); their pure matcher helpers (`shell_fsre_search`,
    `shell_findstr_match_line`, `shell_comp_first_diff`) are exposed in `storage_commands.h`
    for the unit tests. All of `find`, `findstr`, `more`, `fc`, `comp`, `sort`, and `xcopy`
    return an int ERRORLEVEL (0 ok/found, 1 not found/different, 2 usage) that the dispatcher
    records with `batch_set_errorlevel()`. `findstr` treats `/C:`/`/G:` as supplying the
    search string, so every following bare token is a FILE (do not let the `bare_string`
    branch eat the file operand — bugs.md F2).
  - `del`/`erase` and `rd /s` move entries into the hidden `.trash` recycle bin
    (`components/storage/trash.c`) by default; `/p`/`/f` delete permanently. All of
    `del`, `rd`, `format`, `disk`, `undelete`, `trash` return an int ERRORLEVEL (0/1/2)
    that the dispatcher records with `batch_set_errorlevel()`. Recursive and
    volume-destructive operations are gated by `shell_confirm_destructive()`
    (`P4_CONFIG_DESTRUCTIVE_CONFIRM_WORD`, default `YES`); the gate refuses when
    `shell_key_input_available()` is false so batch files can never trigger it.
  - `find` is ONE command with two modes: the classic text search (`/I /N /C /V`) and a
    recursive file-discovery mode selected automatically by any discovery switch
    (`/NAME:`, `/SIZE:`, `/NEWER:`, `/OLDER:`, `/DIRS`, `/B`, `/S`). Never split it into
    separate commands. The `/SIZE:` primary syntax MUST use `N-M`/`N-`/`-M`/`N` ranges
    (redirection-safe) because bare `>`/`<` are the shell's input/output operators. The
    discovery walker reuses the `dir /s` FATFS primitives, keeps each recursion level's state
    in one heap block, respects `P4_CONFIG_DIR_RECURSE_DEPTH_MAX`, and caps output at
    `P4_CONFIG_FIND_MATCH_MAX`.
  - **Searching file contents has exactly ONE implementation.** `findstr /S`
    and `gfind /files` both go through `storage_walk_files()` (the tree walk)
    and `storage_scan_file_lines()` (the line loop), and both match with the
    pure `shell_findstr_match_line()`/`shell_fsre_search()`. Never add a second
    walker, line scanner, or matcher, and never add an on-disk search index
    (search is always live; an index would duplicate the scanners and go
    stale). `gfind` itself is a thin orchestrator over `db_find`/`db_list`,
    `alarm_list`, and that shared scan core — no parallel store search.
  - Batch language verbs (`set`, `calc`, `path`, `echo`, `call`, `gosub`,
    `return`, `on`, `if`, `for` including `for /f` and `for /K`, `goto`, `shift`,
    `pause`, `choice`, `setlocal`, `endlocal`, `exit`, `proc`, `ini`, `appconfig`,
    `temp`, `ansi`, `menu`, `appmode`, `dim`, `str`, `map`, `trap`, `func`,
    `until`, `local`) ->
    `components/batch/batch.c` (+ `components/batch/calc.c` for the `calc`
    float evaluator).
  - Alias verbs (`alias`, `unalias`) -> `components/batch/batch.c` (the alias table, the
    `alias`/`unalias` commands, `shell_alias_get`/`set`, and
    `batch_alias_expand_command()` all live here; the command module only dispatches and
    calls the expander at the top of `shell_execute_command()`). Aliases expand ONLY at the
    interactive prompt (`s_active_batch_frame == NULL`), never in batch files. `alias /save`
    writes the profile via the guarded storage session; boot.c auto-runs it after CONFIG.SYS.
    The profile path is `P4_CONFIG_ALIAS_PROFILE` (`ALIASES.BAT`), values are quoted on save,
    and values containing `"` are skipped.
- System info verbs (`help`, `sysinfo`, `version`, `about`, `mem`, `debug`) -> `components/shell/shell.c` (the `debug save` exporter is the exception: command-layer `shell_command_debug_save()` in `components/command/command.c`, mirroring `history /save`, because shell must not depend on storage)
- Task introspection verbs (`ps`, `tasks`, `top`) -> `components/shell/shell.c` (`shell_command_ps`).
  They support `dir /O:`-style sorting (`/O:N|C|S|P|T`, `-` reverses; `top` defaults to CPU
  descending), return an int ERRORLEVEL (0 ok / 2 usage) the dispatcher records, and must stay
  strictly read-only. The pure `shell_task_row_compare()` comparator is exposed in shell.h for
  the unit tests.
- Time / SNTP verbs (`date`, `time`, `timezone`, `sntp`/`ntpsync`) -> `components/clock/clock_commands.c`
- Command verbs live in the split `components/command/*.c` files (never one monolith):
  - TUI/modal verbs (`draw` incl. `run`/`sprite`, `tui` incl. `frame`/`focus`/
    `layout`/`scroll`/`route`, `color`, `locate`, `anchor`, `dialog`, `list`, `ask`,
    `mpick`, `mprog`, `mformx`, `mstack`, `browse`, `view`, `hexview`) ->
    `components/command/tui_commands.c` and `components/command/modal_commands.c`
  - Declarative screens + flows (`screen run|flow|info`) -> `components/command/screen_commands.c`
    (flat KEY=VALUE reader + argv synthesis into the existing verbs; `flow` routes over `.FRM`
    nodes via the pure `screen_flow_select()`; never a second surface and never a second router)
- GFX canvas verbs (`gfx init/close/status/clear/pixel/line/rect/circle/hline/vline/triangle/
ellipse/polygon/lineaa/circleaa/rectaa/gradient/fill/text/show/load/blit/
blitmany[/s][/r][/a]/composite/free/slots/save`) -> `components/command/gfx_commands.c`
  (rotation via pure `gfx_surface_rotate_cw()`, scale via `gfx_surface_blit_scaled()`);
the raster core + 8x8 font are `components/gfx/`
  - `gfx show` MUST `lvgl_port_task_wake(LVGL_PORT_EVENT_DISPLAY, NULL)` after
    `lv_obj_invalidate()`: the ESP LVGL port task sleeps up to `task_max_sleep_ms`
    (500 ms) between timers, so an invalidation alone is not redrawn promptly and
    a frame loop presents only a few fps (jerky). Never call blocking I/O
    (`screenshot` re-renders the whole screen + writes a multi-MB BMP) inside a
    frame loop — do it once after the loop.
  - Checksum/manifest (`crc32`, `asset check|list`) -> `components/command/asset_commands.c`; packaged SD apps (`pkg`) -> `components/command/pkg_commands.c`
    (the ONE CRC-32 primitive is `shell_crc32_update`, shared with `receive`)
  - Manifest signatures/trust (`SIGN=` ECDSA P-256 lines, the `p4sign` NVS key store, `pkg key`) ->
    `components/command/pkg_commands.c` (`pkg_sign_*`; the pure helpers are unit-tested). The
    package trust contract (canonical bytes, verdicts, enforcement matrix, no-SD-execution) is
    frozen in [`ABI.md`](ABI.md) — change it there first. `asset_verify_app` reports the verdict but
    delegates the crypto to `pkg_sign_*`; never add a second signature implementation. Neither the
    private key nor an unsanctioned trust root may enter the firmware.
  - Signed native payloads (`native info|status|verify <APP>`, `natrun <APP>`) ->
    `components/command/native_commands.c` (installs the ONE `p4sign` key, the
    mbedTLS SHA-256/ECDSA hooks and the API/map seams); the loader itself is the
    single `components/nativeexec` path and the verifier is the pure
    `components/nativepay` core. No second key store or loader.
  - Webapp facade (`webapp open|dump|css|js|event|tick`) ->
    `components/command/webapp_commands.c`; every subcommand delegates to the
    existing `html`, `tui dump`, `browser css` and `js eval` engines.
  - Database (`db ...`) -> `components/command/db_commands.c`
  - Alarm / calendar (`alarm ...`, `cal ...`) -> `components/command/alarm_commands.c`
  - Fonts/theme/cursor (`font ...`, `theme show`, `cursor ...`) -> `components/command/font_commands.c`
    and `components/command/command_ui.c` (keyboard/windows/cursor)
  - Markdown (`markdown`) -> `components/command/md_commands.c` (renderer `components/markdown/`).
    `components/markdown/` is the ONE home for document formats: the CommonMark-subset
    ANSI renderer, the HTML serializer (`markdown_html.c`), the print paginator
    (`markdown_print.c`), and the HTML reader (`html_read.c`, `html_render_ansi()` — the
    inverse serializer). Never add a second Markdown or HTML parser: `.md`/`.html` reading
    goes through `html_render_ansi()`/`markdown_render_doc()`, `.html` is classified by the
    `filetype` registry (never a local extension check), and plain surfaces reuse
    `markdown_strip_ansi()` rather than a new stripper. `view`/`open`/`type` render
    `.md`/`.html` (respecting `--raw` and `markdown on|off`); `edit` highlights `.html`
    via `editor_lex_html()` in the shared editor lexer framework (one `editor_lex_emit`
    helper), with `<!-- -->` comment toggle and the HTML preview through `html_render_ansi()`.
    Adding `.html`/`.htm` to the registry must also add `FILETYPE_HTML` to the `gfind /files`
    text-bearing set (`gfind_commands.c`), or HTML silently stops being searchable.
  - JSON (`json validate|pretty`) -> `components/command/json_commands.c`
  - Power/idle/sleep/battery/volume -> `components/command/power_commands.c`
  - Peripheral toolkit (`gpio`, `pwm`, `freq`, `adc`, `i2c`, `spi`, `rgb`) ->
    `components/command/periph_commands.c`
  - Audio verbs (`beep`, `tone`, `wavplay`, `audio`, `mic`, `volume`) parse in
    `components/command/audio_commands.c`; ALL audio implementation lives in `components/audio/`
  - Screenshot/serial (`screenshot`/`scr`/`capture`, `receive`, `send`) ->
    `components/command/serial_commands.c`
  - Config (`config`) -> `components/command/config_cmd.c`; `gfind` -> `gfind_commands.c`
  - CSV grid (`csv rows|cols|cell|eval`) -> `components/command/csv_commands.c`; the ONE
    RFC-4180-subset parser is `csv_split_line` in `components/storage/storage_csv.c`, and the ONE
    field formatter is `csv_format_field` in `csv_commands.c` (shared with `export`). `=EXPR`
    evaluation reuses `calc_evaluate`; `R<row>C<col>` substitution is the pure `csv_substitute_refs`.
  - Portable interchange (`export <db|alarms> <csv|json|txt> <file>`) ->
    `components/command/export_commands.c`; it MUST render through the existing `db_find`/`db_get`
    and `alarm_list` APIs (no parallel readers) and write via `storage_write_text_file` (atomic).
  - Serial PIM sync (`pim get|put`) -> `components/command/pim_commands.c`;
    it MUST reuse the shared serial engine (`serial_write_frame_header` /
    `serial_xfer_stream_buffer` / `serial_xfer_receive_pump`, the one CRC,
    the one RX pump) with the `PIMX` magic and the identity/merge API in
    `components/pim/` (never a second vCard/iCal parser/writer, never new
    stores — PIM is an overlay on `db`+`alarm`). `export`/`import` stay
    byte-identical: identity lines live only in the `pim get` render path.
  - Record editing (`edit db <name> <id>` / `edit alarm <id>`) ->
    `components/command/edit_record_commands.c`; it MUST stage payloads
    byte-verbatim into a temp `.txt` (CSV-safe), save back through
    `db_set`/`alarm_set` only (never direct store-file writes), skip the
    write when unchanged, preserve sync identity (stored alarm `uid`
    survives; `mtime=`/`modified` bump on change via the pure
    `pim_payload_bump_mtime()`), gate secrets on
    `security_can_reveal_private()`, and keep the temp file (printing its
    path) on any post-editor failure. Canonical event text is the ONE
    shared core `alarm_event_format()` / `alarm_event_parse_core()` in
    `components/alarm/alarm.c` (public as `alarm_event_render()` /
    `alarm_event_parse()`).
  - Password encryption (`crypt lock|unlock`) -> `components/command/crypt_commands.c`; the ONE
    AES-256-GCM/PBKDF2 core is the `crypt_*_mem`/`crypt_derive_key` set there (mbedTLS), streaming
    files in 512 B chunks (`P4_CONFIG_CRYPT_CHUNK_BYTES`). A self-contained software AES-256-GCM
    fallback (`components/swgcm`, `sw_gcm.h`) seals/opens the identical format when the Tab5 DMA
    heap is too fragmented for hardware (bugs.md F23, fixed in v1.2.1). The key and
    password buffers MUST be zeroed after every run; `/p:` passwords are masked by the shell core.
  - `db` field queries (`/field:`, `/sort:`, `db get /field:`) use the ONE pure parser
    `db_field_get` in `components/db/db.c`; the payload `k=v;k=v` convention is documented in
    command.md and never changes the index format.
  - USB CDC-ACM serial (`usb userial ...`) -> `components/command/userial_commands.c` over the byte
    API in `components/usb/userial.c`. `usb` stays a LEAF: it owns the class driver + RX ring only;
    the verbs (key-queue pump, SD input sourcing) live in `command`, reached from command.c's `usb`
    arm. The CDC driver installs LAZILY on first `userial_open` — NEVER in
    `usb_install_host_stack()`, which would consume the boot internal RAM the hosted-SDIO bring-up
    needs (M48; same class as M38/O8).
  - TCP terminal (`tcpterm`) -> `components/networking/tcpterm.c` (owned with ping/dns/http;
    `components/networking/` stays the sole owner of the lwIP socket surface).
  - USB-sync handshake (`sync [status]`) -> `components/command/sync_commands.c`; read-only
    `sync.*` capability snapshot (proto tag, board, SD/lock state, transfer magics, byte
    limits) assembled from `storage` + lock state only — it MUST NOT enumerate store
    contents (inventory stays with `dir /b`, `db`, `alarm`, `pkg`, `asset`) and MUST NOT add a
    framing reader, CRC, or walker.
  - Event service (`net status|broker|password|connect|disconnect|sub|unsub|subs|pub|msg|onmsg|outbox`)
    -> `components/command/netsvc_commands.c`, a thin shell over the ONE MQTT service in
    `components/networking/netsvc.c` (with the pure `mqtt_codec.c`). The service owns the only
    persistent client connection: one lazy task, sockets via the shared networking component,
    SD outbox journal-first delivery, and `$pim/...` inbound merges through the ONE
    `components/pim/` merger. Inbound reaches batch ONLY through the registered
    `netsvc_host_ops_t.execute_async` hook (the `/onmsg` line) plus the last-message slot —
    never a second dispatcher, notification loop, or socket owner. Native apps publish/
    subscribe through `applib_msg.h` (`applib_msg_ops_t`, registered by `command_init()`),
    never `networking.h`.
  - Stopwatch (`timer`/`stopwatch`) -> `components/clock/clock_timer.c` (pure slot core) + the
    command surface in `clock_commands.c`; results reach the environment only through the
    registered `clock_host_ops_t.set_env` hook (the clock component stays a leaf).
  - F-key binds (`bind`/`unbind`) -> the table + commands in `components/batch/batch.c`; the shell
    invokes it through `shell_command_ops_t.bind_lookup_fkey` at the non-printable USB-key path
    (after the modal and key-wait guards). Persisted to `P4_CONFIG_BIND_PROFILE` (`BIND.BAT`),
    auto-run by boot.c after the alias profile.
  - Background jobs (`start`, `taskkill`), the dispatcher/pipeline, and the worker task ->
    `components/command/command.c`
- Background jobs: `start <line>` runs on a pooled worker (`bg0`; pool `P4_CONFIG_BG_TASKS`)
  created suspended at init with PSRAM stacks via `xTaskCreateStatic` (needs
  `CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM`). `taskkill <job>` sets a cooperative kill flag
  polled per batch line and every 100 ms of `delay`. Each job owns a private batch ctx,
  transcript-defer slot, and storage redirect slot; display/modal/key-wait verbs refuse in a bg
  job. `start` is refused while a C6 OTA is pending and `c6ota` while a job runs (PSRAM is
  inaccessible during flash writes).
- Binary serial output MUST use `serial_write_raw()` (a chunked
  `usb_serial_jtag_write_bytes`) — NEVER `fwrite(stdout)`, whose CRLF
  translation corrupts payloads (every `0x0A` becomes `0x0D 0x0A`).
  `screenshot`, `send`, and the `receive` ACKs share this path and the
  `serial_write_frame_header()` framing (4-byte magic + 4-byte LE size).
- Every binary stream (`receive`, `send`, `screenshot`) MUST suspend the
  console reader (`shell_uart_console_rx_begin` / `_rx_end`) so the raw bytes
  are never read as command lines and no echo interleaves. `rx_end` MUST be
  reached on every return path after `rx_begin`.
- `receive` and `send` MUST set ERRORLEVEL (0 ok / 1 IO|CRC / 2 usage) and stay
  usable from batch files. Tunables live in `P4_CONFIG_SERIAL_*`.
- ALL command dispatch MUST go through `shell_execute_command()` (full pipeline) or
  `shell_execute_command_core()` (dispatch only) from `components/command/`
- Variable expansion (`%VAR%`, `%0`, `%1`..`%9`, `%*`) is implemented in `components/batch/` and
  called by `shell_execute_command()`; redirection (`>`, `>>`, `<`) is parsed in command.c, the
  output side is written by `components/storage/`, and the input side is published to the storage
  input-redirection slot
- Pipe stages and the `<` operator MUST publish through `storage_set_input_redirect()`. Never add
  a per-command input argument; the text-processing commands resolve their source through
  `storage_resolve_input_source()` so all three spellings share one code path.
- ANY code that looks for an operator character in a command line MUST use
  `shell_find_unquoted_char()` / `shell_find_unquoted_any()` / `shell_has_unquoted_char()`.
  Never hand-roll a quote check: five surfaces depend on agreeing about what is syntax, and a
  local scan will miss single quotes and caret escapes.
- Quoting rules are `"text"` (groups, expands), `'text'` (groups, literal), `^c` (escapes one
  character). Strip markup with `shell_unescape_in_place()`, never by hand.
- Chain separators MUST be split before variable expansion, and expansion MUST run per segment.
  Expanding first would let a variable containing `&` inject a command. This ordering is a
  security property, not a style choice.
- A single `|` is the pipe operator and MUST NOT be treated as a chain separator, or pipelines
  stop reaching the pipe executor.
- Chain success MUST be tracked per link from the segment executor's return value, never
  re-read from global errorlevel, which may hold a stale value from an earlier line.
- The input-redirection slot belongs to exactly one command. Clear it after dispatch on every
  path, including failure.
- Nested execution contexts (`if`, `for`, pipes, batch lines) MUST re-enter the full pipeline via
  `batch_command_ops_t.execute_command` so they inherit expansion and redirection
- Batch argument mapping is COMMAND.COM-style: the frame stores the script path in `args[0]` and
  the caller's arguments in `args[1]..`, so `%0` = script name, `%1`..`%9` = the arguments, and
  `%*` = the arguments from `%1` onward (never the script name). Any change to the frame layout
  MUST update `shell_expand_variables()` in lockstep.
- `goto :eof` is the implicit end-of-file label and ends only the current batch frame. A pending
  `goto`/`goto :eof` MUST be cleared when a frame returns so it cannot leak into the caller's
  line loop when issued from inside a `for` or `if` body.
- `call :label`/`gosub :label` enter a local `:label` as a subroutine and resume at the next line
  on `return`/`exit /b`/`goto :eof`/EOF. `return` outside a scope ends the frame like `goto :eof`.
  `on <expr> goto|gosub|call <label>[,<label>...]` dispatches on the 1-based `set /a` result; an
  out-of-range index falls through. A `goto`/`on … goto` to a missing label prints the cmd.exe
  message and aborts the frame; a missing `call`/`gosub`/`on … gosub` target sets errorlevel 1 and
  continues.
- `rem` and `::` comments are opaque to end of line: `shell_comment_line()` MUST be checked before
  alias expansion, chain splitting, pipes and redirection, or a comment's `|`/`<`/`>`/`&` leaks
  into the pipeline.
- `for` loop sets support literal token lists, a single wildcard pattern, the `for /f`
  file-line form (`for /f "eol=c skip=n delims=xyz tokens=a,b,m-n" %%v in (file-set) do cmd`),
  the numeric `for /L %%v in (start,step,end) do cmd` (inclusive, negative
  step counts down, pure `shell_forl_parse()`, cap `P4_CONFIG_FORL_ITER_MAX`),
  the associative `for /A %%k in (PREFIX) do cmd` (pure `shell_fora_collect()`,
  `%%k` = index, next letter = live value), the directory `for /D` (dirs-only
  `storage_expand_dirs()`, literals pass through), and the recursive
  `for /R [path]` (files-only `storage_expand_recursive()`, depth cap
  `P4_CONFIG_DIR_RECURSE_DEPTH_MAX`, listing-limit cap).
  All re-enter the pipeline per iteration, so the substituted body buffer MUST be
  heap-allocated (the loop is on the recursive batch path). `for /f` sources are an explicit
  file, a wildcard, or the active `< file`/pipe input when the set is empty; `tokens=` replaces
  the default token 1 rather than appending, and a trailing `*` binds the rest of the line.
- `switch <value> <match>:<label> [...] [/d:<label>]` dispatches on the first
  case-insensitive match (pure `shell_switch_select()`, split on the last
  colon), else `/d:`, else fallthrough ERRORLEVEL 1. Jump through the `goto`
  machinery (`shell_store_goto_target` + pending), batch files only.
- `!VAR!` delayed expansion (same token forms as `%VAR%` via the shared
  `shell_expand_token_text()`) runs only under a `setlocal
  enabledelayedexpansion` scope; the flag lives in the batch task ctx with one
  saved value per open scope, restored by `endlocal` and the frame-return
  unwind. New `!` handling MUST NOT fire inside `'...'` (literal) or for
  `^!` (already consumed as a pair) or without a closing `!`.
- `while <expr> do cmd` re-runs its body while the `set /a` expression is
  nonzero (DOS keywords `EQU NEQ LSS LEQ GTR GEQ` via pure
  `shell_while_translate_keywords()`, cap `P4_CONFIG_WHILE_ITER_MAX`). The
  condition and body MUST re-expand from pristine text every pass (bare names
  read the live table, `%%n%%` resolves live) because the pipeline expanded
  `%VAR%` once before dispatch — a frozen `%n%` loops forever.
  ERRORLEVEL 0/1/2. The single-file authoring spec is [`batch.md`](batch.md).
- The `calc` command (`components/batch/calc.c`) is a batch language verb and MUST keep its
  evaluator frames small: `calc_value_t` (double + fixed string) lives in parser locals across
  the additive/multiplicative/unary/power/primary/function-call recursion, so a deeply nested
  expression on the 28 KiB worker stack must not blow the budget. Keep string payloads at
  `P4_CONFIG_CALC_STR_BYTES`; `POL`/`REC` set the X/Y environment variables as their documented
  side effect; an expression using shell syntax (`^ & | < >`) must be quoted at the prompt, and
  the dispatcher feeds `shell_command_calc_line()` the raw unsplit line so quoted string
  arguments survive the tokenizer.
- The batch process model is defined once in `command.md` / `documentation.md` / `SDK.md`
  ("Batch process model"): stdout = transcript delta captured by `>`/`>>`; stderr = interleaved
  (no separate stream); stdin = the storage input-redirection slot, consumed by the text tools,
  `for /f` over an empty set, and `set /p NAME=< file` (the interactive key queue is the
  fallback); argv = `%0`..`%9`/`%*`; cwd = storage-owned; PATH = batch-owned; environment =
  the shared 64-slot RAM table (`P4_CONFIG_ENV_VAR_MAX`, names allow `[`/`]` for `NAME[i]`
  arrays), scoped by `setlocal`/`endlocal`. `%ERRORLEVEL%` expands to
  the current errorlevel, and `proc` introspects the active batch process stack (`/args`
  `/name` `/depth` `/errorlevel` `/echo` `/stdin`). Batch files are first-class pipe
  processes: a `.bat` stage reads the pipe spool via `for /f in ()` / `set /p <` and its
  output flows to the next stage. Shared libraries of batch routines use
  `call <file.bat>::<routine> [args]`, which starts an external `.bat` at `:routine` and
  MUST push an automatic environment scope for the callee (variable isolation beyond
  `setlocal` — the caller does not write setlocal) that the frame-return unwinding restores;
  a whole-file `call <file.bat>` keeps the shared-environment behavior. `set /p` accepts an
  optional `/T:secs` timeout (default `P4_CONFIG_KEY_WAIT_TIMEOUT_MS`), stripped from the
  displayed prompt. Keep new batch verbs and file-input forms consistent with this model,
  and document authoring/deployment rules in `SDK.md` ("Authoring and deploying batch
  files") when adding a limit that affects script authors.
- The output-redirection capture (`shell_redirect_capture_begin/end/get/reset`) is
  RE-ENTRANT: a redirected command that internally runs another redirected command (a
  pipeline whose stages spool to their own files inside an outer `>` / `>>`) nests one
  capture per level up to `P4_CONFIG_REDIRECT_CAPTURE_MAX_DEPTH`. The inner stage's capture
  is written and popped, and the outer capture resumes so the outer file still receives the
  whole pipeline output. Never flatten it back to a single buffer: `cmd1 | cmd2 > out.txt`
  would silently write an empty file. While a capture is active, stdout goes to the
  capture ONLY: `shell_transcript_append_internal`/`_ansi` divert to it and skip the
  transcript, label repaint and serial mirror (DOS `>` semantics). Do not restore the old
  "mirror" behaviour — it duplicated redirected output on screen and leaked intermediate
  pipeline stages (bugs.md F8).
- Persistent state (DOS-style env + temp files + simple INI files) MUST live on the SD card.
  The shared core is `components/storage/storage_ini.c`: the pure line editors
  (`storage_ini_get_value` / `storage_ini_upsert` / `storage_ini_remove`) are the single
  implementation of `KEY=VALUE` editing (the `config` command's `config_directive_*` are
  thin wrappers), the file-level operations go through guarded SD sessions with atomic
  temp+rename writes, and `storage_temp_*` keep temporary files under `sd:/tmp`. The batch
  `ini`/`appconfig`/`temp` commands and the applib state group (`app_ini_*`, `app_temp_*`)
  call this core — never re-implement file parsing or temp-file management in another
  layer. `appconfig <app>` writes `sd:/APPS/<APP>.INI` (the APPS dir is created on demand);
  app names MUST be validated (no `/`, `\`, `.` or `..`) before they become part of a path.
- Menu/form primitives follow the DOS pattern (CHOICE + ANSI). The `ansi` batch command and
  `app_print_styled` wrap text in SGR codes (`ESC[<codes>m text ESC[0m`); both MUST accept
  the DOS `7m` spelling and the bare `7` spelling and MUST validate the codes (digits and
  semicolons only) to avoid emitting arbitrary escape sequences. The `menu` batch command
  and `app_menu` render a numbered form and read a numeric choice, returning the 1-based
  index (0 on cancel); `choice` remains the single-key primitive. All menu/form output is
  rendered in the transcript (the shell display area), never on a hidden surface.
- Variable expansion (`shell_expand_variables`) is the SINGLE place `%VAR%` is resolved.
  It handles `%0`..`%9`/`%*`, `%%` (literal `%`), the dynamic pseudo-variables `%DATE%`
  (`MM-DD-YYYY`), `%TIME%` (`HH:MM:SS`), `%RANDOM%` (`0..32767`, `esp_random() & 0x7FFF`),
  `%CD%` (cwd), `%ERRORLEVEL%` (decimal string), and the virtual slots `%ERR%` (short
  errorlevel), `%ERRMSG%` (success/error/usage from errorlevel), `%VERSION%` (flash),
  `%BOARD%` (flash), `%SERIAL%` (MAC-derived, lazy). An **undefined `%VAR%` expands to
  the empty string** so `if "%var%"==""` works. Single-quoted text stays literal;
  `^%` is an escaped literal percent. Do not add variable resolution anywhere else.
  Virtual names are resolved in `shell_expand_named_value()` / `shell_env_get()` BEFORE
  the table lookup and are refused by `shell_env_set()` (ESP_ERR_NOT_SUPPORTED), so they
  consume zero RAM slots. Purely-numeric names (%1..%9 scratch) are rejected by
  `shell_env_name_is_valid()` since the expansion engine owns them.
- `if` supports `errorlevel N` (>=), `exist <path>`, `defined <name>` (cmd.exe parity),
  the numeric keywords (`EQU NEQ LSS LEQ GTR GEQ`), and `==` string tests, with optional
  `[not] [/i]`. An undefined variable in a numeric operand reads as 0 (DOS parity).
- The `delay <ms>` command (`components/command/command.c`) is a PURE deterministic wait
  clamped to `P4_CONFIG_DELAY_MAX_MS`; `sleep` remains light-sleep (blanks display, tears
  down Wi-Fi). Use `delay` for melodies/animations, never `sleep`.
- Foreground break (Ctrl+C / input-row Stop) is cooperative: `shell_request_abort()` sets the
  flag; the batch line loop, `for` bodies, and `delay` chunks poll it and unwind the whole
  script with `^C`. `delay` MUST NOT consume the request (`shell_clear_abort()`) — doing so
  stopped only the delay and let the script run on, so the Stop button looked dead. An aborted
  command also leaves the gfx canvas / TUI / app mode open (hiding the prompt), so the worker
  MUST tear those down after a break (`command_cleanup_foreground_surfaces`: `gfx_force_close()`,
  `tui_deinit()`, `shell_app_mode_exit()`).
- Native modal surfaces (the `edit` editor, `dialog`, `list`, `ask`) run on the shared
  runtime in `components/modal/` — ONE session loop + event group + USB/serial input
  routing. New full-screen surfaces MUST be `modal_surface_t` descriptors on that runtime,
  never a private loop, and MUST reach the shell core only through the generic
  `shell_command_ops_t.modal_*` hooks. Ready-made surfaces take `/t:secs` (auto-cancel via
  a FreeRTOS timer), `/v:NAME` (store a result variable), and `/p` (password mask) options.
- Password (no-echo) input shares ONE reader: `shell_read_line_hidden()` in the shell core
  (with `shell_read_line` a thin wrapper over the shared mode with echo on). The batch
  `set /p NAME=<prompt> /P` command and `app_read_password` MUST call it — never re-implement
  hidden line reading. `/P` and `/T:secs` are stripped from the displayed prompt.
- App mode (save/restore screen + optional full-screen) shares ONE implementation in the
  shell core: `shell_screen_save/restore/discard` (transcript, ANSI colours preserved) and
  `shell_app_mode_enter/exit/active` (full-screen via `windows_enter_app_mode` /
  `windows_exit_app_mode`). The batch `appmode` command and `applib` `app_mode_enter`/
  `app_mode_exit` MUST call these — never re-implement screen capture or widget hiding.
  The shell app-mode LVGL calls MUST be guarded by a `windows_get_transcript() != NULL`
  check (the window manager may not be up in unit tests / early boot). Each batch frame
  tracks whether IT entered app mode (`frame->app_mode`) and the frame-return cleanup MUST
  restore the screen automatically so `exit /b` never leaves the shell in app mode.
- The batch executor and the label scanner MUST agree on where a logical line ends. Both apply
  the same odd-trailing-caret continuation rule; changing one without the other lets a
  continued line register a phantom `:label` and silently corrupt `goto` targets.
- `set /a` operator parsing MUST NOT consume a shell chain separator. A lone `&` is bitwise and,
  a lone `|` is bitwise or, and the doubled forms `&&`/`||` belong to the logical level of the
  expression grammar (and to command chaining at the shell level). The bitwise levels refuse
  `&&`/`||`; the logical levels consume them. From the shell, an expression using `&&`/`||`/`&`/
  `|`/`<`/`>` must be quoted (unquoted they are split as chain/pipe/redirection before the
  command runs). Comparisons `== != < > <= >=` yield 1/0 and sit between the logical and bitwise
  levels; `shell_expr_find_assignment()` splits `NAME[OP]=expr` while skipping the `=` of a
  comparison so `set /a x=5==5` assigns x=1 rather than splitting on the `==`.
- Command execution from the LVGL path MUST use `shell_execute_command_async()` to protect the LVGL stack
- Module-routed commands (wifi, bluetooth, usb, c6ota, sd) receive the original unsplit command text
- State ownership: cwd and SD mount tracking belong to `components/storage/` (reset by
  `storage_init()`); environment, PATH, batch frame, and errorlevel belong to `components/batch/`
  (reset by `batch_init()`). `command_init()` calls both before registering the ops tables.

### Power / Idle Rules
- The power module lives in `components/command/command.c` (`power`, `sleep`, `deepsleep`,
  `power idle`). `power idle <seconds|off>` and the CONFIG.SYS `DISPLAY_TIMEOUT=` directive
  configure the idle display-off timeout; the shared accessors are
  `shell_power_set_idle_timeout()` / `shell_power_get_idle_timeout()`.
- Idle-off MUST only drop the backlight (`display_set_power_state(DISPLAY_POWER_SLEEP)`), never
  halt the panel/touch/USB or touch shell state — wake is a clean
  `DISPLAY_POWER_ON` + header notification. `shell_power_idle_tick()` runs on the LVGL task
  (the header-refresh timer) and scans `lv_indev_get_next()` for a pressed touch to wake.
- Every user input MUST reset the idle clock via `shell_power_notify_activity()`: the UART
  reader routes through the `shell_command_ops_t.pm_notify_activity` hook (NULL-checked), USB
  keyboard/mouse through main.c, and command dispatch through the top of
  `shell_execute_command_core()`. Guard the idle state (timeout, last-activity timestamp,
  off-by-idle flag) with a `portMUX` critical section; it is touched from several tasks.
- Sleep wake is assembled per board by `shell_power_arm_light_wake()` /
  `shell_power_arm_deep_wake()` in `power_commands.c`; never add a second arming path.
  - **Light sleep** wakes from ANY IO (`gpio_wakeup_enable` + `esp_sleep_enable_gpio_wakeup`),
    so it arms: the user GPIO `P4_CONFIG_POWER_WAKE_GPIO` (level `P4_CONFIG_POWER_WAKE_LEVEL`),
    the **touch** interrupt when the fitted panel wires one (`P4_CONFIG_POWER_WAKE_TOUCH`), and
    the **Tab5Keyboard** interrupt `BOARD_CFG_TAB5KBD_INT_GPIO` (`P4_CONFIG_POWER_WAKE_KEYBOARD`).
    All armed pins are disabled after wake; pin *configuration* is never reset (the touch
    interrupt is owned by its panel driver — resetting it breaks touch).
  - **Touch wake is revision-dependent, not board-dependent.** Read the live pin from
    `display_get_touch_int_gpio()` (the panel driver's `config.int_gpio_num`), never the
    compile-time `BOARD_CFG_LCD_TOUCH_INT_GPIO`: the M5Stack Tab5 keeps GPIO23 as the ST7123/ST7121
    TDDI interrupt, but the BSP drives GPIO23 as a strapped output and reports NC on ILI9881C+GT911
    units. The JC1060P470 reference wires no touch interrupt. Report honestly per revision.
  - **Deep sleep** wakes only from an RTC IO (ESP32-P4: GPIO0..GPIO15). `deepsleep` arms the user
    GPIO via `esp_deep_sleep_enable_gpio_wakeup()` only when `shell_power_deep_wake_gpio_eligible()`
    passes, and says so honestly when it does not. The touch and keyboard interrupts are outside
    the RTC domain and can never wake deep sleep.
  - There is no RTC-alarm wake: the RX8130CE `INT` pin is not routed on the Tab5 (no INT macro in
    `board_config.h`, no INT row in `schematics.md`) and `clock_rtc.c` is time-only. Do not plan
    around it without hardware proof of routing.
  - `power idle` (backlight-only) is still the right tool for an always-on, any-input-wake screen.

### Clock Rules
- The clock component (`components/clock/`) owns ALL time/SNTP behaviour: the
  C-library clock, timezone, SNTP client, AND the `date`, `time`, `timezone`,
  and `sntp`/`ntpsync` command bodies (`clock_commands.c`). Never implement a
  time command in `command.c` — dispatch there only.
- The clock component is a LEAF (shell -> clock). Its commands must NOT call
  shell helpers directly; they render through `clock_host_ops_t`
  (`clock_register_host_ops()`), registered by `command_init()` with wrappers
  that map onto `shell_print_*` / `shell_record_*` / `shell_text_equals_ignore_case`.
  Pass clock-supplied text to the wrappers as a `%s` argument so a literal
  `%`/`@` stays data. NULL-check every op before use.
- SNTP server hostname is `P4_CONFIG_NTP_SERVER`; the timezone buffer size is
  `P4_CONFIG_TIMEZONE_BYTES`. `time_start_sntp()` is intended to run once lwIP
  is ready; `sntp sync` calls `time_force_resync()` for an immediate exchange.
- The header-clock format is owned by the clock component too: use
  `time_format_hm()` (writes `--:--` until the clock is set) and its pure,
  unit-tested `clock_format_hm_snapshot()`. `time_is_set()` is the single
  "clock is valid" test — true after SNTP OR a manual `date`/`time` set, not
  only after SNTP. Never format a clock string or test the epoch at a call site.
- The timezone is AUTO-DETECTED from the network, never hardcoded: the command
  layer's `timesync` task calls `networking_time_detect()` (components/networking
  owns ALL HTTP) then `time_set_utc_offset(seconds, label)`, and starts SNTP.
  `command_time_auto_sync()` (a `shell_command_ops_t` hook) only kicks that task
  off when Wi-Fi associates; it is cheap and idempotent. The blocking HTTP probe
  MUST NOT run on the LVGL task. Detection re-runs every
  `P4_CONFIG_TIMEZONE_RESYNC_SECS` so DST/travel stays correct, and never runs
  while `c6ota_is_busy()`. Add new zones via the offset path, not a table.

### Keyboard Manager Rules
- External input: `keyboard_set_external_input()` hides the on-screen keyboard whenever
  ANY physical keyboard is present. The shell drives it from the
  `physical_keyboard_present` op, which is USB HID **OR** a connected Bluetooth HID
  keyboard **OR** the M5Stack Tab5 keyboard (`tab5kbd_is_ready()`). Do not special-case
  USB only.
- ALL keyboard operations MUST go through `components/keyboard/` — never call LVGL keyboard APIs directly from main.c
- `keyboard_init()` MUST be called after `display_init()` and from the LVGL task context
- Keyboard visibility changes trigger automatic UI reflow via the window manager callback
- When keyboard is hidden, the transcript area expands to fill the freed space
- Keyboard height is configurable via `P4_CONFIG_KEYBOARD_*` macros
- Keyboard modes (`text_lower`, `text_upper`, `number`, `symbols`, `nav`, `nav2`)
  are managed by the keyboard component. `keyboard_mode_name()` /
  `keyboard_mode_parse()` are the stable registry, and `keyboard_set_mode()`
  takes the LVGL port lock itself so the worker task may call it. The
  `keyboard mode [page]` command exposes both.
- `keyboard_register_event_callback()` MUST leave exactly ONE handler on the
  widget: `lv_obj_remove_event_cb(widget, NULL)` is a NO-OP in LVGL (it only
  removes callbacks whose cb pointer equals NULL), so the LVGL default keyboard
  handler survives and double-processes every button. Registration removes every
  callback descriptor explicitly (see `keyboard_remove_all_callbacks`) and logs
  the post-registration count via `keyboard_event_callback_count()`; a count
  other than one is a double-input bug.
- The shell routes every OSK button through `keyboard_osk_accept(btn_id)` before
  acting on it; the dedup guard drops a re-fire of the same button within
  `P4_CONFIG_OSK_DEBOUNCE_MS`. Never bypass it.
- `keyboard_bind_textarea(NULL)` must be called to hand the OSK to a modal
  surface; it clears the LVGL widget binding so no stray handler can type into a
  hidden textarea. `keyboard_is_textarea_bound()` lets callers assert the state.
- Shell transcript/input-line LVGL callbacks MUST no-op while the editor is open
  (`windows_editor_mode_active()`), so the shared surface is never re-bound or
  keyboard-summoned underneath the editor.
- The editor MUST be fully usable from the touch keyboard and MUST open on the
  Nav page: two navigation pages (KEYBOARD_MODE_NAV -> LVGL USER_1,
  KEYBOARD_MODE_NAV2 -> LVGL USER_2) cover every editor command (nav: arrows,
  Tab, Ins, Del, Home/End, PgUp/PgDn, Find, Next, Rep, All, Case, Goto, Undo,
  Redo, Save, SaveAs, Quit, Prev, Open, Comment, Match, Wrap, Reload; edit:
  Copy, Cut, Paste, SelAll, WdL/WdR, DocH/DocE, DelLn, DelE). Mode buttons
  `Nav`/`Nav1`/`Nav2` switch pages in main.c's keyboard callback; `abc` returns
  to letters. Both `editor_view_open()` and `editor_view_close()` set the page
  (Nav on open, letters on close), and text prompts switch to letters /
  restore Nav on commit or cancel. When adding a new editor feature, a touch
  button MUST be added to one of these pages (or a new one), and the label MUST
  go through the pure `editor_osk_key_from_label()` table in `editor_view.c`
  (the single mapping shared by the handler and the unit test).
- **Situational capability keys.** Some OSK keys are only meaningful in certain
  contexts; they MUST be greyed out (disabled) where useless, never left looking
  active. `components/keyboard/` owns a capability bitmask
  (`keyboard_capability_t`, currently `KEYBOARD_CAP_NAV` for the symbols/edit
  page `Nav` key). Availability is `context callback OR reference-counted
  requests`: `keyboard_register_capabilities_callback()` supplies the
  shell-owned context (main returns `editor_view_is_open() ? KEYBOARD_CAP_NAV :
  0`), and any modal/batch app requests one via
  `keyboard_request_capability(KEYBOARD_CAP_NAV, on|off)` — exposed to batch as
  `keyboard nav on|off` (command_ui.c). `keyboard_apply_capabilities_locked()`
  re-runs on every `keyboard_apply_mode()`/`keyboard_show()` (a mode change
  reinstalls the page's ctrl map, so per-button ctrl must be re-applied) and
  sets/clears `LV_BUTTONMATRIX_CTRL_DISABLED` on every capability-governed key.
  LVGL ignores clicks on disabled buttons; the disabled look is the
  `LV_PART_ITEMS|LV_STATE_DISABLED` style (muted text, `LV_OPA_30` bg) set in
  keyboard_init/refresh_theme. Never hardwire a capability to one consumer:
  keep `keyboard_button_required_capability()` as the pure, unit-tested
  label→capability map. `ui state` reports `nav=on|off|na` for tests.
- Keep context predicates cheap and LVGL-free: the capabilities callback runs
  with the LVGL lock held (from `keyboard_apply_mode`) and must only read state.

### Editor Rules (components/editor)
- The `edit` command lives in `components/editor/`: the byte-preserving document
  model plus the LVGL surface and the worker-task session. Since v0.33.0 it runs
  on the shared modal runtime in `components/modal/`; `command.c` only dispatches
  and maps the errorlevel.
- **Everything large is PSRAM-backed.** Line text, the line array, undo
  snapshots, the view's width/wrap caches, span scratch, and preview buffers go
  through `editor_mem_alloc/realloc/free` (PSRAM first, internal fallback). Do
  not use raw `malloc` for per-document buffers.
- **Never hand a PSRAM pointer to `fread`/`fwrite`.** PSRAM is not
  `MALLOC_CAP_DMA` on this P4 build, so `editor_doc_load`/`editor_doc_save`
  stream through a small internal `MALLOC_CAP_DMA` bounce buffer
  (`editor_dma_alloc`, `EDITOR_SD_CHUNK_BYTES`). Load carries a trailing `\r`
  across chunk boundaries so CRLF detection is chunk-exact.
- **Rendering is windowed.** Only `P4_CONFIG_EDITOR_RENDER_ROWS` (256) rows are
  materialized as spans; a full-height invisible `spacer` child holds the scroll
  range, and `editor_render_follow_cursor`/`editor_scroll_event_cb` move the
  window. Overlays stay in document coordinates. Keep the window small: the span
  group is rebuilt on every edit, and a whole-document rebuild is quadratic in
  row count and trips the LVGL task watchdog (verified panic). Wrapping renders
  the full document (row pitch changes) and is a per-session toggle.
- **Undo is byte-budgeted.** `P4_CONFIG_EDITOR_UNDO_MAX_BYTES` evicts the oldest
  snapshots; above `P4_CONFIG_EDITOR_UNDO_MAX_SNAPSHOT_BYTES` undo is disabled
  for the session so each edit does not serialize the whole document. Snapshots
  store the serialized document length for accounting.
- `P4_CONFIG_EDITOR_MAX_BYTES` (1 MB) and `P4_CONFIG_EDITOR_MAX_LINES` (65536)
  are the load caps; the unit test that exercises the line cap must build it
  with one multi-line insert, not a per-Enter loop.
- Document mutators run on the LVGL task; SD load/save runs on the command
  worker inside a guarded `shell_sd_begin`/`shell_sd_end` session. A failed
  save MUST remove its partial destination.
- The editor renders through a DEDICATED span group inside the transcript
  container (not the shell's span group, which is hidden for the session and
  restored on close). Long lines are clipped in FIXED span mode, never
  wrapped; the per-row width table keeps the cursor and touch mapping aligned
  with the rendered rows.
- The line-number gutter is a render-only prefix run (via the pure
  `editor_format_line_number()` helper) — NEVER part of the document. The
  cursor x, selection overlay x, and touch x-mapping MUST all be offset by the
  same `editor_gutter_width()`, or the caret/tap/select will drift from the
  text. The current-line highlight is a background bar moved behind the text
  (`lv_obj_move_to_index(..., 0)`).
- Serial console verbs: `\q` quit, `\s` save, `\f` find, `\g` go-to-line,
  `\o` save-as, `\open` open another file, `\u` undo, `\r` redo,
  `\all` replace-all, `\c` case, `\b` match-jump, `\co` comment, `\w` wrap,
  `\focus` focus/typewriter, `\spell` spellcheck, `\spell-add [word]`,
  `\spell-forget <word>`, `\spell-ignore [word]`, `\spell-list`, `\l` reload,
  `\p` preview, `\a` select-all; any other serial line
  is typed text + Enter. Keep this set documented in command.md/editor.md.
- Spellcheck has ONE API surface (`editor_spell.h`): the base wordlist, the
  user overlay (`spell_user_*`), and the session ignore list
  (`spell_ignore*`). Lookups consult ignore, then overlay, then base; the base
  index is never rebuilt for user words. All overlay file I/O runs on the
  worker (via `EDITOR_EVENT_SPELL`); the LVGL/UART tasks only fill the control
  block. Never add a second wordlist parser — share the line-split/lower
  helper — and never drive expander/GPIO pins from spell code.
- Editor saves are atomic (temp file + rename via `storage_replace_file()`,
  `.bak` kept, no partial ever lands); the old direct-overwrite path is gone.
  Autosave spills dirty buffers to `sd:/tmp/edit/` on
  `P4_CONFIG_EDITOR_AUTOSAVE_SECS` (0 disables) through the service tick —
  never a new timer/task — and `recover` lists/restores/discards crash files.
  A successful save deletes its crash file. Crash files are exempt from
  `storage_temp_cleanup()`.
- All editor tunables live in `P4_CONFIG_EDITOR_*` (documented in
  p4minishell_config.yaml). New syntax modes extend `editor_syntax_t`,
  `editor_doc_pick_syntax()`, and the lexer — never special-case file
  extensions in the view.
- Writerdeck additions (v1.2.0): `EDITOR_KEY_FOCUS_TOGGLE` (focus/typewriter,
  header+OSK hidden via `windows_set_editor_focus()` — never a full UI
  rebuild), `EDITOR_KEY_SPELL_TOGGLE` (underlines from
  `editor_spell_*`). The spellcheck wordlist is loaded on the WORKER at
  session open, never on the LVGL task, and read through an internal
  `MALLOC_CAP_DMA` bounce buffer (PSRAM is not DMA-capable). `edit` also
  accepts `/focus` and `/template <name>` via `editor_session_run_opts()`.
- The status-bar prompt system (Find / Replace / Go-to-Line / Save-As / Open /
  quit confirmation) is the DOS EDIT search surface. Keep prompt strings in
  the status bar, never in the document.
- File > Open swaps the document contents in place on the worker
  (`editor_doc_replace_contents`) so the view only rebuilds; the open path is
  resolved with `shell_fs_resolve_path` and a missing path opens an empty
  buffer bound to it (`editor_file_missing`). A dirty buffer is guarded by the
  `Open without saving? (Y/N)` confirm first. A stale Save-As target MUST NOT
  follow into the newly opened file.
- Editing an existing file that cannot be loaded is a hard error (refuse with
  a message) — never open an empty buffer over an existing file.
- Rotation while a session is open MUST close the editor view and wake the
  worker (main.c `shell_build_ui()` does this) rather than leaving dangling
  LVGL widgets.
- Keyboard mode switching (`abc`/`ABC`/`1#`/`Nav`) is owned by the single
  keyboard `LV_EVENT_VALUE_CHANGED` handler in main.c; the LVGL default
  handler is replaced by that callback, so all button routing (shell input
  line or editor) lives there.
- The editor unit tests (`test/main/test_editor.c`) cover the pure document
  model and the batch lexer only; the LVGL surface and session are
  hardware-bound and are verified on the board.

### Touch Automation Rules (components/uitest + command/ui_commands.c)
- `components/uitest/` owns a second LVGL pointer indev (`ui_test.c`) whose
  read callback reports a scripted point/press state. `ui tap/press/move/
  release/longpress/swipe` block until the script finishes (EventGroup), so
  they are deterministic and batch-safe. The 5 ms script timer also calls
  `lv_indev_read()` so a short tap is not lost between the indev's own samples.
- The `ui` verbs live in `components/command/ui_commands.c`; `command.c`
  dispatches them, the help table (via the completion provider) completes them,
  and `s_shell_help_entries[]` documents them. `command_modal_console_command()`
  claims `ui …` on the console-reader task while a modal blocks the worker.
- `ui targets` walks the active screen for visible `CLICKABLE` widgets and
  expands buttonmatrices into `kbd:<label>` rows. The **name is printed last**
  so names with spaces (list rows) parse. Button areas from
  `lv_buttonmatrix_get_button_area()` are object-local: add the widget's
  `lv_obj_get_coords()` origin for absolute coordinates.
- Keep long `ui` output OFF the LVGL transcript (`ui_out_raw` → serial):
  flooding the transcript starves the LVGL port lock and makes `ui targets`
  return "not ready". `ui target <id>` activates a widget directly (modal
  panels sit in the auto-scrolling transcript where coordinate taps are racy);
  `ui tap` is the raw-coordinate path.
- The LVGL button-area getter is a managed patch (tracked in
  `tools/managed_patches.patch`); re-apply with the existing script after an
  `idf.py update-dependencies`.
- Transcript links are NOT widgets, so `ui targets` never sees them: `ui links`
  enumerates shell link/anchor regions instead, and `ui link <n>` is their
  semantic activation (same `shell_link_fire()` as a tap — the `ui target`
  pattern for the auto-scrolling transcript). `usb mouse move` takes NATIVE
  panel pixels (the HID parser space); `ui tap` takes display pixels. Read
  natives from sysinfo's `native W x H`, never from the logical display size.
- OSC 8 is metadata, never text: `ansi_skip_osc()` (components/ansi/ansi.c)
  drops `ESC ] ... (BEL|ST)` in all three parsers, so UART mirrors, plain
  buffers, redirect captures, and the harness strip (`tools/p4test/session.py`
  `ANSI_RE`/`ANSI_STR_RE`) only ever see the label. Emit OSC 8 only through
  `shell_transcript_append_link()`; never hand-roll escapes in verbs.
- Link hit-testing is approximate by design (terminal font metrics over a
  wrapping/trimming spangroup): misses fall through to prompt focus, hits only
  arm a preview naming the exact target. The 32-slot region table is shared
  with `anchor` and best-effort past 32 (style still renders). `link list` /
  `ui links` show the live dense indices; never assert a fixed index across
  unrelated output — `cls` first in suites.
- `edit` cannot execute commands (no worker path from the modal session): link
  integration there is Open-prefill via `editor_link_under_cursor()`
  (markdown URL, else bare URL/path token needing `/`, `\`, or `:`), falling
  back to the current path. `launch /list` stays link-free (machine format);
  only the human `launch` menu links names.

### Window Manager Rules
- ALL LVGL screen layout MUST go through `components/windows/` — never create screen-level widgets directly in main.c
- `windows_init()` MUST be called after `display_init()` and from the LVGL task context (inside `bsp_display_lock`)
- `windows_deinit()` MUST be called before rebuilding the UI after rotation changes
- Window objects MUST be accessed via `windows_get_*()` accessors, never stored as static variables in main.c
- All window region dimensions MUST use config macros (`P4_CONFIG_WINDOW_*`), never hardcoded
- Colors MUST be accessed through `windows_get_color()` with semantic names, never raw hex values
- The window manager delegates header rendering to `components/header/` via `header_init()`/`header_deinit()`
- The window manager queries display resolution from `components/display/` via `display_get_width()`/`display_get_height()`
- The modal editor surface IS the transcript container and MUST stay VISIBLE in
  editor mode: LVGL flex skips `LV_OBJ_FLAG_HIDDEN` children, so hiding it
  collapses the editor area to ~one line and drags the keyboard up under it.
  The editor hides the shell span group inside the container instead.
- The editor surface height MUST always equal `windows_get_rect(WINDOW_REGION_TRANSCRIPT).height`
  via `windows_refresh_editor_surface()` (called on entry and keyboard
  show/hide); `windows_editor_surface_height_ok()` and
  `windows_debug_editor_layout()` guard against a collapse.

### TUI Rules (v0.38.1 - 100x30 grid in the live transcript rect, `components/tui/`, font 384 glyphs, `draw`/`gfx`, fullscreen, screenshot)

- The TUI logical grid is `P4_CONFIG_TUI_COLS`×`P4_CONFIG_TUI_ROWS` (`100×30` `p4minishell_config.h`, DOS parity) — a heap cell buffer (`tui_cell_t utf8[4]` `components/tui/tui.h`, `tui_cell_set` `components/tui/tui.c`) with fg/bg/attribute per cell. It is CLAMPED to the logical grid, never to pixels; the pixel rect is the live transcript region `1024x510` (`tui status`) via `windows_enter_tui_mode()` / `windows_refresh_tui_surface()` / `windows_notify_keyboard_visibility` (`components/windows/windows.c`). That rect follows rotation and on-screen-keyboard visibility — `P4_CONFIG_TUI_*` maps to it, not to a fixed screen size. `utf8[4]` is REQUIRED (3-byte box UTF-8 `SH_BOX_*` + NUL); `utf8[2]` truncated box draws.
- Font: extended `unscii_16` in-place (`managed_components/lvgl__lvgl/src/font/lv_font_unscii_16.c`, 384 glyphs U+2500-U+257F + U+2600-U+26FF, cmaps 3, no duplication, `sdkconfig.defaults` `CONFIG_LV_FONT_UNSCII_16=y`) via `windows_get_terminal_font()` for `s_tui_label` (`lv_label_set_recolor true`). `SH_BOX_*` UTF-8 sequences are the ONLY box source.
- Drawing primitives MUST honor style and title via `tui_cell_set`: `tui_draw_box` (`components/tui/tui.c`) selects `SH_BOX_TL`/`H`/`V` vs `TL2`/`H2`/`V2` vs `TLR`/`TRR`/`BLR`/`BRR` per `single`/`double`/`rounded` and centers title with spaces; `tui_draw_line` (`components/tui/tui.c`) selects `SH_BOX_H`/`V` vs `H2`/`V2` vs `HL`/`VL` per `single`/`double`/`heavy`; `tui_flush` (`components/tui/tui.c`) coalesces by fg and emits `#RRGGBB ` per run via `ansi_get_palette_color` PowerShell palette (no duplicate palette) into `s_tui_label`. Default fg 16 emits no tag.
- Fullscreen: `draw fullscreen on|off` (global) + `tui fullscreen on|off` (per-app) both route to `tui_enter_fullscreen`/`tui_exit_fullscreen` (`components/tui/tui.c`) which call `windows_set_fullscreen`/`header_set_visible` (`components/windows/windows.c`) — header hidden completely when fullscreen, kept visible by default. Dynamic keyboard scaling via `windows_notify_keyboard_visibility` MUST be kept; `tui_refresh_surface` (`components/tui/tui.c`) on rotation/keyboard. `tui status` reports the live rect and resolved grid (100x30 on landscape) + fullscreen + font.
- Prompt: all inputs MUST honor `shell_prompt_render_plain()` (`components/shell/shell.c`): `main/main.c` input line echo `SHELL_PROMPT` → `shell_prompt_render_plain()`, `components/modal/modal_surf.c` `ask` placeholder `shell_prompt_render_plain()` + `keyboard_bind_textarea`, shell echo situational `SH_PROMPT` color.
- Screenshot debug loop (`grab_screenshot.py --port COM11 --out out.png --crop-transcript` + `capture_tui.py`) crops to transcript rect for pixel-perfect verification; use it during hardware bug hunting.
- The cell buffer is heap-allocated (PSRAM `MALLOC_CAP_SPIRAM`); every `draw`/`locate`/`color` call clamps to `100×30` and `tui_flush` diffs into LVGL recolor runs. CSI sequences are handled by `components/ansi/ansi.c` (`ansi_process_text` / `ansi_vformat`), so SGR codes in batch `draw`/`color`/`ansi` share one parser. Alt-screen `ESC[?1049h/l` save/restore (`tui_alt_enter`/`tui_alt_leave` `components/tui/tui.c`) is unconditional. `draw` auto-enters TUI (`tui_init` `components/tui/tui.c`) when no TUI/modal surface is active.
- The serial mirror in `tui_flush` is the ONE way TUI content reaches the UART console (`tui mirror on|off`, `P4_CONFIG_TUI_SERIAL_MIRROR`, default on). It reuses the live cell grid and the one DOS palette, rewrites only dirty rows with cursor addressing, and MUST stay silent while `shell_uart_console_rx_is_suspended()` (a binary `send`/`receive`/`screenshot` owns the stream). Never add a second TUI-to-text renderer.
- New full-screen TUI surfaces MUST be `modal_surface_t` descriptors on the shared modal runtime (`components/modal/modal_surf.c`), never a private loop. They MUST accept `/t:secs` (auto-cancel via FreeRTOS one-shot timer firing `MODAL_EVENT_CLOSE_REQUEST`) and `/v:NAME` (store result variable; dialog/list/ask/browse all do), and MUST be routed through the generic `shell_command_ops_t.modal_*` hooks. `dialog`/`list`/`ask` dispatcher was missing from `command.c` — now wired; `browse`/`view`/`hexview` were `return -1` stubs — now restored on the same runtime. Companion testing (incl. `SVC.BAT`/`AGENDA.BAT`) is hardware-verified: deep 8/8. Window stack via nested `tui_draw_box` with title is the essential feature.

### TUI Workspace Rules (v1.4.0 - panes / widgets / HUD / events, `components/tui/tui_pane.{h,c}`)

- The workspace layer sits on the 100x30 TUI grid. All state is **fixed-capacity** (no dynamic allocation): panes (`P4_CONFIG_WS_PANE_MAX` 8), widgets (`P4_CONFIG_WS_WIDGET_MAX` 16), HUD cells (`P4_CONFIG_WS_HUD_MAX` 8), events (`P4_CONFIG_WS_EVENT_MAX` 16), key bindings (`P4_CONFIG_WS_KEY_BIND_MAX` 16), touch hotspots (`P4_CONFIG_WS_TAP_MAX` 16). Bulk tables live in BSS/PSRAM, never heap.
- **Layering: leaf inside `components/tui/`** - REQUIRES `shell`, `windows`, `ansi`, `display`, `gfx`, `p4heap`, `freertos`. The command layer resolves environment variables and passes concrete display strings/values into the workspace layer. The workspace layer NEVER calls `shell_env_get` / `shell_execute_command` directly (those live above it in the stack).
- Rendering writes through the existing `tui_draw_box` / `tui_print_at` / `tui_draw_bar` primitives into the cell buffer, then `tui_flush()` pushes to LVGL. `draw /flip` is the compositing entry point: flush + workspace re-render + flush.
- **Pane stack**: named panes with geometry, scrollback (ring buffer per pane), title, visibility, and focus. `pane /add` / `split` / `focus` / `cycle` / `hide` / `close` / `list`. The focus ring highlights the focused pane (bright cells on the top border). Coordinates are 1-based on the 100x30 grid.
- **Widget layer**: declarative records (type, geometry, label, binding). Types: `panel`, `text`, `gauge`, `button`, `list`. `wig /panel` / `text` / `gauge` / `button` / `list` / `clear` / `render`. The name `wig` avoids collision with the existing `ui` touch-automation verb (no-duplication rule).
- **HUD region**: status cells rendered in row 1 with diff-based redraw (only changed cells flushed via `last_rendered` tracking). `hud /add` / `refresh` / `flash` / `del`. `theme /hud fg COLOR bg COLOR` sets the band palette.
- **Event multiplexer**: typed events (key, tap, timer, serial, resize) queue for batch scripts. `event /wait MS` blocks with a FreeRTOS binary semaphore; `event /type` / `field` / `dispatch` / `post` / `clear` / `count` inspect and manage. `while` + `event /wait` replaces polling. Events posted from the command layer; the workspace layer never calls `shell_execute_command`.
- **Key bindings**: `key /bind KEY LABEL` maps key names (F1..F12, CTRL+R) to batch labels. `key /inject` pushes synthetic input via `shell_input_line_set_text()`. Input modes: line (default), raw, passthrough.
- **Touch hotspots**: `tap /on X Y W H LABEL` registers rect-to-label mappings. Overlaps resolve to the most recently added (topmost). Hit-testing is `tui_tap_hit(x, y)`.
- **Config**: 17 `P4_CONFIG_WS_*` macros in `p4minishell_config.h` + `.yaml` (workspace section). All capacities are compile-time.
- **Tests**: 15 new unit tests in `test/main/test_tui.c` covering pane add/close/duplicate/focus/cycle/hide/split/append, widget add/remove/types, HUD add/remove/refresh, event post/get/wait/clear, key bind/unbind/mode, tap add/hit/clear, workspace reset.

### Modal Layer Rules (v1.4.0 - mode frames / chords / dialogs / scopes / macros, `components/tui/tui_modal.{h,c}`)

- The modal layer sits on the TUI workspace. All state is **fixed-capacity** (no dynamic allocation): mode stack (`P4_CONFIG_MODAL_MAX_FRAMES` 8), keymaps (`P4_CONFIG_MODAL_MAX_MAPS` 8), bindings per map (`P4_CONFIG_MODAL_MAX_BINDINGS` 32), named commands (`P4_CONFIG_MODAL_MAX_CMDS` 32), scope bags (`P4_CONFIG_MODAL_MAX_SCOPES` 8), guards (`P4_CONFIG_MODAL_MAX_GUARDS` 8), macros (`P4_CONFIG_MODAL_MAX_MACROS` 8), dialogs (`P4_CONFIG_MODAL_MAX_DIALOGS` 4). Bulk tables live in BSS/PSRAM.
- **Layering: leaf inside `components/tui/`** - REQUIRES `shell`, `windows`, `ansi`, `display`, `freertos`. Label execution and env access are routed through callbacks registered by the command layer (`modal_layer_init()`). The modal core NEVER calls `shell_execute_command` / `shell_env_get` / `shell_env_set` directly.
- **Mode stack**: typed frames (`normal`, `insert`, `dialog`, `palette`, `macro`) with name, type, keymap reference. `mode /push` creates a frame; `mode /pop` runs the leave guard then pops; `mode /switch` pops to a named frame or pushes it. Guard veto (non-zero errorlevel) cancels the pop.
- **Keymaps**: named chord maps with multi-stroke resolution. `mbind /map NAME CHORD LABEL` binds space-separated chords (`gg`, `leader f`). Longest-match-wins with a timeout (`P4_CONFIG_MODAL_CHORD_TIMEOUT_MS`). Leader key is a named prefix (`P4_CONFIG_MODAL_LEADER_KEY` default `,`).
- **Chord buffer**: pending strokes accumulate with a timeout. `modal_chord_push()` returns true on complete match, false on partial, clears on no match. Inheritance falls back to parent mode's map.
- **Named commands**: `mcmd /def NAME LABEL` creates a dispatch target. `mcmd /run` executes the label via the registered callback. Commands unify bind/palette/macro targets.
- **Scope bags**: `scope /save MODE VAR...` snapshots env vars; `scope /restore` writes them back. Used for mode-scoped state (cursor position, selection, etc.).
- **Guards**: `guard /on enter|leave TYPE LABEL` registers transition hooks. `guard /off` clears them. Non-zero errorlevel from a guard cancels the transition.
- **Dialogs**: nested blocking frames that return a value. `mdialog /confirm` / `/input` push a dialog frame; result is set by the verb layer; `mdialog /result` reads it. The `m` prefix avoids collision with the existing `dialog` modal surface.
- **Macros**: `mmacro /record NAME` starts capturing events; `mmacro /stop` ends it; `mmacro /replay NAME N` replays through the same execution path. Events stored in fixed-size arrays.
- **Config**: 18 `P4_CONFIG_MODAL_*` macros in `p4minishell_config.h` + `.yaml` (modal section). All capacities are compile-time.
- **Tests**: 12 new unit tests in `test/main/test_tui.c` covering mode push/pop/switch, bindings, chords, commands, scopes, guards, dialogs, macros, and repeat. — not a second window manager.

### Display and Touch
- Display init MUST use `display_init()` (which wraps `bsp_display_start_with_config()` with BOARD_CFG_* values)
- ALL display operations MUST go through `components/display/` public API — never call BSP display functions directly from main.c
- Touch init MUST use the managed GT911 driver through BSP (handled internally by display manager)
- Never replace the BSP display/touch path with raw driver calls
- After `display_set_rotation()`, the display manager schedules a UI rebuild via the registered callback
- `shell_build_ui()` MUST call `header_deinit()` before `lv_obj_clean()` for clean header re-init
- Touch rotation mapping is handled automatically by the display manager on rotation change
- Keyboard height scales dynamically (~35% of vertical resolution, clamped 180-280px)
- Input row height scales dynamically (~8% of vertical resolution, clamped 40-56px)
- Header height is rotation-aware (uses correct resolution axis for 90/270)
- Display state variables (rotation, brightness, power) are owned by the display manager and accessed through its public API
- `display_register_ui_rebuild_callback()` MUST be called after `display_init()` to register the shell's UI rebuild function
- The display manager's `display_info_t` struct is the canonical source for sysinfo display diagnostics

### Wi-Fi Rules
- ALL ESP-Hosted, esp_wifi_remote, esp_netif, NimBLE, lwIP-connectivity (ping/DNS), and
  esp_http_client/mbedTLS/TLS calls MUST live inside `components/networking/`. The only
  sanctioned exceptions are `components/c6ota/`, which drives `esp_hosted_slave_ota_*` and its
  own esp_http_client download because co-processor update is its purpose.
- The persistent known-network list (`wifi_known.c` / `wifi_known.h`) belongs to
  `components/networking/`. ALL its SD I/O goes through the guarded storage session API
  (`shell_sd_begin` / `shell_sd_end`) and must tolerate failure at every step: no card,
  missing/corrupt file, read-only or full disk → empty list, no crash, no freeze, no infinite
  retry. The file (`P4_CONFIG_WIFI_KNOWN_FILE`, default `sd:/WIFI.KNOWN`) is written
  atomically (temp + rename) with the storage free-space pre-check and partial-file cleanup;
  FATFS `f_rename` refuses to overwrite, so remove the target and retry before giving up.
  Passwords are stored in the file but NEVER printed to transcript, history, debug log, or
  UART. Keep large buffers off the command-worker / event-task stacks (a ~2 KB array in the
  loader overflowed the 8192-byte worker stack).
- Boot auto-connect runs in the background task after the STA runtime is up, only when
  `WIFI_AUTOCONNECT=ON` (the CONFIG.SYS master switch): load the known list, scan, connect to
  the best visible known network (preferred / highest priority / strongest RSSI), then fall
  back to the classic single-credential path (sdkconfig default or CONFIG.SYS target). The
  chosen target feeds the existing watchdog so retries stay bounded.
- `WIFI_SSID=` + `WIFI_PASSWORD=` in CONFIG.SYS must assemble the pair: the boot-credential
  setter preserves the other field when one argument is empty and seeds the known list when a
  target is configured. Do not break the existing directives.
- `ping` and `dns`/`nslookup` are implemented in `components/networking/networking.c` over the
  lwIP `esp_ping` session and `getaddrinfo`; `components/command/command.c` only dispatches
  them and maps the returned `esp_err_t` onto ERRORLEVEL (0 success, 1 failure, 2 usage). They
  MUST set errorlevel and MUST stay redirectable/pipable like every other command. The ping
  worker-side wait is always bounded by `count * (timeout + interval) + margin`.
- `httpget` / `wget` is implemented as `networking_http_get()` in
  `components/networking/networking.c` over the same `esp_http_client` stack c6ota uses. The
  command layer only dispatches and writes the returned body to SD through the storage write
  path (free-space precheck, partial-destination cleanup). It MUST set ERRORLEVEL (0 = HTTP
  2xx, 1 = failure, 2 = usage), MUST be redirectable/pipable, MUST require an active
  connection (clear DOS-style error when disconnected), MUST buffer the body in PSRAM capped by
  `P4_CONFIG_HTTP_MAX_BODY_BYTES`, and MUST be timeout-bounded so the worker task never hangs.
  Never call `esp_http_client` / mbedTLS / socket APIs from shell/, command/, batch/, or main/.
- When another layer needs networking state, add a status accessor to `networking.h`.
  Never call `esp_wifi_*` from `shell/`, `command/`, `storage/`, `batch/`, or `main/`.
- The ESP-Hosted `esp_wifi_sta_get_ap_info` RPC on this board returns only
  SSID/BSSID/channel/authmode — **RSSI and the PHY flags are dropped**. RSSI and
  PHY therefore come from the associated AP's *scan record*: every scan path
  caches it (`networking_wifi_ap_cache_from_scan`), `wifi status` refreshes it
  with a one-shot scan when cold (`networking_wifi_ap_cache_refresh`), and
  `networking_wifi_get_rssi()` (header telemetry) reads the cache only and
  returns false (header "unknown") rather than a false 0. Never add a periodic
  scan on the header/telemetry task.
- The background Wi-Fi task MUST NOT re-run the boot auto-connect while the
  station is already associated (`!s_wifi_connected`): the auto-connect scan
  tears the live link down, which made `wifi diag`/`wifi status` reconnect (P2).
- HTTPS needs `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`: internal RAM is ~16 KB
  short of a TLS record buffer once the UI/network stacks are up, so the
  default internal allocator fails `mbedtls_ssl_setup` with
  `MBEDTLS_ERR_SSL_ALLOC_FAILED` (-0x7F00) (P3).
- `CONFIG_LWIP_MAX_SOCKETS` may be 12 but **not 16** on this build: 16 makes the
  28 KiB command-worker task creation fail at boot ("Failed to create command
  worker task") because internal RAM is tight (P13).
- Only the official path is permitted: `espressif/esp_hosted` + `espressif/esp_wifi_remote`.
  Never introduce custom RPC, an alternative transport, or a re-implemented control plane.
- The initialization order in `networking_wifi_start_runtime()` is load-bearing and MUST
  be preserved: hosted init -> connect to slave -> version gate -> NVS -> netif ->
  event loop -> default STA netif -> esp_wifi_init -> handlers -> STA mode -> start.
  Transport before NVS matters: a dead C6 must report as a transport fault, not as a
  confusing Wi-Fi init error later.
- STA is the default runtime: the code calls `esp_wifi_set_mode(WIFI_MODE_STA)` for ordinary
  operation. SoftAP is compiled in (`CONFIG_ESP_WIFI_SOFTAP_SUPPORT=y` and
  `CONFIG_WIFI_RMT_SOFTAP_SUPPORT=y`) and enabled only by the opt-in captive-portal
  (`wifi setup on`) and board-to-board-chat (`chat host on`) flows, which switch to APSTA
  with a TX-power cap. Both symbols are required — esp_wifi_remote mirrors the Wi-Fi Kconfig
  under its own `WIFI_RMT_` prefix, and on the hosted path that mirror is authoritative.
- Wi-Fi startup MUST follow sdkconfig only
- Auto-start in background task on normal boot
- Restore after successful c6ota
- ESP-Hosted + esp_wifi_remote for C6 SDIO path
- Version compatibility gate: refuse init if the C6-reported **major** !=
  `P4_CONFIG_HOSTED_COMPAT_MAJOR` (esp_hosted 3.x froze its compat major/minor macros at the
  2.12.x baseline, so only the C6 major is meaningful; `P4_CONFIG_HOSTED_SKIP_VERSION_GATE` can
  downgrade the mismatch to a warning for bring-up)
- After a failed version read, `networking_wifi_start_runtime()` MUST reset the hosted transport
  (`esp_hosted_deinit()` + init + connect) and retry the read **once** before failing. On the Tab5
  the first RPC after a fresh connect times out at the SDIO layer (`sdmmc_send_cmd 0x107`, the
  slave holds DAT0 through its power-on auto-init); the reset clears it and lets Wi-Fi/BLE start.
  The retry is failure-only, so the reference board path is unchanged. Do NOT turn this into a
  multi-attempt loop or add an explicit C6 reset pulse: a loop with the slave unresponsive hangs
  Wi-Fi in `starting` forever (verified and reverted).
- The esp_hosted SDIO TX credit loop is patched in `tools/managed_patches.patch`
  (`eh_host_bus_sdio.c`): the per-poll `sdio_get_tx_buffer_num` error is rate-limited to once a
  second and the 20 us `esp_rom_delay_us` busy-wait is replaced with `eh_host_port_task_delay_ms(1)`
  so a stalled slave cannot starve IDLE into the task watchdog. Re-apply with
  `tools/reapply_managed_patches.ps1` after `idf.py update-dependencies`, like the other patches.
- On the Tab5 the second PI4IOE5V6408 (0x44) drives the ESP32-C6 power rail on P0 and is
  **SINGLE-WRITER** (bugs.md F6): configure/read it only through `bsp_io_expander1_set_output()`
  and the charge/power-off helpers in `bsp_io_expander.c` (raw registers, every write read back
  with a bounded retry). Never create the managed driver handle for 0x44 —
  `esp_io_expander_new_i2c_pi4ioe5v6408()` issues a chip-wide reset that floats P0 and
  power-cycles the C6 right before hosted enumeration, which is what made the first RPC time out.
  The 0x43 expander (LCD/TP/audio/camera) has no bypass writer and keeps using the driver.
- NVS initialized before esp_wifi_init() with erase-and-retry recovery
- Default runtime is STA-only; **SoftAP is an opt-in exception** for the captive portal (`wifi setup on`) and board-to-board chat (`chat host on`). Both use APSTA mode with TX power cap (`P4_CONFIG_PORTAL_AP_TX_POWER_QDBM` / `P4_CONFIG_CHAT_AP_TX_POWER_QDBM`) to avoid USB brownout. The init-task claim (`wifi_try_claim_init_task()` / `wifi_release_init_task()`) MUST be held around AP bring-up/teardown. WPA3/Enterprise remain unsupported.
- Password masking in transcript and command history
- ALL shared Wi-Fi state (s_wifi_state, s_wifi_connected, s_wifi_target_ssid, etc.) MUST be accessed through wifi_lock()/wifi_unlock() mutex
- Wi-Fi init task claiming MUST use wifi_try_claim_init_task()/wifi_release_init_task() (TOCTOU-safe atomic)
- Persistent watchdog (networking_wifi_watchdog_task) retries disconnected Wi-Fi with exponential backoff (1s→30s cap, 120s total timeout)
- Watchdog starts automatically on WIFI_EVENT_STA_DISCONNECTED; stops on successful connection or timeout
- The watchdog retries only while `s_wifi_autoretry` is set (any connect request / boot
  credentials). Do NOT gate it on `s_wifi_connect_requested`: the disconnect handler clears
  that flag, which made the watchdog exit immediately and left the station offline forever
  (bugs.md F4). A user `wifi disconnect` clears `s_wifi_autoretry` so it stays down.

### Network Services Rules (httpd / netstat / ipconfig)
- The HTTP file server (`components/networking/http_server.c`) is the sole owner of the
  `esp_http_server` surface, exactly as `networking.c` owns `esp_http_client`. It serves the
  SD card via guarded sessions (`shell_sd_begin`/`shell_sd_end`) and VFS `opendir`/`fopen`/
  `fread` chunk streaming (the same SD pattern c6ota uses), never touching FATFS internals
  directly.
- Server lifecycle is tied to Wi-Fi events: auto-start on `IP_EVENT_STA_GOT_IP` (gated by
  `P4_CONFIG_HTTPD_AUTOSTART`) and stop on `WIFI_EVENT_STA_DISCONNECTED`. Every request is
  bounded: auth check first (optional Basic auth, constant-time compare), `..` path segments
  rejected with 400, directory listings capped at `P4_CONFIG_HTTPD_LISTING_MAX`, file reads
  through a heap buffer with `recv`/`send` timeouts. All limits come from `P4_CONFIG_HTTPD_*`.
- `httpget` sends HTTP Basic auth when the URL carries a `user:pass@` prefix
  (`networking_http_url_has_userinfo()` sets `HTTP_AUTH_TYPE_BASIC`), so authenticated
  endpoints can be fetched from the shell.
- `netstat`/`ipconfig` (`components/networking/netdiag.c`) read lwIP state only: `netif_list`,
  `dns_getserver`, and the TCP/UDP PCB lists. The PCB globals are declared locally (not via
  `lwip/priv/*` headers) and traversed read-only under `LOCK_TCPIP_CORE()` when
  `LWIP_TCPIP_CORE_LOCKING` is enabled (no-op otherwise), capped by
  `P4_CONFIG_NETSTAT_ROW_MAX`. Never iterate PCBs without the core lock in a context that
  could deadlock, and never modify them.

### Bluetooth Rules
- Hosted NimBLE on C6 over ESP-Hosted VHCI (not Bluedroid)
- Stateful lifecycle: enable once, reuse for scan/advertise/connect
- bt is alias for bluetooth
- Supported: status, scan [limit], advertise on [name]|off, connect <addr>, disconnect
- A scan run MUST be bounded by P4_CONFIG_BT_SCAN_DURATION_MS (passed as the ble_gap_disc
  duration), so `bluetooth scan` always terminates and the worker task never hangs
- `bluetooth advertise on [name]` stores the name in s_bluetooth_state.session_advertise_name;
  it is session-only and must never be persisted across boots
- BLE HID host: `bluetooth connect XX:XX:XX:XX:XX:XX` acts as a BLE central and connects to an
  external HID keyboard/mouse. It discovers the HID service (0x1812) via the NimBLE GATT client,
  prefers the HID Report characteristic (0x2A4D) and falls back to Boot Keyboard Input (0x2A22),
  then writes the CCC (0x2902) to enable notifications. Incoming reports arrive as
  `BLE_GAP_EVENT_NOTIFY_RX` in the GAP handler and are parsed as USB-HID-compatible boot keyboard
  reports (modifiers in byte 0, up to 6 key codes in bytes 2-7); press/release deltas are routed
  to the shell through the `networking_host_ops_t.bluetooth_keyboard_input` callback (the same
  `shell_usb_keyboard_input` path USB HID uses). NimBLE GATT client callbacks are typed per
  operation (`ble_gatt_disc_svc_fn`/`ble_gatt_chr_fn`/`ble_gatt_dsc_fn`); never add a parallel
  HID parser or a second input path. `bluetooth_is_connected()` means "NimBLE synced";
  `bluetooth_is_device_connected()` means "a HID peripheral is attached" - the latter is what
  `command_physical_keyboard_present()` and the OSK auto-hide use.
- The BLE HID host is a leaf: all NimBLE calls stay in `components/networking/bluetooth.c`; the
  shell reaches the keyboard input path only through the host-ops callback. When
  `CONFIG_BT_NIMBLE_ENABLED` is off the connect/disconnect/is_device_connected surface compiles
  to no-op stubs so the command layer stays link-complete.
- The NimBLE host pools MUST come from PSRAM
  (`CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL=y`). The P4's internal DRAM is fully committed by
  the LVGL/display buffers, the ESP-Hosted SDIO transport and the USB host; under the IDF
  default (`..._INTERNAL`) `ble_buf_alloc()` returns `ESP_ERR_NO_MEM` and
  `nimble_port_init()` fails with `ESP_FAIL` even though the controller and the hosted HCI
  transport are healthy. The host needs no DMA/IRAM because the controller lives on the C6.
- `esp_nimble_enable()` ignores the `xTaskCreatePinnedToCore()` result, so a failed host-task
  creation looks exactly like success and leaves the stack permanently `synced: no`.
  `bluetooth_ensure_ready_once()` therefore verifies `xTaskGetHandle("nimble_host")` and
  reports the failure rather than proceeding.
- Starting advertising while an advert is already running MUST stop and restart it: NimBLE
  rejects a second `ble_gap_adv_start()` with `EALREADY`. That is also what lets
  `bluetooth gatt on` switch a running non-connectable advert to a connectable one.
- Host bring-up gets ONE bounded retry (`P4_CONFIG_BT_INIT_RETRIES`,
  `P4_CONFIG_BT_INIT_RETRY_DELAY_MS`): the C6 BT service comes up over the same SDIO link as
  Wi-Fi and can still be settling when the first attempt runs.

### RSS Rules
- `components/rss` is the single owner of feed parsing, fetching, the subscription
  store, read state and OPML interchange. Nothing outside it touches expat, the
  conditional-GET request shape, or the `sd:/RSS` files.
- Item bodies render through `html_render_ansi()` — the one HTML-to-ANSI path the
  browser uses. Never add a second HTML stripper or parser.
- The subscription mirror and the read-state table live in PSRAM: at
  `P4_CONFIG_RSS_SUB_CAPACITY` x ~1.4 KB the mirror alone is ~45 KB, which exhausts
  the P4's internal DRAM at link time (the linker fails placing `.sbss` long before
  runtime).
- `rss_item_t` is ~11 KB. Never hold one on a task stack: `rss read` / `rss open`
  take a PSRAM copy from `rss_store_cached_item()`.
- Feed tokens are persisted (the feed needs them) but MUST never reach the
  transcript, history or debug log. `rss list` shows the auth type only;
  `rss export` warns that the OPML file carries them.
- Only the command worker writes the session feed cache (the poller always passes
  its own feed), so handing out item copies under the store lock is race-free.
- The poller's stack MUST stay in PSRAM (`xTaskCreateWithCaps`): internal DRAM is
  scarce and autopoll is opt-in. The fetch path needs ~6.5 KB, so
  `P4_CONFIG_RSS_POLLER_TASK_STACK` is 16 KB.
- The CONFIG.SYS spelling and the `rss set` command share ONE parser
  (`rss_store_apply_directive`); the boot handler and the `config` table both call
  it instead of re-implementing the validation.

### TLS Trust Store Rules
- `components/certs/` is the single owner of the SD certificate store and the mbedTLS global CA
  store.  All NimBLE/certs calls stay in this module; the shell reaches it only through the
  `certs.h` API.  The boot hook (`boot_on_sd_first_mount`) calls `certs_load_sd_store()`.
- httpget and c6ota prefer `use_global_ca_store` (user CAs from sd:/CERTS/) and fall back to
  the compiled-in Mozilla certificate bundle (`crt_bundle_attach`) when no SD certificates are
  present.  This is the ONLY place TLS configuration lives; never add custom `esp_tls_cfg_t`
  elsewhere.  The `certs` command manages add/remove/rebuild/reload/clear.
- Certificate files live in `sd:/CERTS/` as `.pem` (ASCII) or `.der` (binary) files.  `certs
  rebuild` concatenates every `.pem` into `sd:/CERTS/BUNDLE.PEM` for quick loading.  The store
  is loaded once at boot into a PSRAM buffer (`P4_CONFIG_TLS_CERTS_MAX_PEM_BYTES`); `certs
  reload` re-scans and `certs clear` frees the buffer.
- All TLS-related tunables live in `p4minishell_config.h` (`P4_CONFIG_TLS_*`).  Never add
  hardcoded cert paths, sizes, or verify flags to httpget or c6ota.  The `certs` component is
  a leaf: it depends on `storage` and `esp-tls` but not on `command`, `networking`, or `c6ota`.

### Captive Portal Rules
- `components/portal/` owns the captive-portal Wi-Fi setup: SoftAP + DNS server + HTTP
  portal page.  It is a leaf module that depends on `lwip`, `esp_netif`, `esp_wifi`, and
  `esp_http_server`.  All NimBLE/wifi_known calls are made via `extern` to avoid circular
  dependencies with `components/networking/`.
- SoftAP support is now enabled in `sdkconfig.defaults` (`CONFIG_ESP_WIFI_SOFTAP_SUPPORT=y`
  and `CONFIG_WIFI_RMT_SOFTAP_SUPPORT=y`).  The portal starts in APSTA mode
  (`WIFI_MODE_APSTA`) so the device can still scan/connect while the AP is active.  It
  switches back to `WIFI_MODE_STA` when the portal shuts down.
- The portal auto-starts on first boot when no SD card is mounted and no known networks
  are cached (`portal_should_autostart()`).  Manual control: `wifi setup on` /
  `wifi setup off`.  The portal shuts down after credential submission or a timeout
  (`P4_CONFIG_PORTAL_TIMEOUT_SECS`).
- The embedded portal HTML is a lightweight form in flash (not on SD, which may not be
  present on first boot).  Credentials are saved to the known-network list via
  `networking_wifi_known_upsert()`.  The deferred-stop pattern: the HTTP handler sets a
  flag (`portal_request_stop()`); the Wi-Fi event handler checks it and calls
  `portal_stop()` on the event-loop task so netif/wifi operations are serialised.
- All portal tunables live in `p4minishell_config.h` (`P4_CONFIG_PORTAL_*`).  The DNS
  server is a minimal UDP socket on port 53 that responds to all queries with the AP IP;
  it does not implement the full RFC 1033/1035 recursion or zone transfers.

### Tab5 On-Board Hardware Rules
- `components/power_monitor/` is the ONLY INA226 owner (Tab5 pack gauge, addr 0x41 on the SYS
  I2C). Its measurement path is READ-ONLY: it only configures/reads the INA226 registers and
  never sets charge voltage/current. `command_battery_read()` prefers the gauge on
  `BOARD_CFG_BATTERY_INA226_PRESENT` boards and reports `N/C` below
  `BOARD_CFG_BATTERY_PRESENT_MV`. The charge state is derived from the signed current
  (`power_monitor_classify_charge`), NOT from an IO-expander pin. On the Tab5 the INA226 shunt
  reads **charge current as negative** (verified on hardware: the pack voltage rises while the
  current is negative, and it moves toward zero as system load rises), so `<= -deadband` is
  **charging**, `>= +deadband` is **discharging**, at/above full voltage with no current is
  **full**, and near-zero on external power is charging.
- Charging is enabled once at boot by `board_bsp_charge_enable(true)` (Tab5: PI4IOE5V6408 0x44
  P7/P5), matching the M5Stack reference; the Tab5 gates the charge path off after reset, so
  without this the pack never charges. It only gates the charge path - voltage/current stay
  under the PMIC's control. On boards without a charge gate it is a no-op.
- `components/tab5kbd/` is the ONLY Tab5Keyboard owner (STM32F030, addr 0x6D). It runs on its OWN
  I2C controller (pins in `board_config.h`; the Tab5 expansion bus GPIO0/1, INT GPIO50) so it
  never shares the SYS I2C, drives HID reports through `shell_usb_keyboard_input()` (the single
  keystroke injection point), and owns the module's two RGB LEDs. Every entry point degrades to a
  benign error when the module is absent.
- The Tab5 has no on-board status LED. `components/led/` stays the status engine and, on
  `BOARD_CFG_RGB_VIA_TAB5KBD`, routes its rendered frame to `tab5kbd_set_rgb()` instead of a
  WS2812; the `rgb` command works unchanged. Do not add a second LED engine.
- The RX8130CE RTC lives behind the existing `components/clock/` external-RTC hook, selected by
  `BOARD_CFG_RTC_EXT_TIME_REG`/`BOARD_CFG_RTC_EXT_KIND_RX8130` (time block at 0x10, 2000-based
  year, weekday one-hot, STOP bit in control 0x1E, VBLF/AF/TF flags surfaced by `rtc`). The
  BMI270 IMU (`components/imu/`) and the SC202CS MIPI-CSI camera (`components/camera/`, BMP
  stills) are now supported; see the Camera/IMU rules below.
- The two keyboard RGB LEDs are independently addressable: LED1 (index 0) is the status
  engine, LED2 (index 1) is user-driven via `rgb 2 <r> <g> <b>`. `shutdown`/`poweroff` darkens
  both before cutting the PMIC rail (the reference board falls back to deep sleep).

- All portal tunables live in `p4minishell_config.h` (`P4_CONFIG_PORTAL_*`).  The DNS
  server is a minimal UDP socket on port 53 that responds to all queries with the AP IP;
  it does not implement the full RFC 1033/1035 recursion or zone transfers.

### EPUB Reader Rules
- `components/epub/` owns the EPUB e-book reader: ZIP extraction + OPF/NCX/nav parsing + HTML rendering.
  It is a leaf module that depends on `zip`, `archive`, `storage`, `strutil`, `markdown`, `expat`, `zlib`.
  All ZIP/HTTP/HTML calls are internal; the shell reaches it only through `epub.h` API.
- EPUB is a ZIP-based format (`.epub`). The reader:
  - Extracts to a temporary directory (`/sd/tmp/epub_XXXXXX`) via `zip_open()`/`zip_extract_all()`.
  - Parses `META-INF/container.xml` to locate the OPF package document.
  - Parses OPF (`package.opf`) for metadata (dc:title, dc:creator, etc.), manifest (id→href+media-type), and spine (ordered itemrefs).
  - Parses NCX (`toc.ncx`) or EPUB3 nav.xhtml for hierarchical table of contents.
  - Renders chapters via `html_render_ansi()` (reuses markdown/html reader ANSI renderer).
  - Provides spine-order navigation (`epub next`/`prev`/`goto <n>`) and TOC navigation (`epub toc <n>`).
- EPUB config macros in `p4minishell_config.h`:
  - `P4_CONFIG_EPUB_TEMP_DIR` — base temp directory pattern (default `/sd/tmp/epub_XXXXXX`).
  - `P4_CONFIG_EPUB_MAX_CHAPTERS` — spine entry cap (default 256).
  - `P4_CONFIG_EPUB_MAX_TOC` — TOC entry cap (default 256).
  - `P4_CONFIG_EPUB_MAX_MANIFEST` — manifest entry cap (default 256).
- Read-only scope: EPUB files are never modified. Resources (images, CSS, fonts) can be extracted
  to SD via `epub extract <n> <dest>` but the source archive is never modified.
- No external network access: all content is local to the EPUB archive.
- The `epub` command verbs (`open`, `close`, `info`, `toc`, `read`, `next`, `prev`, `goto`, `toc <n>`, `extract`)
  are implemented in `components/command/epub_commands.c` and registered via `shell_command_epub()`.

### JavaScript Engine Rules
- `components/jsengine/` is the QuickJS-based JavaScript engine. It is a leaf component: REQUIRES only `shell`, `batch`, `storage`, `markdown`, `rss`, `json`, `tui`, `modal`, `heap`, `esp_timer`, `freertos`. It MUST NOT include `command.h` or `batch.h` (the command verbs live in `components/command/js_commands.c`).
- The engine is initialized once at boot (`jsengine_init()` in `main.c` after `command_init()`). The JS heap is PSRAM-backed via `JS_NewRuntime2` with a custom allocator. The heap is capped by `P4_CONFIG_JS_HEAP_MAX_BYTES` (512 KB).
- Every eval is bounded by `JS_SetInterruptHandler` + a wall-clock timeout (`P4_CONFIG_JS_TIMEOUT_MS`, 5000 ms). The interrupt handler checks elapsed time via `esp_timer_get_time()`. An infinite loop in a script CANNOT hang the board.
- The JS stack is capped by `P4_CONFIG_JS_STACK_MAX_BYTES` (16 KB) via `JS_SetMaxStackSize`. Deeply nested expressions may throw a stack overflow error.
- Host function bindings are registered once at init (`js_bindings_register` in `js_bindings.c`). The available JS functions are: `print(...)`, `html(src)`, `md(src)`, `rssParse(xml)`, `tui.clear()`, `tui.print(x, y, text)`, `tui.box(x, y, w, h, style, title)`, `tui.line(x1, y1, x2, y2, style)`, `tui.flush()`, `modal.alert(title, msg)`, `modal.prompt(prompt, default)`, `modal.list(title, items)`, `batch.get(name)`, `batch.set(name, value)`, `delay(ms)`.
- The `js` command verbs (`js eval`, `js run`, `js call`) live in `components/command/js_commands.c` (NOT in jsengine). The command component dispatches `js` and calls `shell_command_js()`. The jsengine component only provides the engine API.
- JS files are loaded from SD through the storage component (`shell_sd_begin`/`shell_sd_end`). The file is read to a heap buffer, evaluated, and the result is freed. Max file size is `P4_CONFIG_JS_FILE_MAX_BYTES` (64 KB).
- The `.js` extension is registered in the filetype registry as `FILETYPE_SCRIPT`. JS files can be viewed, edited, and run.
- QuickJS is vendored unmodified except for: (1) ESP3D platform compatibility (conditional `<sys/time.h>`/`<fenv.h>` includes, `tm_gmtoff` stub), (2) `int32_t`/`uint32_t` redefinition to `int`/`unsigned int` for ESP32 RISC-V ABI compatibility, (3) format specifier fixes in dtoa.c/libregexp.c/libunicode.c.
- The `js_dom_bindings_register()` function in `js_dom.c` exposes the DOM tree to JavaScript. The available JS APIs are: `document.getElementById(id)`, `document.title`, `fetch(url)`.
- The DOM tree (`dom_tree_t`) is the single internal representation for HTML documents. It is built by `dom_parse()` and walked by all renderers.
- The CSS parser (`css.c`) is the single CSS engine. It supports: color, background-color, font-weight, font-style, text-decoration, text-align, margin, padding, display (block/inline/none), font-size (normal/large/small).

### Browser Rules
- `components/command/browser_commands.c` is the browser command surface; the
  memory caches live in the `components/browser/` leaf. It is reached through
  `shell_execute_command_core()` (NOT a private dispatcher).
- Pipeline: fetch/read -> `dom_parse()` -> `css_compute_styles()` ->
  `dom_render_tree()` -> `tui_page_render()` -> `tui_flush()`. One DOM renderer
  (`components/markdown/dom_render.c`) serves both the TUI page and the ANSI
  surfaces; never add a second layout engine.
- **DOM memory**: a parsed page's nodes come from a bounded bump arena
  (`components/markdown/dom_arena.c`) in PSRAM, so a page costs a few 256 KB blocks
  instead of hundreds of `calloc` calls. Arena nodes carry `arena != NULL` and are
  released by *unlinking* (`dom_node_free()` never frees them); only the arena's
  destroy reclaims the blocks. A JS-created node (`dom_node_new()`, `arena == NULL`)
  is still owned individually, and `dom_free()` releases those before destroying the
  arena. When the arena limit is reached, further nodes fall back to plain `calloc`
  so a pathological page renders instead of failing.
- **DOM caps**: `P4_CONFIG_DOM_MAX_NODES` bounds a parsed document and
  `P4_CONFIG_DOM_ARENA_LIMIT_BYTES` bounds the arena, so a huge page cannot exhaust
  memory.
- `components/browser/` owns two bounded LRU caches, both in PSRAM:
  - the **decoded-image cache**, keyed by source URL - a hit skips the network
    fetch *and* the PNG/JPEG decode;
  - the **rendered-page cache**, a `tui_page_shot_t` blob per URL - a hit restores
    the cell grid, link regions and address bar by `memcpy`.
  Both entry tables are PSRAM-allocated: a static image table alone would be
  ~136 KB of `.bss`, which the P4's internal DRAM cannot afford.
- A cache store commits nothing until its payload exists, so an entry is never
  visible half-populated; a failed store must not consume a slot.
- A page is cached only after a successful render, and a failed fetch never
  evicts or replaces the page you were reading.
- The page cache is keyed by the same string history uses (the URL with userinfo,
  or the `sd:` path) and covers http(s) and local pages alike.
- The browser uses the TUI viewport system: a page buffer (`P4_CONFIG_TUI_PAGE_ROWS`
  rows) larger than the viewport (`P4_CONFIG_TUI_ROWS` rows), with scroll offset
  tracking.
- Links are registered via `tui_link_register()` with viewport coordinates; hit
  testing uses `tui_link_hit_test()`. The address bar renders at the top via
  `tui_address_bar_render()`; the status bar at the bottom via
  `tui_status_bar_render()`.
- Supported: headings, paragraphs, lists, links, images (native BMP/PNG/JPEG
  decoded to a DOS-cell grid), tables, in-page QuickJS (`<script>`, `onload`/
  `onclick`), the `<style>` cascade, and `fetch` from JS.
- The user-facing browser guide (verbs, image-format matrix, limits, navigation
  and host-vs-live proof reproduction) is [`web.md`](web.md).
- Not supported by design (do not paper over with a second engine): CSS layout
  (flexbox/grid), `document.cookie` and browser sessions. The HTTP client keeps
  a persisted cookie jar (`networking`), which page scripts cannot read. Browser
  tabs are supported (`browser tab`).
- **The network fetch is synchronous on the command worker, and that is
  deliberate.** babe32/mini_browser keep the fetch off the UI task because their
  UI *is* the thing that would block; here the LVGL task keeps running during a
  fetch, so the display never freezes - only the shell stops accepting commands
  until the page is ready. Making the render asynchronous would require a real
  lock around the TUI cell buffer (`s_page`, `s_links`, `s_address_bar` are
  written without one, so a background render would corrupt a concurrent
  `tui dump`). That is a distinct change; do not half-add it.

### SD Card Rules
- All SD access goes through `components/storage/`. No other module may call `bsp_sdcard_mount()`
  or `bsp_sdcard_unmount()` directly.
- All SD commands use the shared guarded session: `shell_sd_begin()` / `shell_sd_end()`. Every
  `shell_sd_begin()` MUST have a matching `shell_sd_end()` on every return path.
- The mount is persistent; only `sd eject` / `sdeject` unmounts
- The one-shot first-mount hook (`storage_register_sd_first_mount_callback`) MUST be
  registered before anything can mount the card. `storage_sd_mark_mounted()` leaves the
  one-shot armed when no handler is set and fires the deferred work on registration, so a
  mount that beats the registration is not lost. Do NOT add init-time SD reads that mount the
  card ahead of the hook (a regression source: `security_init()` reading CONFIG.SYS at init —
  now deferred to `security_load_saved()` from the boot script).
- The SD card (slot 0) and the ESP-Hosted C6 transport (slot 1) share the SDMMC controller and
  its DMA-capable internal buffers. The card MUST mount before `networking_init()` starts the
  C6 bring-up (main runs `boot_run_startup()` first); bringing the C6 up first races the mount
  and makes the C6 SDIO card init retry `sdmmc_allocate_aligned_buf: not enough mem`.
- When a board powers the SD IO rail from an on-chip LDO, the board BSP MUST own that LDO
  channel directly (acquire it at the card IO voltage and publish the standard
  `sd_pwr_ctrl_drv_t` `set_io_voltage` callback), NOT call IDF's
  `sd_pwr_ctrl_new_on_chip_ldo()`. That helper acquires the channel at 0 mV, which makes the
  LDO driver log `ldo: The voltage value 0 is out of the recommended range` on every boot. The
  Tab5 does this for LDO_VO4 (`BOARD_CFG_SD_PWR_LDO_CHAN`/`BOARD_CFG_SD_PWR_LDO_VOLTAGE_MV` in
  `board_bsp/src/bsp_storage.c`). Never silence the warning with `esp_log_level_set` — fix the
  acquire. A board with a plain always-on 3.3 V SD rail needs no override.
- Any command that WRITES a file MUST precheck capacity with `storage_check_free_space()`
  before opening the destination, so a truncating overwrite cannot destroy the existing
  contents and then fail for lack of room
- Any command that copies MUST reject a self-copy via `storage_paths_are_same()`. Opening a
  destination with `"wb"` truncates it, so `copy a.txt a.txt` destroys the source.
- Any command that copies MUST carry attributes with `storage_copy_attributes()`, and MUST do
  so AFTER writing the data — a read-only destination cannot be opened for writing. Treat a
  failure as non-fatal: the data is already correct.
- A failed write MUST remove its partial destination. A truncated file that looks complete is
  worse than no file.
- Creating a directory tree goes through the ONE `storage_mkdir_p()` (it opens its own guarded
  session; nested calls are safe). Do not hand-roll a `mkdir -p` loop in a new module.
- Capacity queries go through `storage_get_space_info()`; never call `f_getfree()` directly
- `chkdsk` and any future integrity tool MUST stay read-only. This firmware does not rewrite
  FAT structures: report a problem, never attempt an in-place repair.
- Destructive volume operations (`format`) MUST require the exact confirmation word through
  the shell key queue AND refuse to run when `shell_key_input_available()` is false, so they
  can never execute unattended from a batch file
- `format` with `P4_CONFIG_FORMAT_ALLOC_UNIT_BYTES=0` MUST choose the cluster size itself
  (`storage_format_pick_alloc_unit`, scaled by card capacity). Never pass 0 to
  `esp_vfs_fat_sdcard_format_cfg`: IDF's helper clamps it up to the 512-byte sector, giving a
  29 GiB card 1-sector clusters (~230 MiB FAT/copy) and a multi-minute blocking format
  (bugs.md F1). The `/A:` option still overrides.
- FATFS LFN enabled with heap-backed buffers, MAX_LFN=255, UTF-8 encoding
- Bounded output: 128 entries max for listings, 8192 bytes max for sd cat
- SD VO4 LDO explicitly acquired at 3300 mV before mounts
- Path resolution handles sd:/, /sdcard/, and relative paths

### USB Rules
- USB Host Library with MSC and HID class drivers
- MSC mounts at /usb0 via VFS/FATFS
- HID echo is opt-in (keyboard/mouse on/off)
- Follows same bounded transcript style as SD commands
- Physical-keyboard auto-detect: automatically hides the on-screen keyboard when a USB HID, Bluetooth HID, or Tab5 keyboard is present
- USB keystrokes injected into shell CLI input line via shell_usb_keyboard_input() bridge
- Full US keyboard layout supported (60+ HID key codes with modifier-aware mapping)
- Auto-detect runs in periodic header refresh timer; state transitions trigger notifications
- keyboard_set_external_input() / keyboard_clear_force_visible() for manual control
- `s_usb_lock` MUST NOT be held across a blocking class-driver call. `msc_host_install_device()`
  performs SCSI transfers that can take seconds; holding the lock across it stalls every other
  USB command and the UI behind one slow stick. The MSC connect path claims its slot
  (`usb_msc_state_t.connecting`) and releases the lock for the whole enumeration window.

### OTA Rules (c6ota)
- Lives in components/c6ota with stable public API
- Exact confirmation: WARNING: This will reboot the C6. Type YES to continue
- Validates ESP-IDF app magic 0xE9 + ESP32-C6 chip ID 0x000D
- 1200-byte chunks, progress every 5%
- Wi-Fi stopped before transfer, kept alive during (no esp_hosted_deinit())
- A **factory v2.3.0** C6 (as shipped on the M5Stack Tab5) is not wire-compatible with the
  host `esp_hosted` 3.1.0: `c6ota` refuses it and an SD-sourced transfer wedges the shared
  SDMMC bus. Such a C6 needs a one-time standalone flasher first — a small P4 app that carries
  the slave image in a raw P4 partition (no SD, no Wi-Fi) and streams it over
  `esp_hosted_slave_ota_*`. Build `coprocessor/esp32c6_slave` for `esp32c6`; once the C6 runs
  the matching 3.x image, `c6ota` works normally.

### Stack Discipline
- **Internal DRAM is the scarce resource on both boards**: the Tab5 reboots with only ~8–14 KB
  free. PSRAM holds the display buffers, the TLS certificate store and the other large
  allocations, but task stacks, the ESP-Hosted SDIO transport, Wi-Fi and the USB host are all
  served out of internal DRAM first. Raising the three USB stacks by 2 KB each dropped the Tab5's
  reboot-time headroom from ~14 KB to ~8 KB and broke `s17_browser` there while COM3 stayed green,
  so it looked board-specific. Before raising any stack or adding a persistent allocation, read
  the `[MEM]` line the gate prints after its reboot and check the headroom delta on BOTH boards.
- **The HTTP fetch path is stack-hungry**: `networking_http_get_ex` + newlib's `vfprintf` + the
  feed parser need ~6.5 KB together, and the RSS store save adds ~1 KB. A task that fetches needs
  a stack of 12 KB or more, and a `rss_item_t` (~11 KB) must never be a local — both the RSS poller
  and `rss read` had to be reworked around this.
- **`shell_cmd` runs close to its 28 KiB ceiling on both boards**: after the `s14_apps` sweep it
  reports only ~800 bytes of headroom (COM3 and COM6 alike), so `launch`ed batch apps are the
  deepest path. Keep new command handlers off that path unless they add no frame, and treat any
  new `launch`-able app as a stack risk (F41/F27).
- The command worker task stack is `P4_CONFIG_COMMAND_TASK_STACK` (28672 bytes = 28 KiB) and is
  shared by the whole dispatch path. (Earlier campaign notes below quote 8 KB and 32 KB worker
  stacks — those were the values at the time; the current header value is 28 KiB.)
- `shell_execute_batch_file()`, `shell_execute_command()`, and `shell_execute_command_core()`
  form a RECURSIVE cycle: a batch file re-enters the pipeline for every line it runs. Their
  stack frames are multiplied by `P4_CONFIG_BATCH_DEPTH_MAX`.
- NEVER add a line-sized or larger buffer as a local variable in any function on that cycle.
  Allocate it on the heap and free it on every exit path. A 12 KB batch frame on the 8 KB stack
  was a real crash fixed in v0.19.0.
- This includes the batch command handlers themselves: `shell_resolve_batch_path`,
  `shell_command_set`/`set /a`/`set /p`, `shell_command_path`, `shell_command_echo`,
  `shell_command_if`, and `shell_command_choice` all run on the recursive batch path and keep
  their SD-path/line-sized scratch on the heap. A nested `call` whose callee runs `set`/`echo`
  stacked these frames and overflowed the worker stack (fixed in v0.24.8).
- When changing anything on that path, verify the frame size from the disassembly
  (`riscv32-esp-elf-objdump -d <obj>`, read the `addi sp,sp,-N` prologue), not by inspection
- Structures stored per batch frame (label table, argument copies) must be sized deliberately;
  a field sized at the full command width multiplies by the slot count
- The recursive directory walkers (`shell_dir_list_one`, `shell_tree_walk`,
  `shell_chkdsk_walk`) are subject to the same rule, multiplied by
  `P4_CONFIG_DIR_RECURSE_DEPTH_MAX`. Keep their per-level state in ONE heap block and free it
  before descending, so only one level's buffer exists at a time.
- Never declare a `FF_DIR`, `FILINFO`, or path-sized array as a local in a recursive walker;
  those three alone are over 700 bytes
- Batch files execute from a RAM image: `shell_batch_run_internal` loads the file (up to
  `P4_CONFIG_BATCH_FILE_MAX_BYTES`, 131072) into a PSRAM buffer and reads it through
  `shell_frame_fgets`/`shell_frame_tell`/`shell_frame_seek` (byte-for-byte `fgets` semantics, so
  line continuation, `call :label` resume, and label positions are unchanged), keeping
  `goto`-heavy loops off the SD card; larger files stream from the SD. Free the image on every
  frame-return path.

### Command Execution
- Heavy commands run on dedicated worker task (not LVGL input callback stack)
- Preserve original unsplit command text for family handlers (wifi, sd, c6ota)
- LV_EVENT_READY on input line is the confirmed submission path
- Serial console reuses same shell path (stdin to submit, stdout from transcript)
- Background jobs run on a separate pooled worker: `start <line>` resumes one of
  `P4_CONFIG_BG_TASKS` workers (`bg0`) that were created suspended at init with PSRAM stacks via
  `xTaskCreateStatic` (needs `CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM`). `taskkill <job>` sets a
  COOPERATIVE kill flag polled per batch line and every 100 ms of `delay`; a job inside one long
  native command runs to completion. `start` is refused while a C6 OTA is pending and `c6ota`
  while a job runs (PSRAM is inaccessible during flash writes).

### Task Introspection (ps / tasks / top) + Pool Control (suspend / resume / nice)
- `ps`, `tasks`, and `top` are READ-ONLY: they only read `uxTaskGetSystemState()`
  snapshots and must never call `vTaskSuspend` / `vTaskDelete` / priority changes.
  Snapshot walks share one helper (`shell_snapshot_alloc/free`); per-slot lookups
  (`shell_task_runtime_for_handle()`) reuse it — never a second walk.
- Pool control is the bounded exception (task-manager round, 2026-10-10):
  `suspend`/`resume`/`nice`/`taskmgr` operate on POOL SLOTS ONLY, validated per
  call (live pool job required; own slot refused for `suspend`); system tasks
  (LVGL, idle, telemetry, workers) are untouchable and `vTaskDelete` stays
  forbidden everywhere. Priorities stay inside
  `P4_CONFIG_TMGR_PRIO_MIN/MAX`; `taskkill` wakes a suspended job so the stop
  applies at once. Verbs are `static` in `command.c` next to `taskkill` (SDK
  "other" row); only the pure priority parser is public (`command.h`,
  unit-tested).
- The `TaskStatus_t` snapshot array MUST be heap-allocated (an entry is ~40 bytes;
  `P4_CONFIG_TASK_SNAPSHOT_MAX` entries can exceed the 28 KiB worker stack) and freed on
  every path. Cap the count with `P4_CONFIG_TASK_SNAPSHOT_MAX` so a task-creation burst
  cannot blow the allocation or flood the transcript.
- Per-task CPU% comes from diffing `ulRunTimeCounter` against the previous sample keyed by
  `xTaskNumber` (unsigned arithmetic handles counter wrap; a new/deleted task starts fresh).
  Unpinned tasks report `tskNO_AFFINITY`; display that as `-1`. Guard `xCoreID` access with
  `#if configTASKLIST_INCLUDE_COREID`.
- `/O:` sorting normalizes the snapshot into lightweight heap `shell_task_row_t` rows and
  `qsort`s them with `shell_task_row_compare()` (pure; keep it in shell.h for the unit tests).
  `top` defaults to CPU-descending; `ps`/`tasks` keep FreeRTOS order unless `/O:` is given.

### Shell State
- RAM-only: current working directory, environment variables, PATH, batch args
- The RAM clipboard is shell-core state owned by `components/shell/` (`s_clipboard`,
  `shell_clipboard_*`, `shell_input_line_paste`). The `clip`/`paste` COMMANDS live in
  `components/command/command.c` and only call the `shell.h` clipboard API; the file-side work
  (`clip read`, `paste <dest>` copy, `clip file` resolution) uses storage helpers there. Keep
  clipboard state out of command.c; add it to `components/shell/` and keep the verbs
  batch-safe, redirectable, and ERRORLEVEL-setting.
- Background jobs hold per-task state owned by their own worker: a batch context
  (`batch_bg_alloc`/`batch_bg_bind`/`batch_bg_release`), a transcript defer slot
  (`shell_register_bg_task`), and a storage redirect slot. Env/alias writes stay shared behind the
  env lock (copy-out discipline). Display, modal, and key-wait verbs REFUSE in a bg job instead of
  blocking the shared UI.
- Current working directory owned by `components/storage/storage.c`; exposed read-only via
  `shell_get_cwd()` and mutated only through `storage_set_cwd()`
- Environment variables, PATH, batch frame stack, and errorlevel owned by
  `components/batch/batch.c`
- No persistence across boots
- Environment variables: max 64 (`P4_CONFIG_ENV_VAR_MAX`), names alphanumeric + underscore + `[`/`]` (indexed `NAME[i]` arrays)
- Batch depth: max 4 nested calls
- Batch labels: max 128 per file (`P4_CONFIG_BATCH_LABEL_MAX`). Keep it above the
  label count of the largest shipped app (TCMD.BAT uses 34): an over-limit label
  is dropped, so `goto` to it falls through to the next line instead of
  transferring (the TCMD `:end` bug, bugs.md F11)
- `set /a` parenthesis nesting: max 16 (`P4_CONFIG_SET_EXPR_DEPTH_MAX`)
- `set /p` input: max 128 bytes (`P4_CONFIG_SET_PROMPT_INPUT_BYTES`); the same cap bounds a
  line read from a `< file`/pipe source (`set /p NAME=< file`)
- `calc` string results/arguments: max `P4_CONFIG_CALC_STR_BYTES`; nesting max
  `P4_CONFIG_CALC_MAX_DEPTH`; `for /f` `tokens=` list max `P4_CONFIG_FORF_TOKEN_MAX`, source
  lines max `P4_CONFIG_FORF_LINE_MAX`, `delims=` set max `P4_CONFIG_FORF_DELIMS_BYTES`
- Line continuations: max 8 joined lines (`P4_CONFIG_LINE_CONTINUATION_MAX`)
- setlocal scopes: max 8 nested (`P4_CONFIG_SETLOCAL_DEPTH_MAX`). Every scope a batch frame
  leaves open MUST be unwound when that frame returns, or the snapshot allocation leaks and the
  caller's environment is corrupted.
- Chained commands: max 8 (`P4_CONFIG_CHAIN_SEGMENT_MAX`); truncation MUST be reported, never
  silent
- Batch label names: max 64 bytes (`P4_CONFIG_BATCH_LABEL_BYTES`). This is deliberately small
  because the label table is `LABEL_MAX * LABEL_BYTES` and lives in the batch frame.
  A `goto`/`call`/`on` target may be written `:label` or bare `label`.
- Pipeline stages: max 4 (`P4_CONFIG_PIPE_STAGE_MAX`). Every spool file MUST be removed on
  every exit path, including a stage failure.
- Prompt template: max 64 bytes (`P4_CONFIG_PROMPT_TEMPLATE_BYTES`)

### Boot Scripting (CONFIG.SYS / AUTOEXEC.BAT)
- The firmware looks for `CONFIG.SYS` and `AUTOEXEC.BAT` on the SD card root at every boot.
- When either file is missing and `P4_CONFIG_BOOT_GENERATE_DEFAULTS` is set, default files are written once.
- `CONFIG.SYS` directives are parsed line-by-line by `components/boot/boot.c`. Supported: `SET`,
  `PATH=`, `PROMPT=`, `ECHO ON|OFF`, `ROTATE=`, `BRIGHTNESS=`, `DISPLAY_POWER=`, `VOLUME=`,
  `RGB=` (WS2812 LED: `<r>,<g>,<b>` / `#RRGGBB` / `<effect>[,speed]` / `OFF` / `AUTO,<ON|OFF>`),
  `OSK=ON|OFF`, `HEADER=ON|OFF`,
  `WIFI_SSID=`, `WIFI_PASSWORD=`, `WIFI_AUTOCONNECT=`, `WIFI=ON|OFF`, `BLUETOOTH=ON|OFF`,
  `BT_ADVERTISE=ON|OFF`, `USB_KEYBOARD=ON|OFF`, `USB_MOUSE=ON|OFF`, `GPIO <n> = OUT [HIGH|LOW]`.
- Any unrecognized `NAME=VALUE` line is applied as a batch environment variable (same effect as
  `SET`), so CONFIG.SYS can carry project variables. Only unknown keywords *without* a value warn.
- Hardware directives are applied by executing their command-line equivalent through the batch
  pipeline (`batch_boot_execute_command()`), reusing existing validation. State-only directives
  (Wi-Fi credentials, autoconnect policy, echo default) use accessors exposed by the owning modules.
- `OSK=` maps to `keyboard_show()` / `keyboard_hide()`; `HEADER=` maps to
  `header_set_visible()` + `display_schedule_ui_rebuild()` (the UI is already built when
  CONFIG.SYS runs). The header visibility flag survives deinit/init, so a hidden bar stays hidden
  across the rebuild.
- The `config` command (`components/command/config_cmd.c`) is the ONLY runtime writer of
  CONFIG.SYS. It tracks BRIGHTNESS/ROTATE/VOLUME/PROMPT/WIFI_AUTOCONNECT/DISPLAY_TIMEOUT/OSK/
  HEADER and rewrites CONFIG.SYS with a guarded atomic temp+rename write, preserving comments and
  unknown directives. `config factory` is the only destructive reset; it MUST use
  `shell_confirm_destructive()` and delete CONFIG.SYS, AUTOEXEC.BAT, WIFI.KNOWN, ALIASES.BAT, and
  HISTORY.TXT. New persistent settings MUST be added to the `config_settings[]` table with a
  getter/render + apply pair, never by adding a second CONFIG.SYS writer.
- `AUTOEXEC.BAT` runs through the normal batch pipeline (`shell_execute_batch_file()`), with cwd =
  SD root. Non-zero errorlevel is a warning only; the shell continues.
- Unknown or malformed directives produce a single muted warning and are never fatal.
- With no SD card the boot path prints a muted "No SD card detected" transcript line + header
  notification instead of being silent (the old `ESP_LOGI` is compiled out at WARN level).
- First mount of each boot fires the one-shot hook `storage_register_sd_first_mount_callback`
  (wired in main to `boot_on_sd_first_mount`), which generates default CONFIG.SYS/AUTOEXEC.BAT
  when missing and prints the "SD card ready" welcome. New default-file generation MUST go
  through `boot_ensure_default_files()` (idempotent, never overwrites an existing user file).
- The boot script also loads the persisted security/owner state: `boot_script_apply()` calls
  `security_load_saved()` (the CONFIG.SYS reads) immediately before `security_engage_boot_lock()`,
  so boot-lock / auto-lock / conceal take effect at boot. `security_init()` MUST NOT touch the SD
  card at init — an init-time mount beats the first-mount hook and skips the boot work (O10).
- `main` runs the boot script BEFORE `networking_init()`: the SD card must mount before the
  ESP-Hosted C6 transport claims the shared SDMMC host/DMA buffers (see SD Card Rules).
- Wi-Fi password from `WIFI_PASSWORD=` is never echoed to transcript, history, or debug log.
- GPIO directives are delegated to the existing `gpio set` safety check; reserved pins are refused.
- All tunable values live in `p4minishell_config.h` and are documented in `p4minishell_config.yaml`
  under `boot_scripting`.

### Kconfig Rules
- `Kconfig.projbuild` MUST live with the component that consumes its options, not in `main/`.
  This keeps the symbols available to any project that includes the component, including `test/`.
- `CONFIG_P4MINISHELL_WIFI_DEFAULT_SSID` / `_PASSWORD` are defined in `components/networking/`

### Host Test Framework Rules (tools/p4test)
- There is ONE host test framework: `tools/p4test/`. New host tests are suites
  under `tools/suites/` (`sNN_*.py`, exposing `NAME`, `TAGS`, `run(dev, ctx)`
  returning a `Checklist`), run by `tools/p4test_run.py`. Do NOT add another
  serial loop, BMPX reader, SDFX reader, or PASS/FAIL bookkeeping — import
  `DeviceSession`/`Checklist`/`screenshot`/`sdbridge`/`perf`/`Device`.
  `tools/regression.py` is the thin release gate (full suites + unique-coverage
  drivers); retired one-shot spikes live nowhere — deleted after the suite
  port, never forked.
- Tiers gate different work: `--tier fast` (per-area smoke) for feature
  delivery, `--tier full` (default) for releases. `--boards` runs boards
  concurrently with one merged table plus a board-vs-board differential;
  `--fail-fast` stops the other board at the first failure; `--retry N`
  quarantines flakes (pass-on-retry is FLAKY, fail-twice is a bug, panics
  never retry).
- The firmware's destructive commands stay the single implementation: suites
  and deployment tools drive `config factory` and `format` through
  `Device.factory_reset()`/`format_sd()`. Never reimplement reset/format on the
  host.
- Visual verification is mandatory: capture with the streaming `screenshot`
  (`Device.screenshot()` / `p4test.screenshot.capture()`) and assert with the
  `Bmp` pixel model. Treat screenshot geometry near edges as approximate (the
  known wrap artifact); assert layout through `header status`/`tui status`
  metrics where precision matters.
- `tools/dogfood.py` + `tools/p4test/agent.py` is the autonomous dogfooding
  harness. Every action captures a screenshot; anomalies (panic, timeout,
  BSOD-blue frame, black frame, static streak, heap decline) are journaled.
  Keep it seed-reproducible.

### Frame Metrics Rules
- There is ONE frame-pacing core: the pure `gfx_frame_stats_t` in
  `components/gfx` (reset/sample/target/avg/jitter/fps/format, unit-tested in
  `test/main/test_gfx.c`). Never add a second timing implementation.
- Present points are exactly two: `gfx show` (gfx_commands.c) and
  `tui_flush` (tui.c). Sample there; the target fps defaults come from
  `P4_CONFIG_TUI_TARGET_FPS`. `gfx stats` / `tui stats` report the shared
  integer-only format parsed by `tools/p4test/perf.py:parse_perf_report`.
- New animation apps SHOULD emit `[M-<APP>-FRAME]` markers and end with
  `gfx stats`/`tui stats` so host suites can measure real present timing.

### Reference App Rules
- Reference batch apps keep their existing entry `.bat` names and markers; a
  new app needs an `APPINFO`, an entry in `apps/push_apps.py` FILES (which
  pushes `.bat` to the SD root and `.APPINFO` to `APPS/`), and a suite in
  `tools/suites/s14_apps.py`. `apps/diag/DIAG.BAT` is the diagnostics/benchmark
  reference (markers `[M-DIAG]`/`[M-DIAG-SECTION]`/`[M-DIAG-DONE]`).

### Unit Test Rules
- `test/` is a standalone ESP-IDF project and MUST build with zero errors and zero warnings
- `test/CMakeLists.txt` pins `IDF_TARGET` to `esp32p4` and stages the active
  `boards/<name>/board_config.h` and `p4minishell_config.h` into the generated
  config directory
- `test/main/idf_component.yml` MUST pin the same managed component versions as `main/idf_component.yml`
- `test/sdkconfig.defaults` MUST mirror the firmware's build-affecting options (FATFS LFN,
  ESP-Hosted, NimBLE, USB host) or the shared components will not compile
- Adding a component dependency to `shell`, `storage`, `batch`, or `command` requires adding its
  directory to `EXTRA_COMPONENT_DIRS` in `test/CMakeLists.txt`
- A new component under `components/` must be added to BOTH the root `CMakeLists.txt`
  `EXTRA_COMPONENT_DIRS` and `test/CMakeLists.txt`

### Header Bar
- Passive, display-only module in components/header
- Non-scrollable, resolution-scaled height
- Status icons: Wi-Fi, Bluetooth, USB, SD (left panel); MEM, CPU, BAT (right)
- Two styles via `P4_CONFIG_HEADER_STATUS_STYLE`: `words` (WiFi HI, USB ON) or
  `glyph` (compact colored `W BT U S` / `M C B`); classification is shared and
  lives once in the pure `header_status.c`
- Status colors: green healthy, amber degraded, red off/failed, muted absent (SD none)
- Conditional `A` activity indicator while a C6 OTA or background job runs
- Tap shows a one-line detail in the notification area; long-press runs the
  subsystem status command via the shell handler
- Center shows the local clock when idle; notifications queue FIFO with a
  severity color and take precedence over the clock
- Poll cadence is adaptive (`header_refresh.c`), telemetry throttled to
  `P4_CONFIG_HEADER_TELEMETRY_PERIOD_MS` and sampled on the `sheltlm` background
  task, never `uxTaskGetSystemState()` on the LVGL task (DSI-underrun "BSOD")

### Build Constraints
- Every build constraint MUST be pinned in `sdkconfig.defaults`, not only in the
  generated `sdkconfig`. A setting present only in the generated file is silently
  reverted whenever the config is regenerated. Three constraints were lost this way
  before v0.23.0.
- After changing `sdkconfig.defaults`, delete `sdkconfig` and rebuild to confirm the
  intended values actually survive regeneration
- Upstream LVGL sample applications MUST stay out of the build (image budget)
- SoftAP supported (portal + chat): `CONFIG_ESP_WIFI_SOFTAP_SUPPORT=y` AND
  `CONFIG_WIFI_RMT_SOFTAP_SUPPORT=y` in `sdkconfig.defaults`. Default runtime is
  STA-only; `chat host on` / `wifi setup on` opt in to APSTA mode (TX cap mandatory).
- Newlib nano formatting
- Warn-level compile-time logging (`CONFIG_LOG_DEFAULT_LEVEL_WARN=y`)
- Size optimization (`CONFIG_COMPILER_OPTIMIZATION_SIZE=y`); `OPTIMIZATION_PERF` grows
  the image by roughly 280 KB
- PSRAM XIP instruction/rodata mapping MUST stay disabled
  (`CONFIG_SPIRAM_XIP_FROM_PSRAM=n`) or the flash/PSRAM budget overflows at link time
- ESP-Hosted reset: SLAVE_RESET_ON_EVERY_HOST_BOOTUP

### Documentation Updates
- After every task, update: `changelog.md`, `readme.md`, `documentation.md`,
  `ai-context.md`, `boards/<name>/board_config.yaml`, `command.md`.
- For roadmap work also update `roadmap.md`, `API.md`, `SDK.md`.
- When you add or change user-visible behaviour, update the matching tutorial
  (`tutorial_getting_started.md`, `tutorial_batch.md`, `tutorial_native.md`,
  `tutorial_edit.md`).
- When bumping the version, update all of: `p4minishell_config.h` version macros,
  `p4minishell_config.yaml` `config_version`, the `readme.md` version badge, and add a
  new section to `changelog.md`.
- Record new bugs and known quirks in `bugs.md` (see section 4).

### Camera Rules (components/camera + `camera`)
- `components/camera/` owns the M5Stack Tab5 MIPI-CSI camera through the managed
  `espressif/esp_video` + `espressif/esp_cam_sensor` stack (the Tab5 sensor is
  SC202CS at SCCB 0x36; the board text also calls it SC2356). The sensor rail is
  powered with `bsp_feature_enable(BSP_FEATURE_CAMERA, true)` before `esp_video_init`.
- **BMP only.** `camera init` + `camera snap <file.bmp>` capture a still and write a
  24-bit BI_RGB BMP (via `components/imagefmt/`); non-`.bmp` names are rejected. Do
  not add JPEG/PNG encoders.
- The capture path is split into reusable open/queue/dequeue primitives so a live
  preview can be added later; **live preview is not implemented yet** (no command).
- Boards without a camera (`BOARD_CFG_CAMERA_PRESENT == 0`) compile the no-op path;
  `camera` must report the gap explicitly, never crash. A detached module also
  fails sensor detect and reports NOT_FOUND.
- Two bring-up details are required on the Tab5: (1) the sensor needs ~100 ms
  after `bsp_feature_enable(BSP_FEATURE_CAMERA, true)` before it answers SCCB, so
  `camera_init` settles then retries `esp_video_init` once (otherwise the first
  probe logs "Get sensor ID failed"); (2) `CONFIG_ESP_VIDEO_ENABLE_ISP_PIPELINE_CONTROLLER=y`
  must stay set, or RAW8 from the sensor is not auto-exposed and frames come out
  near-black. Both are in the Tab5 `sdkconfig.defaults`.

### IMU Rules (components/imu + `imu`)
- `components/imu/` owns the BMI270 (Tab5 main board, SYS I2C 0x68); the Bosch
  bmi2/bmi270 driver + the M5Stack `accel_gyro_bmi270` wrapper are vendored under
  `src/`+`include/` (BSD-3 / MIT; see `licence.md`). The I2C device add must never
  abort (`ESP_ERROR_CHECK` removed) so a missing IMU degrades cleanly.
- The module is a leaf: it reads the SYS I2C bus and applies display rotation through
  a callback the owner installs (`imu_set_rotation_callback`), so `imu` does not
  depend on `display`. Tilt auto-rotate (`imu rotate on|off`) is **off by default**;
  a manual `rotate` is not auto-reverted (the user can turn auto-rotate off).
- `imu read` also publishes `IMU_AX/AY/AZ` (m/s^2), `IMU_GX/GY/GZ` (deg/s),
  `IMU_PITCH`, `IMU_ROLL`, and `IMU_ORIENT` (rotation degrees) via `app_env_set` for
  batch apps.

### Hardware Gaps (Do NOT implement)
- Should fail explicitly with honest messages

### LED Rules (components/led + `rgb`)
- `components/led/led.c` owns the status LED(s): a single WS2812 on GPIO26
  (`BOARD_CFG_RGB_LED_GPIO`, `BOARD_CFG_RGB_LED_IS_WS2812`), or the Tab5
  keyboard's two LEDs when `BOARD_CFG_RGB_VIA_TAB5KBD` routes the frame to
  `tab5kbd`. On the two-LED board, index 0 is the status LED and index 1 is an
  independent user LED (`rgb 2 <r> <g> <b>`); `shutdown` darkens both. It creates the strip via the
  `espressif/led_strip` managed component over RMT and drives ALL strip I/O from one small
  animation task; public API calls only mutate a mutex-protected state snapshot, so the
  command worker and the Wi-Fi event handler never block on RMT.
- Consumers push state/events; the module never queries other subsystems, so it is a leaf
  that `command`, `networking`, and `main` can all depend on (no layering cycle). The `rgb`
  command body stays in `components/command/command.c` (hardware verbs); `networking` pushes
  Wi-Fi/HTTP events via `led_notify()`; `main` fires the boot confirmation flash.
- Auto status follows Wi-Fi state (connecting=amber pulse, connected=green, idle-with-no-target=steady
  green, disconnected=amber pulse, watchdog timeout=red pulse); HTTP server start flashes blue. In manual
  mode events are transient (`P4_CONFIG_LED_NOTIFY_MS`). Idle matters on boards like the Tab5 that boot
  without a saved network: without a target the LED must settle to green, never blink forever. GPIO26 is a
  reserved critical line in the board pin table, so `pwm`/`freq`/`adc`/`i2c`/`spi` refuse it.
- LED2 (the Tab5 keyboard's second RGB) is the **CPU gauge** by default:
  `led_set_cpu_usage()` is a leaf API; the telemetry producer in `shell.c`
  publishes the same CPU sample it sends to the header through the
  `shell_command_ops_t.led_cpu_usage` callback (no reverse dependency). The
  gauge uses a perceptual ~0.45-gamma ramp (green at 0%, yellow-green ~10%,
  yellow ~20%, orange ~50%, red at 100%) so ordinary loads are visible - a
  linear R=CPU/G=100-CPU left even a busy board looking green. LED1 keeps the
  documented Wi-Fi/status state machine. An explicit `rgb 2 <r> <g> <b>`
  overrides the gauge; `rgb auto on` restores it. On single-LED boards (the
  JC1060P470C) there is no second LED: a load-proportional amount of the CPU
  colour is blended into the status colour in auto mode, so the CPU is visible
  while the status machine and all transient notifications stay intact.
  `rgb status` reports the last value actually written and the CPU sample.
- All tunables live in `P4_CONFIG_LED_*` (documented in `p4minishell_config.yaml`).

### Audio Rules (beep / tone / wavplay / volume / mic)
- ALL audio logic lives in `components/audio/` (`audio.h` / `audio.c`): the codec handle
  (ES8311 on the reference board, ES8388 on the Tab5), speaker volume
  (`audio_set_volume` / `audio_get_volume`), output routing
  (`audio_set/get_output_mode`, `audio_effective_route`, `audio_headphone_state`,
  the pure `audio_amp_should_enable` predicate), microphone diagnostics
  (`audio_mic_level`, `audio_hiss_selftest`, `audio_mic_hear`,
  `audio_mic_audit`, pure `audio_mic_*` stats/goertzel, `audio_speaker_diag`),
  and the background playback engine.
  Playback is stereo 16-bit (tones at `P4_CONFIG_TONE_SAMPLE_RATE_HZ`, WAVs at
  file rate) — `esp_codec_dev_open` / `write` / `close` is the whole output
  path, driven through `bsp_audio_codec_speaker_init()` plus the Tab5
  post-open ES8388 sequence (`bsp_audio_codec_speaker_post_open`).
- Output route policy lives in `components/audio`; amp and jack pins live in the board BSP.
  The route (AUTO = speaker unless headphones detected, else forced) is recorded at each
  mode switch and applied at the next playback open (or live mid-play) — no background poller.
  The amp itself is gated to the playback window only (mute-at-boot invariant owned by the
  pure `audio_amp_should_enable()` predicate: enabled after open, muted before every close,
  never on while idle), so a powered-but-clockless codec cannot idle as white noise (F28).
  `volume` and mode/config changes at rest must never power the amp. The BSP exposes only thin accessors
  (`bsp_audio_headphone_detected`, `bsp_audio_speaker_enable` over the existing amp path);
  never drive expander/GPIO amp pins from `components/audio` or `components/command`, and
  never create a second codec handle. Boards without a jack report unsupported and resolve
  to the speaker. On the Tab5 the jack is HP_DET on PI4IOE5V6408 #1 P7
  (`BOARD_CFG_HP_DET_EXP_PIN`); never touch the 0x44 expander for audio (F6 rule).
- Microphone diagnostics (`mic level [ms]` / `mic hear <freq> [ms]` /
  `mic audit [freq]` / `mic selftest`, ES7210 on the Tab5) live in
  `components/audio/` too. The mic shares the speaker rate, so `level`/`hear`
  may record during a playback; `selftest`/`audit` refuse with
  `ESP_ERR_INVALID_STATE` while one holds the path (`audit` owns its own
  tone). A record parks the shared TX channel
  (duplex clock master); the vendored `audio_codec_data_i2s.c` park/unpark patch (tracked in
  `tools/managed_patches.patch`, re-apply after `update-dependencies`) stands it down on
  record stop, or the next playback open reconfigures a running channel and fails.
- The command layer (`components/command/command.c`) only dispatches `beep` / `tone` /
  `wavplay` / `audio` / `mic` / `volume`, parses arguments, and calls the `audio.h` API. Keep audio
  logic out of command.c; add it to the `audio` component instead.
- `beep`, `tone`, and `wavplay` MUST play in the background: they post a request to the
  component's `audio_play` task and return immediately, so batch files never block. One sound
  at a time (a second request is refused with `audio busy`); `audio stop` sets a stop flag the
  play loop checks; all audio commands return an ERRORLEVEL (0 started / 1 busy|io / 2 usage).
- Tone PCM is generated in heap chunks (`P4_CONFIG_TONE_CHUNK_SAMPLES`) with a short
  fade-in/out; WAVs (16-bit PCM mono/stereo at 22050/44100 Hz) are streamed from SD at file
  rate with mono upmixed to stereo, bounded by `P4_CONFIG_WAV_MAX_BYTES`. Keep all
  chunk buffers on the heap, never on the audio task's stack. Call `audio_stop()` before
  `sleep`/`deepsleep` so playback cannot continue into sleep.

### Peripheral Toolkit Rules (pwm / freq / adc / i2c / spi)
- The `pwm`, `freq`, `adc`, `i2c`, and `spi` commands live in `components/command/command.c`
  (hardware verbs belong to the command module). All of them gate every pin through
  `shell_pin_is_reserved()` (the `critical` entries of `s_gpio_pins`), so the board's active
  I2C/I2S/SDIO/display/SD lines can never be repurposed.
- PWM/square waves use the legacy LEDC API (`driver/ledc.h`). The toolkit must use LEDC
  timers 0/2/3 and channels excluding `BOARD_CFG_DISPLAY_BRIGHTNESS_LEDC_CH` (the backlight
  owns channel 1 / timer 1). It MUST use the same global LEDC clock the backlight
  auto-selects (`P4_CONFIG_PWM_CLK_SOURCE` = SOC_MOD_CLK_XTAL, 40 MHz) and pick the duty
  resolution from `P4_CONFIG_PWM_SRC_CLK_HZ` (40 MHz); a mismatch or an 80 MHz assumption
  fails with "timer clock conflict" / `div_param=0`.
- `adc <pin>` opens a fresh one-shot unit per read and deletes it (plus calibration) on every
  path. `adc status` enumerates pins from the SOC channel map (`soc/adc_channel.h`), never by
  probing arbitrary GPIOs with `adc_oneshot_io_to_channel` (that logs spurious errors), and
  live-samples each candidate so a busy ADC unit is reported unavailable.
- `i2c` reuses the board's shared bus handle (`bsp_i2c_get_handle()`) when pins match the BSP
  I2C pair, otherwise it creates a temporary `i2c_master` bus on a free port. Scans probe via
  normal device transactions (add device + one-byte transmit), NEVER `i2c_master_probe()`,
  which reprograms the shared controller's timing/interrupts and disrupts the GT911 touch.
- SPI transactions are available and MUST go through the toolkit path in
  `periph_commands.c`: SPI3 (`P4_CONFIG_SPI_TOOL_HOST`) with caller-supplied pins
  bound via the GPIO matrix (`SPICOMMON_BUSFLAG_GPIO_PINS`, DMA disabled), lazily
  initialised on first use and freed with `spi release`. Never use the IOMUX SPI2
  pins (they overlap the board's I2C/I2S/SDIO lines) and never a hardcoded CS.
  The earlier "SPI host init stalls the chip" doctrine was WRONG: the ESP-Hosted
  C6 link and the microSD card live on the SDMMC controller, not a SPI host, so
  SPI3 is independent of them. Verified on both boards (COM3 + COM6) with the C6
  running: `spi peek`/`poke`/`loopback` all complete and Wi-Fi/BLE stay
  connected. Do not re-add an "unavailable" refusal.

### Error Handling
- Friendly transcript messages for all failures
- 5-entry debug history buffer via debug command
- Healthy boot recorded in debug history, not as warning
- ESP-IDF error names in messages: esp_err_to_name()

### Hardware Bring-Up Rules (learned 2026-09-06, COM11 + CH340 UART)

- **Two USB paths, different powers.** The shell console is USB-Serial-JTAG (native USB, ex-COM11). The CH340 port shows ONLY the ROM bootloader + 2nd-stage logs, never the shell (`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`, `CONFIG_ESP_CONSOLE_SECONDARY_NONE=y`). If the native device is absent from Device Manager, the app may be running fine with no visible console — check cables before assuming a boot failure.
- **Opening the serial port resets the board** (`rst:0x17 CHIP_USB_UART_RESET`). Every fresh `serial.Serial()` open reboots; always settle 10-12 s, `reset_input_buffer()`, and never infer state across separate opens. Long sessions MUST hold one open handle (see `tools/shell_session.py`).
- **Bootloader silence is config, not failure.** `CONFIG_ESP_CONSOLE_UART_NUM=-1` means no 2nd-stage logs on UART. ROM-only output after `entry` does NOT mean a dead flash — verify with `esptool read_flash` before tearing anything down.
- **Screenshot framing is byte-exact.** `screenshot` (no args) suspends the console reader and streams `BMPX` + LE32 size + raw BMP via `usb_serial_jtag_write_bytes` (no CRLF translation). Host: wait for `streaming`, read magic, size, exactly size bytes. A modal on screen blocks the worker, so the bare streaming `screenshot` is handled by the console-reader task via `modal_console_command` and DOES capture an open modal (the `screenshot <file>` form still runs on the worker). `tools/harness/grab_screenshot.py --port --out --crop-transcript` is the reference loop; convert BMP→PNG with Pillow to view.
- **`send`/`receive` protocol.** `receive <path> <size> [/crc]`: device prints `=== RX READY ===`, host streams chunks, device echoes `RX <cumulative>`, optional LE32 CRC-32 trailer, closes with `=== RX DONE ===`. `send`: `SDFX` + LE32 + raw + CRC-32 + `=== TX DONE ===`. `tools/harness` + `apps/companion/push_sd.py` implement the host side; do not reimplement it per task.
- **Panic triage in order.** (1) Capture the full `Backtrace:` line. (2) Decode with `riscv32-esp-elf-addr2line -e build/p4minishell.elf -f -C <pcs>` (rebuild first — PCs are only valid for the flashed ELF). (3) The worker task (`shell_cmd`) in `lv_obj_update_layout` means an unlocked LVGL call from a non-LVGL task — see M39. Panic markers to scan logs for: `Guru Meditation`, `Backtrace`, `assert failed`, `abort()`, `Task watchdog`, `Stack protection`.
- **Modal input routing over serial.** While a modal is open, serial lines go to `modal_handle_serial_line`, never the dispatcher: `dialog y`→0, `list 2`→index, `ask myname`→`ASK_RESULT`. `ask` needs the `serial_answered` guard (M37) so close does not clobber the answer with the empty textarea. The console reader (`shell.c`) MUST NOT queue a line while `modal_is_active()`: the worker is blocked in the modal, so a queued line cannot run until it closes, and a burst overflows the command queue and drops input (including the modal's own quit line) — route it to the surface and drop it there. The bare streaming `screenshot` is claimed first by `modal_console_command`.
- **Command queue payloads live in PSRAM.** `command_request_t` is one `P4_CONFIG_COMMAND_BYTES` (4096) block per queue slot; `shell_execute_command_async` allocates it with `heap_caps_malloc(MALLOC_CAP_SPIRAM)` (internal fallback) and the worker frees it with `heap_caps_free`, so a burst never fragments the internal DMA-capable heap. Queue depth `P4_CONFIG_COMMAND_QUEUE_DEPTH` (32). A full queue still drops loudly after `P4_CONFIG_COMMAND_QUEUE_SEND_TIMEOUT_MS`; the modal rule above is what keeps that from happening in practice.
- **Alarm checker is lazy.** `alarm_init()` runs on the first `alarm`/`cal` command, NOT in `command_init()` — eager start fragments the DMA heap before `usb_init()` and breaks USB HCD bring-up (M38, A/B-verified). Never move it earlier.
- **Port discipline for agents.** One holder per port: check `Get-Process python*` + command lines before opening; never fight another session for COM11. Detached builds go via `Start-Process idf.py build` with log redirect + poll; never `idf.py monitor` (it grabs the port).
- **Generated `sdkconfig` goes stale.** If a `sdkconfig.defaults` symbol shows "not set" in generated `sdkconfig` (e.g. `CONFIG_LV_FONT_UNSCII_16`), delete the generated file and rebuild — but back it up first; machine-local tweaks live only there. This repo sets `git config core.autocrlf false` (mixed LF/CRLF tree); do not re-enable it or every file churns.
- **Managed-component patches evaporate** on `idf.py update-dependencies`. The BSP + font diffs live in `tools/managed_patches.patch`; re-apply with `tools/reapply_managed_patches.ps1` (`-Check` dry-runs). The font file previously hid syntax errors behind a disabled guard — a newly enabled managed file MUST get a clean full build before anything else.

### Settings / Security / Form Rules (v0.38.x Preferences pass)
- **CONFIG.SYS is the ONE scalar-preference store.** The only writer is the `config`
  machinery (`config_directive_upsert` + `config_write_file`, exposed as
  `config_persist_set()` in `config_cmd.h`). Every owning command's `/save`
  (theme, font, header mode, cursor, timezone, owner, security). The OSK page is
  deliberately NOT persisted: the touch keyboard always starts in the letters
  page (`KEYBOARD_MODE_TEXT_LOWER`) on boot, and every ready-made modal resets it
  to letters in `surf_create_container()` (the editor owns the Nav page). Never
  restore a saved OSK page at boot.
  MUST persist through `config_persist_set`, never a private file. `sd:/APPS/SHELL.INI`
  is legacy: read once as a fallback (`config_get_saved` first), never written.
  `config /b` (and `config <KEY> /b`) is the machine-readable listing for the
  Preferences app. Do NOT add a second settings registry or a native Preferences GUI.
- **The Preferences GUI is a batch app.** `apps/companion/SET.BAT` drives the
  owning shell commands only; it owns no settings file. `LIB.BAT :load_settings`
  is a no-op (boot restores from CONFIG.SYS). Add settings by adding a directive
  in `boot.c` + a `config_persist_set` call in the owning command, then a SET.BAT
  page. Batch menu indices are 0-based (list ERRORLEVEL); modal **serial**
  selection is 1-based (index+1) - a test-harness gotcha.
- **`form`** (`modal_surf.c`) is a general multi-field modal primitive
  (`text|password|check|select|range`, values bound to env vars, `/t:secs`).
  It is a shell primitive, not a Preferences special case. New full-screen
  surfaces stay `modal_surface_t` on the shared runtime.
- **Device security** (`security_commands.c`): owner + PBKDF2-SHA256 salted
  passcode hash + conceal policy all live in CONFIG.SYS (`OWNER_*`/`SECURITY_*`).
  A passcode + `SECURITY_BOOTLOCK=on` locks the dispatcher; the gate
  (`security_command_allowed`) is checked at the top of `shell_execute_command_core`
  with a tiny allowlist. Boot scripting runs before the lock engages, so
  CONFIG.SYS/AUTOEXEC are never blocked. `db /reveal`, `gfind`, and `export` must
  consult `security_can_reveal_private()`/`security_conceal_mode()`. Recovery is
  deleting the `SECURITY_*` lines on the SD card.
- **Passcode/owner config hooks**: `security_init()` runs in `command_init()`;
  `security_engage_boot_lock()` is called at the end of `boot_script_apply()`.
  Passcode entry uses `modal_ask_run(..., password=true)` for the masked field +
  on-screen keyboard (touch-first); `shell_read_line_hidden` also works (fixed,
  see the console CRLF rule below).
- **Console CRLF artifact (fixed).** The USB-Serial-JTAG console VFS maps CR to
  LF, so a host `...\r\n` arrives as TWO LFs: the first ends the command line,
  the second is a stray empty line. That stray LF used to be forwarded into the
  next key wait and satisfy it immediately — `set /p`, `set /p /P`, `pause`,
  `choice`, `crypt /ask`, and `shell_read_line_hidden` would all return an empty
  line. The console reader now timestamps the last completed line
  (`line_done_us`) and drops any leading LF that arrives within
  `line_artifact_grace_us` (100 ms), in BOTH the command and key-wait paths.
  Keep that guard when touching `shell_uart_console_task()`; do not "simplify"
  it away. Verified on COM3: 5× echoed and 5× hidden `set /p` loops capture,
  and `crypt lock|unlock /ask` (hidden) round-trips.




---

## MS-DOS-inspired features (v1.3.2)

Five features adapted from MS-DOS source code analysis, filtered for ESP32-P4 viability:

### 1. Centralized error message table
- components/batch/error_strings.h / .error_strings.c: compact error_entry_t array mapping ERR_* codes to human-readable strings.
- batch_set_errorcode(int) / batch_get_errorcode(void) track the last specific error (distinct from the DOS-style errorlevel).
- %ERRMSG% keeps its documented short status word from ERRORLEVEL ("success"/"error"/"usage").
- %ERRCODE% virtual variable exposes the raw int code (additive).
- Auto-default in batch_set_errorlevel(): level 0 → ERR_BASE_OK, 1 → ERR_BASE_ERROR, 2 → ERR_BASE_USAGE (only overwrites a stale code, never a fresh one).

### 2. Self-healing command worker
- command_worker_self_heal() in components/command/command.c: validates the worker task handle, queue, and task state at boot.
- Returns 0 (healthy), 1 (repaired queue), -1 (fatal: task dead).
- Called from command_init() right after the worker task is created so init-order failures surface as ESP_LOGE.

### 3. Pattern-based job management
- command_bg_find_pattern() in components/command/command.c: DOS-style wildcard (*, ?) matching over active bg job names via shell_wildcard_match().
- shell_command_taskkill() falls back to pattern matching when command_bg_find() returns no exact match.
- Reports "stopped N jobs" or "no job matched 'pattern'" with proper errorlevel.

### 4. Graceful degradation cascade
- p4heap_alloc_cascade() in components/p4heap/p4heap.c: walks PSRAM → internal RAM → DMA-capable, logging a warning at each degradation step.
- pool_out receives the pool that succeeded (MALLOC_CAP_ESP32*) for diagnostics.

### 5. Lightweight internationalization
- components/shell/locale.h / .locale.c: locale-aware date/time/number formatting with four locales (US, UK, DE, FR).
- locale command: locale shows current + samples; locale US|UK|DE|FR sets; locale list enumerates.
- %DATE% and %TIME% keep their canonical "MM-DD-YYYY"/"HH:MM:SS" forms; the locale command formats its own samples.

### Build notes
- batch/CMakeLists.txt: added error_strings.c to SRCS (batch already REQUIRES shell, so no
  separate PRIV_REQUIRES is needed for locale.h).
- shell/CMakeLists.txt: added locale.c to SRCS (shell stays a leaf: it does NOT require batch).
- error_strings.c lives in batch/ (not command/) so its ERR_* table is reachable from the
  batch virtual-variable expansion without a layering inversion.

### Bulk tables, BSS, and the ESP-IDF install (CRITICAL)
- **Never edit the ESP-IDF install.** An earlier change moved all application `.bss`
  (including `.sbss`) into PSRAM by patching `esp_system/ld/ld.dram.sections` in the local
  ESP-IDF tree. That is a global, out-of-repo build hack: the app then has a NOLOAD PSRAM
  segment with no loadable PSRAM target, so the bootloader never brings PSRAM up and the
  app faults while zeroing `_bss_start_high` — a reset loop (the board looks "bricked" and
  the USB-serial console re-enumerates instead of booting). The fix is always repo-side.
- **Bulk tables live in PSRAM, never in `.bss`.** Internal SRAM (sram_low/sram_high) is the
  scarce boot resource. Fixed-capacity tables (the event-bus topic/subscriber pools, the
  state-machine pool, the HTTP cookie jar, browser history/bookmarks) are allocated once,
  lazily, through `p4heap_calloc_any()` (PSRAM-first, internal fallback) rather than as a
  static array. Keep new bulk tables out of `.bss` the same way.
- **Do not add a `linker.lf` that reroutes `bss`/`sbss`.** ESP-IDF only applies a component
  fragment declared via `LDFRAGMENTS` in `idf_component_register`, so such a file is inert
  at best and a global foot-gun if it is ever wired up.
- **The async boot-script task competes with `networking_init()` for internal RAM.** The
  `bootscript` task (`components/boot/boot.c`, 16 KB internal stack) runs AUTOEXEC.BAT so a
  slow script never blocks the mounting task; the idle task reclaims its stack only after it
  self-deletes, which can overlap the C6 bring-up. `main.c` therefore calls
  `boot_wait_script_idle()` before `networking_init()`, and the Wi-Fi bring-up task creation
  retries briefly (`networking_start_task_retry()`). When adding a boot-time internal-RAM
  consumer, keep this ordering/settling in mind — a failed `xTaskCreate` here silently drops
  Wi-Fi (and the C6 SDIO DMA scratch buffer) for the whole boot.

### Harness and browser findings (2026-10-19, hardware pass)

- **Suite contract is single-board and synchronous.** `runner.py` calls `run(dev, ctx)` and
  `Device` exposes `run()`. The committed `s11_chat.py` used `await dev.cmd(...)` /
  `async def run(dev_a, dev_b, ctx)` and killed every full sweep; it is now a single-board
  verb-surface suite, and the real host<->peer exchange lives in `tools/chat_test.py`
  (two `Device` sessions over the bench AP). Do not reintroduce async/`cmd` suites.
- **Bench Wi-Fi credentials are local-only**: `tools/wifi_local.json` (`{ssid,password}`),
  git-ignored and read by `p4test.local_config.wifi_credentials()`; live checks skip cleanly
  when it is absent. Never commit a bench password.
- **Website rendering is assertable headlessly and on-device.** `browser_render_html(html,
  base_url)` (command.h) is the one render entry the networked `browser <url>` also uses;
  `tui_page_get_cell()` + `tui dump [from] [to]` expose the logical page. The focused suite
  `tools/suites/s17_browser.py` serves crafted HTML from the board's own `httpd`
  (`http://admin:p4mini@<board-ip>/RENDER.HTML`) so no external site is needed. The pure
  renderer is unit-tested in `test/main/test_browser.c`.
- **Browser persistence must use the storage layer.** `sd:/` is a *storage resolver* alias,
  not a VFS mount (the SD mounts at `/sdcard`); a raw `fopen("sd:/...")` silently fails.
  Browser history/bookmarks now read through a guarded `shell_sd_begin` session and write
  through `storage_write_text_file()` (atomic). Files live at `sd:/BROWSER.HIST` /
  `sd:/BROWSER.BOOK`.
- **Browser Basic auth is the standard `user:pass@` URL form**, split by
  `browser_split_userinfo()` and passed to `networking_http_get_ex()`; no extra switch and no
  second HTTP path. httpd's compile-time auth is `admin`/`p4mini`.
- **`dom_get_text()` used to recurse onto a shared `static char buf[4096]`** (overlapping
  memcpy / self-copy). It now appends through `dom_collect_text()`; keep headless text
  extraction off a single shared buffer if it ever needs re-entrancy.
- **`tui_viewport_init()` frees the previous page before reallocating** — the browser re-inits
  per load, so an unconditional alloc leaked a full 80x200 page per fetch.
- **Locale number grouping is counted from the right** (`locale_format_number`); a left-anchored
  group is wrong (`1234,567`). Covered by `test_locale_number_thousands_separator`.
- **Config drift found and fixed:** `P4_CONFIG_COMMAND_TASK_STACK` was once 16384 in the header
  while `p4minishell_config.yaml` documented 32768. The current value is **28672 (28 KiB)** in
  both, the size the browser fetch+DOM+render path and the C6 hosted bring-up were balanced
  at; changing it needs high-water proof on both boards. Keep the header and yaml in lockstep.
- **`CONFIG_ESP_TIMER_TASK_STACK_SIZE` is 4096.** IDF's 3584 B default overflows
  when the `esp_timer` task runs the c6ota progress bridge (`c6ota_host_*` -> `snprintf("%s")`);
  4096 keeps a margin over that default. `sdkconfig.defaults` and `test/sdkconfig.defaults`
  set 4096.
- **Open resource conflict (needs a dedicated pass):** the 28 KiB command worker that the
  browser path needs competes with the C6 hosted-SDIO bring-up for internal RAM (with 16 KB the
  browser stack-faults in `dom_parse`; with 28 KiB the C6 can stay "ESP-Hosted probe is still
  running" and Wi-Fi never associates). The right fix is to shrink the DOM/CSS render stack
  (bounded parser recursion / no per-level text scratch) so the worker can return to 16 KB.
  Also, the EV BSP mounts SD with `max_files = 5`; long httpd+browser sessions can exhaust the
  FATFS descriptor pool (`vfs_fat: open: no free file descriptors`) during a `receive` push —
  raise the mount limit or find the descriptor holder.

---

## v1.4.0 campaign findings (2026-10-19)

This cycle closed the browser/showcase work and the batch-app feature sweep.
The notes below are the durable "why", so a later change does not reintroduce
the same failure.

### Memory budget is the cross-cutting constraint

- The command worker runs on **internal** RAM (it performs flash/NVS writes;
  a PSRAM stack is inaccessible during a cache-disabled flash write). Its stack
  is a **28 KB static .bss** block. 32 KB made the boot-time
  `sdmmc_allocate_aligned_buf`/C6 hosted probe fail (`not enough mem`); 16/24
  KB overflowed deep batch apps (APPLIB gosub, BOUNCE, MOOD).
- The budget only works with all of these together:
  - browser CSS ruleset (~28 KB) moved to PSRAM (`browser_render_html`);
  - `dom_parse` depth bounded (64) and `dom_collect_text` recursion bounded by
    that depth;
  - SD history save moved off the `esp_timer` task to a one-shot PSRAM task
    (`command_history_persist_task`, 8 KB), so
    `CONFIG_ESP_TIMER_TASK_STACK_SIZE=4096` is safe (`esp_timer` high-water
    dropped to ~0.5 KB);
  - Wi-Fi init task 10 KB (8 KB overflowed by ~0.5 KB on Tab5; 12 KB no longer
    fits next to the 28 KB worker);
  - APPLIB probe invoked conditionally (`if "%P4_APP_FEATURES%"=="1" gosub ...`)
    so it adds no batch frame when disabled.
- Do not make the worker stack lazy/heap-allocated: after boot the largest
  contiguous internal block was ~22 KB, so a 28 KB `heap_caps_aligned_alloc`
  fails (measured). The static reservation is intentional.

### Browser

- `browser_render_dom` used a LIFO stack but pushed siblings first-to-last,
  drawing every page **bottom-up**. Push `last_child` via `prev_sibling`.
- `dom_parse` only looked for `head`/`body` among root's *direct* children.
  A normal `<html><head>…</head><body>…</body></html>` left `tree->body` NULL,
  so the renderer walked the whole tree and printed `<title>` + raw `<style>`
  CSS as page text. Resolve both with `dom_find_first_by_tag` before falling
  back to the root.
- `browser` now enters TUI mode on first render. Before, it filled the page
  buffer but `tui_page_render()` returned early when `s_cells` was NULL, so the
  command looked like a no-op on screen while `tui dump` saw the page.
- Local paths are first-class: `browser sd:/WEB/INDEX.HTML` reads the file
  through the storage path resolver and renders it with no AP/httpd. This is
  the deterministic showcase path (`s20_website`).

### Screenshot of a TUI page

- `screenshot` printed "capturing…" and called `shell_transcript_flush_now()`
  **before** the snapshot; both repaint the transcript over the TUI page, so a
  browser capture showed the shell. It now prints nothing before the snapshot
  and skips the transcript flush while `tui_is_active()`.

### httpget / cookies / locale / JS

- `httpget` gained `/h:NAME=VALUE`, `/post NAME=VALUE`, `/stream [file]` and
  `/cookie [clear]`. The cookie jar captures `Set-Cookie` in
  `HTTP_EVENT_ON_HEADER`, scopes by request host, applies `Cookie`, and
  persists at `sd:/HTTPCOOK.TXT` (dirty-tracked).
- `networking_http_request_internal` now zeroes the result **before** every
  early return. A failed request previously left `result` uninitialized and the
  caller's `networking_http_result_free()` corrupted the heap.
- Streaming now honours `user:pass@` Basic auth and rejects non-2xx statuses.
- Locale persists through `config LOCALE=` / CONFIG.SYS and is re-applied at
  boot via `locale_parse()` (names and numeric codes).
- `js eval/run/call` were off by one: the subcommand token was prepended to the
  script / used as the filename. Dispatch now narrows argv. The QuickJS runtime
  is created on the main task but used on the worker, so `JS_UpdateStackTop()`
  is called before each eval; script paths go through `shell_fs_resolve_path`;
  an undefined result no longer prints `undefined`.

### Audio / I2S (memory-pressure interaction)

- `esp_codec_dev` reconfigures the I2S slot on every open; on a fragmented DMA
  heap the descriptor reallocation fails, IDF leaves a NULL descriptor, and the
  following enable faults. Three fixes:
  1. `audio_dma_room_for_playback()` refuses playback with a clear message when
     the DMA heap cannot hold the descriptors (no crash);
  2. the managed codec skips an identical format reconfig and keeps
     `in_fs`/`out_fs` across close so a second identical tone does not
     reallocate (`tools/managed_patches.patch`);
  3. the BSP deletes both I2S channels on a failed init so a retry starts
     cleanly instead of hitting the "already initialized" early return with a
     half-initialized channel.

### Trash

- `storage_trash_enforce_limits` used to delete one victim per full re-walk and
  re-read every `.meta`. A bin near the 7-day age limit made one `del` take
  tens of seconds. It now does one `readdir`+`stat` pass, sorts by the epoch in
  the entry name, and deletes the computed victims in one batch.

### Harness

- `Session.run` resends its sync marker (every 2 s, bounded) and filters tag
  lines: slow commands (trash drain, network) could swallow the one queued
  marker.
- `s17`/`s18` wait for two consecutive `connected: yes` samples with a real
  `ipv4:` line (DNS lines are not an address) and do not re-issue `wifi
  connect` while waiting (that resets the watchdog backoff).
- `s18_http` uses loopback after httpd is up, retries a fetch once under the EV
  board's tight heap, and treats a missing AP as a note (s11 gates Wi-Fi).
- `s20_website` renders/captures the offline showcase.
- `apps/app_manifest.py` is the single deploy list; `push_apps.py`,
  `companion/push_sd.py` and `s14_apps.py` all import it.

### Bench note

- The `camera` AP was intermittent during the final sweep (RSSI -75…-84,
  repeated `watchdog: retry`). Wi-Fi-dependent suites were re-run; feature
  results above are from runs where the link held. This is environmental, not
  a firmware regression.

### Managed-component patches

`tools/managed_patches.patch` records the vendored changes:
browser/audio codec (`audio_codec_data_i2s.c`), the EV board BSP
(`esp32_p4_function_ev_board.c` I2S cleanup), the USB HID host (`hid_host.c`:
an enumerate failure no longer aborts the firmware, and the uninstall path no
longer removes a device that was never inserted), plus the pre-existing LVGL
patches. Re-apply after `idf.py update-dependencies`.

**Known stale hunk:** the patch's `esp32_p4_function_ev_board.h` hunk is
obsolete - the vendored BSP now ships those `board_config.h` / `BOARD_CFG_*`
changes itself, so `git apply --check` fails on that file. Drop that hunk (and
re-record the rest with `git diff`) when the dependencies are next updated.


## v1.4.1 campaign findings (2026-10-21)

### F53 root causes (all fixed)

- **The visible trim marker was an emergency valve, not a leak:** 384 LVGL
  spans (~80 B internal each) plus the window rows were the dominant internal
  consumer. After a long pkg/batch sweep free internal could reach ~500 B and
  the next open aborted in newlib __sfp. The cap is now 64 spans/40 rows,
  the trim is silent and only below 2 KB, and it rebases or drops link rows.
- **cls never cleared click regions** (shell_transcript_clear_click_regions
  existed but had no caller), so ui link 0 could fire an earlier suite's
  command. shell_transcript_reset now clears them; ui links /clear is an
  explicit automation reset.
- **LVGL timer callbacks were poisoned (MEPC 0xcececece)** because editor
  open/close and serial-line handlers called lv_async_call from worker/serial
  tasks without the LVGL port lock, and the cursor timer was deleted/recreated
  across sessions. All editor async calls now run under the recursive port
  lock (editor_async_call); the cursor timer is persistent and paused.
- **The editor's SD bounce buffer (4 KB DMA) can fail after gfx/plot** (DMA
  largest ~148 B). A 128-byte dynamic fallback keeps load/save working. A
  static .bss fallback is NOT safe (not guaranteed DMA-capable on P4) and was
  removed; a boot-time 512 B reserve starved I2S and was also removed.
- **I2S init can fault after a failed descriptor allocation.** The audio path
  now gates on 9 KB largest/10 KB free DMA before sp_audio_codec_speaker_init
  and refuses muted. Tab5's fresh-boot DMA pool is only ~3.4 KB, so audio is
  unavailable there while the C6/USB stack owns the pool; COM3 (~11.8 KB) plays.

### Harness

- The runner measures mem.internal/mem.dma.free before each suite and
  starts memory-sensitive areas from a clean boot (editor, input-ui,
  power-audio, apps, browser, http; always for those, plus adaptive below
  12 KB/9 KB). SD files persist across the reset.
- s17 fetches the render fixture over loopback (the bench camera AP resets
  sockets); s10 clears links explicitly and checks the preview line-wise;
  s09 sweeps crash files, normalizes surfaces, retries the unnamed save-as and
  screenshots. s08 diagnostic memnotes were removed after localization.
- s06 no longer leaves per-section mem notes; the batch heap story is in
  ugs.md/this file.

### Screenshots

- Curated images live in docs/assets/ and per-run captures in
  screenshots/regression/. The browser website remains the showcase. The
  on-screen [history trimmed under memory pressure] marker is gone from all
  new captures.
