$ErrorActionPreference = 'Stop'
$root = 'E:\code\lang\EasyScript'
# 源码拆成 esc\src\ 分片后 ESC_VERSION 在 40_runtime.cpp；没有分片就退回单文件
$verSrc = Join-Path $root 'esc\src\40_runtime.cpp'
if (-not (Test-Path $verSrc)) { $verSrc = Join-Path $root 'esc\esc.cpp' }
$ver = (Select-String -Path $verSrc -Pattern 'ESC_VERSION = "([0-9.]+)"').Matches[0].Groups[1].Value
$stage = Join-Path $root 'installer\stage'
$out = Join-Path $root 'dist\install-EasyScript.msi'
$enc = [System.Text.UTF8Encoding]::new($false)

if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stage | Out-Null
Copy-Item (Join-Path $root 'esc\esc.exe') (Join-Path $stage 'esc.exe')
Copy-Item (Join-Path $root 'lib') (Join-Path $stage 'lib') -Recurse
if (Test-Path (Join-Path $root 'examples')) { Copy-Item (Join-Path $root 'examples') (Join-Path $stage 'examples') -Recurse }
foreach ($f in 'README.md', 'CHANGELOG.md') { if (Test-Path (Join-Path $root $f)) { Copy-Item (Join-Path $root $f) $stage } }
$vsix = Get-ChildItem (Join-Path $root 'vscode-esc\esc-*.vsix') -ErrorAction SilentlyContinue | Sort-Object { [version](((Split-Path $_.Name -Leaf) -replace '^esc-','') -replace '\.vsix$','') } -Descending | Select-Object -First 1
if ($vsix) { "嵌入的扩展: $($vsix.Name)" }
if ($vsix) { Copy-Item $vsix.FullName $stage }

$groups = @{}
foreach ($f in (Get-ChildItem $stage -Recurse -File)) {
  $rel = $f.FullName.Substring($stage.Length + 1) -replace '\\', '/'
  $dir = if ($rel -match '/') { Split-Path $rel -Parent } else { '' }
  $key = if ($dir) { ($dir -replace '/', '_') } else { 'ROOT' }
  $id = 'f_' + ($rel -replace '[^A-Za-z0-9]', '_')
  if (-not $groups.ContainsKey($key)) { $groups[$key] = @() }
  $groups[$key] += [pscustomobject]@{ rel = $rel; id = $id }
}

# ---- 目录树 ----
$dirXml = @'
    <StandardDirectory Id="LocalAppDataFolder">
      <Directory Id="INSTALLDIR" Name="EasyScript">
'@ + "`r`n"
foreach ($d in ($groups.Keys | Where-Object { $_ -ne 'ROOT' } | Sort-Object)) {
  $leaf = Split-Path ($d -replace '_', '/') -Leaf
  $dirXml += '        <Directory Id="dir_' + ($d -replace '[^A-Za-z0-9]', '_') + '" Name="' + $leaf + '" />' + "`r`n"
}
$dirXml += @'
      </Directory>
    </StandardDirectory>
'@ + "`r`n"

# ---- 组件（每个文件一个，GUID 按路径定死，重装/升级稳定）----
function GuidFor([string]$s) {
  $md5 = [System.Security.Cryptography.MD5]::Create()
  $b = $md5.ComputeHash([System.Text.Encoding]::UTF8.GetBytes('easyscript-installer|' + $s))
  return '{' + ([Guid]::new([byte[]]$b)).ToString().ToUpper() + '}'
}

$compXml = ''
foreach ($key in ($groups.Keys | Sort-Object)) {
  $dirId = if ($key -eq 'ROOT') { 'INSTALLDIR' } else { 'dir_' + ($key -replace '[^A-Za-z0-9]', '_') }
  foreach ($it in $groups[$key]) {
    $src = (Join-Path $stage $it.rel).Replace('&', '&amp;').Replace('<', '&lt;')
    $compXml += '    <Component Id="cmp_' + $it.id + '" Directory="' + $dirId + '" Guid="' + (GuidFor $it.rel) + '">' + "`r`n"
    $compXml += '      <File Id="' + $it.id + '" Source="' + $src + '" KeyPath="yes" />' + "`r`n"
    $compXml += '    </Component>' + "`r`n"
  }
}
$compXml += @'
    <Component Id="cmp_env" Directory="INSTALLDIR" Guid="*">
      <Environment Id="env_path" Name="PATH" Value="[INSTALLDIR]" Action="set" Part="last" Permanent="no" System="no" />
      <RegistryKey Root="HKCU" Key="Software\Classes\.esc">
        <RegistryValue Type="string" Value="EasyScript.esc" />
      </RegistryKey>
      <RegistryKey Root="HKCU" Key="Software\Classes\EasyScript.esc">
        <RegistryValue Type="string" Value="EasyScript 脚本" />
      </RegistryKey>
      <RegistryKey Root="HKCU" Key="Software\Classes\EasyScript.esc\DefaultIcon">
        <RegistryValue Type="string" Value="[INSTALLDIR]esc.exe,0" />
      </RegistryKey>
      <RegistryKey Root="HKCU" Key="Software\Classes\EasyScript.esc\shell\open\command">
        <RegistryValue Type="string" Value="&quot;[INSTALLDIR]esc.exe&quot; &quot;%1&quot;" />
      </RegistryKey>
    </Component>
'@ + "`r`n"

$wxs = @'
<?xml version="1.0" encoding="utf-8"?>
<Wix xmlns="http://wixtoolset.org/schemas/v4/wxs">
  <Package Name="EasyScript" Manufacturer="janasky" Version="__VER__"
           UpgradeCode="{6F1B2C7A-9C4D-4E3A-8B5F-2D7A6C1E9F34}" Scope="perUser" Compressed="yes">
    <SummaryInformation Description="EasyScript 解释器" />
    <Property Id="ALLUSERS" Value="2" />
    <Property Id="MSIINSTALLPERUSER" Value="1" />
    <Property Id="ARPCOMMENTS" Value="EasyScript 解释器、标准库与 VS Code 扩展" />
    <MajorUpgrade DowngradeErrorMessage="这台机器上已经装了更新的 EasyScript。" />
    <MediaTemplate EmbedCab="yes" CompressionLevel="high" />
    <Feature Id="Main" Title="EasyScript" Level="1">
      <ComponentGroupRef Id="AppFiles" />
    </Feature>
  </Package>
  <Fragment>
__DIRS__  </Fragment>
  <Fragment>
    <ComponentGroup Id="AppFiles" Directory="INSTALLDIR">
__COMPS__    </ComponentGroup>
  </Fragment>
</Wix>
'@
$wxs = $wxs.Replace('__VER__', $ver).Replace('__DIRS__', $dirXml).Replace('__COMPS__', $compXml)

$wxsPath = Join-Path $root 'installer\EasyScript.wxs'
[System.IO.File]::WriteAllText($wxsPath, $wxs, $enc)

$env:PATH = "$env:USERPROFILE\.dotnet\tools;" + $env:PATH
if (Test-Path $out) { Remove-Item $out -Force }
& wix build $wxsPath -arch x64 -o $out 2>&1 | Select-Object -Last 10
"wix=$LASTEXITCODE"
if (Test-Path $out) { "msi=" + (Get-Item $out).Length + " 字节" }
