@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of CONTACTS.BAT. The shipped app uses the list/form/dialog
rem modal surfaces and `pim contact`; this fixture runs the additive batch
rem language only on the REAL interpreter (modals are board surfaces).
echo [M-PIM-CONTACT] host language extract
echo [M-DOS-CONTACTS] screen=CONTACTS-DB panels=2 head="CONTACTS" theme=mono bars=0 table=N spark=0 status=Y
set CNAME=Alice
str /rev CNAME RV
str /count CNAME a CC
str /pad CNAME 10 CP .
map /set CKEY id 1
map /set CKEY phone 555-1000
for /K %%k in (CKEY) do echo [M-PIM-CONTACT-K] %%k=%%l
func :pimlen 3 4
echo [M-PIM-CONTACT-F] result=%RESULT%
echo [M-PIM-CONTACT-S] rev=%RV% count=%CC% pad=%CP%
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:pimlen
return %1+%2
