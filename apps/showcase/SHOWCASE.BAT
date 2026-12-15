@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  SHOWCASE.BAT - flagship DOS dashboard for P4MiniShell.
rem
rem  One 80x25 CP437 screen tiles the batch, TUI, modal, webapp and gfx
rem  families into a single coherent panel layout. Every primitive comes
rem  from APPLIB.BAT (one renderer, one DOS palette decision point) and
rem  every verb below is shipped firmware: draw box/line/text/run/bar/
rem  table/list, tui dump, mpick/mprog/dialog, webapp dump/css, gfx status.
rem  Hardware-only surfaces stay behind the 1..5 menu keys so a host lane
rem  can run the language extract honestly instead of faking a render.
rem
rem  Markers: [M-SHOWCASE] / [M-RICH-SHOWCASE] / [M-SHOWCASE-DONE].
rem =====================================================================
setlocal
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
echo [M-SHOWCASE]
title "DOS Showcase"
set DOS_THEME=ice
echo [M-DOS-SHOWCASE] screen=SHOWCASE-MASTER panels=6 head="DOS SHOWCASE" theme=ice bars=3 table=Y spark=2 status=Y
gosub :rich_showcase
goto :screen

rem ---- additive language proof (same APPLIB, no second engine) ---------
:rich_showcase
echo [M-RICH-SHOWCASE] str+map+forK+func
gosub %APPROOT%/APPLIB.BAT::rich SHOWCASE
return

rem ---- the flagship screen --------------------------------------------
:screen
draw clear screen
if "%TUICOLS%"=="" set TUICOLS=80
if "%TUIROWS%"=="" set TUIROWS=25
gosub %APPROOT%/APPLIB.BAT::header "DOS SHOWCASE" "[M-RICH-SHOWCASE] one screen / five surfaces"
gosub %APPROOT%/APPLIB.BAT::tile 1 5 39 7 double "BATCH - LANGUAGE"
gosub %APPROOT%/APPLIB.BAT::table 3 8 "Verb|Proof|State" "str|rev/pad|OK" "map|for /K|OK" "func|RESULT|OK"
gosub %APPROOT%/APPLIB.BAT::tile 42 5 38 7 single "TUI - CELL GRID"
gosub %APPROOT%/APPLIB.BAT::sparkline 45 9 3 30 55 42 78 60 90
gosub %APPROOT%/APPLIB.BAT::meter 45 12 32 86 "FRAME 86%"
gosub %APPROOT%/APPLIB.BAT::tile 1 13 26 6 double "MODAL - INPUT"
draw text 4 16 "1..5 probe    q quit" 15
gosub %APPROOT%/APPLIB.BAT::tile 29 13 25 6 single "WEBAPP - DOM"
draw text 32 16 "webapp dump /a" 15
gosub %APPROOT%/APPLIB.BAT::tile 56 13 24 6 single "GFX - CANVAS"
gosub %APPROOT%/APPLIB.BAT::themebox 59 15 18
draw text 58 14 "tile/pcl/layer" 11
gosub %APPROOT%/APPLIB.BAT::statusbar 21 "80x25 CP437  ICE  panels=6" "1 batch 2 tui 3 modal 4 web 5 gfx 6 control 7 hybrid 8 palm  q quit"
draw refresh
echo [M-SHOWCASE-READY]
rem `list` numbers its items itself: the labels must not carry a second number.
list "DOS Showcase" "Batch language" "TUI cell grid" "Modal input" "Webapp DOM" "GFX canvas" "Control flow" "Hybrid app" "Palmtop layout" "Back"
on %errorlevel%+1 goto :sc_batch,:sc_tui,:sc_modal,:sc_web,:sc_gfx,:sc_control,:sc_hybrid,:sc_palmtop,:sc_done
goto :screen

:sc_batch
echo [M-SHOWCASE-BATCH]
gosub %APPROOT%/APPLIB.BAT::rich SHOWCASE-BATCH
pause
goto :screen

:sc_tui
echo [M-SHOWCASE-TUI]
tui stats
tui dump 1 6 /a
pause
goto :screen

:sc_modal
echo [M-SHOWCASE-MODAL]
mpick /items Batch^|TUI^|Modal^|Web^|GFX /title "Surface picker" /v:SCPICK
mprog /run "Painting cells" /total 3 /step 1 /t:2 /v:SCPROG
dialog "Modal" "Picked %SCPICK% on the ONE modal runtime." "OK"
goto :screen

:sc_web
echo [M-SHOWCASE-WEB]
echo [M-WEBAPP] webapp facade tour
if not exist %APPDRIVE%/WEB/RICH.HTML goto :sc_web_skip
webapp open /no %APPDRIVE%/WEB/RICH.HTML
webapp dump 1 8 /a
webapp css
echo [M-WEBAPP-DONE]
goto :screen
:sc_web_skip
echo [M-SHOWCASE-WEB-SKIP] RICH.HTML not deployed
echo [M-WEBAPP-SKIP] RICH.HTML not deployed
pause
goto :screen

:sc_gfx
echo [M-SHOWCASE-GFX]
echo [M-SHOWCASE-GFX-TOOLS] lineaa rectaa circleaa gradient composite blitmany image tile particles layer
gfx status
gfx stats
rem ---- embedded VGA panel: opt-in scene inside the 6th (GFX) cell panel.
rem The 80x25 grid, panels=6 and the DOS fingerprint are untouched.
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-scene SHOWCASE
pause
goto :screen

rem ---- migrated CONTROL leg: gosub/return/on + DOS-parity constructs -----
rem The former standalone CONTROL.BAT tour now runs as a labelled leg of the
rem showcase: the same batch verbs, no second dispatcher, no copied helper.
:sc_control
echo [M-SHOWCASE-CONTROL]
call :ctl_banner
set ctl_n=2
on %ctl_n% goto :ctl_one,:ctl_two,:ctl_three
echo CONTROL: on did not dispatch
goto :ctl_after
:ctl_one
echo CONTROL: branch one
goto :ctl_after
:ctl_two
echo CONTROL: branch two
goto :ctl_after
:ctl_three
echo CONTROL: branch three
:ctl_after
gosub :ctl_add 3 4
echo CONTROL: sum %ctl_sum%
gosub :ctl_wrap hi
echo CONTROL: wrapped %ctl_out%
on 1 gosub :ctl_tick,:ctl_tick
echo CONTROL: gosub dispatch done
gosub :ctl_count 3
gosub :ctl_post
echo [M-SHOWCASE-CONTROL-DONE]
pause
goto :screen

:ctl_banner
echo CONTROL: banner
return

:ctl_add
set /a ctl_sum=%1+%2
echo CONTROL: add %1 %2
return 0

:ctl_wrap
set ctl_out=[%1]
return

:ctl_tick
echo CONTROL: tick
return

:ctl_count
if %1 LEQ 0 return
echo CONTROL: count %1
set /a ctl_next=%1-1
gosub :ctl_count %ctl_next%
return

:ctl_post
set ctl_sw=diag
switch %ctl_sw% setup:ctl_sw_setup diag:ctl_sw_diag /d:ctl_sw_help
echo CONTROL: switch fell through WRONG
goto :ctl_sw_done
:ctl_sw_setup
echo CONTROL: switch setup
goto :ctl_sw_done
:ctl_sw_diag
echo CONTROL: switch diag
goto :ctl_sw_done
:ctl_sw_help
echo CONTROL: switch help
:ctl_sw_done
set ctl_w=0
while ctl_w LSS 3 do set /a ctl_w=ctl_w+1
echo CONTROL: while %ctl_w%
if 2 GTR 1 (echo CONTROL: if-group taken) else (echo CONTROL: if-group WRONG)
set CTL[0]=alpha
set CTL[1]=beta
for /A %%k in (CTL) do echo CONTROL: fora %%k=%%l
set ctl_name=abcdefgh
echo CONTROL: substr %ctl_name:~2,3% replace %ctl_name:a=A%
setlocal enabledelayedexpansion
set ctl_live=now
echo CONTROL: delayed !ctl_live!
endlocal
gosub :ctl_dosparity
return

:ctl_dosparity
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
gosub :ctl_parity_shift a b c d
write %APPDRIVE%/_p4parity_eol.txt ";kept"
rem `for /f` cannot open a variable-expanded path: read it from the app drive
rem through a temporary cd, then restore the caller's directory.
set ctl_olddir=%CD%
cd %APPDRIVE%/
for /f "eol= tokens=*" %%e in (_p4parity_eol.txt) do echo CONTROL: eol-keep %%e
cd %ctl_olddir%
del /p %APPDRIVE%/_p4parity_eol.txt > NUL
return

:ctl_parity_shift
rem `shift /n` slides `%n`..`%9` onward, leaving earlier slots in place.
shift /2
echo CONTROL: shift-2 %1-%2
return

rem ---- migrated HYBRID leg: .bat front door + signed native payload -----
:sc_hybrid
echo [M-HYBRID]
hello test
if not "%HELLO_RESULT%"=="ok" echo [M-HYBRID] BAD result
if errorlevel 1 echo [M-HYBRID] BAD errorlevel
echo [M-HYBRID] native said HELLO_RESULT=%HELLO_RESULT%
if not exist %APPDRIVE%/NATIVE/DEMO.P4X goto :sc_hybrid_skip
natrun DEMO
echo [M-RICH-HYBRID-NATIVE] signed P4X launched
goto :sc_hybrid_done
:sc_hybrid_skip
echo [M-RICH-HYBRID-SKIP] no signed demo payload installed
:sc_hybrid_done
echo [M-HYBRID-DONE]
goto :screen

rem ---- migrated PALMTOP leg: palmtop-parity primitives -----------------
:sc_palmtop
echo [M-PALM]
draw clear screen
set DOS_THEME=ice
gosub %APPROOT%/APPLIB.BAT::header "PALMTOP" "[M-RICH-PALM] palmtop-parity primitives"
gosub %APPROOT%/APPLIB.BAT::tile 2 5 38 11 double "UNIT ALIASES"
gosub %APPROOT%/APPLIB.BAT::table 4 8 "Unit|Meaning|Expr" "c|celsius|c2f" "mm|millimetre|in2mm" "lb|pound|lb2kg"
gosub %APPROOT%/APPLIB.BAT::tile 42 5 37 11 single "DESK CLOCK"
gosub %APPROOT%/APPLIB.BAT::statusbar 20 "tool=desk  grid=80x25" "1 calc  2 timer  3 csv  4 crypt  q back"
echo [M-SHOWCASE-PALMTOP]
list "PalmTop" "Calculator + conversions" "Stopwatch" "CSV sheet (=EXPR)" "Encrypt a note" "Bind an F-key" "TCP probe" "Back"
on %errorlevel%+1 goto :palm_calc,:palm_timer,:palm_sheet,:palm_crypt,:palm_bind,:palm_tcp,:palm_back
goto :palm_back

:palm_calc
draw clear screen
gosub %APPROOT%/APPLIB.BAT::page double "CALCULATOR"
ask "Value to convert (number)" 100
set ctl_v=%ASK_RESULT%
calc F=c2f(%ctl_v%)
calc MM=in2mm(%ctl_v%)
calc KG=lb2kg(%ctl_v%)
calc BIN=bin$(int(%ctl_v%))
echo [M-PALM-CALC]
echo %ctl_v% ^> c2f=%F% mm=%MM% kg=%KG% bin=%BIN%
draw text 5 5 "%ctl_v%" 14
draw text 8 7 "C to F   = %F%" 1
draw text 8 8 "in to mm = %MM%" 1
draw text 8 9 "lb to kg = %KG%" 1
draw text 8 10 "binary   = %BIN%" 1
draw text 5 12 "Press any key..." 7
pause
goto :sc_palmtop

:palm_timer
draw clear screen
gosub %APPROOT%/APPLIB.BAT::page double "STOPWATCH"
timer start demo
draw text 5 5 "Counting 2 s, then a lap..." 14
delay 2000
timer lap demo /v:LAP
delay 500
timer stop demo /v:TOTAL
echo [M-PALM-TIMER]
echo lap=%LAP% total=%TOTAL%
draw text 5 7 "lap   = %LAP% ms" 1
draw text 5 8 "total = %TOTAL% ms" 1
draw text 5 10 "Press any key..." 7
pause
goto :sc_palmtop

:palm_sheet
write %APPDRIVE%/_palm.csv item,qty,price
append %APPDRIVE%/_palm.csv apple,3,0.5
append %APPDRIVE%/_palm.csv pear,10,=R3C2*R2C3
append %APPDRIVE%/_palm.csv total,,=R2C3+R3C3
echo [M-PALM-CSV]
draw clear screen
gosub %APPROOT%/APPLIB.BAT::page double "CSV"
csv eval %APPDRIVE%/_palm.csv
draw text 5 15 "Press any key..." 7
pause
del %APPDRIVE%/_palm.csv > NUL
goto :sc_palmtop

:palm_crypt
write %APPDRIVE%/_palm_note.txt secret palmtop note
crypt lock %APPDRIVE%/_palm_note.txt %APPDRIVE%/_palm_note.enc /p:open123
crypt unlock %APPDRIVE%/_palm_note.enc %APPDRIVE%/_palm_note.out /p:open123
echo [M-PALM-CRYPT]
draw clear screen
gosub %APPROOT%/APPLIB.BAT::page double "CRYPT"
draw text 5 5 "Locked then unlocked _palm_note.txt" 14
type < %APPDRIVE%/_palm_note.out > %APPDRIVE%/_palm_view.txt
draw text 5 7 "Plaintext recovered:" 7
view %APPDRIVE%/_palm_view.txt
del %APPDRIVE%/_palm_note.txt > NUL
del %APPDRIVE%/_palm_note.enc > NUL
del %APPDRIVE%/_palm_note.out > NUL
del %APPDRIVE%/_palm_view.txt > NUL
goto :sc_palmtop

:palm_bind
draw clear screen
gosub %APPROOT%/APPLIB.BAT::page double "BIND"
bind F9 sysinfo
bind F10 dir
bind
echo [M-PALM-BIND]
draw text 5 6 "F9 = sysinfo, F10 = dir (this session)" 14
draw text 5 10 "Press any key..." 7
pause
goto :sc_palmtop

:palm_tcp
draw clear screen
gosub %APPROOT%/APPLIB.BAT::page double "TCP"
draw text 5 5 "Probing the on-board httpd on loopback..." 14
rem Offline (no Wi-Fi/httpd) the connect is refused cleanly; ERRORLEVEL 1.
tcpterm 127.0.0.1 80 /t:6 GET / HTTP/1.0\r\n\r\n
echo [M-PALM-TCP]
draw text 5 20 "Press any key..." 7
pause
goto :sc_palmtop

:palm_back
draw clear screen
goto :screen

:sc_done
echo [M-SHOWCASE-DONE]
draw fullscreen off
endlocal
exit /b 0