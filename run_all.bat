@echo off
chcp 65001 >nul
rem run all test\*.esc via run_all.ps1 (per-case timeout + baseline compare)
rem run_all.ps1 用 ForEach-Object -Parallel，要 PowerShell 7（pwsh）；
rem 没有 pwsh 时退回 Windows PowerShell 5.1，并强制 -Jobs 1（5.1 不支持 -Parallel）
set "PWSH="
where pwsh >nul 2>nul && set "PWSH=pwsh"
if not defined PWSH (
    set "PWSH=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
    if exist "%PWSH%" (
        "%PWSH%" -NoProfile -ExecutionPolicy Bypass -File "%~dp0run_all.ps1" -Jobs 1 %*
        exit /b %errorlevel%
    )
    echo 找不到 pwsh / powershell
    exit /b 1
)
"%PWSH%" -NoProfile -ExecutionPolicy Bypass -File "%~dp0run_all.ps1" %*
exit /b %errorlevel%
