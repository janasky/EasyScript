$ErrorActionPreference = 'Stop'
$exe = 'E:\code\lang\EasyScript\dist\EasyScript-setup.exe'
$dir = Join-Path $env:LOCALAPPDATA 'EasyScript'

"=== 1. 静默安装 (/S) ==="
$sw = [Diagnostics.Stopwatch]::StartNew()
$pr = Start-Process $exe -ArgumentList '/S' -Wait -PassThru
"exit=$($pr.ExitCode)  耗时=$([int]$sw.Elapsed.TotalSeconds)s"

"=== 2. 文件 ==="
"目录=" + (Test-Path $dir)
"文件数=" + (Get-ChildItem $dir -Recurse -File -ErrorAction SilentlyContinue | Measure-Object).Count +
  "  lib=" + (Get-ChildItem (Join-Path $dir 'lib') -Filter *.esc -ErrorAction SilentlyContinue | Measure-Object).Count +
  "  vsix=" + (Get-ChildItem $dir -Filter *.vsix -ErrorAction SilentlyContinue | Measure-Object).Count
if (Test-Path (Join-Path $dir 'esc.exe')) { & (Join-Path $dir 'esc.exe') -v }
"临时 msi 残留=" + (Test-Path (Join-Path $env:TEMP 'EasyScript-setup-payload.msi'))

"=== 3. PATH / 关联 ==="
$up = [Microsoft.Win32.Registry]::GetValue('HKEY_CURRENT_USER\Environment', 'Path', '')
"PATH: " + (($up -split ';' | Where-Object { $_ -like '*EasyScript*' }) -join ' | ')
"关联: " + [Microsoft.Win32.Registry]::GetValue('HKEY_CURRENT_USER\Software\Classes\.esc', '', '<无>')

"=== 4. 卸载 ==="
$code = $null
foreach ($r in 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall', 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall') {
  Get-ChildItem $r -ErrorAction SilentlyContinue | ForEach-Object {
    $i = Get-ItemProperty $_.PSPath -ErrorAction SilentlyContinue
    if ($i.DisplayName -eq 'EasyScript') { $script:code = $_.PSChildName; "卸载项: $($_.PSChildName) in $r" }
  }
}
if ($code) {
  $pr2 = Start-Process msiexec.exe -ArgumentList @('/x', $code, '/qn') -Wait -PassThru
  "uninstall exit=$($pr2.ExitCode)"
}
"=== 5. 卸载后 ==="
"目录残留=" + (Test-Path $dir)
$up2 = [Microsoft.Win32.Registry]::GetValue('HKEY_CURRENT_USER\Environment', 'Path', '')
"PATH残留=" + ((($up2 -split ';' | Where-Object { $_ -like '*EasyScript*' }) -join ',') -replace '^$', '<无>')
