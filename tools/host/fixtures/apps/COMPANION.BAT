@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of COMPANION.BAT's [M-RICH-*] block. The real app also uses
rem hardware verbs (reported as SKIP by tools/host_apps_gate.py); this fixture
rem runs ONLY the additive batch-language surfaces on the REAL interpreter.
echo [M-RICH-COMPANION] host language extract
echo [M-DOS-COMPANION] screen=COMPANION-HUB panels=3 head="P4 COMPANION" theme=amber bars=2 table=Y spark=0 status=Y
set W=companion
str /rev W RV
str /count W a RC
str /pad W 10 RP -
map /set RCFG host p4
map /set RCFG port 80
for /K %%k in (RCFG) do echo [M-RICH-COMPANION-K] %%k=%%l
map /values RCFG VV
func :richsum 20 22
echo [M-RICH-COMPANION-F] result=%RESULT%
echo [M-RICH-COMPANION-S] rev=%RV% count=%RC% pad=%RP% vals=%VV[0]%,%VV[1]%
rem ---- HOST CELL DASHBOARD: real draw verbs, one tui_frame core ----
rem draw verbs execute in the host batch runner against the ONE tui_frame cell core
draw box 1 1 80 3 double 14 0 "P4 COMPANION"
draw run 3 2 "COMPANION-HUB / P4 COMPANION LIVE" /fg 12 /bg 0
draw box 2 4 38 11 single 14 0 "HUB"
draw run 4 6 "COMPANION / HUB" /fg 12 /bg 0
draw box 40 4 37 11 double 14 0 "SERVICES"
draw run 42 6 "COMPANION-HUB / SERVICES" /fg 12 /bg 0
draw table 42 8 14 0 "ID|NAME|VAL" "01|COMPANION|76" "02|QUEUE|24"
draw bar 4 8 34 76 # . 12 0
draw box 2 15 76 8 single 14 0 "QUEUE"
draw run 4 17 "COMPANION-HUB / COMPANION ONLINE" /fg 12 /bg 0
draw run 44 17 "F1 HELP  F2 NEXT  F9 EXIT" /fg 12 /bg 0
rem ---- END HOST CELL DASHBOARD ----
trap /on errorlevel :richerr
trap /raise 4 "apps probe"
echo [M-RICH-COMPANION] handler skipped WRONG
:richafter
trap /clear
rem ---- HOST-SAFE VGA MARKER EXTRACT (gfx vga verbs are SKIP) ----
echo [M-VGA-COMPANION] mode=320x200 colors=256
echo [M-VGA-COMPANION-SCENE] frame+fill+pixel+image+present+scale+stats
echo [M-VGA-COMPANION-DONE]
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:richerr
echo [M-RICH-COMPANION-T] code=%TRAP_CODE% msg=%TRAP_MSG%
goto :richafter

:richsum
return %1+%2
