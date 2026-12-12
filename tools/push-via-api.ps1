# 用 GitHub REST API 推 master / tag / Release —— 本机 git 走 HTTPS 到 github.com 经常连不上，
# git push / git fetch 会卡死或超时，这个脚本绕开 git 传输层：只把「树的差异」当 blob 上传，再用 API 提交。
#
#   .\tools\push-via-api.ps1 -Version 0.45.0                 推 master + tag + Release + 默认资产
#   .\tools\push-via-api.ps1 -Version 0.46.0 -DryRun         只打印要做什么，不改远端
#   .\tools\push-via-api.ps1 -Version 0.46.0 -NoRelease      只推 master 和 tag（Release 已存在或不想动）
#   .\tools\push-via-api.ps1 -Version 0.46.0 -NotesFile .\notes.md    Release 正文用这个文件
#   .\tools\push-via-api.ps1 -Version 0.46.0 -Assets dist\esc-0.46.0-win64.zip,dist\install-EasyScript.msi
#
# 已推送的 commit 会被压成远端新 sha（父是远端 master），历史内容逐字节一致；
# 连续多个本地 commit 会按顺序逐个推（先 -Base 指定起点，默认本地 origin/master）。
#
# 前提：本机 git credential 里存着 github.com 的 token（`git credential fill` 能取到 password）。

param(
    [Parameter(Mandatory = $true)][string]$Version,
    [string]$Base = '',
    [switch]$NoRelease,
    [switch]$NoTag,
    [string]$Notes = '',
    [string]$NotesFile = '',
    [string[]]$Assets = @(),
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root
if (-not $env:PATH.Contains('git\cmd')) {
    $g = 'E:\tools\git\cmd'
    if (Test-Path (Join-Path $g 'git.exe')) { $env:PATH = "$g;C:\Windows\System32;C:\Windows;" + $env:PATH }
}

function Say($m) { Write-Host $m }
function Api($method, $uri, $body) {
    $p = @{ Headers = $H; Method = $method; Uri = $uri }
    if ($body) { $p.Body = ($body | ConvertTo-Json -Depth 8); $p.ContentType = 'application/json' }
    return Invoke-RestMethod @p
}

# ---------- token ----------
$cred = ("protocol=https`nhost=github.com`n`n" | & git credential fill)
$passLine = (([string]($cred | Out-String)) -split "`r?`n" | Where-Object { $_ -match '^password=' } | Select-Object -First 1)
if (-not $passLine) { throw 'git credential 里没有 github.com 的 password（先 git push 一次或 git credential approve）' }
$tok = $passLine.Substring(9)
$H = @{ Authorization = "token $tok"; 'User-Agent' = 'esc-rel'; Accept = 'application/vnd.github+json' }

$remote = (& git remote get-url origin 2>$null)
if ($remote -notmatch 'github\.com[:/]([^/]+)/([^/]+?)(?:\.git)?/?$') { throw "origin 不是 GitHub 仓库：$remote" }
$owner, $repo = $Matches[1], $Matches[2]
$api = "https://api.github.com/repos/$owner/$repo"
$tag = "v$Version"
Say "== $owner/$repo  $tag =="

# ---------- 要推哪些 commit ----------
$head = (& git rev-parse HEAD).Trim()
$shas = @()
if ($Base) {
    & git cat-file -t $Base *> $null
    if ($LASTEXITCODE -ne 0) { throw "起点 $Base 不在本地仓库里（先 fetch，或者手动给一个本地 sha）" }
    $shas = @(& git rev-list --reverse "$Base..$head")
} else {
    $om = (& git rev-parse --verify -q origin/master 2>$null)
    if ($om) { $shas = @(& git rev-list --reverse "$($om.Trim())..$head") }
}
$shas = @($shas | Where-Object { $_ })
if ($shas.Count -eq 0) { $shas = @($head) }
Say ("待推 commit " + $shas.Count + " 个：" + (($shas | ForEach-Object { $_.Substring(0,8) }) -join ', '))
if ($DryRun) { Say '[DryRun] 到此为止'; return }

# ---------- 逐个推（按树对比，父用远端当前 master）----------
function PushTree([string]$sha) {
    $ref = Api 'Get' "$api/git/refs/heads/master" $null
    $parentSha = $ref.object.sha
    $parent = Api 'Get' "$api/git/commits/$parentSha" $null
    $baseTree = $parent.tree.sha

    $remoteBlobs = @{}; $remoteMode = @{}
    $rt = Api 'Get' "$api/git/trees/$baseTree`?recursive=1" $null
    foreach ($e in $rt.tree) { if ($e.type -eq 'blob') { $remoteBlobs[$e.path] = $e.sha; $remoteMode[$e.path] = $e.mode } }

    $localBlobs = @{}; $localMode = @{}
    foreach ($l in (& git -c core.quotepath=false ls-tree -r $sha)) {
        $m = [regex]::Match($l, '^(\d{6})\s+blob\s+([0-9a-f]{40})\s+(.*)$')
        if ($m.Success) { $localBlobs[$m.Groups[3].Value] = $m.Groups[2].Value; $localMode[$m.Groups[3].Value] = $m.Groups[1].Value }
    }

    $entries = @()
    foreach ($p in $localBlobs.Keys) {
        if ($remoteBlobs[$p] -eq $localBlobs[$p] -and $remoteMode[$p] -eq $localMode[$p]) { continue }
        $tmp = Join-Path $env:TEMP ('esc_' + [Math]::Abs($p.GetHashCode()) + '.bin')
        cmd /c "git cat-file blob $($localBlobs[$p]) > `"$tmp`""
        if ($LASTEXITCODE -ne 0) { throw "cat-file 失败: $p" }
        $b64 = [Convert]::ToBase64String([IO.File]::ReadAllBytes($tmp))
        $blob = Api 'Post' "$api/git/blobs" @{ content = $b64; encoding = 'base64' }
        $entries += @{ path = $p; mode = $localMode[$p]; type = 'blob'; sha = $blob.sha }
        Remove-Item $tmp -Force
    }
    foreach ($p in $remoteBlobs.Keys) {
        if (-not $localBlobs.ContainsKey($p)) { $entries += @{ path = $p; mode = '100644'; type = 'blob'; sha = $null } }
    }
    Say ("  " + $sha.Substring(0,8) + "：更新 " + $entries.Count + " 个文件")
    if ($entries.Count -eq 0) { Say ('  远端树已经跟 ' + $sha.Substring(0,8) + ' 一致，跳过'); return $parentSha }

    $tree = Api 'Post' "$api/git/trees" @{ base_tree = $baseTree; tree = $entries }
    $want = (& git rev-parse "${sha}^{tree}").Trim()
    if ($tree.sha -ne $want) { throw "远端拼出来的树和本地不一致（$sha）" }
    $msg = ((& git log -1 --format='%B' $sha) | Out-String).Trim() -replace "`r`n", "`n"
    $commit = Api 'Post' "$api/git/commits" @{ message = $msg; tree = $tree.sha; parents = @($parentSha) }
    Api 'Patch' "$api/git/refs/heads/master" @{ sha = $commit.sha; force = $false } | Out-Null
    Say ("  -> 远端 commit " + $commit.sha)
    return $commit.sha
}

$final = ''
foreach ($s in $shas) { $final = PushTree $s }
Say "master 已到 $final"

# ---------- tag ----------
if (-not $NoTag) {
    try {
        $old = Api 'Get' "$api/git/refs/tags/$tag" $null
        Say "tag $tag 已存在（指向 $($old.object.sha.Substring(0,8))），不覆盖"
    } catch {
        $r = Api 'Post' "$api/git/refs" @{ ref = "refs/tags/$tag"; sha = $final }
        Say "tag $tag 已建"
    }
}

# ---------- Release ----------
if ($NoRelease) { Say '跳过 Release（-NoRelease）'; return }

$relBody = $Notes
if (-not $relBody -and $NotesFile) { $relBody = [IO.File]::ReadAllText((Resolve-Path $NotesFile).Path) }
if (-not $relBody) {
    # 从 CHANGELOG 里截这个版本那一段（## 0.x.y 到下一条 ## 之前）
    $cl = [IO.File]::ReadAllText((Join-Path $root 'CHANGELOG.md'))
    $lines = $cl -split "`r?`n"
    $start = -1
    for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -match "^## $([regex]::Escape($Version))") { $start = $i; break } }
    if ($start -ge 0) {
        $buf = @()
        for ($i = $start + 1; $i -lt $lines.Count; $i++) {
            if ($lines[$i] -match '^## ') { break }
            $buf += $lines[$i]
        }
        $relBody = (($buf -join "`n").Trim() + "`n`n详细条目见 [CHANGELOG.md](https://github.com/$owner/$repo/blob/master/CHANGELOG.md)。")
    }
    if (-not $relBody) { $relBody = "EasyScript $Version" }
}

$relId = $null
try {
    $exists = Api 'Get' "$api/releases/tags/$tag" $null
    $relId = $exists.id
    Say "Release $tag 已存在（id $relId），只补资产"
} catch {
    $rel = Api 'Post' "$api/releases" @{ tag_name = $tag; name = $tag; body = $relBody; draft = $false; prerelease = $false }
    $relId = $rel.id
    Say "Release $tag 已建（id $relId）"
}

# ---------- 资产 ----------
if (-not $Assets -or $Assets.Count -eq 0) {
    $vsix = Get-ChildItem (Join-Path $root 'installer\stage') -Filter 'esc-*.vsix' -ErrorAction SilentlyContinue |
            Sort-Object Name | Select-Object -Last 1
    $Assets = @(
        "dist\esc-$Version-win64.zip",
        'dist\install-EasyScript.msi',
        'dist\EasyScript-setup.exe'
    )
    if ($vsix) { $Assets += $vsix.FullName }
}
$upH = @{ Authorization = "token $tok"; 'User-Agent' = 'esc-rel'; Accept = 'application/vnd.github+json' }
foreach ($a in $Assets) {
    $full = (Resolve-Path $a).Path
    $name = Split-Path -Leaf $full
    Say ("  上传 " + $name + "（" + (Get-Item $full).Length + " 字节）")
    $q = "https://uploads.github.com/repos/$owner/$repo/releases/$relId/assets?name=$name"
    $up = Invoke-RestMethod -Headers $upH -Method Post -Uri $q -InFile $full -ContentType 'application/octet-stream' -TimeoutSec 900
    Say ("  -> " + $up.name + " " + $up.size)
}

$view = Api 'Get' "$api/releases/latest" $null
Say ("latest = " + $view.tag_name + " / 资产 " + $view.assets.Count)
foreach ($x in $view.assets) { Say ("  " + $x.name + "  " + $x.size) }
