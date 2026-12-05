@echo off
chcp 65001 >nul
rem run all test\*.esc via run_all.ps1 (per-case timeout + baseline compare)
set PWSH=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe
if not exist "%PWSH%" set PWSH=pwsh
"%PWSH%" -NoProfile -ExecutionPolicy Bypass -File "%~dp0run_all.ps1" %*
exit /b %errorlevel%
