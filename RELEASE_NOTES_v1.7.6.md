# P4MiniShell - v1.7.6

## Highlights
- Browser/HTML renders real website images more reliably: 1 MiB base image
  fetch budget with a PSRAM-probed ceiling up to 4 MiB, and 1280x1280 native
  PNG/JPEG decode support.
- Webpage layout handles more real CSS: width/height, gaps, flex direction and
  wrapping, alignment, visibility/white-space, painted block borders, and a
  2D box flow for flex and explicit grid containers.
- Shared cell-GUI primitives (panels, buttons, fields, checks, switches,
  sliders, progress, badges and tabs) drive the browser controls.
- Touch modal apps use meaningful tile layouts: every `list` menu is a numbered
  2-column tile grid, `mpick` defaults to tile grids with `/cols`, `/display`,
  `/status` and `/hint`, and CALC is a real display + 4-column keypad with
  numeric and FN pages.

## Fixed
- V53 - Website images falling back to alt text because the 64 KiB fetch cap
  never rose and the 512x512 PNG/JPEG cap rejected ordinary photos.
- V54 - Touch modal menus rendering as screen-wide text rows and CALC lacking
  a calculator layout.

## Verification
- Four-target release build passes with zero compiler warnings (firmware +
  test images, `jc1060p470c` and `m5stack_tab5`).
- Host unit lane **395/0/0**; `green_guard.py --strict` 866 Unity tests green;
  `host_all_gates.py` 98/98 pre-gates.
- On-board Unity: **866 tests, 0 failures, 2 ignored** on both COM3 and COM6.
- COM6 final-firmware suites: `s20_website` 13/13, `s21_wikipedia` 21/21
  (offline + live HTTPS with `P4_WIFI_LIVE=1`), `s28_v16_features` 114/114;
  local 800x600 JPEG (302 KB) + 800x500 PNG both decode and render through
  `webapp open /no` (`images=2:resized=2,missing=0`), proving the raised image
  caps on device. `s25_apps_gallery` 98/98 recaptured the COM6 landscape
  gallery; `s26_portrait` 60/60 and `s27_apps_layout` 57/57 verify the modal
  surfaces in portrait and landscape. `publish_gallery.py`, `gallery_audit.py`
  (26 PNGs, clean), `gallery_audit_selftest.py`, `check_assets.py` and
  `harness/verify.py` pass.
