@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of PIM.BAT's [M-RICH-*] block. The real hub also uses
rem the modal `list` menu, the APPLIB page helpers and the four PIM modules
rem (all reported as SKIP by tools/host_apps_gate.py); this fixture runs ONLY
rem the additive batch-language surfaces on the REAL interpreter.
echo [M-RICH-PIM] host language extract
echo [M-DOS-PIM] screen=PIM-HUB panels=3 head="PIM HUB" theme=green bars=2 table=Y spark=0 status=Y
set W=pimhub
str /rev W RV
str /count W a RC
str /pad W 10 RP -
map /set RCFG host p4
map /set RCFG port 80
for /K %%k in (RCFG) do echo [M-RICH-PIM-K] %%k=%%l
map /values RCFG VV
func :richsum 20 22
echo [M-RICH-PIM-F] result=%RESULT%
echo [M-RICH-PIM-S] rev=%RV% count=%RC% pad=%RP% vals=%VV[0]%,%VV[1]%
rem ---- HOST CELL DASHBOARD: real draw verbs, one tui_frame core ----
rem draw verbs execute in the host batch runner against the ONE tui_frame cell core
draw box 1 1 80 3 double 10 0 "PIM HUB"
draw run 3 2 "PIM-HUB / CONTACTS TASKS TODAY AGENDA" /fg 14 /bg 0
draw box 2 4 38 11 single 10 0 "MODULES"
draw run 4 6 "PIM / MODULES" /fg 14 /bg 0
draw box 40 4 37 11 double 10 0 "ABOUT"
draw run 42 6 "PIM-HUB / ONE DB STORE" /fg 14 /bg 0
draw table 42 8 10 0 "ID|NAME|VAL" "01|PIM|100" "02|HUB|100"
draw bar 4 8 34 100 # . 14 0
draw box 2 15 76 8 single 10 0 "HUB"
draw run 4 17 "PIM-HUB / PERSONAL INFORMATION" /fg 14 /bg 0
draw run 44 17 "F1 HELP  F2 NEXT  F9 EXIT" /fg 14 /bg 0
rem ---- END HOST CELL DASHBOARD ----
trap /on errorlevel :richerr
trap /raise 4 "apps probe"
echo [M-RICH-PIM] handler skipped WRONG
:richafter
trap /clear
rem ---- HOST-SAFE VGA MARKER EXTRACT (gfx vga verbs are SKIP) ----
echo [M-VGA-PIM] mode=320x200 colors=256
echo [M-VGA-PIM-SCENE] frame+fill+pixel+image+present+scale+stats
echo [M-VGA-PIM-DONE]
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:richerr
echo [M-RICH-PIM-T] code=%TRAP_CODE% msg=%TRAP_MSG%
goto :richafter

:richsum
return %1+%2
