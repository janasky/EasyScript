# 把 esc/src/*.cpp 合并回单文件（zip 里的 esc.cpp、`esc --build` 编的那份都用它）。
#
#   .\tools\merge-esc.ps1                    输出 dist\esc-merged.cpp
#   .\tools\merge-esc.ps1 -Out esc\esc_all.cpp
#   .\tools\merge-esc.ps1 -Check             只校验：合并两次字节一致、行数对得上
#
# unity build 入口 esc/esc.cpp 里的 include 顺序必须和下面 $parts 一致。
[CmdletBinding()]
param(
    [string]$Out = '',
    [switch]$Check
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$srcDir = Join-Path $root 'esc\src'
$entry = Join-Path $root 'esc\esc.cpp'

$parts = @('00_base.cpp', '10_value.cpp', '20_lexer.cpp', '30_parser.cpp', '40_runtime.cpp', '50_cli.cpp')
foreach ($p in $parts) {
    if (-not (Test-Path (Join-Path $srcDir $p))) { throw "缺分片 $p（esc/src 下应该有六个）" }
}

# 入口里的 include 顺序要和 $parts 对得上，否则合并出来的东西和本地编的不是一份
$entryText = [IO.File]::ReadAllText($entry)
foreach ($p in $parts) {
    if ($entryText -notmatch ('src/' + [regex]::Escape($p))) { throw "esc/esc.cpp 没有 include src/$p" }
}

$sw = [Diagnostics.Stopwatch]::StartNew()

$merge = {
    $sb = New-Object System.Text.StringBuilder
    foreach ($p in $parts) {
        [void]$sb.Append([IO.File]::ReadAllText((Join-Path $srcDir $p)))
    }
    $sb.ToString()
}
$text = & $merge

if ($Check) {
    $again = & $merge
    if ($text -cne $again) { throw '同一份分片合并两次结果不一致' }
    $lineCount = ($text -split "`n").Count
    if ($text.EndsWith("`n")) { $lineCount-- }
    # 合并结果的行数必须等于所有分片行数之和（按「末尾换行不算多一行」算）
    $sumOfParts = 0
    foreach ($p in $parts) {
        $pt = [IO.File]::ReadAllText((Join-Path $srcDir $p))
        $c = ($pt -split "`n").Count
        if ($pt.EndsWith("`n")) { $c-- }
        $sumOfParts += $c
    }
    if ($lineCount -ne $sumOfParts) { throw "合并行数 $lineCount 与分片行数之和 $sumOfParts 不一致" }
    Write-Host ("[merge] ok：$($parts.Count) 个分片，$lineCount 行，$([Math]::Round($text.Length/1024)) KB")
    exit 0
}

if (-not $Out) {
    $dist = Join-Path $root 'dist'
    if (-not (Test-Path $dist)) { New-Item -ItemType Directory -Path $dist | Out-Null }
    $Out = Join-Path $dist 'esc-merged.cpp'
}
$Out = if ([IO.Path]::IsPathRooted($Out)) { $Out } else { Join-Path $root $Out }
$dirOfOut = Split-Path -Parent $Out
if (-not (Test-Path $dirOfOut)) { New-Item -ItemType Directory -Path $dirOfOut | Out-Null }

[IO.File]::WriteAllText($Out, $text, (New-Object System.Text.UTF8Encoding($false)))
$sw.Stop()
Write-Host ("[merge] " + $Out + "  " + [Math]::Round($text.Length / 1024) + " KB  " + $sw.ElapsedMilliseconds + " ms")
