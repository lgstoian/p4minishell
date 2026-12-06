@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  TASKS.BAT - to-do list on the ONE PIM db store.
rem  Every record goes through `pim task ...` (components/pim over db);
rem  TODAY.BAT reads the same records, so there is no second store and no
rem  second dispatcher. Uses the form/list/dialog modal surfaces and APPLIB.
rem  Markers: [M-PIM-TASK] / [M-DOS-TASKS].
rem =====================================================================
setlocal

rem `:main` is the PIM hub entry point (gosub %APPROOT%/TASKS.BAT::main);
rem a standalone `launch TASKS` falls through the same label.
:main
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
echo [M-TASKS]
title "Tasks"
pim init
if errorlevel 2 dialog "Tasks" "PIM store unavailable." "OK" & goto :eof
echo [M-RICH-TASKS] tasks language tour
gosub %APPROOT%/APPLIB.BAT::rich TASKS

:menu
draw clear screen
set DOS_THEME=amber
gosub %APPROOT%/APPLIB.BAT::header "TASKS" "pim records on the one db store"
gosub %APPROOT%/APPLIB.BAT::tile 1 5 33 12 double "TO-DO"
gosub %APPROOT%/APPLIB.BAT::tile 36 5 43 12 single "DETAIL"
gosub %APPROOT%/APPLIB.BAT::statusbar 21 "store=PIM.DB  cat=tasks" "1 new  2 list  3 view  4 done  5 del  q back"
echo [M-DOS-TASKS] screen=TASKS-DB panels=2 head="TASKS" theme=amber bars=0 table=N spark=0 status=Y
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel TASKS
draw text 5 8 "Due dates feed the agenda TODAY view" 14
list "Tasks" "New task" "List tasks" "View task" "Toggle done" "Delete task" "Back"
on %errorlevel%+1 goto :add,:list,:view,:toggle,:del,:back
goto :back

:add
rem No `Done` checkbox here: `pim task add` has no `/done:` option (only
rem `pim task update` accepts it), so a collected flag could never be stored.
rem Completion is owned by the existing `pim task done <id> <0|1>` toggle.
form /t:30 "New task" "Title=text:TTITLE" "Due=text:TDUE" "Priority=range:0-9:TPRI"
if errorlevel 255 goto :menu
if "%TTITLE%"=="" dialog "Tasks" "A title is required." "OK" & goto :menu
pim task add "%TTITLE%" /due:"%TDUE%" /pri:%TPRI%
if errorlevel 1 dialog "Tasks" "Could not save the task." "OK" & goto :menu
dialog "Tasks" "Saved %TTITLE%." "OK"
goto :menu

:list
pim task list
if errorlevel 2 dialog "Tasks" "Could not read the store." "OK" & goto :menu
pause
goto :menu

:view
ask /v:TID "Task id"
if errorlevel 255 goto :menu
if "%TID%"=="" goto :menu
pim task get %TID%
if errorlevel 1 dialog "Tasks" "No such task." "OK"
pause
goto :menu

:toggle
ask /v:TID "Task id to toggle"
if errorlevel 255 goto :menu
if "%TID%"=="" goto :menu
form /t:30 "Mark task" "Done=check:TDONE"
if errorlevel 255 goto :menu
pim task done %TID% %TDONE%
if errorlevel 1 dialog "Tasks" "Could not update the task." "OK" & goto :menu
dialog "Tasks" "Task updated." "OK"
goto :menu

:del
ask /v:TID "Task id to delete"
if errorlevel 255 goto :menu
if "%TID%"=="" goto :menu
pim task del %TID%
if errorlevel 1 dialog "Tasks" "Could not delete that task." "OK" & goto :menu
dialog "Tasks" "Deleted %TID%." "OK"
goto :menu

:back
draw clear screen
endlocal
goto :eof
