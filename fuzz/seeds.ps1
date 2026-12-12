# 固定种子的 fuzz 回归：跑 fuzz/seeds/*.esc（入库的 12 个），只看「崩不崩 / 挂不挂」。
# 这些程序由 fuzz/gen.js 用固定 seed 生成，内容可复现，相当于随机 fuzz 的「存档」。
#   - 崩溃：退出码为负（Windows 上是 0xC0000005 之类的访问违例）
#   - 挂死：超过 -TimeoutSec 还没退出
#   - 语法/运行期报错不算失败（gen.js 偶尔组合出不成立的语句，正好压错误路径）
# 用法：.\fuzz\seeds.ps1 [-TimeoutSec 3] [-Esc <解释器路径>]
param([int]$TimeoutSec = 3, [string]$Esc = '')

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Repo = Split-Path -Parent $Root
if (-not $Esc) { $Esc = Join-Path $Repo 'esc\esc.exe' }
if (-not (Test-Path $Esc)) { Write-Host "[x] $Esc not found"; exit 1 }

$files = @(Get-ChildItem (Join-Path $Root 'seeds') -Filter *.esc | Sort-Object Name)
if ($files.Count -eq 0) { Write-Host '[x] fuzz/seeds 里没有 .esc'; exit 1 }

$ok = 0; $err = 0; $bad = @()
foreach ($f in $files) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = (Resolve-Path $Esc).Path
    $psi.Arguments = '"' + $f.FullName + '"'
    $psi.RedirectStandardInput = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.WorkingDirectory = $Root
    $p = [System.Diagnostics.Process]::Start($psi)
    $p.StandardInput.Close()
    if (-not $p.WaitForExit($TimeoutSec * 1000)) {
        try { $p.Kill() } catch { }
        Write-Host ("[timeout] {0}" -f $f.Name)
        $bad += $f.Name
        continue
    }
    $out = $p.StandardOutput.ReadToEnd()
    $p.WaitForExit()
    if ($p.ExitCode -lt 0) {
        Write-Host ("[CRASH] {0} exit={1}" -f $f.Name, $p.ExitCode)
        $bad += $f.Name
        continue
    }
    if ($out -match 'error:') { $err++ } else { $ok++ }
}

Write-Host ("fuzz seeds {0} 个：正常 {1} / 含报错 {2} / 失败 {3}" -f $files.Count, $ok, $err, $bad.Count)
if ($bad.Count -gt 0) { exit 1 }
exit 0
