@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  AGENDA.BAT - agenda job: print today's and the next alarm, notify.
rem  Safe to run in the foreground (Services - Run agenda now) or in the
rem  background by scheduling it: alarm add DATE TIME /run:AGENDA.BAT
rem  (see command.md for the exact alarm add syntax).
rem  Markers: [M-AGENDA] / [M-AGENDA-DONE].
rem =====================================================================
setlocal

rem `:main` is the PIM hub entry point (gosub %APPROOT%/AGENDA.BAT::main);
rem a standalone `launch AGENDA` falls through the same label.
:main
echo [M-AGENDA]
echo [M-DOS-AGENDA] screen=AGENDA-HEADLESS panels=0 head="NONE" theme=mono bars=0 table=N spark=0 status=N
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel AGENDA
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
title "Agenda"
cal today
cal next
notify /t:3 "agenda checked"
echo [M-AGENDA-DONE]
rem ---- v1.6 richer-language showcase -----------------------------------
rem [M-RICH-AGENDA] headless str/map/forK/func tour; alarms are not changed.
echo [M-RICH-AGENDA] agenda language tour
gosub %APPROOT%/APPLIB.BAT::rich AGENDA
endlocal
goto :eof
