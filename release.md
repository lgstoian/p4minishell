# P4MiniShell — Release Guide

The gate to clear **before** a public release, end to end: version freeze,
builds, the verification ladder, artifact packaging (firmware images, SD-card
content, source zip), legal/hygiene, the docs pass, and a sign-off checklist.

This is a checklist, not a second test manual. The mechanics of each step live
in their owning docs and are linked, not repeated:

| Topic | Owning document |
|-------|-----------------|
| Test harness, suites, diagnostics | [`harness.md`](harness.md) |
| Unit-test layout + counts | [`test/README.md`](test/README.md) |
| Hardware bring-up per board | [`PORTING.md`](PORTING.md), [`schematics.md`](schematics.md) |
| Command syntax | [`command.md`](command.md) |
| Change/verification workflow | [`ai-context.md`](ai-context.md) |
| P4Sync host CLI/bridge + Windows GUI | [`tools/p4sync/README.md`](tools/p4sync/README.md), [`apps/p4sync_gui/README.md`](apps/p4sync_gui/README.md) |
| Open defects | [`bugs.md`](bugs.md) |

Current target version: **v1.8.0** (`P4_CONFIG_VERSION_*` in
`p4minishell_config.h`), built on **ESP-IDF v5.5.7** and **LVGL 9.6.1**. The
v1.8.0 cut adds the encrypted vault, the watchdog-safe PBKDF2 path, the
Tab5 ANSI/scroll fixes, the BLE HID keyboard (`vault type`) and `p4sync flash`.
Board verification: on-board Unity **888/0/2 on both COM3 (`jc1060p470c`) and
COM6 (`m5stack_tab5`)** (including `test_p4crypto.c`, `test_vault.c`,
`test_hid.c` and `test_shell_key_fifo.c`), the vault smoke on both boards, the
BLE HID device-to-host typing path (COM3 -> COM6), `p4sync flash` on both
boards, and the `v16_features` / `website` / `p4sync` suites on both boards. With the
lab Wi-Fi connected (`ZTE_T3000_8DE7`), `wikipedia` is **21/21 on both boards
including the live HTTPS render**, and `s11_connectivity` is **23/23**.
`s14_apps` is **185/185 on COM6**, and `s10_input_ui` is
**95/95 on both boards** (the narrow JC input line now asserts the intended
ghost suppression instead of the Tab5 completion). The visual proof gates
(`make_web_screenshots --check`, `visual_proof_gate --check/--self-test`,
`gallery_audit`, `check_assets`) are green, as are `green_guard` 888/0/0,
`config_yaml_gate`, `idf_version_gate`, `host_gen_runner` 402 and
`p4sync_gate` 66/66 + 80/80 + 25/25. The remaining steps are the release
artifacts and a final stamped-firmware reflash before sign-off; the v1.7.6
release history is below.

---

## 0. Release blockers (clear these first)

A public release must not ship with an open HIGH-severity defect. As of the
last campaign:

- **Deferred-hardware items** — features whose on-device acceptance is still
  open in [`changelog.md`](changelog.md): captive portal, TLS `CERTS` store,
  BLE HID host, serial PIM sync, and record editing. The v1.3.0 bring-up round
  exercised some focused paths (portal timeout/TX-cap, CERTS PEM/DER activation,
  BLE mouse), but none has a full acceptance gate; verify them on hardware
  before release or label them **experimental** in the release notes. Do not
  present them as verified. The `sync` USB handshake, the `net` MQTT event
  service with SD outbox, and the batch/redirection DOS-parity rounds were
  **shipped and hardware-verified in v1.3.0** (see [`readme.md`](readme.md))
  and are no longer deferred.
- **No open build warnings** — zero compiler warnings on both boards and the
  `test/` app is a gate, not a goal.
- **No build artifacts tracked in git** — `.gitignore` covers `build/`,
  `build-*/`, `test/build/`, and `test/build-*/`, but directories committed
  before those rules stay tracked and would ship in the source zip (they once
  made it ~367 MB). Untrack them and commit the removal **before** packaging:
  ```
  git rm -r --cached build build-tab5 test/build test/build-tab5
  ```
  (adjust to the build dirs that exist). Confirm with
  `git ls-files | rg '/build|^build'` returning nothing.

---

## 1. Preflight

1. **Working tree** — everything intended is committed and the tree is clean
   (`git status`). Generated files (`build*/`, `sdkconfig.*`, `release/`,
   `screenshots/`, `assets_out/`) are git-ignored and must not be staged.
   (`managed_components/` is tracked and intentionally stays tracked; only the
   source zip omits it.)
2. **Static gates** — no `// AI:` comments, the machine-readable tags are
   valid, the breadcrumb map is current, and no test is vacuous (see
   [`ai-context.md`](ai-context.md) §Audit and Hardening Rules and
   [`docs/comment-tags.md`](docs/comment-tags.md)):
   ```
   python tools/comment_index.py
   python tools/breadcrumbs.py
   python tools/green_guard.py --strict
   python tools/gallery_audit.py           # gallery identity + uniqueness
   python tools/gallery_audit_selftest.py  # red canary for that identity gate
   python tools/host_batch_run.py --check
   python tools/host_webapp_gate.py --check
   python tools/host_browser_gate.py --check     # real renderer: 18 fixtures / 1003 assertions / 27 wiring
   python tools/host_browser_app_gate.py --check # browser app scene + 15 wiring checks
   python tools/host_tui_gate.py --check
   python tools/host_modal_gate.py --check
   python tools/gfx_toolkit_test.py --host
   python tools/host_apps_gate.py --check  # 21 apps, 659 host assertions, 47 SKIPs, 35 canaries
   python tools/host_app_coverage_gate.py --check # 29 launch apps + APPLIB / 14 rendered proofs / 16 non-headless
   python tools/make_web_screenshots.py --check  # DOS web proof PNGs
   python tools/visual_proof_gate.py --check     # palette/box borders/ink/signatures
   python tools/visual_proof_gate.py --self-test # red canaries
   python tools/p4sync_gate.py --check           # P4Sync CLI/bridge: 64 checks, no board
   python tools/p4sync_gate.py --self-test       # 25 P4Sync red canaries
   python tools/p4diag.py --self-test            # 47 board diagnostics pure canaries
   python tools/host_diag_gate.py --check        # diagnostics package + CLI gate
   python tools/host_diag_gate.py --self-test    # diagnostics red canaries
   python tools/coverage_gate.py --check         # component coverage registry (4 gaps)
   python tools/coverage_gate.py --self-test     # coverage red canaries
   python tools/setup_board.py --self-test       # per-board CONFIG.SYS provisioning canaries
   python tools/release_cut.py self-test         # release stamp/build/package canaries
   python tools/host_os_gate.py --check          # os facade: 14 cases / 144 checks, +4 canaries
   python tools/host_power_gate.py --check       # power/sleep: 300 checks, 4 profiles, +10 canaries
   python tools/host_audio_gate.py --check       # audio engine: 179 checks, +23 canaries
   python tools/host_video_gate.py --check       # video/EPUB/archive: 18 assertions, +15 canaries
   python tools/host_engine3d_gate.py --check    # 3D engine: 4 fixtures / 58 assertions, +16 canaries
   python tools/host_all_gates.py                # 104 gates / 50 canaries, board-free
   ```

   These v1.6 host gates and the visual proof gates compile or drive shipped
   code and the one shared pixel model, and open no serial port; a pass is a
   pre-gate only, never hardware sign-off (`harness.md` §0/§2.2). The proof PNGs
   are labelled host proofs, not device captures. P4Sync wraps the **existing**
   USB harness (an agent CLI + JSON-lines bridge; the WPF GUI is only a JSON
   client) and adds no firmware and no second serial/framing engine. On Windows
   its GUI build and console tests are also pre-flight, with the same commands
   as the `windows-latest` CI job (no board, no NuGet packages):

   ```
   dotnet build apps/p4sync_gui/P4SyncGui.sln -c Release
   dotnet run --project apps/p4sync_gui/tests/P4SyncBridge.Tests
   ```
3. **Version freeze** — update, in one change:
   - `p4minishell_config.h` `P4_CONFIG_VERSION_{MAJOR,MINOR,PATCH}` (+ the
     string macro) and `p4minishell_config.yaml` `config_version`;
    - the version stamps in `readme.md`, `ai-context.md`, `harness.md`,
      `test/README.md`, `PORTING.md`, `SDK.md`, `documentation.md`,
      `schematics.md`, `SECURITY.md`, `command.md`, `batch.md`, `architecture.md`,
      `roadmap.md`, `API.md`, `ABI.md`, `editor.md`, `release.md`;
    - `bugs.md` header;
    - move `changelog.md` `[Unreleased]` → `## [vX.Y.Z] — YYYY-MM-DD` and record
      the hardware matrix (board / port / suite result).

   **Automated mechanical cut:** `tools/release_cut.py` performs the whole
   deterministic part of the ritual — use it instead of hand-editing stamps:

   ```powershell
   python tools/release_cut.py stamp            # bump patch; rewrites config,
                                                # every current-state doc stamp,
                                                # P4Sync host constants, changelog
                                                # + release-notes skeletons
   python tools/release_cut.py check            # stamp table + config_yaml_gate
                                                # + p4sync_gate --parity
   python tools/release_cut.py build            # 4 targets, fails on any warning
   python tools/release_cut.py package          # make_release all + sd + manifest
                                                # + SHA256SUMS verify + prune old
   python tools/release_cut.py publish [--dry-run]
   python tools/release_cut.py self-test        # red canaries
   ```

   Edit the generated changelog section and `RELEASE_NOTES_vX.Y.Z.md` before
   `publish` (it refuses a dirty tree, a missing notes file or inconsistent
   artifacts). The hardware steps in §3 are still run by hand.

---

## 2. Build (both boards, firmware **and** test)

One build directory per board; always pass `-DP4_BOARD`. Source ESP-IDF first.

```powershell
. <idf>\export.ps1

# Firmware
idf.py -B build      -DP4_BOARD=jc1060p470c build
idf.py -B build-tab5 -DP4_BOARD=m5stack_tab5 build

# Unit-test app
cd test
idf.py -B build      -DP4_BOARD=jc1060p470c build
idf.py -B build-tab5 -DP4_BOARD=m5stack_tab5 build
cd ..
```

**Expected:** four `Project build complete`; **zero** compiler warnings/errors.
Two CMake notices are expected and benign (an "unexpected files" notice about
the staged `esp32p4_p4_function_ev_board` BSP, and the "Missing kconfig option"
re-run notice). Anything else is a failure.

CI mirrors this: [`.github/workflows/build.yml`](.github/workflows/build.yml)
builds firmware + `test/` for both boards.

---

## 3. Verify (the ladder)

Run in order; details and flags in [`harness.md`](harness.md). Reset the board
with `shell_session.hard_reset()` (already handled by the runners) — never open
a raw serial port.

| # | Step | Command | Pass condition |
|---|------|---------|----------------|
| 0 | Static gates | `python tools/p4test_run.py --static` | green guard + comment index + breadcrumbs all OK |
| 0b | Host unit lane (pre-gate) | `python3 tools/host_gen_runner.py --check && python3 tools/host_unit_run.py --static && python3 tools/host_unit_run.py --build` | up to date, manifest OK, 0 failures. Needs Linux/WSL2; **never** a substitute for step 2 |
| 0c | v1.7 host gates + app/browser/visual pre-gates | `python tools/host_batch_run.py --check`, `host_webapp_gate.py --check`, `host_browser_gate.py --check`, `host_browser_app_gate.py --check`, `host_tui_gate.py --check`, `host_modal_gate.py --check`, `gfx_toolkit_test.py --host`, `host_apps_gate.py --check`, `host_app_coverage_gate.py --check`, `p4diag.py --self-test`, `host_diag_gate.py --check/--self-test`, `coverage_gate.py --check/--self-test`, `host_all_gates.py` (incl. `browser`/`browser_canary`, `visual`/`visual_canary`, `diag`/`diag_canary`, `coverage`/`coverage_canary`) | 21 apps, 659 host assertions PASS, 47 honest SKIPs; `host_all_gates.py` 104 gates (50 canaries, incl. `p4sync`, `os`, `power`, `audio`, `video`, `engine3d`, `lufa`, `diag`, `coverage` and their canaries); webapp gate 19 fixtures / 1040 assertions, browser gate 18 fixtures / 1003 assertions; no serial port, no hardware sign-off |
| 0d | Visual proof gates (pre-gate) | `python tools/make_web_screenshots.py --check`, `python tools/visual_proof_gate.py --check`, `python tools/visual_proof_gate.py --self-test` | DOS palette, CP437 box borders, ink bands, distinct screen signatures, red canaries all pass; host proofs only, no device capture or hardware sign-off |
| 0e | P4Sync CLI/bridge + GUI (pre-gate) | `python tools/p4sync_gate.py --check`, `python tools/p4sync_gate.py --self-test`, `python tools/p4sync_gate.py --parity`; on Windows `dotnet build apps/p4sync_gui/P4SyncGui.sln -c Release` and `dotnet run --project apps/p4sync_gui/tests/P4SyncBridge.Tests` | 64 bridge/CLI checks + 25 red canaries + 78 parity checks; GUI build 0 warnings/0 errors, 24 console assertions; no serial port, no board, no firmware change |
| 0f | Deep diagnostics (v1.7.3) | `python tools/p4diag.py --port COM3 --profile full --out screenshots/diag/<run>`, same on COM6; `python tools/p4test_run.py --boards COM3,COM6 --only s31_panel_truth,s32_tui_render,s33_gfx_conformance,s34_shell_display` | every probe PASS (panel/display/tui/gfx/layout/soak/apps 29/29 apps), `report.json`/`report.md` artifacts written, `s31`–`s34` green both boards; `setup_board.py --check` matches the per-board profile (COM3 portrait, COM6 landscape) |
| 1 | Static checks | `python -m compileall tools apps` | no errors |
| 2 | On-target unit tests | `python tools/unit_run.py COM3 COM6` | `=== All tests completed ===`, 0 failures on both; **refresh `test/README.md` count** |
| 3 | Hardware suites | `python tools/p4test_run.py --boards COM3,COM6 --tier full --fail-fast --retry 1` | merged PASS table (both boards) + no board differential |
| 4 | Host regression | `python tools/regression.py <COMx>` | PASS (release runner) |
| 5 | Boot soak | `python tools/boot_regression.py COM3 20 COM6` | 20/20 clean per board (no panic, one AUTOEXEC, SD ready, no stray W/E) |
| 6 | Transcript parity | `python tools/appdiff.py COM6` | no diff vs baseline (re-baseline only with intent). The v1.7.3 baselines are the 80x25 landscape captures, so run the gate on COM6; 20/20 apps, 0 diffs |
| 7 | Dogfood soak | `python tools/dogfood.py <COMx> --minutes 15` | no anomalies |
| 8 | Visual (optional) | `tools/display_glitch_watch.py`, `tools/led_watch.py` | no BSOD frames / LED table matches |

After flashing the test app, **reflash the main firmware** before the next step.

Steps 3–5 and 7 must pass on **both** boards. Step 5 is the F6/Tab5 hosted-SDIO
storm gate (it counts the storm signatures, not just PASS/FAIL).

**Shorter full sweep.** The full tier is ~2 h+ because `s14_apps`,
`s25_apps_gallery`, `s27_apps_layout` and the live suites are long. Split the
sorted suite list across the two boards and run them concurrently (roughly half
the wall clock; every suite still runs once):

```powershell
python tools/p4test_run.py --port COM3 --shard 0/2 --keep-going --retry 1 --json screenshots/shard0.json
python tools/p4test_run.py --port COM6 --shard 1/2 --keep-going --retry 1 --json screenshots/shard1.json
```

The sharded run gives up the same-suite-on-both-boards differential (each suite
runs on one board); keep an unsharded `--boards COM3,COM6 --tier full` for the
official two-board run, or follow the shards with `--boards COM3,COM6 --tier fast`
for the differential.

---

## 4. Package the artifacts

`tools/make_release.py` assembles the release outputs into `release/`
(git-ignored). The SD content itself is owned by the pushers; the tool sequences
them, never re-implements them.

```powershell
# Merged firmware image per board (from the build dir's flash_args)
python tools/make_release.py bins --board jc1060p470c --build-dir build --test-bin test/build/p4minishell_tests.bin
python tools/make_release.py bins --board m5stack_tab5 --build-dir build-tab5 --test-bin test/build-tab5/p4minishell_tests.bin

# Per-board ESP32-C6 co-processor app images (staged from the C6 build dirs)
python tools/make_release.py c6

# Source zip (tracked files, refetchable managed_components/ omitted)
python tools/make_release.py srczip

# Standalone Windows x64 P4Sync binary + Python bridge/harness bundle
# (self-contained .NET publish; no .NET runtime needed on the target PC)
python tools/make_release.py p4sync

# SHA256SUMS over everything in release/, including the P4Sync zip
python tools/make_release.py manifest

# M5Stack burner package for the Tab5 (validate + stage release/m5burner/)
python tools/make_release.py burner
```

`python tools/make_release.py all` runs bins + c6 + srczip + p4sync + manifest
in one step; pass `--skip-p4sync` on a host without the .NET 10 SDK.

The M5Stack burner (burner.m5stack.com) takes a single merged `.bin` written at
`0x0`. `make_release.py burner` validates the Tab5 image's shape (bootloader
`0x2000`, partition magic `0xAA50` at `0x8000`, app magic `0xE9` at `0x10000`,
16 MB flash), stages it as `release/m5burner/p4minishell-m5stack_tab5-<version>.bin`
and writes `release/m5burner/M5BURNER.json`; `--check` validates without staging
and `--self-test` is the red canary. The upload itself is a post-release browser
step — see [`burner.md`](burner.md).

Artifacts produced under `release/`:

| Artifact | Contents | Source |
|----------|----------|--------|
| `p4minishell-<board>.bin` | bootloader + partition table + app, merged, flash at `0x0` | `make_release.py bins` |
| `p4minishell-tests-<board>.bin` | unit-test app image (when `--test-bin` given) | build + `bins --test-bin` |
| `esp32c6_hosted_slave-<board>.bin` | ESP32-C6 co-processor app image (per board) | `make_release.py c6` |
| `p4minishell-src.zip` | committed source tree minus `managed_components/`, plus `RESTORE.md` (`git archive`) | `make_release.py srczip` |
| `p4sync-windows-x64-v1.7.3.zip` | standalone Windows 11 desktop companion: self-contained WPF GUI binary (`P4SyncGui.exe`), full agent CLI + JSON bridge, the harness modules it imports, launcher, guide and licence | `make_release.py p4sync` |
| `m5burner/p4minishell-m5stack_tab5-<version>.bin` + `m5burner/M5BURNER.json` | burner.m5stack.com package for the Tab5 (single merged `.bin` written at `0x0`, plus the developer-upload manifest) | `make_release.py burner` |
| `SHA256SUMS` | checksums of the above, including the P4Sync zip | `make_release.py manifest` |

The source zip is the committed tree: the P4Sync host CLI/bridge
(`tools/p4sync/**`) and the Windows GUI source (`apps/p4sync_gui/**`) ship in
it. `tools/make_release.py srczip` explicitly excludes the GUI's `bin/`,
`obj/` and `build/` MSBuild outputs and verifies the GUI project files are
present, so a release cannot silently omit the GUI or publish build artefacts.

The P4Sync zip is the **runnable binary artifact** for the GitHub release. It
is published self-contained (no .NET install on the target PC) and bundles the
Python CLI/bridge plus the exact harness modules it imports lazily
(`p4test`, `pim_sync`, `board_ports`, `shell_session`) so the GUI works without
a source checkout. End users need only Windows 11 x64, Python 3 with
`pyserial`, and a board on the matching firmware; `run-p4sync.cmd` starts the
app with `PYTHONPATH` set. The packer verifies required entries and refuses to
bundle `wifi_local.json`, private keys, `__pycache__` or MSBuild `bin/`/`obj/`
outputs. Usage and screenshots are in [`p4sync.md`](p4sync.md).

**Publish the binary to the GitHub release** after tagging (gh CLI, from the
repository root; the tag must already be pushed):

```powershell
gh release create v1.7.3 --title "v1.7.3" --notes-file RELEASE_NOTES_v1.7.3.md `
  release/p4minishell-jc1060p470c.bin `
  release/p4minishell-m5stack_tab5.bin `
  release/m5burner/p4minishell-m5stack_tab5-v1.7.3.bin `
  release/m5burner/M5BURNER.json `
  release/esp32c6_hosted_slave-*.bin `
  release/p4minishell-src.zip `
  release/p4sync-windows-x64-v1.7.3.zip `
  release/SHA256SUMS

# If the release already exists, add/replace only the P4Sync binary:
gh release upload v1.7.3 release/p4sync-windows-x64-v1.7.3.zip --clobber
```

Never publish the raw `P4SyncGui.exe` on its own: the GUI is a bridge client
and needs the bundled Python side to talk to a board. The zip is the artifact.

**Release consistency.** The packer embeds `P4SYNC-BUILD.json` in the zip with
the frozen firmware version, the bridge/contract/GUI-contract sha256 digests,
the bundled GUI exe digest and the shipped command set.
`python tools/p4sync_release_gate.py --check` verifies the bundle against the
release (version, digests, command set vs `tools/p4sync/capabilities.py`, and
that `tools/p4sync/README.md` documents every shipped command); it runs
`tools/p4sync_gate.py --check` and `--parity` too. `--self-test` is the red
canary. A host without the .NET 10 SDK can build with
`python tools/make_release.py all --allow-skip-p4sync --skip-reason "<reason>"`
(recorded in the manifest), but the release gate then reports the skipped leg.
The publish step is wired into [`.github/workflows/release.yml`](.github/workflows/release.yml).

Flash the merged image with a single `esptool write_flash 0x0` (or `idf.py
flash`). The C6 co-processor firmware is flashed separately: push the matching
`esp32c6_hosted_slave-<board>.bin` to the SD root as `esp32c6_hosted_slave.bin`
(with `apps/push_c6.py`, which auto-detects the board) and run `c6ota default`
(see [`coprocessor/esp32c6_slave/README.md`](coprocessor/esp32c6_slave/README.md)).

---

## 5. SD-card file packages

The card is the app store and data volume. The firmware creates the base files
on first boot if absent (never overwriting a user file); the pushers fill the
rest. Layout:

| SD path | Contents | Created by |
|---------|----------|-----------|
| `/CONFIG.SYS`, `/AUTOEXEC.BAT` | Boot config + startup script | firmware first boot (`components/boot`) |
| `/<APP>.BAT` (root) | Launcher shims for the reference apps | `apps/push_apps.py` |
| `/APPS/*.APPINFO` | App metadata for the launcher | `apps/push_apps.py` |
| `/APPS/*.ASSETS`, generated BMPs | Asset manifests + art | `apps/push_assets.py` |
| `/WEB/` | Browser showcase (`INDEX.HTML`, `PAGE2.HTML`, `canvas.html`, `BGIMG.HTML`, `LOGO.BMP`, `PIX.PNG`, `RICH.HTML`) | `apps/push_apps.py` |
| `/EMOJI/` | Sample emoji pack (`EMOJI.INI` + BMPs), optional | `apps/push_apps.py` |
| `/PKGS/<APP>/` | Installable bundles (payload + `.APPINFO` + `.ASSETS`, optional `SIGN=`) | `apps/push_pkgs.py` |
| `/TEMPLATES/*.MD` | Writerdeck templates | `apps/push_templates.py` |
| `/DICTS/*.words` | Spellcheck wordlists (base lists; `user.words` is learned on-device, pulled home with `push_dicts.py pull|merge`) | `apps/push_dicts.py` |
| `/tmp/edit/` | Editor crash files (runtime spill, never shipped) | editor autosave; exempt from `temp clean` |
| `/FONTS/*` | Bundled TTFs (with licenses in-repo) | `tools/make_sd_archive.py` (or copy `assets/fonts/`) |
| `/CERTS/` | User CA trust store (optional) | `certs` command |
| `/esp32c6_hosted_slave.bin` | ESP32-C6 co-processor app image for `c6ota default` (per board) | `apps/push_c6.py` |
| `/DBS/`, `/ALARMS/` | User data (not shipped) | runtime |

Deploy to a board (drives the pushers in the correct order):

```powershell
python tools/make_release.py push <COMx> [--sign NAME.priv.pem]
```

`--sign` adds an ECDSA P-256 `SIGN=` line to each bundle manifest
([`ABI.md`](ABI.md)).

**Complete SD payload archive.** `python tools/make_sd_archive.py` builds
`release/p4minishell-sd-v1.7.3.zip` from the same `apps/app_manifest.py` list
plus templates, dictionaries and the DejaVu reading fonts - the exact tree the
pushers deploy. It is the public "copy to the card root" artifact; every file
is a repository asset, nothing is invented.

**Fresh-card verification (release ritual).** Before the final sweep, wipe the
boards and the card so no stale payload can green the run:

```powershell
config factory                 # board settings back to defaults
format /FS:FAT32 /Q            # SD card, quick format (asks to confirm)
python apps/push_apps.py <COMx>
python apps/push_templates.py <COMx>
python apps/push_dicts.py <COMx>
# FONTS/: copy assets/fonts/DejaVu*.ttf to the card (or extract the SD zip)
```

Then run the full gate on that clean state. The same content can be captured
from a fully provisioned card for archival; the committed source of truth is
the archive tool, not a golden image.

---

## 6. Legal and hygiene checklist

- **Source zip clean** — `git archive` ships tracked files only; confirm the zip
  has no `build*/`, `sdkconfig.*`, `release/`, logs, or screenshots. The vendored
  `managed_components/` (430 MB of the 480 MB tree) is **omitted** to keep the
  download small: `dependencies.lock` pins it and the archive's `RESTORE.md`
  tells the recipient to run `idf.py reconfigure` and then re-apply
  `tools/managed_patches.patch`. The repo still tracks the directory; only this
  artifact leaves it out.
- **Licenses present** — `LICENSE` + [`licence.md`](licence.md) (MIT + the
  third-party table) ship with the source; component `LICENSE`s stay with the
  full tracked tree and arrive again with the components `idf.py reconfigure`
  fetches (`boards/m5stack_tab5/board_bsp/` under Apache-2.0,
  `assets/fonts/` DejaVu/OFL are committed in the zip). Keep `icon/icon.png` (70 MB master)
  out of any bundle — only the derivatives are committed.
- **P4Sync adds no third-party runtime** — the host CLI/bridge uses Python's
  standard library plus the existing pyserial-backed harness, and the WPF GUI
  uses only the BCL and the Windows platform SDK (no NuGet packages). The
  attribution in [`licence.md`](licence.md) is unchanged; WPF/.NET are platform
  SDKs, not vendored third-party code.
- **No secrets** — no production keys, tokens, Wi-Fi credentials, or private
  signing keys in the tree or the zip. Throwaway test keys are generated on
  demand and ignored (`*.priv.pem`); the committed native fixture ships only
  the public half. P4Sync GUI credentials stay in Windows Credential Manager
  (DPAPI fallback under `%APPDATA%`), never in the tree or the zip. `pkg`
  signing keys stay with the distributor. `python tools/secret_guard.py --check`
  scans the tracked tree for a likely credential (PEM key, known token shapes, a
  literal secret assigned to a credential-looking key, an e-mail + password
  pair, or a tracked `.env`/`.pem`/`*credential*`/`wifi_local.json` file) and
  refuses the release if one is present; `--self-test` is the red canary. The
  burner account is provided from the environment or a secret store, never the
  repository ([`burner.md`](burner.md) §4).
- **SPDX headers** on every source file; run the AI-comment sweep again after the
  final doc pass.

---

## 7. Docs gate

- [`readme.md`](readme.md) — version, feature tour, and the Documentation index
  (includes `architecture.md`, `release.md`, `schematics.md`).
- Tutorials (`tutorial_getting_started.md`, `tutorial_batch.md`,
  `tutorial_native.md`, `tutorial_edit.md`) reviewed against behaviour.
- [`PORTING.md`](PORTING.md) / [`schematics.md`](schematics.md) re-synced to the
  boards if any pin/signal/device changed this cycle.
- [`SECURITY.md`](SECURITY.md) current (lock, secrets, TLS, httpd scope).
- `test/README.md` and `harness.md` counts refreshed from the hardware run
  (they drift when new tests land).
- Gallery captures re-checked with `python tools/gallery_audit.py` and
  `python tools/gallery_audit_selftest.py` (the red canary); both are wired into
  `tools/harness/verify.py` as static gates, so a shell screenshot published as
  an app image fails the release.
- DOS visual proofs re-checked with `python tools/visual_proof_gate.py --check`
  and `--self-test`; `docs/apps.md` captions match the distinct DOS screens and
  every web/app proof is labelled as host-generated, not a device capture.
- `roadmap.md` curated (completed work folded into history, open items listed).

---

## 8. Sign-off

Release is ready when **all** boxes below are true:

- [x] Version macros, `config_version`, all doc stamps, and `changelog.md`
      section updated; `bugs.md` header current (2026-12-15; `release_cut.py
      check` PASS).
- [x] Zero build warnings on both boards (firmware + `test/`; `release_cut.py
      build` PASS: four targets, 0 warnings).
- [x] Unit suite green on both boards (2026-12-15: 864 tests, 0 failures,
      2 ignored each on COM3/COM6); `test/README.md` count refreshed.
- [x] v1.7.3 host gates green: `host_all_gates.py` **98 gates, 46 canaries**
      (batch/webapp/browser/browser-app/tui/modal/gfx/apps/app-coverage/p4sync **plus** `os`, `power`,
      `audio`, `video`, `engine3d`, `diag`, `coverage` and their canaries; 21 apps incl. the
      flagship; GUI build + 24 console assertions on Windows).
      `green_guard.py --strict` **864 tests, 0 errors, 0 warnings**;
      `comment_index.py` / `breadcrumbs.py` 0 errors. All are board-free
      pre-gates, not hardware sign-off.
- [x] **v1.6.0 historical hardware record:** on-board Unity green on both
      boards (750 tests, 0 failures, 2 ignored each); BOUNCE measured at
      28.5–29.1 fps with 1–3 dropped frames; live Wikipedia images rendered
      with `P4_WIFI_LIVE=1`; gallery recaptured (`s25_apps_gallery` +
      `gallery_audit.py`); signed native bench payload launched from `.bat`
      with unsigned/tampered refused; appdiff rebaselined (15 apps, 0 diffs
      on both boards); 20/20 boots with 0 panics and 15-minute dogfood 7/7.
      The last completed full-tier run returned `RESULT OK` with every suite
      passing on both boards **but one flaky `apps_gallery` retry on COM3**;
      its MOOD timing budget was calibrated afterwards and not re-proven by a
      clean run. `screenshot_gate` determinism is code-fixed with one observed
      11-frame run but no completed rebaseline + two verification passes.
      These two items are shipped as documented known verification gaps, not
      claimed as green. `CONFIG_ESP_SYSTEM_PMP_IDRAM_SPLIT=n` is required for
      executable mapping; internal SRAM is RWX, mitigated by ECDSA verification,
      fixed ABI/no relocations and `.bat`-only launch.
- [x] Board-free visual proof gates green (`make_web_screenshots.py --check`,
      `visual_proof_gate.py --check` / `--self-test`); web proofs are labelled
      host-generated and `docs/apps.md` captions match the DOS screens. No
      device capture is claimed for them. [`web.md`](web.md) records the
      browser proof origins and the host-vs-live reproduction path.
- [x] Documentation screenshots re-verified (2026-12-13): `screenshot_gate.py
      --update` completed with `determinism: OK`, followed by two plain
      verification passes (`SCREENSHOT GATE OK (11 frames)` each) - the v1.6
      gap is closed. The browser dashboard shot comes from `s20_website`.
- [x] Screenshot set reviewed and **signed off by the project owner** - v1.7.3
      live app/demo/Wikipedia/P4Sync captures refreshed and published at the
      project owner's request (2026-12-15).
- [x] `p4test` full sweep + `regression.py` + `boot_regression` green on both boards;
      v1.7.3 full p4diag profile + `apps` sweep (29/29) + `s31`–`s34` green on both boards.
- [x] F27 is CLOSED (2026-12-13): three consecutive clean full sweeps on both
      boards + dogfood soak recorded in [`bugs.md`](bugs.md) F27, boot soak
      20/20. The genuinely deferred-hardware features (captive portal, CERTS,
      BLE HID host, serial PIM sync, record editing, camera) are verified or
      labelled experimental in the release notes.
- [x] `make_release.py bins/c6/srczip/p4sync/manifest` produced `release/`
      artifacts (including per-board firmware/test images, the
      `esp32c6_hosted_slave-<board>.bin` images and the standalone
      `p4sync-windows-x64-v1.7.3.zip`) and `SHA256SUMS` verifies.
- [x] SD content confirmed on a provisioned card: full `apps` sweep 29/29 on
      both boards and the refreshed live gallery captures run from the card.
- [x] Legal/hygiene checklist complete; source zip clean and verified
      (`RESTORE.md`, no MSBuild outputs, no build dirs).
- [x] Docs gate complete.
- [x] Tag the release commit and publish the artifacts + `SHA256SUMS` +
      `p4sync-windows-x64-v1.7.3.zip` to the GitHub `v1.7.3` release.
