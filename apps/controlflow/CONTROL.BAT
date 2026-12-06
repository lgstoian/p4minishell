@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  CONTROL.BAT - batch control-flow tour: gosub / return / on.
rem
rem  A tiny, self-contained demo of the BASIC-flavoured verbs: gosub calls a
rem  local :label (with arguments) and returns; on <expr> goto|gosub dispatches
rem  on a computed index; a recursive gosub shows nesting. Every construct
rem  prints one line, so a transcript diff pins the exact execution order.
rem
rem  Markers: [M-CONTROL] / [M-CONTROL-DONE].
rem =====================================================================
setlocal
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
echo [M-CONTROL]
echo [M-DOS-CONTROL] screen=CONTROL-HEADLESS panels=0 head="NONE" theme=mono bars=0 table=N spark=0 status=N
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel CONTROL
title "Control Flow Tour"
echo CONTROL: start 
set n=2
call :banner
on %n% goto :one,:two,:three
echo CONTROL: on did not dispatch
goto :after

:one
echo CONTROL: branch one
goto :after

:two
echo CONTROL: branch two
goto :after

:three
echo CONTROL: branch three

:after
gosub :add 3 4
echo CONTROL: sum %sum%
gosub :wrap hi
echo CONTROL: wrapped %out%
on 1 gosub :tick,:tick
echo CONTROL: gosub dispatch done
gosub :count 3
gosub :post
gosub :rich_control
echo [M-CONTROL-DONE]
goto :eof

:banner
echo CONTROL: banner
return

:add
set /a sum=%1+%2
echo CONTROL: add %1 %2
return 0

:wrap
set out=[%1]
return

:tick
echo CONTROL: tick
return

:count
if %1 LEQ 0 return
echo CONTROL: count %1
set /a next=%1-1
gosub :count %next%
return

rem ---- additive tour (post-authoring features) -------------------------
rem switch dispatch, a while loop, a single-line if/else group, for /A over
rem an array, substring/replace expansion and delayed !VAR!. Appended after
rem the original constructs; the six original lines keep their order.
:post
set sw=diag
switch %sw% setup:sw_setup diag:sw_diag /d:sw_help
echo CONTROL: switch fell through WRONG
goto :sw_done
:sw_setup
echo CONTROL: switch setup
goto :sw_done
:sw_diag
echo CONTROL: switch diag
goto :sw_done
:sw_help
echo CONTROL: switch help
:sw_done
set w=0
while w LSS 3 do set /a w=w+1
echo CONTROL: while %w%
if 2 GTR 1 (echo CONTROL: if-group taken) else (echo CONTROL: if-group WRONG)
set ARR[0]=alpha
set ARR[1]=beta
for /A %%k in (ARR) do echo CONTROL: fora %%k=%%l
set NAME=abcdefgh
echo CONTROL: substr %NAME:~2,3% replace %NAME:a=A%
setlocal enabledelayedexpansion
set live=now
echo CONTROL: delayed !live!
endlocal
gosub :dosparity
return

rem ---- v1.6 richer-language tour ---------------------------------------
rem [M-RICH-CONTROL] puts func/return, the newly wired `trap /on errorlevel`,
rem map /set + for /K and str /rev|/count|/pad through the real interpreter.
:rich_control
echo [M-RICH-CONTROL] func+trap+map+forK+str
func :ctrlmul 6 7
echo [M-RICH-CONTROL-F] result=%RESULT%
map /set CTRLKEYS up w
map /set CTRLKEYS down s
for /K %%k in (CTRLKEYS) do echo [M-RICH-CONTROL-K] %%k=%%l
set CTRL=control
str /rev CTRL RV
str /count CTRL o CO
str /pad CTRL 10 CP -
echo [M-RICH-CONTROL-S] rev=%RV% o=%CO% pad=%CP%
trap /on errorlevel :ctrltrap
trap /raise 4 "control probe"
echo [M-RICH-CONTROL] handler skipped (WRONG)
:ctrltrap
echo [M-RICH-CONTROL-T] code=%TRAP_CODE% msg=%TRAP_MSG%
trap /clear
return

:ctrlmul
return %1*%2

rem ---- DOS-parity tour (redirection + newer language features) --------
rem  One pinned line per construct so a transcript diff fixes the exact
rem  behaviour: glued echo separators, `> NUL`/`> CON` devices, `1>`/`2>`
rem  handle merge, `type` reading redirected stdin, `shift /n`, and an
rem  explicit `eol=` override of the cmd.exe `;`-comment default.
:dosparity
echo [M-CONTROL-PARITY]
echo.Parity: dot ok
echo/Parity: slash ok
echo(Parity: paren ok
echo:Parity: colon ok
echo.
echo CONTROL: discarded > NUL
echo CONTROL: nul-ok
echo CONTROL: console-echo > CON
echo CONTROL: handle-merge 2> %APPDRIVE%/_p4parity_h.txt
type < %APPDRIVE%/_p4parity_h.txt
del /p %APPDRIVE%/_p4parity_h.txt > NUL
write %APPDRIVE%/_p4parity_in.txt "CONTROL: stdin-type ok"
type < %APPDRIVE%/_p4parity_in.txt
del /p %APPDRIVE%/_p4parity_in.txt > NUL
gosub :parity_shift a b c d
write %APPDRIVE%/_p4parity_eol.txt ";kept"
rem `for /f` cannot open a variable-expanded path: read it from the app drive
rem through a temporary cd, then restore the caller's directory.
set OLDDIR=%CD%
cd %APPDRIVE%/
for /f "eol= tokens=*" %%e in (_p4parity_eol.txt) do echo CONTROL: eol-keep %%e
cd %OLDDIR%
del /p %APPDRIVE%/_p4parity_eol.txt > NUL
return

:parity_shift
rem `shift /n` slides `%n`..`%9` onward, leaving earlier slots in place.
shift /2
echo CONTROL: shift-2 %1-%2
return
