@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0build_all.ps1" %*
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%
