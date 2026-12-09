@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  MEMLOG.BAT - ambient memory-logging service. Every tick it appends one
rem  `date,time,heap-free` CSV line to %APPDRIVE%/MEMLOG.CSV under the `memlog`
rem  mutex (so a second instance, or a manual sample, can never interleave
rem  a line) and sets the `memlogtick` event for any waiter. `mem` also
rem  reports the PSRAM pool; this service keeps the bounded heap series.
rem  Past 200 lines it rotates to MEMLOG.OLD first (two files, never growth
rem  without bound).
rem  Install with `service install memlog "MEMLOG" /restart`. Headless
rem  (mem/for/set/append/lock/signal/delay only).
rem  Markers: [M-MEMLOG] / [M-MEMLOG-SAMPLE].
rem  Tick ms comes from %1 (default 300000 = 5 min; the suite passes 2000).
rem =====================================================================
setlocal
echo [M-MEMLOG]  logger started (mem reports heap + PSRAM)
echo [M-DOS-MEMLOG] screen=MEMLOG-HEADLESS panels=0 head="NONE" theme=mono bars=0 table=N spark=0 status=N
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel MEMLOG
set every=300000
if not "%1"=="" set every=%1
rem ---- v1.6 richer-language showcase -----------------------------------
rem [M-RICH-MEMLOG] one-shot headless str/map/forK/func tour; the CSV tick
rem loop and the memlog mutex are unchanged.
echo [M-RICH-MEMLOG] headless language tour
gosub %APPROOT%/APPLIB.BAT::rich MEMLOG
:loop
lock memlog
mem > %APPDRIVE%/_memlog.txt
set heapf=0
set heapt=1
rem ONE shared mem.heap parser (APPLIB) publishes heapf/heapt into this scope.
gosub %APPROOT%/APPLIB.BAT::memfree %APPDRIVE%/_memlog.txt heapf heapt
if not exist %APPDRIVE%/MEMLOG.CSV write %APPDRIVE%/MEMLOG.CSV date,time,heap_free
rem `for /f` does not expand variables in its file list: read the CSV from the
rem app drive through a temporary cd, then restore the caller's directory.
set OLDDIR=%CD%
cd %APPDRIVE%/
set lines=0
for /f %%a in (MEMLOG.CSV) do set /a lines+=1 > NUL
cd %OLDDIR%
set OLDDIR=
if %lines% GTR 200 copy %APPDRIVE%/MEMLOG.CSV %APPDRIVE%/MEMLOG.OLD > NUL
if %lines% GTR 200 write %APPDRIVE%/MEMLOG.CSV date,time,heap_free
append %APPDRIVE%/MEMLOG.CSV %DATE%,%TIME%,%heapf%
unlock memlog
echo [M-MEMLOG-SAMPLE] heap %heapf%
signal memlogtick
rem `delay` clamps at P4_CONFIG_DELAY_MAX_MS (10 s), so sleep in bounded
rem slices until the full interval has elapsed (the default really is 5 min).
set /a slept=0 > NUL
:sleep_loop
if %slept% GEQ %every% goto sleep_done
set /a remain=%every%-%slept% > NUL
if %remain% GTR 10000 set remain=10000
delay %remain%
if errorlevel 1 goto stopped
set /a slept+=%remain% > NUL
goto sleep_loop
:sleep_done
goto loop
:stopped
echo [M-MEMLOG] logger stopped
endlocal
goto :eof
