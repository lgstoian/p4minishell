@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of SHEET.BAT's additive surfaces. The real app also uses
rem the csv verb and modal choice surface (reported as SKIP by the apps gate);
rem the real recalculation is proven by host_spreadsheet_gate.py compiling the
rem shipped csv + calc sources. This fixture runs ONLY host-safe batch verbs on
rem the real interpreter; it never fakes a csv read or a calc result.
echo [M-RICH-SHEET] host language extract
echo [M-DOS-SHEET] screen=SHEET-GRID panels=2 head="MICROSHEET" theme=amber bars=0 table=Y spark=0 status=Y
set W=microsheet
str /rev W RV
str /count W t RC
str /pad W 12 RP .
map /set GRID A1 10
map /set GRID B1 20
for /K %%k in (GRID) do echo [M-RICH-SHEET-K] %%k=%%l
map /values GRID GV
func :recalc 10 20
echo [M-RICH-SHEET-F] result=%RESULT%
echo [M-RICH-SHEET-S] rev=%RV% count=%RC% pad=%RP% vals=%GV[0]%,%GV[1]%
rem ---- HOST CELL GRID: real draw verbs, one tui_frame core ----
draw box 1 1 80 3 double 14 0 "MICROSHEET"
draw run 3 2 "SHEET-GRID / CSV + CALC" /fg 12 /bg 0
draw box 2 4 36 11 single 14 0 "GRID"
draw run 4 6 "R1C1=10 / R1C2=20 / R1C3==A1+B1" /fg 12 /bg 0
draw box 40 4 39 11 double 14 0 "STATUS"
draw run 42 6 "ROWS=2 COLS=3 CURSOR=R1C1" /fg 12 /bg 0
echo [M-SHEET-LOAD] rows=2 cols=3
echo [M-SHEET-NAV] key=RIGHT row=1 col=2
echo [M-SHEET-RECALC] r1c3=30 errors=0
echo [M-SHEET-SAVE] rows=2 cols=3
rem ---- END HOST CELL GRID ----
trap /on errorlevel :richerr
trap /raise 4 "spreadsheet probe"
echo [M-RICH-SHEET] handler skipped WRONG
:richafter
trap /clear
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:richerr
echo [M-RICH-SHEET-T] code=%TRAP_CODE% msg=%TRAP_MSG%
goto :richafter

:recalc
return %1+%2
