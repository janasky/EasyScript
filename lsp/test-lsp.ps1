# LSP 冒烟测试：不搞交互，一次性把所有消息按 LSP 格式喂进去，再逐个解析输出。
# 这样既不受 PowerShell 管道/编码坑影响，也方便 CI 照着写。
param([string]$Esc = '')

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Repo = Split-Path -Parent $Root
if (-not $Esc) { $Esc = Join-Path $Repo 'esc\esc.exe' }
if (-not (Test-Path $Esc)) { Write-Host "[x] 没有 $Esc"; exit 1 }

function J([string]$s) {
    return ($s -replace '\\', '\\\\') -replace '"', '\"'
}

$doc = "func add(int a, int b) -> int { return a + b }`nint x = 1`nclass P { int v = 0 }`nprint(x)`n"
$arr = "array arr = {}`narr.`n"
$bad = "int y = = 1`n"

$m = @()
$m += '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"processId":null,"capabilities":{}}}'
$m += '{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///t.esc","languageId":"esc","version":1,"text":"' + (J $doc) + '"}}}'
$m += '{"jsonrpc":"2.0","id":2,"method":"textDocument/completion","params":{"textDocument":{"uri":"file:///t.esc"},"position":{"line":3,"character":0}}}'
$m += '{"jsonrpc":"2.0","id":3,"method":"textDocument/hover","params":{"textDocument":{"uri":"file:///t.esc"},"position":{"line":0,"character":7}}}'
$m += '{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///a.esc","languageId":"esc","version":1,"text":"' + (J $arr) + '"}}}'
$m += '{"jsonrpc":"2.0","id":5,"method":"textDocument/completion","params":{"textDocument":{"uri":"file:///a.esc"},"position":{"line":1,"character":4}}}'
$m += '{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///bad.esc","languageId":"esc","version":1,"text":"' + (J $bad) + '"}}}'
$m += '{"jsonrpc":"2.0","id":9,"method":"shutdown","params":null}'
$m += '{"jsonrpc":"2.0","method":"exit","params":null}'

$payload = ''
foreach ($x in $m) {
    $n = [Text.Encoding]::UTF8.GetByteCount($x)
    $payload += "Content-Length: $n`r`n`r`n$x"
}

$out = ($payload | & $Esc --lsp 2>&1 | Out-String)
$bodies = @(($out -split "`n") | ForEach-Object { $_.Trim() } | Where-Object { $_.StartsWith('{"jsonrpc"') })

$fail = 0
function Check([string]$name, [bool]$ok, [string]$extra = '') {
    if ($ok) { Write-Host "  ok   $name" } else { Write-Host "  FAIL $name  $extra"; $script:fail++ }
}

Check '回了 8 条消息' ($bodies.Count -ge 8) "实际 $($bodies.Count)"
Check 'initialize 回 capabilities' (($bodies | Where-Object { $_ -match '"id":1' }) -match '"completionProvider"')
Check 'didOpen 后发 publishDiagnostics' ([bool]($bodies | Where-Object { $_ -match 'publishDiagnostics' }))
Check '补全里有 func add' (($bodies | Where-Object { $_ -match '"id":2' }) -match '"label":"add"')
Check '补全里有 builtin abs' (($bodies | Where-Object { $_ -match '"id":2' }) -match '"label":"abs"')
Check '补全里有关键字 func' (($bodies | Where-Object { $_ -match '"id":2' }) -match '"label":"func"')
Check 'arr. 之后给 push' (($bodies | Where-Object { $_ -match '"id":5' }) -match '"label":"push"')
Check 'hover 认出 func add' (($bodies | Where-Object { $_ -match '"id":3' }) -match 'func add')
Check '错误文件报出诊断' ([bool]($bodies | Where-Object { $_ -match '"severity":1' }))
Check 'shutdown 回 null' (($bodies | Where-Object { $_ -match '"id":9' }) -match 'null')

Write-Host "LSP 冒烟：失败 $fail 项"
if ($fail -gt 0) { exit 1 }
exit 0
