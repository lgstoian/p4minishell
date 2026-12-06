@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of TASKS.BAT: additive batch language on the REAL
rem interpreter; the shipped app uses list/form/dialog and `pim task`.
echo [M-PIM-TASK] host language extract
echo [M-DOS-TASKS] screen=TASKS-DB panels=2 head="TASKS" theme=amber bars=0 table=N spark=0 status=Y
set TTITLE=Write report
str /rev TTITLE RV
str /count TTITLE t CT
str /pad TTITLE 16 TP .
map /set TKEY pri 2
map /set TKEY due 2026-11-28
for /K %%k in (TKEY) do echo [M-PIM-TASK-K] %%k=%%l
func :pimsum 5 6
echo [M-PIM-TASK-F] result=%RESULT%
echo [M-PIM-TASK-S] rev=%RV% count=%CT% pad=%TP%
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:pimsum
return %1+%2
