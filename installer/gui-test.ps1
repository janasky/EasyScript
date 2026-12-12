$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W {
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
  public struct RECT { public int L, T, R, B; }
  public delegate bool EnumProc(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
}
'@

$exe = 'E:\code\lang\EasyScript\dist\EasyScript-setup.exe'
$dir = Join-Path $env:LOCALAPPDATA 'EasyScript'
$picDir = 'E:\code\lang\EasyScript\installer\setup'

function Shot([IntPtr]$h, [string]$file) {
  $r = New-Object W+RECT
  [W]::GetWindowRect($h, [ref]$r) | Out-Null
  $scale = [W]::GetDpiForWindow($h) / 96.0
  $w = [int](($r.R - $r.L) * $scale); $ht = [int](($r.B - $r.T) * $scale)
  if ($w -le 0 -or $ht -le 0) { return }
  $bmp = New-Object System.Drawing.Bitmap $w, $ht
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.Clear([System.Drawing.Color]::White)
  $hdc = $g.GetHdc()
  [W]::PrintWindow($h, $hdc, 2) | Out-Null
  $g.ReleaseHdc($hdc)
  $bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
  $g.Dispose(); $bmp.Dispose()
  "$file  ${w}x${ht}"
}

"=== 启动 GUI ==="
$p = Start-Process $exe -PassThru
$h = [IntPtr]0
for ($i = 0; $i -lt 20; $i++) {
  Start-Sleep -Milliseconds 300
  if ($p.MainWindowHandle -ne 0) { $h = $p.MainWindowHandle; break }
}
"pid=$($p.Id) hwnd=$h title=$($p.MainWindowTitle)"
if ($h -eq 0) { $p.Kill(); throw '窗口没出现' }
[W]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
Shot $h "$picDir\gui-1.png"

"=== 点击 安装 ==="
[W]::PostMessage($h, 0x0111, [IntPtr]1001, [IntPtr]0) | Out-Null

# 只关闭本进程弹出的 #32770（安装完成提示）
$script:closed = 0
$pid2 = $p.Id
$cb = [W+EnumProc]{
  param($wh, $lp)
  $procId = 0
  [W]::GetWindowThreadProcessId($wh, [ref]$procId) | Out-Null
  if ($procId -eq $pid2) {
    $sb = New-Object System.Text.StringBuilder 256
    [W]::GetClassName($wh, $sb, 256) | Out-Null
    if ($sb.ToString() -eq '#32770') {
      [W]::PostMessage($wh, 0x0010, [IntPtr]0, [IntPtr]0) | Out-Null
      $script:closed++
    }
  }
  return $true
}
$deadline = (Get-Date).AddSeconds(60)
while ((Get-Date) -lt $deadline) {
  [W]::EnumWindows($cb, [IntPtr]0) | Out-Null
  Start-Sleep -Milliseconds 700
  if ($script:closed -gt 0 -and (Test-Path (Join-Path $dir 'esc.exe'))) { break }
  if ($p.HasExited) { break }
}
"对话框关闭=$script:closed 退出=$($p.HasExited)"
Start-Sleep -Milliseconds 800
if (-not $p.HasExited) { Shot $h "$picDir\gui-2.png" }

"=== 检查 ==="
"目录=" + (Test-Path $dir)
"文件数=" + (Get-ChildItem $dir -Recurse -File -ErrorAction SilentlyContinue | Measure-Object).Count
if (Test-Path (Join-Path $dir 'esc.exe')) { & (Join-Path $dir 'esc.exe') -v }
try { $p.CloseMainWindow() | Out-Null } catch {}
Start-Sleep -Milliseconds 500
if (-not $p.HasExited) { $p.Kill() }

"=== 卸载 ==="
$code = $null
foreach ($r in 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall', 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall') {
  Get-ChildItem $r -ErrorAction SilentlyContinue | ForEach-Object {
    $i = Get-ItemProperty $_.PSPath -ErrorAction SilentlyContinue
    if ($i.DisplayName -eq 'EasyScript') { $script:code = $_.PSChildName }
  }
}
if ($code) { "uninstall exit=" + (Start-Process msiexec.exe -ArgumentList @('/x', $code, '/qn') -Wait -PassThru).ExitCode }
"目录残留=" + (Test-Path $dir)
