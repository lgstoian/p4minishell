@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  SVC.BAT - resident background service demo. Install once with
rem  `service install svc "SVC" /restart` (autostart persists across
rem  reboots in sd:/SERVICES.INI); stop with `service stop svc`.
rem  Killing it with `taskkill` counts as unexpected: the supervisor
rem  restarts it (that is the TSR contract - `service stop` is the off
rem  switch, not taskkill).
rem  Runs on a background worker, so it uses only headless-safe verbs (no
rem  draw/modal/choice/pause/gfx - those refuse in background jobs). Shows
rem  how a batch app can keep time-based work, calendar checks and DB
rem  maintenance running while the shell stays live.
rem  Markers: [M-SVC] / [M-SVC-TICK] / [M-SVC] stopped.
rem =====================================================================
setlocal
echo [M-SVC]  service started
echo [M-DOS-SVC] screen=SVC-HEADLESS panels=0 head="NONE" theme=mono bars=0 table=N spark=0 status=N
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel SVC
title "Companion Service"
notify /t:3 "background service running"
rem ---- v1.6 richer-language showcase -----------------------------------
rem [M-RICH-SVC] one-shot headless str/map/forK/func tour; the tick loop is
rem unchanged and no display verb is used in this background service.
echo [M-RICH-SVC] headless language tour
gosub %APPROOT%/APPLIB.BAT::rich SVC
:loop
rem Each tick: report the next scheduled alarm and keep the record store
rem warm. Output lands in the shared transcript (bg-safe deferred writes).
cal next
echo [M-SVC-TICK] checked schedule at %TIME%
rem `delay` clamps at P4_CONFIG_DELAY_MAX_MS (10 s); sleep in bounded slices
rem so the tick really is 20 s, not the 10 s clamp.
set /a slept=0 > NUL
:sleep_loop
if %slept% GEQ 20000 goto sleep_done
set /a remain=20000-%slept% > NUL
if %remain% GTR 10000 set remain=10000
delay %remain%
if errorlevel 1 goto stopped
set /a slept+=%remain% > NUL
goto sleep_loop
:sleep_done
goto loop
:stopped
echo [M-SVC] service stopped
endlocal
goto :eof
