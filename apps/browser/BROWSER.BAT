@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  BROWSER.BAT - the one browser front door.
rem
rem  Opens a page in the browser modal app (the editor design language:
rem  address bar, page, status bar, links/history/bookmarks/tabs). With no
rem  argument it opens the offline showcase page; a URL or SD/USB path opens
rem  that target. This replaces the retired WEB.BAT website shim - the static
rem  site under /WEB/ is unchanged and is the default target.
rem
rem  Markers: [M-BROWSER] / [M-BROWSER-OPEN] / [M-BROWSER-DONE] /
rem           [M-BROWSER-FAIL] + the shared [M-RICH-BROWSER-*] tour.
rem =====================================================================
setlocal
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
set DOS_THEME=ice
echo [M-BROWSER]
echo [M-DOS-BROWSER] screen=BROWSER panels=3 head="P4 BROWSER" theme=ice bars=1 table=N spark=0 status=Y
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel BROWSER
title "Browser"

rem No argument: the offline showcase page on the app drive (SD or USB).
set BROWSER_URL=%1
if "%BROWSER_URL%"=="" set BROWSER_URL=%APPDRIVE%/WEB/INDEX.HTML

echo [M-BROWSER-OPEN]
browser app "%BROWSER_URL%"
if errorlevel 1 goto :fail

rem Shared v1.7 language tour (the body lives in APPLIB - no duplication).
echo [M-RICH-BROWSER] browser modal app
gosub %APPROOT%/APPLIB.BAT::rich BROWSER
echo [M-BROWSER-DONE]
goto :eof

:fail
echo [M-BROWSER-FAIL]
echo browser: could not open %BROWSER_URL%.
echo [M-BROWSER-DONE]
goto :eof
