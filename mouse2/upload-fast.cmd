@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0build-fast.ps1" -Upload %*
set "upload_result=%errorlevel%"
pause
exit /b %upload_result%
