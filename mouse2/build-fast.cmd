@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0build-fast.ps1" %*
set "build_result=%errorlevel%"
pause
exit /b %build_result%
