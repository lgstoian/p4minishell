# AGENTS.md - start here

This file is the orientation page for any AI agent (or new contributor) working
in P4MiniShell. Read it, then follow the pointers. It is the companion to
[`ai-context.md`](ai-context.md) (the working agreement) and
[`architecture.md`](architecture.md) (the system views).

---

## 1. The 60-second orientation

| I want to... | Read |
|--------------|------|
| Know the rules before touching code | [`ai-context.md`](ai-context.md) §0 Ground rules, §Hard Rules, §Module Layering Rules |
| Check the license before copying anything | [`licence.md`](licence.md) (MIT project; Apache-2.0 third-party table) |
| See the system shape | [`architecture.md`](architecture.md) |
| Find a module and what governs it | [`BREADCRUMBS.md`](BREADCRUMBS.md) + `breadcrumbs.json` |
| Change a command | [`command.md`](command.md) |
| Use the password manager (vault, TOTP, CSV import/export, backup) | [`vault.md`](vault.md) |
| Change the batch language | [`batch.md`](batch.md) |
| Change the DOS visual direction (CP437 grid, box panels, palette, bitmap font, status bars) | [`documentation.md`](documentation.md) §"Rendering" + [`readme.md`](readme.md) "HTML examples and screenshots" |
| Change emoji, colour, alpha or a TUI/HTML surface | [`documentation.md`](documentation.md) §"Rendering: colour, alpha and emoji" |
| Add/change a native app | [`ABI.md`](ABI.md), [`SDK.md`](SDK.md), [`docs/native_packaging.md`](docs/native_packaging.md) |
| Touch hardware (pins, buses, display, audio, power) | [`schematics.md`](schematics.md) first |
| Add a board | [`PORTING.md`](PORTING.md) |
| Understand the test ladder | [`harness.md`](harness.md), [`test/README.md`](test/README.md) |
| Run the tests without boards | [`harness.md`](harness.md) §2.2 (host unit lane, `test/host/`) |
| Understand a host tool | [`tools/README.md`](tools/README.md) |
| Report/track a bug | [`bugs.md`](bugs.md) |
| Cut a release | [`release.md`](release.md) |

**Layer order (dependencies flow one way):**
`main -> command -> batch -> storage -> shell -> leaf -> app`.
The only upward edges are inverted through registration tables; never add a
trampoline.

---

## 2. Machine-readable comments (breadcrumbs for agents)

Every component's primary header carries a compact, machine-readable tag block
(`@module`, `@layer`, `@domain`, `@provides`, `@status`, `@test`, `@hard-rule`).
It is plain Doxygen - no `// AI:` prefix - and it is the single source of truth
for the navigation map. The vocabulary and rules are in
[`docs/comment-tags.md`](docs/comment-tags.md).

```powershell
python tools/comment_index.py --write     # validate + refresh comment-index.json
python tools/breadcrumbs.py --write       # refresh breadcrumbs.json + BREADCRUMBS.md
python tools/breadcrumbs.py --for components/shell/shell.c   # where am I?
python tools/breadcrumbs.py --layer shell                     # what is in this layer?
```

When you add or rename a component, tag its primary header and regenerate both
artifacts in the same change.

---

## 3. Leave a trail (agent activity breadcrumbs)

An agent session should leave a short, machine-readable trail so the next agent
(or a human) can follow what was touched and why. Record it as you finish a
task:

```powershell
python tools/agent_trail.py record --task "add breadcrumb verb" `
    --files components/command/breadcrumb_commands.c `
    --summary "added the breadcrumb verb + pure formatter" `
    --breadcrumb components/command
python tools/agent_trail.py list          # recent entries
python tools/agent_trail.py summary       # grouped by module
python tools/agent_trail.py export-md     # write .agent/AGENT_TRAIL.md for the next agent
```

The trail is stored in `.agent/trail.jsonl` (git-ignored). `--files git` records
the currently modified files from `git status`.

---

## 4. Never ship a false green

A test that passes without asserting anything is a defect, not a pass. The
static guard scans the Unity suite and the host suites for vacuous tests,
declared-but-never-run tests, tautological assertions, and zero-check suites.
The gallery has its own identity gate plus a red canary, so a shell screenshot
cannot be published as an app image:

```powershell
python tools/green_guard.py            # scan; non-zero on any error
python tools/green_guard.py --strict   # warnings become errors
python tools/gallery_audit.py          # gallery PNG identity + uniqueness
python tools/gallery_audit_selftest.py # red canary: the identity guard must go red
```

The runner also treats a zero-assertion `Checklist`/`SuiteResult` as a failure
at run time, so a vacuous suite can never report green. Run the guard before
committing test changes; `release.md` gates on it.

For v1.7.3, the hardware-free pre-gate set also includes the real-code host
gates — `tools/config_yaml_gate.py --check/--self-test`,
`tools/host_batch_run.py --check`, `tools/host_webapp_gate.py --check`,
`tools/host_browser_gate.py --check` (real renderer, 18 fixtures),
`tools/host_browser_app_gate.py --check` (15 wiring checks),
`tools/host_browser_verdict_gate.py --check/--self-test` (12-line contract),
`tools/host_tui_gate.py --check`, `tools/host_modal_gate.py --check`,
`tools/gfx_toolkit_test.py --host`, `tools/indexed_proof_gate.py --check/--self-test`
(320x200x256 canvas proofs), `tools/host_apps_gate.py --check`,
`tools/host_app_coverage_gate.py --check` (29 launch apps + APPLIB / 14 rendered proofs / 16 documented non-headless),
`tools/host_js_gate.py --check` (real QuickJS), `tools/host_mcp_gate.py --check`,
`tools/host_power_ext_gate.py --check`, `tools/host_usb_gate.py --check`,
`tools/host_pim_gate.py --check`, `tools/host_spreadsheet_gate.py --check`
and `tools/host_stubs_gate.py --check`
(21 apps, 659 host assertions, 47 honest hardware SKIPs, 35 app-gate canaries),
plus the v1.7.3 diagnostics gates — `tools/p4diag.py --self-test` (47 canaries),
`tools/host_diag_gate.py --check/--self-test`, and
`tools/coverage_gate.py --check/--self-test` (component coverage registry) —
and the board diagnostic suites `s31_panel_truth`..`s34_shell_display` plus the
`p4diag` `apps` probe (see [`harness.md`](harness.md)).
The visual proof gates — `tools/make_web_screenshots.py --check` and
`tools/visual_proof_gate.py --check` / `--self-test` — check the DOS-presentation
proof PNGs (box borders, palette, ink bands, distinct signatures, red canaries).
They compile or drive shipped code, never a fake backend, and a pass is never
hardware sign-off (`harness.md` §0/§2.2). The app transcript baselines
(`tools/appdiff/baseline/*.transcript.txt`) were re-baselined on board in
v1.7.3 (20/20 apps, 0 diffs); re-run `tools/appdiff.py` after any change to
the `[M-RICH-*]` output.

**P4Sync is hard-tied to the firmware contract.** Every new firmware `sync.*`
capability key or `sync.features` entry must be added to
`tools/p4sync/capabilities.py` in the same change; `tools/p4sync_gate.py
--parity` is the pre-gate that enforces the agreement (firmware source vs host
registry vs the GUI `CommandRegistry`), and `tools/p4sync_release_gate.py
--check` verifies the shipped bundle documents every command. Run
`tools/p4sync_gate.py --check/--self-test/--parity` before committing a
`sync.*` change.

---

## 5. Definition of done

A change is finished only when: firmware **and** `test/` build with zero errors
and zero warnings, the on-board unit suite is green, the affected hardware
behaviour is verified, and the static guards pass. Then reflash the main
firmware. See [`ai-context.md`](ai-context.md) §Hard Rules and
[`harness.md`](harness.md) §0.

```powershell
python tools/green_guard.py
python tools/comment_index.py
python tools/breadcrumbs.py
python tools/harness/verify.py

# Hardware-free pre-gate (Linux/WSL2; also the CI host-unit job)
python3 tools/host_gen_runner.py --check
python3 tools/host_unit_run.py --static
python3 tools/host_unit_run.py --build
python tools/make_web_screenshots.py --check
python tools/visual_proof_gate.py --check
python tools/visual_proof_gate.py --self-test
```
