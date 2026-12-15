# P4MiniShell - v1.7.5

## Highlights
- Larger landscape text UI: 100x30 TUI target (12x20 cell on the Tab5) with
  the portrait 48x38 grid and >=80-column app floor preserved.
- Browser and HTML viewer inline images/scroll fixed: PageDown moves by visible
  rows, pages keep their full buffer, and CSS backgrounds follow the scroll.
- CHAT, SHOWCASE, SHEET and GFXTOOL Rich demo layout/alpha fixes; SNAKE frame
  corner corrected.
- All gallery app images now publish in landscape on GitHub (1280x720 COM6),
  including the live Wikipedia proof and browser showcase shot.

## Fixed
- V46 - 80x25 -> 100x30 landscape TUI grid with compatible portrait fallback.
- V47 - HTML viewer/browser scroll and embedded image rendering.
- V48 - CHAT / SHOWCASE host-proof overlap cleanup.
- V49 - SHEET spreadsheet grid, values, separators and status band.
- V50 - GFXTOOL Rich transparent sprite/Q10 alpha compositing.
- V51 - SNAKE top-right TUI corner.
- V52 - Landscape gallery default and refreshed docs screenshots.

## Verification
- Four-target release build passes with zero compiler warnings; host
  unit/pre-gates rerun after the grid change; on-board Unity suite
  864/0/2 on both COM3 and COM6 on final v1.7.5 firmware.
- Final-firmware COM3 display check `s08_display` 106/106 (portrait
  narrow-panel 48x38 grid); COM6 browser checks `s20_website` 13/13 and
  `s21_wikipedia` 21/21 (offline fixture + image/scroll regressions + live
  HTTPS proof); COM6 layout checks `s26_portrait` 60/60 (live portrait 88x97,
  rotation, dialog/browser reflow, PSRAM stability) and `s27_apps_layout`
  57/57 (static audit + portrait menu/TCMD pages + landscape 100x30 frame).
  The live Wikipedia proof and browser showcase screenshot were recaptured at
  1280x720 landscape and republished.
- Landscape gallery images audited through `publish_gallery.py` (24 live
  captures + proof-owned `gfxtool.png` / `web.png`); every
  `docs/assets/apps/*.png` is landscape.
