# EasyScript 构建：迭代用 -Fast，发版用 -Release
#
#   .\build.ps1                  # 迭代编译（-O1，约 40 秒）
#   .\build.ps1 -Test            # 编译完顺带跑 run_all
#   .\build.ps1 -Release         # 发版编译（-O2 -s -static，约 6 分钟）
#   .\build.ps1 -Release -Test   # 发版前完整验证
#
# 两种模式编出来的都是单文件 esc.exe，功能一致；差别只在优化等级。
# -Fast 的产物**不能**用于 bench 门槛和发版，只用来跑功能验证。
param(
    [switch]$Release,
    [switch]$Test,
    [switch]$NoReplace    # 只编到 esc\_build.exe，不动 esc\esc.exe
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Src  = Join-Path $Root 'esc\esc.cpp'
$Out  = Join-Path $Root 'esc\_build.exe'
$Dst  = Join-Path $Root 'esc\esc.exe'

# 换二进制前必须先送走正在跑的 esc，否则 copy 会被占用
Get-Process | Where-Object { $_.ProcessName -like 'esc*' -and $_.Path -like '*\esc\esc*.exe' } |
    Stop-Process -Force -ErrorAction SilentlyContinue

$flags = @('-std=c++17')
if ($Release) {
    $flags += @('-O2', '-s', '-static', '-static-libgcc', '-static-libstdc++')
} else {
    # 标记成 dev 构建：esc -v 会显示 "0.63.0 (dev-fast)"，release.ps1 见到就拒发
    $flags += @('-O1', '-s', '-static', '-static-libgcc', '-static-libstdc++', '-DESC_FAST_BUILD')
}
$flags += @('-Wl,--stack,33554432', '-lgdi32', '-luser32', '-lws2_32')

# 编译器：优先 TDM-GCC（windres/as 齐全），其次 PATH 上的 g++
$gccDir = 'C:\Program Files (x86)\Dev-Cpp\TDM-GCC-64\bin'
if (Test-Path (Join-Path $gccDir 'g++.exe')) {
    $env:PATH = $gccDir + ';C:\Windows\System32;C:\Windows;E:\tools\git\cmd;' + $env:PATH
}

$mode = if ($Release) { 'release (-O2)' } else { 'fast (-O1)' }
Write-Host "[build] $mode → esc\_build.exe"

$t0 = Get-Date
& g++ $Src -o $Out @flags 2>&1 | Select-Object -Last 30
$rc = $LASTEXITCODE
$el = ((Get-Date) - $t0).TotalSeconds

if ($rc -ne 0) {
    Write-Host ("[build] 失败 rc=$rc  {0:N1}s" -f $el)
    exit 1
}
Write-Host ("[build] ok  {0:N1}s  {1:N0} 字节" -f $el, (Get-Item $Out).Length)

if (-not $NoReplace) {
    Copy-Item $Out $Dst -Force
    $ver = (& $Dst -v) -join ''
    Write-Host "[build] esc\esc.exe ← $ver"
}

if (-not $Release -and -not $NoReplace) {
    Write-Host '[build] 提示：-Fast 产物只用于功能验证，跑 bench 或发版前请用 -Release 重编'
}

if ($Test) {
    & (Join-Path $Root 'run_all.ps1')
    exit $LASTEXITCODE
}
exit 0
