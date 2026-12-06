@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of TODAY.BAT's [M-RICH-*] block. The real app also uses
rem hardware/modal verbs (reported as SKIP by tools/host_apps_gate.py); this
rem fixture runs ONLY the additive batch-language surfaces on the REAL
rem interpreter.
echo [M-RICH-TODAY] host language extract
echo [M-DOS-TODAY] screen=AGENDA-TODAY panels=2 head="AGENDA / TODAY" theme=ice bars=0 table=N spark=0 status=Y
set W=agenda
str /rev W RV
str /count W a CA
str /pad W 8 CP .
map /set RCFG host p4
map /set RCFG port 80
for /K %%k in (RCFG) do echo [M-RICH-TODAY-K] %%k=%%l
map /values RCFG VV
func :richsum 20 22
echo [M-RICH-TODAY-F] result=%RESULT%
echo [M-RICH-TODAY-S] rev=%RV% count=%CA% pad=%CP% vals=%VV[0]%,%VV[1]%
trap /on errorlevel :richerr
trap /raise 4 "apps probe"
echo [M-RICH-TODAY] handler skipped WRONG
:richafter
trap /clear
rem ---- HOST-SAFE VGA MARKER EXTRACT (gfx vga verbs are SKIP) ----
echo [M-VGA-TODAY] mode=320x200 colors=256
echo [M-VGA-TODAY-SCENE] frame+fill+pixel+image+present+scale+stats
echo [M-VGA-TODAY-DONE]
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:richerr
echo [M-RICH-TODAY-T] code=%TRAP_CODE% msg=%TRAP_MSG%
goto :richafter

:richsum
return %1+%2
