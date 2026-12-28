@echo off
rem Makes Crash Bandicoot and his level Cortex Power for the game, from your own discs: double-click this,
rem or drop your Crash Bandicoot disc on it (tools\crash\make_crash.py).
setlocal DisableDelayedExpansion
title Add Crash Bandicoot
chcp 65001 >nul
rem The small Python that every built game has in its folder: nothing to install.
set "PY=%~dp0build-release\overlay_toolchain\python\python.exe"
if exist "%PY%" goto make
echo The game is not set up in this folder yet. Start it once and let it build, then run this again.
set "RC=1"
goto end
:make
"%PY%" -E -s -B -X utf8 "%~dp0tools\crash\make_crash.py" %*
set "RC=%errorlevel%"
:end
echo.
pause
exit /b %RC%
