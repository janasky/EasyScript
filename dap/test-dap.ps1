# EasyScript DAP 冒烟测试（PowerShell 入口，实际逻辑在 test_dap.py）
# 用法：.\dap\test-dap.ps1 [-Exe <esc 路径>]

param([string]$Exe = "")

$ErrorActionPreference = "Stop"
$pyName = $null
foreach ($n in @("python", "python3", "py")) {
    if (Get-Command $n -ErrorAction SilentlyContinue) { $pyName = $n; break }
}
if (-not $pyName) {
    Write-Host "跳过：未找到 python / python3 / py，无法跑 DAP 协议测试"
    exit 0
}

Get-Process esc -ErrorAction SilentlyContinue | Stop-Process -Force

$theArgs = @("$PSScriptRoot\test_dap.py")
if ($Exe -ne "") { $theArgs += @("--exe", $Exe) }

& $pyName @theArgs
exit $LASTEXITCODE
