@echo off
chcp 65001 >nul
rem 把 .esc 关联到 esc.exe；加 -Remove 取消关联
%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0assoc.ps1" %*
echo.
pause
