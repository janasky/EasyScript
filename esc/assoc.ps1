# 把 .esc 关联到 esc.exe（只动当前用户的 HKCU，不需要管理员）
# 用法: .\assoc.ps1          注册
#       .\assoc.ps1 -Remove  取消

param([switch]$Remove)

try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch {}

$exe  = Join-Path $PSScriptRoot 'esc.exe'
$ext  = 'HKCU:\Software\Classes\.esc'
$prog = 'HKCU:\Software\Classes\EasyScript.Script'

if ($Remove)
{
    Remove-Item $ext -ErrorAction SilentlyContinue
    Remove-Item $prog -Recurse -Force -ErrorAction SilentlyContinue
    Write-Host '已取消 .esc 关联'
    exit 0
}

if (-not (Test-Path $exe))
{
    Write-Host "找不到 $exe，先跑 build.bat 编译"
    exit 1
}

New-Item -Path $ext -Force | Out-Null
Set-ItemProperty -Path $ext -Name '(default)' -Value 'EasyScript.Script'

New-Item -Path "$prog\shell\open\command" -Force | Out-Null
Set-ItemProperty -Path $prog -Name '(default)' -Value 'EasyScript 脚本'
Set-ItemProperty -Path "$prog\shell\open\command" -Name '(default)' -Value ('"' + $exe + '" "%1"')

# 文件图标：同目录有 esc.ico 就用它（蓝底白 E 圆角方块），没有就退回 exe 的图标
$ico = Join-Path $PSScriptRoot 'esc.ico'
New-Item -Path "$prog\DefaultIcon" -Force | Out-Null
if (Test-Path $ico) { Set-ItemProperty -Path "$prog\DefaultIcon" -Name '(default)' -Value ($ico + ',0') }
else { Set-ItemProperty -Path "$prog\DefaultIcon" -Name '(default)' -Value ($exe + ',0') }

# 让 Explorer 立刻刷新关联缓存
Add-Type -Namespace Win32 -Name Shell32 -MemberDefinition '[DllImport("shell32.dll")] public static extern void SHChangeNotify(int eventId, int flags, IntPtr item1, IntPtr item2);' -ErrorAction SilentlyContinue
[Win32.Shell32]::SHChangeNotify(0x08000000, 0, [IntPtr]::Zero, [IntPtr]::Zero)

Write-Host ".esc 已关联到 $exe"
