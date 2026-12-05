# EasyScript 全量用例跑测：跑 test\*.esc，结果写 _run\，按 error / 超时 / 基线 判定
#   - 文件名以 _error.esc 结尾 = 负例：必须报错（输出含 error:），不建基线
#   - 其余 = 正常用例：必须零 error:，有 baseline 则逐字比对
#   - -WriteBaseline：把正常用例的当前输出写入 test\baseline\
param([int]$TimeoutSec = 5, [switch]$WriteBaseline)

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Esc  = Join-Path $Root 'esc\esc.exe'
$TestDir = Join-Path $Root 'test'
$OutDir  = Join-Path $Root '_run'
$BaseDir = Join-Path $TestDir 'baseline'

if (-not (Test-Path $Esc)) { Write-Host "[x] esc.exe not found, run esc\build.bat first"; exit 1 }
if ($WriteBaseline -and -not (Test-Path $BaseDir)) { New-Item -ItemType Directory -Path $BaseDir | Out-Null }
if (Test-Path $OutDir) { Remove-Item $OutDir -Recurse -Force }
New-Item -ItemType Directory -Path $OutDir | Out-Null

# 输出含时间戳 / 临时路径，跨次运行不稳定，不建基线也不比对
$NoBaseline = @('libmodules', 'sysbuiltin')

# 性能类用例本来就跑得久，给它单独放宽超时（普通用例仍按 $TimeoutSec，卡死能快速发现）
$SlowSec = @{ 'perf' = 30 }

$total = 0
$pass = 0
$negs = 0
$failed = @()

foreach ($f in Get-ChildItem (Join-Path $TestDir '*.esc') | Sort-Object Name) {
    $total++
    $isNeg = $f.BaseName -match '_error$'
    if ($isNeg) { $negs++ }
    $out = Join-Path $OutDir ($f.BaseName + '.txt')

    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Esc
    $psi.Arguments = '"' + $f.FullName + '"'
    $psi.RedirectStandardInput = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
    $psi.StandardErrorEncoding = [System.Text.Encoding]::UTF8
    $psi.WorkingDirectory = $TestDir

    $proc = [System.Diagnostics.Process]::Start($psi)
    $proc.StandardInput.Close()          # 需要输入的程序直接读到 EOF
    $limit = $TimeoutSec
    if ($SlowSec.ContainsKey($f.BaseName)) { $limit = $SlowSec[$f.BaseName] }
    $ok = $proc.WaitForExit($limit * 1000)
    if (-not $ok) {
        try { $proc.Kill() } catch { }
        $text = "[timeout after " + $limit + "s]"
        $status = 'TIMEOUT'
    } else {
        $o = $proc.StandardOutput.ReadToEnd()
        $e = $proc.StandardError.ReadToEnd()
        $text = $o + $e
        $hasErr = $text -match 'error:'
        if ($isNeg) {
            # 负例：必须真的报错
            if ($hasErr) { $status = 'PASS' } else { $status = 'FAIL' }
        } else {
            if ($hasErr) { $status = 'FAIL' } else { $status = 'PASS' }
            $baseFile = Join-Path $BaseDir ($f.BaseName + '.txt')
            if ($NoBaseline -contains $f.BaseName) {
                # 不稳定输出，跳过基线
            } elseif ($WriteBaseline) {
                Set-Content -Path $baseFile -Value $text -Encoding utf8 -NoNewline
            } elseif (Test-Path $baseFile) {
                $baseText = Get-Content $baseFile -Raw -Encoding utf8
                if (($baseText -replace "`r`n", "`n") -eq ($text -replace "`r`n", "`n")) { $status = 'PASS' }
                else { $status = 'DIFF' }
            }
        }
    }
    Set-Content -Path $out -Value $text -Encoding utf8 -NoNewline

    if ($status -eq 'PASS') {
        $pass++
    } else {
        $failed += ($f.Name + '(' + $status + ')')
        Write-Host ('[' + $status + '] ' + $f.Name)
    }
}

Write-Host ''
Write-Host ('total ' + $total + ' (negative ' + $negs + ') / pass ' + $pass + ' / fail ' + ($total - $pass))
Write-Host 'details in _run\'
if ($failed.Count -gt 0) {
    Write-Host ('failed: ' + ($failed -join ', '))
    exit 1
}
exit 0
