@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  TASKMGR.BAT - batch task manager for P4MiniShell.
rem  Drives the pool verbs (start/taskkill/suspend/resume/nice), the
rem  service registry, and the tmgr_* events through the existing batch
rem  surfaces only (list/menu/dialog/form/set /p, tui boxes): no new
rem  modal, no native code. Every action is also a plain verb, so the
rem  suite drives it over serial exactly like a user.
rem  Markers: [M-TMGR] / [M-TMGR-KILL] / [M-TMGR-SUSP] / [M-TMGR-RES] /
rem  [M-TMGR-NICE] / [M-TMGR-SVC] / [M-TMGR-EVENTS] / [M-TMGR-SAVED] /
rem  [M-TMGR-BACK].
rem =====================================================================

:main
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
title "Task Manager"
echo [M-TMGR]
tui fullscreen on
gosub :rich_tmgr
goto :refresh

rem ---- v1.6 richer-language + modal showcase ----------------------------
rem [M-RICH-TMGR] proves the stacked/suspended session and frame diagnostics
rem are wired, plus map /set + for /K, func/return and str /pad. All state is
rem scoped to this gosub; the pool/services views are not changed.
:rich_tmgr
echo [M-RICH-TMGR] stacked sessions + language tour
mstack /push TMGR
mstack /list
mstack /depth
tui frame status
map /set TMGRJOBS refresh 1
map /set TMGRJOBS kill 2
for /K %%k in (TMGRJOBS) do echo [M-RICH-TMGR-K] %%k=%%l
set TJ=taskmgr
str /pad TJ 12 TP .
func :tmgrjob 2 3
echo [M-RICH-TMGR-F] jobs=%RESULT%
echo [M-RICH-TMGR-S] pad=%TP%
mstack /pop
return

:tmgrjob
return %1+%2

:refresh
draw clear screen
set DOS_THEME=green
gosub %APPROOT%/APPLIB.BAT::header "TASK MANAGER" "[M-RICH-TMGR] jobs + services + events"
gosub %APPROOT%/APPLIB.BAT::tile 1 5 40 12 double "PROCESS TABLE"
gosub %APPROOT%/APPLIB.BAT::table 3 8 "Job|State|Pri" "bg0|RUN|2" "bg1|SLEEP|1" "svc|WAIT|3"
gosub %APPROOT%/APPLIB.BAT::tile 43 5 37 7 single "CPU / HEAP"
gosub %APPROOT%/APPLIB.BAT::meter 46 8 30 64 "CPU 64%"
gosub %APPROOT%/APPLIB.BAT::tile 43 13 37 6 single "EVENT RATE"
gosub %APPROOT%/APPLIB.BAT::sparkline 46 16 3 30 45 20 80 55 90
gosub %APPROOT%/APPLIB.BAT::statusbar 21 "jobs=live  svc=live" "1 refresh  2 kill  3 susp  4 res  q quit"
echo [M-DOS-TASKMGR] screen=TMGR-OVERVIEW panels=4 head="TASK MANAGER" theme=green bars=1 table=Y spark=1 status=Y
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel TMGR
draw text 5 5 "Jobs, services and events (mem reports heap + PSRAM). Pick an action:"
start
ps /O:C
service list
list "Tasks" "Refresh view" "Kill job" "Suspend job" "Resume job" "Job priority" "Services" "Events" "Save snapshot" "Back" "Rich modal"
on %errorlevel%+1 goto :do_refresh,:tm_kill,:tm_susp,:tm_res,:tm_nice,:tm_svc,:tm_events,:tm_save,:tm_back,:tm_rich
goto :tm_back

:do_refresh
goto :refresh

:tm_kill
echo [M-TMGR-KILL]
set /p TMJ=Job to kill (bg0..):
taskkill %TMJ%
dialog "Kill" "Stop requested (see transcript for the result)." "OK"
goto :refresh

:tm_susp
echo [M-TMGR-SUSP]
set /p TMJ=Job to suspend (bg0..):
suspend %TMJ%
dialog "Suspend" "Freeze requested (taskkill still applies on resume)." "OK"
goto :refresh

:tm_res
echo [M-TMGR-RES]
set /p TMJ=Job to resume (bg0..):
resume %TMJ%
dialog "Resume" "Thaw requested (see transcript for the result)." "OK"
goto :refresh

:tm_nice
echo [M-TMGR-NICE]
set /p TMJ=Job for priority (bg0..):
set /p TMP=Priority 1..3 (or +n/-n):
nice %TMJ% %TMP%
dialog "Priority" "Priority change requested (see transcript)." "OK"
goto :refresh

:tm_svc
echo [M-TMGR-SVC]
service list
list "Services" "Start service" "Stop service" "Back"
on %errorlevel%+1 goto :tm_svc,:svc_start,:svc_stop,:svc_back
goto :svc_back

:svc_start
set /p TMN=Service name to start:
service start %TMN%
dialog "Services" "Start requested (restart policy still applies)." "OK"
goto :tm_svc

:svc_stop
set /p TMN=Service name to stop:
service stop %TMN%
dialog "Services" "Stopped (admin stop: no restart)." "OK"
goto :tm_svc

:svc_back
goto :refresh

:tm_events
echo [M-TMGR-EVENTS]
dialog "Events" "tmgr_exit fires per job exit; tmgr_svc_restart per supervisor restart; tmgr_pool_full per refused launch. Wait on them with: wait <name>" "OK"
goto :refresh

:tm_save
start /b > %APPDRIVE%/TMGR_SNAP.TXT
ps /b >> %APPDRIVE%/TMGR_SNAP.TXT
service list >> %APPDRIVE%/TMGR_SNAP.TXT
echo [M-TMGR-SAVED]
dialog "Saved" "Snapshot saved to %APPDRIVE%/TMGR_SNAP.TXT" "OK"
goto :refresh

:tm_rich
rem [M-RICH-TMGR-MODAL] interactive picker + async progress on the ONE modal runtime.
echo [M-RICH-TMGR-MODAL] picker/progress
mpick /items Refresh^|Kill^|Suspend^|Resume /title "Rich picker" /v:RICHSELECT
mprog /run "Working" /total 3 /step 1 /t:2 /v:RICHPROG
echo [M-RICH-TMGR-MODAL] picked %RICHSELECT%
goto :refresh

:tm_back
echo [M-TMGR-BACK]
tui fullscreen off
draw clear screen
goto :eof
