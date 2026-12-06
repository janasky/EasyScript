#!/usr/bin/env bash
# 编译 EasyScript 解释器（Linux / macOS）。Windows 用 esc/build.bat。
#   ./build.sh          用 g++（或 CXX 指定的编译器）
set -e
cd "$(dirname "$0")"

CXX="${CXX:-g++}"
if ! command -v "$CXX" >/dev/null 2>&1; then
    echo "找不到 $CXX。Ubuntu/Debian: sudo apt install build-essential"
    exit 1
fi

# Windows 那份带 esc.res.o（图标）和 -static；这里没有资源文件，pthread 必须加（生成器用 ucontext）
"$CXX" esc.cpp -o esc -std=c++17 -O2 -pthread
echo "编译成功：$(pwd)/esc"
"$(pwd)/esc" -v
