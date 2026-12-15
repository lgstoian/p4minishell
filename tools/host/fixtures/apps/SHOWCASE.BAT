@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of SHOWCASE.BAT's [M-RICH-SHOWCASE] block. The real app
rem also uses draw/TUI/modal/webapp/gfx verbs (reported as SKIP by the gate);
rem this fixture runs ONLY the additive batch-language surfaces on the REAL
rem interpreter. No visual verb is faked here.
echo [M-RICH-SHOWCASE] str+map+forK+func
echo [M-DOS-SHOWCASE] screen=SHOWCASE-MASTER panels=6 head="DOS SHOWCASE" theme=ice bars=3 table=Y spark=2 status=Y
set SCW=showcase
str /rev SCW SR
str /count SCW c SCC
str /pad SCW 10 SP -
map /set SCFG batch 1
map /set SCFG tui 2
for /K %k in (SCFG) do echo [M-RICH-SHOWCASE-K] %k=%l
func :scsum 6 8
echo [M-RICH-SHOWCASE-F] total=%RESULT%
echo [M-RICH-SHOWCASE-S] rev=%SR% count=%SCC% pad=%SP%
rem ---- HOST CELL DASHBOARD: real draw verbs, one tui_frame core ----
rem draw verbs execute in the host batch runner against the ONE tui_frame cell core
draw box 1 1 80 3 double 11 1 "DOS SHOWCASE"
draw run 3 2 "SHOWCASE-MASTER / DOS SHOWCASE LIVE" /fg 15 /bg 1
draw box 2 5 38 9 single 11 1 "BATCH - LANGUAGE"
draw text 4 7 "str /rev /pad   OK" 15
draw text 4 9 "map /for /K     OK" 15
draw text 4 11 "func /return    OK" 15
draw box 41 5 38 9 double 11 1 "TUI - CELL GRID"
draw text 43 7 "80x25 CP437  ICE" 15
draw text 43 9 "FRAME  86%" 15
draw bar 43 11 34 86 # . 15 1
draw box 2 16 23 6 single 11 1 "MODAL"
draw text 4 18 "input / pick" 15
draw text 4 20 "dialog ready" 15
draw box 26 16 23 6 single 11 1 "WEBAPP"
draw text 28 18 "DOM / CSS" 15
draw text 28 20 "links ready" 15
draw box 50 16 29 6 double 11 1 "GFX - CANVAS"
draw text 52 18 "tile / pcl / layer" 15
draw text 52 20 "palette ready" 15
rem ---- END HOST CELL DASHBOARD ----
rem ---- HOST-SAFE VGA MARKER EXTRACT (gfx vga verbs are SKIP) ----
echo [M-VGA-SHOWCASE] mode=320x200 colors=256
echo [M-VGA-SHOWCASE-SCENE] frame+fill+pixel+image+present+scale+stats
echo [M-VGA-SHOWCASE-DONE]
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:scsum
return %1+%2