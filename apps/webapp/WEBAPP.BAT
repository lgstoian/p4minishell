@echo off
rem WEBAPP.BAT - batch shim presenting a page through the webapp facade.
rem The page, CSS and JS come from the same html/css/js engine the browser uses;
rem a native payload can be added later with the same .bat front door.
setlocal
rem ---- vga subcommand: the facade has no second canvas, it routes to the
rem same browser verb that gates the one gfx_vga blit path. No second quantiser.
if /i "%~1"=="vga" goto vga_verb
set DOS_THEME=ice
echo [M-WEBAPP] starting
echo [M-DOS-WEBAPP] screen=WEBAPP-FORMS panels=2 head="WEBAPP FORMS" theme=ice bars=0 table=N spark=0 status=Y
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel WEBAPP

set WEBAPP_PAGE=%APPDRIVE%/WEB/INDEX.HTML
if not exist "%WEBAPP_PAGE%" set WEBAPP_PAGE=sd:/WEB/INDEX.HTML

webapp open /no "%WEBAPP_PAGE%"
if errorlevel 1 goto failed

rem Read the rendered grid back without pixels so suites can assert structure.
webapp dump 1 8 /a
webapp css

rem ---- v1.6 webapp showcase ---------------------------------------------
rem [M-RICH-WEBAPP] opens the bundled HTML5 page (forms, canvas, CSS gradients,
rem a JS timer) through the SAME webapp facade, then drives an event and a tick.
set WEBAPP_RICH=%APPDRIVE%/WEB/RICH.HTML
if not exist "%WEBAPP_RICH%" set WEBAPP_RICH=sd:/WEB/RICH.HTML
webapp open /no "%WEBAPP_RICH%"
if errorlevel 1 goto rich_failed
echo [M-RICH-WEBAPP] forms+canvas+timers live
gosub %APPROOT%/APPLIB.BAT::rich WEBAPP
webapp js "console.log('p4-rich')"
webapp event p4run click
webapp tick
webapp dump 1 8 /a
echo [M-RICH-WEBAPP-DONE]
goto rich_done
:rich_failed
echo [M-RICH-WEBAPP-FAIL]
:rich_done
echo [M-WEBAPP-DONE]
endlocal
exit /b 0

:failed
echo [M-WEBAPP-FAIL]
endlocal
exit /b 1

:vga_verb
browser vga %~2
if errorlevel 2 goto vga_usage
if errorlevel 1 goto vga_fail
echo [M-WEBAPP-VGA] %~2
endlocal
exit /b 0
:vga_usage
echo [M-WEBAPP-VGA-USAGE] webapp vga on^|off
endlocal
exit /b 2
:vga_fail
echo [M-WEBAPP-VGA-FAIL]
endlocal
exit /b 1
