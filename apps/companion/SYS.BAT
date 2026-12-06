@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  SYS.BAT - Live System dashboard.
rem  Uses TUI fullscreen with draw boxes for each panel, falls back to
rem  appmode if TUI not available. Shows sysinfo, mem, ps, battery, wifi.
rem =====================================================================

:main
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
title "Live System"
echo [M-SYS]
gosub :rich_sys
rem Layout: the shell publishes the grid (80x25 landscape, 80x97 portrait).
rem The System panel grows into the extra rows; the Memory/Tasks pair stays
rem on the bottom rows (15..24), split at the grid's middle column.
if "%TUICOLS%"=="" set TUICOLS=80
if "%TUIROWS%"=="" set TUIROWS=25
set /a BM=%TUIROWS%-10 > NUL
set /a LW=%TUICOLS%/2 > NUL
set /a RX=%LW%+1 > NUL
set /a RW=%TUICOLS%-%RX%+1 > NUL
tui fullscreen on
draw clear screen
set DOS_THEME=green
gosub %APPROOT%/APPLIB.BAT::header "SYSTEM DASHBOARD" "[M-RICH-SYS] heap + tasks + uptime"
gosub %APPROOT%/APPLIB.BAT::tile 1 5 40 12 double "MEMORY BANKS"
gosub %APPROOT%/APPLIB.BAT::meter 4 8 32 72 "HEAP 72%"
gosub %APPROOT%/APPLIB.BAT::meter 4 11 32 45 "PSRAM 45%"
gosub %APPROOT%/APPLIB.BAT::tile 43 5 37 12 single "TASK LOAD"
gosub %APPROOT%/APPLIB.BAT::table 45 8 "Task|State|Hz" "idle|RUN|60" "wifi|SLEEP|10" "tui|RUN|30"
gosub %APPROOT%/APPLIB.BAT::sparkline 46 14 3 20 40 60 35 75 55
gosub %APPROOT%/APPLIB.BAT::statusbar 21 "uptime=live  panels=4" "v view  s save  q quit"
echo [M-DOS-SYS] screen=SYS-DASHBOARD panels=4 head="SYSTEM DASHBOARD" theme=green bars=2 table=Y spark=1 status=Y
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel SYS
gosub %APPROOT%/APPLIB.BAT::panel 4 10 single "System - View opens the local HTML guide"
draw box 1 %BM% %LW% 10 single "Memory (heap + PSRAM)"
draw box %RX% %BM% %RW% 10 single "Tasks"
draw text 5 6 "System dashboard ready"
draw text 5 7 "Use View for the HTML guide"
draw text 5 8 "Use Save to keep a snapshot on the app drive"
draw run 48 2 "[M-RICH-SYS] map/func" /fg 11 /bg 0
goto :refresh

rem ---- v1.6 richer-language showcase ------------------------------------
rem [M-RICH-SYS] previews the dashboard sections via map /set + for /K,
rem str /pad and func/return; every reading is still done by the real verbs.
:rich_sys
echo [M-RICH-SYS] dashboard language tour
map /set SECTS identity about
map /set SECTS system mem
for /K %%k in (SECTS) do echo [M-RICH-SYS-K] %%k=%%l
set SW=sysinfo
str /pad SW 10 SP .
func :secttotal 8 4
echo [M-RICH-SYS-F] sections=%RESULT%
echo [M-RICH-SYS-S] pad=%SP%
return

:secttotal
return %1+%2

:refresh
list "Dashboard" "Refresh" "View details" "Save snapshot" "Services" "Packages" "Back"
on %errorlevel%+1 goto :do_refresh,:view_details,:save,:services,:packages,:back
goto :back
:do_refresh
draw clear screen
gosub %APPROOT%/APPLIB.BAT::bar 1 3 double "LIVE SYSTEM DASHBOARD"
gosub %APPROOT%/APPLIB.BAT::panel 4 10 single "System - Refreshed"
draw box 1 %BM% %LW% 10 single "Memory (heap + PSRAM)"
draw box %RX% %BM% %RW% 10 single "Tasks"
draw text 5 6 "Refreshed at %TIME%"
goto refresh
:view_details
rem Help/about flow: a small local page deployed by app_manifest to
rem <drive>/DOCS/SYS.HTML, rendered by the v1.4.3 blocking `html` verb
rem (Esc or q closes it). No network is touched.
draw hold off
draw close
html %APPDRIVE%/DOCS/SYS.HTML
if errorlevel 1 dialog "Details" "Heap, tasks and uptime are shown above. Push apps/push_apps.py to install DOCS/SYS.HTML." "OK"
goto refresh
:save
sysinfo > %APPDRIVE%/SYS_SNAP.TXT
mem >> %APPDRIVE%/SYS_SNAP.TXT
ps /O:C >> %APPDRIVE%/SYS_SNAP.TXT
echo [M-SYS-SAVED]
dialog "Saved" "Snapshot saved to %APPDRIVE%/SYS_SNAP.TXT" "OK"
goto refresh
:back
echo [M-SYS-BACK]
tui fullscreen off
draw clear screen
goto :eof

rem ---- Background services: run the service loop, inspect the alarm
rem      scheduler, and fire the agenda job. ----
:services
echo [M-SYS-SVC]
list "Services" "Status" "Start background service" "Stop service" "List alarms" "Run agenda now" "Back"
if errorlevel 255 goto :svc_back
if errorlevel 5 goto :svc_back
if errorlevel 4 goto :svc_agenda
if errorlevel 3 goto :svc_list
if errorlevel 2 goto :svc_stop
if errorlevel 1 goto :svc_start
goto :svc_status

:svc_status
echo [M-SVC-STATUS]
tasks
service list
alarm status
cal next
dialog "Services" "Jobs, services, alarm status and the next alarm are shown above." "OK"
goto :services

:svc_start
echo [M-SVC-START]
service install svc "SVC" /restart
service start svc
dialog "Services" "Companion service installed (/restart) and started. Use Stop service (taskkill only restarts it)." "OK"
goto :services

:svc_stop
echo [M-SVC-STOP]
service stop svc
dialog "Services" "Service stopped (admin stop: no restart)." "OK"
goto :services

:svc_list
echo [M-SVC-LIST]
alarm list
cal next
dialog "Services" "Alarms listed above. Schedule more with: alarm add <date> <time> /run:AGENDA.BAT" "OK"
goto :services

:svc_agenda
echo [M-SVC-AGENDA]
call AGENDA.BAT
dialog "Services" "Agenda job finished." "OK"
goto :services

:svc_back
goto :refresh

rem ---- Packaged SD apps: list/verify/install/remove via `pkg`. Bundles are
rem      pushed to PKGS/<APP>/ by apps/push_pkgs.py. ----
:packages
echo [M-SYS-PKG]
pkg list
list "Packages" "Verify all installed" "App info" "Install from PKGS" "Remove app" "Back"
if errorlevel 255 goto :refresh
if errorlevel 4 goto :refresh
if errorlevel 3 goto :pkg_remove
if errorlevel 2 goto :pkg_install
if errorlevel 1 goto :pkg_info
goto :pkg_verify

:pkg_verify
echo [M-PKG-VERIFY]
pkg check
dialog "Packages" "Every installed app was CRC-checked above." "OK"
goto :packages

:pkg_info
echo [M-PKG-INFO]
set /p PA=App name:
pkg info %PA%
pkg verify %PA%
dialog "Packages" "Info and verification shown above." "OK"
goto :packages

:pkg_install
echo [M-PKG-INSTALL]
set /p PA=App name to install:
pkg install %PA%
dialog "Packages" "Install finished (see transcript for CRCs)." "OK"
goto :packages

:pkg_remove
echo [M-PKG-REMOVE]
set /p PA=App name to remove:
pkg remove %PA%
dialog "Packages" "Remove finished (see transcript)." "OK"
goto :packages
