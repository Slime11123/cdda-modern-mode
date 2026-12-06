@echo off
setlocal
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "%~dp0Install-Optional-Assets.ps1"
set "installer_exit=%errorlevel%"
echo.
pause
exit /b %installer_exit%
