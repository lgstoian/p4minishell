@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of TODAY.BAT: the shipped app renders the one panel from
rem `pim today`; this fixture checks the additive language + [M-PIM-*] marker
rem shape on the REAL interpreter without board-only modal surfaces.
echo [M-PIM-TODAY] screen=TODAY panels=1 head="AGENDA / TODAY" rows=3
echo [M-DOS-TODAY] screen=AGENDA-TODAY panels=1 head="AGENDA / TODAY" theme=ice bars=0 table=N spark=0 status=Y
set W=agenda
str /rev W RV
str /count W a CA
str /pad W 8 CP .
map /set SRC alarm cal
map /set SRC task pim
for /K %%k in (SRC) do echo [M-PIM-TODAY-K] %%k=%%l
func :pimrows 2 1
echo [M-PIM-TODAY-F] result=%RESULT%
echo [M-PIM-TODAY-ROW] kind=alarm when=- id=1 text=host-extract
echo [M-PIM-TODAY-END] rows=3
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:pimrows
return %1+%2
