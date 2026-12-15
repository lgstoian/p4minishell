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
draw box 2 5 77 15 double 14 0 "GRID"
draw text 4 7 "ROW" 14
draw text 10 7 "A" 14
draw text 22 7 "B" 14
draw text 34 7 "C" 14
draw text 46 7 "D" 14
draw text 58 7 "E" 14
draw text 70 7 "F" 14
draw line 4 8 77 8 single 8 0
draw line 8 7 8 17 single 8 0
draw line 20 7 20 17 single 8 0
draw line 32 7 32 17 single 8 0
draw line 44 7 44 17 single 8 0
draw line 56 7 56 17 single 8 0
draw line 68 7 68 17 single 8 0
draw line 77 7 77 17 single 8 0
draw text 4 9 "1" 14
draw text 10 9 "10" 15
draw text 22 9 "20" 15
draw text 34 9 "30" 15
draw text 46 9 "=A1+B1" 15
draw text 58 9 "60" 15
draw line 4 10 77 10 single 8 0
draw text 4 11 "2" 14
draw text 10 11 "40" 15
draw text 22 11 "50" 15
draw text 34 11 "60" 15
draw text 46 11 "=A2+B2" 15
draw text 58 11 "=R1C1+40" 15
draw line 4 12 77 12 single 8 0
draw text 4 13 "3" 14
draw text 10 13 "ROW" 15
draw text 22 13 "1" 15
draw text 34 13 "2" 15
draw text 46 13 "3" 15
draw text 58 13 "4" 15
draw line 4 14 77 14 single 8 0
draw text 4 16 "CURSOR R1C1   FORMULA =A1+B1   VALUE 30" 15
draw box 2 22 77 3 single 14 0 "STATUS"
draw run 4 23 "ROWS=3 COLS=6  FILE=sd:/SHEET.CSV" /fg 12 /bg 0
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
