@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  RICH.BAT - v1.7 flagship rich-gfx showcase: a high-colour multi-stop
rem  gradient sky, a smoothly scaled sprite, an ordered-dither DOS cell
rem  grid and a Q10 translucent layer. Everything lands on the ONE gfx
rem  surface through the ONE raster path and the ONE DOS palette; the
rem  heading/status chrome stays ordinary DOS text read at 80x25.
rem  Markers: [M-RICHGFX] / [M-RICHGFX-SKY|SMOOTH|DITHER|ALPHA|IMG|NOIMG]
rem           / [M-RICHGFX-DONE]. Needs BALL.BMP and PHOTO.BMP
rem           (apps/push_assets.py), like GFXTOOL.BAT.
rem =====================================================================
echo [M-RICHGFX]
echo [M-DOS-RICHG] screen=RICHG-HEADLESS panels=0 head="NONE" theme=mono bars=0 table=N spark=0 status=N
echo [M-RICH-RICHG] host language extract
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
title "Rich Gfx"
gfx init 320 200
if errorlevel 1 goto :nofx
gfx clear 0x101820

rem ---- high-colour sky: four 24-bit RGB stops, more shades than the old
rem two-endpoint 565 ramp. Still one canvas, one span raster path. ---------
echo [M-RICHGFX-SKY] gradientstops=4
gfx gradientstops 0 0 320 140 v 4 0x08152B 0 0x1B3A5C 85 0x4A7FB5 170 0xF2B47A 256
gfx ellipse 54 152 116 36 0x1E3D2B fill
gfx ellipse 232 158 120 30 0x254A33 fill

rem ---- sprite work: load the shipped 16x16 ball once. -------------------
set HAS=0
gfx load 0 %APPDRIVE%/BALL.BMP
if errorlevel 1 goto :aftersprite
set HAS=1
rem Smooth scaled stamps: /s:4 goes through the ONE bilinear sampler, so
rem the upscale differs from the nearest-neighbour build visibly.
gfx blitmany 0 /s:4 /smooth 24 88 168 88 96 100
echo [M-RICHGFX-SMOOTH] bilinear s=4 stamps
rem Ordered dither of the SAME sprite into DOS palette indices; the grid of
rem hex digits below is the cell overlay mapping, not a second raster path.
echo [M-RICHGFX-DITHER] dos-index-grid
gfx dither 0 16 16
:aftersprite

rem ---- Q10 alpha layer: the same sprite slot, 640/1024 coverage. --------
if "%HAS%"=="0" goto :afteralpha
gfx compositeq 0 250 56 640
echo [M-RICHGFX-ALPHA] q10-alpha=640
:afteralpha

rem ---- one scaled photo through the same bilinear sampler. -------------
gfx image /smooth %APPDRIVE%/PHOTO.BMP 202 150 100 38
if errorlevel 1 echo [M-RICHGFX-NOIMG]
if not errorlevel 1 echo [M-RICHGFX-IMG]

rem ---- DOS text chrome is painted last so no sprite can cover it. ------
gfx rect 2 2 316 28 0x000000 fill
gfx text /scale:2 8 5 0x55FFFF Rich Gfx 1.7
gfx text 8 23 0xFFFFFF sky gradient * dither * alpha * smooth
rem ---- opt-in 320x200 256-colour VGA scene (P4_VGA=1), after the gfx output.
if "%P4_VGA%"=="1" gosub :vga_scene
echo [M-RICHGFX-DONE]
goto :done

:nofx
echo [M-RICHGFX-NOFX]
:done
goto :eof

:vga_scene
echo [M-VGA-RICHG] mode=320x200 colors=256
gfx vga init
if errorlevel 1 goto vga_scene_fail
gfx vga palette 0 0x000000
gfx vga palette 1 0x00FFFF
gfx vga palette 2 0x101820
gfx vga palette 3 0x3A6EA5
gfx vga fill 2 2 316 196 2
gfx vga pixel 8 8 1
gfx vga pixel 312 192 1
gfx vga image %APPDRIVE%/BALL.BMP 144 92
gfx vga scale 1
gfx vga present
gfx vga stats
gfx vga close
echo [M-VGA-RICHG-SCENE] frame+fill+pixel+image+present+scale+stats
echo [M-VGA-RICHG-DONE]
return
:vga_scene_fail
echo [M-VGA-RICHG-SCENE] unavailable
echo [M-VGA-RICHG-DONE]
return
