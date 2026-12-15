@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  GFXTOOL.BAT - INTERACTIVE gfx toolkit workbench. The shipped v1.6
rem  toolkit tour is still drawn verbatim as the "before" state (all gfx
rem  primitives, atlas blitmany, translucent composite and scaled image),
rem  then a bounded key loop lets the player select a primitive, tune its
rem  size live (+/-), flip a before/after preview (V) and save a snapshot
rem  (S). The v1.7 tile map and alpha layer are bound from the SAME sprite
rem  sheet through `gfx tile create|set|draw` and `gfx layer bind|dirty|
rem  present|visible`, still on one canvas. ONE dispatcher (`on` over the
rem  choice errorlevel) and ONE renderer (:wt_render) paint every screen; the
rem  canvas keeps the DOS palette and framed-panel/status-bar layout.
rem  Markers: [M-GFXTOOL] / [M-GFXTOOL-IMG|NOIMG] / [M-GFXTOOL-DONE] plus
rem  [M-GFXTOOL-UI|KEY|SELECT|PARAM|VIEW|SNAP]. Needs PHOTO.BMP and BALL.BMP
rem  (apps/push_assets.py).
rem =====================================================================
setlocal
echo [M-GFXTOOL]
echo [M-DOS-GFXTOOL] screen=GFXTOOL-HEADLESS panels=0 head="NONE" theme=mono bars=0 table=N spark=0 status=N
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
title "GFX Tool"
gfx init 320 200
if errorlevel 1 goto :nofx
gfx clear 0x101820
rem [M-RICH-GFXTOOL] v1.6 toolkit tour: smooth edges, a linear gradient,
rem a keyed translucent composite and a sprite-sheet blitmany /a atlas.
echo [M-RICH-GFXTOOL] smooth toolkit tour
gosub %APPROOT%/APPLIB.BAT::rich GFXTOOL area 12*30
gfx gradient 0 0 320 200 0x101820 0x1B3A5C h
gfx lineaa 4 196 316 4 0x00FFFF
gfx circleaa 160 100 70 0x555555
gfx rectaa 2 2 318 198 0x3A6EA5
gfx rect 4 4 312 192 0x3A6EA5
gfx triangle 20 30 140 30 20 150 0xFF5555 fill
gfx ellipse 185 95 65 50 0x55FF55 fill
gfx polygon 0x5599FF fill 215 150 300 150 257 40
gfx rect 230 12 72 40 0xFFFFFF
gfx fill 266 30 0xFFAA00
gfx hline 8 190 304 0xFFFFFF
gfx vline 158 20 120 0xFFFF00
rem Sprite stamp row (blitmany): load the 16x16 BALL sprite once and stamp a
rem diagonal row of copies, rotating each step 90 degrees. The text is drawn
rem AFTER the stamps so a sprite can never cover the title or the key legend.
gfx load 0 %APPDRIVE%/BALL.BMP
set /a sx=24
set /a sy=160
for /L %%s in (0,1,3) do call :stamp %%s
gfx text /scale:2 18 150 0xFFFFFF Gfx Toolkit
gfx text 18 170 0x00FFFF tri ellipse poly fill text
echo [M-GFXTOOL-BLIT]
rem v1.6 atlas stamp row (sheet cells stamped in ONE command, no rotation).
gfx blitmany 0 /a:1,16,16 24 40 40 40 56 40
gfx composite 0 270 100 96
echo [M-RICH-GFXTOOL-ATLAS] sheet+composite stamped
rem v1.7 tile map + alpha layer: the SAME sheet, no second raster engine.
gfx tile create 0 GRID 0 4 1 16 16 /z:1
gfx tile set 0 0 0 0 /f:r
gfx tile draw 20 112 0
gfx layer bind 0 0 BADGE 8 8 128 /z:2
gfx layer dirty 0
gfx layer visible 0 on
gfx layer present 0
echo [M-RICH-GFXTOOL-TILELAYER] tile map + alpha layer stamped
rem Scaled BMP blit below the text and above the hline.
gfx image %APPDRIVE%/PHOTO.BMP 232 154 80 32
if errorlevel 1 echo [M-GFXTOOL-NOIMG]
if not errorlevel 1 echo [M-GFXTOOL-IMG]
rem ---- top menu: the workbench plus the migrated demo legs -------------
rem Defaults so a direct quit prints the same UI marker shape as the
rem workbench path (bugs.md V23: [M-GFXTOOL-UI] regex needs all fields).
set PRIM=line
set PARAM=32
set VIEW=after
:wt_menu
echo [M-GFXTOOL-MENU]
list "GFX Tool" "Toolkit workbench" "Bounce demo" "Plot demo" "Rich gfx demo" "Quit"
on %errorlevel%+1 goto :wt_workbench,:demo_bounce,:demo_plot,:demo_rich,:wt_done
goto :wt_menu

rem ---- workbench state: one selected primitive + one live parameter ----
:wt_workbench
set PRIM=line
set PARAM=32
set VIEW=after
set STEPS=0
echo [M-GFXTOOL-UI] state=menu prim=line param=32 view=after
goto wt_loop

rem ---- ONE input dispatcher (choice keys l r c e p f t g a m + - v s q) --
:wt_dispatch
on %errorlevel% goto :sel_line,:sel_rect,:sel_circle,:sel_ellipse,:sel_poly,:sel_fill,:sel_text,:sel_gradient,:sel_atlas,:sel_composite,:param_up,:param_down,:toggle_view,:snap,:wt_done
goto wt_loop

:sel_line
gosub :select l line
goto wt_loop
:sel_rect
gosub :select r rect
goto wt_loop
:sel_circle
gosub :select c circle
goto wt_loop
:sel_ellipse
gosub :select e ellipse
goto wt_loop
:sel_poly
gosub :select p polygon
goto wt_loop
:sel_fill
gosub :select f fill
goto wt_loop
:sel_text
gosub :select t text
goto wt_loop
:sel_gradient
gosub :select g gradient
goto wt_loop
:sel_atlas
gosub :select a atlas
goto wt_loop
:sel_composite
gosub :select m composite
goto wt_loop

:select
set PRIM=%2
echo [M-GFXTOOL-KEY] key=%1 prim=%PRIM% param=%PARAM%
echo [M-GFXTOOL-SELECT] prim=%PRIM%
gosub :wt_ui
return

:param_up
set /a PARAM=%PARAM%+4
if %PARAM% GTR 96 set PARAM=96
echo [M-GFXTOOL-KEY] key=+ prim=%PRIM% param=%PARAM%
echo [M-GFXTOOL-PARAM] prim=%PRIM% param=%PARAM%
gosub :wt_ui
goto wt_loop

:param_down
set /a PARAM=%PARAM%-4
if %PARAM% LSS 8 set PARAM=8
echo [M-GFXTOOL-KEY] key=- prim=%PRIM% param=%PARAM%
echo [M-GFXTOOL-PARAM] prim=%PRIM% param=%PARAM%
gosub :wt_ui
goto wt_loop

:toggle_view
if "%VIEW%"=="before" goto view_after
set VIEW=before
goto view_done
:view_after
set VIEW=after
:view_done
echo [M-GFXTOOL-KEY] key=v prim=%PRIM% param=%PARAM%
echo [M-GFXTOOL-VIEW] view=%VIEW%
gosub :wt_ui
goto wt_loop

:snap
gfx save %APPDRIVE%/GFXTOOL.BMP
echo [M-GFXTOOL-KEY] key=s prim=%PRIM% param=%PARAM%
echo [M-GFXTOOL-SNAP]
goto wt_loop

:wt_ui
echo [M-GFXTOOL-UI] state=menu prim=%PRIM% param=%PARAM% view=%VIEW%
return

rem ---- bounded workbench loop: 24 key turns, each choice /T-bounded ----
:wt_loop
if %STEPS% GEQ 24 goto wt_done
set /a STEPS=%STEPS%+1
gosub :wt_render
choice /C:lrcepftgam+-vsq /N /T:q,10 "Tool"
goto wt_dispatch

rem ---- ONE renderer: framed DOS workbench + live primitive preview -----
:wt_render
gfx clear 0x101820
gfx rect 2 2 316 196 0x00FFFF
gfx rect 4 4 312 192 0x3A6EA5
gfx hline 4 20 312 0x00FFFF
gfx text 8 6 0xFFFFFF GFx WORKBENCH
gfx text 224 6 0x00FFFF PRIM %PRIM%  P=%PARAM%
rem Preview panel. "before" pins the original line/size-32 tour state.
gfx rect 12 26 196 124 0x3A6EA5
gfx text 16 28 0xFFFFFF PREVIEW / %VIEW%
set VPRIM=%PRIM%
set VP=%PARAM%
if "%VIEW%"=="before" set VPRIM=line
if "%VIEW%"=="before" set VP=32
set /a EY=%VP%/2
set /a CX=110
set /a CY=88
if "%VPRIM%"=="line" goto prev_line
if "%VPRIM%"=="rect" goto prev_rect
if "%VPRIM%"=="circle" goto prev_circle
if "%VPRIM%"=="ellipse" goto prev_ellipse
if "%VPRIM%"=="polygon" goto prev_poly
if "%VPRIM%"=="fill" goto prev_fill
if "%VPRIM%"=="text" goto prev_text
if "%VPRIM%"=="gradient" goto prev_gradient
if "%VPRIM%"=="atlas" goto prev_atlas
if "%VPRIM%"=="composite" goto prev_composite
goto prev_end
:prev_line
gfx lineaa 20 140 %VP% 40 0x00FFFF
gfx pixel 20 140 0xFFFFFF
gfx pixel %VP% 40 0xFFFFFF
goto prev_end
:prev_rect
gfx rect 40 44 %VP% 64 0x3A6EA5
gfx rectaa 40 44 %VP% 64 0xFFFFFF
goto prev_end
:prev_circle
gfx circleaa %CX% %CY% %VP% 0xFFFFFF
gfx lineaa %CX% %CY% %CX% %CY% 0xFFAA00
goto prev_end
:prev_ellipse
gfx ellipse %CX% %CY% %VP% %EY% 0x55FF55
goto prev_end
:prev_poly
gfx polygon 0x5599FF fill 30 140 %VP% 140 %CX% 44
goto prev_end
:prev_fill
gfx rect 40 44 %VP% %VP% 0xFFFFFF
gfx fill %CX% %CY% 0xFFAA00
goto prev_end
:prev_text
gfx text /scale:2 32 80 0xFFFFFF P4 %VP%
goto prev_end
:prev_gradient
gfx gradient 20 44 %VP% 80 0x101820 0x3A6EA5 h
gfx rectaa 20 44 %VP% 80 0x00FFFF
goto prev_end
:prev_atlas
gfx blitmany 0 /a:1,16,16 30 96 %VP% 96
goto prev_end
:prev_composite
gfx composite 0 %VP% 88 128
goto prev_end
:prev_end
rem Key legend panel (one renderer, no second UI engine).
gfx rect 214 26 102 124 0x3A6EA5
gfx text 218 30 0xFFFFFF PRIMITIVES
gfx text 218 42 0x00FFFF L line  R rect  C circle
gfx text 218 54 0x00FFFF E ellipse P poly
gfx text 218 66 0x00FFFF F fill   T text  G grad
gfx text 218 78 0x00FFFF A atlas  M composite
gfx text 218 94 0xFFAA00 +/- live param  V before/after
gfx text 218 106 0xFFAA00 S save snap  Q done
gfx rect 4 176 312 20 0x3A6EA5 fill
gfx text 8 178 0xFFFFFF one toolkit / one dispatcher / bounded keys
rem One sheet drives tile cells and the alpha layer; both use the ONE path.
gfx tile draw 20 112 0
gfx layer present all
gfx show
return

:wt_done
set UI=done
echo [M-GFXTOOL-UI] state=done prim=%PRIM% param=%PARAM% view=%VIEW%
rem Present and capture the final panel, then save the raw canvas as before.
gfx show
screenshot %APPDRIVE%/GFXTOOL_SCREEN.BMP
gfx save %APPDRIVE%/GFXTOOL.BMP
gfx close
rem ---- opt-in 320x200 256-colour VGA scene (P4_VGA=1), after the gfx output.
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-scene GFXTOOL
echo [M-GFXTOOL-DONE]
endlocal
return

rem Stop here: a label body that follows is still reachable by fall-through.
goto :eof


:stamp
rem %1 = 0..3; %so% = the rotation for this step, sx/sy slide across the row.
set /a so=%1*90
gfx blitmany 0 /r:%so% %sx% %sy% transparent
set /a sx+=34
set /a sy-=14
return

rem ---- migrated BOUNCE leg: paddle + ball + particles on the ONE engine ----
rem The former standalone BOUNCE.BAT demo now runs as a labelled leg of the
rem toolkit workbench: one dispatcher, one renderer, the same gfx particle
rem pool and sprite blitmany, no second canvas and no copied helper.
:demo_bounce
echo [M-GFXTOOL-DEMO-BOUNCE]
gfx clear 0x101820
gfx load 0 %APPDRIVE%/BALL.BMP
gfx particles seed 4242
rem The suite smoothness gate reads the FIRMWARE's present-to-present counter
rem (gfx stats, no serial timing bias): scope it to exactly this 96-frame leg
rem so the workbench tour's frames cannot dilute the measurement.
gfx stats reset
set b_score=0
set b_lives=3
set b_x=120
set b_y=90
set b_dx=3
set b_dy=2
set b_paddle=112
set b_spark=0
set b_n=0
echo [M-GFXTOOL-DEMO-BOUNCE-UI] score=0 lives=3
goto b_loop

:b_loop
if %b_n% GEQ 96 goto b_done
set /a b_n+=1
gosub :b_step
gosub :b_render
choice /C:adqn /N /T:n,0 "Bounce"
on %errorlevel% goto :b_left,:b_right,:b_quit,:b_none
goto b_loop

:b_left
if %b_paddle% GTR 24 set /a b_paddle-=12
echo [M-GFXTOOL-DEMO-BOUNCE-KEY] key=a paddle=%b_paddle%
goto b_loop
:b_right
if %b_paddle% LSS 216 set /a b_paddle+=12
echo [M-GFXTOOL-DEMO-BOUNCE-KEY] key=d paddle=%b_paddle%
goto b_loop
:b_quit
goto b_done
:b_none
rem Auto-play paddle: with no key pressed (the default 'n' tick) track the
rem ball so the leg actually demonstrates bouncing instead of losing the
rem ball on the first descent and dragging lives negative forever.
if %b_x% LSS %b_paddle% set /a b_paddle-=12
if %b_paddle% LSS 24 set b_paddle=24
if %b_x% GTR %b_paddle% set /a b_paddle+=12
if %b_paddle% GTR 216 set b_paddle=216
goto b_loop

:b_step
set /a b_x+=%b_dx%
set /a b_y+=%b_dy%
if %b_x% GTR 224 set /a b_dx=0-%b_dx%
if %b_x% LSS 16 set /a b_dx=0-%b_dx%
if %b_y% LSS 28 set /a b_dy=0-%b_dy%
if %b_y% LSS 160 goto b_step_spark
set /a b_pl=%b_paddle%-24
set /a b_pr=%b_paddle%+24
if %b_x% LSS %b_pl% goto b_miss
if %b_x% GTR %b_pr% goto b_miss
set /a b_score+=10
set /a b_dy=0-%b_dy%
set b_spark=4
gfx particles emit 8 %b_x% 158 6 0xFFAA00
echo [M-GFXTOOL-DEMO-BOUNCE-HIT] score=%b_score%
goto b_step_spark
:b_miss
set /a b_lives-=1
echo [M-GFXTOOL-DEMO-BOUNCE-LIFE] lives=%b_lives%
if %b_lives% LEQ 0 goto b_gameover
rem Respawn the ball at the centre moving up so the demo keeps bouncing.
set b_x=120
set b_y=96
set /a b_dy=0-2
goto b_step_spark
:b_gameover
rem Three misses: reset the scoreboard (the bounded 96-frame demo has no
rem quit screen) and serve again.
set b_lives=3
set b_score=0
set b_x=120
set b_y=96
set /a b_dx=0-3
set /a b_dy=0-2
echo [M-GFXTOOL-DEMO-BOUNCE-UI] score=%b_score% lives=%b_lives%
:b_step_spark
if %b_spark% GTR 0 set /a b_spark-=1
echo [M-GFXTOOL-DEMO-BOUNCE-FRAME] %b_n%
return

:b_render
gfx clear 0x101820
gfx rect 2 2 236 176 0x00FFFF
gfx rect 4 4 232 172 0x3A6EA5
gfx hline 4 18 232 0x00FFFF
gfx text 8 6 0xFFFFFF Bounce / Paddle
gfx text 8 22 0xFFFFFF SCORE %b_score%  LIVES %b_lives%
if %b_spark% GTR 0 gfx particles step 1
if %b_spark% GTR 0 gfx particles draw
gfx circleaa %b_x% %b_y% 10 0x00FFFF
set /a b_bx=%b_x%-8
set /a b_by=%b_y%-8
gfx blitmany 0 %b_bx% %b_by% transparent
set /a b_px=%b_paddle%-24
gfx rect %b_px% 162 48 4 0x55FF55 fill
gfx text 8 169 0xFFFFFF A/D move  Q done
gfx show
return

:b_done
rem Publish the leg's own firmware-measured pacing (fps/dropped) before the
rem done marker: the host-side serial-timed score is biased by the console
rem and cannot gate smoothness (s13 reads this line).
gfx stats
echo [M-GFXTOOL-DEMO-BOUNCE-DONE] frames=%b_n% score=%b_score%
goto :wt_menu

rem ---- migrated PLOT leg: world-coordinate graphs on the ONE engine -----
rem The former standalone PLOT.BAT demo: a gradient backdrop, `plot` axes,
rem sin/cos functions and a live scatter field, all on the same canvas.
:demo_plot
echo [M-GFXTOOL-DEMO-PLOT]
calc /rad
gfx clear 0
gfx gradient 0 0 320 200 0x000000 0x101820 v
plot window -6.8 6.8 -1.6 1.6
plot axes /grid
plot func "sin(X)" 15
plot func "cos(X)" 11
plot line -6.28 0 6.28 0 8
for /L %%i in (1,1,48) do call :demo_plot_scatter %%i
gfx show
echo [M-GFXTOOL-DEMO-PLOT-DONE] func=sin+cos grid=1 samples=48
goto :wt_menu

:demo_plot_scatter
calc WX = -6 + 0.25*%1
calc WY = SIN(WX) + 0.04*SIN(WX*5)
plot point %WX% %WY% 12
return

rem ---- migrated RICH leg: multi-stop sky, smooth sprite, dither, Q10 -----
rem The former standalone RICH.BAT flagship: four-stop gradient sky, a
rem bilinear-scaled sprite, an ordered-dither DOS grid and a Q10 alpha layer.
:demo_rich
echo [M-GFXTOOL-DEMO-RICH]
gfx clear 0x101820
echo [M-GFXTOOL-DEMO-RICH-SKY] gradientstops=4
gfx gradientstops 0 0 320 140 v 4 0x08152B 0 0x1B3A5C 85 0x4A7FB5 170 0xF2B47A 256
gfx ellipse 54 152 116 36 0x1E3D2B fill
gfx ellipse 232 158 120 30 0x254A33 fill
set r_has=0
gfx load 0 %APPDRIVE%/BALL.BMP
if errorlevel 1 goto demo_rich_alpha
set r_has=1
gfx blitmany 0 /s:4 /smooth 24 88 168 88 96 100 transparent
echo [M-GFXTOOL-DEMO-RICH-SMOOTH] bilinear s=4 stamps
gfx dither 0 16 16
echo [M-GFXTOOL-DEMO-RICH-DITHER] dos-index-grid
:demo_rich_alpha
if "%r_has%"=="0" goto demo_rich_img
gfx compositeq 0 250 56 640 transparent
echo [M-GFXTOOL-DEMO-RICH-ALPHA] q10-alpha=640
:demo_rich_img
gfx image /smooth %APPDRIVE%/PHOTO.BMP 202 150 100 38
if errorlevel 1 echo [M-GFXTOOL-DEMO-RICH-NOIMG]
if not errorlevel 1 echo [M-GFXTOOL-DEMO-RICH-IMG]
gfx rect 2 2 316 28 0x000000 fill
gfx text /scale:2 8 5 0x55FFFF Rich Gfx 1.7
gfx text 8 23 0xFFFFFF sky gradient * dither * alpha * smooth
gfx show
echo [M-GFXTOOL-DEMO-RICH-DONE]
goto :wt_menu

:nofx
echo gfx: canvas unavailable (TUI active or out of memory)
echo [M-GFXTOOL-FAIL]
echo [M-GFXTOOL-DONE]
endlocal

