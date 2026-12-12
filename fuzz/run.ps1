# 随机程序 fuzz：生成 N 个合法形态的 .esc，逐个跑，只看「崩不崩 / 挂不挂」
#   - 崩溃：退出码为负（Windows 上就是 0xC0000005 之类的访问违例）
#   - 挂死：超过 -TimeoutSec 还没退出
#   - 语法报错不算失败（生成器偶尔会产生语义不成立的组合）
param([int]$Count = 40, [int]$TimeoutSec = 3, [string]$Esc = '')

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Repo = Split-Path -Parent $Root
if (-not $Esc) { $Esc = Join-Path $Repo 'esc\esc.exe' }
$CaseDir = Join-Path $Root 'cases'
$FailDir = Join-Path $Root 'fail'
foreach ($d in @($CaseDir, $FailDir)) {
    if (-not (Test-Path $d)) { New-Item -ItemType Directory -Path $d | Out-Null }
}

$nodeOk = $true
try { & node --version > $null 2>&1; if ($LASTEXITCODE -ne 0) { $nodeOk = $false } } catch { $nodeOk = $false }
if (-not $nodeOk) { Write-Host '[x] node not found in PATH'; exit 1 }
if (-not (Test-Path $Esc)) { Write-Host "[x] $Esc not found"; exit 1 }

$ok = 0; $err = 0; $timeout = 0; $crash = 0
$fails = @()

for ($i = 0; $i -lt $Count; $i++) {
    $seed = Get-Random -Maximum 1000000
    $file = Join-Path $CaseDir ("case_{0}.esc" -f $i)
    $code = (& node (Join-Path $Root 'gen.js') $seed | Out-String)
    [IO.File]::WriteAllText($file, $code, (New-Object System.Text.UTF8Encoding($false)))

    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Esc
    $psi.Arguments = '"' + $file + '"'
    $psi.RedirectStandardInput = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.WorkingDirectory = $Root
    $p = [System.Diagnostics.Process]::Start($psi)
    $p.StandardInput.Close()
    $done = $p.WaitForExit($TimeoutSec * 1000)
    if (-not $done) {
        try { $p.Kill() } catch { }
        $timeout++
        $fails += $file
        Write-Host ("[timeout] {0}" -f (Split-Path -Leaf $file))
        Copy-Item $file (Join-Path $FailDir (Split-Path -Leaf $file)) -Force
        continue
    }
    $out = $p.StandardOutput.ReadToEnd()
    $p.WaitForExit()
    if ($p.ExitCode -lt 0) {
        $crash++
        $fails += $file
        Write-Host ("[CRASH] {0} exit={1}" -f (Split-Path -Leaf $file), $p.ExitCode)
        Copy-Item $file (Join-Path $FailDir (Split-Path -Leaf $file)) -Force
        continue
    }
    if ($out -match 'error:') { $err++ } else { $ok++ }
}

Write-Host ("fuzz {0} 个：正常 {1} / 含报错 {2} / 超时 {3} / 崩溃 {4}" -f $Count, $ok, $err, $timeout, $crash)
if ($timeout -gt 0 -or $crash -gt 0) { exit 1 }
exit 0
