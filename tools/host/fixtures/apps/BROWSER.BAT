@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of BROWSER.BAT's additive block. `browser app` is a
rem modal surface (reported as SKIP by tools/host_apps_gate.py); this fixture
rem runs ONLY the additive batch-language surfaces on the REAL interpreter.
echo [M-RICH-BROWSER] host language extract
echo [M-DOS-BROWSER] screen=BROWSER panels=3 head="P4 BROWSER" theme=ice bars=1 table=N spark=0 status=Y
set W=browser
str /rev W RV
str /count W r RC
str /pad W 10 RP -
map /set RCFG host p4
map /set RCFG port 80
for /K %%k in (RCFG) do echo [M-RICH-BROWSER-K] %%k=%%l
map /values RCFG VV
func :richsum 20 22
echo [M-RICH-BROWSER-F] result=%RESULT%
echo [M-RICH-BROWSER-S] rev=%RV% count=%RC% pad=%RP% vals=%VV[0]%,%VV[1]%
trap /on errorlevel :richerr
trap /raise 4 "browser probe"
echo [M-RICH-BROWSER] handler skipped WRONG
:richafter
trap /clear
rem ---- HOST-SAFE VGA MARKER EXTRACT (gfx vga verbs are SKIP) ----
echo [M-VGA-BROWSER] mode=320x200 colors=256
echo [M-VGA-BROWSER-SCENE] frame+fill+pixel+image+present+scale+stats
echo [M-VGA-BROWSER-DONE]
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:richerr
echo [M-RICH-BROWSER-T] code=%TRAP_CODE% msg=%TRAP_MSG%
goto :richafter

:richsum
return %1+%2
