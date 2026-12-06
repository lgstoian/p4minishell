<!-- SPDX-FileCopyrightText: 2026 Stoian Alexandru -->
<!-- SPDX-License-Identifier: MIT -->

# Webapp render fixtures (host pre-gate)

`tools/host_webapp_gate.py` renders every `*.html` file in this directory
through the firmware's **existing** HTML engine (`components/markdown`:
`dom_parse`, the CSS ruleset/`css_apply` pass and `dom_render_tree`) using the
standalone harness `tools/host/main/host_webapp_render.c`. There is no second
renderer, parser, stylesheet engine or colour model here.

**This is a hardware-free pre-gate only. A pass here is never hardware
sign-off** (`harness.md` §2.2 / ADR-12 still govern). It checks that the shared
render path produces stable text, colour runs and (optionally) pixels on a host
build. Board behaviour remains the on-target unit suite and `p4test`.

## Fixture format

- One self-contained `*.html` file per case: no external URLs, no network,
  no clock, no randomness, no SD/USB references.
- Put page rules in a `<style>` block and/or `style="..."` attributes so the CSS
  pass is exercised. Use `color:` (not only `background-color:`) to produce
  foreground colour runs that `tui dump /a`-style output can assert.
- Keep content inside the 80x25 logical page. Headings, paragraphs, a local link,
  a CSS colour and a `<canvas>` block with fallback content are the minimum
  shape exercised by `hello.html`.
- `<script>` and `onload` are documentation for the browser path. The host
  harness does **not** run QuickJS: it probes the pure `js_canvas` rasterizer
  through its public API and lets the DOM renderer draw the canvas fallback
  child, exactly as a no-script surface does. `modern.html` also documents the
  timer/microtask ordering that the browser's one `timers.run()` pump enforces.
- `modern.html` exercises the one entity decoder (longest named match, legacy
  no-semicolon forms, numeric clamp and C1 remap) and the one cascade
  comparator: (id,class,type) specificity, `!important` and source order.
  `recovery.html` exercises implied end tags (`p`/`li`/`td`), first-duplicate-
  attribute wins, and a source truncated inside a quoted attribute, repaired
  through the bounded PSRAM chunk buffer before the same `dom_parse()` runs.
- The harness emits `webapp.entity ...` and `webapp.cascade ...` lines from
  those same shipped functions; the gate treats them as part of the exact
  baseline and its red-canary self-test rejects a tampered decision/mapping.
- The harness emits a completion marker pair (`webapp.render.begin ...` /
  `webapp.render.end ...`) plus `tui.dump cols=...`, per-row `NNN|text` and
  `NNN@start-end:fg` lines, and `tui.dump.end`. A missing, stale or
  count-disagreeing marker is a hard failure, as is a dump with no rows/runs.
- Seven project-authored synthetic "common webpage" fixtures are also committed:
  `docs_article.html` (documentation), `news_list.html` (news listing),
  `search_results.html`, `product_detail.html`, `login_form.html`,
  `status_dashboard.html` (canvas) and `blog_thread.html`. They are original,
  offline and self-contained; no third-party page, text or image is copied.
  Each emits an ascending 001..025 row/run stream, a `webapp.events handlers=1`
  report, an fg=11 link run and an fg=14 CP437 frame run from the ONE DOS
  palette, and (except the login form) an honest image/canvas outcome line.
  A reversed dump, a head/link-markup leak, a missing handler or an uncoloured
  anchor is a red failure even if the line inventory still matches a baseline.
- Three further indexed-mode cases are committed: `responsive_gallery.html`
  (`srcset`/`sizes` width candidates plus a `loading="lazy"` `data-src` and an
  honest missing source), `picture_card.html` (`<picture><source>` plus a CSS
  `background-image` backdrop) and `canvas_vga.html` (`<canvas>` plus a
  background and a plain `<img>`). Their exact cell-path emission is baselined
  in both host gates. The gates accept one optional `webapp.vga mode=indexed`
  line, assert the 320x200 canvas / 256-entry palette / one
  `gfx_vga_blit_rgb565` quantiser, and reject a missing image, a wrong outcome
  or a duplicate signature. An absent line is an explicit SKIP, not a PASS:
  the indexed-mode renderer is a separate track, and a host pass is never a
  board claim.
- `live_capture.py` is an opt-in developer tool for a board with `P4_WIFI_LIVE`.
  It is not a fixture, not a proof and never runs in CI; it refuses to write
  into `baseline/` or `docs/assets/proof/` so a live capture cannot be mistaken
  for a committed baseline or a published hardware result.
- `pixel.bmp` is the local decoded asset; the `*-missing.bmp` sources referenced
  by the article/news/search/blog fixtures deliberately do not exist, so the
  renderer reports `state=missing` with visible alt text. That is an honest
  outcome, not a missing proof.

## Running the gate

```powershell
# text + optional PNG comparison (default)
python tools/host_webapp_gate.py --check
python tools/host_webapp_gate.py --self-test      # red canary: wrong baseline must fail
python tools/host_webapp_gate.py --update         # regenerate baselines after an intentional render change
python tools/host_webapp_gate.py --no-png         # text only
```

The gate invokes `tools/host/build-win/host_webapp_render.elf` (override with
`--renderer`). That executable is built separately - CMake wiring is not part
of these fixtures - and the gate fails clearly when it is absent. It takes no
serial port and touches no device.

## Baselines

`baseline/<fixture-stem>.txt` is the committed, exact normalised emission:
a `# webapp-baseline-v1 fixture=<name>` header followed by the marker and dump
lines. The header is a staleness guard: a changed tag or fixture name fails the
gate. `--update` rewrites these files from live renderer output - review the
diff before committing it, since a wrong baseline baked by `--update` is a
false green.

A harness may optionally write a PNG (or BMP) frame and announce it with
`webapp.frame path=<file>`. `--update` copies that frame into `baseline/`;
`--check` compares it with the ONE pixel model in `p4test.screenshot`
(imported, never copied), rejects a size/pixel diff, requires visible ink and
uses `p4test.visual` / `p4test.theme_guard` for analytics. PNG comparison needs
`pyserial`, `numpy` and `Pillow` on the host; text-only mode (`--no-png`) does
not. Frames are optional: `hello.html` exercises the text/colour-run path.
