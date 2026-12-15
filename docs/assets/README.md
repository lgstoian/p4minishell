# Public screenshots (`docs/assets/`)

Committed, curated screenshots for the public docs. This folder is the
**only** screenshot location that ships with the repository.

`proof-index.html` is the checked proof index for v1.7.3: it shows
only captures verified by visual inspection and the identity/colour gates, with
host-generated proofs labelled as such. It is not hardware sign-off. The
`web/` subfolder holds byte-identical copies of the **12** committed
`screenshots/web/*.png` browser proofs (the DOS-presentation pages plus the
ESP32 Wikipedia first-screen proof) so the index can display them.

- `screenshots/` (repo root) is scratch from test runs, but it is **not**
  empty: the committed proof sets `screenshots/web/*.png` (12 host proofs) and
  `screenshots/apps/*.png` (14 gallery captures) are tracked, plus `.gitkeep`.
  Never link docs to `screenshots/...`; link the `docs/assets/` copies.
- Everything in this folder is committed: keep it small. Store **PNG only**
  (no 1.8 MB BMPs) at a native capture size of the board used (the legacy
  root set is 1024x600, the refreshed `browser-website.png` and the refreshed
  browser/snake/web app captures are 600x1024 portrait on the JC1060P470C,
  the GFXTOOL demos are 1280x720 landscape on the Tab5, and the rest of the
  v1.7.3 app gallery is 600x1024 portrait on the JC1060P470C), descriptive
  kebab-case names.

## Live proof

`docs/assets/proof/` holds the required live-browser proof: a panel capture of
`https://en.wikipedia.org/wiki/ESP32` rendered over HTTPS on the device, the
matching `tui dump` transcript, and the same app screenshot published as
`apps/web.png`. `s21_wikipedia` stages these under `screenshots/proof/` and
`tools/publish_proof.py` is the only publish path. The live leg is mandatory:
a gate that skips it is a failure, not a pass. The
[browser tutorial](../../web.md) explains the host proof vs live board proof
distinction and how to reproduce both.

## App captures

`<surface>-<subject>.png` — the name must say what the shot shows:

| File | What it shows |
|------|---------------|
| `shell-idle.png` | Clean prompt after `cls`, header visible, on-screen keyboard shown |
| `shell-help.png` | `help` output with colour transcript |
| `shell-dir.png` | `dir` listing showing colour by kind (dir blue, `.bat` green) |
| `editor-editing.png` | `edit` open on a `.bat` with gutter + status bar + Nav page |
| `modal-dialog.png` | `dialog` modal centred over transcript |
| `modal-list.png` | `list` modal with themed selection highlight |
| `tui-boxes.png` | `draw box` single/double/rounded demo filling the transcript region |
| `gfx-demo.png` | `GFXTOOL` gfx canvas demo (the migrated `-DEMO-BOUNCE` leg) |
| `plot-graph.png` | `plot func` axes + sine curve (canvas or TUI) |
| `apps-launch.png` | the `launch` menu of discovered apps |
| `browser-website.png` | `apps/browser/BROWSER.BAT` rendering `sd:/WEB/INDEX.HTML` (headings, links, list, table) |
| `theme-amber.png` | idle shell under the amber theme |
| `wiki-live.png` | Live `en.wikipedia.org/wiki/ESP32` (render action) fetched and rendered whole |
| `web-features.png` | host proof of the HTML5/CSS/canvas feature fixture |
| `webapp-forms.png` | host-proof detail crop of the same `features.html` render |
| `apps/<app>.png` | One main-screen capture per visual launch app (`p4diag apps` sweep, published through `publish_gallery.py`); indexed in [`../apps.md`](../apps.md) |
| `demos/gfxtool-<leg>.png` | Live device captures of the three GFXTOOL workbench demos (`bounce`, `plot`, `rich`) produced by `tools/capture_demos.py` |

The committed root set is those 15 PNGs plus the per-app gallery under
`apps/` (24 v1.7.3 device captures + the proof-owned `gfxtool.png` host proof
+ the live `web.png`); `demos/` holds the three GFXTOOL device demo captures,
`web/` mirrors the twelve browser proofs, `apps-proof/` holds the 14
headless DOS dashboards, `p4sync/` the eleven GUI captures, `indexed/` the two
Mode-13h proofs and `proof/` the live Wikipedia capture.

`docs/assets/p4sync/` holds the eleven P4Sync desktop GUI captures
(`p4sync-<page>.png`, real WPF window screenshots in `--mock` mode, no board).
The `diagnostics` and `tasks` captures show the v1.7.3 Diagnostics workbench
and Tasks & Today views with live mock data. They are reproduced by
`powershell -ExecutionPolicy Bypass -File tools/p4sync/capture_gui_shots.ps1`
and indexed in the [P4Sync guide](../../p4sync.md). A mock capture is a host
demonstration, never hardware sign-off.

`docs/assets/apps/` holds the v1.7.3 live device gallery captures (24 visual
launch apps + the 8 COMPANION/PIM modules, 600x1024 portrait, `<app>.png`),
plus the proof-owned `gfxtool.png` (host proof) and live `web.png`. The
captures are staged from the `p4diag apps` sweep (or
`python tools/p4test_run.py <COMx> --only s25_apps_gallery`) into
`screenshots/gallery/`; `python tools/publish_gallery.py --yes` is the only
publish path and runs `tools/gallery_audit.py` first. `tools/capture_demos.py
<COMx>` captures the GFXTOOL bounce/plot/rich demo frames into
`docs/assets/demos/`. The browser shot is reproduced by
`python tools/p4test_run.py <COMx> --only s20_website`, which renders
`apps/website/INDEX.HTML` offline and leaves the BMP in
`screenshots/regression/browser-website.bmp`; convert it to
`docs/assets/browser-website.png` (PNG only).

## How to capture (build mode, board attached)

The firmware is remote-controllable over USB serial, including screenshot
capture. The curated set is produced by one script (non-destructive: no
persistence writes, editor quits without saving, theme restored to default):

```powershell
# Replace <COM_PORT> with your port, or set $env:P4_PORT
python tools/capture_docs.py <COM_PORT>
```

It drives each state over the shell, grabs the live screen with the
streaming `screenshot` protocol (`tools/p4test/screenshot.py`), and writes
PNG only to this folder. Single shots work the same way:

```powershell
python tools/harness/grab_screenshot.py --port <COM_PORT> --out screenshots
```

Notes:

- Run `cls` first for clean shell shots so scrollback does not offset modals.
- The bare streaming `screenshot` command also works while a modal or the
  `edit` editor is open (handled by the console-reader task).
- Convert BMP to PNG with Pillow before committing; never commit `.bmp`.
- Check each PNG opens at 1024x600 and shows the intended surface fully
  on-screen with no clipping.
- After capturing, reference the image from the docs, e.g. in `readme.md`:

```markdown
![Shell idle](shell-idle.png)
```

## Linking rule

- Public `.md` files link **only** to `docs/assets/*.png` (relative path).
- Never link to `screenshots/...` (ignored scratch) or `spikes/...`.
- Every image must have alt text describing what it shows.
