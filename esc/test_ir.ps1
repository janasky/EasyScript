# IR 往返自检：同一份脚本，源码 / .escb 字节码 / --pack 出来的 exe 三路输出必须一致
#   .\esc\test_ir.ps1            跑默认几个代表性用例
#   .\esc\test_ir.ps1 -All       把 test\ 下所有正常用例都跑一遍（慢一些）
param([switch]$All)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$esc = Join-Path $root 'esc\esc.exe'

$cases = @('hello', 'fmt', 'importlib', 'gen', 'class', 'strinterp', 'regexlib', 'errbase')
if ($All) {
    $cases = @(Get-ChildItem (Join-Path $root 'test') -Filter '*.esc' |
        Where-Object { $_.BaseName -notlike '*_error' -and $_.BaseName -notin @('libmodules', 'sysbuiltin', 'perf') } |
        ForEach-Object { $_.BaseName })
}

$tmp = Join-Path $env:TEMP ('esc_ir_' + [guid]::NewGuid().ToString('N').Substring(0, 6))
New-Item -ItemType Directory -Path $tmp | Out-Null

$pass = 0
$failed = @()
Push-Location (Join-Path $root 'test')
foreach ($c in $cases) {
    if (-not (Test-Path "$c.esc")) { $failed += "$c(MISS)"; continue }
    $direct = (& $esc "$c.esc" 2>&1) -join "`n"
    & $esc --bc "$c.esc" (Join-Path $tmp "$c.escb") > $null
    if ($LASTEXITCODE -ne 0) { $failed += "$c(BC-COMPILE)"; continue }
    $viaBc = (& $esc (Join-Path $tmp "$c.escb") 2>&1) -join "`n"
    & $esc --pack "$c.esc" (Join-Path $tmp "$c.exe") > $null
    if ($LASTEXITCODE -ne 0) { $failed += "$c(PACK)"; continue }
    $viaExe = (& (Join-Path $tmp "$c.exe") 2>&1) -join "`n"
    if ($direct -ceq $viaBc -and $direct -ceq $viaExe) { $pass++ }
    else { $failed += "$c(DIFF)" }
}
Pop-Location

Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
$total = $pass + $failed.Count
"IR 往返: total $total / pass $pass / fail $($failed.Count)"
if ($failed.Count -gt 0) { "failed: " + ($failed -join ' '); exit 1 }
exit 0
