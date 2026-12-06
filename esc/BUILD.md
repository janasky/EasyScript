# 编译与打包

## 编译解释器

| 平台 | 命令 | 额外要求 |
|---|---|---|
| Windows | `esc\build.bat` | MinGW-w64 g++，`-static -static-libgcc -static-libstdc++`，带图标资源 |
| Linux | `esc/build.sh` 或 `g++ esc/esc.cpp -o esc/esc -std=c++17 -O2 -pthread` | `build-essential` |
| macOS | `esc/build.sh` | Xcode 命令行工具（`xcode-select --install`） |

`-pthread` 在 Linux/macOS 上必须加：生成器的惰性 yield 用 `ucontext` 切栈，主逻辑跑在 256MB 栈的线程里。
回归：Windows 用 `run_all.ps1`，Linux/macOS 用 `./run_all.sh`（同样 144 个用例、同样判法）。

## 把脚本打成独立 exe

```
esc --build hello.esc            # 生成 hello.exe
esc --build hello.esc app.exe    # 指定输出名
```

生成的 exe 不依赖 `esc.exe`，也不依赖 `lib/`——脚本本身、它 `import` 的所有 `.esc` 库都会被内嵌进去，拷到别的机器双击就能跑。

## 前置条件

`--build` 不是"打包"，是**现场用 g++ 编一遍**，所以需要：

1. **`esc.cpp` 和 `esc.exe` 放在同一个目录**。GitHub 发布包的 zip 里已经带了 `esc.cpp` 和 `esc.res.o`，解压就有；从源码仓库跑的话本来就在 `esc/` 下。
2. **MinGW-w64 的 g++**。按顺序找：`PATH` 里的 `g++`、`D:/Program Files/mingw64/bin/g++.exe`、`C:/mingw64/bin/g++.exe`、`C:/Program Files/mingw64/bin/g++.exe`、`C:/msys64/mingw64/bin/g++.exe`。

没有编译器就别用 `--build`，直接 `esc hello.esc` 跑脚本。

## 打出来的 exe 是什么样

- 编译参数固定带 `-static -static-libgcc -static-libstdc++`，所以换台没装 MinGW 的 Windows 也能跑（不会缺 `libstdc++-6.dll`）
- 如果同目录有 `esc.res.o`，会一起链进去，exe 带 EasyScript 图标
- 体积约 3.8 MB（解释器全量编进去了，不是脚本那几十行）
- 单次编译约 40–90 秒

## 内嵌了哪些库

`--build` 会扫脚本文本里的 `import`，把找到的库一起嵌进去（包括库再 `import` 的库，最多 6 层）：

```esc
import lib/time.esc as tm      # 这种裸写法会嵌
import "lib/io.esc" as io      # 带引号的写法也会嵌
```

运行时先找磁盘上的真实文件，找不到才用内嵌的那份——所以同一个 exe 在你本机开发目录里跑，优先用你改过的 `lib/`；拷给别人跑，就用内嵌的。

编译时会打印收了哪些库：

```
嵌入库: 2 个
  - time.esc
  - io.esc
```

如果这里显示 0 个，但脚本明明 import 了库，说明路径没对上（库不在脚本同目录、也不在 `esc.exe` 旁的 `lib/` 里）。
