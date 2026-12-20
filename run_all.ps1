# EasyScript 全量用例跑测：跑 test\*.esc，结果写 _run\，按 error / 超时 / 基线 判定
#   - 文件名以 _error.esc 结尾 = 负例：必须报错（输出含 error:），不建基线
#   - 其余 = 正常用例：必须零 error:，有 baseline 则逐字比对
#   - -WriteBaseline：把正常用例的当前输出写入 test\baseline\
#   - -Filter <正则>：只跑文件名匹配的用例，改一个特性时不用等全量
#   - -Jobs N：并行跑 N 个用例（默认 min(4, 核数)；有共享临时文件的用例请用 -Jobs 1 复核）
param(
    [int]$TimeoutSec = 5,
    [switch]$WriteBaseline,
    [string]$Filter = '',
    [int]$Jobs = [Math]::Min(4, [Environment]::ProcessorCount)
)

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Esc  = Join-Path $Root 'esc\esc.exe'
$TestDir = Join-Path $Root 'test'
$OutDir  = Join-Path $Root '_run'
$BaseDir = Join-Path $TestDir 'baseline'

if (-not (Test-Path $Esc)) { Write-Host "[x] esc.exe not found, run .\build.ps1 first"; exit 1 }
if ($WriteBaseline -and -not (Test-Path $BaseDir)) { New-Item -ItemType Directory -Path $BaseDir | Out-Null }
if (Test-Path $OutDir) { Remove-Item $OutDir -Recurse -Force }
New-Item -ItemType Directory -Path $OutDir | Out-Null

# 输出含时间戳 / 临时路径，跨次运行不稳定，不建基线也不比对
$NoBaseline = @('libmodules', 'sysbuiltin')

# 性能类用例本来就跑得久，给它单独放宽超时（普通用例仍按 $TimeoutSec，卡死能快速发现）
# 并发用例起线程 + CI 上是共享的 2 核 runner，5s 会在慢机上误报 TIMEOUT，单独放宽
$SlowSec = @{ 'perf' = 30; 'worker_basic' = 20; 'worker_sync' = 20; 'thread' = 20; 'async1' = 20 }

$files = @(Get-ChildItem (Join-Path $TestDir '*.esc') | Sort-Object Name)
if ($Filter) { $files = @($files | Where-Object { $_.Name -match $Filter }) }
if ($files.Count -eq 0) { Write-Host "[x] 没有匹配 -Filter '$Filter' 的用例"; exit 1 }

# 一个用例的判定：起进程 → 收 stdout+stderr → 按负例/基线判 PASS
$jobResults = $files | ForEach-Object -Parallel {
    $f = $_
    $isNeg = $f.BaseName -match '_error$'
    $out = Join-Path $using:OutDir ($f.BaseName + '.txt')

    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $using:Esc
    $psi.Arguments = '"' + $f.FullName + '"'
    $psi.RedirectStandardInput = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
    $psi.StandardErrorEncoding = [System.Text.Encoding]::UTF8
    $psi.WorkingDirectory = $using:TestDir

    $proc = [System.Diagnostics.Process]::Start($psi)
    $proc.StandardInput.Close()          # 需要输入的程序直接读到 EOF
    $slow = $using:SlowSec
    $limit = $using:TimeoutSec
    if ($slow.ContainsKey($f.BaseName)) { $limit = $slow[$f.BaseName] }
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
            if ($hasErr) { $status = 'PASS' } else { $status = 'FAIL' }
        } else {
            if ($hasErr) { $status = 'FAIL' } else { $status = 'PASS' }
            $baseFile = Join-Path $using:BaseDir ($f.BaseName + '.txt')
            $noBase = $using:NoBaseline
            if ($noBase -contains $f.BaseName) {
                # 不稳定输出，跳过基线
            } elseif ($using:WriteBaseline) {
                Set-Content -Path $baseFile -Value $text -Encoding utf8 -NoNewline
            } elseif (Test-Path $baseFile) {
                $baseText = Get-Content $baseFile -Raw -Encoding utf8
                if (($baseText -replace "`r`n", "`n") -eq ($text -replace "`r`n", "`n")) { $status = 'PASS' }
                else { $status = 'DIFF' }
            }
        }
    }
    Set-Content -Path $out -Value $text -Encoding utf8 -NoNewline

    [pscustomobject]@{ Name = $f.Name; Status = $status }
} -ThrottleLimit $Jobs

$jobResults = @($jobResults | Sort-Object Name)

# 并发用例在 CI 的共享 runner 上会抢 CPU，偶发把 PASS 变成 TIMEOUT / 空输出 DIFF。
# 失败项串行重跑一次（超时给两倍）：重跑过了就算过并标 [retry ok]，还不过才是真错。
foreach ($r in @($jobResults | Where-Object { $_.Status -ne 'PASS' })) {
    $f = Get-Item (Join-Path $TestDir $r.Name)
    $base = $f.BaseName
    $isNeg = $base -match '_error$'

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

    $p = [System.Diagnostics.Process]::Start($psi)
    $p.StandardInput.Close()
    $limit2 = $TimeoutSec
    if ($SlowSec.ContainsKey($base)) { $limit2 = $SlowSec[$base] }
    $limit2 = $limit2 * 2
    if (-not $p.WaitForExit($limit2 * 1000)) { try { $p.Kill() } catch { }; continue }

    $o2 = $p.StandardOutput.ReadToEnd()
    $e2 = $p.StandardError.ReadToEnd()
    $text2 = $o2 + $e2
    $hasErr2 = $text2 -match 'error:'
    $st2 = 'FAIL'
    if ($isNeg) {
        if ($hasErr2) { $st2 = 'PASS' }
    } elseif (-not $hasErr2) {
        $baseFile2 = Join-Path $BaseDir ($base + '.txt')
        if (($NoBaseline -contains $base) -or -not (Test-Path $baseFile2)) {
            $st2 = 'PASS'
        } else {
            $bt = Get-Content $baseFile2 -Raw -Encoding utf8
            if (($bt -replace "`r`n", "`n") -eq ($text2 -replace "`r`n", "`n")) { $st2 = 'PASS' }
        }
    }
    if ($st2 -eq 'PASS') {
        $r.Status = 'PASS'
        Set-Content -Path (Join-Path $OutDir ($base + '.txt')) -Value $text2 -Encoding utf8 -NoNewline
        Write-Host ('[retry ok] ' + $r.Name)
    } else {
        # 首次判定已经失败、重跑还失败：把退出码和输出字节数打出来，CI 日志里能直接看到
        Write-Host ('[retry fail] ' + $r.Name + ' status=' + $r.Status + ' rc=' + $p.ExitCode + ' bytes=' + $text2.Length)
    }
}

$total = $jobResults.Count
$negs = @($files | Where-Object { $_.BaseName -match '_error$' }).Count
$pass = @($jobResults | Where-Object { $_.Status -eq 'PASS' }).Count
$failed = @($jobResults | Where-Object { $_.Status -ne 'PASS' } | ForEach-Object { $_.Name + '(' + $_.Status + ')' })

foreach ($x in $jobResults) { if ($x.Status -ne 'PASS') { Write-Host ('[' + $x.Status + '] ' + $x.Name) } }

Write-Host ''
Write-Host ('total ' + $total + ' (negative ' + $negs + ') / pass ' + $pass + ' / fail ' + ($total - $pass))
Write-Host 'details in _run\'
if ($failed.Count -gt 0) {
    Write-Host ('failed: ' + ($failed -join ', '))
    exit 1
}
exit 0
