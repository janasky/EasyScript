# 生成 EasyScript-setup.exe：自写 Win32 引导器，内嵌 dist\install-EasyScript.msi
$ErrorActionPreference = 'Stop'
$root = 'E:\code\lang\EasyScript'
# 源码拆成 esc\src\ 分片后 ESC_VERSION 在 40_runtime.cpp；没有分片就退回单文件
$verSrc = Join-Path $root 'esc\src\40_runtime.cpp'
if (-not (Test-Path $verSrc)) { $verSrc = Join-Path $root 'esc\esc.cpp' }
$ver = (Select-String -Path $verSrc -Pattern 'ESC_VERSION = "([0-9.]+)"').Matches[0].Groups[1].Value
$msi = Join-Path $root 'dist\install-EasyScript.msi'
$out = Join-Path $root 'dist\EasyScript-setup.exe'
if (-not (Test-Path $msi)) { throw '先跑 gen-msi.ps1 生成 msi' }

$env:PATH = 'D:\Program Files\mingw64\bin;' + $env:PATH
$build = Join-Path $root 'installer\setup\build'
New-Item -ItemType Directory -Force -Path $build | Out-Null

# 1. 内嵌 msi 的汇编（incbin）
$msiSlash = $msi.Replace('\', '/')
$asm = @"
.section .rdata
.globl msi_blob_start
.globl msi_blob_end
msi_blob_start:
.incbin "$msiSlash"
msi_blob_end:
"@
[System.IO.File]::WriteAllText((Join-Path $build 'msi_blob.S'), $asm, [System.Text.UTF8Encoding]::new($false))

# 2. 资源脚本（图标 + manifest + 版本信息）
$v4 = ($ver -split '\.')
while ($v4.Count -lt 4) { $v4 += '0' }
$verComma = ($v4[0..3] -join ',')
$rc = @"
IDI_MAIN ICON "esc.ico"
1 24 "setup.manifest"

1 VERSIONINFO
FILEVERSION $verComma
PRODUCTVERSION $verComma
FILEOS 0x40004
FILETYPE 0x1
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "080404b0"
    BEGIN
      VALUE "CompanyName", "janasky"
      VALUE "FileDescription", "EasyScript 安装程序"
      VALUE "FileVersion", "$ver"
      VALUE "InternalName", "EasyScript-setup"
      VALUE "OriginalFilename", "EasyScript-setup.exe"
      VALUE "ProductName", "EasyScript"
      VALUE "ProductVersion", "$ver"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x804, 1200
  END
END
"@
[System.IO.File]::WriteAllText((Join-Path $build 'setup.rc'), $rc, [System.Text.UTF8Encoding]::new($false))

$manifest = @'
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <assemblyIdentity name="EasyScriptSetup" version="1.0.0.0" type="win32" processorArchitecture="amd64" />
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3">
    <security>
      <requestedPrivileges><requestedExecutionLevel level="asInvoker" uiAccess="false" /></requestedPrivileges>
    </security>
  </trustInfo>
  <asmv3:application xmlns:asmv3="urn:schemas-microsoft-com:asm.v3">
    <asmv3:windowsSettings>
      <dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true</dpiAware>
    </asmv3:windowsSettings>
  </asmv3:application>
</assembly>
'@
[System.IO.File]::WriteAllText((Join-Path $build 'setup.manifest'), $manifest, [System.Text.UTF8Encoding]::new($false))
Copy-Item (Join-Path $root 'esc\esc.ico') (Join-Path $build 'esc.ico') -Force
$verH = '#define ESC_VER L"' + $ver + '"' + "`r`n"
[System.IO.File]::WriteAllText((Join-Path $root 'installer\setup\esc_ver.h'), $verH, [System.Text.UTF8Encoding]::new($false))

# 3. 汇编 + 资源 + 链接
& as --64 -o (Join-Path $build 'msi_blob.o') (Join-Path $build 'msi_blob.S')
"as=$LASTEXITCODE"
Push-Location $build
& windres -i setup.rc -o setup.res.o
"windres=$LASTEXITCODE"
& g++ (Join-Path $root 'installer\setup\setup.cpp') msi_blob.o setup.res.o `
  -o $out -std=c++17 -O2 -static -municode -mwindows -DUNICODE -D_UNICODE `
  '-Wl,--stack,8388608'
"gpp=$LASTEXITCODE"
Pop-Location
if (Test-Path $out) { "setup=" + (Get-Item $out).Length + " 字节  ver=$ver" }
