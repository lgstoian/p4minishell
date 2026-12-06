@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  TODAY.BAT - one agenda screen merging the existing owners.
rem  `pim today` (components/pim) reads alarm/cal, tasks and notes through
rem  their one owners and renders one ordered DOS panel with [M-PIM-*]
rem  markers. No second store, no second dispatcher: this shim only draws
rem  the frame and offers the existing contacts/tasks front doors.
rem =====================================================================
setlocal

rem `:main` is the PIM hub entry point (gosub %APPROOT%/TODAY.BAT::main);
rem a standalone `launch TODAY` falls through the same label.
:main
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
echo [M-TODAY]
title "Agenda / Today"
pim init
if errorlevel 2 dialog "Agenda" "PIM store unavailable." "OK" & goto :eof
echo [M-RICH-TODAY] agenda language tour
gosub %APPROOT%/APPLIB.BAT::rich TODAY

:menu
draw clear screen
set DOS_THEME=ice
gosub %APPROOT%/APPLIB.BAT::header "AGENDA / TODAY" "alarms, tasks and notes on one screen"
gosub %APPROOT%/APPLIB.BAT::tile 1 5 55 12 double "TODAY"
gosub %APPROOT%/APPLIB.BAT::tile 58 5 21 12 single "SOURCES"
gosub %APPROOT%/APPLIB.BAT::statusbar 21 "sources=alarm+cal+tasks+notes" "1 refresh  2 contacts  3 tasks  q back"
echo [M-DOS-TODAY] screen=AGENDA-TODAY panels=2 head="AGENDA / TODAY" theme=ice bars=0 table=N spark=0 status=Y
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel TODAY
rem The C renderer emits the [M-PIM-TODAY*] lines; the panel above is the
rem single visual frame they land in.
pim today
echo.
list "Agenda" "Refresh" "Contacts" "Tasks" "Back"
on %errorlevel%+1 goto :refresh,:contacts,:tasks,:back
goto :back

:refresh
goto :menu

:contacts
call %APPDRIVE%/CONTACTS.BAT
goto :menu

:tasks
call %APPDRIVE%/TASKS.BAT
goto :menu

:back
draw clear screen
endlocal
goto :eof
