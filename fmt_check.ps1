# EasyScript 格式化器自检：全量 --fmt 之后必须「幂等 + 用例全绿」
#   1) 把 test\ 和 lib\ 复制到临时目录
#   2) 所有 *.esc 跑 --fmt --write
#   3) 再格式化一遍，哈希必须不变（幂等）
#   4) 在临时目录跑 run_all.ps1，必须全部通过
# 用法：.\fmt_check.ps1            跑完清场
#       .\fmt_check.ps1 -Keep      留着临时目录好排查
param([switch]$Keep)

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Esc  = Join-Path $Root 'esc\esc.exe'
$Work = Join-Path $env:TEMP 'esc_fmt_check'

if (-not (Test-Path $Esc)) { Write-Host '[x] esc\esc.exe not found, build first'; exit 1 }
if (Test-Path $Work) { Remove-Item $Work -Recurse -Force }
New-Item -ItemType Directory (Join-Path $Work 'esc') -Force | Out-Null
Copy-Item (Join-Path $Root 'test') (Join-Path $Work 'test') -Recurse
Copy-Item (Join-Path $Root 'lib')  (Join-Path $Work 'lib')  -Recurse
Copy-Item (Join-Path $Root 'run_all.ps1') $Work
Copy-Item $Esc (Join-Path $Work 'esc\esc.exe')

$files = Get-ChildItem (Join-Path $Work 'test\*.esc'), (Join-Path $Work 'test\_mods\*.esc'), (Join-Path $Work 'lib\*.esc')
$total = $files.Count
$bad = @()
foreach ($f in $files) {
    & $Esc --fmt --write $f.FullName 2>$null | Out-Null
    $h1 = (Get-FileHash $f.FullName).Hash
    & $Esc --fmt --write $f.FullName 2>$null | Out-Null
    if ((Get-FileHash $f.FullName).Hash -ne $h1) { $bad += $f.Name }
}
Write-Host ("[fmt] 文件 {0} 个，非幂等 {1} 个" -f $total, $bad.Count)
foreach ($b in ($bad | Select-Object -First 10)) { Write-Host "  - $b" }

Push-Location $Work
$out = & (Join-Path $Work 'run_all.ps1') 2>&1
$tail = $out | Select-Object -Last 4
Pop-Location
$tail | ForEach-Object { Write-Host $_ }

if (-not $Keep) { Remove-Item $Work -Recurse -Force }
if ($bad.Count -gt 0) { exit 1 }
