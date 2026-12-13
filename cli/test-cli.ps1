# CLI 冒烟：把 esc.exe 的命令行入口逐条点一遍（--check / --diagnose / --fmt / --lint /
# --pack / --bc / --time / --profile / --trace / --errorlang / --add / --pkg / -v / --help），
# 断言输出与退出码。这些分支在 run_all 里跑不到（run_all 只跑脚本），覆盖率一直很低。
# 用法：.\cli\test-cli.ps1 [-Esc <解释器路径>]
param([string]$Esc = '')

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Repo = Split-Path -Parent $Root
if (-not $Esc) { $Esc = Join-Path $Repo 'esc\esc.exe' }
if (-not (Test-Path $Esc)) { Write-Host "[x] $Esc not found，先编译"; exit 1 }
$Esc = (Resolve-Path $Esc).Path

$Work = Join-Path $env:TEMP ('esc_cli_' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory $Work | Out-Null
Set-Location $Work
$enc = [System.Text.UTF8Encoding]::new($false)

# ---------- 用例素材 ----------
function W($name, $text) { [IO.File]::WriteAllText((Join-Path $Work $name), $text, $enc) }
W 'good.esc'  "func add(a, b) {`n    return a + b`n}`n`nprint(add(1, 2))`n"
W 'bad.esc'   "func f( {`n"
W 'div.esc'   "print(1 / 0)`n"
W 'tab.esc'   "`tprint(1)`n"
W 'up.esc'    "x=1+2`nprint(x)`n"
W 'fmt.esc'   "x = 1 + 2`nprint(x)`n"
W 'multi.esc' "print(1 / 0)`nprint(y)`nprint(2 / 0)`n"

$script:bad = 0
function Check($name, $cond, $extra = '') {
    if ($cond) { Write-Host "  ok   $name" }
    else { Write-Host ("  FAIL " + $name + $(if ($extra) { "  |  $extra" } else { '' })); $script:bad++ }
}
function Inv([string[]]$argv) {
    $o = (& $Esc @argv 2>&1 | Out-String)
    return @{ Out = $o; Rc = $LASTEXITCODE }
}

# ---------- 基础 ----------
$r = Inv @('-v');           Check '-v 打版本' ($r.Out -match 'EasyScript [0-9]+\.[0-9]+') $r.Out.Trim()
$r = Inv @('--version');    Check '--version 同上' ($r.Out -match 'EasyScript [0-9]+\.[0-9]+') $r.Out.Trim()
$r = Inv @('--help');       Check '--help 有用法' ($r.Out -match '--fmt' -and $r.Out -match '--pack') ''
$r = Inv @('-h');           Check '-h 同上' ($r.Out -match '--lint') ''

# ---------- --check ----------
$r = Inv @('--check', 'good.esc');  Check '--check 合法脚本 rc=0' ($r.Rc -eq 0) $r.Out.Trim()
$r = Inv @('--check', 'bad.esc');   Check '--check 语法错 rc!=0' ($r.Rc -ne 0 -and $r.Out -match 'error') $r.Out.Trim()

# ---------- --diagnose ----------
$r = Inv @('--diagnose', 'bad.esc'); Check '--diagnose 出 JSON' ($r.Out -match '"diags"') $r.Out.Trim()
$r = Inv @('--diagnose', 'good.esc'); Check '--diagnose 干净脚本无 diag' ($r.Out -match '"diags"\s*:\s*\[\s*\]') $r.Out.Trim()
$r = Inv @('--diagnose', '--run', 'div.esc'); Check '--diagnose --run 抓到运行期错误' ($r.Out -match 'divide by zero') $r.Out.Trim()

# ---------- --fmt ----------
$r = Inv @('--fmt', 'up.esc');  Check '--fmt 打出格式化结果' ($r.Out.Contains('x = 1+2')) $r.Out.Trim()
$r = Inv @('--fmt', 'fmt.esc', '--verify'); Check '--fmt --verify 已格式化 rc=0' ($r.Rc -eq 0) $r.Out.Trim()
$r = Inv @('--fmt', 'up.esc', '--verify');  Check '--fmt --verify 未格式化 rc=1' ($r.Rc -eq 1 -and $r.Out -match '需要格式化') $r.Out.Trim()
$r = Inv @('--fmt', 'up.esc', '--write');   Check '--fmt --write 落地' (([IO.File]::ReadAllText((Join-Path $Work 'up.esc'))).Contains('x = 1+2')) $r.Out.Trim()

# ---------- --lint ----------
$r = Inv @('--lint', 'tab.esc');    Check '--lint 抓 TAB' ($r.Out -match 'lint') $r.Out.Trim()
$r = Inv @('--lint', 'fmt.esc');    Check '--lint 干净文件 OK' ($r.Out -match 'lint OK') $r.Out.Trim()

# ---------- --doc ----------
$r = Inv @('--doc', 'fmt.esc');     Check '--doc 出了标题' ($r.Out -match '# ') $r.Out.Trim()

# ---------- --time / --profile / --trace ----------
$r = Inv @('--time', 'good.esc');    Check '--time 打耗时' ($r.Out -match '\[time\]') $r.Out.Trim()
$r = Inv @('--profile', 'good.esc'); Check '--profile 打报告' ($r.Out -match '\[profile\]') $r.Out.Trim()
$r = Inv @('--prof', 'good.esc');    Check '--prof 同义' ($r.Out -match '\[profile\]') $r.Out.Trim()
$r = Inv @('--trace', 'good.esc');   Check '--trace 打执行位置' ($r.Out -match '\[trace\]') $r.Out.Trim()

# ---------- 错误语言 ----------
$r = Inv @('--errorlang', 'EN-US', 'bad.esc'); Check '--errorlang EN-US 英文报错' ($r.Out -match 'error') $r.Out.Trim()
$r = Inv @('--errorlang=EN-US', 'bad.esc');    Check '--errorlang=EN-US 等号形式' ($r.Out -match 'error') $r.Out.Trim()
$r = Inv @('--errorlang', 'XX', 'bad.esc');    Check '--errorlang 非法值 rc=2' ($r.Rc -eq 2 -and $r.Out -match 'ZH-CN') $r.Out.Trim()

# ---------- 错误策略 ----------
$r = Inv @('--stop-on-error', 'multi.esc');      Check '--stop-on-error 首个错就停' ($r.Rc -ne 0) $r.Out.Trim()
$r = Inv @('--continue-on-error', 'multi.esc');  Check '--continue-on-error 攒到底' ($r.Rc -ne 0) $r.Out.Trim()

# ---------- --pack / --bc ----------
$r = Inv @('--pack', 'good.esc', 'packed.exe')
$packed = Join-Path $Work 'packed.exe'
if ($PSEdition -eq 'Desktop' -or $IsWindows) { $packedPath = $packed } else { $packedPath = $packed }
Check '--pack 生成 exe' (Test-Path $packed) $r.Out.Trim()
if (Test-Path $packed) {
    $o = (& $packed 2>&1 | Out-String)
    Check '--pack 出的 exe 能跑' ($o -match '3') $o.Trim()
}
$r = Inv @('--bc', 'good.esc', 'good.escb')
Check '--bc 生成字节码' (Test-Path (Join-Path $Work 'good.escb')) $r.Out.Trim()
$o = (& $Esc (Join-Path $Work 'good.escb') 2>&1 | Out-String)
Check '--bc 出的字节码能跑' ($o -match '3') $o.Trim()

# ---------- 包管理参数校验 ----------
$r = Inv @('--add');  Check '--add 缺参数给用法 rc=2' ($r.Rc -eq 2 -and $r.Out -match '用法') $r.Out.Trim()
$r = Inv @('--pkg');  Check '--pkg 缺参数给用法 rc=2' ($r.Rc -eq 2 -and $r.Out -match '用法') $r.Out.Trim()

# ---------- 交互模式 ----------
$o = ("print(1 + 1)`nexit`n" | & $Esc 2>&1 | Out-String)
Check '交互模式 piped 输入' ($o -match '2') $o.Trim()

Set-Location $Repo
Write-Host ("CLI 冒烟：失败 {0} 项" -f $script:bad)
if ($script:bad -gt 0) { exit 1 }
exit 0
