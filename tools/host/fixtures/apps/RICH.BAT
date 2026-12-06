@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of RICH.BAT's [M-RICH-RICHG] block. The real app also
rem uses hardware verbs (reported as SKIP by tools/host_apps_gate.py); this
rem fixture runs ONLY the additive batch-language surfaces on the REAL
rem interpreter, plus the opt-in VGA marker contract (gfx vga is SKIP).
echo [M-RICH-RICHG] host language extract
echo [M-DOS-RICHG] screen=RICHG-HEADLESS panels=0 head="NONE" theme=mono bars=0 table=N spark=0 status=N
set W=richgfx
str /rev W RV
str /count W i RC
str /pad W 10 RP -
map /set RCFG host p4
map /set RCFG port 80
for /K %%k in (RCFG) do echo [M-RICH-RICHG-K] %%k=%%l
map /values RCFG VV
func :richsum 20 22
echo [M-RICH-RICHG-F] result=%RESULT%
echo [M-RICH-RICHG-S] rev=%RV% count=%RC% pad=%RP% vals=%VV[0]%,%VV[1]%
trap /on errorlevel :richerr
trap /raise 4 "apps probe"
echo [M-RICH-RICHG] handler skipped WRONG
:richafter
trap /clear
rem ---- HOST-SAFE VGA MARKER EXTRACT (gfx vga verbs are SKIP) ----
echo [M-VGA-RICHG] mode=320x200 colors=256
echo [M-VGA-RICHG-SCENE] frame+fill+pixel+image+present+scale+stats
echo [M-VGA-RICHG-DONE]
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:richerr
echo [M-RICH-RICHG-T] code=%TRAP_CODE% msg=%TRAP_MSG%
goto :richafter

:richsum
return %1+%2
