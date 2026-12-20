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

# 0: func add...
# 1: int x = 1
# 2: print(x)          ← x 在 char 6/7
# 3: int z = add(1, 2) ← char 14 落在第二参数前
# 4: class P { int v = 0 }
$doc = "func add(int a, int b) -> int { return a + b }`nint x = 1`nprint(x)`nint z = add(1, 2)`nclass P { int v = 0 }`n"
$arr = "array arr = {}`narr.`n"
$bad = "int y = = 1`n"
$fmtSrc = "int  a=1`n"
# 折叠 / 类型提示专用：多行函数体 + var/:= 两种推断声明
$foldDoc = "func f() {`n    var a = 1`n    var b = `"hi`"`n    c := true`n    return a`n}`n"
# 库命名空间补全：文档放在 test/ 下，import "../lib/str.esc" 能找到 $Repo/lib/str.esc
$libDoc = "import `"../lib/str.esc`" as s`ns.`n"
$libUri = ([uri]((Join-Path $Repo 'test\_lspmod.esc'))).AbsoluteUri

$m = @()
$m += '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"processId":null,"capabilities":{}}}'
$m += '{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///t.esc","languageId":"esc","version":1,"text":"' + (J $doc) + '"}}}'
$m += '{"jsonrpc":"2.0","id":2,"method":"textDocument/completion","params":{"textDocument":{"uri":"file:///t.esc"},"position":{"line":3,"character":0}}}'
$m += '{"jsonrpc":"2.0","id":3,"method":"textDocument/hover","params":{"textDocument":{"uri":"file:///t.esc"},"position":{"line":0,"character":7}}}'
$m += '{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///a.esc","languageId":"esc","version":1,"text":"' + (J $arr) + '"}}}'
$m += '{"jsonrpc":"2.0","id":5,"method":"textDocument/completion","params":{"textDocument":{"uri":"file:///a.esc"},"position":{"line":1,"character":4}}}'
$m += '{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///bad.esc","languageId":"esc","version":1,"text":"' + (J $bad) + '"}}}'
$m += '{"jsonrpc":"2.0","id":4,"method":"textDocument/definition","params":{"textDocument":{"uri":"file:///t.esc"},"position":{"line":2,"character":7}}}'
$m += '{"jsonrpc":"2.0","id":6,"method":"textDocument/references","params":{"textDocument":{"uri":"file:///t.esc"},"position":{"line":1,"character":5},"context":{"includeDeclaration":true}}}'
$m += '{"jsonrpc":"2.0","id":7,"method":"textDocument/documentSymbol","params":{"textDocument":{"uri":"file:///t.esc"}}}'
$m += '{"jsonrpc":"2.0","id":8,"method":"textDocument/signatureHelp","params":{"textDocument":{"uri":"file:///t.esc"},"position":{"line":3,"character":14}}}'
$m += '{"jsonrpc":"2.0","id":10,"method":"textDocument/rename","params":{"textDocument":{"uri":"file:///t.esc"},"position":{"line":2,"character":7},"newName":"y"}}'
$m += '{"jsonrpc":"2.0","id":11,"method":"textDocument/prepareRename","params":{"textDocument":{"uri":"file:///t.esc"},"position":{"line":2,"character":7}}}'
$m += '{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///f.esc","languageId":"esc","version":1,"text":"' + (J $fmtSrc) + '"}}}'
$m += '{"jsonrpc":"2.0","id":12,"method":"textDocument/formatting","params":{"textDocument":{"uri":"file:///f.esc"},"options":{"tabSize":4,"insertSpaces":true}}}'
$m += '{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"' + $libUri + '","languageId":"esc","version":1,"text":"' + (J $libDoc) + '"}}}'
$m += '{"jsonrpc":"2.0","id":13,"method":"textDocument/completion","params":{"textDocument":{"uri":"' + $libUri + '"},"position":{"line":1,"character":2}}}'
$m += '{"jsonrpc":"2.0","id":14,"method":"textDocument/completion","params":{"textDocument":{"uri":"' + $libUri + '"},"position":{"line":1,"character":0}}}'
$m += '{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///fold.esc","languageId":"esc","version":1,"text":"' + (J $foldDoc) + '"}}}'
$m += '{"jsonrpc":"2.0","id":15,"method":"textDocument/foldingRange","params":{"textDocument":{"uri":"file:///fold.esc"}}}'
$m += '{"jsonrpc":"2.0","id":16,"method":"textDocument/semanticTokens/full","params":{"textDocument":{"uri":"file:///t.esc"}}}'
$m += '{"jsonrpc":"2.0","id":17,"method":"textDocument/inlayHint","params":{"textDocument":{"uri":"file:///fold.esc"},"range":{"start":{"line":0,"character":0},"end":{"line":9,"character":0}}}}'
$m += '{"jsonrpc":"2.0","id":18,"method":"textDocument/codeAction","params":{"textDocument":{"uri":"file:///t.esc"},"range":{"start":{"line":1,"character":0},"end":{"line":1,"character":5}},"context":{"diagnostics":[]}}}'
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
function ById([string]$id) { return ($bodies | Where-Object { $_ -match ('"id":' + $id + ',') }) }

Check '回了足够多的消息' ($bodies.Count -ge 13) "实际 $($bodies.Count)"
Check 'initialize 回 capabilities' ((ById 1) -match '"completionProvider"')
Check 'capabilities 带 definitionProvider' ((ById 1) -match '"definitionProvider":true')
Check 'capabilities 带 referencesProvider' ((ById 1) -match '"referencesProvider":true')
Check 'capabilities 带 documentSymbolProvider' ((ById 1) -match '"documentSymbolProvider":true')
Check 'capabilities 带 signatureHelpProvider' ((ById 1) -match '"signatureHelpProvider"')
Check 'capabilities 带 documentFormattingProvider' ((ById 1) -match '"documentFormattingProvider":true')
Check 'capabilities 带 renameProvider' ((ById 1) -match '"renameProvider"')
Check 'didOpen 后发 publishDiagnostics' ([bool]($bodies | Where-Object { $_ -match 'publishDiagnostics' }))
Check '补全里有 func add' ((ById 2) -match '"label":"add"')
Check '补全里有 builtin abs' ((ById 2) -match '"label":"abs"')
Check '补全里有关键字 func' ((ById 2) -match '"label":"func"')
Check 'arr. 之后给 push' ((ById 5) -match '"label":"push"')
Check 'hover 认出 func add' ((ById 3) -match 'func add')
Check '错误文件报出诊断' ([bool]($bodies | Where-Object { $_ -match '"severity":1' }))
Check 'definition 跳到 x 的声明（第 2 行）' ((ById 4) -match '"line":1')
Check 'references 给两处 x' ((ById 6) -match '"line":1' -and (ById 6) -match '"line":2')
Check 'documentSymbol 列出 add/x/P' ((ById 7) -match '"name":"add"' -and (ById 7) -match '"name":"x"' -and (ById 7) -match '"name":"P"')
Check 'signatureHelp 认出 add' ((ById 8) -match '"label":"add\(int a, int b\)"')
Check 'signatureHelp 第二参数' ((ById 8) -match '"activeParameter":1')
Check 'rename 给出两处替换' ((ById 10) -match '"changes"' -and (ById 10) -match '"newText":"y"')
Check 'prepareRename 回范围' ((ById 11) -match '"placeholder":"x"')
Check 'formatting 回编辑数组' ((ById 12) -match '"newText"')
Check '库名. 给出库里的 upper' ((ById 13) -match '"label":"upper"')
Check '库名. 给出库里的 trim' ((ById 13) -match '"label":"trim"')
Check '库名. 不带容器方法（push 不该出现）' (-not ((ById 13) -match '"label":"push"'))
Check '补全里有 import 名 s' ((ById 14) -match '"label":"s","kind":9')
Check 'capabilities 带 foldingRangeProvider' ((ById 1) -match '"foldingRangeProvider":true')
Check 'capabilities 带 codeActionProvider' ((ById 1) -match '"codeActionProvider":true')
Check 'capabilities 带 inlayHintProvider' ((ById 1) -match '"inlayHintProvider":true')
Check 'capabilities 带 semanticTokensProvider' ((ById 1) -match '"semanticTokensProvider"' -and (ById 1) -match '"tokenTypes"')
Check 'foldingRange 折出函数体' ((ById 15) -match '"startLine":0' -and (ById 15) -match '"kind":"region"')
Check 'semanticTokens 有数据' ((ById 16) -match '"data":\[0,0,4,0,0')
Check 'inlayHint 推出 int' ((ById 17) -match '"label":": int"')
Check 'inlayHint 推出 string' ((ById 17) -match '"label":": string"')
Check 'inlayHint 认出 := 的 bool' ((ById 17) -match '"label":": bool"')
Check 'codeAction 给注释和删除两条' ((ById 18) -match '注释掉' -and (ById 18) -match '删除')
Check 'shutdown 回 null' ((ById 9) -match 'null')

Write-Host "LSP 冒烟：失败 $fail 项"
if ($fail -gt 0) { exit 1 }
exit 0
