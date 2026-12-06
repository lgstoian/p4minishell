@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of WEBAPP.BAT's [M-RICH-*] block. The real app also uses
rem hardware verbs (reported as SKIP by tools/host_apps_gate.py); this fixture
rem runs ONLY the additive batch-language surfaces on the REAL interpreter.
echo [M-RICH-WEBAPP] host language extract
echo [M-DOS-WEBAPP] screen=WEBAPP-FORMS panels=2 head="WEBAPP FORMS" theme=ice bars=0 table=N spark=0 status=Y
set W=webapp
str /rev W RV
str /count W e RC
str /pad W 10 RP -
map /set RCFG host p4
map /set RCFG port 80
for /K %%k in (RCFG) do echo [M-RICH-WEBAPP-K] %%k=%%l
map /values RCFG VV
func :richsum 20 22
echo [M-RICH-WEBAPP-F] result=%RESULT%
echo [M-RICH-WEBAPP-S] rev=%RV% count=%RC% pad=%RP% vals=%VV[0]%,%VV[1]%
trap /on errorlevel :richerr
trap /raise 4 "apps probe"
echo [M-RICH-WEBAPP] handler skipped WRONG
:richafter
trap /clear
rem ---- HOST-SAFE VGA MARKER EXTRACT (gfx vga verbs are SKIP) ----
echo [M-VGA-WEBAPP] mode=320x200 colors=256
echo [M-VGA-WEBAPP-SCENE] frame+fill+pixel+image+present+scale+stats
echo [M-VGA-WEBAPP-DONE]
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:richerr
echo [M-RICH-WEBAPP-T] code=%TRAP_CODE% msg=%TRAP_MSG%
goto :richafter

:richsum
return %1+%2
