@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  FUN.BAT - Demos and games: melody, RGB effects, number guessing,
rem  and a calc playground. Enhanced TUI with draw and fullscreen.
rem =====================================================================

:main
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
title "Fun & Demos"
echo [M-FUN]
gosub :rich_fun
rem Layout: the shell publishes the grid (80x25 landscape, 80x97 portrait).
rem Panels take the extra rows; the inset demo boxes keep their authored
rem columns (5..74) and grow downward on a taller panel.
if "%TUICOLS%"=="" set TUICOLS=80
if "%TUIROWS%"=="" set TUIROWS=25
set /a BW=%TUICOLS%-10 > NUL
set /a EH=%TUIROWS%-15 > NUL
rem Melody notes are authored at rows 7..13 inside the growing Notes box.
rem Step them out by the extra rows so they fill a tall panel; step 1 on the
rem 25-row grid leaves every note where it was.
set /a EX=%TUIROWS%-25 > NUL
set /a NS=1+%EX%/7 > NUL
set /a N7=7 > NUL
set /a N8=7+%NS% > NUL
set /a N9=7+2*%NS% > NUL
set /a N10=7+3*%NS% > NUL
set /a N11=7+4*%NS% > NUL
set /a N12=7+5*%NS% > NUL
set /a N13=7+6*%NS% > NUL
draw clear screen
set DOS_THEME=amber
gosub %APPROOT%/APPLIB.BAT::header "FUN / DEMOS" "[M-RICH-FUN] melody + rgb + games"
gosub %APPROOT%/APPLIB.BAT::tile 1 5 40 10 double "DEMO REEL"
draw text 4 8 "1 melody  2 rgb  3 guess  4 calc" 14
gosub %APPROOT%/APPLIB.BAT::tile 43 5 37 10 single "BOX SAMPLER"
draw box 46 8 12 4 single SINGLE
draw box 62 8 14 4 double DOUBLE
gosub %APPROOT%/APPLIB.BAT::statusbar 21 "demo=idle  palette=amber" "1..4 run  Esc back"
echo [M-DOS-FUN] screen=FUN-DEMOS panels=2 head="FUN / DEMOS" theme=amber bars=0 table=N spark=0 status=Y
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel FUN
draw text 35 2 "FUN / DEMOS 😀" 14
gosub %APPROOT%/APPLIB.BAT::panel 4 10 single "Demos"
draw text 5 6 "Melody, RGB, guessing, calc, snake, elite trader"
list "Fun / Demos" "Melody (TUI)" "RGB effects" "Number guessing" "Calc playground" "Browse demo file" "TUI Demo" "Snake" "Elite Trader" "Back"
on %errorlevel%+1 goto :melody,:rgb,:guess,:calc,:browse_demo,:tui_demo,:snake,:elite,:back
goto :back

rem ---- v1.6 richer-language showcase ------------------------------------
rem [M-RICH-FUN] scores the demo menu with map /set + for /K, str /count|/pad
rem and func/return; melody/RGB/game state is not touched.
:rich_fun
echo [M-RICH-FUN] demo language tour
map /set FUNDEMOS melody tone
map /set FUNDEMOS guess calc
for /K %%k in (FUNDEMOS) do echo [M-RICH-FUN-K] %%k=%%l
set FW=fun
str /count FW n CN
str /pad FW 8 FP .
func :fundemo 5 7
echo [M-RICH-FUN-F] score=%RESULT%
echo [M-RICH-FUN-S] n=%CN% pad=%FP%
return

:fundemo
return %1+%2

:tui_demo
tui fullscreen on
draw clear screen
gosub %APPROOT%/APPLIB.BAT::bar 1 3 double "TUI DEMO"
gosub %APPROOT%/APPLIB.BAT::panel 4 10 single "Boxes"
draw box 5 6 20 6 single "Single"
draw box 30 6 20 6 double "Double"
draw box 55 6 20 6 rounded "Rounded"
set /a FY1=%TUIROWS%-10 > NUL
set /a FY2=%TUIROWS%-7 > NUL
set /a FY3=%TUIROWS%-5 > NUL
draw text 5 %FY1% "Colors: PowerShell palette via ANSI"
ansi 1;31m Red  ansi 1;32m Green  ansi 1;33m Yellow
ansi 1;34m Blue  ansi 1;35m Magenta  ansi 1;36m Cyan
draw text 5 %FY2% "Box chars: single double rounded + symbols"
draw text 5 %FY3% "Press any key..."
pause
tui fullscreen off
draw clear screen
goto main

:melody
tui fullscreen on
draw clear screen
gosub %APPROOT%/APPLIB.BAT::bar 1 3 double "MELODY"
draw text 30 2 "Playing a little tune..." 14
draw box 5 5 %BW% %EH% single "Notes"
tone 523 180
draw text 10 %N7% "C5 (523Hz)" 11
delay 450
tone 659 180
draw text 10 %N8% "E5 (659Hz)" 11
delay 450
tone 784 180
draw text 10 %N9% "G5 (784Hz)" 11
delay 450
tone 1046 350
draw text 10 %N10% "C6 (1046Hz)" 11
delay 600
tone 784 180
draw text 10 %N11% "G5 (784Hz)" 11
delay 450
tone 659 180
draw text 10 %N12% "E5 (659Hz)" 11
delay 450
tone 523 500
draw text 10 %N13% "C5 (523Hz)" 11
delay 300
tui fullscreen off
dialog "Melody" "Done." "OK"
goto main

:rgb
draw clear screen
gosub %APPROOT%/APPLIB.BAT::page single
draw text 35 2 "RGB LED (WS2812)" 14
list "RGB LED" "Rainbow" "Breath" "Solid red" "Solid blue" "Off" "Back"
if errorlevel 255 goto main
if errorlevel 5 goto main
if errorlevel 4 goto rgb_off
if errorlevel 3 goto rgb_blue
if errorlevel 2 goto rgb_red
if errorlevel 1 goto rgb_breath
if errorlevel 0 goto rgb_rainbow
goto main
:rgb_rainbow
set /a RY=%TUIROWS%-15 > NUL
draw text 5 %RY% "Rainbow effect..." 14
rgb rainbow 4
if errorlevel 1 dialog "RGB" "LED unavailable." "OK"
pause
goto main
:rgb_breath
set /a RY=%TUIROWS%-15 > NUL
draw text 5 %RY% "Breath effect..." 14
rgb breath 3
if errorlevel 1 dialog "RGB" "LED unavailable." "OK"
pause
goto main
:rgb_red
rgb 255 0 0
if errorlevel 1 dialog "RGB" "LED unavailable." "OK"
set /a RY=%TUIROWS%/2-2 > NUL
set /a RT=%RY%+2 > NUL
draw box 10 %RY% 20 5 single
draw text 12 %RT% "RED" 12
pause
goto main
:rgb_blue
rgb 0 0 255
set /a RY=%TUIROWS%/2-2 > NUL
set /a RT=%RY%+2 > NUL
draw box 10 %RY% 20 5 single
draw text 12 %RT% "BLUE" 9
pause
goto main
:rgb_off
rgb off
pause
goto main

:guess
tui fullscreen on
draw clear screen
gosub %APPROOT%/APPLIB.BAT::bar 1 3 double "NUMBER GUESSING"
draw text 20 2 "I am thinking of a number 1..100." 14
calc secret = INT(RAN# * 100) + 1
set tries=0
:guess_loop
set /a tries+=1
draw box 5 5 %BW% 5 single "Guess"
ask /v:g "Guess (1..100)"
if errorlevel 1 tui fullscreen off & dialog "Guess" "Cancelled." "OK" & goto main
if %g% EQU %secret% goto guess_win
if %g% GTR %secret% dialog "Guess" "Too high!" "OK"
if %g% LSS %secret% dialog "Guess" "Too low!" "OK"
if %tries% GEQ 10 tui fullscreen off & dialog "Guess" "Out of tries! It was %secret%." "OK" & goto main
goto guess_loop
:guess_win
tui fullscreen off
dialog "Guess" "Correct! It took you %tries% tries." "OK"
goto main

:calc
draw clear screen
gosub %APPROOT%/APPLIB.BAT::bar 1 3 single
draw text 32 2 "CALC PLAYGROUND" 14
ask /v:expr "Expression (e.g. 2^10, sin(30))"
if errorlevel 1 goto main
if "%expr%"=="" goto main
calc %expr% > %APPDRIVE%/_calc.txt
draw box 5 5 %BW% %EH% single "Result"
view %APPDRIVE%/_calc.txt
del /p %APPDRIVE%/_calc.txt > NUL
goto main

:browse_demo
browse /v:demo "Pick a file to view"
if errorlevel 1 goto main
view %demo%
goto main

:back
echo [M-FUN-BACK]
draw clear screen
goto :eof

:snake
call %APPROOT%/SNAKE.BAT
goto main

:elite
call %APPROOT%/ELITE.BAT
goto main
