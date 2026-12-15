@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  WRITER.BAT - writerdeck reference app.
rem
rem  Exercises the writing workflow without leaving the shell:
rem  1. template seeding (copies %APPDRIVE%/TEMPLATES/NOTE.MD the way
rem     `edit <new> /template NOTE` seeds a new buffer),
rem  2. the Markdown render path (`markdown`, the same engine preview uses),
rem  3. all three `markdown export` formats (text, standalone HTML page,
rem     paginated print).
rem  It also verifies the spell wordlist (%APPDRIVE%/DICTS/en.words) behind the
rem  editor's `Spell` underlines. Focus/typewriter mode and the interactive
rem  preview/spell toggles need a live `edit` session, so the app prints
rem  their exact commands instead of driving them.
rem  Every step fails loudly (errorlevel 1) so a broken SD/push is visible.
rem  Markers: [M-WRITER] / [M-WRITER-DONE].
rem =====================================================================
setlocal
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
set ERR=0
echo [M-WRITER]
echo [M-DOS-WRITER] screen=WRITER-HEADLESS panels=0 head="NONE" theme=mono bars=0 table=N spark=0 status=N
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel WRITER
title "Writer Deck"
gosub :rich_writer
echo WRITER:  P4MiniShell writerdeck (%APPNAME% on %APPDRIVE%)
echo.
echo WRITER: templates need apps/push_templates.py; spell needs apps/push_dicts.py
echo.

rem --- 1. Templates shipped on the app drive (push_templates.py) ---
set HAVE_TEMPLATES=1
if exist %APPDRIVE%/TEMPLATES/NOTE.MD (echo WRITER: template NOTE.MD present) else (set HAVE_TEMPLATES=0)
if exist %APPDRIVE%/TEMPLATES/LETTER.MD (echo WRITER: template LETTER.MD present) else (set HAVE_TEMPLATES=0)
if exist %APPDRIVE%/TEMPLATES/LOG.MD (echo WRITER: template LOG.MD present) else (set HAVE_TEMPLATES=0)
if "%HAVE_TEMPLATES%"=="0" (echo WRITER: FAIL some templates missing ^(run apps/push_templates.py^) & set ERR=1)
echo.

rem --- 2. Seed the demo document from the NOTE template (as edit /template does) ---
if exist %APPDRIVE%/WRITERDEMO.MD del /f %APPDRIVE%/WRITERDEMO.MD > NUL
if "%HAVE_TEMPLATES%"=="1" (copy %APPDRIVE%/TEMPLATES/NOTE.MD %APPDRIVE%/WRITERDEMO.MD)
if exist %APPDRIVE%/WRITERDEMO.MD (echo WRITER: seeded WRITERDEMO.MD from template NOTE) else (echo WRITER: FAIL template seed & set ERR=1)
append %APPDRIVE%/WRITERDEMO.MD ""
append %APPDRIVE%/WRITERDEMO.MD "# Writer Deck"
append %APPDRIVE%/WRITERDEMO.MD ""
append %APPDRIVE%/WRITERDEMO.MD "Drafted on the **P4MiniShell** writerdeck."
append %APPDRIVE%/WRITERDEMO.MD ""
append %APPDRIVE%/WRITERDEMO.MD "1. templates"
append %APPDRIVE%/WRITERDEMO.MD "2. focus mode"
append %APPDRIVE%/WRITERDEMO.MD "3. markdown export"
append %APPDRIVE%/WRITERDEMO.MD ""
append %APPDRIVE%/WRITERDEMO.MD "- [x] text export"
append %APPDRIVE%/WRITERDEMO.MD "- [ ] html + print exports"
echo WRITER: wrote WRITERDEMO.MD
echo.

rem --- 3. Render it (the same engine the editor preview uses) ---
markdown %APPDRIVE%/WRITERDEMO.MD
echo.

rem --- 4. Export it in every format ---
markdown export %APPDRIVE%/WRITERDEMO.MD %APPDRIVE%/WRITERDEMO.HTML html
if errorlevel 1 (echo WRITER: FAIL html export & set ERR=1)
markdown export %APPDRIVE%/WRITERDEMO.MD %APPDRIVE%/WRITERDEMO.TXT text
if errorlevel 1 (echo WRITER: FAIL text export & set ERR=1)
markdown export %APPDRIVE%/WRITERDEMO.MD %APPDRIVE%/WRITERDEMO.PRN print
if errorlevel 1 (echo WRITER: FAIL print export & set ERR=1)
echo.

rem --- 5. Spell wordlist behind the editor underlines (push_dicts.py) ---
if exist %APPDRIVE%/DICTS/en.words (echo WRITER: spell wordlist DICTS/en.words present) else (echo WRITER: FAIL spell wordlist missing ^(run apps/push_dicts.py^) & set ERR=1)
echo.

rem --- 6. Interactive writing tools (need a live edit session) ---
echo WRITER: focus writing  ^> edit NOTES.TXT /focus
echo WRITER: from a template ^> edit DIARY.TXT /template NOTE
echo WRITER: preview markup  ^> open the file and press Preview (Ctrl+P)
echo WRITER: spellcheck      ^> open the file and press Spell (needs DICTS\en.words)
echo WRITER: share over LAN  ^> httpd start, then open /WRITERDEMO.HTML
if "%ERR%"=="1" (echo WRITER: one or more steps failed) else (echo WRITER: all steps passed)
gosub :rich_writer_report
echo [M-WRITER-DONE]
rem `endlocal` restores the caller's environment, so the exit code must be
rem captured before it runs (endlocal does not clear ERRORLEVEL, but keeping
rem the code on one line makes the ordering explicit and order-independent).
endlocal & exit /b %ERR%

rem ---- v1.6 richer-language showcase -----------------------------------
rem [M-RICH-WRITER] word/length stats via str /count|/pad, map /incr and
rem func/return. Runs headless; no editor state is touched.
:rich_writer
echo [M-RICH-WRITER] draft word tour
gosub %APPROOT%/APPLIB.BAT::rich WRITER
return

:rich_writer_report
echo [M-RICH-WRITER] export language tour
func :wread 420 2
echo [M-RICH-WRITER-F] minutes=%RESULT%
set WR=export
str /rev WR RV
str /count WR t CT
echo [M-RICH-WRITER-FINAL] rev=%RV% t=%CT%
return

:wread
return %1/%2
