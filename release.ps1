# 一条命令发版：编译（可选）→ 回归 → 打 zip → git tag → push → 建 GitHub Release → 传资产
#
#   .\release.ps1                  用 esc.cpp 里的 ESC_VERSION 发当前版本
#   .\release.ps1 -Build           先重新编译 esc.exe 并跑全量回归，再发
#   .\release.ps1 -Notes "手写正文"  Release 正文不用 CHANGELOG，改成这段
#   .\release.ps1 -Force           同名资产已存在就删掉重传（默认跳过）
#   .\release.ps1 -NoPush          只打 zip 和 tag，不推远端
#   .\release.ps1 -DryRun          只打印计划，什么都不改
#
# 前提：origin 指向 GitHub 仓库、本机已用 Git Credential Manager 登录过（git push 能直接过）。

[CmdletBinding()]
param(
    [switch]$Build,
    [string]$Notes = '',
    [switch]$Force,
    [switch]$NoPush,
    [switch]$DryRun,
    [switch]$SkipDirty      # 工作区里有你自己的临时改动（示例脚本之类）也照样发
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root

function Say($msg) { Write-Host $msg }
$script:stepNo = 0
function Step($msg) {
    $script:stepNo++
    Write-Host ''
    Write-Host "[$script:stepNo] $msg" -ForegroundColor Cyan
}

# GitHub 的 HTTPS 在国内经常抖动：TCP 能连但吞吐极低、偶发 reset。
# 强制 HTTP/1.1 + 不因低速判失败 + 失败重试，比裸 git push 稳得多。
function Push-WithRetry([string]$ref, [int]$times = 5) {
    $a = @('-c', 'http.version=HTTP/1.1', '-c', 'http.lowSpeedLimit=0', '-c', 'http.lowSpeedTime=99999', 'push', 'origin', $ref)
    for ($i = 1; $i -le $times; $i++) {
        $out = git @a 2>&1
        if ($LASTEXITCODE -eq 0) {
            $out | Select-Object -Last 2 | ForEach-Object { Say $_ }
            return
        }
        Say ("  第 $i/$times 次失败：" + ($out | Select-Object -Last 1))
        if ($i -lt $times) { Say '  5 秒后重试'; Start-Sleep -Seconds 5 }
    }
    throw "git push origin $ref 连续失败（网络问题），稍后重跑脚本即可（本地提交和 tag 都在）"
}

# ---------------- 1. 版本号 ----------------
# 源码拆成了 esc\src\ 下的分片，ESC_VERSION 在 40_runtime.cpp 里；先找分片，找不到再退回单文件
$verSrc = Join-Path $root 'esc\src\40_runtime.cpp'
if (-not (Test-Path $verSrc)) { $verSrc = Join-Path $root 'esc\esc.cpp' }
$m = [regex]::Match([System.IO.File]::ReadAllText($verSrc), 'ESC_VERSION\s*=\s*"([^"]+)"')
if (-not $m.Success) { throw "找不到 ESC_VERSION（esc\src\40_runtime.cpp 与 esc\esc.cpp 都没有）" }
$ver = $m.Groups[1].Value
$tag = "v$ver"
$zipName = "esc-$ver-win64.zip"
$zipPath = Join-Path $root "dist\$zipName"

Step "版本 $ver（tag $tag）"

# 便宜构建（-O1）的 esc.exe 会把自己标成 "(dev-fast)"，绝不能发给用户
$escExeChk = Join-Path $root 'esc\esc.exe'
if (Test-Path $escExeChk) {
    $verOut = (& $escExeChk -v 2>&1) -join ''
    if ($verOut -match 'dev-fast') {
        throw "esc\esc.exe 是 -Fast 构建（$verOut），发版前请先跑 .\build.ps1 -Release"
    }
}

# ---------------- 2. 仓库信息 ----------------
$remote = ''
try { $remote = (git remote get-url origin 2>$null).Trim() } catch { }
if (-not $remote) { throw "没有 origin 远程仓库，先 git remote add origin <url>" }
if ($remote -notmatch 'github\.com[:/]([^/]+)/([^/]+?)(?:\.git)?/?$') { throw "origin 不是 GitHub 仓库：$remote" }
$owner = $Matches[1]
$repo = $Matches[2]
Say "仓库 $owner/$repo"

# ---------------- 3. 编译 + 回归 ----------------
if ($Build) {
    Step '编译 esc.exe'
    if (Test-Path 'D:\Program Files\mingw64\bin\g++.exe') {
        $env:PATH = 'D:\Program Files\mingw64\bin;C:\Windows\System32;C:\Windows;' + $env:PATH
    }
    Get-Process esc_new, esc -ErrorAction SilentlyContinue | Stop-Process -Force
    Push-Location (Join-Path $root 'esc')
    try {
        if ((Test-Path 'esc.rc') -and (Test-Path 'esc.ico')) {
            & windres esc.rc -O coff -o esc.res.o
            if ($LASTEXITCODE -ne 0) { throw 'windres 失败' }
        }
        $gargs = @('esc.cpp')
        if (Test-Path 'esc.res.o') { $gargs += 'esc.res.o' }
        # 先编到 esc_new.exe，成了才替换 esc.exe，编译失败不会把旧 exe 弄坏
        # -s：去掉符号表，exe 从 ~4.6MB 降到 ~2.6MB（--pack 产物同比例变小）
        $gargs += @('-o', 'esc_new.exe', '-std=c++17', '-O2', '-s', '-static', '-static-libgcc', '-static-libstdc++', '-Wl,--stack,33554432', '-lgdi32', '-luser32', '-lws2_32')
        & g++ @gargs
        if ($LASTEXITCODE -ne 0) { throw 'g++ 编译失败（esc.exe 保持原样）' }
        Get-Process esc -ErrorAction SilentlyContinue | Stop-Process -Force
        Copy-Item 'esc_new.exe' 'esc.exe' -Force
        Remove-Item 'esc_new.exe' -Force
        Say ("编译成功：" + (Get-Item 'esc.exe').Length + " 字节")
    } finally { Pop-Location }

    Step '全量回归'
    & (Join-Path $root 'run_all.ps1')
    if ($LASTEXITCODE -ne 0) { throw '有用例没通过，先修再发' }
}

# ---------------- 4. 工作区必须干净 ----------------
Step '检查工作区'
# 只看已被 git 跟踪的文件：别人临时丢进来的未跟踪文件不该挡发布
$dirty = git status --porcelain --untracked-files=no
if ($dirty) {
    Say '有未提交的改动：'
    $dirty | Select-Object -First 10 | ForEach-Object { Say "  $_" }
    if ($DryRun) {
        Say '（DryRun：继续只打印计划）'
    } elseif ($SkipDirty) {
        Say '（-SkipDirty：照常发，改动不进包）'
    } else {
        throw '先 commit 再发版（git add -A; git commit -m "..."），或者加 -SkipDirty 跳过这项检查'
    }
} else { Say '干净' }

# ---------------- 5. 打 zip ----------------
Step "打 $zipName"
$dist = Join-Path $root 'dist'
if (-not (Test-Path $dist)) { New-Item -ItemType Directory -Path $dist | Out-Null }
$stage = Join-Path $dist '_stage'
if (Test-Path $zipPath) { Remove-Item $zipPath -Force }

if (-not $DryRun) {
    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
    New-Item -ItemType Directory -Path $stage | Out-Null
    Copy-Item '.\esc\esc.exe' (Join-Path $stage 'esc.exe')
    Copy-Item '.\README.md' $stage
    if (Test-Path '.\CHANGELOG.md') { Copy-Item '.\CHANGELOG.md' $stage }
    # 许可与英文入口要随包分发（MIT 要求随副本带许可文本）
    if (Test-Path '.\LICENSE') { Copy-Item '.\LICENSE' $stage }
    if (Test-Path '.\README.en.md') { Copy-Item '.\README.en.md' $stage }
    # 基准脚本跟着走：下载下来就能 `esc bench\bench.esc` 复现性能数字
    if (Test-Path '.\bench') { Copy-Item '.\bench' (Join-Path $stage 'bench') -Recurse }
    if (Test-Path '.\lib') { Copy-Item '.\lib' $stage -Recurse }
    if (Test-Path '.\examples') { Copy-Item '.\examples' (Join-Path $stage 'examples') -Recurse }
    # code\ 是本地实验脚本目录（不进 git），不打进包里
    # esc --build 要拿它现编 exe，没这个文件打包功能对下载用户就是废的。
    # esc\esc.cpp 现在只是 unity build 入口，包里要给合并好的单文件版本。
    if (Test-Path '.\tools\merge-esc.ps1') {
        & (Join-Path $root 'tools\merge-esc.ps1') -Out (Join-Path $stage 'esc.cpp') | Out-Null
        Say ('esc.cpp 由 ' + (Get-ChildItem '.\esc\src\*.cpp').Count + ' 个分片合并而来')
    } elseif (Test-Path '.\esc\esc.cpp') { Copy-Item '.\esc\esc.cpp' $stage }
    if (Test-Path '.\esc\esc.res.o') { Copy-Item '.\esc\esc.res.o' $stage }
    if (Test-Path '.\esc\BUILD.md') { Copy-Item '.\esc\BUILD.md' $stage }
    # 扩展也塞进 zip：解压就能 code --install-extension，不用另去 Release 找附件
    $vsixInZip = Get-ChildItem '.\vscode-esc\esc-*.vsix' -ErrorAction SilentlyContinue |
        Sort-Object { [version]($_.BaseName -replace '^esc-', '') } | Select-Object -Last 1
    if ($vsixInZip) { Copy-Item $vsixInZip.FullName $stage; Say ("附带扩展 " + $vsixInZip.Name) }
    $zipArgs = @{ Path = (Join-Path $stage '*'); DestinationPath = $zipPath; Force = $true }
    Compress-Archive @zipArgs
    Remove-Item $stage -Recurse -Force
    Say ("打好：" + (Get-Item $zipPath).Length + " 字节")
} else { Say '（DryRun：跳过）' }

# ---------------- 6. tag ----------------
Step "tag $tag"
$hasTag = $false
# 注意：git 失败不会抛异常，只能看退出码；以前用 try/catch 判断，导致 $hasTag 永远为真，
# tag 从来没被创建，push 时报“网络问题”，排查半天。
git rev-parse -q --verify "refs/tags/$tag" *> $null
$hasTag = ($LASTEXITCODE -eq 0)
if ($hasTag) { Say "已存在，跳过" }
elseif ($DryRun) { Say "（DryRun：会创建注释 tag）" }
else {
    git tag -a $tag -m "EasyScript $ver"
    if ($LASTEXITCODE -ne 0) { throw 'git tag 失败' }
    Say '已创建'
}

# ---------------- 7. push ----------------
if ($NoPush) { Step '跳过推送（-NoPush）' }
else {
    Step '推送到 GitHub'
    if ($DryRun) { Say "（DryRun：git push origin HEAD; git push origin $tag）" }
    else {
        Push-WithRetry 'HEAD'
        Push-WithRetry $tag
    }
}

# ---------------- 8. Release + 资产 ----------------
Step 'GitHub Release'
if ($NoPush) {
    Say "已跳过（-NoPush）：zip 在 $zipPath，tag $tag 在本地，推上去后不带 -NoPush 再跑一次就会发 Release"
    return
}
if ($DryRun) {
    Say "（DryRun：POST /repos/$owner/$repo/releases，tag $tag，资产 $zipName）"
    Say '完成（什么都没改）'
    return
}

# 拿 GCM 里存的 github 凭据（只留在变量里，不打印）
$credOut = ("protocol=https`nhost=github.com`n`n" | git credential fill 2>$null)
$tok = ($credOut | Select-String -Pattern '^password=' | Select-Object -First 1) -replace '^password=', ''
if (-not $tok) { throw '取不到 GitHub 凭据：先在终端 git push 一次，让凭据管理器记住' }
$h = @{ Authorization = "token $tok"; 'User-Agent' = 'easyscript-release'; 'Accept' = 'application/vnd.github+json' }

# 正文：-Notes 优先，否则取 CHANGELOG 里本版本那一段
$bodyText = $Notes
if (-not $bodyText) {
    $clog = Join-Path $root 'CHANGELOG.md'
    if (Test-Path $clog) {
        $lines = [System.IO.File]::ReadAllText($clog) -split "`r?`n"
        $s = -1; $e = $lines.Count
        for ($k = 0; $k -lt $lines.Count; $k++) {
            if ($s -lt 0 -and $lines[$k] -match ('^##\s+' + [regex]::Escape($ver))) { $s = $k; continue }
            if ($s -ge 0 -and $lines[$k] -match '^## ') { $e = $k; break }
        }
        if ($s -ge 0) { $bodyText = (($lines[($s + 1)..($e - 1)]) -join "`n").Trim() }
    }
}
if (-not $bodyText) { $bodyText = "EasyScript $ver" }
$head = "对应解释器 ``esc.exe`` $ver。下载下方 Assets 里的 ``$zipName``（含 esc.exe + esc.cpp + lib/ + 示例 + README + CHANGELOG）。`n`n"
if ($bodyText -notmatch '下载下方 Assets') { $bodyText = $head + $bodyText }

$rel = $null
try {
    $rel = Invoke-RestMethod -Uri "https://api.github.com/repos/$owner/$repo/releases/tags/$tag" -Headers $h -TimeoutSec 30
    Say "已存在：$($rel.html_url)"
    $patch = @{ body = $bodyText } | ConvertTo-Json -Depth 3
    $rel = Invoke-RestMethod -Uri "https://api.github.com/repos/$owner/$repo/releases/$($rel.id)" -Method Patch -Headers $h -Body ([System.Text.Encoding]::UTF8.GetBytes($patch)) -ContentType 'application/json; charset=utf-8' -TimeoutSec 30
    Say '正文已更新'
} catch {
    $payload = @{ tag_name = $tag; name = "EasyScript $ver"; body = $bodyText; draft = $false; prerelease = $false } | ConvertTo-Json -Depth 3
    $rel = Invoke-RestMethod -Uri "https://api.github.com/repos/$owner/$repo/releases" -Method Post -Headers $h -Body ([System.Text.Encoding]::UTF8.GetBytes($payload)) -ContentType 'application/json; charset=utf-8' -TimeoutSec 60
    Say "已创建：$($rel.html_url)"
}

# 资产
$old = $rel.assets | Where-Object { $_.name -eq $zipName }
if ($old) {
    if ($Force) {
        Invoke-RestMethod -Uri "https://api.github.com/repos/$owner/$repo/releases/assets/$($old.id)" -Method Delete -Headers $h -TimeoutSec 30
        Say "删掉旧资产（-Force）"
        $old = $null
    } else { Say "资产 $zipName 已存在，跳过（要替换加 -Force）" }
}
if (-not $old) {
    $up = "https://uploads.github.com/repos/$owner/$repo/releases/$($rel.id)/assets?name=$zipName"
    $asset = Invoke-RestMethod -Uri $up -Method Post -Headers $h -InFile $zipPath -ContentType 'application/zip' -TimeoutSec 300
    Say "上传成功：$($asset.size) 字节"
}

# 扩展 vsix：和 zip 一起挂 Release，docs 站的 latest/download 才能直接下
$vsixAsset = Get-ChildItem '.\vscode-esc\esc-*.vsix' -ErrorAction SilentlyContinue |
    Sort-Object { [version]($_.BaseName -replace '^esc-', '') } | Select-Object -Last 1
if ($vsixAsset) {
    $oldV = $rel.assets | Where-Object { $_.name -eq $vsixAsset.Name }
    if ($oldV -and -not $Force) {
        Say "资产 $($vsixAsset.Name) 已存在，跳过（要替换加 -Force）"
    } else {
        if ($oldV) {
            Invoke-RestMethod -Uri "https://api.github.com/repos/$owner/$repo/releases/assets/$($oldV.id)" -Method Delete -Headers $h -TimeoutSec 30
            Say "删掉旧 vsix（-Force）"
        }
        $upV = "https://uploads.github.com/repos/$owner/$repo/releases/$($rel.id)/assets?name=$($vsixAsset.Name)"
        $aV = Invoke-RestMethod -Uri $upV -Method Post -Headers $h -InFile $vsixAsset.FullName -ContentType 'application/octet-stream' -TimeoutSec 300
        Say "上传扩展：$($vsixAsset.Name)（$($aV.size) 字节）"
    }
} else { Say '没找到 vsix，跳过扩展资产' }

# ---------------- 9. 结果 ----------------
Write-Host ''
Write-Host "发布完成：$($rel.html_url)" -ForegroundColor Green
Write-Host "下载直链：https://github.com/$owner/$repo/releases/download/$tag/$zipName"
