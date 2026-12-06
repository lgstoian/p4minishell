@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  CONTACTS.BAT - address book on the ONE PIM db store.
rem  Every record goes through `pim contact ...` (components/pim over db);
rem  there is no second store and no private file format. Uses the existing
rem  form/list/dialog modal surfaces and the APPLIB page helper.
rem  Markers: [M-PIM-CONTACT] / [M-DOS-CONTACTS].
rem =====================================================================
setlocal

rem `:main` is the PIM hub entry point (gosub %APPROOT%/CONTACTS.BAT::main);
rem a standalone `launch CONTACTS` falls through the same label.
:main
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
echo [M-CONTACTS]
title "Contacts"
pim init
if errorlevel 2 dialog "Contacts" "PIM store unavailable." "OK" & goto :eof
echo [M-RICH-CONTACTS] contacts language tour
gosub %APPROOT%/APPLIB.BAT::rich CONTACTS

:menu
draw clear screen
set DOS_THEME=green
gosub %APPROOT%/APPLIB.BAT::header "CONTACTS" "pim records on the one db store"
gosub %APPROOT%/APPLIB.BAT::tile 1 5 33 12 double "ADDRESS BOOK"
gosub %APPROOT%/APPLIB.BAT::tile 36 5 43 12 single "DETAIL"
gosub %APPROOT%/APPLIB.BAT::statusbar 21 "store=PIM.DB  cat=contacts" "1 new  2 list  3 view  4 edit  5 del  q back"
echo [M-DOS-CONTACTS] screen=CONTACTS-DB panels=2 head="CONTACTS" theme=green bars=0 table=N spark=0 status=Y
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel CONTACTS
draw text 5 8 "One db store: contacts / tasks / notes" 14
list "Contacts" "New contact" "List contacts" "View contact" "Update contact" "Delete contact" "Back"
on %errorlevel%+1 goto :add,:list,:view,:update,:del,:back
goto :back

:add
form /t:30 "New contact" "Name=text:CNAME" "Phone=text:CPHONE" "Email=text:CMAIL" "Org=text:CORG" "Note=text:CNOTE"
if errorlevel 255 goto :menu
if "%CNAME%"=="" dialog "Contacts" "A name is required." "OK" & goto :menu
pim contact add "%CNAME%" /phone:"%CPHONE%" /email:"%CMAIL%" /org:"%CORG%" /note:"%CNOTE%"
if errorlevel 1 dialog "Contacts" "Could not save the contact." "OK" & goto :menu
dialog "Contacts" "Saved %CNAME%." "OK"
goto :menu

:list
pim contact list
if errorlevel 2 dialog "Contacts" "Could not read the store." "OK" & goto :menu
pause
goto :menu

:view
ask /v:CID "Contact id"
if errorlevel 255 goto :menu
if "%CID%"=="" goto :menu
pim contact get %CID%
if errorlevel 1 dialog "Contacts" "No such contact." "OK"
pause
goto :menu

:update
ask /v:CID "Contact id to edit"
if errorlevel 255 goto :menu
if "%CID%"=="" goto :menu
form /t:30 "Update contact" "Name=text:CNAME" "Phone=text:CPHONE" "Email=text:CMAIL" "Org=text:CORG" "Note=text:CNOTE"
if errorlevel 255 goto :menu
if "%CNAME%"=="" dialog "Contacts" "A name is required." "OK" & goto :menu
pim contact update %CID% "%CNAME%" /phone:"%CPHONE%" /email:"%CMAIL%" /org:"%CORG%" /note:"%CNOTE%"
if errorlevel 1 dialog "Contacts" "No such contact." "OK" & goto :menu
dialog "Contacts" "Updated %CNAME%." "OK"
goto :menu

:del
ask /v:CID "Contact id to delete"
if errorlevel 255 goto :menu
if "%CID%"=="" goto :menu
pim contact del %CID%
if errorlevel 1 dialog "Contacts" "Could not delete that contact." "OK" & goto :menu
dialog "Contacts" "Deleted %CID%." "OK"
goto :menu

:back
draw clear screen
endlocal
goto :eof
