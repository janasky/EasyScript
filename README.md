# EasyScript

一个用 C++17 写的脚本语言。解释器是单文件形态的：`esc/src/` 下六个分片按顺序拼成同一个编译单元（`esc/esc.cpp` 就是那几行 include），
`tools/merge-esc.ps1` 能把它们合并回一份 2.3 万行的 `esc.cpp` —— 发布 zip 里带的就是合并版，`esc --build` 编的也是它。
不生成中间代码、边解析边执行；
括号写法和缩进写法可以混用，字符串原生按 UTF-8 算长度和下标，自带 36 个纯 `.esc` 标准库模块。

当前版本 `0.64.8`（`esc -v` 可查），更新记录见 [CHANGELOG.md](CHANGELOG.md)。Windows 安装包（`EasyScript-setup.exe` / `install-EasyScript.msi`）和解压即用的 zip 都在 [GitHub Releases](https://github.com/janasky/EasyScript/releases/latest) 下载。

```esc
# 先来一段最短的
import "math.esc" as m

array xs = {1, 2, 3, 4}
float avg = xs.sum() / xs.len()

foreach x in xs {
    print(f"{x} 的平方是 {x * x}")
}
print(f"平均 {avg}, 根号 16 = {m.sqrt(16.0)}")
```

## 快速开始

```bat
.\build.ps1                         :: 迭代编译（-O1，约 30 秒）→ esc\esc.exe
.\build.ps1 -Test                   :: 编完直接跑回归
.\build.ps1 -Release                :: 发版编译（-O2 -s -static，约 6 分钟）
esc\esc.exe test\hello.esc      :: 跑一个脚本
esc\esc.exe --check test\if.esc :: 只查语法
esc\esc.exe                          :: 不带参数 → 交互模式，一行一条语句，exit 退出
```

Windows 用 `build.ps1` 编译（MinGW g++，发版参数 `-std=c++17 -O2 -s -static -static-libgcc -static-libstdc++`），
把 g++ 所在目录加到 PATH 就能直接双击运行。也可以直接跑 `esc\build.bat`（等于 `build.ps1 -Release -Test`）。

**为什么分两档**：同一份 30k 行源码，`-O2` 要 5～6 分钟、`-O1` 只要 30 秒，差 10 倍以上，迭代时全花在等编译器上。
`-Fast` 产物会把自己标成 `0.64.8 (dev-fast)`，`release.ps1` 见到这个标记直接拒绝发版，不会误发调试包。

```bat
.\run_all.ps1                   :: 232 个用例，4 路并行，6 秒
.\run_all.ps1 -Jobs 1           :: 串行复核（有共享临时文件的用例）
.\run_all.ps1 -Filter worker    :: 只跑文件名匹配的用例，改一个特性时用
```

Linux / macOS 用 `esc/build.sh`（或手动 `g++ esc/esc.cpp -o esc/esc -std=c++17 -O2 -pthread`），
回归换成 `./run_all.sh`。两个平台跑同一套用例，CI 里 Windows 和 Ubuntu 都过。

加 `-static` 是必须的：不加的话 esc.exe 会依赖 mingw 的 `libstdc++-6.dll` / `libgcc_s_seh-1.dll` / `libwinpthread-1.dll`，
在 PATH 里没有 `mingw64\bin` 的终端里运行会以 `0xC0000135`（找不到 DLL）**静默退出**，一个字都不打印，很容易误判成"终端坏了"。

## Windows 安装包

两个安装包效果一样，都装到 `%LOCALAPPDATA%\EasyScript`（用户级，不弹 UAC）：

| 文件 | 怎么用 |
|---|---|
| `EasyScript-setup.exe` | 双击，一页说明 + 「安装」按钮；默认连 VS Code 扩展一起装。静默安装 `EasyScript-setup.exe /S` |
| `install-EasyScript.msi` | 双击，或 `msiexec /i install-EasyScript.msi`；域环境批量分发用这个 |

装完会把 `%LOCALAPPDATA%\EasyScript` 追加进用户 PATH，并把 `.esc` 关联到 `esc.exe`；新开一个终端敲 `esc -v` 就能验证。
卸载走「设置 → 应用 → 已安装的应用」，或者 `msiexec /x install-EasyScript.msi`，目录、PATH 追加项、文件关联都会回滚。
想继续用解压即用的老路子，zip 版照旧。
Linux / macOS 不走安装包：Release 里直接给二进制 —— `esc-0.54.0-linux-x64`（g++ 11 静态链接，`chmod +x` 就能跑）和 `esc-0.54.0-macos-arm64`（Apple Silicon，动态链系统库）；推 `v*` tag 时 CI 的 `release-binaries` 矩阵自己编这两份并传到 Release，也可以自己编一条命令：`bash esc/build.sh`。CI 每次 push 都把三个平台的二进制作为 artifact 上传（`esc-windows-x64` / `esc-linux-x64` / `esc-macos-arm64`），并顺带跑性能护栏（`bench/loop.esc` 30 万轮空转：Windows 500 ms、Linux·macOS 700 ms 上限，超了直接红）。


自己重新生成：`installer\gen-msi.ps1`（需 .NET SDK + `dotnet tool install --global wix --version 5.0.2`）、`installer\gen-setup.ps1`（需 MinGW g++）；`installer\verify-msi.ps1` / `installer\verify-setup.ps1` 跑装→查→卸。

## 浏览器里直接跑（WASM）

不想先下载也行：[Playground](https://janasky.github.io/EasyScript/playground.html) 把整个解释器编成 `esc.wasm`（5.0 MB，wasi 目标）在页面里跑，代码不出浏览器，编辑器有行号 / 示例 / Ctrl+Enter。

自己编：`.\wasm\build-wasm.ps1`（要 wasi-sdk 24+ 的 sysroot）。坑在于官方 sysroot 里的 `libc++abi.a` 不带 `__cxa_throw`，而本解释器的报错全压在 C++ 异常上——所以仓库自带一份用 llvm-project 20.1.8 以 `-fwasm-exceptions` 自编的 `wasm\libc++abi.a` + `wasm\libunwind.a`，脚本会自动装进 sysroot；完整构建步骤见 `wasm\README.md`。本地验证：`node wasm\run-wasm.mjs 脚本.esc`。

页面上除了跑脚本还能用三个工具按钮，它们和命令行是同一套实现（`esc_fmt` / `esc_doc` / `esc_lint` 三个导出，源码当成 `mem://` 内存文件）：

| 按钮 | 等于 | 行为 |
|---|---|---|
| 格式化 | `esc --fmt` | 结果直接写回编辑器 |
| 文档 | `esc --doc` | 注释 + 声明导成 markdown，显示在输出面板 |
| 检查 | `esc --lint` | TAB / 行尾空白 / 超长行 / 缩进，显示在输出面板 |

`input()` 读「输出」上方那个 stdin 框（预填，逐行喂给 `fd_read`），留空就是 EOF。仓库里的 wasm 是 `docs\esc.wasm.gz`（5.0 MB → 1.3 MB，浏览器用 `DecompressionStream` 自己解），这样每版只为仓库增加 1.3 MB 历史。

浏览器里没有子进程和协程：`thread`、`async`、`worker` 退化成报错，`yield` 生成器需要切栈（wasm 没有 ucontext / Fiber），会明确报「生成器需要协程，wasm 没有；请把值收进数组，或者用原生版跑」。

## 命令行

| 命令 | 作用 |
|---|---|
| `esc <脚本.esc> [参数...]` | 运行脚本；脚本里用 `args`（数组）和 `argc`（个数）取参数 |
| `esc` | 交互模式：一行一条语句，作用域和函数都保留，`exit` / `quit` 退出；另有 `:help` / `:funcs` / `:load 文件` / `:clear` / `:version` / `:quit` 这几个元命令 |
| `esc --check <脚本.esc>` | 只做语法检查（括号、关键字、结构），不执行，也不查未定义变量；`import` 的模块会一起查 |
| `esc --diagnose --run <脚本.esc>` | 在只查语法的基础上真跑一遍，把运行期错误（除零、越界、类型不符）也收进 JSON；试跑不写盘、不开窗、不读输入，语句预算 + 3 秒上限兜住死循环 |
| `esc --diagnose <脚本.esc>` | 同上，但把问题打成一行 JSON：`{"file":"...","diags":[{"line":2,"col":12,"msg":"print missing )"}]}`，给编辑器扩展做 Problems 用（有问题时退出码 1） |
| `esc --lsp` | 以语言服务器方式跑（stdio 上 JSON-RPC）：`initialize` / 文档同步 / `textDocument/completion` / `textDocument/hover`，诊断复用「只解析不执行」这条路径；给 VS Code 之外的编辑器用 |
| `esc --lint <脚本.esc>` | 按行查风格问题：TAB 缩进、行尾空白、`else if`、超长行、BOM、CRLF，以及缩进块没加深 / 缩进不是 4 的倍数 |
| `esc --fmt <脚本.esc>` | 格式化后打印；加 `--write` 原地重写（TAB→4 空格、去行尾空白、压空行、统一 LF、逗号与运算符两侧空格、`{}` 与冒号缩进块一起按层级重排，详见下文） |
| `esc --pack <脚本.esc> [输出.exe]` | **打包成独立 exe，不需要编译器**：复制解释器自己 + 尾部追加字节码，毫秒级出包，拷到没装 lib、没装 g++ 的机器也能跑 |
| `esc --bc <脚本.esc> [输出.escb]` | 编成字节码文件，`esc xxx.escb` 直接跑（跳过词法分析，源码不进二进制）；**增量**：每个文件的 token 流按内容哈希缓存在脚本旁的 `.esc_cache/`，没改过的文件不再词法化（`ESC_NO_CACHE=1` 关掉） |
| `esc --build <脚本.esc> [输出.exe]` | 老办法：现编一个 exe（需要 g++，1~2 分钟）；**源文件、依赖库、编译器路径都没变就不重编**，直接说「跳过编译」；新脚本建议用 `--pack` |
| `esc --continue-on-error <脚本>` | 兼容保留：等价于默认行为（攒错误继续跑） |
| `esc --stop-on-error <脚本>` | 第一条错误就停，立刻以 `2` 退出 |
| `esc --trace <脚本.esc>` | 每条语句执行前打印它的 `行:列`，看执行路径用 |
| `esc --time <脚本.esc>` | 跑完打印总耗时（`[time] 12.34 ms`） |
| `esc --profile <脚本.esc>` | 跑完按函数打印耗时表（self / total / 占比，前 30 个） |
| `esc --cov <脚本.esc>` | 跑完打语句覆盖率：每个文件 `命中 / 语句 / 百分比`，并列出没跑到的行号 |
| `esc --doc <脚本.esc>` | 把 `class` / `struct` / `enum` / `func` 连同紧贴其上的 `//` 注释导成 markdown（方法归到最近的类名下） |
| `esc --watch <脚本.esc>` | 文件一保存就重跑，每次起独立进程（状态不串）；编辑中读不到文件的瞬间跳过、继续等 |
| `esc --add <owner/repo[@tag]>` | 从 GitHub 装一个包到 `~/.esc/pkg/`（不写 `@tag` 就是仓库 HEAD） |
| `esc --add <owner/repo@^1.2>` | 版本范围：`^1.2` / `~1.2.3` / `">=1.0 <2.0"` / `1.x` 会去 GitHub tags 里挑满足条件的最高版本 |
| `esc --pkg list` | 列出已装的包（带版本、文件数、本地记下的 HEAD sha 前 7 位） |
| `esc --pkg outdated` | 查哪些 `latest` 包有新提交（对比本地 `.pkgmeta` 里的 sha 与远端 HEAD） |
| `esc --pkg upgrade [名字]` | 把 `latest` 包重装成远端最新；固定 `@tag` 装的包不动 |
| `esc --pkg remove <名字>[@版本]` | 卸载一个包 |
| `esc --debug <脚本.esc>` | 进断点调试：语句级单步、看变量、求值、临时断点 |
| `esc --debug <脚本> --break 3,12` | 同上，并在第 3、12 行预设断点（逗号分隔） |
| `esc --errorlang ZH-CN <脚本.esc>` | 错误消息用中文（默认 `EN-US`；也认 `--errorlang=zh-cn`、`zh`、`cn`） |
| `esc -v` / `--version` | 版本号 |
| `esc -h` / `--help` | 帮助 |

退出码：`0` 正常 · `1` 跑完了但有错误被收集（末尾会打 `[共 N 处错误]`）· `2` 参数/文件错误，或加了 `--stop-on-error` 时第一条错误 · 其余为脚本 `exit(n)` 的 n。

错误消息语言：默认英文，`--errorlang ZH-CN` 切成中文。**`line 1:2: error: ` 这个前缀永远是英文**——人读的输出仍用它标位置（`--diagnose` 走 JSON，不受影响），所以中英文只影响前缀之后的正文和末尾汇总行（`syntax FAIL: … (N issue(s))` ⇄ `语法错误: …（N 处）`）。中文模板覆盖全部 253 条错误文案；调用栈里的 `in f() (called at line 12)` 也会变成 `在 f() 里（第 12 行调用）`。VS Code 里不用手敲参数，改设置 `esc.errorLang`（`EN-US` / `ZH-CN` / `auto`）即可，波浪线和 ErrorLens 行尾提示跟着变。

出错策略：**默认攒错误**——某条语句报错就跳过它继续往下跑，最后汇总条数，退出码 1。
这样一次就能看到全部问题，而不是改一个跑一遍。加 `--stop-on-error` 回到「首错即停」。

双击运行（控制台是自己新建的）时，结束会停一下等你按回车，别的程序调起（管道、重定向）则直接退出。

## 包管理

包就是任意一个 GitHub 仓库，里面放 `.esc` 文件（一般放在 `lib/` 下）。装到 `~/.esc/pkg/`，脚本里用 `import "pkg:名字"` 引用。

```bash
esc --add janasky/EasyScript-lib          # 装最新（仓库 HEAD，版本目录叫 latest）
esc --add janasky/EasyScript-lib@v1.2     # 装指定的 tag
esc --pkg search json                      # 在包索引里搜（第一次自动下载索引，缓存在 ~/.esc/pkg/index.txt）
esc --pkg update                          # 强制刷新索引
esc --pkg list                            # 看装了哪些、每个版本有几个文件、本地记下的 sha
esc --pkg outdated                        # 哪些 latest 包有新提交（连 GitHub API 查 HEAD）
esc --pkg upgrade                         # 全部 latest 包升到最新
esc --pkg upgrade EasyScript-lib          # 只升一个（也可写 owner/EasyScript-lib）
esc --pkg remove EasyScript-lib           # 卸载（也可写 EasyScript-lib@v1.2 只删一个版本）
```

装配时会记下 `<仓库>/<版本>/.pkgmeta`（`owner` / `repo` / `ver` / `sha` / `url`）。`outdated` 就拿这个 sha 跟远端 `commits/HEAD` 比，不会重复下载整个仓库；`upgrade` 先把新包解到临时目录，成功了再把旧目录换下来，中途失败旧版本原样还在。固定 tag 装的包不参与升级，要换版本得显式 `--add owner/repo@v2.0`。

包索引是一份纯文本清单，托管在 GitHub Pages（`https://janasky.github.io/EasyScript/pkg-index.txt`，源文件是仓库里的 `docs/pkg-index.txt`）：每行 `仓库<TAB>描述<TAB>标签`，`#` 开头是注释。想把自己的包收进去改这个文件发 PR 就行；`ESC_PKG_INDEX` 环境变量可以指向别处的清单（内网或自建索引）。

落盘位置：`~/.esc/pkg/<仓库名>/<版本>/`。下载走 `codeload.github.com`，用的是系统自带的 `curl` 和 `tar`（Win10 1803+、macOS、Linux 都自带），不接任何第三方网盘。

```esc
import "pkg:EasyScript-lib"            # 自动找 <仓库>/<版本>/lib/EasyScript-lib.esc
import "pkg:EasyScript-lib" as lib     # 自己指定命名空间
import "pkg:EasyScript-lib/sub/x.esc"  # 包里的子文件，命名空间是 x
import "pkg:EasyScript-lib@v1.2"       # 指定版本（同一仓库装了多个版本时）
```

在 `<仓库>/<版本>/` 下的查找顺序：`<名字>.esc` → `lib/<名字>.esc` → `src/<名字>.esc` → `lib.esc` → `main.esc`。

不带 `as` 时和普通 import 一样：按名字自动挂命名空间（`pkg:demo` → `demo.xxx(...)`），同时把成员并进当前作用域；名字不是合法标识符（比如带 `-`）就只并入当前作用域，用 `as` 指定别名才能写命名空间。

包没装时报错会直接告诉你怎么办：

```text
line 1:41: error: package not installed: mylib (install it with: esc --add owner/repo)
```

`--build` 打包时会顺着 `import "pkg:..."` 把包里的文件一起编进 exe，所以打出来的 exe 不需要目标机器也装包。

## 目录结构

```
EasyScript/
├─ esc/            解释器：esc.cpp（unity build 入口）+ src/ 下 6 个分片、build.bat、生成的 esc.exe、assoc.bat（关联 .esc）
├─ build.ps1       构建脚本：默认 -Fast（-O1，30 秒）；-Release 走 -O2（6 分钟，发版用）
│  └─ src/         00_base（头文件/诊断/Token）、10_value（Variant/BigInt/GC/帧/类类型）、20_lexer、30_parser、40_runtime（执行/内置/包）、50_cli（LSP/命令行）
├─ tools/          merge-esc.ps1（把 6 个分片合并回单文件，zip 里带的就是合并版）
├─ lib/            38 个纯 .esc 标准库模块 + README（模块清单和写库注意事项）
├─ test/           190 个用例（145 正常 + 45 个 _error 负例）；baseline/ 是期望输出；_mods/ 是 import 用的辅助模块
├─ fuzz/           随机程序生成器（gen.js）与 Windows/Linux 驱动（run.ps1 / run.sh）
├─ lsp/            语言服务器冒烟测试（test-lsp.ps1 / test-lsp.sh）
├─ examples/       官方示例：snake.esc（贪吃蛇）、window_demo.esc（鼠标画板）
├─ bench/          性能基准：bench.esc + REPORT.md（跑分记录）
├─ vscode-esc/     VS Code 扩展源码（高亮/片段/诊断/补全/格式化/调试/跳转/图标）和打包好的 esc-0.9.33.vsix
├─ run_all.bat     跑全部用例（转发到 run_all.ps1，每例 5 秒超时）
└─ run_all.ps1     真正的跑测逻辑，结果写 _run\
```

装一次 `.esc` 关联（双击脚本直接跑）：`esc\assoc.bat`，取消用 `esc\assoc.bat -Remove`。

## 语法

### 注释

```esc
# 行注释

/*
   块注释，可跨行
*/
```

块注释**支持嵌套**，按层配对：`/* a /* b */ 还在 a 里 */` 整段被跳过，三层也认。没闭合报 `unclosed /* block comment`；多出来的 `*/` 报 `stray '*/' (no matching /*)`，并把箭头指到那个 `*/` 上。

### 变量与类型

```esc
int n = 42
float f = 3.14          # 浮点
chr c = 'A'             # 单个字符
str s = "你好"           # 字符串
bool ok = true          # bool 就是 int 的别名，值仍是 1/0
array a = {1, 2, 3}     # 数组
dict d = {"k": 1, 2: "b"}   # 字典（数字键按文本存，d[2] 和 d["2"] 是同一个）
ptr p = &n              # 指针
var v = 1 + 2           # 自动推断，等同于 int
const int LIMIT = 5     # 常量，再赋值/自增会报错
null                    # 空值 / 空指针
```

类型名就是上面这些关键字：`int` `float` `chr` `str` `array` `dict` `ptr` `void`（`void` 只能当返回类型）。
`let` 也是声明关键字，作用和 `var` 一样。

`any` 是「不检查类型」的动态类型，声明时和 `var` 一样，但能写在参数、返回类型、泛型实参的位置上（那些地方写 `var` 不行）：

```esc
any x = 5
x = "换成字符串也可以"          # 换类型不报错
print(type(x))                  # str

func id(any v) -> any { return v }     # 参数和返回值都不检查
array<any> xs = {}                     # 容器里什么都放
xs.push(1)
xs.push("s")
dict<str, any> d = {}

func brief(any v) -> str {
  return switch (type(v)) {            # 运行时按类型分派
    case "int": "整数"
    case "str": "字符串"
    default: type(v)
  }
}
```

`any` 不给初值时和 `var` 一样取 `0`；泛型约束写 `T: any` 表示不设约束（和以前一样）。
想看手上这个值到底是什么类型，用 `type(x)` / `typeof(x)`（同一个函数），返回 `int` `float` `str`
`chr` `array` `dict` `func` `ptr` `decimal` `gen` `null` 或类名。

`string` 是 `str` 的别名，两种写法随便混用；一行还能声明多个变量，共用同一个类型：

```esc
string s = "abc"          # 和 str s = "abc" 完全等价
int a = 1, b = 2, c       # c 没写初值，按类型给默认值（int → 0）
int c, d                  # 全都不写初值也行，两个都取默认值
int c, d = 3, 4           # 右值比名字多：按顺序一一对应 → c=3 d=4
float x = 1.5, y = 2.5
str t = 123, u = 456      # 都转成字符串
array p = {1}, q = {2, 3}
var u, v = pair()         # 右边只有一个数组 → 按位置解构（见「解构」）
int a, int b = pair()     # 每个名字都可以再写一遍类型
str s, int n = {"ok", 3}  # 各按自己的类型转换 → s="ok" n=3
```

一行里的名额分配规则：名字 N 个、给的初值 M 个时——`M == N` 一一对应；`M == 1` 且那个值是数组就按位置解构；
`M < N` 前面的按顺序拿值、剩下的给类型默认值（`int` 0、`float` 0.0、`str` 空串、`chr` 空字符、`array`/`dict` 空容器、`ptr` 空指针）；
`M > N` 直接报 `declaration has N names but M values`，不偷偷丢掉多的。

类型名后面加个 `?` 表示这个变量允许 `null`，不做强制转换（适合类 / 结构体变量、可能没值的场景）：

```esc
int? n = null
print(n ?? 9)        # 9
str? s = "abc"
print(s ?? "none")   # abc
int? y = 5
print(y + 1)         # 6
```

`?` 能写在**变量、函数参数、返回类型、类/结构体字段**四个位置上：

```esc
func maybe(int n) -> int? {    # 返回类型可空：不满足条件就 null
    if n < 0 { return null }
    return n * 2
}
print(maybe(5))      # 10
print(maybe(-1))     # null

func pick(str? a, str? b) -> str {   # 参数可空：调用方直接传 null
    if a != null { return a }
    return b
}
print(pick(null, "y"))   # y

class Box {
    int? n = null            # 字段可空
    str? tag                 # 没写初值就是 null（不是 "" 也不是 0）
    func get() -> int? { return this.n }
}
var b = Box()
print(b.n)           # null
print("[", b.tag, "]")   # [ null ]
```

变量同理：`int? a` / `str? b` 没写初值都是 `null`，`print(a == null)` 得 `true`。

类 / 结构体变量也能可空（0.39.0 起）：`Box? b = null` 和 `Box? b = Box()` 都行，类型名后那个 `?` 就是「允许 null」。

类变量不写初值也是合法的（0.39.0 起）：`Point p` 直接按字段声明的初值造一个实例，不用再写 `= Point()`；
如果这个类的 `init` 有必填参数，会提示 `Q has init with 1 required argument(s), write Q q = Q(...)`，不会静默给个空对象。

没写 `?` 的参数传 `null` 仍是老行为（按类型默认值，`int` 收 0），不会报错。

`null` 只和 `null` 相等：`null == 0`、`null == ""`、`null == {}` 都是 `0`（不搞隐式转换），
而且 `null` 只能比 `==` / `!=`，比大小直接报错。

转换：`int(x)` `float(x)` `str(x)` `chr(65)` `ord("中")`（取 UTF-8 首字符的码点）。

### 别名（using 别名 replace 目标）

`using` 给一个已有的名字起个外号：之后两个名字指的是同一份东西，读谁写谁都落在目标上。

```esc
int total = 10
using sum replace total
print(total, sum)          # 10 10
sum = sum + 5
print(total, sum)          # 15 15

var arr = {1, 2}
using lst replace arr
lst.push(3)
print(arr)                 # [1, 2, 3]

func double(int x) -> int { return x * 2 }
using twice replace double
print({1, 2, 3}.map(twice))   # [2, 4, 6]
```

- 别名不复制值、也不是新变量：它只是查找时换一个名字。
- 目标可以是变量、函数、内置函数，也可以是 `str` / `int` / `float` / `chr` 这类转换。
- 可以连起来：`using b replace c` 再 `using a replace b`，`a = 9` 最终写到 `c`。
- 查找永远先认真名，真名找不到才走别名，所以同名局部变量能盖住别名。
- `别名++`、`别名.push(...)`、`&别名` 传给引用参数，都写回目标。
- 自己指自己、或互相指成环（`a → b → a`）会报错。
- `print` / `input` 是语句关键字（不是函数），不能当别名目标。

### 类型别名（type 新名 = 老类型）

`using` 是给「名字」起外号，`type` 是给「类型」起外号。之后声明、构造都用新名写：

```esc
type Score = int
Score s = 90
s = s + 5
print(s)             # 95

type Name = str
Name n = "hi"
print(n)             # hi

class Point {
    int x = 0
    init func(int a) { x = a }
}
type P = Point
P p = P(7)
print(p.x)           # 7
print(type(p))       # Point（真名，别名不改变实际类型）
```

- 目标必须是已知类型：内置类型（`int` `float` `str` `chr` `array` `dict` `ptr` `void`）或已声明的 `class` / `struct`。
- 不是类型就报 `xxx is not a type, cannot alias it`，不会悄悄当成变量。
- `type(x)` 这个内置函数不受影响：只有 `type IDENT = 类型` 这个形状才当类型别名。
- 别名可以一层层套：`type A = B`、`type B = int`，最终都落到 `int`。

### 字面量

```esc
123  1_000               # 整数（十进制，`_` 只是分隔）：也认 0x1F / 0o17 / 0b1010
3.14  1e-3                # 浮点
'a'                       # 字符
"文本\n换行"                # 字符串，支持 \n \t \r \0 \\ \' \" \a \b \f
f"和 {name} 拼接"           # f-string：花括号里是表达式
f"{x:.2f} {n:x} {p:%} {k:05d}"   # 带格式：精度 / 十六进制 / 百分比 / 补零，也认 ,（千分位）和 <8.2f（左对齐）
f"{{字面量花括号}}"          # 两个花括号 = 一个花括号
r"原样 \n 不转义"           # r-string：反斜杠不处理（写正则、Windows 路径方便）
true  false               # 布尔字面量：内部还是 1/0（bool 就是 int 的别名），打印成 true/false

{1, 2, 3}   [1, 2, 3]    # 数组字面量（花括号、方括号都行）
{"a": 1}     ["a": 1]     # 字典字面量，空数组写 [] 或 {}
```

### 整数不封顶

`int` 没有上限（和 Python 一样）：在 64 位范围内走快路径，一旦算出去就自动升成任意精度，
结果落回 64 位范围又降回来。用户看到的始终是一个 `int`，`typeof` 也是 `"int"`。

```esc
print(2 ** 128)                       # 340282366920938463463374607431768211456
print(9223372036854775807 + 1)        # 9223372036854775808
print(123456789012345678901234567890) # 字面量也能直接写这么长
print(str(2 ** 1000).len())           # 302 位
```

加减乘、整除、取模、幂、位移、位运算（含负数补码）、比较、`abs`、`int()` 都按任意精度走：

```esc
int a = 2 ** 100
print(a / 7)          # 181092942889747057356671886482
print(a % 7)          # 2
print(1 << 100)       # 1267650600228229401496703205376
print(~(-5))          # 4
print(0 - a < a)      # true
```

这里只放宽了「大小」：`/` 仍是整除、`%` 的符号仍跟被除数、`>>` 对负数是算术右移，和原来的
语义一致。只有上限保护——单个整数超过约 126 万位十进制会报 `integer too large`，免得
`2 ** 100000000` 直接把内存吃光。

### 运算符

| 类别 | 写法 |
|---|---|
| 算术 | `+ - * / % **`（`**` 是幂） |
| 比较 | `== != < > <= >=`，可以链着写：`1 < x < 5` 等价于 `1 < x && x < 5` |
| 归属 | `x in 数组` · `key in 字典` · `子串 in 字符串` · `n in 1..5`（区间，`..` 右开 / `..=` 右闭），值是 `true`/`false`（内部就是 1/0）；取反两种写法都行：`x not in xs`（`not` 在 `in` 前面）、`x is not A`（`not` 在 `is` 后面） |
| 类型 | `o is A` 判运行时类型（子类算）；`x is array<int>` 判内置类型（只看外层）；`o is not A` 取反 |
| 正则 | `s =~ 模式` · `s !~ 模式`（等价于 `reMatch`，中文按字符） |
| 逻辑 | `&&`（与）· `\|\|`（或）· `!`（非），都短路（`&&` `\|\|` 不支持重载，`!` 可以）；另有等价的 `and` `or` `not` |
| 位运算 | `<< >> & \| ^ ~` |
| 三元 | `cond ? a : b` · `cond ?: b`（Elvis：cond 是 null 才取 b） |
| 空合并 | `a ?? b`（a 是 null 才取 b）· `a ??= b`（a 是 null 才写 b） |
| 安全导航 | `o?.x` `o?.m(...)` `a?[i]`（`o` 是 null 时整段给 null，不报错，实参也不求值；链上任何一环是 null，后面的 `.x` / `[i]` / 调用一律跳过；写在**赋值左边**也照样短路：`n?.a = 5`、`n?.a.b = 1`、`n?.x += 1`、`n?.x ??= 5` 对 null 都是安静跳过） |
| 类型判断 | `o is 类名`（子类也算，值是 1/0；`null` 恒为 0） |
| 多重赋值 | `a, b = 1, 2` · `a, b = b, a`（右边全部算完再一起写）· `x, y = pair()`（右边是数组就按位置解构）· `(a, b) = pair()` · `(a, b = 9) = pair()`（元素不够用默认值） |
| 管道 | `x \|> f`（等价 `f(x)`，可链式；右侧可带额外实参 `x \|> f(10)` → `f(x, 10)`；右侧可以是用户函数、函数值变量或内置函数 `5 \|> sqrt`） |
| 非破坏更新 | `o with {字段 = 值}` · `d with {"键": 值}`（返回副本，原对象不变，可链式） |
| 赋值 | `= += -= *= /= %= ??= <<= >>= &= \|= ^=` |
| 自增 | 后缀 `i++` `i--`（先用再加）和前缀 `++i` `--i`（先加再用）都支持 |
| 取址/解引用 | `&x` `*p` |
| 下标/切片 | `a[i]` · `a[st:en]` · `a[st..en]`（end 不含，负数从尾部算，`a[..]` 取全） |

除法按 C++：两边都是整数就是整除，任一边是 float 结果才是浮点。

`and` / `or` / `not` 和 `&&` / `||` / `!` 是同一套东西，优先级和短路行为完全一致，随便挑一种写：

```esc
bool a = true
bool b = false
print(a and b, a or b, not a)      # false true false
print(b and panic("不会执行"))      # 短路：右边不求值
```

行尾写 `\` 表示下一行接上（长表达式折行用）：

```esc
int total = 1 + \
    2 + \
    3          # → 6
```

`|>` 管道把左边塞进右边函数的第一位实参，读起来是「数据往右流」，可以一路串下去：

```esc
func inc(int x) -> int { return x + 1 }
func dbl(int x) -> int { return x * 2 }
func addto(int x, int y) -> int { return x + y }

print(3 |> inc)              # 4      等价 inc(3)
print(3 |> inc |> dbl)       # 8      等价 dbl(inc(3))
print(3 |> addto(10))        # 13     等价 addto(3, 10)

let sq = func(x) { return x * x }
print(5 |> sq)               # 25     右边可以是函数值变量
```

内置函数也能直接接在管道右边，不用手写括号套娃：

```esc
print(5 |> sqrt)             # 2.2360679775
print(100 |> sqrt |> sqrt(2))   # 3.16227766017，逐级套
print({1, 2, 3} |> len)      # 3
print("abc" |> upper)        # ABC
```

右边不是函数也行——左边的值有同名**方法**时按方法调（左边是接收者，不当实参），
所以数组方法能一路串起来，不用写 `xs.map(f).filter(p)`：

```esc
array xs = {1, 2, 3}
func sq(int x) -> int { return x * x }
print(xs |> map(sq))                     # [1, 4, 9]
print(xs |> filter(func(int x) { return x > 1 }))   # [2, 3]
print(xs |> map(sq) |> len)              # 3
print(xs |> sum)                         # 6
```

查找顺序是：用户自己写的函数（有函数体，覆盖内置名的也算）→ 左边值上的方法 →
内置函数 / 函数表（含用户覆盖内置名的情况）→ 函数值变量。
方法排在内置前面，是因为内置也注册在函数表里：`xs |> sum` 该按数组方法算，
而不是拿内置的 `sum(arr)` 去凑。

### 0.41.0 新增库：window（开窗口）与 game（游戏服务）

解释器新增一族 `win*` 内置函数，`lib/window.esc` 与 `lib/game.esc` 是它们的封装。
Windows 走 Win32 GDI；Linux 从 0.62.0 起走 X11（**运行期 dlopen `libX11`，不引入编译依赖**，有 `libXft` 就能画中文，没有就退到 core font 只画 ASCII）。macOS 上 `window.open()` 返回 0，其余窗口函数安静地什么都不做，脚本照样能编能跑。

```esc
import "../lib/window.esc"

if window.open("我的窗口", 640, 480) == 0 {
    print("开不了窗口")
    exit(1)
}

while window.poll() {                      # 条件本身就是「窗口还开着」
    window.clear(window.rgb(18, 20, 26))
    window.rect(20, 20, 120, 60, window.hex("#22cc88"))
    window.text(30, 100, "你好 EasyScript", window.rgb(255, 255, 255), 18)
    window.circle(400, 200, 60, window.rgb(220, 80, 60))
    window.line(0, 400, 640, 400, window.rgb(90, 110, 140))
    window.flip()                          # 双缓冲：画完一帧才上屏，不闪
    sleep(1.0 / 60.0)
}
```

`window` 接口：

| 函数 | 说明 |
|---|---|
| `rgb(r,g,b)` / `hex("#ff8800")` | 颜色，统一成 `0xRRGGBB` 整数；`hex` 接受 `#f80` 三位写法 |
| `supported()` | 当前平台有没有真窗口（Windows 恒 1；Linux 看能不能 dlopen `libX11` 与 `$DISPLAY`；macOS 0），先用它判断再决定要不要画 |
| `open(标题, 宽, 高)` | 开窗（固定尺寸），成功 1、失败 0（没有显示环境时也是 0）|
| `poll()` | 抽系统消息，返回窗口是否还开着 |
| `close()` / `closed()` | 关窗 / 查询是否已被关掉（点窗口 X 也算）|
| `clear(色)` `rect(x,y,w,h,色)` `line(x1,y1,x2,y2,色)` `thickLine(...,粗)` `circle(cx,cy,r,色)` `text(x,y,文本,色,字号)` | 画图，全画在后台缓冲里 |
| `flip()` | 把后台缓冲刷到窗口（一帧一次）|
| `key(键码)` `keyCode("esc")` / `K_ESC` `K_A` `K_0` 等 | 键盘，按住期间返回 1；`keyCode` 认 `esc` `space` `left` `a` `f5` 这类名字 |
| `mouseX()` `mouseY()` `mouseDown()` `click()` | 鼠标；`click()` 读一次就清，不会重复触发 |
| `width()` `height()` `time()` `fps()` | 窗口尺寸、开窗至今的秒数、最近半秒实测帧率 |

`game` 建在 window 之上，给精灵、矩形碰撞、网格、计分、计时和帧循环：

```esc
import "../lib/window.esc"
import "../lib/game.esc"

window.open("精灵", 480, 480)
Sprite s = Sprite(100, 100, 32, 32, window.rgb(0, 200, 120))
s.setSpeed(3, 2)
Score sc = Score()

game.run(func() {                          # 一直跑到窗口被关掉
    window.clear(window.rgb(12, 14, 20))
    s.moveClamped(window.width(), window.height())   # 撞边就停住
    s.draw()
    sc.add(1)
    sc.drawText(10, 10, window.rgb(230, 240, 250), 16)
}, 60)
```

| 类 / 函数 | 说明 |
|---|---|
| `Sprite(x, y, w, h, 色)` | 字段 `x y w h color vx vy alive`；`move()` `moveClamped(w,h)` `setPos` `setSize` `setSpeed` `hit(另一个)` `hitAt(px,py)` `draw()` `drawFrame(粗)` `centerX` `centerY` |
| `Grid(cols, rows, 格子px, 原点x, 原点y)` | 格子坐标 ↔ 像素：`px()` `py()` `colAt()` `rowAt()` `inside()` `width()` `height()` `drawLines(色)` |
| `Score()` | `add(n)` `reset()` `drawText(...)`，字段 `score` / `best` |
| `Timer()` | `start()` `stop()` `elapsed()` `running()`，单位秒 |
| `game.run(update, 目标帧率)` | 主循环：poll → `update()` → flip → sleep；`update` 里调 `window.close()` 就能退出 |
| `game.overlap(...)` `game.hitPoint(...)` `game.distance2(...)` | 纯矩形几何，不画东西 |
| `game.keyDir()` | 方向键或 WASD，返回 0 上 / 1 右 / 2 下 / 3 左，没按返回 -1 |
| `DIR_UP` `DIR_RIGHT` `DIR_DOWN` `DIR_LEFT`、`game.oppositeDir`、`game.randomInt(lo, hi)` | 方向常量与随机 |

两个完整例子在 `examples/`：

```powershell
esc examples\snake.esc          # 贪吃蛇：方向键转向、空格暂停、R 重开
esc examples\window_demo.esc    # 鼠标画板：按住左键涂，1/2/3 换色，C 清屏
```

### 0.40.0 新增语法

一批「解构、展开、切片、循环、异常当值」的写法：

```esc
# 1 多行字符串：""" 里换行和缩进原样保留（插值照样生效）
var ml = """第一行
  第二行"""
print(ml.len())          # 9

# 2 切片步长 a[起:止:步]，负数倒着走
array a = {1, 2, 3, 4, 5, 6}
print(a[0:6:2])          # [1, 3, 5]
print(a[::-1])           # [6, 5, 4, 3, 2, 1]
print("abcdef"[::2])     # ace

# 2b 切片也能用 .. 分隔（和 : 完全等价，省略起点/终点都一样）
print(a[..])             # [1, 2, 3, 4, 5, 6]  全切片
print(a[..2])            # [1, 2]
print(a[2..])            # [3, 4, 5, 6]
print(a[1..3])           # [2, 3]
print("abcdef"[1..4])    # bcd

# 3 调用展开 f(...xs)：数组按元素铺开成实参
func add3(int x, int y, int z) -> int { return x + y + z }
print(add3(...{1, 2, 3}))    # 6
print(max(...{5, 2, 9}))     # 9

# 4 字典展开 {...d} 与合并：+ 合出新的、- 按键删，都不动原来的
var base = {"x": 1, "y": 2}
print({"y": 9, ...base, "z": 3})    # {y: 2, x: 1, z: 3}
print(base + {"y": 9})              # {x: 1, y: 9}
print(base - {"x": 1})              # {y: 2}
print({...base, ...{"z": 3}})       # {x: 1, y: 2, z: 3}：纯展开按字典给回来

# 5 解构：数组按位置、字典按 key，可以嵌套；缺键给 null
let [p, [q, r]] = {1, {2, 3}}       # p=1 q=2 r=3
let {"k": kv} = {"k": 7}            # kv=7
let {host, port} = {"host": "x"}    # port=null，不报错

# 6 安全下标 a?[i] / 安全调用 f?.(…)：左边是 null 就直接给 null
var nul = null
print(nul?["k"])         # null
print(nul?[0])           # null
print(nul?.a[0].b)       # null：链上出 null 之后的下标/字段/调用全跳过
funcref cb = null
print(cb?.(1))           # null（实参不求值）；cb 不是 null 时就是普通调用 cb(1)
x?.v = 5                 # 安全写：x 是 null 时整条赋值静默跳过
(ax, bx) = {1, 2}        # 括号形式的多重赋值，和 ax, bx = {1, 2} 等价
(cx, dx = 9) = {1}       # 元素不够时用默认值补：cx=1、dx=9

# 7 参数解构：形参写成模式，按顺序摊成多个形参
func area([w, h]) -> int { return w * h }
print(area(3, 4))        # 12
class Calc { func mul([u, v]) -> int { return u * v } }
print(Calc().mul(5, 6))  # 30

# 8 repeat n / loop：不需要维护计数器和条件
int s = 0
repeat 3 { s += 1 }      # 3
loop { s += 1; if s >= 5 { break } }

# 9 try 当表达式：块里写一个表达式，命中哪边取哪边的值
print(try { 1 + 1 } catch e { 0 })        # 2
print(try { panic("x") } catch e { 99 })  # 99

# 10 小尾巴
array xs = {1}
xs.append(2)             # push 的别名：等价 xs.push(2)
print(clamp(9, 0, 5))    # 5
print(clamp(-3, 0, 5))   # 0
```

`repeat` / `loop` 不是保留字，函数名、方法名照样能用（`"ab".repeat(3)` 不受影响）。

### 0.33.0 新增语法

一批「以前报语法错」的写法现在都能用：

```esc
print(0o17, 0b1010, 0x1F)          # 八进制 / 二进制 / 十六进制字面量：15 10 31

var p = null
p ??= 5                             # 空合并赋值：p 是 null 才写 5
p ??= 9                             # → 5（已经有值，不动）
print(null ?: 7, 3 ?: 7)            # Elvis：null 才取右边 → 7 3

print(0..5)                         # 区间当值：当场展开成数组 [0, 1, 2, 3, 4]
print(0..=5, 0..10:2)               # 右闭 [0..5]；:2 是步长 → [0, 2, 4, 6, 8]
print(0..10 step 3)                 # step 另一种写法 → [0, 3, 6, 9]
for x in 0..10:2 { print(x) }       # for 里也能直接带步长
var r = 2..6                        # 区间能存变量，能 len() / 下标
```

`switch` 能当表达式用，`case` 后面能跟 `when` 守卫；`case` 也能整个省掉，直接写 `when` 条件（纯条件分支，按顺序取第一个成立的）：

```esc
var n = 7
print(switch (n) { case 1: "one" case 2..9: "many" default: "?" })   # many
print(switch (n) { case 7 when n > 5: "big" default: "small" })      # big
print(switch (n) { when n > 9: "huge" when n > 5: "big" default: "small" })   # big
```

语句式 `switch` 一样能写裸 `when`：

```esc
switch n { case 1: print("one") when n > 5: print("big") default: print("small") }
```

`case is 类型` 按运行时类型分派（子类算父类，`is` 后面能写内置类型），后面跟一个名字就把命中的值绑到这个分支里：

```esc
class Shape { }
class Circle extends Shape { int r = 2 }

func area(Shape sh) -> int {
  return switch (sh) {
    case is Circle c: c.r * c.r * 3      # c 就是那个 Circle，出分支就没这个名了
    case is Shape: 0                     # 父类兜底写在子类后面
    default: 0
  }
}

var xs = {1, 2, 3}
print(switch (xs) { case is array: "数组" default: "别的" })    # 数组
print(switch (xs) { case is dict: 1 default: 0 })              # 0
```

语句式 `switch` 也一样支持，`case when 条件:` 是 `when 条件:` 的等长写法（`case` 后直接跟 `when` 就不再比值，纯按条件选）。

`throw` 也能当表达式（写在 `?:` / `??` / 运算的右边）：

```esc
try { print(1 + (throw "bad")) } catch (str e) { print(e) }   # bad
```

`if let` 一步做完「取值 + 判 null + 绑定」：

```esc
var d = {"a": 1}
if let a = d["a"] { print(a) } else { print("none") }   # 1
if let b = d["zz"] { print(b) } else { print("none") }  # none
```

`...` 展开数组 / 字典键值 / 字符串字符：

```esc
var x = {1, 2}
print({...x, 3})        # [1, 2, 3]
print({..."ab", "c"})   # [a, b, c]
```

推导式：单变量给元素，双变量给「下标（字典是键）+ 值」，后面可以跟 `if` 过滤，源可以是数组、字典或字符串：

```esc
print({x * 2 for x in 0..4})                   # [0, 2, 4, 6]
print({x for x in 0..8 if x % 2 == 0})         # [0, 2, 4, 6]
print({k + "=" + str(v) for k, v in d})        # [a=1, b=2]
print({i + ":" + str(x) for i, x in {5, 6}})   # [0:5, 1:6]
print({c for c in "abc" if c != "b"})          # [a, c]
print({{y * 2 for y in {1, 2}} for z in {1}})  # 嵌套：[[2, 4]]
```

循环变量只在推导式内部有效，外层同名变量跑完还是原值：

```esc
int x = 99
print({x + 1 for x in {1, 2, 3}})   # [2, 3, 4]
print(x)                            # 99
```

字典推导：写 `{键: 值 for …}`（键按字符串存，和 `d[1]` / `d["1"]` 同一个键）：

```esc
dict base = {"a": 1, "b": 2}
print({k: v * 2 for k, v in base})            # {a: 2, b: 4}
print({k: v for k, v in base if v > 1})       # {b: 2}
print({u: base[u] + 10 for u in {"a", "b"}})  # {a: 11, b: 12}
```

`with` 拿一份副本改字段/键，原对象不动（对象只能改已有字段，字典可以新增键，可以连着写）：

```esc
Pt q = p with {x = 9}          # 新对象，p 还是原样
dict d2 = d with {"c": 3}      # 新字典，d 还是原样
Pt r = p with {x = 1} with {y = 2}
```

类这里补了几种写法：嵌套类（登记成 `Outer.Inner`）、`abstract func` 抽象方法、
`int|str` 联合类型形参、`T: any` 泛型约束：

```esc
class Outer {
    int v = 1
    class Inner {
        int w = 2
        func sum() -> int { return this.w }
    }
}
print(Outer.Inner().sum())          # 2

abstract class Shape {
    abstract func area() -> int
    func label() -> str { return "shape" }
}
class Sq : Shape {
    int a = 0
    init func(int side) { this.a = side }
    func area() -> int { return this.a * this.a }
}
print(Sq(4).area(), Sq(4).label())  # 16 shape

func uni(int|str x) -> str { return "u:" + str(x) }
print(uni(1), uni("s"), uni(2.5))   # u:1 u:s u:2.5

func anyT<T: any>(T x) -> str { return str(x) }
print(anyT(1), anyT("s"))           # 1 s

class Bag<T> {                      # 方法体里 T 可以直接当类型用（0.36.0 起）
    func peek(T fallback) -> T {
        T v;                        # 先声明，值默认 null
        T w = fallback              # 也可以直接给初值
        foreach T x in {fallback}:  # foreach 里变量前可以写类型
            v = x
        return w
    }
}
print(Bag<int>().peek(8))           # 8
```

几处边界：类里写字段既可以是 `int v = 1`，也可以是 `var v = 1`；继承 `class Sq : Shape`
和 `class Sq extends Shape` 两种写法都认（0.34.0 起）；`case ... when` 在语句式 `switch` 和表达式式 `switch` 里都能用；
区间当值会当场展开，元素超过 200 万报 `range too large`；字典展开 `...d` 摊成
键、值交替的元素，要按键取值就直接写 `d`。

### 语句块

三种写法等价，可混用（0.36.0 起花括号块里面也能用缩进块，两种写法可以随便套）：

```esc
if x > 0: print("单行")          # 冒号 + 单行语句

if x > 0:                        # 冒号 + 缩进块
    print("缩进块")

if x > 0 {                       # 花括号块，块内靠换行分句
    print("花括号")
}

func f() {                       # 花括号块里再套缩进块（两种混用）
    foreach x in {1, 2}:
        print(x)
}
```

缩进宽度必须比块头那一行更深，Tab 按 4 个空格算。没加深时会直接给数字：
`':' 后面应该是一个缩进块（下一行缩进 4，和冒号那行（4）一样深或更浅；Tab 按 4 个空格算）`
（英文同理加 `--errorlang=EN-US` 看原文）。

### if / elif / else

```esc
if score >= 90 {
    print("优秀")
} elif score >= 60 {
    print("及格")
} else {
    print("不及格")
}

# else 后面直接跟 if 也可以，和 elif 等价
if score >= 90 { print("A") }
else if score >= 80 { print("B") }
else { print("C") }
```

### while / do-while / until

```esc
while i < 10 {
    i++
}

do {
    i--
} while i > 0          # 至少执行一次

until i >= 10 {         # 条件为假就一直转，等价 while !(i >= 10)
    i++
}
```

### for / foreach

```esc
for int i = 0, i < 3, i++ {      # 三段用逗号分隔
    print(i)
}
for int j = 0; j < 3; j++:       # 也可以用分号
    print(j)
for ; ; { break }                 # 三空 = 无限循环（等于 while 1）

foreach x in {1, 2, 3} {          # 遍历数组
    print(x)
}
foreach k in dict {               # 遍历字典的键
    print(k, dict[k])
}
foreach i, v in arr {             # 下标 + 值
    print(i, v)
}
for (i, v) in arr {               # 括号版写法，完全等价（0.64.8）
    print(i, v)
}
for (v) in arr { print(v) }        # 只要值也行；括号可选，不写也一样
for (int i, int v) in arr { }      # 括号里可以带类型

for i in 0..5 {                    # 区间：0,1,2,3,4（右开）
    print(i)
}
for i in 0..=5 {                   # 区间：0..5（右闭）
    print(i)
}
for i in 1..n { print(i) }         # 端点可以是变量
for i in 0..10 step 2 { print(i) }  # step 步长：0,2,4,6,8
for i in 10..0 step -3 { print(i) } # 负步长：10,7,4,1
for i in 5..0 { print(i) }          # 起点大于终点又没写 step：自动倒着走（5,4,3,2,1）

outer: for int i = 0, i < 3, i++ {   # 标签，配合 break/continue 跳层
    for int j = 0, j < 3, j++ {
        if j == 1: continue outer
        if i == 2: break outer
    }
}

for ++i, i < 5, ++i { print(i) }   # init / step 也可以是前缀自增这类表达式

for x in xs if x > 2 { print(x) }           # 过滤：只跑满足条件的元素
for k, v in dict if v >= 2 { print(k, v) }  # 数组/字典/字符串都行，字符串看的是字符
foreach c in "hello" if c != "l" { print(c) }   # h e o
```

`for … if …` 的过滤条件里能用循环变量（和推导式的 `if` 一个语义）；
数组/字典/字符串直接预筛成副本再跑，生成器先抽干再筛（上限 200000 项）。

对象也能遍历：类里写一个无参的 `iter()`，返回数组 / 字典 / 字符串 / 生成器都行，
`for x in 对象` 就迭代它的返回值（返回的还是对象就再往里拆一层，最多 8 层）。

```esc
class Countdown {
    int n = 3
    func iter() -> array {
        array a = {}
        int i = n
        while i > 0 { a.push(i)  i -= 1 }
        return a
    }
}
for x in Countdown() { print(x) }       # 3 2 1

class Bag {
    dict d = {"a": 1, "b": 2}
    func iter() -> dict { return d }
}
for k, v in Bag() { print(k, "=", v) }  # a = 1 / b = 2

class Gen {
    int n = 2
    func iter() {
        int i = 0
        while i < n { yield i  i += 1 }
    }
}
for v in Gen() { print(v) }             # 0 1（惰性，边跑边取）
```

没有 `iter()` 的对象会明确报错：`foreach needs an array, dict, a string or an object with iter()`。

循环自带一层作用域：循环变量、体内 `let` 声明的变量出了循环就没了。
`for n = 0, ...` 不写类型时，外层已有同名变量就直接改它（不是新开一个遮住）。

### switch

```esc
switch level {
    case 1, 2:                     # 一个 case 可以列多个值
        print("低")
    case 3:
        print("中")
        fallthrough                # 接着执行下一个 case
    case 4:
        print("高")
        break
    default:
        print("未知")
}
```

`case` 标签还支持区间，`..` 左闭右开、`..=` 两端都含，可以跟逗号多值混着写：

```esc
func grade(int n) {
    switch (n) {
        case 0..60: return "fail"       # 0 ≤ n < 60
        case 60..=100: return "pass"    # 60 ≤ n ≤ 100
        default: return "?"
    }
}
print(grade(59), grade(60), grade(100), grade(101))   # fail pass pass ?
```

`switch` 是语句；要拿值就用下面的 `match`。

括号可省（0.58.2）：`switch x { ... }` 和 `switch (x) { ... }` 等价，语句式和表达式式都一样。

```esc
switch n { case 1: print("one") case 2: print("two") default: print("?") }
print(switch n { case 1: "one" case 2: "two" default: "?" })
```

### match

`match 值 { 模式: 表达式 ... }` 当表达式用，整个 `match` 的值就是命中那一臂的表达式值。
一个模式可以列多个值（逗号），也可以写区间，`default`（或 `else`）兜底；都不命中又没有 `default` 就给 `null`。
臂之间用换行或 `;` 隔开，**不贯通**（不像 C 的 switch），不用写 `break`。

```esc
func tag(n) {
    return match n {
        1: "one"
        2, 3: "few"
        0..9: "digit"
        10..=99: "two digits"      # ..= 是右闭
        default: "many"
    }
}
print(tag(1), tag(3), tag(7), tag(42), tag(100))   # one few digit two digits many

print(match "b" { "a": 1, "b": 2, default: 0 })     # 2——臂体可以是任何表达式
print(match 99 { 1: "x" })                          # null
```

臂体也能写成块 `{ ... }`，块的值是**块里最后一条表达式语句**的值（前面的语句只管副作用）：

```esc
var r = match 1 {
    1: { var t = 5; t * 2 }        # 10
    default: 0
}
```

模式可以绑定变量并带守卫：`名字 if 条件: 臂体`——先把 `match` 的值绑到这个名字，再判断守卫，
守卫不成立就当这条没命中，继续往下试。绑定的名字只在那一臂里有效。

```esc
func size(n) {
    return match n {
        n if n > 100: "huge"
        n if n > 10: "big"
        n if n > 0: "small"
        default: "none"
    }
}
print(size(500), size(50), size(5), size(-1))      # huge big small none
```

模式还能做**解构**，一臂直接把容器里的东西拆成几个名字：

- `{a, b}` —— 数组按位置拆（`{a, b}` 要求至少两个元素，长度不够就不算命中）
- `{"键": v}` —— 字典按键拆（键不存在就不算命中）
- `{x, y}` 对**对象**按字段名拆（字段名就是绑定名，也能写成 `{"x": a}` 换名字）

```esc
var xs = {10, 20}
print(match xs { {a, b}: a + b, default: 0 })               # 30

var d = {"name": "Tom", "age": 20}
print(match d { {"name": nm}: nm, default: "?" })           # Tom
print(match d { {"name": nm, "age": a}: nm + "/" + a, default: "?" })   # Tom/20
print(match d { {"code": c}: c, default: "no code" })       # no code——键不存在

class Pt { int x = 0; int y = 0 }
var p = Pt()
p.x = 3
p.y = 4
print(match p { {x, y}: "(" + x + "," + y + ")", default: "?" })   # (3,4)
```

解构后面照样能跟守卫，守卫里可以直接用拆出来的名字：

```esc
print(match xs {
    {a, b} if a > b: "desc"
    {a, b}: "asc or equal"
    default: "?"
})                                                          # asc or equal
```

`match` 也可以**当语句直接写**（不取值），这时臂体是语句，不用再套 `print(...)`；
臂体要写多条语句就套一个块 `{ ... }`：

```esc
match 42 {
    1: print("one")
    0..=99: print("in range")
    _: print("other")
}
match 3 {
    _: { print("first"); print("second") }
}
```

`_` 是**通配模式**，等价 `default`，但可以写在任意位置（前面已经有臂命中就跳过）。
`case` 前缀可写可不写，`case 1:` 与 `1:` 完全等价，方便从 `switch` 迁过来：
`switch` 语句里同样支持 `case _:` 兜底。

一个臂能列**多个模式**（逗号分隔），任一命中即命中，解构也能混在列表里，
绑定只来自真正命中的那个模式：

```esc
print(match {1, 2} { {a, b}, "zz": a + b, _: 0 })          # 3
print(match {"k": 1} { {"k": v}, "zz": v, _: 0 })          # 1
print(match {1, 2} { {a, b} if a > b: "desc", "x", "y": "lit", _: "?" })   # ?
print(match 5 { 1, 2, 3..=5: "small", _: "big" })          # small
```

### yield（惰性生成器）

函数体里写了 `yield` 就是**生成器**：调用它不会执行函数体，只返回一个生成器对象；第一次
`next()` 才开始跑，跑到 `yield` 就停住，下次 `next()` 从那一行接着往下走。

```esc
func count(int n) {
    int i = 0
    while i < n {
        yield i
        i++
    }
}

var g = count(3)             # 什么都不跑
print(g.next())              # 0
print(g.next())              # 1
print(g.next())              # 2
print(g.done())              # false（还没跑完，下一次 next 才是结尾）
print(g.next())              # null
print(g.done())              # true

for v in count(3) { print(v) }   # 0 1 2，边跑边取，不预先展开
```

`for v in 生成器` 会真的一边 next 一边跑循环体，`break` / `continue` 照常管用；也可以
`print(生成器)`，这时列表要全部值，它会把生成器跑完打成 `[0, 1, 2]`。`type(生成器)` 是 `gen`。

```esc
func fib(int n) {
    int a = 0
    int b = 1
    int i = 0
    while i < n {
        yield a
        int t = a + b
        a = b
        b = t
        i++
    }
}
for v in fib(8) { print(v) }     # 0 1 1 2 3 5 8 13
```

实现在 Win32 fiber 上：生成器跑在自己的 fiber 里，`yield` 切回调用方，C++ 栈由 fiber 保留，
所以是真正的「停在半路再来」。生成器里可以再 `for in` 另一个生成器（嵌套生成器）；
方法里的 `yield` 同样是惰性生成器（`c.count()` 只造对象，`next()` 才跑），
每次 `next()` 返回后 `this` 改过的字段会写回调用方的对象 —— 那个对象在生成器存活期间不能销毁。

一个生成器只能从头走到尾一次，想重头再来就再调一次函数。

### thread（并行跑另一个脚本）

```esc
int t1 = thread("a.esc")                # 起一个独立进程跑 a.esc
int t2 = thread("b.esc", "hello")       # 多余参数按命令行参数传给子脚本（脚本里用 args 取）
print(threadRunning(t1))                # true / false：还在跑吗（顺手收掉已结束的）
print(threadWait(t1))                   # 0：阻塞等它结束，给退出码；重复调用返回同一个值
```

`thread()` 返回句柄（`>=1`），失败给 `-1`；`--diagnose --run` 试跑时不会真的起进程。

每个「线程」是一个**独立的 esc 进程**：执行状态天然隔离，输出直接进同一个控制台，跨进程拿结果走文件或 stdout 就行。
代价是每个线程一份解释器内存（几十 MB 级）、启动要重新解析脚本。要在**同一个进程里共享内存、多个核同时算同一份数据**，
用下面的 `worker`；`thread` 适合跑「另一个人写好的脚本」或需要进程级隔离的东西。

```esc
array hs = {}
for i = 0, i < 4, i++ { hs.push(thread("work.esc", str(i))) }
for h in hs { print(threadWait(h)) }
```

### worker（同进程真线程）

`thread` 是一个脚本一个进程，换进程要花几十毫秒、内存也翻倍。要**多个 CPU 核同时算同一份数据**，用
`worker`：它在本进程里开 `std::thread` 跑一个已有函数，共享函数表、类表、字符串池，不用重新解析脚本。

```esc
func sumMod(int n) -> int {
    int s = 0
    for i = 0, i < n, i++ { s = s + i % 7 }
    return s
}

array hs = {}
for k = 0, k < 4, k++ { hs.push(worker("sumMod", 250000)) }   # 立刻返回句柄
int total = 0
for h in hs { total = total + workerWait(h) }                # 阻塞到该 worker 结束
print(total)
```

| 函数 | 作用 |
| --- | --- |
| `worker("函数名", 参数…)` | 起一个线程跑它，立刻返回句柄（`>=1`）；函数不存在给 `-1` |
| `workerReady(h)` | 跑完了吗，`true` / `false`，不阻塞 |
| `workerWait(h)` / `workerWait(h, 毫秒)` | 阻塞到结束；带超时则超时后给 `nil`（线程还在跑，之后还能再等） |
| `workerResult(h)` | 不阻塞取结果，还没跑完给 `nil`（轮询用） |
| `workerCancel(h)` | 不再等它。之后的 `workerWait` / `workerResult` 一律给 `nil` |

线程之间**执行状态完全隔离**：栈帧、当前类、模块作用域、异常状态、`goto` 标签栈、GC 池全都是
`thread_local` 的，新线程自带一套干净的上下文，不会踩主线程的循环和函数调用。

要改共享数据，用这三套句柄（都在主线程造好，句柄是整数，worker 里直接用）：

```esc
var mu = lock()                  # 互斥锁（非重入）
lockAcquire(mu)
gtotal = gtotal + 1
lockRelease(mu)

var counter = atomic(0)          # 原子整数
atomicAdd(counter, 1)            # 返回加完的新值
print(atomicGet(counter))

var ch = channel()               # 阻塞队列
chanSend(ch, 42)                 # 满不需要管，无界
chanRecv(ch)                     # 没数据就等，通道关了且空了给 nil
chanTryRecv(ch)                  # 非阻塞版
chanClose(ch)
chanLen(ch)
```

`lockAcquire` 同一个线程再拿一次会**明确报错**而不是自己锁死；`lockRelease` 校验持有者，跨线程释放也报错。

子线程里的运行时错误不会再把进程带走，会回流到主线程：

```esc
func boom() -> int { return 1 / 0 }
var h = worker("boom")
try { workerWait(h) } catch e { print("caught") }   # 没在 try 里就按普通错误打印 + 计退出码
```

要留意的几条：

- **共享可变全局变量必须自己加锁**（见上面的 `lock` / `atomic` / `channel`）。只读结构（函数表、类表、常量）不用管。
- `print` 的输出可能交错，一个 worker 的多行输出不保证连在一起。
- 主线程调 `workerWait` 时是 2ms 一次的睡眠轮询，不烧 CPU，但它自己也算一个占用核。
- `workerCancel` 只是「不等了」，线程会自己跑完退出——C++ 没有安全的跨线程硬杀。
- 加速比看核数和功耗墙：这台 4 核 15W 的笔记本上 2 线程约 1.5×，4 线程满载会降频，收益反而不如 2 线程。
  真正的线性加速要等更多物理核。

### 函数

```esc
func add(a, b) -> int {
    return a + b
}

func hi(name) {                    # 不写返回类型 = 可以 return 空
    print(f"hi {name}")
}

func fib(n) -> int {               # 递归、互递归都行（函数先扫一遍登记签名）
    if n < 2 { return n }
    return fib(n - 1) + fib(n - 2)
}

func check(v) -> void {            # void：明确不返回值
    print(v)
}
```

参数可以带类型（`func f(int a)`），也可以裸名（`func f(a)`）。
函数体里的局部变量不影响外面；要改全局的就得先 `global x` 声明一下，或传 `ptr`。

`->` 后面能写 `int` `float` `chr` `str` `array` `dict` `ptr` `void`、类名/结构体名、`func`，以及 `{int, str}` 这种多返回值写法：

```esc
# 函数体只有一个表达式时，可以不写花括号，直接在 -> 类型后面跟表达式（0.58.2 起）
func dbl(int x) -> int x * 2
func fact(int n) -> int n <= 1 ? 1 : n * fact(n - 1)
func pick(array<int> xs) -> int xs[0]
print(dbl(21), fact(5), pick([7, 8]))          # 42 120 7

func isBig(int n) -> bool { return n > 10 }   # -> bool：真的变成 true/false，打印也是 true/false
print(isBig(20), isBig(3))                    # true false

func double(int x) -> int { return x * 2 }
func pick() -> func {                         # -> func：返回一个函数值
    return double
}
var f = pick()
print(f(21))                                  # 42
var arr = {1, 2}
print(arr.map(pick()))                        # [2, 4]

# -> func(...) -> T：带签名的返回类型，返回值必须是函数值、参数个数要对得上
func pick2() -> func(int) -> int {
    return double
}
print(pick2()(21))                            # 42

# -> {int, str}：多返回值，实际按数组交回，配合解构用（0.39.0 起）
func pair() -> {int, str} { return {1, "a"} }
print(pair())                                 # [1, a]
let [n, s] = pair()
print(n, s)                                   # 1 a
```

`-> void` 之外的类型都会把返回值转一下（`-> str` 转字符串、`-> bool` 转布尔）；`-> func` 原样交回函数值。
写了签名（`-> func(int, str) -> bool`）就会检查：返回值不是函数值报 `should return a non-func`，
参数个数对不上报 `declared as -> func with 2 param(s) but returned a func taking 1`；
签名里的类型只做声明、不做运行期强转（值还是 `Variant`），最后一个参数写 `...` 表示可接收不定个。

### funcref：函数值类型（`func` 的同义关键字）

`funcref` 和 `func` 是同一个类型关键字，读起来更像「一个函数引用」。变量、参数、返回类型、类字段都能写：

```esc
func add(int a, int b) -> int { return a + b }

funcref g = add                 # 变量
print(g(1, 2))                  # 3

funcref cb                      # 先声明后赋值
cb = add
print(cb(5, 6))                 # 11

func apply(funcref f, int v) -> int { return f(v) }   # 参数
print(apply((x) => x * 10, 7))                        # 70

func make() -> funcref(int, int) -> int { return add }   # 返回类型 + 签名
print(make()(2, 3))                                       # 5

class Holder {                  # 类字段
    funcref f
    init func(funcref fn) { this.f = fn }
}
func twice(int x) -> int { return x * 2 }
print(Holder(twice).f(10))      # 20
```

`funcref(int, int) -> int` 这种带签名的写法只是声明文档，不参与实参检查（和 `func(...)` 一致）。
`func` 也能同样用在变量声明位置上：`func(int) -> int h = add`。

`global` 声明的变量是**跨文件共享**的：同一份脚本 import 的所有模块、以及主文件，看到的是同一份存储。

```esc
# lib\counter.esc
global gcount = 0                  # 声明同时给初值
func bump() { gcount = gcount + 1 }
func get() -> int { return gcount }
```

```esc
import lib\counter                # 路径直接写，不加引号也行；反斜杠正斜杠都认
print(gcount)                      # 0：模块里声明的 global，主文件直接可见
bump()
bump()
print(get(), gcount)               # 2 2
global gcount = 100                # 再声明一次就重新赋值（最后执行的为准）
print(gcount, get())               # 100 100
```

`import` 的路径先按**当前工作目录**找，找不到再依次试：脚本所在目录、该目录下的 `lib/`、
exe 同级的 `lib/`、`$ESC_LIB`。同一个绝对路径只执行一次。`as` 可以给模块起名字空间：
`import "lib/json.esc" as j` → `j.encode(...)`。只写文件名（`import "math.esc" as m`）也会去 `lib/` 里找。

`pkg:` 前缀走另一个搜索根：`import "pkg:名字"` 去 `~/.esc/pkg/名字/<版本>/` 里找，
装包用 `esc --add owner/repo[@tag]`，见上文「包管理」。

别名可以用类型关键字（`import "str.esc" as str` → `str.upper(...)`）：词法层已经把 `str.`
这种形状当成员访问处理，所以 `as str`、`as array`、`as dict` 都行，不会和 `str s = "x"` 这种声明打架。

`global a, b` 可以一次声明多个；没写 `=` 时就沿用外面已有的同名值（找不到初值则是 `null`）。

lambda：`func (x) { return x * 2 }` 是表达式，可以直接当参数：

```esc
print({1, 2, 3}.map(func(x) { return x * x }))
```

lambda 也能只写表达式（0.58.2）：`func(x) -> int x * x` 等价于 `func(x) -> int { return x * x }`。

```esc
print([1, 2, 3].map(func(v) -> int v * 10))    # [10, 20, 30]
let sq = func(v) -> int v * v
print(sq(7))                                    # 49
```

也可以存进变量再调：

```esc
let twice = func(x) { return x * 2 }
print(twice(3))                    # 6

func apply(fn, v) -> int { return fn(v) }   # 函数当参数传
print(apply(twice, 5))             # 10
```

**重载**：同名函数按参数个数和类型区分，调用时自动挑最匹配的。

```esc
func show(int n) -> str { return "int" }
func show(str s) -> str { return "str" }
func show(int a, int b) -> str { return "pair" }
print(show(1), show("x"), show(1, 2))
```

参数可以带默认值（`func f(int a, int b = 10)`），不写类型的参数当兜底，重载时优先级最低。
默认值可以引用前面的参数，运行时按实参算：`func f(int a, int b = a * 2)`。

**命名实参**：调用时写 `名字 = 值`，顺序随意，没给的走默认值。

```esc
func box(int w, int h = 1) -> int { return w * h }
print(box(h = 3, w = 2))           # 6
```

方法、静态方法、构造、lambda、函数值调用都支持同一套写法：

```esc
class Point {
    int x = 0
    int y = 0
    init func(int a, int b) { x = a; y = b }
    func add(int d = 0, int e = 0) -> int { return x + y + d + e }
    static func make(int a, int b) -> Point { return Point(a, b) }
}

Point p = Point(b = 9, a = 2)              # 构造：x=2 y=9
print(p.add(e = 6, d = 5))                 # 22（x=2 + y=9 + d=5 + e=6）
print(Point.make(b = 4, a = 3).x)          # 3

func f(int a, int b = 100, int c = 200) -> int { return a + b + c }
print(f(1, c = 3))                         # 位置实参打头，命名实参跳过默认值 → 104
```

引用参数按命名重排后照样写回：`func bump(int &v) { v = v + 10 }` 调 `bump(v = n)` 会改掉 `n`。
写错名字会直接报错：`add has no param named z`、`add: param a given twice`、
`positional argument cannot follow a named one in add(...)`。内建函数（`substr` 之类）只按位置传参。

**多值返回**：`return 1, 2` 打包成数组，调用方可以直接在多声明里接住：`int a, b = f()`、`var a, b = f()`，也可以先声明再 `a, b = f()`。

```esc
func pair() -> array { return 10, 20 }
int x = 0
int y = 0
x, y = pair()
print(x, y)                        # 10 20

int a, b = pair()                  # 边声明边解构
print(a + b)                       # 30

var c, d, e = three()              # 函数返回三个也一样（three 见下面的解构一节）
```

**箭头函数**：`(x) => x * 2` 是表达式体，`(x) => { ... }` 是语句体，闭包捕获和 lambda 一样。
参数可以带类型注解（`(int v) => v * 2`，类型只做提示，不校验），表达式体也接受 `print(...)`
这类语句写法（`(v) => print(v)`，此时返回值是 `print` 的结果 0）。

```esc
print({1, 2, 3}.map((int v) => v * 10))
{1, 2, 3}.forEach((v) => print(v))
let add5 = makeAdder(5)
```

**defer**：函数里登记，函数返回（含提前 return / throw）时按后进先出执行。后面跟 `{...}` 块，也可以直接跟一条语句。

```esc
func work() {
    defer { print("最后执行") }
    defer print("倒数第二")      # 单语句写法，同样延到出口
    print("先执行")
}
```

块形式里能写多条语句，按书写顺序执行；多份 defer 之间才是后进先出：

```esc
func work() {
    defer { print("d1") print("d2") }   # 先 d1 再 d2
    defer print("d3")
    defer { print("d4") }
    print("body")
}
work()      # body / d4 / d3 / d1 / d2
```

**label / goto**：`label 名字:` 在当前位置放一个跳转落点，`goto 名字` 跳过去。两者都只能在同一块里，
或者 goto 在里层块、标签在外层块（if / while 体里往外跳）；不允许跳进内层块，也不允许跨函数跳。

```esc
int i = 0
label top:
i = i + 1
print(i)                  # 1 2 3
if i < 3 { goto top }     # goto 在 if 里，标签在顶层

goto skip
print("这句不执行")
label skip:
print("从这里继续")
```

函数里当循环用也行，标签跟着函数体走：

```esc
func total(int n) -> int {
    int s = 0
    label again:
    s = s + n
    n = n - 1
    if n > 0 { goto again }
    return s
}
print(total(4))           # 10
```

几条边界：`label` 语句本身不产生任何运行时动作，只是给 goto 一个位置；`label` / `goto` 都是普通标识符，
`int label = 7` 这种当变量名用照样合法；标签名找不到时报「goto 找不到标签 'xxx'」，并提示正确的写法。

**static 局部**：跨调用保持，同一函数的多次调用共用一份。

```esc
func counter() -> int {
    static int n = 0
    n = n + 1
    return n
}
print(counter(), counter())        # 1 2
```

**引用参数**：参数名前加 `&`，函数里改的就是调用方的变量。

```esc
func inc(int &v) -> void { v = v + 1 }
func fill(array &arr) -> void { arr.push(1) }

int n = 1
inc(n)
print(n)          # 2
```

方法上一样能用，写回的是调用方变量（不是字段）：

```esc
class Acc {
    func bump(int &v) -> void { v = v + 1 }
}
Acc c = Acc()
int m = 5
c.bump(m)
print(m)          # 6
```

实参必须是变量，传表达式会报 `argument 1 of inc must be a variable`。

**可变参数**：参数名前加 `...`，函数里拿到的是打包好的数组。`int ...xs`、`int... xs`、`...xs`（不带类型）三种写法都认。

```esc
func sumAll(int ...xs) -> int {
    var t = 0
    foreach v in xs { t = t + v }
    return t
}
print(sumAll())        # 0
print(sumAll(1, 2, 3)) # 6

func tag(str head, int... rest) -> str {   # 点紧贴类型也认；前面照常写固定参数
    return head + "#" + str(len(rest))
}
print(tag("a", 1, 2))  # a#2
```

重载里定长版本优先：有 `func f(int a, int b)` 时 `f(1, 2)` 先挑它。

**闭包**：lambda（和嵌套 `func`）按**引用**捕获定义时看得见的外层局部变量——闭包拿到的是那份存储本身，闭包改它，外层就变。

```esc
var n = 1
let inc = func() { n = n + 1
    return n }
print(inc(), inc())                     # 2 3
print(n)                                # 3

func makeCounter() {
    var c = 0
    return func() { c = c + 1
        return c }
}
let a = makeCounter()
let b = makeCounter()
print(a(), a(), b())                    # 1 2 1——每次调用 makeCounter 都有自己的 c
```

- 两个闭包捕获同一个变量时共享它：`f1` 里 `box = box + 100` 之后，`f2()` 读到的是 `105`。
- 循环里创建的闭包各自记住当轮的值（`for j in 0..3 { fns.push(func() { return j * 10 }) }` 得到 0/10/20；
  `while` / `do` 体里 `let` 出来的也一样）：每轮迭代会给循环变量、以及被闭包拿走的 `let` 换一份新存储。
- `global` 变量本来就只有一份，闭包里读写的就是全局那份。
- 捕获不用写 `&x`，也没有单独的捕获列表。

**泛型**：函数名、类型后面可以写 `<T>`。值是动态类型，但**同一次调用的实参类型会被校验**：
同一个 `T` 收到的实参必须是同一种类型（`int`/`float` 都算 `num`，`null` 当通配不参与绑定），
`array<T>` / `dict<K, T>` 里的元素也一起查。不一致就报 `generic T was ... but got ...`。

```esc
func maxOf<T>(T a, T b) -> T {
    if a > b { return a }
    return b
}
print(maxOf(3, 7), maxOf("a", "z"))        # 7 z

func firstOf<T>(array<T> xs) -> T { return xs[0] }
print(firstOf({10, 20}))                    # 10
```

`<T>` 写在变量声明上也行，纯标注：`array<int> nums = {4, 5}`、`dict<str, int> m = {"a": 1}`。

因为 `<T>` 不会被当成具体类型，它天然是**兜底重载**：同时有 `func pick(int, int)` 和 `func pick<T>(T, T)` 时，`pick(1, 2)` 挑具体那个，别的类型才落到泛型版本。

```esc
func same<T>(T a, T b) { return 1 }
print(same(1, 2.5))    # ok：int 和 float 都算 num
print(same(1, "a"))    # error: same: generic T was num (from a), but got str for b
```

**单态化**：实参能推出全部 `T` 时，这个**类型组合**会有自己的一份专门函数体，`T` 换成具体类型
（`int` / `float` / `str` / 类名 …）。同一组合只生成一次，之后同类型调用直接复用这份实例（不再重复替换 token、不再构造绑定表，
也不每次拷贝函数定义）；`--profile` 里能分别看到 `sum2<int>`、`sum2<str>` 各算各的耗时。
所以函数体里 `T` 能当类型名用，可以声明变量：

```esc
func sum2<T>(array<T> xs) -> T {
    T s = xs[0]                    # T 已经换成 int / float / str
    int i = 1
    while i < xs.len() {
        s = s + xs[i]
        i++
    }
    return s
}
print(sum2({1, 2, 3}))            # 6
print(sum2({1.5, 2.5}))           # 4
print(sum2({"a", "b"}))           # ab

class Dog { str nm = "wang" }
func pick<T>(array<T> xs) -> T {
    T one = xs[0]                  # 这里 T 换成 Dog
    return one
}
print(pick({Dog()}).nm)            # wang
```

`T` 同时收到 `int` 和 `float` 时算类型不一致到无法定死，这次调用不特化（退化成动态版）；
推不出 `T`（比如 `func f<T>()` 又没有参数提到它）会明确报 `cannot infer T`，不会带着一堆
`undefined var` 往下跑。类型对不上时也一样，只报一条清楚的一致性错误。

**显式类型实参**：不想让解释器推，或者确实推不出来时，在调用点把类型写出来：

```esc
func first<T>(array<T> xs) -> T { return xs[0] }
print(first<int>({1, 2, 3}))      # 1
print(first<str>({"a", "b"}))     # a
print(first<int>({"a"}))          # error: first: generic T was num (from the declared type argument), but got str for xs[0]
print(first<int, str>({1}))       # error: first takes 1 type argument(s), but 2 given
```

括号里可以嵌套：`f<array<str>>(x)`、`f<dict<str, int>>(x)`；写死的类型和实参对不上会在调用点就报错，
不会带着错的 `T` 往下跑。

**泛型类 / 结构体**：类名后写 `<T>`，用到时按实参造一份具体类 —— `Box<int>` 和 `Box<str>`
是两份独立的类，字段类型、方法体、`is` 判断各管各的：

```esc
class Box<T> {
    T v
    init func(T x) { this.v = x }
    func get() -> T { return this.v }
    func same(T x) -> bool { return x == this.v }
}
Box<int> a = Box<int>(5)
Box<str> b = Box<str>("hi")
print(a.get(), b.get())          # 5 hi
print(b.same("hi"), b.same("no"))  # true false
print(b is Box<str>, b is Box<int>)  # true false

struct Stack<T> {
    array<T> items
    func push(T x) { this.items.push(x) }
    func top() -> T { return this.items[this.items.len() - 1] }
}
Stack<int> st = Stack<int>()
st.push(3)
st.push(9)
print(st.top(), st.items)         # 9 [3, 9]
```

`<T>` 能出现在任何类型位置上：字段类型、参数类型、`->` 返回类型（`-> Box<int>`）、
`is Box<str>`、嵌套（`Nest<Box<int>>`）。泛型类里没写初值的 `array<T>` 字段给的是空数组。

**泛型方法**：类里的方法可以有自己的一套 `<T>`，每次调用按实参各推一份，和顶层泛型函数一样：

```esc
class Util {
    func id<T>(T x) -> T { return x }
    func pair<T>(T a, T b) -> array { return {a, b} }
}
Util u = Util()
print(u.id(7), u.id("k"), u.pair(1, 2))   # 7 k [1, 2]
```

方法里的 `T` 也能当类型名用于局部变量（`T y = x`）。

**泛型约束**：`<T: 类型|类型|...>` 给类型参数划白名单，实参推断出来的类型不在里面就报错，
不会带着错类型硬跑下去。函数、方法、类模板都支持：

```esc
func mx<T: int|float>(T a, T b) {          # 只收数字
    if (a > b) { return a }
    return b
}
print(mx(3, 7), mx(2.5, 1.5))              # 7 2.5
print(mx("a", "b"))                        # error: mx: T must be int|float, got str

class NumBox<T: int|float> {
    T v
    init func(T x) { this.v = x }
}
print(NumBox<int>(5).v)                    # 5
print(NumBox<str>("x").v)                  # error: NumBox: T must be int, got str
```

白名单里能写 `int` `float` `chr` `str` `array` `dict` 和自定义类名，用 `|` 隔开。
两条放宽：写 `int` 也收 `bool`，写 `float` 也收 `int`（int 能进 float）。不写约束就是不加检查。
推不出类型（比如参数里没提到它）时照旧按 `cannot infer T` 处理。

一个已知限制：泛型类里的方法**别用跟类模板同名的类型参数**（`class Box<T> { func f<T>(...) }`），
名字撞上会推不出来，换个名（`U`）就行。

> 0.27.0 起这条不再是限制：方法自己声明的 `<T>` 在方法内是**独立的一套**，类模板的实参不会把它替换掉
> ——`class Box<T> { func f<T>(T a) }` 里 `b.f(7)` 的 `T` 是 `int`（按实参推），而 `b.v` 的 `T` 仍是类模板的实参。

`array<T>` 里的 `T` 也会跟着替换，所以函数体里能直接写 `array<T> out = {}`；
`array<array<T>>`、`dict<str, array<T>>` 这种嵌套写法能解析，也能按实参逐层推断：

```esc
func flat<T>(array<array<T>> xs) -> array<T> {
    array<T> out = {}
    for row in xs { for x in row { out.push(x) } }
    return out
}
print(flat({{1, 2}, {3}}))     # [1, 2, 3]
```

类自己的方法体里可以构造自己的泛型类型（`Maker<T> m = Maker<T>(x)`、`Box<T> b = ...`），
类的模板此时还在定义中、没登记进类型表，靠语句形状认出来，不会误报语法错。

### 命名空间

`namespace 名字 { ... }` 把里面的 `func`、变量、`const` 收进一个名字，外面用 `名字.xxx` 访问；可以嵌套，
嵌套也可以直接写点号：`namespace a.b { ... }`（等价于两层 `namespace` 套起来）。

```esc
namespace math {
    int PI = 3
    func square(int x) -> int { return x * x }
    func twice(int x) -> int { return square(x) * 2 }   # 命名空间内互相调用不用前缀

    namespace inner {
        func half(int x) -> int { return x / 2 }
        int NV = 5
    }
}

print(math.PI, math.square(4), math.twice(3))     # 3 16 18
print(math.inner.half(9), math.inner.NV)          # 4 5
math.PI = 7                                       # 外面能改，函数里读到的是改后的
print(math.PI, math.square(2))                    # 7 4

func area(int x) -> int { return x * 10 }         # 和 math 里的同名函数互不干扰
```

命名空间里的函数能直接读本命名空间的常量和变量（`geo.area` 里用 `k`），不用写前缀。

`class` / `struct` / `enum` 写在命名空间里是**隔离**的：它们注册成全名（`geo.Vec`），
外面只能写 `geo.Vec(...)`、`geo.Color.RED`，不会污染全局；命名空间内部写裸名 `Vec(...)` 照样能用。
全局同名类与命名空间里的同名类互不影响。

```esc
namespace geo {
    class Vec {
        int x = 1
        func norm() -> int { return this.x * 2 }
    }
    struct P { int a; int b }
    enum Color { RED, GREEN }
    func makeIt() { return Vec(5) }        # 块内裸名
}

var v = geo.Vec(9)
print(v.norm())          # 18
print(geo.P(1, 2))       # geo.P{a: 1, b: 2}
print(geo.Color.GREEN)   # 1
print(geo.makeIt().x)    # 5
```

全名（`geo.Vec`、`a.b.C`）在所有写类型或类名的位置都能用：变量声明、形参、`->` 返回类型、
`is`、`catch (...)`，以及构造 / 静态调用。多层命名空间直接写全名就行。

```esc
namespace a.b {
    class C {
        int n = 0
        init func(int k) { this.n = k }
    }
}

a.b.C c = a.b.C(7)                 # 变量声明 + 构造
print(c.n)                         # 7
print(v is geo.Vec)                # true
try { throw "x" } catch (geo.Vec e) { } catch (str s) { print(s) }
```


### 结构体

```esc
struct Point {
    int x
    int y = 0              # 字段默认值
    init func(int a, int b) {
        this.x = a
        this.y = b
    }
    func len2() -> int { return this.x * this.x + this.y * this.y }
    func moved(int dx, int dy) -> Point {
        return Point(this.x + dx, this.y + dy)
    }
}

Point p = Point(1, 2)
print(p.len2())            # 5
print(p.moved(1, 1))       # Point{x: 2, y: 3}

Point copy = p             # 值拷贝，改 copy 不影响 p
ptr q = &p.x
*q = 99                    # 通过指针改字段

print(p == Point(99, 2))   # 1，按类型名和字段内容比
```

- 字段没给默认值、构造时也没传，就是 `null`。
- 构造函数写 `init func(参数) { ... }`：名字在 `func` 前面。老的 `func init(...)` 写法也照样支持。
- 有 `init` 时 `Point(...)` 走 init；没有就按字段声明顺序填。
- `this` 是对象本身，方法里改字段会写回调用者（`p.moved()` 里改的是 p 的副本，`p.grow()` 改的是 p）。
- struct 不能继承，要继承用 `class`。

### 类

```esc
class Animal {
    str name
    int age = 0

    init func(str n) {
        this.name = n
    }
    func speak() -> str {
        return this.name + " makes a sound"
    }
    func older(int n = 1) -> int {
        this.age += n
        return this.age
    }
}

class Dog : Animal {               # 单继承（写 extends Animal 也行）
    str breed
    init func(str n, str b) {
        super.init(n)              # 调父类同名方法
        this.breed = b
    }
    func speak() -> str {
        return super.speak() + " woof"    # 覆盖 + 复用
    }
}

Dog d = Dog("wang", "taidi")
print(d.speak())        # wang makes a sound woof
print(d.older(5))       # 5

Animal a = d            # 子类可以放进父类类型
print(a.speak())        # 方法按对象真实类型找

# 多继承：逗号列多个父类/接口，字段和方法先左后右找
class Robot : Animal, Shape, Named { ... }
```

要点：

- `class` 和 `struct` 是同一套东西，区别只有两点：class 能继承（`: 父类` 或 `extends 父类`，多继承用逗号），struct 不能。
- 可以多继承（`class C : A, B`），`interface` 也能 `: B, C`；字段按「子类在前、祖先在后」摊平，同名方法取最先找到的那个。
  所以 `B b = B(2)`（`B : A` 且 A 有 `int x = 1`）里 2 给 B 自己的字段，A 的 x 保持默认值；
  子类声明了和父类同名的字段时，子类那份生效（位置和默认值都按子类算）。
- 菱形继承按 BFS 去重，同一个祖先只算一次，不会重复初始化。
- `super` 指向第一个父类（`bases[0]`），多继承时只是语法糖。
- 字段默认值、`init`、`this`、方法、链式返回 `this`（`func bump() -> Counter`）都支持。
- 字段声明可以写 `var v = 1` / `const v = 1`（值原样存、不做类型转换），也可以照旧写 `int v = 1`。
- 有 `init` 的时候实参只进 `init`，其余字段用各自的默认值；没 `init` 才按字段顺序一个个接。
- 对象是值语义：`Dog d2 = d` 复制一份字段，改 d2 的普通字段不动 d（但字段里的数组/字典是引用，仍共享）。
- `-> 类名` 写返回类型，参数也可以写 `Point a`（两个标识符连写）。
- 方法不存在报 `A has no method nope`，没有父类用 `super` 报 `A has no base class`。

**访问控制与静态成员**：

```esc
class Counter {
    private int n = 0          # 类外读写报 Counter.n is private
    static int made = 0        # 整个类共享一份

    init func() { Counter.made = Counter.made + 1 }
    func bump() -> void { this.n = this.n + 1 }
    func get() -> int { return this.n }
    private func secret() -> int { return 42 }
    func reveal() -> int { return this.secret() }   # 类内部能调
}
```

- `private` / `protected` 字段和方法只能在声明类（及其子类）的方法里访问，类外直接报错。
- `static` 字段不进实例，所有对象共享；`Counter.made`、`c.made` 读写的是同一份。
- 方法也支持重载（同名不同参数），子类同名同签名即覆盖。

**静态方法**：`static func` 挂在类上，用 `类名.方法(...)` 调，不经过实例。

```esc
class Counter {
    static int made = 0
    int id = 0
    static func make(int start) -> Counter {     # 工厂方法
        Counter.made = Counter.made + 1
        Counter c = Counter()
        c.id = start + Counter.made
        return c
    }
    func show() -> str { return "id=" + str(this.id) }
}
Counter a = Counter.make(100)     # id=101
print(Counter.made)               # 1
Counter.nothing()                 # Counter has no static method nothing
```

静态方法体里可以直接写静态字段名（帧里有一份副本，改了就写回类），
`private static func` 只能在类内部调；静态方法里没有 `this`。
静态方法目前不接引用参数写回（普通方法可以）。

- 对象只支持 `==` / `!=`，比类型名 + 全部字段；`< > <= >=` 需要类里重载了才行。

**getter / setter**：方法名写成 `get 名字` / `set 名字`，读写字段时自动走方法。
字段不存在但有 getter/setter 时，`o.y` 和 `o.y = v`（含 `o.y += v`、`o.y++`）都走访问器，
setter 不会真的建字段。

```esc
class Temp {
    int c = 0
    func get y() -> int { return this.c * 2 }
    func set y(int v) { this.c = v + 1 }
}
Temp t = Temp()
print(t.y)          # 0，走 getter
t.y = 10            # 走 setter：c = 11
print(t.c, t.y)     # 11 22
```

**运算符重载**：类里写 `func +(P o)` 这类方法（`+ - * / % == < >= <= >`），
两边任一对象命中就走重载；返回 1/0 的比较运算符按布尔用。

```esc
class Vec {
    int x = 0
    func init(int a) { this.x = a }
    func +(Vec o) -> Vec {
        Vec r = Vec(0)
        r.x = this.x + o.x
        return r
    }
    func ==(Vec o) -> int { return this.x == o.x }
}
Vec a = Vec(3)
print((a + Vec(4)).x)      # 7
print(a == Vec(3))         # 1
```

**自定义 toString**：类里写 `func toString() -> str`，`print(o)`、`str(o)`、`f"{o}"`
都会走它，没写才回落到默认的 `类名{字段: 值}`。

```esc
class Q {
    int n = 2
    func toString() -> str { return "Q!" + str(this.n) }
}
print(Q())                 # Q!2
print(f"<{Q()}>")          # <Q!2>
```

**abstract / interface**：只有签名没有 `{}` 体的方法是抽象方法；
`abstract class` 和 `interface` 都不能实例化，子类必须把抽象方法实现完，否则定义时就报错。

```esc
interface Shape {
    func area() -> int
    func name() -> str
}

abstract class Base : Shape {
    int side = 1
    func name() -> str { return "base" }     # 这里实现一半
}

class Sq : Base {
    func area() -> int { return this.side * this.side }
}
Sq q = Sq()
q.side = 4
print(q.area(), q.name())    # 16 base
print(q is Shape)            # 1
```

接口也能多继承，一个类可以实现多个接口：

```esc
interface Named { func name() -> str }
interface Sized { func size() -> int }

class Robot : Shape, Named, Sized {
    func area() -> int { return 0 }
    func name() -> str { return "r2" }
    func size() -> int { return 7 }
}
Robot r = Robot()
print(r is Named, r is Sized, r.size())   # 1 1 7
```

**方法当值**：`o.m` 不带括号时，把方法连 `this` 一起绑成一个函数值，可以存变量、传参。
绑定时记的是对象本身（含 `b.inner.add` 这种字段路径），所以 `fn(10)` 里改的字段会写回原对象。

```esc
Counter c = Counter()
var fn = c.add
print(fn(10), c.n)    # 10 10
```

### 扩展方法（0.58.2）

给已有类型加方法，不用改类型本身：`func (类型 变量名) 方法名(...)` —— 第一个括号里是「给谁加」，
括号里的变量名就是方法体里的 `self`（第 0 个形参，写别的名字也一样）。

```esc
class P {
    str name
    int age
    init func(str n, int a) { name = n; age = a }
}
var p = P("ann", 9)

func (array<int> xs) total() -> int {         # 给数组加 total()
    int s = 0
    foreach v in xs { s += v }
    return s
}
func (str s) shout() -> str { return s.upper() + "!" }

func (array<int> xs) scaled(int k) -> array { return xs.map(func(v) -> int v * k) }
func (P p) label() -> str { return f"{p.name}/{p.age}" }

print([1, 2, 3].total())        # 6
print([1, 2].scaled(2))         # [2, 4]
print("hi".shout())             # HI!
print(p.label())                # ann/9
```

类型名写 `array` / `array<int>` 都行（泛型参数只是为了读着清楚，`<...>` 会被忽略），
`dict` `str` `chr` `int` `float` `decimal`、类名、结构体名都能当接收者。
内建方法名优先：给数组加 `push` 不会盖掉原来的 `push`。

### 0.66.0 六个标准库

标准库从 49 个模块加到 55 个，全部是纯 `.esc`，`import "utf8.esc" as utf8` 就能用。

**`utf8.esc`：按码点切字符、按显示宽度排版**（中文占 2 列，组合符占 0 列）：

```esc
import "utf8.esc" as utf8

print(utf8.width("中文a"))               # 5
print("[" + utf8.padRight("中", 4) + "]")  # [中  ]，补到 4 列
print(utf8.truncWidth("中文abc", 3))     # 中（不切坏多字节字符）
print(utf8.wrapWidth("中文中文中文", 4))   # [中文中, 文中文]
```

**`net.esc`：IPv4 整数运算与 CIDR**：

```esc
import "net.esc" as net

print(str(net.toInt("192.168.1.1")))          # 3232235777
print(net.network("192.168.1.77/24"))         # 192.168.1.0
print(str(net.inCidr("10.1.2.3", "10.0.0.0/8")))  # 1
print(str(net.isPrivate("172.20.1.1")))       # 1
```

**`xml.esc`：解析成 dict 树**（标签 / 属性 / 子节点 / 文本）：

```esc
import "xml.esc" as xml

dict r = xml.parse("<root><a id='1'>hi</a></root>")
dict a = xml.find(r, "a")
print(a["tag"] + " " + xml.textOf(a) + " " + str(xml.attr(a, "id")))   # a hi 1
```

**`iter.esc`：惰性迭代链**，`take` / `drop` 真的提前停下：

```esc
import "iter.esc" as iter

print(str(iter.of([1, 2, 3, 4]).map(x => x * 2).filter(x => x > 4).toArray()))  # [6, 8]
print(str(iter.range2(1, 5).sum()))                                          # 10
print(str(iter.of([5, 3, 9]).max()))                                         # 9
```

**`template.esc`：文本模板**，点号取值、过滤器、可嵌套条件块：

```esc
import "template.esc" as tpl

dict v = {"name": "Bob", "user": {"city": "Kuaiji"}, "vip": 1}
print(tpl.render("你好 {{name}}，来自 {{user.city}}", v))
print(tpl.render("{{name|upper}}", v))                                  # BOB
print(tpl.render("{% if vip %}VIP{% else %}普通{% endif %}", v))        # VIP
```

**`cache.esc`：带 TTL 的缓存**（秒为单位，`0` 表示永不过期）：

```esc
import "cache.esc" as cache

let c = Cache(60)
c.set("a", 1)
print(str(c.getOr("b", () => 42)))   # 没有就算一次存下来
print(str(c.stats()))                # {hits: .., misses: .., sets: .., evicted: .., size: ..}
```

每个库都配了用例与 baseline（`test/utf8lib.esc` 等），`run_all` 244 例全绿。

### 0.65.0 六项语法糖

> 0.65.1 修掉一处连带问题：`float(v) % float(d)` 里的 `%` 会被当成后缀百分比（判定操作数起点时漏了类型关键字），现在 `a % float(b)` / `n % int(d)` 都按取模走，`p%` 那种后缀写法不变。

**① `while var v = expr {}` 空值绑定**（`until var` 同款）：条件里直接解包可空值，拿到 null 就退出循环。
只认 null，`0` / `""` / `false` 都不算假。

```esc
while var line = readLine() { print(line) }     # 读到 null 停
```

**② `_` 占位符 lambda**：实参里写裸 `_`，整段实参自动变成一个形参名为 `_` 的匿名函数。

```esc
print([1, 2, 3].map(_ * 2))        # [2, 4, 6]
print([1, 2, 3].filter(_ > 1))     # [2, 3]
print(["ab", "c"].map(len(_)))     # [2, 1]
```

外层自己声明过 `_` 时按普通变量走，不改写。

**③ `f?()` 安全调用**：目标不是函数（典型是 null）就整个调用跳过、结果给 null，实参不求值。
能接在安全链里。

```esc
var cb = null
print(cb?())            # null
print(cb?(1, 2))        # null，1 和 2 不会被求值
print(add?(1, 2))       # 3（add 是真函数）
print(o?.get?())        # o 为 null 时直接 null
```

**④ `impl T { func m() ... }` 扩展方法**：`func (T self) m()` 的另一种写法，`self` 就是接收者。
内置类型和自定义类都行。

```esc
impl int {
    func twice() -> int { return self * 2 }
    func clamp(lo, hi) -> int {
        var r = self
        if r < lo { r = lo }
        if r > hi { r = hi }
        return r
    }
}
impl array {
    func total() -> int {
        var s = 0
        for v in self { s = s + v }
        return s
    }
}
print(5.twice())            # 10
print(100.clamp(0, 10))     # 10
print([1, 2, 3].total())    # 6
```

**⑤ `a[1..=3]` 闭区间切片**：右端闭合，等价 `a[1:4]`；`a[..=1]` 从头、`a[1..=]` 到尾。
步长为负时右端自动变成 `end - 1`。老写法 `a[1:3]` / `a[1..3]` 语义不变。

```esc
var a = [10, 20, 30, 40, 50]
print(a[1..=3])     # [20, 30, 40]
print(a[..=1])      # [10, 20]
```

**⑥ `switch case 1 => ...` 箭头分支**：`=>` 和 `:` 等价，表达式版、语句版、`default` 都吃。

```esc
var s = switch n {
    case 1 => "one"
    case 2 => "two"
    default => "many"
}
switch n {
    case 1 => print("one")
    default => print("many")
}
```

### 类属性（getter / setter）

方法名写成 `get 名字` / `set 名字`，就变成属性：`o.x` 读调用 getter，`o.x = v` 写调用 setter。

```esc
class Box {
    private int _v = 0
    func get v() -> int { return _v }
    func set v(int x) { _v = x * 10 }
    func bump(int n) -> void { _v = _v + n }
}
Box b = Box()
b.v = 3
print(b.v)      # 30（走 setter：3 * 10）
b.bump(5)
print(b.v)      # 35
```

- 方法体里可以直接写字段名（`_v`），不用 `this._v`；参数或局部变量同名时它们优先，字段要写 `this.`。
- 只写 `get` = 只读属性，只写 `set` = 只写属性。
- getter 里可以调同类的方法（`this.方法()`）。

### 运算符重载

两种写法：写在类里（左操作数是 `this`），或者写在顶层。

```esc
# 1) 类内
class P {
    int x = 0
    init func(int v) { x = v }
    operator +(P o) -> P { return P(x + o.x) }   # p + q（和 func +(P o) 完全等价，随你喜欢）
    operator ==(P o) -> bool { return x == o.x }
}

# 2) 顶层：参数个数就是元数（2 个 = 二元，1 个 = 一元）
operator+(P a, P b) -> P { return P(a.x + b.x) }
operator-(P a) -> P { return P(-a.x) }         # 一元负号
operator==(P a, P b) -> bool { return a.x == b.x }
operator<=>(P a, P b) -> int { return a.x - b.x }
```

能重载的符号：`+ - * / % ** == != < > <= >= & | ^ << >> ~ ! ??`，也能**自己造新符号**：

```esc
operator%%(int a, int b) -> int { return a * b + 7 }
print(5 %% 3)        # 22
print(2 + 5 %% 3)    # 28（新符号优先级最低，先算 2 + 5）
```

### 百分比（0.60.3 字面量 / 0.64.7 任意表达式）

`%` 后面接不上操作数时，`%` 就是**后缀百分比**，把前面的值除以 100。数字字面量在词法阶段直接折好，
变量、成员、函数调用、括号表达式走 0.64.7 新增的语法层规则：

```esc
print(37%)            # 0.37
print(12.5%)          # 0.125
print(200%)           # 2
print(50% + 1)        # 1.5
print(37% * 2)        # 0.74
float jd = 37%        # 0.37

float proc = 42
print(proc%)                 # 0.42   ← 变量
print((10 + 10)%)            # 0.2    ← 括号表达式
print(proc% * 100)           # 42     ← 和乘除优先，同一级
print(f"{proc%}")            # 0.42   ← f-string 里也认
print(term.barCustom(proc%, "barFit", 20, 20, "#", ".", "${percent}%"))

print(5 % 2)          # 1   ← % 后面是数字，仍是取模
print(5%2)            # 1
print(a % 2)          # 1   ← % 后面是标识符
print(5 %% 3)         # 22  ← % 后面还是 %，是自造运算符 %%
print(7 % (-1))       # 0   ← 想取模负数要加括号
```

判定规则：`%` 后面（跳过空格）是数字、字母、下划线、`(`、`[`、`{`、引号、`%` 时按二元取模走，
其余情况（行尾、`)`、`]`、`}`、`,`、`+`、`-`、`*`、`/`、比较符…）当后缀百分比。
所以老代码的取模语义完全不变，`"100%"` 这种字符串里的 `%` 也不受影响。

注意 `a% - 1` 会解析成 `(a/100) - 1`（不是 `a % (-1)`），这是有意取舍：
`proc% * 100`、`proc% + 1` 这类写法远比取模负数常见。

规则：

- 形参写了类型就按类型挑：`operator+(int a, int b)` 和 `operator+(P a, P b)` 可以共存。
- 类内写法优先于顶层写法，两层都没命中才走内置语义。
- 一元运算符两边都能写：类内 `func -()` / `func ~()` / `func !()`，顶层 `operator-(P a)`。
- `??` 一旦定义了重载就**不再短路**，两边都会求值，怎么取舍你自己在函数体里定；没定义时仍按「左边是 null 才取右边」的短路语义走。
- `**` 和位运算的 `& | ^ << >>` 走同一套分派，定义了就会盖掉内置运算（`operator&(int a, int b)` 一写，`12 & 10` 就不再是位与）。
- `&& ||` **不支持重载**：短路语义要保住（右边可能带副作用），需要的话写成普通函数或 `match`。
- 新符号**必须先定义后使用**（词法按已注册的符号识别）。
- 新符号可用字符：`+ - * / % < > = ! & | ^ ~ ? @ $ \`，可以连写成 `%%`、`!!!`、`<=>`、`@@` 这种多字符符号（`#` 是行注释，不能拿来做符号）。
- **一元新符号也能用**：`operator !!! (int a) -> int { return -a }` 之后 `print(!!!5)` 就是 -5；没定义一元形式会明确报 `operator !!! has no unary form`。
- 类内运算符可以写 `operator +(...)`，也可以写老写法 `func +(...)`，两者等价。
- 运算符自己的函数体里再写同一个符号会退回内置语义，所以 `operator+(int a, int b) { return a + b }` 不会无限递归。
- `operator+=` 不用单独写：`p += q` 走的就是 `+`。

### 下标重载 operator[]

`operator[]` 两个形参：被下标的对象 + 下标。第二个形参的类型参与挑重载，所以整数键和字符串键可以并存。

```esc
class Vec {
    array data = {10, 20, 30}
}
operator[](Vec a, int i) -> int { return a.data[i] * 2 }

var v = Vec()
print(v[0])            # 20
print(v[1] + 1)        # 41
```

```esc
struct Pair {
    int a = 1
    int b = 2
}
operator[](Pair p, int i) -> int {
    if i == 0 { return p.a }
    return p.b
}
operator[](Pair p, str k) -> int {
    if k == "sum" { return p.a + p.b }
    return 0
}

var pr = Pair()
print(pr[0], pr[1], pr["sum"])   # 1 2 3
```

也可以整个接管字典的取键：

```esc
operator[](dict d, str k) -> str { return "key:" + k }
var m = {"a": 1}
print(m["a"])          # key:a
print(m["zz"])         # key:zz（不再给 null）
```

规则：

- 也能写成类内方法，左操作数就是 `this`：

```esc
class Counter {
    array d = {0, 1, 2}
    func [](int i) -> int { return d[i] + 100 }
    func [](str k) -> int { return k == "len" ? 3 : -1 }
}
var c = Counter()
print(c[0], c[2], c["len"])      # 100 102 3
```

- 类型对不上就退回内置：`array` / `string` 的内建下标照旧，`{7, 8, 9}[0]` 还是 `7`。
- 链式下标逐级分派：`gr[1][0]` 里每一级都会先问一遍 `operator[]`。
- **链式写回**（`g[1][0] = 9`）要求中间那一级的读版本返回 `ptr`，否则报 `chained write needs the read form of operator[] to return ptr` —— 中间级交回的是值拷贝，写不回去。
- **类内别重复左操作数**：`func +()` / `func [](int i)` 的左操作数就是 `this`，照抄顶层的 `operator [](Vec a, int i)` 会被直接报错（以前是静默给 `null`）；顶层写法只在函数外面用。
- **多参下标**：读版本写几个形参，方括号里就给几个，`func [](str k, int def)` 用 `m["a", 0]` 调；写也一样，写版本多一个值形参 `func [](str k, int def, int v)`，用 `m["a", 0] = 5`（`+=` 这类复合赋值先走读版本）。没有重载会报 `multi-arg subscript needs operator[]`；多参只能出现在最后一级。
- 没定义 `operator[](obj, str)` 时，`obj["字段"]` 仍按字段名取值。

**写回**：形参多一个就是写（最后一个形参是要写进去的值），参数个数区分读写，和运算符「元数 = 形参个数」一致。

```esc
class Slots {
    array d = {0, 0, 0}
    func [](int i) -> int { return d[i] }            # 读：s[i]
    func [](int i, int v) -> int { d[i] = v * 2 }    # 写：s[i] = v
}
var s = Slots()
s[1] = 5
print(s[1])        # 10
s[1] += 3          # 先读 10，再写 (10+3)*2 = 26
print(s[1])        # 26
```

顶层同理：`operator[](WVec a, int i)` 读，`operator[](WVec a, int i, int v)` 写。返回值忽略，只当过程用。`=` 和复合赋值（`+= -= *= /= %=`）、自增自减（`s[i]++`）都会走写回；**只定义了读版本时，写会直接报错**（`operator[] has no write form, add func [](idx, value)`），不会静默丢掉。

**第三种写法：读版本返回 `ptr`**，一个方法同时管读写（返回的是槽，不是值）。

```esc
class Vec {
    array d = {1, 2, 3}
    func [](int i) -> ptr { return &d[i] }
}
var v = Vec()
print(v[0])       # 1（读位置自动解引用）
v[1] = 99         # 直接写进 d[1]，不用另写写版本
v[2] += 10
v[0]++
```

- `&字段[下标]` 在方法里可用：指向字段容器里的那个元素，容器是共享的，写回去能落到原对象上。
- 只有容器元素能取地址。`&n`（`n` 是 `int` 字段）会报 `only container elements can be pointed to`——字段是值拷贝，指过去写不回来，所以不让指。
- 字典缺键时写回会顺手建键：`m["b"] = 8` 能新增。
- 方法里 `&名字` 的解析顺序是「局部变量/参数 → this 的字段 → 外层变量」，和普通 `名字[下标]` 一致。
- 普通 `&变量[i]` 取的是变量里那个容器的元素，容器共享，写元素同步回原变量；指针不绑帧号，**函数返回后仍然有效**。所以顶层写成 `operator[](Box b, int i) -> ptr { return &b.d[i] }`（`b` 是形参）也不会 dangling。

### 调用重载 operator()

`operator()` 的第一个形参是被调用的对象，后面是实参。参数个数不同可以共存。

```esc
class Adder {
    int base = 10
}
operator()(Adder a, int x) -> int { return a.base + x }
operator()(Adder a, int x, int y) -> int { return a.base + x * y }

var ad = Adder()
print(ad(5))           # 15
print(ad(3, 4))        # 22
print(ad(3, 4) * 2)    # 44
```

只对没定义 `operator()` 的类型生效：`arr.len()`、`"abc".upper()`、`arr.map(...)` 这些内置方法不会被抢走。

类内写法同理，左操作数是 `this`：

```esc
class Mul {
    int k = 3
    func ()(int x) -> int { return k * x }
    func ()(int x, int y) -> int { return k * x + y }
}
var mu = Mul()
print(mu(7), mu(2, 1))     # 21 7
```

```esc
int n = 1
ptr p = &n           # 指向变量
*p = 2               # 解引用赋值
print(n)             # 2

ptr e = null         # 空指针
if e == null { print("空") }
print(*e)            # 解引用空指针 → 报错 line N: error: null pointer dereference
```

指针只在同一进程内有效，存的是「帧号 + 变量名」而不是裸地址，所以栈帧扩容也不会失效。

### 数组

```esc
array a = {3, 1, 2}
a.push(4)            # 原地追加，返回新长度
a += 5               # 等价于「追加一个元素」，0.58.3 起不再变成字符串
a + 6                # 返回新数组，原来的不动：[3, 1, 2, 4, 5, 6]
a + {7, 8}           # 数组 + 数组 = 拼接
a[3] = 4             # 写下标正好等于长度 → 也是追加；空数组能直接 a[0]=x 一路写下去
a.pop()              # 弹出末尾，返回弹出的值
a.insert(0, 9)       # 在下标 0 插入
a.remove(1)          # 删掉下标 1
a.sort()             # 原地排序（数字按数值、其余按文本）
a.rsort()            # 原地倒序排
a.reverse()          # 原地反转
a.clear()

a.len()  a.size()    # 长度（len(a) 也行）
a.count()            # 同 len()；a.count(2) 是某个值出现的次数
a.contains(2)        # 有没有这个值，返回 true / false
a.index(1)           # 第一次出现的下标，没有返回 -1（indexOf / indexof 也行）
a.slice(0, 2)        # 切片，返回新数组
a.concat({9, 8})     # 拼数组或单个值，返回新数组
a.join("-")          # 用分隔符拼成字符串
a.sum()  a.min()  a.max()
a.first()  a.last()  # 首/尾，空数组给 null
a.clone()            # 浅拷贝一份
a.unique()           # 去重，返回新数组
a.find(2)  a.findIndex(2)                       # 按值找（找不到：null / -1）
a.find(func(x) { return x > 2 })                # 传函数当谓词，返回第一个满足的
a.every(func(x) { return x > 0 })               # 全都满足给 1
a.some(func(x) { return x > 2 })                # 有一个满足就给 1
a.sorted()  a.rsorted()  a.reversed()   # 返回新数组，不改原数组
a.map(func(x) { return x * 2 })
a.filter(func(x) { return x > 2 })
a.each(func(x) { print(x) })
a.reduce(func(acc, x) { return acc + x }, 0)
```

新增的一批方法：

```esc
a.avg()                                # 平均值
a.maxBy((x) => x.k)  a.minBy((x) => x.k)      # 按回调挑最大/最小元素
a.flat()  a.flat(2)                    # 拍平，可指定深度
a.flatMap((x) => {x, x * 2})           # map 后拍平一层
a.chunk(3)                             # 每 3 个一组
a.fill(0)                              # 全部填成 0
a.shuffle()                            # 洗牌（原地 + 返回）
a.removeIf((x) => x % 2 == 0)          # 删掉满足的，返回删了几个
a.splice(1, 2)                         # 从下标 1 删 2 个，返回删掉的元素
a.sort((x, y) => x < y)                # 传比较器：cmp(x,y) 为真表示 x 在前
a.findLast((x) => x > 2)               # 从尾往前找，返回元素（没有 null）
a.findLastIndex((x) => x > 2)          # 从尾往前找，返回下标（没有 -1）
a.groupBy((x) => x % 2)                # 按回调的返回值分组：{0: [2, 4], 1: [1, 3]}
```

`pop` / `first` / `last` / `min` / `max` 在空数组上返回 `null`（不报错）。

`slice` 的 start / end 都可以是负数（从尾部数）。

### 数组 / 字典的引用语义

数组和字典是**引用**：赋值、传参、放进字段都不复制，拿到的是同一份数据。

```esc
array a = {1, 2}
array b = a
b.push(3)
print(a)             # [1, 2, 3] —— a 也变了

func addZero(array xs) -> void { xs.push(0) }   # 传进去就是调用方那个数组
addZero(a)
print(len(a))        # 4

array c = a.clone()  # 要独立副本就 clone()
c.push(99)
print(a)             # [1, 2, 3, 0] —— 不受影响
```

对象本身仍是值语义（`Dog d2 = d` 会复制字段），但对象字段里的数组/字典还是共享的那一份。

### 三路比较器

比较器可以返回 bool（真 = x 在前），也可以返回整数（负数 x 在前、0 相等、正数 y 在前）。
语言会自己判断是哪种：拿一对不相等的元素正反各调一次，返回值里出现 `<0` 或 `>1` 就按三路处理。

```esc
func asc(int x, int y) -> int { return x - y }     # 三路
func desc(int x, int y) -> int { return y - x }
print({3, 1, 2}.sorted(asc))               # [1, 2, 3]
print({3, 1, 2}.sorted(desc))              # [3, 2, 1]
print({3, 1, 2}.sorted((x, y) => x < y))   # [1, 2, 3]  bool 谓词照旧
```

`sort` / `rsort` / `sorted` / `rsorted` / 内置 `sorted(arr, cmp)` 全走这一套。

```esc
dict d = {"a": 1, 2: "b"}
d["c"] = 3           # 新增/改写
d["a"]              # 取，取不到是 null
d.len()  d.size()  d.count()
d.keys()  d.values()  d.items()     # 返回数组
d.has("a")  d.contains("a")
d.get("a", 0)        # 带默认值
d.set("d", 4)
d.remove("a")        # delete 也行
d.clear()
d.merge({"e": 5})    # 原地合并，返回合并后的键数
d.map((k, v) => k)                  # 转成数组，回调拿 (key, value)
d.filter((k, v) => v > 1)           # 返回新字典（不改原字典）
d.forEach((k, v) => { print(k, v) })     # each 是别名
d.invert()                          # 键值互换，返回新字典
d.pick({"a", "c"})  d.omit({"a"})   # 只留 / 去掉这些键，返回新字典
d.clone()                           # 浅拷贝一份新字典（键顺序照抄）
```

**顺序是插入顺序**：打印、`keys()` / `values()` / `items()`、`foreach k, v in d`、`forEach`、
`map` / `filter` / `pick` / `omit` / `invert`、`clone()` 全部按「键第一次被放进来」的次序走，
删掉再加会跑到最后。`enum` 也吃这一套（按声明顺序）。

```esc
var d = {"b": 2, "a": 1, "c": 3}
print(d)                 # {b: 2, a: 1, c: 3}（不是按字母排）
d["z"] = 26
d.remove("b")
print(d.keys())          # [a, c, z]
```

`d.name(值)` / `d.keyOf(值)` 按值反查键名（找不到给 `null`），`d.value(键名)` 按键名取值，`enum` 反查就靠这两个。

字面量里的数字键（`{1: "a"}`）会按字符串存，`d[1]` 和 `d["1"]` 是同一个键。泛型标注 `dict<K, V>`
会连**键**一起校验：`func kv<K, V>(dict<K, V> m)` 传进一个字符串键和数字键混用的字典会报
`m mixes str and num keys, so K cannot be one type`；纯字符串键按 `str`、纯数字键按 `num` 参与一致性检查。

### 字符串

原生字符串方法（长度和下标都按 UTF-8 字符算）：

```esc
str s = "Hello World"
s.len()  s.size()
s.upper()  s.lower()          # toUpper / toLower 是别名
s.trim()  s.ltrim()  s.rtrim()          # trimLeft / trimRight 是别名
s.contains("World")  s.has("x")
s.find("o")           # 首次出现位置，没有 -1（index / indexOf / indexof 同义）
s.reverse()           # 字符倒序，返回新字符串
s.startsWith("He")  s.endsWith("ld")
s.replace("l", "L")
s.repeat(3)
s.substr(1, 5)        # 从字符下标 1 取 5 个；slice 同义
s.at(0)               # 单个字符
s.split(" ")          # 切成数组
s.chars()             # 逐字符数组
s.count()             # 字符数；s.count("an") 是子串出现次数
s.toInt()             # 转整数，读不到数字给 0
s.toFloat()           # 转浮点
{1, 2, 3}.join("-")   # 数组 join
```

补充方法（都按 UTF-8 字符算）：

```esc
"7".padLeft(3, "0")           # 007，padStart / padRight / padEnd 也认
"hello world".capitalize()    # Hello world（只首字母）
"hello world".title()         # Hello World（每个词首字母）
"abcdef".charAt(-1)           # f，char 同义
"abcdef".substring(1, 3)      # bc（end 是下标，可为负）
"abcdef".substring(2)         # cdef（只给起点就是到结尾）
"a\nb\nc".lines()             # {a, b, c}，splitLines 同义
"中文".byteLen()              # 6（字节数，不是字符数）
"a-b-c".replaceAll("-", "+")  # a+b+c（全部替换；replace 只换第一个）
"abcdef".charCodeAt(0)        # 97（码点；codePointAt / ord 同义）
"abcdef".at(-1)               # f（at / charAt 都支持负下标）
```

### 字符串插值

`"..."` 里写 `${表达式}` 会算出来插进去；`f"..."` 的 `{表达式}` 是老写法，两者可以混用。

```esc
int n = 42
str s = "abc"
print("n=${n}, s=${s}")            # n=42, s=abc
print("算术：${(n + 1) * 2}")      # 算术：86
print("方法：${s.len()}")          # 方法：3
print("转义：\${n}")               # 转义：${n}
print(f"f-string：{n}")            # f-string：42
print(f"f-string 也认 ${n}")       # f-string 也认 42
```

- `${}` 里放任何表达式：算术、比较、方法调用、函数调用、下标。
- `\${` 输出字面量 `${`。
- `r"..."` 原样字符串不插值；`f"..."` 里 `{expr}` 和 `${expr}` 等价（`$` 只是装饰），`\${` 同样输出字面 `${`。

`${表达式:说明符}` 和 `f"{表达式:说明符}"`（`f"${表达式:说明符}"` 等价）用同一套格式说明符（`>8` 右对齐、`05d` 补零、`.2f` 小数位、`x` 十六进制、`%` 百分比）：

```esc
float f = 3.14159
int n = 42
print("a=${f:.2f}")        # a=3.14
print("b=${f:>8.2f}")      # b=    3.14
print("c=${n:05d}")        # c=   42
print("d=${255:x}")        # d=ff
```

冒号后面只有长得像格式说明符（`.<>^,+-#` 开头、或单个 `d/f/s/e/x/X/o/b/g/%`、或含数字）才当说明符，
所以 `${n > 40 ? 1 : 0}` 这种三元表达式不会被误切。

```esc
import "utils.esc"             # 直接把模块的顶层变量/函数拉进当前作用域
import "math.esc" as m         # 收进命名空间 m，用 m.sqrt(...) 调用
import utils.esc               # 不加引号也行（路径里可以有 . / .. 和数字）
import ../lib/math.esc as m
```

报错统一带行列号：`line 7:20: error: undefined var nosuchvar`（`catch` 拿到的字符串也是这个格式），
并且会**把出错那一行源码打出来、下面用 `^` 指到具体位置**；函数体、循环体、`import` 进来的模块
里出错也一样能定位（列号按显示宽度算，中文这类全角字符占两列）：

```
line 3:16: error: undefined var notThere
        return x + notThere
                   ^
    in mod_bad.esc#bad() (called at line 2)
```

只给文件名时依次搜索：当前工作目录 → 脚本目录及往上三级 → exe 目录及其上一级 → `$ESC_LIB` → `~/.esc/`，
每一层都先试原样，再试 `<目录>/lib/`，没写扩展名还会自动补 `.esc`。所以：

```esc
import time            # 裸名直接命中 lib/time.esc（仓库的 lib/ 在 exe 上一级，zip 解压后就在 exe 同目录）
import "rand.esc" as rnd
import lib/str.esc     # 带目录的相对路径，会按脚本目录往上找
```

`~/.esc/lib/*.esc` 是你的私人库目录：把 `mylib.esc` 放进去，任何位置的脚本 `import mylib` 都能直接用。
VS Code 补全按同一套规则找文件（工作区、当前文件目录、`esc.executable` 所在目录及上一级、`~/.esc`），
所以工作区只打开了脚本目录、lib 在别处时，补全照样能列出模块成员。

不带 `as` 的 import 除了把模块成员拉进当前作用域（老行为），还会**按文件名自动挂一个命名空间**，
两种写法都能用：

```esc
import time
print(today())          # 注入式
print(time.today())     # 命名空间式
time.sleep(100)         # 命名空间里没有的名字，会退回语言内置函数
```

模块名恰好是关键字时（`str.esc` 的 `str`）不能当命名空间用，只做注入式导入，`str(x)` 仍是类型转换。

同一个文件只会执行一次（按规范化路径去重）。不同模块里的同名函数互不覆盖（`sys.info` 和 `log.info` 可以共存）。
同名文件优先：当前目录有 `rand.esc` 就不会去 `lib/` 找。

#### export：只公开一部分

模块里给顶层定义加 `export`，导入时就只看得见加了的那些；一个 `export` 都不写的模块按老规矩全部公开。

```esc
# lib/mymod.esc
export func add(int a, int b) -> int { return a + b }
export int VERSION = 3
func secret() -> int { return 42 }     # 没写 export，外面看不见
```

```esc
import lib/mymod.esc
print(add(1, 2), VERSION)      # 3 3
print(secret())                # error: undefined var secret

import lib/mymod.esc as m
print(m.keys())                # [VERSION, add]
```

- 能导出的：`func`、顶层变量 / 常量、`enum`、`class` / `struct`。
- 没导出的 `class` / `struct` 在主脚本里按"不存在"处理（报 `undefined var Xxx`），但模块自己的函数
  照样能用它，也能把它作为返回值带出来。
- 主脚本里写 `export` 不报错，也没有任何影响。

#### 命名空间下的类：m.Secret()

`import xxx.esc as m` 之后，模块里的 `class` / `struct` 也能挂上别名，跟函数一样用：

```esc
# _mods/nscls.esc
class Point {
    int x = 0
    int y = 0
    static int made = 0
    init func(int a, int b) { this.x = a; this.y = b }
    func sum() -> int { return x + y }
    func get len() -> int { return abs(x) + abs(y) }
}
namespace geo { class Vec { int n = 5 } }
class Box<T> { T v
    init func(T x) { this.v = x }
}
func mk(int a, int b) -> Point { return Point(a, b) }
```

```esc
import _mods/nscls.esc as m

m.Point p = m.Point(3, 4)        # 构造（带 init）
print(p.sum(), p.len)            # 7 7
print(p is m.Point)              # true
m.Point q = m.mk(10, 20)         # 当返回类型 / 参数类型
print(q.sum())                   # 30
m.Vec v = m.Vec()                # namespace 里的类：m.Vec
print(v.n)                       # 5
m.Box<int> b = m.Box<int>(9)     # 泛型类
print(b.v)                       # 9
print(m.Point.made)              # 静态字段也能走别名
m.Point.made = 8                 # 写进去的是同一份（Point.made 也变 8）
```

要点：

- `m.X` 只是个写法，解析时还原成真类名，所以对象类型名、`is`、参数/返回类型检查、静态字段都跟裸名 `X` 是同一个类，不会出现两份。
- 模块写了 `export` 但没导出某个类时，`m.Hidden` 会报 `unknown dict method .Hidden`，跟函数一样被挡住。
- **两个模块各自定义同名类时互不覆盖**：先 `import` 的那个保留裸名 `Point`，后 `import` 那个模块的类统一挂别名前缀（`b.Point`），`a.Point` / `b.Point` 各拿各的，`is` 也不会串。没有同名冲突时不会加前缀，行为跟以前一样。

```esc
# a.esc: class Point { int x = 1 }   b.esc: class Point { int y = 2 }
import a.esc as a
import b.esc as b

a.Point p = a.Point()
b.Point q = b.Point()
print(p.x, q.y)                     # 1 2
print(p is a.Point, p is b.Point)   # true false
```

模块自己的方法里写裸名 `Point()` / `-> Point` 仍然指本模块那个类（内部会补上别名前缀再查）。

```esc
enum Color { RED, GREEN, BLUE }          # 0 1 2
enum Level { LOW = 1, MID, HIGH = 10 }   # 1 2 10，后面的接着往上加

print(Color.GREEN)      # 1
print(MID)              # 2，成员名也能裸用
foreach k, v in Color { print(k, v) }    # 枚举本身就是个字典
```

枚举名还能当类型标注用，赋值时校验值确实来自这个枚举：

```esc
enum Color { RED, GREEN = 10, BLUE }

Color c = Color.GREEN
print(c)                     # 10
Color b = Color.BLUE
print(b, b == Color.BLUE)    # 11 true
Color r = null               # 允许先声明再赋值
print(Color)                 # {RED: 0, GREEN: 10, BLUE: 11}

Color bad = 7                # 7 is not a member of enum Color
```

成员值也能写字符串或表达式（不写 `=` 的接着上一个数字 +1，字符串值不递增）：

```esc
enum Color { RED = "red", GREEN = "green", BLUE = "blue" }
print(Color.RED)             # red

enum Code { OK = 200, NOTFOUND = 404, ERROR = 500 }
print(Code.NOTFOUND)         # 404

enum Mix { A = "a", B, C = 2, D }   # A="a" B="a"（不递增）C=2 D=3
```

而 `-> (int a, int b)` 是命名多返回值，语义和 `-> {int, int}` 一样（返回数组），
配合 `return (a, b)` 一起用：

```esc
func two() -> (int a, int b) {
    return (1, 2)
}
int x, y = two()
print(x, y)                  # 1 2
```

### 换行与尾随逗号

花括号和关键字之间换行不影响语义——`try` / `catch` / `finally` 都是如此，两种写法完全等价：

```esc
try
{
    risky()
}
catch e
{
    print("err: " + e.message)
}
finally
{
    print("done")
}
```

形参列表、实参列表、数组/字典字面量、lambda 形参都允许**尾随逗号**（方便一行一个、随时增删）：

```esc
func add(int a, int b,) -> int { return a + b }

print(add(1, 2,))                  # 3
array xs = {1, 2, 3,}
dict d = {"a": 1, "b": 2,}
print(xs.map(func(int v,) -> int { return v * 2 }))   # [2, 4, 6]
```

多行写的时候尤其顺手，`git diff` 也只动一行：

```esc
print(add(
    1,
    2,
))
```

### throw

```esc
func check(int age) -> void {
    if age < 0 { throw "age must be >= 0" }
}

try {
    check(-1)
} catch e {
    print("抓到: " + e)          # 抓到: age must be >= 0
}
```

`throw 值` 在 `try` 里跳到 `catch`，没有 `try` 就直接中止（退出码 2，会把调用栈打出来）。
**抛出的值原样带走**：`throw {"code": 404, "msg": "x"}` 在 `catch` 里能直接 `e.code`。

#### 内置异常基类 Error

`Error` 是语言自带的类，`class X : Error` 就能当异常用；它带 `message` 字段和 `toString()`，
`init func(string m)` 直接可用，子类可以加自己的字段。

```esc
class MyErr : Error {
    init func(string m) { super.init(m) }
}
Error e = MyErr("boom")
print(e.message)       # boom
print(e.toString())    # boom

class HttpErr : Error {
    int code = 0
    init func(int c, string m) {
        super.init(m)
        this.code = c
    }
}
print(HttpErr(404, "not found").code)     # 404

class PlainErr : Error {}                 # 不写 init 就用继承来的
print(PlainErr("bad input").message)      # bad input
```

```esc
try {
    print(nosuchvar)          # 这一句会抛错
    print("不会执行")
} catch (e) {
    print("抓到: " + e)        # e 是 "line 2: undefined var nosuchvar"
}
print("继续执行")
```

`try` 里能兜住运行期错误（未定义变量、下标越界、类型不对、`*null` 等），
也能兜住**语法错误**和 `exit(n)`：

```esc
try {
    x =                      # 语法错误：「unexpected token」
} catch e {
    print("caught: " + e)    # caught: line 2:8: unexpected token
}
print("继续")                # 继续

try {
    exit(3)
} catch e {
    print("caught exit:", e) # caught exit: 3，程序不退出
}
```

`exit(n)` 被 `try` 接住后，`e` 的类型是 `int`、值就是那个退出码；没被接住时仍然是真退出，
带 `finally` 的写法会先跑完 `finally` 再按原码退出。

**多个 catch，按类型匹配**（从上往下，第一个匹配的接住）：

```esc
try {
    throw {"code": 4001, "msg": "除零"}
} catch (int e)  { print("int") }
  catch (dict e) { print("dict", e.code, e.msg) }   # 命中
  catch (e)      { print("兜底", e) }
```

类型可以写 `int/float/str/chr/array/dict/ptr`，也可以写类名（`catch (MyErr e)`，子类算匹配）；
`catch (e)` 是兜底。**异常的结构化信息**随时能取：

```esc
print(lastError().type, lastError().message, lastError().line)
print(lastError().stack)      # "    in f() (called at line 12)\n..."
print(stackTrace())           # 当前调用栈：[{func, line}, ...]
```

`finally` 不管有没有出错都会跑，可以单独跟 `try` 用（不写 `catch` 时错误照样往外抛）：

```esc
func load() -> int {
    try {
        if noFile { throw "no file" }
        return 1
    } finally {
        print("close")           # 先打 close，再把异常继续往外抛
    }
}

try {
    load()
} catch e {
    print("outer: " + e)         # outer: no file
}
```

`catch` 后的变量名加不加括号都行（`catch e` / `catch (e)`）。

### 解构

四种写法都能用，右边只要是「元素够用的数组」就行：

```esc
let [a, b] = {1, 2}              # 方括号模式，按位置取，多余的元素丢掉
let [x, y, z] = {10, 20, 30}
int p, q = {7, 8}                # 声明端直接写成名字列表
var s, t = pair()                # 右边是任意返回数组的表达式
```

```esc
func three() { return 1, 2, 3 }
var c, d, e = three()            # 三个名字接三个返回值

array row = {4, 5}
int m, n = row                   # 从数组解构到新变量

int u = 0
int v = 0
u, v = row                       # 已经声明过的变量：u, v = 数组 也按位置拆
print(u, v)                      # 4 5
```

元素个数不够会报 `destructuring needs N values, got M`（多声明形式报 `declaration needs N values, got M`）；
只给一个非数组的值又有多个名字时，前面的名字拿值、剩下的取类型默认值，不报错。

字典也能解构：用 `{}` 包名字，名字就是 key，缺 key 直接报错。

```esc
let {a, b} = {"a": 1, "b": 2}
print(a, b)                      # 1 2

dict cfg = {"host": "x", "port": 80}
str {host, port} = cfg           # 前缀类型关键字（int/str/... ）照样能写
print(host, port)                # x 80

int {n} = {"n": 7}
print(n + 1)                     # 8

let {port} = {"host": "x"}       # dict has no key port
```

**对象字段解构**（0.58.2 起）：右边是类 / 结构体的实例时，`{字段名}` 直接按字段取值；
可以 `键: 新名` 换名字，字段不存在会报 `unknown field`。

```esc
class P { P(str n, int a) { this.name = n; this.age = a } }
var p = P("ann", 9)
let {name, age} = p
print(name, age)                 # ann 9
let {name: nm} = p               # 换名字
print(nm)                        # ann
```

### 内置函数

| 函数 | 说明 |
|---|---|
| `print(...)` | 打印，多个值用空格分隔 |
| `input([提示])` | 读一行 |
| `len(x)` | 长度（字符串按字符数） |
| `type(x)` / `typeof(x)` | 类型名，如 `"int"` `"array"` `"null"`；对象给类名（`"Dog"`），配合 `x is Dog` 判断 |
| `int(x) float(x) str(x) chr(x) ord(s)` | 转换 |
| `format(格式, ...)` | `{}` `{0}` 占位，也支持 C 风格 `%d %i %s %f %x %X %o %c %%` 和宽度/精度；`%d` 系列对大整数按原值输出（不过 long long，`2**64` 不会变 0） |
| `exit(码)` | 结束进程，码给系统 |
| `sleep(秒)` | 睡眠（可带小数） |
| `now()` `nowMs()` `timeParts([ts])` `makeTime(...)` | 时间，见下面的「时间」一节 |
| `getenv(名[, 默认])` `cwd()` | 环境变量 / 当前目录 |
| `exists(路径)` `isDir(路径)` `isFile(路径)` `fileSize(路径)` | 文件信息 |
| `readDir(目录)` `mkdir(路径)` `removeFile(路径)` `renameFile(旧, 新)` | 目录与文件操作 |
| `readText(路径)` `writeFile(路径, 内容)` `appendFile(路径, 内容)` | 文本读写 |
| `download(url[, 路径])` `fetch(url)` | 下载 / 取文本（只认 http/https，走系统 curl；`download` 不给路径就按 URL 最后一段命名，见下面「网络」一节） |
| `system(cmd)` `execCode(cmd)` `execOut(cmd)` `spawn(cmd)` | 子进程：`system` 输出直通终端只给退出码；`execCode` 返回 `{"code":…, "out":…}`；`execOut` 只要合并后的输出；`spawn` 后台起进程给 pid |
| `interp(模板, 变量字典)` | 延迟插值：把 `{表达式}` 用字典里的变量求值，`{{` `}}` 输出花括号本身。适合「值要等到运行时才知道」的模板，例如进度条尾巴 `"{percent}% {fulls}/{len}"` |

`readText` / `writeFile` / `appendFile` / `removeFile` / `renameFile` / `mkdir` 的**路径必须是字符串、不能为空**，
传数字会直接报错（`writeFile: path must be a string, got int`）—— 不然 `writeFile(0, 0)`
会在当前目录建出一个叫 `0` 的文件，很难查。
| `substr(s, 起, 个数)` `upper(s)` `lower(s)` `trim(s)` `split(s, 分隔)` `join(数组, 分隔)` `find(s, 子)` `replace(s, 旧, 新)` | 字符串函数式写法 |
| `abs min max pow floor ceil round sqrt` | 数学；`min/max` 可以给多个值或一个数组 |
| `sin cos tan asin acos atan atan2 hypot` | 三角函数 / 反三角 / 两参距离；`asin` `acos` 超 `[-1,1]` 会报错，角度铺开弧度 |
| `ln log log2 log10 exp cbrt` | 对数与指数：`ln` 自然对数、`log(x)` 常用对数、`log(x, 底)` 任意底、`cbrt` 立方根；`ln`/`log` 非正数会报错 |
| `factorial(n)` `fac(n)` `gcd(a, b)` `lcm(a, b)` `comb(n, k)` `perm(n, k)` `isPrime(n)` `nextPrime(n)` | 精确整数：阶乘（n ≤ 20000，走 BigInt，`fac(100)` 的 158 位一位不差）、最大公约 / 最小公倍、组合 / 排列（边乘边除保持精确）、素数判定与下一个素数（64 位内确定性 Miller-Rabin） |
| `limit(x --> 目标, 表达式)` | 数值极限（见下面「极限与定义函数」一节） |
| `decimal(x)` `dec(x)` | 转成任意精度小数（字符串写 `"1.25"` 直接精准，float 只能按 12 位有效数字近似） |
| `assert(条件[, 消息])` `panic(消息)` | 断言 / 主动中断（都报 error） |
| `range(n)` `range(a, b)` `range(a, b, 步长)` | 生成数组，右开区间 |
| `enumerate(数组)` | `{{0, 值}, {1, 值}, ...}` |
| `zip(a, b, ...)` | 拉链成二维数组，取最短 |
| `sorted(数组[, 1])` `sorted(数组, 比较器)` | 排序后返回新数组，第二参给 1 是降序 |
| `sum(数组[, 初值])` | 数组求和（大整数、浮点跟着走），也可写 `a.sum()` |
| `rand()` `randInt(a, b)` | 随机数 |
| `reMatch(s, 模式)` `reFullMatch` `reFind` `reFindAll` `reReplace` `reReplaceFirst` `reSplit` `reGroups` | 正则（ECMAScript 语法，按字符匹配：中文算一个字符），更好用的封装见 `lib/regex.esc` |
| `lastError()` | 最近一次异常的 `{type, message, line, stack}`，`catch` 之后取 |
| `stackTrace()` | 当前调用栈 `[{func, line}, ...]` |

`\w` / `\d` / `\b` 都按字符判断：`\w` 认汉字（`张三丰` 匹配 `\w+`），`\d` 也认全角数字（`８８`）；
正则匹配用 `=~` / `!~` 更顺手：`if s =~ "\\d+" { ... }`。

用户自己定义的函数优先于同名的内置函数。

### 网络：`download` / `fetch`

这两个内置把请求交给系统自带的 `curl`（Win10 1803+ / macOS / Linux 都有），只认 `http://` 和 `https://`。要自己拼请求、读响应头、走长连接，用下面的 `tcp*` 内置或 `lib/http.esc`：

```esc
bool ok = download("https://example.com/data.csv", "data.csv")        # 下载到文件，返回 true / false
download("https://example.com/logo.png")                              # 不给路径 → 按 URL 最后一段存成 logo.png
str txt = fetch("https://janasky.github.io/EasyScript/pkg-index.txt")  # 直接把响应体当字符串
print(len(txt))
```

- 失败（404、断网、重试还不行）返回 `false` 并报一条 `error:`，不会抛异常把脚本打断；`fetch` 失败返回空串。
- 路径相对**当前工作目录**，和 `writeFile` 一个规矩（不是脚本目录）。
- 跟随重定向、失败重试 2~3 次、20 秒连接超时都写死在命令里，不用另外配。
- `--diagnose --run` 试跑时这两函数直接假成功，不会真联网。
- 需要请求头、POST、Cookie、状态码这些协议侧的东西，用 `lib/http.esc`：`http.get("https://…")` 直接真发（HTTPS 走内置 `httpsRequest`），`http.toCurl()` / `http.parseResponse()` 负责纯协议侧。

### HTTPS：`httpsRequest`

内置 `tcp*` 只到明文，`https://` 走这个内置。为了守住「单文件、零依赖」，它**不静态链接任何 TLS 库**：用到时才动态加载，缺库只返回一句人话。

| 平台 | 后端 |
|---|---|
| Windows | `winhttp.dll`（系统自带，`LoadLibraryA` + `GetProcAddress`） |
| Linux / macOS | `libcurl.so.4` / `libcurl.dylib`（`dlopen`），没有就报错 |

```esc
dict r = httpsRequest({"url": "https://api.github.com/zen",
                       "method": "GET",
                       "headers": {"Accept": "application/json"},
                       "timeout": 15000})
print(r["ok"], r["status"])     # true 200
print(r["error"])               # 出错时是原因说明
```

- 返回 `{ok, status, headers, bytes, error}`。`headers` 是原始响应头文本，`bytes` 是字节数组（二进制安全，不受 `codec.toBytes` 那套 UTF-8 规则影响）。
- 不跟随重定向（返回 3xx），跟随由 `lib/http.esc` 的 `request()` 循环处理。
- 只接受 `https://`，明文请用 `tcp*`；wasm 构建里这个内置不可用。

### 极限与定义函数

`limit(x --> 目标, 表达式)` 是**数值**极限，交付在日常算题里够用了：

```esc
print(limit(x --> 2, x*x))               # 4
print(limit(x --> 2, (x*x-4)/(x-2)))     # 4
print(limit(n --> inf, (1+1/n)**n))      # 2.71828...
print(limit(x --> inf, 1/x))             # 0
print(limit(x --> 0, 1/x))               # 报错：左右极限不相等
```

- `-->` 读作「趋近于」，是新加的记号，和 `->`（lambda）不冲突。目标写 `inf` 或 `-inf` 表示趋于无穷。
- 采样 + Richardson 外推，不是符号推导：有限目标取 `目标 ± 1e-4`、`± 1e-5`；无穷目标取 `±1e3 … ±1e9`。函数在附近有定义、变化平滑才准，`(1+1/n)**n` 这类只能到 double 精度（尾数差几个 1e-7）。
- 左右差超量级 1e-6 报「左右极限不相等（左 x，右 y）」，值非有限报「该极限趋于无穷」，结果接近整数会取整（所以是 `4` 不是 `4.00000000004`）。

`def f(x) = 表达式` 是 `func f(x) { return 表达式 }` 的语法糖：

```esc
def sq(x) = x*x
def dist(a, b) = sqrt(a*a + b*b)
print(sq(3))          # 9
print(dist(3, 4))     # 5
def sq(x) = x*x + 1   # 同名再 def 直接覆盖，不用先删
print(sq(3))          # 10
```

闭包与递归规则和 `func` 完全一致（`var k = 5; def g(x) = x + k` 里 `g(1)` 得 6）。
注意 `^` 是**按位异或**，幂要写 `**`。
### decimal：任意精度小数

带 **m** 后缀的字面量是 `decimal`：尾数是 BigInt、标度单独记，加减乘除都不掉精度（`0.1m + 0.2m` 就是 `0.3`，不是 `0.30000000000000004`）。

```esc
print(0.1m + 0.2m)                  # 0.3
print(1m / 3m)                      # 0.333333333333333333
print(1.234567890123456789m * 1.234567890123456789m)   # 1.5241578753238836750495334799573386691205
print(type(0.5m))                   # decimal
print(decimal("1.25") + decimal("0.75"))               # 2
```

- 和 int / 大整数混合运算，结果还是 decimal（标度先对齐）；和 float 混合就退回 float —— float 本身就是近似值，别指望它保精度。
- 除法保留 18 位小数（标度上限 40 位，超了截断），`%` 走浮点。
- `int(1.9m)` 截断成 `1`，`float(d)` 转 double，`str(d)` 原样；`abs` 保持 decimal。
- 比较、排序、`min/max`、`switch` 的 case 都按精确值算，`1m` 和 `1.0m` 相等。
### 时间

**时间戳一律是毫秒**（Unix 毫秒，13 位），`now()` 和 `nowMs()` 就是同一个东西，前者是新名字：

```esc
int t0 = now()
sleep(0.05)
int t1 = now()
print(t1 - t0)              # 50 左右，单位毫秒

print(now())                # 1796459662495
array p = timeParts(now())  # [年, 月, 日, 时, 分, 秒, 星期]，星期 0=周日
print(p[0], p[1], p[2])     # 2026 12 5
```

`makeTime(年, 月, 日 [, 时, 分, 秒])` 也返回毫秒，和 `now()` 单位一致，能直接互相比大小、做差：

```esc
int a = makeTime(2026, 1, 1)
int b = now()
print((b - a) / 86400000)   # 从元旦到今天过了多少天
```

*旧脚本如果把秒级时间戳直接塞给 `timeParts`，仍然认*：大于 1e11 的数当毫秒，否则当秒，
所以 `timeParts(1764935123)` 和 `timeParts(1764935123000)` 结果一样。
`lib/time.esc` 里的 `dateOf` / `stamp` / `nowStamp` / `weekdayName` 都不用改，`duration(秒)` 仍然吃秒。

**名字里带时间的文件**：`timeOf()` 给的是 `16:58:01`，冒号在 Windows 文件名里是非法的，
拼进路径会报 `cannot write ...: ':' is not allowed in Windows file names`。
用 `tm.fileStamp(ts)` 代替，它给 `2026-12-05-16-58-01`，能直接当文件名：

```esc
import lib/time.esc as tm
str f = tm.fileStamp(now()) + ".save"
writeFile(f, "玩家名字：happ")
```

### 集合、空值传播与短声明（0.59.0）

```esc
# set：自动去重，键按「类型 + 值」区分，所以 1 / "1" / 1.0 是三样东西
var s = set({3, 1, 2, 2})
print(s.len(), s.has(2), type(s))        # 3 true set
s.add(4)
print(s.toArray())                       # [3, 1, 2, 4]
print(set({1, "1", 1.0}).len())          # 3
print(set({1, 2, 3}).inter(set({2, 3, 9})))   # {2, 3}
# 还有 union / diff / join / map / filter / sort / clone / remove / clear

# catch e when 条件：不满足条件继续往外抛
try {
    throw "disk full"
} catch e when e == "disk full" {
    print("兜住了: " + e)
}

# ? 错误传播：值为 null 就从当前函数当场返回，省掉每层 if
func nameOf(dict u) -> any {
    return u["name"]?          # 缺这个键就直接返回 null
}
print(nameOf({"name": "esc"}))  # esc
print(nameOf({}))               # null

# deepCopy：深拷贝容器（clone() 是浅的）
array<array<int>> a = [[1], [2]]
array<array<int>> b = deepCopy(a)
b[0][0] = 99
print(a[0][0], b[0][0])      # 1 99

# := 短声明：当前作用域没有就声明，有就赋值
x := 41
x := 42
print(x)                     # 42

# ! 非空断言：为 null 时报错，否则原样通过
str? n = "hi"
print(n!.upper())            # HI
str? m = null
# print(m!.upper())          # 报错：null value on '!'

# 下标后面也能直接跟 ? / !：d["k"]! / xs[0]?

# tuple：不可变的定长序列（0.60.9）
var t = tuple(1, "a", true)
print(t)                     # (1, a, true)
print(type(t), t.len())      # tuple 3
print(t[0], t.1)             # 1 a —— 点号下标也能取
var a, b, c = t              # 解构
print(a, b, c)               # 1 a true
print(t.reversed())          # [true, a, 1] —— 只读方法照常可用
# t.push(4)                  # 报错：tuples are immutable，要用 array
print(tuple(1))              # (1,) —— 单元素元组带尾逗号

# 子进程int pid = spawn("echo hello > out.txt")   # 后台跑，不等待，返回 pid
str out = execOut("echo 纯文本结果")       # 同步跑，返回 stdout + stderr
print(out)
int rc = system("dir")                     # 同步跑，输出直通终端，只要退出码
dict r = execCode("git status")            # 同步跑，代码和输出一起拿：r["code"] / r["out"]
if r["code"] != 0 { print("失败：" + r["out"]) }
```

### 模式、类型与装饰器（0.54.0 补齐）

```esc
# 字符串 % 格式化（左操作数是字符串时不再当取模）
print("%d" % 5)                    # 5
print("%s-%d" % {"a", 2})          # a-2
print("%.2f" % 3.14159)            # 3.14

# match：| 当「或」、{} 匹配空容器、when 与 if 都是守卫
print(match 3 { 1 | 2: "small"; 3 | 4: "mid"; default: "other" })
print(match {} { {}: "empty"; default: "nonempty" })
print(match 7 { n when n > 5: "gt5"; default: "le5" })

# 解构：声明侧可嵌套，赋值侧写到已有变量
int a = 0
int b = 0
{a, b} = {7, 8}
int p, {q, r} = {5, {6, 7}}

# if 当表达式
str s = if 10 > 3 { "big" } elif 2 > 1 { "mid" } else { "small" }

# 内置类型判断、类型转换
print({1, 2} is array)
print("s" is str)
print("12" as int)
print("abc" as array)              # 按字符拆成 [a, b, c]

# catch 联合类型；assert 语句形式
try { throw 42 } catch (int|str e) { print("got", e) }
assert 2 > 1, "sanity"

# 三路比较与严格等于
print(2 <=> 5)                     # -1
print(3 === 3)                     # true

# enum 里的方法：注册成 Color.describe，显式传枚举值
enum Color { RED, GREEN; func describe(Color c) -> str { return "color=" + str(c) } }
print(Color.describe(Color.GREEN))

# @memo 缓存；async/await 是真并发（后端是独立进程，await 时父进程继续往下走）
@memo
func fib(int n) -> int { if n < 2 { return n } return fib(n-1) + fib(n-2) }
async func twice(int x) -> int { return x * 2 }
print(await twice(21))
```

## 标准库

`lib/` 下 48 个模块：math、array、str、io、fmt、rand、num、algo、set、dict、path、json、csv、mat、
time、sys、text、stats、data、stack、queue、deque、heap、bitset、list、codec、log、test、regex、hash、uuid、
store、table、date、ini、http、window、game，以及 0.60.0 新增的 cli、term、graph、trie、lru、semver、
pretty、diff、toml、cron。
清单和每个模块的函数表见 `lib/README.md`。
清单和每个模块的函数表见 `lib/README.md`。

```esc
import "math.esc" as m
import "stats.esc" as st

print(m.sqrt(16.0), m.PI)
print(st.mean({1, 2, 3}), st.stddev({1, 2, 3}))
```

正则（`lib/regex.esc`，底层是内置的 `reXxx`）：

```esc
import "regex.esc" as re

print(re.test("abc123", "\\d+"))            # 1
print(re.findAll("a1 b22", "\\d+"))         # {1, 22}
print(re.replace("a1b2", "\\d", "#"))       # a#b#
print(re.fullMatch("2024-01-02", re.DATE))  # 1
print(re.groups("2024-01-02", "(\\d+)-(\\d+)"))   # {2024, 01}
```

常用模式常量：`EMAIL` `URL` `IPV4` `PHONE` `DATE`。

### 标准容器

`data.esc` 是函数式的那套（数组表示、操作返回新值）；下面六个是对象式的，
`newXxx()` 造出来之后方法原地改自己，直接 `s.push(x)`：

| 模块 | 类型 | 主要方法 |
|---|---|---|
| stack.esc | 栈 Stack | `newStack()`，push/pop/peek/len/isEmpty/clear/toArray |
| queue.esc | 队列 Queue | `newQueue()`，push/pop/front/back/len/isEmpty/clear/toArray |
| deque.esc | 双端队列 Deque | `newDeque()`，pushFront/pushBack/popFront/popBack/get/front/back |
| heap.esc | 二叉堆 Heap | `newMinHeap()`/`newMaxHeap()`/`heapify(数组, 1)`，push/pop/peek/len/toArray |
| bitset.esc | 位集合 BitSet | `newBitSet(n)`，set/clearBit/flip/get/count/reset/toArray |
| list.esc | 动态列表 List | `newList()`/`listOf(数组)`，insertAt/removeAt/indexOf/has/reverse/sort/map/filter/slice |

```esc
import "stack.esc" as stack
import "heap.esc" as heap

let s = stack.newStack()
s.push(1)
s.push(2)
print(s.pop(), s.len(), s.isEmpty())    # 2 1 0

let h = heap.newMinHeap()               # 换成 newMaxHeap() 就是大顶堆
h.push(5)
h.push(1)
print(h.peek(), h.pop())                # 1 1
```

空容器上 `pop()/peek()/front()/back()` 返回 `null` 不报错；越界的
`get/set/insertAt/removeAt` 静默忽略或返回 `null`。

### 0.60.0 新增的十个模块

| 模块 | 干什么 | 主要函数 |
|---|---|---|
| `cli.esc` | 命令行参数 | `parse(argv, spec)` → `{opts,pos,unknown,error}`、`scan(argv)`、`get/flag/has/posAt/ok`、`usage` |
| `term.esc` | ANSI 终端样式 | `red/green/yellow/blue/cyan/gray`、`bold/dim/underline`、`fg/bg/rgb`、`bar`（宽度可省，默认 20 格）、`barFit`（整行定长）、`barColored`、`barCustom`（模式/格数/宽度/满格字符/空格字符/尾巴模板）、`spinner`、`hr/center/left/right/kv`、`heading`、`badge`、`clear/moveTo`、`enable` |
| `graph.esc` | 图算法 | `newGraph/fromEdges/addEdge/addEdgeW`、`bfs/dfs/bfsPath/dijkstra`、`topoSort/hasCycle`、`components/componentCount`、`transpose`、`toString` |
| `trie.esc` | 前缀树 | `newTrie/trieOf/insert/has/startsWith`、`completions/countPrefix/longestPrefix`、`remove/words/count` |
| `lru.esc` | LRU 缓存 | `LRU(cap)` → `get/put/peek/has/remove/keys/oldest/newest/len/hitRate/stats` |
| `semver.esc` | 版本号 | `parse/valid/cmp/gt/gte/lt/lte/eq`、`satisfies`、`bump`、`diffKind`、`sortVersions` |
| `pretty.esc` | 结构化输出 | `dump`（单行）、`show`（缩进）、`kvLines`、`treeLines`、`tableRows`、`summary` |
| `diff.esc` | 文本差异 | `ops/changed/unified/stats/ratio/same/commonEnds` |
| `toml.esc` | TOML 解析 | `parse/parseFile/strOf/parseValue`，支持 `[table]`、`[a.b]`、数组、内联表、注释 |
| `cron.esc` | cron 表达式 | `parse/valid/matches/next/nextN/describe`，5 段或 6 段（带秒） |

```esc
import "cli.esc" as cli
import "graph.esc" as graph
import "trie.esc" as trie
import "semver.esc" as semver
import "cron.esc" as cron

dict p = cli.parse(args, {"port:i", "verbose:b", "include:a"})
print(cli.get(p, "port", 8080), cli.flag(p, "verbose"), p["pos"])

dict g = graph.fromEdges(4, {{0, 1, 5}, {0, 2, 1}, {2, 1, 1}, {1, 3, 2}}, 1)
print(graph.dijkstra(g, 0), graph.topoSort(g))      # [0, 2, 1, 4] [0, 2, 1, 3]

dict t = trie.trieOf({"cat", "car", "card"})
print(trie.completions(t, "ca", 10), trie.longestPrefix(t, "cargo"))

print(semver.satisfies("1.4.2", "^1.2.0"))          # 1
print(semver.bump("1.2.3", "minor"))                # 1.3.0

print(cron.matches("30 3 * * *", makeTime(2026, 12, 19, 3, 30, 0)))   # 1
```

### 校验、ID、键值、表格、日期、配置、HTTP

后加的七个库干的是日常活：

| 模块 | 干什么 | 主要函数 |
|---|---|---|
| `hash.esc` | 校验和 / 内容指纹 | `crc32` `crc32Hex` `adler32` `adler32Hex` `fnv1a32` `fnv1a32Hex` `fnv1a64` `fnv1a64Hex` `md5` `toHex` `rol32` |
| `uuid.esc` | 唯一 ID | `v4()` `isV4(s)` `short(n)` `ordered()` `timeOf(id)` `base36(v,w)` |
| `store.esc` | 一个 JSON 文件当键值库 | `open(path)` `get(st,k,默认值)` `set` `has` `keys` `count` `incr(st,k,by)` `pushItem` `remove` `merge` `save` `saveAs` `drop` |
| `table.esc` | 行列表当表格 | `fromRows` `fromDicts` `toDicts` `col` `cell` `where` `filter` `sortBy` `sumOf` `avgOf` `maxOf` `minOf` `groupCount` `addColumn` `toCsv` `fromCsv` |
| `date.esc` | 日期运算（不依赖 time 库） | `parseDate` `strOf` `stampOf` `dayOfWeek` `startOfWeek` `addDays` `addMonths` `diffDays` `diffParts` `ago` `daysInMonth` |
| `ini.esc` | INI 配置读写 | `parse` `parseFile` `get` `getInt` `getBool` `has` `set` `removeKey` `sections` `keysOf` `encode` `save` |
| `http.esc` | HTTP 协议侧（不发请求） | `parseUrl` `buildUrl` `queryEncode` `queryDecode` `parseQuery` `buildQuery` `formEncode` `formDecode` `statusText` `buildRequest` `parseRequest` `parseResponse` `header` `parseSetCookie` `cookieHeader` `toCurl` |

```esc
import "hash.esc" as hash
import "store.esc" as store
import "table.esc" as tbl
import "date.esc" as date

print(hash.md5("abc"))                        # 900150983cd24fb0d6963f7d28e17f72

dict db = store.open("app.json")
store.set(db, "n", 1)
store.incr(db, "n", 4)
store.save(db)                                # 文件里就是 {"n":5}

dict t = tbl.fromRows({{"name","age"},{"amy",31},{"bob",25}})
print(tbl.col(tbl.sortBy(t, "age", 0), "name"))   # [bob, amy]
print(tbl.avgOf(t, "age"))                    # 28

print(date.strOf(date.addDays(date.parseDate("2026-12-06"), 10)))   # 2026-12-16
print(date.dayOfWeek(date.parseDate("2026-12-06")))                 # 7（周日）
dict cfg = ini.parseFile("app.ini")
print(ini.get(cfg, "db", "host", "localhost"), ini.getInt(cfg, "db", "port", 5432))
ini.set(cfg, "db", "port", 5433)
ini.save(cfg, "app.ini")

dict r = http.parseResponse(rawResponse)          # rawResponse 是 curl -i 抓回来的全文
print(r["status"], http.header(r["headers"], "content-type"))
print(http.queryEncode({"q": "中 文", "page": 2})) # q=%E4%B8%AD%20%E6%96%87&page=2
print(http.toCurl("GET", "https://api.x.com/v1/y", {"Accept": "application/json"}, ""))
```

几个约定：

- `store` 的写操作函数都标 `-> void`，否则顶层语句里调用会把返回值打印出来；`save` 先写 `<path>.tmp` 再改名，避免写一半留下坏文件。
- `table` 排序时数字按数值比、其它按字符串比，`sortBy` 是稳定排序；`copyOf` 会把表头和数据各复制一份，改新表不影响原表。
- `date` 自己用儒略日（JDN）算日期，不碰 `timeParts`（它对 1970 年以前的时间戳返回空数组）；时区偏移取 `timeParts(0)[3]`，跟 `lib/time.esc` 一致。
- `hash` 的 32 位算法靠 `& 4294967295` 模拟无符号截断，`fnv1a64` 用 `& 18446744073709551615`；没有 `auto` 关键字。
- `ini` 的顶层键放在 `""` 这个 section 里（`ini.get(cfg, "", "key", d)`），`sections()` 不返回它；值里含 `;` `#` `=`、首尾空格或换行时 `encode` 会加双引号，`parse` 认 `"..."` 里的 `\n` `\t` `\\` 转义。
- `http` 有两个用法：`http.get("http://example.com/a")` 走内置 `tcp*` 真发请求、`http.get("https://…")` 走内置 `httpsRequest`（WinHTTP / libcurl 动态加载），两者都自动处理 chunked / gzip / 3xx 并返回 `{status, headers, text, body, url, ok}`；`toCurl()` / `parseResponse()` 仍是纯协议侧工具，方便把抓回来的原始报文塞进去解析。同名头出现多次时合成 `a, b`，取头大小写不敏感。
## 输出

`print(...)` 把参数用空格拼起来、末尾加换行；`write(...)` 参数规则一样，但**不换行、写完立刻 flush**。
进度条「覆盖同一行重画」靠的就是这一对：

```esc
import term

float p = 0
while p <= 1 {
    term.clearLine()                                   # ESC[2K + ESC[G，清当前行并回到行首
    write(term.barCustom(p, "barFit", 20, 20, "#", ".", "{percent}% {fulls}/{width}"))
    p += 0.1
    sleep(0.05)                                        # 单位是秒
}
print("")
```

`term.clearLine` / `clear` / `moveTo` / `home` / `hideCursor` / `showCursor` 这些控制序列全走 `write`，
所以它们只发转义码、不会额外吐出换行把进度行顶掉。

## 二进制 / 网络 / 数据库 / 文件锁（内置，不是 lib）

### 二进制读写

```esc
array bytes = readBin("a.bin")     # 整个文件 -> array<int>（0..255）
writeBin("b.bin", bytes)           # array 逐字节落盘，字符串按 UTF-8 字节写
```

### TCP

```esc
int srv = tcpListen(9000)
int c   = tcpConnect("127.0.0.1", 9000, 2000)   # 第三个参数是连接超时（毫秒，默认 5000）
int peer = tcpAccept(srv)                        # 阻塞等一个连接，返回连接句柄
tcpSend(peer, "hello\n")                         # 字符串或 array 都行
array buf = tcpRecv(peer, 4096)                  # 对端关闭时返回空数组
tcpTimeout(peer, 3000)                           # 读写超时
tcpClose(peer); tcpClose(srv)
```

### SQLite

```esc
int db = sqliteOpen("app.db")                    # -1 = 打不开
sqliteExec(db, "create table if not exists t(id integer, name text)")
sqliteExec(db, "insert into t values(1, 'abc')")
array rows = sqliteQuery(db, "select * from t")  # 每行一个 dict：{"id": 1, "name": "abc"}
print(sqliteChanges(db))                         # 上次写影响的行数
sqliteClose(db)
```

不需要链接库：运行期动态加载（Windows 用同目录或 PATH 里的 `sqlite3.dll`，Linux 找 `libsqlite3.so.0`，macOS 找 `libsqlite3.dylib`，后面两个系统自带）。**没有它只是这几个函数报错，解释器本身照跑，体积也不受影响。**

### 跨进程文件锁

`async` / `thread` 都是独立进程，进程内 mutex 没意义，互斥用文件锁：

```esc
int h = lockFile("queue.lock", 2000)   # 第二个参数是等锁超时（毫秒），写 0 / 不写就一直等
if h < 0 { print("没抢到") }
# ... 临界区：读-改-写同一个文件 ...
unlockFile(h)
```

Windows 上靠「独占打开」实现（`CreateFile` 共享模式 0），POSIX 上靠 `flock(LOCK_EX)`；进程崩了句柄随进程回收，不会留死锁。

## 压缩与哈希（lib）

```esc
import zlib
str txt = zlib.gunzipText("a.gz")       # gzip 解压成文本
array raw = zlib.gunzipArr(readBin("a.gz"))
writeBin("b.gz", zlib.gzipArr(raw))     # 压缩（stored 块：能解、不省空间）
print(zlib.crc32Arr(raw), zlib.adler32Arr(raw))

import hash
print(hash.sha256("abc"))               # ba7816bf8f01cfea414140de5dae2223...
print(hash.sha1("abc"))                 # a9993e364706816aba3e25717850c26c9cd0d89d
print(hash.hmacSha256("key", "msg"))
```

## 格式化与检查

```bat
esc\esc.exe --check test\if.esc     :: 语法结构对不对（不执行）
esc\esc.exe --lint  test\if.esc     :: 风格问题，输出 文件:行: 级别 说明
esc\esc.exe --fmt   test\if.esc     :: 格式化结果打到屏幕
esc\esc.exe --fmt   test\if.esc --write   :: 原地重写
esc\esc.exe --fmt   test\if.esc --verify  :: 只判断是不是已经格式化好了（不是就退出码 1）
```

`--lint` 的级别：`E` 必须改（会真的报错），
`F` 可自动修（TAB、行尾空白、连续空行、BOM、CRLF、末尾无换行），`W` 只是提醒（超长行、`else if`、缩进宽度不是 4 的倍数）。

`--lint` 还会查缩进块（0.38.0 起）：行尾冒号的块头（`if` `elif` `else` `while` `for` `foreach` `do`
`try` `catch` `finally` `func` `class` `struct` `enum`）下一行缩进必须更深，否则报 `E`
「':' 后面应该是一个缩进块」并把箭头指在块头那一行；缩进宽度不是 4 的倍数报 `W`。
`case` / `default` / `switch` / `match` 不吃缩进，所以不参与这条检查，不会误报。

`--fmt` 只做不改变语义的事：TAB 换成 4 空格、去行尾空白、连续空行压成一行、统一 LF、末尾补换行，
另外顺手理顺一行之内的空格——逗号后一个空格、`==` `!=` `<=` `>=` `+=` `-=` `*=` `/=` `%=` `&=` `|=` `^=` `&&` `||` `??` `->` `=` 两侧各一个空格、`{` 前一个空格、`:` 后一个空格（`[]` 里切片的冒号、区间步长 `0..10:2` 的冒号除外）；`<=>`、`=>`、`=~`、`..=` 原样放过。
最后按层级重排每行的缩进（每层 4 空格），`} else {` 这种并排行会自然对齐。

刻意不动的两样：`+ - * / % < >`（负号、指针 `int*`、泛型 `f<T>` 会全部歧义）、括号内侧空格。

缩进重排把两种块一起算：`{}` 花括号层 + `if x:` / `do` 这类冒号缩进层，各层 4 空格，混着写也能对齐
（0.37.0 起）。判断「块头」只认行首是 `if` `elif` `else` `while` `for` `foreach` `do` `try` `catch`
`finally` `func` `class` `struct` `enum` `switch` `case` `default` `match` 的行，且行尾是冒号或者就那个词本身；
所以多行字典里的 `"key":`、单行块 `if x: print(y)` 都不会被当成新的一层。
同一份文件格式化两遍结果逐字节相同（幂等），`lib\*.esc` + `test\*.esc` 共 227 个文件格式化后跑全量测试仍是 183/183
（`fmt_check.ps1` / `fmt_check.sh` 就是干这个的，CI 里 Windows 和 Linux 各跑一次）。

## 断点调试

```bat
esc\esc.exe --debug test\sort.esc                  :: 进调试提示符，不预设断点
esc\esc.exe --debug test\sort.esc --break 3,12     :: 第 3、12 行各一个断点
```

停住时会打印当前行（`->` 标出）、前后两行上下文和一个变量表。提示符里：

| 命令 | 作用 |
|---|---|
| `n` / `s` | 单步，执行到下一语句再停 |
| `c` | 继续跑，直到下一个断点或结束 |
| `v` | 列出当前作用域和调用栈里各帧的变量 |
| `p <表达式>` | 就地求值打印，比如 `p total + 1`、`p arr.len()` |
| `b N` / `db N` / `bl` | 加断点 / 删断点 / 列出全部断点 |
| `bt` | 调用栈（函数名 + 行号） |
| `l` | 打印当前行附近的源码 |
| `h` | 命令帮助 |
| `q` | 直接退出（退出码 0） |

断点挂在语句级：函数体、循环每一轮、`import` 进来的模块语句都能停。stdin 断了（比如管道喂完、或者 `Ctrl+Z`）会自动退出调试、把剩下的程序跑完。

## 测试

```bat
run_all.bat                  :: 跑 test\*.esc，结果写 _run\
run_all.bat -TimeoutSec 10   :: 单个用例超时改 10 秒（默认 5 秒）
esc test                     :: 内置运行器：不依赖 PowerShell，扫 test/ 全部跑一遍
esc test test\sugar3.esc     :: 只跑指定的几个文件或目录
```

`esc test` 的判定和 `run_all.ps1` 同一套：正常用例要求零错误行，`*_error.esc` 必须真报错。
输出 `OK 220 passed, 0 failed, 220 total`，有失败时打印现场，退出码 1 可以直接给 CI 用。

判定规则：文件名以 `_error.esc` 结尾的是负例，必须真的报错（输出里出现 `error:`）才算通过；
其余用例要求零 `error:`，`test\baseline\` 里有同名文件的还要逐字一致。
当前 `total 183 (negative 44) / pass 183 / fail 0`，136 个用例有基线（`libmodules`、`sysbuiltin`
的输出含时间戳/临时路径，故意不建基线）。`test\modern2.esc` 演示 `?.`、`else if`、`try/finally`、
前缀 `++`、可变参数、静态方法、`is`/`typeof` 和闭包；`test\newfeat3.esc`、`test\newfeat4.esc`、
`test\oop3.esc`、`test\regexlib.esc` 覆盖容器方法、语法糖、访问器 / 运算符重载 / 抽象类和正则库；
`test\relax.esc` 覆盖箭头函数类型注解与语句体、方法当值回写、`bool`、静态方法引用参数、正则按字符；
`test\alias.esc` 覆盖 using 别名（读写一致、别名链、函数/内置别名、引用参数、局部遮蔽）；`test\relax2.esc` 覆盖多继承、`=~` / `!~`、多 catch 与类型匹配、结构化异常、错误栈、`\w` 认中文；
`test\closure_ref.esc` 覆盖闭包引用捕获（改外层、外层改动可见、两闭包共享、循环各轮独立、容器不被写坏）；`test\refsem.esc` 覆盖数组/字典引用语义（赋值共享、传参共享、`clone()` 独立副本、类字段默认值各实例一份）；
`test\nsgen.esc` 覆盖命名空间（含嵌套、外部改写、内外同名函数）和泛型（`<T>`、`array<T>`、兜底重载、`array<int>` 声明）；
`test\dictorder.esc` 覆盖字典插入序（打印 / keys / values / items / foreach / map / filter / pick / omit / invert / clone / clear 后重填 / enum 顺序）；
`test\matchyield.esc` 覆盖 `match` 表达式（多值、区间、`default`、无命中给 null）和 `yield`（函数 / 方法 / 静态方法 / lambda）；
`test\sugar3.esc` 覆盖 0.49.0 的 `match` 语句版（臂体是 print / 块体）、`_` 通配、`case` 前缀、`switch` 的 `case _:`、管道接内置函数（`|>` + sqrt / len / upper）；`test\sugar3_error.esc` 是它的负例（`|>` 右侧不存在）。
`test\sugar4.esc` 覆盖 0.50.0 的管道接方法（map / filter / sum / upper / 链式、对象方法）、`match` 一个臂列多个模式（含解构混排、绑定守卫混排、区间多值）、安全导航写侧短路（`n?.a = 5` / `n?.a.b = 1` / `n?.x += 1` / `n?.x ??= 5`）；`test\sugar4_error.esc` 是它的负例（`xs |> nosuch(1)`）。`test/net_error.esc` 是 0.52.0 `download` 的负例（非 http(s) 协议要报错，且不联网）。
`test\nsclass.esc` 覆盖命名空间内的 class / struct / enum 隔离（全名访问、块内裸名、与全局同名类共存）；
`test\generic_ok.esc` / `test\generic_mismatch_error.esc` 覆盖泛型实参一致性（同类型通过、`T` 收到 int 又收到 str 报错）；
`test\gen.esc` 覆盖惰性生成器（`next` / `done` / 提前停住 / `print` 展开 / `for in` 边取边跑 / 斐波那契）；
`test\generic.esc` 覆盖泛型单态化（`T s = xs[0]` 能声明变量、`array<T>`、类名绑定 `pick<T>`、`type` 分辨 int/float）；
`test\genericclass.esc` 覆盖泛型类/结构体（`Box<int>` / `Stack<T>` / `Pair<str, int>`）、泛型方法、显式类型实参、嵌套与 `is`、静态字段与泛型静态调用、方法体里构造自身泛型类型；`test\genericclass_error.esc` 报类型实参个数不对，`test\genericclass2_error.esc` 报显式实参与值冲突。
`test\generic_error.esc` 是它的负例（`T` 收到 int 又收到 str）；`test\opindex.esc` 覆盖 `operator[]`（类 / 结构体 / 字典接管、int 键与 str 键并存、链式下标、读写两个版本、内置下标不被抢）；`test\opindex_readonly_error.esc` 是它的负例（只有读版本时写回必须报错）；`test\opslot.esc` 覆盖返回 `ptr` 的可写槽（自动解引用、写回、复合赋值、自增、字典建键、嵌套容器、`&变量[i]` 老语义）；`test\opslot_intptr_error.esc` 是它的负例（`&int字段` 必须报错）；`test\opcall.esc` 覆盖 `operator()`（按实参个数挑重载、内置方法不受影响）。`test\opbit.esc` 覆盖 `& | ^ << >> ?? **` 的重载（顶层 + 类内 `func &`、`??` 不短路、没定义时走内置）；`test\chainsub.esc` 覆盖多级下标写回（读版本返回 `ptr`）、顶层 `operator[]` 返回 `ptr` 跨帧读写、多参下标 `m["a", 0]`；`test\chainsub_noptr_error.esc` 是它的负例（中间级返回普通值不许写）；`test\multisub_error.esc` 是负例（多参下标没有重载必须报错）；`test\rettype.esc` 覆盖 `-> bool`（打印 true/false）和 `-> func`（返回函数值、当回调传）；`test\retfuncsig.esc` 覆盖带签名的 `-> func(int) -> int`（顶层 / 方法 / 返回类方法），两个负例分别覆盖参数个数对不上和返回非函数值；`test\importalias.esc` 覆盖 `import ... as str` 这类用类型关键字当别名；`test\grammar1.esc` / `grammar2.esc` / `grammar3.esc` 覆盖 0.33.0 新增语法（八进制、`??=`、`?:`、区间当值、switch/throw 表达式、`case when`、`if let`、展开、推导式、嵌套类、抽象类、联合类型、`T: any`）；`test\genmethod.esc` 覆盖方法里的惰性 `yield`（`this` 字段在 `next()` 后写回、`for in` 边取边跑）；`test\mod_sameclass.esc` 覆盖两个模块各自定义同名 `class Point`（各拿各的类、`is` 不串、模块内裸名仍指本模块）；`test\declsugar.esc` 覆盖 0.39.0 的声明补白（单语句 `defer`、类变量不写初值、`P? q = null`、`int... xs` 变参、`-> {int, str}` 多返回值、`<<=` `>>=` `&=` `|=` `^=`、`contains` 返回 bool、`indexof`、`sum`）。

新增用例：正常用例写 `test\xxx.esc`，故意报错的负例写 `test\xxx_error.esc`。
重建全部基线：`run_all.ps1 -WriteBaseline`。`test\_mods\` 里是 `import` 用的辅助模块，不参与跑测。

## 打包成独立 exe

### 首选：`--pack`（不需要编译器）

```bat
esc\esc.exe --pack test\lib.esc myapp.exe
```

原理：把脚本（和它 import 的库）先编成**字节码**，再把解释器自己复制一份、把字节码追加到文件尾部
（尾部 16 字节是长度 + 标记 `ESCAPP00`）。exe 启动时先看自己尾巴上有没有字节码：有就直接跑，
没有就当普通解释器用。所以：

- **毫秒级出包**，机器上不用装 g++，也不用 `esc.cpp` 在旁边
- 拷到任何目录都能跑，不需要旁边的 `lib\`——库已经编进字节码了
- 源码不进二进制（只存 token 流；为了报错能显示那一行，源码段也留着，`strings` 能翻出来）

实测：`--pack` 出来 3.99 MB（解释器 3.98 MB + 字节码 7 KB），跑出来跟源码逐字节一致。

### 只要字节码

```bat
esc\esc.exe --bc test\lib.esc app.escb     # 编
esc\esc.exe app.escb                       # 跑（跳过词法分析）
```

字节码是带版本号的二进制格式（`ESCB` + 版本 + 单位表 + token 流），跨平台通用：Windows 上编的
`.escb` 拿到 Linux/macOS 的 `esc` 也能直接跑，因为 token 流里没有平台相关的东西。

### 老办法：`--build`（要 g++，1~2 分钟）

```bat
esc\esc.exe --build test\lib.esc myapp.exe
```

它会把脚本和 import 到的库内容一起嵌进生成的 cpp，再调 g++ 编译。产出的 exe 拷到任何目录都能跑，
不需要旁边的 `lib\`。

`import` 的两种写法都收（包括库再 import 的库，最多 6 层）：

```esc
import lib/time.esc as tm      # 裸写法
import "lib/io.esc" as io      # 带引号写法
```

前置条件是两样：`esc.cpp` 和 `esc.exe` 在同一个目录（发布 zip 里已经带了）、MinGW 的 `g++` 在 PATH 里
或装在常见位置。详细说明见 [`esc/BUILD.md`](esc/BUILD.md)。没有编译器就别用 `--build`，`esc 脚本.esc` 一样能跑。

生成的 exe 静态链接（`-static -static-libgcc -static-libstdc++`），约 3.8 MB，带图标，换台没装 MinGW 的机器也能双击运行。

## 性能

```bat
esc\esc.exe bench\bench.esc
```

六项基准（循环、函数调用、数组 push、字典写入、字符串拼接、递归 fib），打印毫秒。
改解释器前后各跑一次对比同一行即可。本机（i5-1135G7）的最近一次记录在 `bench\REPORT.md`：
0.44.0 起循环体只有一条简单语句时会预编译成后缀指令，简单循环迭代从 3.4 µs 降到约 0.5 µs
（30 万轮 1343 → 154 ms），数组 push 20 万 1045 → 47 ms；
0.46.0 起「函数体只有一条 `return` 表达式」的函数也会被预编译（不建帧、不重放 token），
函数调用 20 万次 2000 → 1105 ms（约 -45%），`fib(22)` 1200 → 1070 ms。剩下的主要开销在递归调用本身。

## VS Code 扩展

`vscode-esc\esc-0.9.5.vsix`，包含语法高亮（enum/throw/private/static/`is`/`finally`/`?.`/`...`/`..` 区间/`=~`/`!~`/`using`/`namespace`/`match`/`yield`/`step`）、括号配对、缩进规则和 40 个代码片段（含箭头函数 / defer / getter / setter / 运算符重载 / 抽象类 / 正则 / 命名空间 / 泛型）。

0.3.0 起带语言服务（`extension.js`，不依赖任何 npm 包），0.4.0 补了成员补全，0.5.0 加了文件图标主题，0.6.0 补齐补全、格式化与调试入口：

- **诊断**：打开、保存时对当前文件跑 `esc --diagnose --run`（打字时用 500ms 防抖的纯静态检查）。带 `--run` 时会真跑一遍，**运行期错误**（除零、下标越界、类型不符、`exit()` 前就崩掉的地方）也一并标成红色波浪线；试跑不写盘、不删盘、不开窗、不读输入、不真睡，语句预算 + 3 秒上限兜住死循环，所以保存一个贪吃蛇也会 30ms 内结束、不弹窗。设置里 `esc.runDiagnostics` 可以关掉（关掉就只做语法检查）。命令面板有 `EasyScript: 检查当前文件`。
- **补全**：关键字（含 `export` / `operator` / `init` / `get` / `set` / `string`）+ 内建函数 + `lib` 模块名 + 当前文件里的符号。带 `.` 时按 owner 分情况：
  - `p.`（`P p = P()`、`P p`、`var p = getPoint()` 都认）→ `P` 的字段、方法、getter/setter，**连同父类继承来的**；
  - `arr.` / `s.` / `d.`（`array` / `string`|`str` / `dict<K,V>` 声明，以及 `var x = {1,2}`、`var x = {"k":1}`、`var x = "ab"`）→ 对应容器的方法表（`push/pop/slice/join`、`trim/split/replace`、`keys/values/merge`…）；
  - 函数参数也带类型：`func draw(Sprite s) { s. }` 直接给 `Sprite` 的成员；
  - `this.` → 当前光标所在类的全部成员；`super.` → 只列父类成员；`P.` → 只列 `static` 成员；
  - `str.`（`import lib/str.esc`，不带 as）→ 模块顶层函数（裸 import 时文件名就是命名空间）；
  - `j.`（`import lib/json.esc as j`）→ 该模块的导出；模块里写了 `export` 就只列 `export` 的，不漏私有函数；
  - 认不出的 `xxx.` 返回空，不乱弹关键字。
  - `operator+` / `operator%%`、`init func(...)`、`get x` / `set x`、`export class` 都会被识别进补全和大纲。
- **格式化**：`Shift+Alt+F`（或右键「格式化文档」）调 `esc --fmt`，中间写临时文件。做逗号后空格、`== != <= >= += -= *= /= %= &= |= ^= && || ?? -> =` 两侧空格、`{` 前空格、`:` 后空格（`[]` 内切片、区间步长除外）、按 `{}` 层级 + 冒号缩进块层级一起重排缩进（混着写也对齐）；刻意不动 `+ - * / % < >`（会和负号/指针/泛型 `f<T>` 打架）。重复格式化结果不变。
- **调试**：右键「EasyScript: 用当前行当断点调试」→ 终端里起 `esc --debug <file> --break <当前行>`，提示符下 `n` 单步 / `c` 继续 / `v` 看变量 / `p <表达式>` 求值 / `b N`、`db N`、`bl` 管断点 / `bt` 调用栈 / `q` 退出。
- **跳转定义 / 悬停**：`F12` 在当前文件和 workspace 里其它 `.esc` 里按名字找定义，悬停显示定义那一行。
- **文档大纲**：大纲面板列出全部符号。
- **文件图标**（0.5.0）：`.esc` 是蓝底白 E 的方块，另配了代码 / 文本 / 配置 / 网页 / 图片 / 脚本几类常见扩展名和文件夹图标。启用方式：命令面板 → `文件图标主题` → 选 `EasyScript Icons`，或者设置里 `"workbench.iconTheme": "esc-icons"`。

- **语言服务器（0.44.0 起）**：解释器自带 `esc --lsp`，走标准 JSON-RPC（stdio），
  支持初始化、文档同步、补全、悬停，诊断用「只解析不执行」；Neovim / Emacs / Sublime 这类
  支持 LSP 的编辑器直接指过去就能用，不依赖这个 vsix。VS Code 里仍推荐用扩展（补全更细）。

解释器路径默认先找 `<工作区>/esc/esc.exe`，再退回 PATH 里的 `esc`；也可以在设置里填 `esc.executable`。

```bat
code --install-extension vscode-esc\esc-0.9.7.vsix
```

改完扩展源码重新打包：`cd vscode-esc; .\pack.ps1`（版本号取自 `package.json`）。补全逻辑不依赖 VS Code 运行，`cd vscode-esc; node test-completion.js` 可以离线验一遍（116 项）。

## 已知限制

- 默认攒错误：报错跳过继续跑，末尾 `[共 N 处错误]`、退出码 1；`--stop-on-error` 才首错即停。
- `bool` 仍是 `int` 的别名（不做真假约束、能参与算术），但 `true`/`false` 字面量、比较与逻辑运算的结果、
  `exists()`/`has()`/`startsWith()` 这类返回真假的函数会带「布尔」标记，打印成 `true`/`false`；
  标记随赋值和进容器保留，走 `int(b)`、`b + 0` 这类运算后回到普通 `1`/`0`。
- 数组/字典是引用语义（`b = a` 是同一份），要独立副本用 `.clone()`（浅拷贝，元素里的数组仍共享）；`deepCopy` 只用在类字段默认值初始化上。
- 对象字段是严格检查的：读一个类里没声明、对象上也没赋值过的字段会报 `X.y is not a field`（不再静默给 `null`）；
  先 `o.y = 1` 动态加上的字段之后能正常读。字典缺键仍按老规矩给 `null`。
- 整数是 64 位有符号：`+ - * **` 溢出会报 `integer overflow in ...` 并按补码回绕继续算（不 abort）；整数除零仍报 `divide by zero`。
- 递归上限 12000 层，栈给到 32MB（编译要带 `-Wl,--stack,33554432`，`--build` 已经加好）。
- 报错时的调用栈最多显示 12 层（最内 8 层 + `... N more frames ...` + 最外 4 层），太深就折叠中间。
- 函数里改全局变量要先 `global x`，或者用引用参数 `int &v`。
- 闭包按引用捕获：闭包改的就是外层那个变量（外层也跟着变）；循环里创建的闭包仍各轮独立。
- 方法当值盯住的是原对象/字段槽，所以 `var f = o.add; f(1)` 会回写 `o`；但对象已经销毁或
  所在数组已经重分配之后再调 `f()` 属于未定义行为（普通变量、字段链 `b.inner.add` 都安全）。
- 泛型是**运行期推断 + 调用点单态化**：同一个 `T` 在一次调用里必须收到同一类值
  （`int`/`float` 算一类，`null` 不参与绑定），`array<T>` / `dict<K, T>` 的元素也查。推得出具体类型时
  给这个调用点换一份把 `T` 写成具体类型的函数体（所以函数体里能用 `T` 声明变量）；`int` 和 `float`
  混着来时退化成动态版，不做跨调用的类型擦除强转。
- `yield` 是**惰性生成器**（Win32 fiber 实现）：调用只造对象，`next()` 才跑到下一个 `yield`，
  `for in` 边取边跑，`print` 时才整体展开成数组。方法里的 `yield` 同样是惰性生成器，
  每次 `next()` 之后 `this` 的字段会写回调用方的对象（那个对象在生成器活着时不能销毁）。
- 生成器不能重头再跑（`next()` 到 `done()` 就结束），要重来就再调一次函数；生成器的 fiber 栈
  1 MB，深递归的生成器会比普通函数更早撞栈。
- 正则按字符匹配（中文算一个字符），`\w`/`\d` 也认中文与全角数字，ECMAScript 语法。
- 多继承只是「字段摊平 + 方法先左后右查找」，没有虚继承：两个父类有同名字段时子类只保留一份。
- 中文路径全面可用（argv、`readDir`、`exists`、`import`，以及 `--build` 拼给 g++ 的命令行
  都会先转成 ANSI）。
- 内存用引用计数回收，外加一个「环回收器」：数组/字典/类实例创建时登记，`gc()` 会走一遍
  「引用计数差 + 标记」——只有确定没有任何外部引用的环才会被清空，判活非常保守。
  实测 20 万对互指数组峰值工作集 77 → 22.2 MB；两万个互指的类实例跑完 `gc()` 存活数为 6。
  类实例对外仍是值语义（`var d2 = d` 拷一份独立字段表），内部挂 `shared_ptr` 是为了能进池回收。
- 并行分三层：`worker("函数名", 参数…)` 在本进程里开真线程（0.63.0，执行栈全部 `thread_local`，共享函数表和数据）；
  `thread("脚本.esc")` 起独立进程（0.45.0，进程间共享状态得走文件或 stdout）；
  `async func` 也是独立进程，但由解释器统一调度、能用 `await` 收结果；
  跨进程互斥用 `lockFile(path)` / `unlockFile(path)`（Windows 独占打开、POSIX flock）。
  `worker` 之间共享可变全局变量要自己加锁，三件套在 0.64.4 补上：
  `lock()` + `lockAcquire` / `lockRelease`（非重入、校验持有者）、`atomic(n)` + `atomicAdd` / `atomicGet` / `atomicSet`、
  `channel()` + `chanSend` / `chanRecv` / `chanTryRecv` / `chanClose` / `chanLen`（阻塞队列）。
  子线程里抛的错误会回流到主线程的 `catch`（没在 `try` 里就照常打印并计入退出码）；
  `workerWait(h, 毫秒)` 超时给 `nil`，`workerCancel(h)` 放弃等待（线程会自己跑完，C++ 不能硬杀）。
- 图形窗口跨三个平台：Windows 走 GDI、Linux 走 X11（`dlopen`，缺库就安静降级）、
  macOS 走 AppKit + CoreGraphics + CoreText（同样 `dlopen`，中文原生）。多行画布和 `winText` 的
  字号参数三边一致。

## 许可

MIT，见 [LICENSE](LICENSE)。
