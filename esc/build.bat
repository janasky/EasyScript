@echo off
chcp 65001 >nul
cd /d "%~dp0"

rem 找编译器（PATH 里没有就用常见安装位置）
where g++ >nul 2>nul
if errorlevel 1 (
    if exist "D:\Program Files\mingw64\bin\g++.exe" set "PATH=D:\Program Files\mingw64\bin;%PATH%"
)
where g++ >nul 2>nul
if errorlevel 1 (
    echo 找不到 g++，请把 mingw64\bin 加进 PATH
    pause
    exit /b 1
)

rem 编译图标资源：有 esc.rc + esc.ico 才编进去
set "RES="
if exist esc.rc if exist esc.ico (
    windres esc.rc -O coff -o esc.res.o
    if errorlevel 1 (
        echo 资源编译错误！
        pause
        exit /b 1
    )
    set "RES=esc.res.o"
)

rem -static：静态链接 libstdc++/libgcc/winpthread，exe 不再依赖 mingw 的 dll。
rem 不加的话，PATH 里没有 mingw64\bin 的环境运行会直接以 0xC0000135 静默退出（无任何输出）。
g++ esc.cpp %RES% -o esc.exe -std=c++17 -O2 -s -static -static-libgcc -static-libstdc++ -Wl,--stack,33554432 -lgdi32 -luser32 -lws2_32
if errorlevel 1 (
    echo 编译错误！请看上面错误日志
    pause
    exit /b 1
)

echo 编译成功！esc.exe 已更新
echo.
echo ---- 回归测试 test\*.esc ----
call "%~dp0..\run_all.bat"
set RC=%errorlevel%
if not "%RC%"=="0" echo [!] 有用例未通过，详见 ..\_run\
echo.
pause
exit /b %RC%