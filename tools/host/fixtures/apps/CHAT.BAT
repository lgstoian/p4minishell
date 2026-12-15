@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem HOST-SAFE EXTRACT of CHAT.BAT's [M-RICH-*] block. The real app also uses
rem hardware verbs (reported as SKIP by tools/host_apps_gate.py); this fixture
rem runs ONLY the additive batch-language surfaces on the REAL interpreter.
echo [M-RICH-CHAT] host language extract
echo [M-DOS-CHAT] screen=CHAT-INBOX panels=3 head="P4 CHAT" theme=ice bars=2 table=N spark=0 status=Y
set W=chat
str /rev W RV
str /count W a RC
str /pad W 10 RP -
map /set RCFG host p4
map /set RCFG port 80
for /K %%k in (RCFG) do echo [M-RICH-CHAT-K] %%k=%%l
map /values RCFG VV
func :richsum 20 22
echo [M-RICH-CHAT-F] result=%RESULT%
echo [M-RICH-CHAT-S] rev=%RV% count=%RC% pad=%RP% vals=%VV[0]%,%VV[1]%
rem ---- HOST CELL DASHBOARD: real draw verbs, one tui_frame core ----
rem draw verbs execute in the host batch runner against the ONE tui_frame cell core
draw box 1 1 80 3 double 11 1 "P4 CHAT"
draw run 3 2 "CHAT-INBOX / P4 CHAT LIVE" /fg 15 /bg 1
draw box 2 5 37 10 single 11 1 "INBOX"
draw run 4 7 "CHAT / INBOX" /fg 15 /bg 1
draw bar 4 9 33 79 # . 15 1
draw text 4 11 "PEERS=79  HOST=OK" 15
draw box 41 5 38 10 double 11 1 "THREAD"
draw run 43 7 "CHAT-INBOX / THREAD" /fg 15 /bg 1
draw text 43 9 "PEERS=79  HOST=OK" 15
draw text 43 11 "1 host  2 join  3 send" 15
draw box 2 16 37 6 single 11 1 "PEERS"
draw run 4 18 "CHAT-INBOX / CHAT ONLINE" /fg 15 /bg 1
draw text 4 20 "PEER COUNT 79" 15
draw box 41 16 38 6 single 11 1 "STATUS"
draw run 43 18 "ONLINE  PEERS=79" /fg 15 /bg 1
draw text 43 20 "F1 HELP  F2 NEXT  F9 EXIT" 15
rem ---- END HOST CELL DASHBOARD ----
trap /on errorlevel :richerr
trap /raise 4 "apps probe"
echo [M-RICH-CHAT] handler skipped WRONG
:richafter
trap /clear
rem ---- HOST-SAFE VGA MARKER EXTRACT (gfx vga verbs are SKIP) ----
echo [M-VGA-CHAT] mode=320x200 colors=256
echo [M-VGA-CHAT-SCENE] frame+fill+pixel+image+present+scale+stats
echo [M-VGA-CHAT-DONE]
echo /raw [M-HOST-BATCH-DONE]
exit /b 0

:richerr
echo [M-RICH-CHAT-T] code=%TRAP_CODE% msg=%TRAP_MSG%
goto :richafter

:richsum
return %1+%2
