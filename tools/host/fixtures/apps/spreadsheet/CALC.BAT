@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of CALC.BAT's additive surfaces. The real app opens the
rem modal mpick keypad (hardware surface, reported as SKIP); the arithmetic is
rem the ONE real calc evaluator, proven by host_spreadsheet_gate.py. This
rem fixture runs only host-safe batch verbs on the real interpreter.
echo [M-RICH-CALC] host language extract
echo [M-DOS-CALC] screen=CALC-KEYPAD panels=2 head="FX-870P" theme=ice bars=0 table=N spark=0 status=Y
set W=fx870p
str /rev W RV
str /count W p RC
str /pad W 9 RP -
map /set KEYS 0 7
map /set KEYS 1 8
for /K %%k in (KEYS) do echo [M-RICH-CALC-K] %%k=%%l
map /values KEYS KV
func :keypad 20 22
echo [M-RICH-CALC-F] result=%RESULT%
echo [M-RICH-CALC-S] rev=%RV% count=%RC% pad=%RP% vals=%KV[0]%,%KV[1]%
rem ---- HOST CELL KEYPAD: real draw verbs, one tui_frame core ----
draw box 1 1 80 3 double 14 0 "FX-870P"
draw run 3 2 "CALC-KEYPAD / MODAL OVER CALC" /fg 12 /bg 0
draw box 2 4 36 11 single 14 0 "KEYS"
draw run 4 6 "7 8 9 / 4 5 6 * 1 2 3" /fg 12 /bg 0
draw box 40 4 39 11 double 14 0 "RESULT"
draw run 42 6 "HISTORY=0 RESULT=42" /fg 12 /bg 0
echo [M-SHEET-CALC-RESULT] expr=6*7 result=42
echo [M-SHEET-CALC-HISTORY] n=1 last=6*7=42
rem ---- END HOST CELL KEYPAD ----
trap /on errorlevel :richerr
trap /raise 4 "calculator probe"
echo [M-RICH-CALC] handler skipped WRONG
:richafter
trap /clear
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:richerr
echo [M-RICH-CALC-T] code=%TRAP_CODE% msg=%TRAP_MSG%
goto :richafter

:keypad
return %1+%2
