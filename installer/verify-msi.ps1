$ErrorActionPreference = 'Stop'
$p = 'E:\code\lang\EasyScript\dist\install-EasyScript.msi'
$log = Join-Path $env:TEMP 'msi_install.log'
$dir = Join-Path $env:LOCALAPPDATA 'EasyScript'

"=== 1. 静默安装 ==="
$pr = Start-Process msiexec.exe -ArgumentList @('/i', $p, '/qn', '/l*v', $log) -Wait -PassThru
"msiexec exit=$($pr.ExitCode)"

"=== 2. 文件检查 ==="
"目录=$dir"
"esc.exe=" + (Test-Path (Join-Path $dir 'esc.exe'))
"文件数=" + (Get-ChildItem $dir -Recurse -File -ErrorAction SilentlyContinue | Measure-Object).Count + "  lib数=" + (Get-ChildItem (Join-Path $dir 'lib') -Filter *.esc -ErrorAction SilentlyContinue | Measure-Object).Count
if (Test-Path (Join-Path $dir 'esc.exe')) { & (Join-Path $dir 'esc.exe') -v }

"=== 3. 系统 PATH ==="
$sysPath = [Microsoft.Win32.Registry]::GetValue('HKEY_CURRENT_USER\Environment', 'Path', '')
($sysPath -split ';' | Where-Object { $_ -like '*EasyScript*' })

"=== 4. 文件关联 ==="
[Microsoft.Win32.Registry]::GetValue('HKEY_CURRENT_USER\Software\Classes\.esc', '', '<无>')
[Microsoft.Win32.Registry]::GetValue('HKEY_CURRENT_USER\Software\Classes\EasyScript.esc\shell\open\command', '', '<无>')

"=== 5. 卸载信息落点 ==="
$hits = @()
foreach ($r in 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall', 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall') {
  Get-ChildItem $r -ErrorAction SilentlyContinue | ForEach-Object {
    $i = Get-ItemProperty $_.PSPath -ErrorAction SilentlyContinue
    if ($i.DisplayName -eq 'EasyScript') {
      $where = if ($r -like 'HKCU*') { 'HKCU' } else { 'HKLM' }
      "$where  key=$($_.PSChildName)  ver=$($i.DisplayVersion)"
      if ($_.PSChildName -match '^\{.*\}$') { $script:hits += $_.PSChildName }
    }
  }
}

"=== 6. 卸载 ==="
foreach ($code in $hits) {
  $pr2 = Start-Process msiexec.exe -ArgumentList @('/x', $code, '/qn') -Wait -PassThru
  "uninstall $code exit=$($pr2.ExitCode)"
}

"=== 7. 卸载后 ==="
"目录残留=" + (Test-Path $dir)
$sysPath2 = [Microsoft.Win32.Registry]::GetValue('HKEY_CURRENT_USER\Environment', 'Path', '')
"PATH残留=" + ((($sysPath2 -split ';' | Where-Object { $_ -like '*EasyScript*' }) -join ',') -replace '^$', '<无>')
"关联残留=" + [Microsoft.Win32.Registry]::GetValue('HKEY_CURRENT_USER\Software\Classes\.esc', '', '<已删除>')
