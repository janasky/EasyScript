// EasyScript 解释器 —— unity build 入口。
//
// 真正的代码放在 esc/src/ 下的六个文件里，按下面的顺序拼进同一个编译单元。
// 顺序不能动：每个文件都要用到前面文件里定义的类型、全局变量和函数。
// 单文件分发（zip 里的 esc.cpp、`esc --build` 要编的那份）由 tools/merge-esc.ps1
// 合并生成，所以外面看到的仍然是一个 cpp。
#include "src/00_base.cpp"
#include "src/10_value.cpp"
#include "src/20_lexer.cpp"
#include "src/30_parser.cpp"
#include "src/40_runtime.cpp"
#include "src/50_cli.cpp"
