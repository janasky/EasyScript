# 把 vscode-esc 目录打成 esc-<版本>.vsix（vsix 本质就是 zip）；版本号取自 package.json
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$pkgDir = Join-Path $here '_pkg'
# 用 UTF-8 明确读：Windows PowerShell 的 Get-Content 默认按 ANSI 解码，中文 description 会变乱码、JSON 解析直接失败
$ver = ([System.IO.File]::ReadAllText((Join-Path $here 'package.json'), [System.Text.Encoding]::UTF8) | ConvertFrom-Json).version
$outFile = Join-Path $here ('esc-' + $ver + '.vsix')

if (Test-Path $pkgDir) { Remove-Item $pkgDir -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $pkgDir 'extension\syntaxes') | Out-Null
New-Item -ItemType Directory -Path (Join-Path $pkgDir 'extension\snippets') | Out-Null
New-Item -ItemType Directory -Path (Join-Path $pkgDir 'extension\icons') | Out-Null

Copy-Item (Join-Path $here 'package.json') (Join-Path $pkgDir 'extension\package.json')
Copy-Item (Join-Path $here 'extension.js') (Join-Path $pkgDir 'extension\extension.js')
Copy-Item (Join-Path $here 'language-configuration.json') (Join-Path $pkgDir 'extension\language-configuration.json')
Copy-Item (Join-Path $here 'README.md') (Join-Path $pkgDir 'extension\README.md')
Copy-Item (Join-Path $here 'syntaxes\esc.tmLanguage.json') (Join-Path $pkgDir 'extension\syntaxes\esc.tmLanguage.json')
Copy-Item (Join-Path $here 'snippets\esc.json') (Join-Path $pkgDir 'extension\snippets\esc.json')
if (Test-Path (Join-Path $here 'icons')) {
  Copy-Item (Join-Path $here 'icons\*') (Join-Path $pkgDir 'extension\icons') -Recurse
}

$utf8 = New-Object System.Text.UTF8Encoding($false)

$manifest = @'
<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011" xmlns:d="http://schemas.microsoft.com/developer/vsx-schema-design/2011">
  <Metadata>
    <Identity Language="en-US" Id="esc-language" Version="__VER__" Publisher="easyscript" />
    <DisplayName>EasyScript</DisplayName>
    <Description xml:space="preserve">EasyScript (esc) syntax highlighting and snippets</Description>
    <Categories>Programming Languages</Categories>
    <GalleryFlags>Public</GalleryFlags>
  </Metadata>
  <Installation>
    <InstallationTarget Id="Microsoft.VisualStudio.Code" />
  </Installation>
  <Dependencies />
  <Assets>
    <Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true" />
  </Assets>
</PackageManifest>
'@
[System.IO.File]::WriteAllText((Join-Path $pkgDir 'extension.vsixmanifest'), $manifest.Replace('__VER__', $ver), $utf8)

$contentTypes = @'
<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension=".json" ContentType="application/json" />
  <Default Extension=".js" ContentType="application/javascript" />
  <Default Extension=".md" ContentType="text/markdown" />
  <Default Extension=".svg" ContentType="image/svg+xml" />
  <Default Extension=".vsixmanifest" ContentType="text/xml" />
  <Default Extension=".xml" ContentType="text/xml" />
</Types>
'@
[System.IO.File]::WriteAllText((Join-Path $pkgDir '[Content_Types].xml'), $contentTypes, $utf8)

if (Test-Path $outFile) { Remove-Item $outFile -Force }
Add-Type -AssemblyName System.IO.Compression.FileSystem
# 先打成 .zip 再改名：Compress-Archive 只认 .zip，且 pwsh/.NET 里条目分隔符是正斜杠（vsix 要求）
$zipTmp = Join-Path $here '_tmp.zip'
if (Test-Path $zipTmp) { Remove-Item $zipTmp -Force }
Compress-Archive -Path (Join-Path $pkgDir '*') -DestinationPath $zipTmp -Force
Move-Item $zipTmp $outFile -Force
Remove-Item $pkgDir -Recurse -Force

Write-Host ('ok: ' + $outFile)
Write-Host ('size: ' + (Get-Item $outFile).Length + ' bytes')
