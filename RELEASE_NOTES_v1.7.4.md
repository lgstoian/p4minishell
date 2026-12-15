# P4MiniShell - v1.7.4

## Highlights
- Patch release fixing the four rendering/layout defects from the refreshed
  v1.7.3 screenshot/gallery review.
- Live Wikipedia now focuses the article body and renders readable article
  text through a 16 MB DOM arena.
- Browser HTML image embedding works on both the 48-column portrait JC1060 and
  the 80-column landscape Tab5; offline showcase and live proof refreshed.
- SNAKE uses adaptive portrait/landscape geometry with a clean status bar, and
  `DIR` keeps its full listing instead of collapsing to a few lines.

## Fixed
- V41 - Live Wikipedia page chrome instead of article; DOM arena and default
  cell colour readability.
- V42 - HTML image embedding / browser modal dynamic rows and panel geometry;
  compact 46-column showcase layout.
- V43 - SNAKE layout, status bar, HUD clipping and stray glyph; batch quoting
  and physical-aspect `TUIROWS` cap.
- V44 - `DIR`/transcript window truncated when colour spans exceeded the cap.
- V45 - `s20_website` blank capture race and `s21_wikipedia` live-proof
  orientation; docs screenshots republished.

## Verification
- On-board Unity: 864 tests, 0 failures, 2 ignored on COM3 and COM6.
- Host pre-gates: 98 gates / 46 canaries PASS; host lane 394 cases.
- `s20_website` 13/13 COM3; `s21_wikipedia` 18/18 live COM3; clean SNAKE
  captures on COM3 (48x38 portrait) and COM6 (80x25 landscape); browser image
  capture verified on both boards; `DIR` verified on COM3.
