@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  SHEET.BAT - interactive spreadsheet on the ONE csv grid + calc engine.
rem  Loads a CSV from SD (or %APPDRIVE%), draws a boxed DOS grid with row/col
rem  headers and a status bar, navigates with IJKL (the keyboard nav page also
rem  feeds arrow keys), edits a cell with csv set, recalculates with csv eval,
rem  and saves a computed grid. Markers: [M-SHEET-*] and [M-DOS-SHEET].
rem  No second parser or evaluator: csv owns the grid, calc owns =EXPR.
rem =====================================================================
setlocal
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
echo [M-SHEET]
echo [M-RICH-SHEET] csv grid language tour
gosub %APPROOT%/APPLIB.BAT::rich SHEET
title "MicroSheet"
set DOS_THEME=amber
set SHEETFILE=%APPDRIVE%/SHEET.CSV
if not "%1"=="" set SHEETFILE=%1

rem A present-but-empty/corrupt file must be re-seeded too: `csv rows` on an
rem empty file reports 0 rows with success, so test the row count, not
rem `if exist` and not the errorlevel (a 0-byte SHEET.CSV used to skip seeding).
set SR=0
if exist %SHEETFILE% csv rows %SHEETFILE% /b /v:SR
if %SR% GTR 0 goto :loaded
rem First run: seed the shipped demo grid (literal, A1 and R1C1 formulas).
rem DEMO.CSV is deployed to the drive root by apps/app_manifest.py; fall back
rem to the same two rows if an older install has no demo file.
copy %APPDRIVE%/DEMO.CSV %SHEETFILE% > NUL
rem Re-read instead of trusting the copy: if the demo file is missing or the
rem card refused the write, the literal rows still make a usable grid.
csv rows %SHEETFILE% /b /v:SR
if %SR% LSS 1 echo 10,20,=A1+B1 > %SHEETFILE%
if %SR% LSS 1 echo =SUM(A1:B1),data,=R1C1*2 >> %SHEETFILE%

:loaded
csv rows %SHEETFILE% /b /v:SR
if errorlevel 1 goto :badfile
csv cols %SHEETFILE% /b /v:SC
if errorlevel 1 goto :badfile
echo [M-SHEET-LOAD] file=%SHEETFILE% rows=%SR% cols=%SC%
set ROW=1
set COL=1
keyboard nav on

:redraw
draw clear screen
gosub %APPROOT%/APPLIB.BAT::header "MICROSHEET" "csv grid + calc formulas"
gosub %APPROOT%/APPLIB.BAT::tile 1 4 78 16 double "GRID"
gosub %APPROOT%/APPLIB.BAT::statusbar 22 "file=%SHEETFILE%" "IJKL move  E edit  S save  Q quit"
rem Row gutter + column letters: the grid's row/col headers.
draw text 3 5 "ROW   A      B      C      D      E      F" 14
draw text 3 6 "1" 14
draw text 3 7 "2" 14
draw text 3 8 "3" 14
draw text 3 9 "4" 14
draw run 3 11 "CURSOR R%ROW% C%COL%" /fg 11 /bg 0
csv eval %SHEETFILE%
echo [M-SHEET-RECALC] rows=%SR% cols=%SC%
echo [M-DOS-SHEET] screen=SHEET-GRID panels=2 head="MICROSHEET" theme=amber bars=0 table=Y spark=0 status=Y

:keys
rem Key order defines the ERRORLEVEL: i=1 j=2 k=3 l=4 s=5 e=6 q=7.
choice /C:ijklseq /N "Move IJKL / edit E / save S / quit Q"
if errorlevel 7 goto :quit
if errorlevel 6 goto :edit
if errorlevel 5 goto :save
if errorlevel 4 goto :right
if errorlevel 3 goto :left
if errorlevel 2 goto :down
if errorlevel 1 goto :up
goto :keys

:up
if %ROW% LEQ 1 goto :keys
set /a ROW=ROW-1 > NUL
echo [M-SHEET-NAV] key=UP row=%ROW% col=%COL%
goto :redraw

:down
if %ROW% GEQ %SR% goto :keys
set /a ROW=ROW+1 > NUL
echo [M-SHEET-NAV] key=DOWN row=%ROW% col=%COL%
goto :redraw

:left
if %COL% LEQ 1 goto :keys
set /a COL=COL-1 > NUL
echo [M-SHEET-NAV] key=LEFT row=%ROW% col=%COL%
goto :redraw

:right
if %COL% GEQ %SC% goto :keys
set /a COL=COL+1 > NUL
echo [M-SHEET-NAV] key=RIGHT row=%ROW% col=%COL%
goto :redraw

:edit
ask /v:SVAL "R%ROW%C%COL% value (literal or =formula)"
if errorlevel 1 goto :keys
if "%SVAL%"=="" goto :keys
csv set %SHEETFILE% %ROW% %COL% %SVAL%
if errorlevel 1 goto :keys
echo [M-SHEET-EDIT] r=%ROW% c=%COL% value=%SVAL%
goto :redraw

:save
csv eval %SHEETFILE% /b > %APPDRIVE%/SHEET.VAL
echo [M-SHEET-SAVE] file=%APPDRIVE%/SHEET.VAL rows=%SR% cols=%SC%
dialog "MicroSheet" "Computed grid saved." "OK"
goto :redraw

:badfile
dialog "MicroSheet" "Cannot open %SHEETFILE%." "OK"

:quit
keyboard nav off
draw clear screen
echo [M-SHEET-CLOSE]
return
