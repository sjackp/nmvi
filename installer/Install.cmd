@echo off
title NMVI - Native Menus VI
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install.ps1" %*
set result=%errorlevel%
echo.
pause
exit /b %result%
