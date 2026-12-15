# 把 EasyScript 解释器编成 wasm32-wasi（浏览器 playground 用）
#
# 依赖：wasi-sdk 24（clang + wasi-sysroot）。找的顺序：
#   1. -SdkPath 参数
#   2. 环境变量 WASI_SDK_PATH
#   3. 仓库里的 wasm/wasi-sdk
#   4. E:\tools\wasi-sdk（本机常用位置）
# 只拿到 wasi-sysroot 也行：本机已有的 clang.exe + wasm-ld.exe 配上它就能用（-Clang 参数指定）。
#
# 用法：
#   .\wasm\build-wasm.ps1                 # 产出 wasm\esc.wasm
#   .\wasm\build-wasm.ps1 -OutDocs        # 同时把 esc.wasm + playground 拷进 docs\（GitHub Pages）
param(
    [string]$SdkPath = "",
    [string]$Clang = "",
    [switch]$OutDocs
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$src = Join-Path $root 'esc\esc.cpp'
$outDir = Join-Path $root 'wasm'
$outWasm = Join-Path $outDir 'esc.wasm'

if (-not (Test-Path $src)) { throw "找不到 $src（先跑 .\tools\merge-esc.ps1 合并分片）" }

# ---------- 找工具链 ----------
$candidates = @()
if ($SdkPath) { $candidates += $SdkPath }
if ($env:WASI_SDK_PATH) { $candidates += $env:WASI_SDK_PATH }
$candidates += (Join-Path $outDir 'wasi-sdk')
$candidates += 'E:\tools\wasi-sdk'

$sdkRoot = $null
foreach ($c in $candidates) {
    if ($c -and (Test-Path (Join-Path $c 'share\wasi-sysroot'))) { $sdkRoot = $c; break }
}

$sysroot = $null
if ($sdkRoot) { $sysroot = Join-Path $sdkRoot 'share\wasi-sysroot' }
elseif (Test-Path (Join-Path $outDir 'wasi-sysroot')) { $sysroot = Join-Path $outDir 'wasi-sysroot' }
elseif (Test-Path 'E:\tools\wasi-sysroot') { $sysroot = 'E:\tools\wasi-sysroot' }

if (-not $sysroot) {
    throw @"
找不到 wasi-sysroot。装一下（二选一）：
  1) 下完整 wasi-sdk 24 解压到 E:\tools\wasi-sdk
      https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-24/wasi-sdk-24.0-x86_64-windows.tar.gz
  2) 只下 sysroot（64MB，配本机 clang 用）解压到 E:\tools\wasi-sysroot
      https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-24/wasi-sysroot-24.0.tar.gz
"@
}

# clang：优先 sdk 自带的，其次 -Clang，其次 PATH 里的 clang++
$clangExe = $null
if ($sdkRoot) {
    foreach ($n in @('clang++.exe', 'clang.exe')) {
        $p = Join-Path $sdkRoot "bin\$n"
        if (Test-Path $p) { $clangExe = $p; break }
    }
}
if (-not $clangExe -and $Clang) { $clangExe = $Clang }
if (-not $clangExe) {
    foreach ($n in @('clang++.exe', 'clang++.bat')) {
        $cmd = Get-Command $n -ErrorAction SilentlyContinue
        if ($cmd) { $clangExe = $cmd.Source; break }
    }
}
if (-not $clangExe) {
    # 本机 LLVM 常见位置
    foreach ($p in @('E:\tools\LLVM\bin\clang.exe', 'E:\tools\LLVM\bin\clang++.exe')) {
        if (Test-Path $p) { $clangExe = $p; break }
    }
}
if (-not $clangExe) { throw "找不到 clang++：用 -Clang 指定路径，或把 wasi-sdk 的 bin 加进 PATH" }

Write-Output "clang   : $clangExe"
Write-Output "sysroot : $sysroot"

# ---------- 编译 ----------
# 关键链接参数：
#   --no-entry    不生成 _start（否则 wasm 启动就跑 main → 掉进 REPL 读 stdin）
#   --export-*    只暴露 playground 需要的三个入口
#   -z stack      解释器是深递归（无 AST），默认 64KB 栈根本不够
#   --initial-memory 给 libc 的堆留够空间（wasm 内存只能涨不能缩，一次给足）
$stackSize = 16 * 1024 * 1024
$initMem = 96 * 1024 * 1024
$args = @(
    '--target=wasm32-wasi',
    "--sysroot=$sysroot",
    '-std=c++17',
    '-O2',
    '-DESC_WASM',
    '-fno-rtti',
    # 只放 sysroot（不是整包 wasi-sdk）时 clang 不会自动挑 libc++，要显式链接
    '-lc++',
    '-lc++abi',
    '-Wl,--no-entry',
    '-Wl,--export=esc_run',
    '-Wl,--export=esc_alloc',
    '-Wl,--export=esc_free',
    '-Wl,--export-memory',
    "-Wl,-z,stack-size=$stackSize",
    "-Wl,--initial-memory=$initMem",
    '-o', $outWasm,
    $src
)

Write-Output "编译中…（首次要几分钟）"
& $clangExe @args
if ($LASTEXITCODE -ne 0) { throw "编译失败（rc=$LASTEXITCODE）" }
$size = (Get-Item $outWasm).Length
Write-Output ("产出 {0}  ({1:N0} 字节 / {2:N1} KB)" -f $outWasm, $size, ($size / 1KB))

if ($OutDocs) {
    $docs = Join-Path $root 'docs'
    Copy-Item -Force $outWasm (Join-Path $docs 'esc.wasm')
    Copy-Item -Force (Join-Path $outDir 'playground.html') (Join-Path $docs 'playground.html')
    Copy-Item -Force (Join-Path $outDir 'playground.js') (Join-Path $docs 'playground.js')
    Write-Output "已拷进 docs\：esc.wasm / playground.html / playground.js"
}
