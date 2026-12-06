@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  Board-free reference for the v1.7 rich-gfx verbs. Syntactically a normal
rem  .BAT so a hardware suite can drive it later, but --host only checks the
rem  verb/marker wiring; it never claims a capture. ONE gfx surface throughout.
rem  Markers: [M-RICHGFX] [M-RICHGFX-SKY] [M-RICHGFX-SMOOTH]
rem           [M-RICHGFX-DITHER] [M-RICHGFX-ALPHA] [M-RICHGFX-DONE]
rem =====================================================================
echo [M-RICHGFX]
echo [M-DOS-RICHG] screen=RICHG-HEADLESS panels=0 head="NONE" theme=mono bars=0 table=N spark=0 status=N
gfx init 320 200
if errorlevel 1 goto :done
gfx clear 0x101820
echo [M-RICHGFX-SKY] 4-stop RGB sky
gfx gradientstops 0 0 320 140 v 4 0x08152B 0 0x1B3A5C 85 0x4A7FB5 170 0xF2B47A 256
gfx load 0 %APPDRIVE%/BALL.BMP
if errorlevel 1 goto :done
echo [M-RICHGFX-SMOOTH] bilinear s=4 stamps
gfx blitmany 0 /s:4 /smooth 24 88 168 88
echo [M-RICHGFX-DITHER] dos-index-grid
gfx dither 0 16 16
echo [M-RICHGFX-ALPHA] q10-alpha=640
gfx compositeq 0 250 56 640
gfx image /smooth %APPDRIVE%/PHOTO.BMP 202 150 100 38
echo [M-RICHGFX-DONE]
:done
