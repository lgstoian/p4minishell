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

draw hold on
draw clear screen
rem Layout follows the live grid: the sheet owns the full width/height above
rem the bottom status band. Every column is a real cell with a separator, not
rem just a blank framed panel.
set /a SBY=%TUIROWS%-2 > NUL
set /a GH=%SBY%-5 > NUL
if %GH% LSS 12 set GH=12
set /a CW=(%TUICOLS%-6)/6 > NUL
if %CW% LSS 6 set CW=6
if %CW% GTR 18 set CW=18
set /a GX=3 > NUL
set /a GY=5 > NUL
set /a GR=(%GH%-4)/2 > NUL
if %GR% LSS 1 set GR=1
set /a VC=%SC% > NUL
if %VC% GTR 6 set VC=6
set /a VR=%SR% > NUL
if %VR% GTR %GR% set VR=%GR%
gosub %APPROOT%/APPLIB.BAT::header "MICROSHEET" "csv grid + calc formulas"
draw box 1 4 %TUICOLS% %GH% double "GRID"
draw text %GX% %GY% "ROW" 14
set /a CC=1 > NUL
:sheet_col_loop
if %CC% GTR %VC% goto :sheet_cols_done
call :drawcol %CC%
set /a CC=%CC%+1 > NUL
goto :sheet_col_loop
:sheet_cols_done
set /a RR=1 > NUL
:sheet_row_loop
if %RR% GTR %VR% goto :sheet_rows_done
call :drawrow %RR%
set /a RR=%RR%+1 > NUL
goto :sheet_row_loop
:sheet_rows_done
draw line 2 6 %TUICOLS% 6 single 8 0
set /a CC=0 > NUL
:sheet_vline_loop
if %CC% GTR %VC% goto :sheet_vlines_done
call :drawvline %CC%
set /a CC=%CC%+1 > NUL
goto :sheet_vline_loop
:sheet_vlines_done
gosub %APPROOT%/APPLIB.BAT::statusbar %SBY% "R%ROW%C%COL%  file=%SHEETFILE%" "IJKL move  E edit  S save  Q quit"
csv eval %SHEETFILE%
echo [M-SHEET-RECALC] rows=%SR% cols=%SC%
echo [M-DOS-SHEET] screen=SHEET-GRID panels=2 head="MICROSHEET" theme=amber bars=0 table=Y spark=0 status=Y
draw refresh
goto :keys

:drawcol
if %1 EQU 1 set CL=A
if %1 EQU 2 set CL=B
if %1 EQU 3 set CL=C
if %1 EQU 4 set CL=D
if %1 EQU 5 set CL=E
if %1 EQU 6 set CL=F
set /a CX=5+(%1-1)*%CW% > NUL
draw text %CX% %GY% "%CL%" 14
goto :eof

:drawvline
set /a LX=4+%1*%CW% > NUL
set /a Y2=%GH%+3 > NUL
if %LX% LSS %TUICOLS% draw line %LX% 5 %LX% %Y2% single 8 0
goto :eof

:drawrow
set /a RY=7+(%1-1)*2 > NUL
draw text %GX% %RY% "%1" 14
set /a CC=1 > NUL
:sheet_cell_loop
if %CC% GTR %VC% goto :sheet_cells_done
call :drawcell %1 %CC%
set /a CC=%CC%+1 > NUL
goto :sheet_cell_loop
:sheet_cells_done
set /a LY=%RY%+1 > NUL
if %LY% LSS %GH% draw line 2 %LY% %TUICOLS% %LY% single 8 0
goto :eof

:drawcell
set /a CX=5+(%2-1)*%CW% > NUL
csv cell %SHEETFILE% %1 %2 /b /q /v:CV
if errorlevel 1 set CV=
if not "%CV%"=="" draw text %CX% %RY% "%CV%" 15
goto :eof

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
draw hold off
draw clear screen
echo [M-SHEET-CLOSE]
return
