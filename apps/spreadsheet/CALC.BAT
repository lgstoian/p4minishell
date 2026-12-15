@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  CALC.BAT - FX-870P style modal keypad over the ONE calc evaluator.
rem  A scrollable mpick keypad feeds an expression string; every `=` sends it
rem  to `calc NAME=<expr>` (the same engine csv recalc uses). History and a
rem  result row are plain environment state, not a second evaluator.
rem  Markers: [M-SHEET-CALC*] and [M-DOS-CALC].
rem =====================================================================
setlocal
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
echo [M-SHEET-CALC]
echo [M-RICH-CALC] keypad language tour
gosub %APPROOT%/APPLIB.BAT::rich CALC
title "Pocket Calculator"
set DOS_THEME=ice
set EXPR=
set R=0
set HISTORY=
set LAST=none
set N=0
set PAGE=NUM
keyboard nav on

:keypad
draw clear screen
gosub %APPROOT%/APPLIB.BAT::header "FX-870P" "modal keypad over calc"
gosub %APPROOT%/APPLIB.BAT::tile 1 4 78 15 double "KEYPAD"
gosub %APPROOT%/APPLIB.BAT::statusbar 21 "page=%PAGE%" "FN flip  = eval  DEL back  Q quit"
echo [M-SHEET-CALC-RESULT] expr=%EXPR% result=%R%
echo [M-SHEET-CALC-HISTORY] n=%N% last=%LAST%
echo [M-DOS-CALC] screen=CALC-KEYPAD panels=2 head="FX-870P" theme=ice bars=0 table=N spark=0 status=Y

if "%PAGE%"=="FN" goto :fnkeys
set DISP=%EXPR%
if "%DISP%"=="" set DISP=0
mpick /items 7^|8^|9^|/^|4^|5^|6^|*^|1^|2^|3^|-^|0^|.^|+^|(^|)^|=^|DEL^|AC^|FN^|Q /title "FX-870P NUM" /cols 4 /display "%DISP%" /status "RESULT %R%  LAST %LAST%  PAGE %PAGE%" /hint "Tap a key - AC clears - FN functions - Q quits" /v:KEY
if errorlevel 1 goto :quit
on %KEY%+1 goto :n7,:n8,:n9,:ndiv,:n4,:n5,:n6,:nmul,:n1,:n2,:n3,:nsub,:n0,:ndot,:nadd,:nlparen,:nrparen,:keq,:kdel,:kac,:kfn,:kquit

:fnkeys
set DISP=%EXPR%
if "%DISP%"=="" set DISP=0
mpick /items SIN(^|COS(^|TAN(^|PI^|SQR(^|LN(^|LOG(^|ABS(^|INT(^|FIX(^|FRAC(^|ROUND(^|EXP(^|ASN(^|ACS(^|ATN(^|RAN#^|MOD^|=^|DEL^|NUM^|Q /title "FX-870P FN" /cols 4 /display "%DISP%" /status "RESULT %R%  LAST %LAST%  PAGE %PAGE%" /hint "Tap a function - NUM returns to numbers - Q quits" /v:KEY
if errorlevel 1 goto :quit
on %KEY%+1 goto :fsin,:fcos,:ftan,:fpi,:fsqr,:fln,:flog,:fabs,:fint,:ffix,:ffrac,:fround,:fexp,:fasn,:facs,:fatn,:fran,:fmod,:keq,:kdel,:knum,:kquit

rem ---- numeric keys ---------------------------------------------------
:n7
set EXPR=%EXPR%7
goto :keypad
:n8
set EXPR=%EXPR%8
goto :keypad
:n9
set EXPR=%EXPR%9
goto :keypad
:n4
set EXPR=%EXPR%4
goto :keypad
:n5
set EXPR=%EXPR%5
goto :keypad
:n6
set EXPR=%EXPR%6
goto :keypad
:n1
set EXPR=%EXPR%1
goto :keypad
:n2
set EXPR=%EXPR%2
goto :keypad
:n3
set EXPR=%EXPR%3
goto :keypad
:n0
set EXPR=%EXPR%0
goto :keypad
:ndiv
set EXPR=%EXPR%/
goto :keypad
:nmul
set EXPR=%EXPR%*
goto :keypad
:nsub
set EXPR=%EXPR%-
goto :keypad
:nadd
set EXPR=%EXPR%+
goto :keypad
:ndot
set EXPR=%EXPR%.
goto :keypad
:nlparen
set EXPR=%EXPR%(
goto :keypad
:nrparen
set EXPR=%EXPR%)
goto :keypad

rem ---- function keys --------------------------------------------------
:fsin
set EXPR=%EXPR%SIN(
goto :keypad
:fcos
set EXPR=%EXPR%COS(
goto :keypad
:ftan
set EXPR=%EXPR%TAN(
goto :keypad
:fpi
set EXPR=%EXPR%PI
goto :keypad
:fsqr
set EXPR=%EXPR%SQR(
goto :keypad
:fln
set EXPR=%EXPR%LN(
goto :keypad
:flog
set EXPR=%EXPR%LOG(
goto :keypad
:fabs
set EXPR=%EXPR%ABS(
goto :keypad
:fint
set EXPR=%EXPR%INT(
goto :keypad
:ffix
set EXPR=%EXPR%FIX(
goto :keypad
:ffrac
set EXPR=%EXPR%FRAC(
goto :keypad
:fround
set EXPR=%EXPR%ROUND(
goto :keypad
:fexp
set EXPR=%EXPR%EXP(
goto :keypad
:fasn
set EXPR=%EXPR%ASN(
goto :keypad
:facs
set EXPR=%EXPR%ACS(
goto :keypad
:fatn
set EXPR=%EXPR%ATN(
goto :keypad
:fran
set EXPR=%EXPR%RAN#
goto :keypad
:fmod
set EXPR=%EXPR%MOD
goto :keypad

rem ---- shared actions -------------------------------------------------
:keq
if "%EXPR%"=="" goto :keypad
calc R=%EXPR%
set /a N=N+1 > NUL
set LAST=%EXPR%=%R%
set HISTORY=%HISTORY%;%LAST%
echo [M-SHEET-CALC-KEY] key=EQ expr=%EXPR% result=%R%
set EXPR=%R%
goto :keypad

:kdel
if "%EXPR%"=="" goto :keypad
rem Drop the last byte with the ONE string engine: reverse, positive-substring, reverse.
str /rev EXPR REV
set HALF=%REV:~1%
str /rev HALF EXPR
echo [M-SHEET-CALC-KEY] key=DEL
goto :keypad

:kac
set EXPR=
set R=0
goto :keypad

:kfn
set PAGE=FN
goto :keypad

:knum
set PAGE=NUM
goto :keypad

:kquit
:quit
keyboard nav off
draw clear screen
echo [M-SHEET-CALC-CLOSE]
return
