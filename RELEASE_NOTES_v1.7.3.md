# P4MiniShell - v1.7.3

**Diagnostics and renderer-integrity release.** v1.7.3 adds the deep on-board
diagnostics layer, fixes the TUI/gfx/display/shell defects it exposed, and
upgrades P4Sync into the diagnostics workbench.

## Highlights
- **`tools/p4diag/`** - panel truth, display rotation, TUI conformance and
  serial-mirror alignment, gfx conformance and ghost-free present, layout,
  soak, and an `apps` sweep over all **29 launchable `.bat` apps** (HTML, TUI,
  GFX and one-shot emitters). Four new hardware suites
  `s31_panel_truth`..`s34_shell_display`.
- **P4Sync workbench** - module split with `BoardSession`, typed `diag` bridge/
  CLI command (`probes|run|report`), and a Windows WPF **Diagnostics** page
  (List probes, Run probe, Run full profile, result rows, artifacts). Tasks &
  Today page fixed too; all eleven GUI page captures refreshed.
- **Screenshots** - 24 fresh live device app captures (reference apps +
  COMPANION/PIM modules), three live GFXTOOL demo captures (`bounce`, `plot`,
  `rich`, 1280x720 Tab5), and the latest live Wikipedia proof, all published
  through the audited paths.
- **Renderer integrity** - rotated-display gfx ghosting fixed (V34), TUI/HTML
  Latin-1 and named entities fixed (V35), GFXTOOL bounce demo fixed (V36),
  audit 2.4 UI/gfx/display burn-down (V37), guarded redirection data-loss bug
  fixed (V38), unescaped `->` app echoes fixed (V39), and P4Sync GUI/bridge
  wiring fixed (V40).

## Fixed
- **V34** `gfx show` direct VSYNC partial-present staging is disabled on
  rotated panels (logical stride no longer smears the native framebuffer);
  verified with the panel ghost test and `gfx` probe on both boards.
- **V35** TUI cell fonts now cover ISO-8859-1 punctuation/geometric shapes;
  HTML decodes ISO-8859-1 named entities; `dom_presentation` passes the glyphs
  through; `café` renders in the grid, `tui dump` and DOM page dumps.
- **V36** GFXTOOL `:demo_bounce` auto-plays the paddle, respawns on a miss and
  resets after three misses.
- **V37** 26 audit 2.4 UI/gfx/display items closed (modal mutex/statusline/
  timeout, TUI pane/UTF-8/table, transcript windowing, header telemetry and
  notification escaping, gfx3d view-space light + front-face normal).
- **V38** Guarded redirection (`if`/`for`/`while`) only evaluates its
  redirection when the body runs; cold-seed SHEET works on COM6.
- **V39** WRITER/SHOWCASE `->` arrows caret-escaped; no more junk files or
  `redirection: failed` errors.
- **V40** P4Sync GUI DataTemplates/code-behind/CodeBox style/ComboBox bindings
  fixed; `bridge.py` preloads optional `p4diag` before the stdin reader thread
  (Windows numpy import deadlock); page-template/XAML style gates added.

## Verification
- **On-board Unity (COM3 + COM6):** 864 tests, 0 failures, 2 ignored each;
  test app rebuilt from HEAD and both boards reflashed.
- **`p4diag --profile full` PASS on both boards:**
  panel 5/5, display 13/13, tui 30/30, gfx 39/39, layout 44/44, soak 35/35,
  apps 123/123 (29/29 apps) on COM3 (`jc1060p470c`, 600x1024 portrait) and
  COM6 (`m5stack_tab5`, 1280x720 landscape).
- **Host pre-gates:** `p4sync_gate.py` check 64 / self-test 25 / parity 78;
  GUI `dotnet build` 0 warnings, 24 console assertions; `green_guard.py`
  864 tests / 0 errors / 0 warnings; `comment_index.py` / `breadcrumbs.py`
  0 errors; `gallery_audit.py` + selftest pass; `check_assets.py` 0 blobs.
- **Transcript parity:** `appdiff.py` 20/20 apps, 0 diffs.
- **Archives:** firmware + test images for both boards, source zip, SD archive
  and P4Sync Windows zip built and checksummed by `release_cut.py package`.
