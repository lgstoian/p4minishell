@echo off
rem SPDX-FileCopyrightText: 2026 Stoian Alexandru
rem SPDX-License-Identifier: MIT
rem =====================================================================
rem  PKGTEST.BAT - minimal package-management demo app. Installed from the
rem  bundle PKGS/PKGTEST by `pkg install PKGTEST`; uninstalled with
rem  `pkg remove PKGTEST`. Markers: [M-PKGTEST] / [M-PKGTEST-DONE].
rem =====================================================================
setlocal
echo [M-PKGTEST] 
echo [M-DOS-PKGTEST] screen=PKGTEST-HEADLESS panels=0 head="NONE" theme=mono bars=0 table=N spark=0 status=N
rem ---- opt-in VGA accent panel via APPLIB (P4_VGA=1).
if "%P4_VGA%"=="1" gosub %APPROOT%/APPLIB.BAT::vga-panel PKGTEST
if "%P4_APP_FEATURES%"=="1" gosub %APPROOT%/APPLIB.BAT::probe
title "Package Test"
echo pkgtest: installed package is running on %APPDRIVE%
rem ---- v1.6 richer-language showcase -----------------------------------
rem [M-RICH-PKGTEST] lists the manifest with map /set + for /K and computes
rem a checksum-like value with func/return and str /pad.
echo [M-RICH-PKGTEST] manifest language tour
gosub %APPROOT%/APPLIB.BAT::rich PKGTEST
echo [M-PKGTEST-DONE]
endlocal
goto :eof
