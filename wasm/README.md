# EasyScript 的 wasm 构建

把 `esc.cpp` 编成 `wasm32-wasi`，浏览器里直接跑（`docs/playground.html`）。

## 为什么不能直接用 wasi-sdk

wasi-sdk 24 / 26 的 sysroot 里 `libc++abi.a` 是**不带异常版**——没有 `__cxa_throw`、
`__cxa_allocate_exception`。而本解释器的所有错误路径（`EscFatal`、`EvalError`、
语言层的 `try/catch`、`throw`）全部压在 C++ 异常上，换成 `-fno-exceptions` 等于把
报错机制全拆掉。官方不给的原因也简单：libunwind 的 `src/CMakeLists.txt` 无条件编译
`UnwindRegistersRestore.S` / `Save.S`，而 wasm 没有通用寄存器，`assembly.h` 直接 `#error`。

所以这里的做法是**自己编一份带异常的运行时**，产物随仓库走：

| 文件 | 大小 | 说明 |
|---|---|---|
| `wasm/libc++abi.a` | 380 KB | libcxxabi，`LIBCXXABI_ENABLE_EXCEPTIONS=ON` + `-fwasm-exceptions` |
| `wasm/libunwind.a` | 6 KB | 只编 `Unwind-wasm.c`（汇编源在 wasm 下跳过） |
| `wasm/ehrt-wasm32.tar.gz` | 98 KB | 上面两个的打包，方便换机器复现 |

## 编运行时（llvm-project 20.1.8 + wasi-sdk 26）

前提：cmake、ninja、能跑 clang 的 Linux/云主机；wasi-sdk 解压在 `/tmp/wasi26`，
llvm 源码解压在 `/tmp/llvmsrc`。

1. **toolchain 文件**（不能写 `CMAKE_SYSTEM_NAME=WASI`，`HandleLLVMOptions.cmake` 会报
   "Unable to determine platform"）：

```
# /tmp/wasi-eh-toolchain.cmake
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR wasm32)
set(CMAKE_CROSSCOMPILING TRUE)
set(CMAKE_C_COMPILER   /tmp/wasi26/bin/clang)
set(CMAKE_CXX_COMPILER /tmp/wasi26/bin/clang++)
set(CMAKE_C_COMPILER_TARGET   wasm32-wasi)
set(CMAKE_CXX_COMPILER_TARGET wasm32-wasi)
set(CMAKE_SYSROOT /tmp/wasi26/share/wasi-sysroot)
```

2. **跳过 libunwind 的汇编源**：把 `libunwind/src/CMakeLists.txt` 里 append
   `LIBUNWIND_ASM_SOURCES` 那段包进 `if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "wasm")`。

3. **configure + build**：

```sh
cmake -S /tmp/llvmsrc/runtimes -B /tmp/ehbuild -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=/tmp/wasi-eh-toolchain.cmake \
  -DLLVM_ENABLE_RUNTIMES="libunwind;libcxxabi" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_FLAGS="-mexception-handling -fwasm-exceptions -D_LIBUNWIND_HIDE_SYMBOLS" \
  -DCMAKE_CXX_FLAGS="-fwasm-exceptions -D_LIBUNWIND_HIDE_SYMBOLS -I/tmp/wasi26/share/wasi-sysroot/include/wasm32-wasi/c++/v1" \
  -DLIBUNWIND_ENABLE_SHARED=OFF -DLIBUNWIND_ENABLE_STATIC=ON \
  -DLIBCXXABI_ENABLE_SHARED=OFF -DLIBCXXABI_ENABLE_STATIC=ON \
  -DLIBCXXABI_ENABLE_EXCEPTIONS=ON -DLIBCXXABI_USE_LLVM_UNWINDER=ON \
  -DCMAKE_INSTALL_PREFIX=/tmp/ehrt
cmake --build /tmp/ehbuild && cmake --install /tmp/ehbuild
```

四个必踩的坑，一个都不能少：

- `-D_LIBUNWIND_HIDE_SYMBOLS` **C_FLAGS 和 CXX_FLAGS 都要加**，只加一边会走
  `__declspec(dllexport)` 分支，wasm 下报 `__declspec attributes are not enabled`。
- `-fwasm-exceptions` **C_FLAGS 也要加**：`Unwind-wasm.c` 整段在
  `#ifdef __WASM_EXCEPTIONS__` 里，C 那边不加就编出空壳 `libunwind.a`。
- `-I<sysroot>/include/wasm32-wasi/c++/v1` 必须显式给，runtimes 构建不带 libcxx 时不自动配头文件。
- `LIBCXXABI_USE_LLVM_UNWINDER=ON` 要求 libunwind 同时在 `LLVM_ENABLE_RUNTIMES` 里。

## 编 esc.wasm

```powershell
.\wasm\build-wasm.ps1              # 产出 wasm\esc.wasm
.\wasm\build-wasm.ps1 -OutDocs     # 顺带拷进 docs\（GitHub Pages）
node wasm\run-wasm.mjs wasm\_t1.esc   # 本地验证
```

脚本干三件事：找工具链（`-SdkPath` / `WASI_SDK_PATH` / `wasm\wasi-sdk` / `E:\tools\wasi-sdk`，
只有 sysroot 也行，`-Clang` 指定 clang）→ 把仓库里的两个 `.a` 装进
`<sysroot>/lib/wasm32-wasi/`（原版先备份成 `libc++abi.a.orig`）→ 编译。

关键的三个参数：

- `-mexec-model=reactor`：导出 `_initialize` 而不是 `_start`。浏览器里没人给 stdin，
  跑 `_start` 会进 REPL 卡住；reactor 模式下前端自己调 `esc_run`。
- `-fwasm-exceptions`：异常走 wasm EH 提案，栈展开交给 VM。
- 16 MB 栈 + 96 MB 初始内存：解释器是深递归（没有 AST，解析即执行），
  wasm 内存只能涨不能缩，一次给足。

## 浏览器侧

`docs/playground.js` 里自带一个 WASI preview1 shim，只实现真正会调用的那几个
（`fd_write` / `fd_read` / `clock_time_get` / `random_get` / `fd_fdstat_get`），
其余用 `Proxy` 兜底返回 `NOSYS`——少实现一个导入，`WebAssembly.instantiate`
会直接 `LinkError` 整个跑不起来。

调用顺序：

```js
const inst = await WebAssembly.instantiate(mod, shim.imports);
ex._initialize();                    // 跑全局构造
const p = ex.esc_alloc(bytes.length + 1);
new Uint8Array(ex.memory.buffer, p, bytes.length).set(bytes);   // 按 UTF-8 字节数，不是 length
ex.esc_run(p, langPtr);              // 第二个参数是报错语言，字符串 "ZH-CN"
```

`esc_run` 返回前会 `fflush(stdout/stderr)`（`50_cli.cpp` 里的 wasm 分支），
否则缓冲没落地，页面只看到第一行。

## 三个工具导出（`esc_doc` / `esc_fmt` / `esc_lint`）

Playground 上的「格式化 / 文档 / 检查」按钮和命令行是同一套实现，不是另写一份：

```cpp
// 50_cli.cpp 的 ESC_WASM 段
extern "C" __attribute__((export_name("esc_fmt"))) int esc_fmt(const char *src, const char *lang)
{
    g_wasmSrc = src;                 // 前端塞进来的源码
    ...                              // 调 fmtLines / docCommand / doLint
    fflush(stdout); fflush(stderr);  // 结果走 fd_write
    return 0;
}
```

关键在于 `40_runtime.cpp` 的 `readLinesOf` / `doLint` 认 `mem://` 伪路径：
拿到以 `mem://` 开头的文件名就直接返回 `g_wasmSrc`，于是「读一个文件」这套接口
在完全没有文件系统的 wasm 里也成立。输出里的 `mem://` 前缀由 `displayPath()` 摘掉，
显示成 `playground.esc`。

## 存进仓库的是 gz，不是 5 MB 的 wasm

`docs\esc.wasm.gz`（1.3 MB，26%）是入库的那份，浏览器 `fetch` 之后用
`DecompressionStream("gzip")` 解回来（Chrome 80 / Safari 16.4 / Firefox 113 起支持，
不支持时页面会直接说换浏览器）。`-OutDocs` 用 .NET `GzipStream` 的 `SmallestSize` 生成。

为什么不用 `-Os` / `-Oz` 换体积：实测 `-Os -flto` 4,660,031 字节（-10%）但 `fib(25)`
3112ms，比 `-O2` 的 2506ms 慢 24%；`-Oz -flto` 4,342,029 字节（-16.5%）却要 4642ms，
慢 73%。解释器的瓶颈在求值循环的指令数上，砍优化等于砍性能，所以体积交给压缩解决。

## wasm 里跑不了什么

- **生成器 `yield`**：要切栈，wasm 既没有 `ucontext` 也没有 Windows Fiber，
  会明确报「生成器需要协程切栈，而 wasm 没有协程；请把值收进数组，或者用原生版跑」。
- **`thread` / `async`**：没有子进程，退化成报错。
- **`download` / `fetch` / `system()`**：没有网络与子进程，走空实现。
