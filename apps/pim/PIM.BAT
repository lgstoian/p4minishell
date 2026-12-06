@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  PIM.BAT - hub for the four personal-information modules.
rem
rem  CONTACTS, TASKS, TODAY and AGENDA stay standalone batch files on the
rem  ONE PIM db store; this hub only frames them and dispatches to their
rem  `:main` entry points (the COMPANION SYS.BAT::main pattern). There is no
rem  second store, no second dispatcher and no copied helper: every module
rem  calls APPLIB for its page/rich/VGA surfaces and `pim` for its records.
rem  Markers: [M-PIM] / [M-RICH-PIM] / [M-DOS-PIM] / [M-PIM-DONE].
rem =====================================================================
setlocal
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
title "PIM Hub"
echo [M-PIM]
set DOS_THEME=green
echo [M-DOS-PIM] screen=PIM-HUB panels=3 head="PIM HUB" theme=green bars=2 table=Y spark=0 status=Y
echo [M-RICH-PIM] hub language tour
gosub %APPROOT%/APPLIB.BAT::rich PIM
goto :menu

rem ---- module dispatch: one list, four existing front doors -------------
:menu
draw clear screen
gosub %APPROOT%/APPLIB.BAT::header "PIM HUB" "contacts / tasks / today / agenda"
gosub %APPROOT%/APPLIB.BAT::tile 1 5 38 12 double "MODULES"
gosub %APPROOT%/APPLIB.BAT::table 3 8 "Module|Store|State" "CONTACTS|pim db|READY" "TASKS|pim db|READY" "TODAY|pim db|READY" "AGENDA|alarm|READY"
gosub %APPROOT%/APPLIB.BAT::tile 41 5 38 12 single "ABOUT"
gosub %APPROOT%/APPLIB.BAT::meter 44 9 30 100 "ONE DB STORE"
gosub %APPROOT%/APPLIB.BAT::statusbar 21 "hub=pim  drive=%APPDRIVE%" "1 contacts  2 tasks  3 today  4 agenda  q quit"
echo [M-PIM-MENU]
list "PIM Hub" "Contacts" "Tasks" "Agenda / Today" "Agenda job" "Quit"
on %errorlevel%+1 goto :opt_contacts,:opt_tasks,:opt_today,:opt_agenda,:opt_exit
goto :menu

:opt_contacts
gosub %APPROOT%/CONTACTS.BAT::main
goto :menu
:opt_tasks
gosub %APPROOT%/TASKS.BAT::main
goto :menu
:opt_today
gosub %APPROOT%/TODAY.BAT::main
goto :menu
:opt_agenda
gosub %APPROOT%/AGENDA.BAT::main
goto :menu
:opt_exit
echo [M-PIM-DONE]
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel PIM
draw clear screen
endlocal
exit /b 0
