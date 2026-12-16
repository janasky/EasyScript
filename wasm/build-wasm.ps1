# 把 EasyScript 解释器编成 wasm32-wasi（浏览器 playground 用）
#
# 依赖：wasi-sdk 24/26（clang + wasi-sysroot）。找的顺序：
#   1. -SdkPath 参数
#   2. 环境变量 WASI_SDK_PATH
#   3. 仓库里的 wasm/wasi-sdk
#   4. E:\tools\wasi-sdk
# 只拿到 wasi-sysroot 也行：本机已有的 clang.exe + wasm-ld.exe 配上它就能用（-Clang 参数指定）。
#
# 关键：wasi-sdk 官方 sysroot 里的 libc++abi.a 是「无异常版」（没有 __cxa_throw /
# __cxa_allocate_exception），而本解释器的 EscFatal / EvalError / 语言层 try/catch
# 全依赖 C++ 异常。所以本仓库自带一份带异常的运行时（wasm\libc++abi.a + wasm\libunwind.a，
# 由 llvm-project 20.1.8 用 -fwasm-exceptions 自编，构建方法见 wasm\README.md），
# 脚本会把它装进 sysroot 再编译。
#
# 用法：
#   .\wasm\build-wasm.ps1                 # 产出 wasm\esc.wasm
#   .\wasm\build-wasm.ps1 -OutDocs        # 同时把 esc.wasm + playground 拷进 docs\（GitHub Pages）
#   node wasm\run-wasm.mjs [脚本]         # 本地验证（node 18+ 内置 WASI）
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
    foreach ($p in @('E:\tools\LLVM\bin\clang.exe', 'E:\tools\LLVM\bin\clang++.exe')) {
        if (Test-Path $p) { $clangExe = $p; break }
    }
}
if (-not $clangExe) { throw "找不到 clang++：用 -Clang 指定路径，或把 wasi-sdk 的 bin 加进 PATH" }

Write-Output "clang   : $clangExe"
Write-Output "sysroot : $sysroot"

# ---------- 装带异常的 C++ 运行时 ----------
$ehAbi = Join-Path $outDir 'libc++abi.a'
$ehUnwind = Join-Path $outDir 'libunwind.a'
if (-not (Test-Path $ehAbi) -or -not (Test-Path $ehUnwind)) {
    throw @"
缺带异常的运行时：$ehAbi / $ehUnwind
这两个是用 llvm-project 20.1.8 自编的（wasi-sdk 官方不带异常支持），
构建步骤见 wasm\README.md，或从 Release 附件 ehrt-wasm32.tar.gz 解压到 wasm\。
"@
}
$sysLib = Join-Path $sysroot 'lib\wasm32-wasi'
$abiBackup = Join-Path $sysLib 'libc++abi.a.orig'
if (-not (Test-Path $abiBackup)) { Copy-Item (Join-Path $sysLib 'libc++abi.a') $abiBackup }
Copy-Item -Force $ehAbi (Join-Path $sysLib 'libc++abi.a')
Copy-Item -Force $ehUnwind (Join-Path $sysLib 'libunwind.a')
Write-Output "已装入异常运行时（原 libc++abi.a 备份为 libc++abi.a.orig）"

# ---------- 编译 ----------
# 关键链接参数：
#   -mexec-model=reactor   导出 _initialize 而不是 _start：浏览器里没人给 stdin，
#                          跑 _start 会掉进 REPL；reactor 模式下前端自己调 esc_run
#   -fwasm-exceptions      C++ 异常走 wasm EH 提案（VM 自己展开栈），需要上面那套运行时
#   -z stack               解释器是深递归（无 AST），默认 64KB 栈根本不够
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
    '-fwasm-exceptions',
    '-mexec-model=reactor',
    # 只放 sysroot（不是整包 wasi-sdk）时 clang 不会自动挑 libc++，要显式链接
    '-lc++',
    '-lc++abi',
    '-lunwind',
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
    # wasm 进仓库时压成 gz（5.0 MB → 1.3 MB，仓库每版少背约 4 MB 历史），
    # 浏览器侧用 DecompressionStream('gzip') 自己解，Pages 不需要配 Content-Encoding
    $gzPath = Join-Path $docs 'esc.wasm.gz'
    if (Test-Path $gzPath) { Remove-Item -Force $gzPath }
    $bytes = [IO.File]::ReadAllBytes($outWasm)
    $fs = [IO.File]::Create($gzPath)
    try {
        $gzs = New-Object IO.Compression.GzipStream($fs, [IO.Compression.CompressionLevel]::SmallestSize)
        $gzs.Write($bytes, 0, $bytes.Length)
        $gzs.Dispose()
    }
    finally { $fs.Dispose() }
    $gzSize = (Get-Item $gzPath).Length
    Copy-Item -Force (Join-Path $outDir 'playground.html') (Join-Path $docs 'playground.html')
    Copy-Item -Force (Join-Path $outDir 'playground.js') (Join-Path $docs 'playground.js')
    Write-Output ("已拷进 docs\：esc.wasm.gz（{0:N0} 字节，{1:P0} 压缩率）/ playground.html / playground.js" -f $gzSize, ($gzSize / $size))
}
