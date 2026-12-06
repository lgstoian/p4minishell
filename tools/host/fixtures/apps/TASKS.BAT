@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of TASKS.BAT's [M-RICH-*] block. The real app also uses
rem hardware/modal verbs (reported as SKIP by tools/host_apps_gate.py); this
rem fixture runs ONLY the additive batch-language surfaces on the REAL
rem interpreter.
echo [M-RICH-TASKS] host language extract
echo [M-DOS-TASKS] screen=TASKS-DB panels=2 head="TASKS" theme=amber bars=0 table=N spark=0 status=Y
set W=tasks
str /rev W RV
str /count W a CA
str /pad W 8 CP .
map /set RCFG host p4
map /set RCFG port 80
for /K %%k in (RCFG) do echo [M-RICH-TASKS-K] %%k=%%l
map /values RCFG VV
func :richsum 20 22
echo [M-RICH-TASKS-F] result=%RESULT%
echo [M-RICH-TASKS-S] rev=%RV% count=%CA% pad=%CP% vals=%VV[0]%,%VV[1]%
trap /on errorlevel :richerr
trap /raise 4 "apps probe"
echo [M-RICH-TASKS] handler skipped WRONG
:richafter
trap /clear
rem ---- HOST-SAFE VGA MARKER EXTRACT (gfx vga verbs are SKIP) ----
echo [M-VGA-TASKS] mode=320x200 colors=256
echo [M-VGA-TASKS-SCENE] frame+fill+pixel+image+present+scale+stats
echo [M-VGA-TASKS-DONE]
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:richerr
echo [M-RICH-TASKS-T] code=%TRAP_CODE% msg=%TRAP_MSG%
goto :richafter

:richsum
return %1+%2
