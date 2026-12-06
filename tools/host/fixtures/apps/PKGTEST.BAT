@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of PKGTEST.BAT's [M-RICH-*] block. The real app also uses
rem hardware verbs (reported as SKIP by tools/host_apps_gate.py); this fixture
rem runs ONLY the additive batch-language surfaces on the REAL interpreter.
echo [M-RICH-PKGTEST] host language extract
echo [M-DOS-PKGTEST] screen=PKGTEST-HEADLESS panels=0 head="NONE" theme=mono bars=0 table=N spark=0 status=N
set W=package
str /rev W RV
str /count W a RC
str /pad W 10 RP -
map /set RCFG host p4
map /set RCFG port 80
for /K %%k in (RCFG) do echo [M-RICH-PKGTEST-K] %%k=%%l
map /values RCFG VV
func :richsum 20 22
echo [M-RICH-PKGTEST-F] result=%RESULT%
echo [M-RICH-PKGTEST-S] rev=%RV% count=%RC% pad=%RP% vals=%VV[0]%,%VV[1]%
trap /on errorlevel :richerr
trap /raise 4 "apps probe"
echo [M-RICH-PKGTEST] handler skipped WRONG
:richafter
trap /clear
rem ---- HOST-SAFE VGA MARKER EXTRACT (gfx vga verbs are SKIP) ----
echo [M-VGA-PKGTEST] mode=320x200 colors=256
echo [M-VGA-PKGTEST-SCENE] frame+fill+pixel+image+present+scale+stats
echo [M-VGA-PKGTEST-DONE]
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:richerr
echo [M-RICH-PKGTEST-T] code=%TRAP_CODE% msg=%TRAP_MSG%
goto :richafter

:richsum
return %1+%2
