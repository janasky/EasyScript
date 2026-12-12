#if defined(__APPLE__) && !defined(_XOPEN_SOURCE)
// macOS 把 ucontext 标成 deprecated，不声明 XOPEN 就直接 #error
#define _XOPEN_SOURCE 700
#endif

#include <iostream>
#include <string>
#include <vector>
#include <cctype>
#include <cstdio>
#include <cmath>
#include <variant>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <deque>
#include <map>
#include <set>
#include <cstring>
#include <cstdarg>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <functional>
#include <chrono>
#include <regex>
#include <thread>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#include <climits>
#ifdef _WIN32
#include <direct.h>
// 图形窗口（lib/window + lib/game）用 Win32 GDI。
// 不能直接包含 <windows.h>：winnt.h 里的 TokenType 和我们的 enum TokenType 撞名，
// windef.h 的 min/max 宏还会把 std::max(...) 一起吃掉。所以改名 + NOMINMAX，用完立刻 undef。
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define TokenType EscWinApiTokenType
#include <windows.h>
#undef TokenType
#ifdef interface
#undef interface
#endif
#ifdef small
#undef small
#endif
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#define ESC_WIN_GUI 1   // windows.h 已经在手，下面的 kernel32 手写声明不用再来一遍
#else
#include <unistd.h>
#include <ucontext.h>
#include <pthread.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>   // macOS 没有 /proc/self/exe，取 exe 路径要用这个
#endif
#endif

// 跨平台小件：编目录/删目录，以及协程入口的调用约定
// （协程本身：Windows 用 Fiber，POSIX 用 ucontext，都是同一个线程里手动切栈）
#ifdef _WIN32
#define ESC_STDCALL __stdcall
#define escMkdir(p) _mkdir(p)
#define escRmdir(p) _rmdir(p)
#else
#define ESC_STDCALL
#define escMkdir(p) mkdir(p, 0777)
#define escRmdir(p) rmdir(p)
#endif

// 只用 kernel32 的两个导出函数，不引入 <windows.h>
// （注意：winnt.h 里的枚举成员 TokenType 会和我们自己的 enum TokenType 撞名，
//   一旦 #include <windows.h> 就会出现 "'TokenType' does not name a type"）
#if defined(_WIN32) && !defined(ESC_WIN_GUI)
extern "C" __declspec(dllimport) unsigned long __stdcall GetConsoleProcessList(unsigned long *list, unsigned long count);
extern "C" __declspec(dllimport) int __stdcall SetConsoleOutputCP(unsigned int cp);
extern "C" __declspec(dllimport) int __stdcall SetConsoleCP(unsigned int cp);
extern "C" __declspec(dllimport) unsigned int __stdcall GetConsoleOutputCP(void);
extern "C" __declspec(dllimport) unsigned int __stdcall GetConsoleCP(void);
extern "C" __declspec(dllimport) void *__stdcall GetStdHandle(int nStdHandle);extern "C" __declspec(dllimport) unsigned long __stdcall GetFileType(void *hFile);
// 大栈线程也用声明的方式拿，避免引入 windows.h（TokenType 会撞名）
extern "C" __declspec(dllimport) void *__stdcall CreateThread(void *sa, unsigned __int64 stackSize,
                                                           unsigned long(__stdcall *start)(void *), void *param,
                                                           unsigned long flags, unsigned long *tid);
extern "C" __declspec(dllimport) unsigned long __stdcall WaitForSingleObject(void *handle, unsigned long ms);
extern "C" __declspec(dllimport) int __stdcall CloseHandle(void *handle);
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void *mod, char *buf, unsigned long size);
extern "C" __declspec(dllimport) unsigned int __stdcall GetACP(void);
extern "C" __declspec(dllimport) int __stdcall MultiByteToWideChar(unsigned int cp, unsigned long flags, const char *src, int srcLen, wchar_t *dst, int dstLen);
extern "C" __declspec(dllimport) int __stdcall WideCharToMultiByte(unsigned int cp, unsigned long flags, const wchar_t *src, int srcLen, char *dst, int dstLen, const char *defCh, int *usedDef);
// 生成器（惰性 yield）用 fiber 保存执行到一半的栈
extern "C" __declspec(dllimport) void *__stdcall ConvertThreadToFiber(void *param);
extern "C" __declspec(dllimport) void *__stdcall CreateFiber(unsigned __int64 stackSize, void(__stdcall *start)(void *), void *param);
extern "C" __declspec(dllimport) void __stdcall SwitchToFiber(void *fiber);
extern "C" __declspec(dllimport) void __stdcall DeleteFiber(void *fiber);
#endif

enum TokenType {
    TOK_NUMBER,
    TOK_STRING,
    TOK_FSTRING,
    TOK_RSTRING,
    TOK_CHAR,
    TOK_PLUS, TOK_MINUS, TOK_STAR, TOK_SLASH, TOK_PERCENT,
    TOK_PLUS_EQ, TOK_MINUS_EQ, TOK_STAR_EQ, TOK_SLASH_EQ, TOK_PERCENT_EQ,
    TOK_SHL_EQ, TOK_SHR_EQ, TOK_BITAND_EQ, TOK_BITOR_EQ, TOK_XOR_EQ,
    TOK_PLUSPLUS, TOK_MINUSMINUS,
    TOK_GT, TOK_LT, TOK_GE, TOK_LE, TOK_EQEQ, TOK_NEQ,
    TOK_MATCH, TOK_NMATCH,
    TOK_AND, TOK_OR, TOK_BITAND, TOK_BITOR, TOK_NOT,
    TOK_XOR, TOK_TILDE, TOK_SHL, TOK_SHR, TOK_QUESTION,
    TOK_POW, TOK_NULLCOALESCE, TOK_NCASSIGN, TOK_PIPE,
    TOK_EQ, TOK_COMMA, TOK_COLON, TOK_SEMI,
    TOK_NEWLINE, TOK_INDENT, TOK_DEDENT,
    TOK_LPAREN, TOK_RPAREN,
    TOK_LBRACK, TOK_RBRACK,
    TOK_LBRACE, TOK_RBRACE,
    TOK_DOT,
    TOK_LET, TOK_VAR, TOK_INT, TOK_FLOAT, TOK_CHR, TOK_STR, TOK_ARRAY,
    TOK_IF, TOK_ELIF, TOK_ELSE, TOK_PASS, TOK_WHILE, TOK_DO, TOK_REPEAT, TOK_LOOP, TOK_BREAK, TOK_CONTINUE,
    TOK_FOR, TOK_FOREACH, TOK_IN,
    TOK_CASE, TOK_DEFAULT, TOK_SWITCH,
    TOK_FUNC, TOK_RETURN, TOK_ARROW, TOK_LIMITARROW,
    TOK_PRINT, TOK_INPUT,
    TOK_NULL, TOK_GLOBAL, TOK_FALLTHROUGH, TOK_TRY, TOK_CATCH, TOK_IMPORT, TOK_DICT,
    TOK_VOID, TOK_PTR, TOK_CONST, TOK_STRUCT, TOK_CLASS, TOK_ENUM, TOK_THROW, TOK_DOTDOT, TOK_DOTDOTEQ,
    TOK_ELLIPSIS, TOK_SAFEDOT, TOK_SAFELBRACK, TOK_FINALLY, TOK_IS, TOK_FATARROW, TOK_NAMESPACE, TOK_BACKSLASH,
    TOK_USEROP,      // 用户自定义运算符（operator 定义的那种符号串，strVal 存符号本身）
    TOK_IDENT,
    TOK_EOF, TOK_ERROR
};

// 逗号后面紧跟收尾符 = 尾随逗号（f(1, 2,) / {1, 2,} / func f(int a,)），直接收尾
inline bool isListCloseTok(TokenType t)
{
    return t == TOK_RPAREN || t == TOK_RBRACK || t == TOK_RBRACE;
}

// ---------- 用户自定义运算符 ----------
// 能出现在自定义运算符里的字符（不含 . , ; : \ " ' 括号这类结构性符号）
inline bool isUserOpChar(char c)
{
    return strchr("+-*/%<>=!&|^~?@$\\", c) != nullptr;
}

// 语言本来就有的运算符符号：这些不走 TOK_USEROP，仍旧按标准 token 走
// （重载它们靠 tryOpOverload 里的字符串查表，不需要在词法阶段抢）
inline bool isStdOpSym(const std::string &s)
{
    static const std::set<std::string> std = {
        "+", "-", "*", "/", "%", "=", "==", "!=", "<", ">", "<=", ">=",
        "&&", "||", "&", "|", "^", "~", "!", "?", "??", "**", "<<", ">>",
        "->", "=>", "=~", "!~", "+=", "-=", "*=", "/=", "%=", "++", "--",
        ".", "..", "...", "..=", ":", ";", ",", "(", ")", "[", "]", "{", "}"};
    return std.count(s) > 0;
}

// 已经注册过的自定义运算符符号（Lexer 靠它识别 a %% b 这种写法）
std::set<std::string> g_userOpSyms;

// acc 是不是某个已注册符号的前缀（决定要不要继续往后吃字符）
inline bool userOpHasPrefix(const std::string &acc)
{
    for (auto &s : g_userOpSyms)
        if (s.compare(0, acc.size(), acc) == 0) return true;
    return false;
}

int g_tokLine = 1;   // 最近一次取字符时的行号，Token 构造时取它
int g_tokCol = 1;    // 最近一次取字符时的列号（从 1 开始）
int g_tokSrcId = 0;  // 最近一次取字符时用的是哪份源码，Token 构造时取它
int g_errSrcId = 0;  // 报错位置所在的那份源码

// 报错要能显示源码行，连回放（函数体/循环体）也要对得上：
// 每份被词法分析过的源码留一份，Token 记住自己在哪一份里。
std::vector<std::string> g_srcPool;
int registerSrc(const std::string &s)
{
    if (s.empty()) return -1;
    if (s.size() > 4096)      // 整份脚本：内容相同就复用，别每次重存
    {
        for (size_t i = 0; i < g_srcPool.size(); i++)
            if (g_srcPool[i].size() == s.size() && g_srcPool[i] == s) return (int)i;
    }
    g_srcPool.push_back(s);
    return (int)g_srcPool.size() - 1;
}
int g_errLine = 1;   // 报错时打印的行号
int g_errCol = 1;    // 报错时打印的列号
int g_lastIdentLine = 0;   // 最近吃掉的那个标识符的位置：报「未定义变量」时插入符指它
int g_lastIdentCol = 0;

// --diagnose：错误不打印成人读的文本，收集成 JSON 交给 VS Code 扩展做 Problems 诊断
bool g_diagJson = false;
struct DiagItem
{
    std::string file;
    int line = 1;
    int col = 1;
    std::string msg;
};
std::vector<DiagItem> g_diags;
std::set<std::string> g_diagKeys;              // 「行:列:消息」去重键，循环里同一个错不刷屏
const size_t kDiagMax = 80;                    // 一份诊断最多 80 条（编辑器侧渲染也不至于卡）
std::string g_diagFile;                        // 主脚本路径（诊断里的 file 字段）

struct Token {
    TokenType type;
    double numberVal;
    long long intVal = 0;      // 整数字面量的精确值（numberVal 过 2^53 会丢精度）
    bool hasInt = false;       // intVal 有效
    std::string strVal;
    bool isFloatLit = false;   // 数字字面量带小数点时为 true
    int line = 1;              // 出错时用来指位置
    int col = 1;               // 列号
    int srcId = 0;             // 这个 token 来自哪份源码（回放时也要能追溯回去）

    Token() : type(TOK_EOF), numberVal(0.0), strVal(""), line(g_tokLine), col(g_tokCol), srcId(g_tokSrcId) {}
    Token(TokenType t, double v = 0.0, std::string s = "")
        : type(t), numberVal(v), strVal(std::move(s)), line(g_tokLine), col(g_tokCol), srcId(g_tokSrcId) {}
};

// 运行期错误：只有 try 块里才会真的抛出来（平时还是打印 + 继续）
struct EvalError {
    std::string msg;
    bool fromThrow = false;     // true = 来自 throw（msg 只是展示用，真值在 g_throwVal 里）
    bool fromExit = false;      // true = try 块里调了 exit，catch 能接住
    int exitCode = 0;
    std::string stack;          // 抛出那一刻的调用栈
    int line = 0;
};

// exit(code)：一路冒到最外层，进程按这个码退出
struct ExitSignal {
    int code;
};

bool g_throwErrors = false;   // 在 try 块里：报错改成抛异常，交给 catch
int g_tryDepth = 0;

// 运行期报错默认「收集起来继续跑」，最后统一汇总报错条数；
// --stop-on-error 可以恢复「第一条错就停」。
// 预扫 / 录制阶段（g_exec = false）不触发，免得好几条预扫路径被同一条错误炸掉
struct EscFatal { int code; };
extern bool g_exec;           // 定义在下面
bool g_stopOnError = false;   // --stop-on-error 打开：第一处错就退出
bool g_suppressErr = false;   // try 出错后重扫块尾：静默吃语法，不再报
bool g_trace = false;         // --trace：每条语句执行前打印位置
int g_errorCount = 0;         // 本次运行累计报错条数，决定进程退出码
// 同一个位置同一条消息只打一遍：循环体里写错一行，以前会刷几十万条、
// 控制台直接卡死（实测 30 万次循环喷出 46 MB 文本）。重复的只计数，末尾合并成一行。
static std::set<std::string> g_errSeenKeys;
int g_errDupHidden = 0;       // 被合并掉的重复错误次数
int g_errOverflow = 0;        // 超过打印上限、没显示出来的错误处数
static const int kErrPrintMax = 200;

// --diagnose --run：真跑一遍脚本，好把运行期错误也收进 Problems（编辑器里不用先手跑一遍）
// 但绝不许有副作用：print/input/sleep/exit 吞掉，写盘、删盘、开窗一律假成功
bool g_trial = false;
long long g_trialBudget = 0;                                    // 剩余语句预算，防死循环
long long g_trialInputs = 0;                                    // 试跑里 input() 被调了几次（超过 8 次就停，别让交互脚本空转）
std::chrono::steady_clock::time_point g_trialDeadline;
struct TrialStop {};                                            // 试跑刹车：静默停下，已收集的诊断照常输出

// 错误消息语言：0 = EN-US（默认），1 = ZH-CN，由 --errorlang 设置
int g_errorLang = 0;

// 零散输出（调用栈、打不开文件之类）用这个：一次性二选一
static const char *trMsg(const char *en, const char *zh)
{
    return (g_errorLang == 1) ? zh : en;
}
// ---------- 调用栈（报错时打印「在哪几个函数里」）----------
struct CallFrameInfo {
    std::string func;
    int line;
};
std::vector<CallFrameInfo> g_callStack;

// 调用栈的文本形式：从内往外，一行一层（catch 里 / 未捕获时打印用）
// 太深时掐头去尾，中间只写「... 省略 N 层 ...」，否则递归报错会刷几千行
std::string stackText()
{
    std::string s;
    int n = (int)g_callStack.size();
    const int keep = 12;            // 最多显示 12 层：最内 8 层 + 最外 4 层
    auto one = [&](int i) {
        if (g_errorLang == 1)
            s += "    在 " + g_callStack[i].func + "() 里（第 " +
                 std::to_string(g_callStack[i].line) + " 行调用）\n";
        else
            s += "    in " + g_callStack[i].func + "() (called at line " +
                 std::to_string(g_callStack[i].line) + ")\n";
    };
    if (n > keep)
    {
        int inner = 8, outer = keep - inner;
        for (int i = n - 1; i >= n - inner; i--) one(i);
        s += trMsg("    ... ", "    ... 中间省略 " ) + std::to_string(n - keep) + trMsg(" more frames (older calls) ...\n", " 层更早的调用 ...\n");
        for (int i = outer - 1; i >= 0; i--) one(i);
        return s;
    }
    for (int i = n - 1; i >= 0; i--) one(i);
    return s;
}

// 出错时把出问题的源码行和插入符一起打出来：由当前 Parser 绑定对应的 Lexer。
// 回放模式（token 数组）没有 src，自动跳过，只留原来的行号提示。
class Lexer;
Lexer *g_curLex = nullptr;
void printErrLineCtx(const char *msg);
bool fixupErrToIdent(const char *msg);

// ---------- 错误消息本地化（--errorlang EN-US|ZH-CN）----------
// 错误消息统一走 perr()，格式串是编译期字面量，所以拿格式串当 key 查表最省事：
// 命中就换成中文模板，再用同一组参数 vsnprintf 一次。没命中的保持英文。
// 前缀 "line 1:2: error: " 永远保持英文——扩展的 Problems / ErrorLens 靠它定位。

struct ErrMsgPair { const char *en; const char *zh; };
static const ErrMsgPair g_errMsgTable[] = {
    {"-> func(...) missing )\n", "-> func(...) 少了 )\n"},
    {"... can only spread array, dict or string\n", "... 只能展开数组、字典或字符串\n"},
    {".%s needs an array, but got %s\n", ".%s 需要数组，但拿到的是 %s\n"},
    {".%s takes no arguments\n", ".%s 不接受参数\n"},
    {"'elif' / 'else' without matching 'if'\n", "'elif' / 'else' 没有对应的 'if'\n"},
    {"*%s: not a pointer\n", "*%s：不是指针\n"},
    {"& needs a variable\n", "& 后面要跟一个变量\n"},
    {"&%s: only container elements can be pointed to (&%s[0] / &%s[\"k\"])\n", "&%s：只有容器元素能取地址（&%s[0] / &%s[\"k\"]）\n"},
    {"&%s: undefined var\n", "&%s：未定义的变量\n"},
    {"%s cannot extend itself\n", "%s 不能继承自己\n"},
    {"%s declared as -> func with %d param(s) but returned a func taking %d\n", "%s 声明为 -> func（%d 个参数），但返回的函数接收 %d 个\n"},
    {"%s declared as -> func(...) but returned a non-func value\n", "%s 声明为 -> func(...)，但返回的不是函数\n"},
    {"%s declared as -> func(%d+ param(s)) but returned a func taking %d\n", "%s 声明为 -> func（至少 %d 个参数），但返回的函数接收 %d 个\n"},
    {"%s does not take named arguments\n", "%s 不支持命名实参\n"},
    {"%s expects a %s value\n", "%s 要求 %s 类型的值\n"},
    {"%s has no base class\n", "%s 没有父类\n"},
    {"%s has no getter %s\n", "%s 没有 getter %s\n"},
    {"%s has no method %s\n", "%s 没有方法 %s\n"},
    {"%s has no param named %s\n", "%s 没有名为 %s 的参数\n"},
    {"%s has no static method %s\n", "%s 没有静态方法 %s\n"},
    {"%s has only %d fields, got %d\n", "%s 只有 %d 个字段，却给了 %d 个\n"},
    {"%s is %s, not %s\n", "%s 是 %s，不是 %s\n"},
    {"%s is abstract, cannot instantiate\n", "%s 是抽象类，不能实例化\n"},
    {"%s is const\n", "%s 是常量，不能改\n"},
    {"%s is not an array or string\n", "%s 不是数组也不是字符串\n"},
    {"%s is not indexable\n", "%s 不能用下标访问\n"},
    {"%s must implement abstract method(s): %s\n", "%s 必须实现抽象方法：%s\n"},
    {"%s needs (path, text)\n", "%s 需要 (path, text)\n"},
    {"%s needs (string)\n", "%s 需要 (string)\n"},
    {"%s needs (text, pattern)\n", "%s 需要 (text, pattern)\n"},
    {"%s needs a positive number\n", "%s 要一个正数\n"},
    {"%s outside loop\n", "%s 不在循环里\n"},
    {"%s should return a %s\n", "%s 应该返回 %s\n"},
    {"%s takes %d argument(s), but %d positional given\n", "%s 接收 %d 个参数，但给了 %d 个位置实参\n"},
    {"%s takes %d type argument(s), but %d given\n", "%s 接收 %d 个类型实参，但给了 %d 个\n"},
    {"%s: cannot infer %s (no argument mentions it), pass it explicitly\n", "%s：推断不出 %s（参数里没提到它），请显式指定\n"},
    {"%s: cannot write index %s\n", "%s：写不进下标 %s\n"},
    {"%s: chained write needs the read form of operator[] to return ptr\n", "%s：链式赋值要求 operator[] 的读取形式返回 ptr\n"},
    {"%s: multi-arg subscript can only be the last level\n", "%s：多参数下标只能放在最后一层\n"},
    {"%s: multi-arg subscript has no operator[] write form\n", "%s：多参数下标没有 operator[] 的写入形式\n"},
    {"%s: no element for index %s\n", "%s：下标 %s 没有对应的元素\n"},
    {"%s: operator[] has no write form, add func [](idx, value)\n", "%s：operator[] 没有写入形式，补一个 func [](idx, value)\n"},
    {"%s: param %s given twice\n", "%s：参数 %s 给了两次\n"},
    {"%s: path is empty\n", "%s：路径是空的\n"},
    {"%s: path must be a string, got %s (check the argument order)\n", "%s：路径必须是字符串，拿到的是 %s（检查一下参数顺序）\n"},
    {"%s.%s is not a field\n", "%s.%s 不是字段\n"},
    {"%s.%s is private\n", "%s.%s 是私有的\n"},
    {"%s.%s: cannot infer %s (no argument mentions it)\n", "%s.%s：推断不出 %s（参数里没提到它）\n"},
    {"a generator cannot be restarted, call the func again\n", "生成器不能重启，再调用一次函数\n"},
    {"alias %s points to itself\n", "别名 %s 指向自己\n"},
    {"alias loop: %s -> %s\n", "别名成环：%s -> %s\n"},
    {"argument %d of %s must be a variable (declared as type &name)\n", "%s 的第 %d 个参数必须是变量（形参写成 类型 &name）\n"},
    {"argument %d of %s.%s must be a variable (declared as type &name)\n", "%s.%s 的第 %d 个参数必须是变量（形参写成 类型 &name）\n"},
    {"arrow params missing )\n", "箭头函数参数少了 )\n"},
    {"assert failed: %s\n", "assert 失败：%s\n"},
    {"bad destructuring pattern\n", "解构写法不对\n"},
    {"bad regex '%s': %s\n", "正则写错了 '%s'：%s\n"},
    {"bad type in -> func(...)\n", "-> func(...) 里的类型不对\n"},
    {"call too deep (%s)\n", "调用层数太深（%s）\n"},
    {"cannot assign to a slice\n", "切片不能赋值\n"},
    {"cannot convert array to chr\n", "数组转不成 chr\n"},
    {"cannot create generator fiber\n", "创建生成器协程失败\n"},
    {"cannot open %s for import\n", "打不开 %s，import 失败\n"},
    {"cannot open dir %s\n", "打不开目录 %s\n"},
    {"cannot open file %s\n", "打不开文件 %s\n"},
    {"cannot read %s\n", "读不了 %s\n"},
    {"cannot switch this thread to a fiber, generator unavailable\n", "无法把当前线程切到协程，生成器不可用\n"},
    {"cannot write %s: '%c' is not allowed in Windows file names (use '-' or '_')\n", "写不了 %s：Windows 文件名里不能有 '%c'（换成 '-' 或 '_'）\n"},
    {"cannot write %s\n", "写不了 %s\n"},
    {"catch missing )\n", "catch 少了 )\n"},
    {"char literal must contain exactly one character\n", "字符字面量只能有一个字符\n"},
    {"dangling pointer %s\n", "指针 %s 已经悬空\n"},
    {"declaration has %d names but %d values\n", "声明里有 %d 个名字，但给了 %d 个值\n"},
    {"declaration needs %d values, got %d\n", "声明需要 %d 个值，却给了 %d 个\n"},
    {"defer only works inside a func\n", "defer 只能写在函数里\n"},
    {"deref needs a pointer\n", "解引用要一个指针\n"},
    {"destructuring needs %d values, got %d\n", "解构需要 %d 个值，却给了 %d 个\n"},
    {"destructuring needs an array, got %s\n", "解构要一个数组，拿到的是 %s\n"},
    {"destructuring pattern missing ]\n", "解构写法少了 ]\n"},
{"destructuring pattern missing }\n", "解构写法少了 }\n"},
{"dict destructuring needs ':' after key\n", "字典解构里 key 后面要 ':'\n"},
{"dict destructuring needs a dict, got %s\n", "字典解构要一个字典，拿到的是 %s\n"},
    {"dict key must be a string, name or number\n", "字典的键只能是字符串、名字或数字\n"},
    {"divide by zero\n", "除以零\n"},
    {"decimal: bad number '%s'\n", "decimal：数字格式不对（'%s'）\n"},
    {"expected an indented block after ':'\n", "':' 后面应该是一个缩进块\n"},
    {"expected an indented block after ':' (next line indent %d, same as or shallower than %d; Tab counts as 4 spaces)\n",
     "':' 后面应该是一个缩进块（下一行缩进 %d，和冒号那行（%d）一样深或更浅；Tab 按 4 个空格算）\n"},
    {"exponent too large\n", "指数太大\n"},
    {"find needs (string, sub)\n", "find 需要 (string, sub)\n"},
    {"foreach needs an array, dict, a string or an object with iter()\n", "foreach 需要数组、字典、字符串，或者写了 iter() 的对象\n"},
    {"func params missing )\n", "函数参数少了 )\n"},
    {"gen has no method %s (only next() and done())\n", "生成器没有方法 %s（只有 next() 和 done()）\n"},
    {"import needs (path)\n", "import 需要 (path)\n"},
    {"import too deep (%s)\n", "import 层数太深（%s）\n"},
    {"index %lld out of range (size %d)\n", "下标 %lld 越界（长度 %d）\n"},
    {"input accept at most one prompt string\n", "input 最多接受一个提示字符串\n"},
    {"input need ()\n", "input 需要 ()\n"},
    {"integer too large (%d bits, limit %d)\n", "整数太大（%d 位，上限 %d）\n"},
    {"integer too large (%lld bits, limit %d)\n", "整数太大（%lld 位，上限 %d）\n"},
    {"join needs (array, sep)\n", "join 需要 (array, sep)\n"},
    {"lambda params missing )\n", "lambda 参数少了 )\n"},
    {"len needs (x)\n", "len 需要 (x)\n"},
    {"method params missing )\n", "方法参数少了 )\n"},
    {"missing ) in ?. call\n", "?. 调用少了 )\n"},
    {"missing ) in .%s(...)\n", ".%s(...) 少了 )\n"},
    {"missing ) in %s.%s(...)\n", "%s.%s(...) 少了 )\n"},
    {"missing ) in %s(...)\n", "%s(...) 少了 )\n"},
    {"missing ) in call %s(...)\n", "调用 %s(...) 时少了 )\n"},
    {"missing ) in call\n", "调用少了 )\n"},
    {"missing ) in function value call\n", "函数值调用少了 )\n"},
    {"missing ) in super.%s(...)\n", "super.%s(...) 少了 )\n"},
    {"missing ] after &\n", "& 后面少了 ]\n"},
    {"missing ] after slice\n", "切片后面少了 ]\n"},
    {"missing ]\n", "少了 ]\n"},
    {"missing } in dict literal\n", "字典字面量少了 }\n"},
    {"missing }\n", "少了 }\n"},
    {"modulo by zero\n", "对零取模\n"},
    {"multi-arg subscript needs operator[]\n", "多参数下标需要 operator[]\n"},
    {"multi-assign has %d names but %d values\n", "多重赋值有 %d 个名字，但给了 %d 个值\n"},
    {"multi-assign needs %d values, got %d\n", "多重赋值需要 %d 个值，却给了 %d 个\n"},
    {"need ',' or ';' after for condition\n", "for 条件后面要 ',' 或 ';'\n"},
    {"need ',' or ';' after for init\n", "for 初始化后面要 ',' 或 ';'\n"},
    {"need ':' / '{' / 缩进块 after do\n", "do 后面要 ':' / '{' / 缩进块\n"},
    {"need ':' after case\n", "case 后面要 ':'\n"},
    {"need ':' after default\n", "default 后面要 ':'\n"},
    {"need ':' after dict key\n", "字典的键后面要 ':'\n"},
    {"need ':' after match pattern\n", "match 模式后面要 ':'\n"},
    {"need ':' in ?: expression\n", "?: 表达式里少了 ':'\n"},
    {"need ':' or '{' after elif condition\n", "elif 条件后面要 ':' 或 '{'\n"},
    {"need ':' or '{' after else\n", "else 后面要 ':' 或 '{'\n"},
    {"need ':' or '{' after for header\n", "for 头部后面要 ':' 或 '{'\n"},
    {"need ':' or '{' after foreach ... in ...\n", "foreach ... in ... 后面要 ':' 或 '{'\n"},
    {"need ':' or '{' after if condition\n", "if 条件后面要 ':' 或 '{'\n"},
    {"need ':' or '{' after loop else\n", "循环的 else 后面要 ':' 或 '{'\n"},
    {"need ':' or '{' after while condition\n", "while 条件后面要 ':' 或 '{'\n"},
    {"need '(' after %s %s\n", "%s %s 后面要 '('\n"},
    {"need '(' after func name\n", "函数名后面要 '('\n"},
    {"need '(' after method name\n", "方法名后面要 '('\n"},
    {"need '(' after operator %s\n", "operator %s 后面要 '('\n"},
    {"need ')' after '(' in operator\n", "operator 里的 '(' 后面要 ')'\n"},
    {"need ')' to make operator()\n", "要补上 ')' 才能组成 operator()\n"},
    {"need ']' after '[' in operator\n", "operator 里的 '[' 后面要 ']'\n"},
    {"need ']' to make operator[]\n", "要补上 ']' 才能组成 operator[]\n"},
    {"need '{' after %s %s\n", "%s %s 后面要 '{'\n"},
    {"need '{' after catch\n", "catch 后面要 '{'\n"},
    {"need '{' after defer\n", "defer 后面要 '{'\n"},
    {"need '{' after enum %s\n", "enum %s 后面要 '{'\n"},
    {"need '{' after finally\n", "finally 后面要 '{'\n"},
    {"need '{' after match expression\n", "match 表达式后面要 '{'\n"},
    {"need '{' after namespace name\n", "namespace 名字后面要 '{'\n"},
    {"need '{' after switch expression\n", "switch 表达式后面要 '{'\n"},
    {"need '{' after try\n", "try 后面要 '{'\n"},
    {"need '{' for func body\n", "函数体少了 '{'\n"},
    {"need '{' for lambda body\n", "lambda 体少了 '{'\n"},
    {"need '{' for method body\n", "方法体少了 '{'\n"},
    {"need '{' for operator body\n", "operator 体少了 '{'\n"},
    {"need '=' after for var\n", "for 的变量后面要 '='\n"},
    {"need 'catch' or 'finally' after try block\n", "try 块后面要有 'catch' 或 'finally'\n"},
    {"need 'in' after foreach var\n", "foreach 的变量后面要 'in'\n"},
    {"need 'while cond' after do block\n", "do 块后面要有 'while 条件'\n"},
    {"need ( after .%s\n", ".%s 后面要 (\n"},
    {"need ( after super.%s\n", "super.%s 后面要 (\n"},
    {"need = after %s %s\n", "%s %s 后面要 =\n"},
    {"need = after const name\n", "const 名字后面要 =\n"},
    {"need = after destructuring pattern\n", "解构写法后面要 =\n"},
    {"need => in arrow func\n", "箭头函数里少了 =>\n"},
    {"need a %s name\n", "这里要一个 %s 名字\n"},
    {"need a base class name after ':'\n", "':' 后面要一个父类名\n"},
    {"need a class name after 'is'\n", "'is' 后面要一个类名\n"},
    {"need a field name after '.' in &\n", "& 里的 '.' 后面要一个字段名\n"},
    {"need a field name after '.'\n", "'.' 后面要一个字段名\n"},
    {"need a field name in %s %s\n", "%s %s 里要一个字段名\n"},
    {"need a field or method name after '?.'\n", "'?.' 后面要一个字段或方法名\n"},
    {"need a file path after import\n", "import 后面要一个文件路径\n"},
    {"need a func name after func\n", "func 后面要一个函数名\n"},
    {"need a member name in enum %s\n", "enum %s 里要一个成员名\n"},
    {"need a method name after '.'\n", "'.' 后面要一个方法名\n"},
    {"need a method name after func (token type %d)\n", "func 后面要一个方法名（记号类型 %d）\n"},
    {"need a method name after super.\n", "super. 后面要一个方法名\n"},
    {"need a name after const\n", "const 后面要一个名字\n"},
    {"need a namespace name after 'as'\n", "'as' 后面要一个命名空间名\n"},
    {"need a namespace name after namespace\n", "namespace 后面要一个命名空间名\n"},
    {"need a param name before =>\n", "=> 前面要一个参数名\n"},
    {"need a param name in arrow func\n", "箭头函数里要一个参数名\n"},
    {"need a param name in lambda\n", "lambda 里要一个参数名\n"},
    {"need a param name in method %s\n", "方法 %s 里要一个参数名\n"},
    {"need a param name in operator %s\n", "operator %s 里要一个参数名\n"},
    {"only one statement after 'repeat :', use { } for a multi-line body\n", "'repeat :' 后面只写一行，多行请用 { }\n"},
    {"only one statement after 'loop :', use { } for a multi-line body\n", "'loop :' 后面只写一行，多行请用 { }\n"},
    {"need a param name\n", "这里要一个参数名\n"},
    {"need a type after -> in lambda\n", "lambda 里 -> 后面要一个类型\n"},
    {"need a type after ->\n", "-> 后面要一个类型\n"},
    {"need a type after '->' in -> func(...)\n", "-> func(...) 里 '->' 后面要一个类型\n"},
    {"need a var name after ','\n", "',' 后面要一个变量名\n"},
    {"need a var name after for\n", "for 后面要一个变量名\n"},
    {"need a var name after foreach\n", "foreach 后面要一个变量名\n"},
    {"need a variable after '%s'\n", "'%s' 后面要一个变量\n"},
    {"need a variable after '++' / '--'\n", "'++' / '--' 后面要一个变量\n"},
    {"need an enum name\n", "这里要一个 enum 名字\n"},
    {"need an operator symbol after operator\n", "operator 后面要一个运算符符号\n"},
    {"need var name after ','\n", "',' 后面要一个变量名\n"},
    {"need var name after type keyword\n", "类型关键字后面要一个变量名\n"},
    {"no operator %s matches these operands\n", "没有匹配这些操作数的 operator %s\n"},
    {"no operator() matches this call\n", "没有匹配这次调用的 operator()\n"},
    {"no such func %s\n", "没有这个函数 %s\n"},
    {"null only supports == / !=\n", "null 只支持 == / !=\n"},
    {"null pointer dereference\n", "空指针解引用\n"},
    {"objects only support == / != / < / > / <= / >=\n", "对象只支持 == / != / < / > / <= / >=\n"},
    {"operator params missing )\n", "operator 参数少了 )\n"},
    {"package not installed: %s (install it with: esc --add owner/repo)\n", "包没装：%s（装一下：esc --add owner/repo）\n"},
    {"panic: %s\n", "panic：%s\n"},
    {"pointer only supports == / !=\n", "指针只支持 == / !=\n"},
    {"positional argument cannot follow a named one (in .%s(...))\n", "位置实参不能跟在命名实参后面（在 .%s(...) 里）\n"},
    {"positional argument cannot follow a named one (in %s(...))\n", "位置实参不能跟在命名实参后面（在 %s(...) 里）\n"},
    {"positional argument cannot follow a named one (in static call)\n", "位置实参不能跟在命名实参后面（静态调用里）\n"},
    {"positional argument cannot follow a named one in %s(...)\n", "位置实参不能跟在命名实参后面：%s(...)\n"},
    {"print missing )\n", "print 少了 )\n"},
    {"print need ()\n", "print 需要 ()\n"},
    {"range step cannot be 0\n", "区间步长不能是 0\n"},
    {"range step must not be 0\n", "区间步长不能是 0\n"},
    {"range too large (%lld)\n", "区间太大（%lld）\n"},
    {"readText needs (path)\n", "readText 需要 (path)\n"},
    {"replace needs (string, from, to)\n", "replace 需要 (string, from, to)\n"},
    {"return outside func\n", "return 写在了函数外面\n"},
    {"shift count %lld is negative\n", "位移位数 %lld 是负数\n"},
    {"shift count too large\n", "位移位数太大\n"},
    {"split needs (string, sep)\n", "split 需要 (string, sep)\n"},
    {"split sep cannot be empty\n", "split 的分隔符不能是空字符串\n"},
    {"log base needs a positive number other than 1\n", "log 的底要一个不等于 1 的正数\n"},
    {"log needs a positive number\n", "log 要一个正数\n"},
    {"sqrt needs a non-negative number\n", "sqrt 要一个非负数\n"},
    {"need a param name in def\n", "def 里要写参数名\n"},
    {"def missing )\n", "def 少了 )\n"},
    {"def needs '=' before the expression, e.g. def f(x) = x*x\n", "def 里要写 =，例如 def f(x) = x*x\n"},    {"limit needs a variable name, e.g. limit(x --> 2, x*x)\n", "limit 里要写变量名，例如 limit(x --> 2, x*x)\n"},
    {"limit needs --> for the approach, e.g. limit(x --> 2, x*x)\n", "limit 里要用 --> 写趋近，例如 limit(x --> 2, x*x)\n"},
    {"limit needs a comma: limit(x --> 2, expression)\n", "limit 少一个逗号：limit(x --> 2, 表达式)\n"},
    {"limit missing )\n", "limit 少一个 )\n"},
    {"the limit goes to infinity\n", "该极限趋于无穷\n"},
    {"limit target is not a finite number\n", "limit 的趋近目标不是有限数\n"},
    {"left and right limits differ (left %s, right %s)\n", "左右极限不相等（左 %s，右 %s）\n"},    {"factorial needs a non-negative integer\n", "factorial 要一个非负整数\n"},
    {"factorial argument is too large (limit %d)\n", "factorial 的参数太大（上限 %d）\n"},
    {"%s needs non-negative integers\n", "%s 要非负整数\n"},
    {"%s argument is too large (limit %d)\n", "%s 的参数太大（上限 %d）\n"},
    {"%s argument is too large (64-bit limit)\n", "%s 的参数太大（只支持 64 位以内）\n"},
    {"nextPrime argument is too large (64-bit limit)\n", "nextPrime 的参数太大（只支持 64 位以内）\n"},    {"stray '*/' (no matching /*)\n", "多余的 '*/'（前面没有配对的 /*）\n"},
    {"string too long\n", "字符串太长\n"},
    {"struct cannot extend another type (only class / interface do)\n", "struct 不能继承（只有 class / interface 能继承）\n"},
    {"substr needs (string, start [, count])\n", "substr 需要 (string, start [, count])\n"},
    {"switch missing )\n", "switch 少了 )\n"},
    {"this function is declared -> void; return without a value\n", "这个函数声明为 -> void，return 后面不能带值\n"},
    {"trim needs (string)\n", "trim 需要 (string)\n"},
    {"uncaught error in generator %s: %s\n", "生成器 %s 里未捕获的错误：%s\n"},
    {"unclosed ' literal\n", "' 字面量没闭合\n"},
    {"unclosed /* block comment\n", "/* 块注释没闭合\n"},
    {"unclosed ${ in string\n", "字符串里的 ${ 没闭合\n"},
    {"unclosed string\n", "字符串没闭合\n"},
    {"undefined var %s\n", "未定义的变量 %s\n"},
    {"unexpected token\n", "不该出现的记号\n"},
    {"unknown base class %s\n", "不认识的父类 %s\n"},
    {"unknown dict method .%s\n", "字典没有方法 .%s\n"},
    {"unknown method .%s\n", "没有方法 .%s\n"},
    {"unknown string method .%s\n", "字符串没有方法 .%s\n"},
    {"value is not an array, dict or string\n", "值不是数组、字典或字符串\n"},
    {"yield can only be used inside a function\n", "yield 只能写在函数里\n"},
    {"%s: %s\n", "%s：%s\n"},
    {"%s.%s: %s\n", "%s.%s：%s\n"},
    {".%s %s\n", ".%s %s\n"},
    {"expected: using 别名 replace 目标\n", "需要：using 别名 替换 目标\n"},
    {"operator %s inside a class must not repeat the left operand '%s' "
     "(write %s(...) and use `this`)\n",
     "类内运算符 %s 不要重复写左操作数 '%s'（写成 %s(...)，里面用 this）\n"},
    {nullptr, nullptr}
};

// 按格式串查中文模板；没有就返回 nullptr（保持英文）
static const char *errMsgZh(const char *fmt)
{
    for (int i = 0; g_errMsgTable[i].en != nullptr; i++)
        if (std::strcmp(g_errMsgTable[i].en, fmt) == 0) return g_errMsgTable[i].zh;
    return nullptr;
}

// 同一条词法错误只报一次（录制回放会把同一行扫好几遍，否则一次写错刷出五六条）
static std::set<std::string> g_lexSeen;
static bool lexErrOnce(const char *tag, int sid, int ln, int cl)
{
    char k[96];
    snprintf(k, sizeof(k), "%s:%d:%d:%d", tag, sid, ln, cl);
    if (g_lexSeen.find(k) != g_lexSeen.end()) return false;
    g_lexSeen.insert(k);
    return true;
}

// ---------- 按函数 profile（--profile） ----------
// 统计具名函数 / 方法 / 静态方法 / 函数值调用；lambda 与生成器不单独列。
// self = 本函数自己花的（已扣掉子调用），total = 含子调用，递归会在 total 里重复累加。
struct ProfEntry { long long calls = 0; double ns = 0.0; double selfNs = 0.0; };
static bool g_profMode = false;
static std::map<std::string, ProfEntry> g_prof;

struct ProfFrame { std::string key; long long t0; double childNs; };
static std::vector<ProfFrame> g_profStack;

static inline long long profNowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct ProfTimer
{
    bool on;
    size_t idx;
    explicit ProfTimer(const std::string &k) : on(g_profMode), idx(0)
    {
        if (!on) return;
        ProfFrame f;
        f.key = k;
        f.t0 = profNowNs();
        f.childNs = 0.0;
        g_profStack.push_back(f);
        idx = g_profStack.size() - 1;
    }
    ~ProfTimer()
    {
        if (!on) return;
        double total = (double)(profNowNs() - g_profStack[idx].t0);
        std::string k = g_profStack[idx].key;
        double child = g_profStack[idx].childNs;
        g_profStack.pop_back();
        ProfEntry &e = g_prof[k];
        e.calls++;
        e.ns += total;
        e.selfNs += (child < total) ? (total - child) : 0.0;
        if (!g_profStack.empty()) g_profStack.back().childNs += total;
    }
};

static void printProfile(double totalMs)
{
    if (!g_profMode || g_prof.empty()) return;
    std::vector<std::pair<std::string, ProfEntry>> v(g_prof.begin(), g_prof.end());
    std::sort(v.begin(), v.end(),
              [](const std::pair<std::string, ProfEntry> &a, const std::pair<std::string, ProfEntry> &b) {
                  return a.second.selfNs > b.second.selfNs;
              });
    size_t top = v.size() < 30 ? v.size() : 30;
    if (g_errorLang == 1)
        printf("[profile] 按自身耗时排序前 %d 个（程序总耗时 %.2f ms）\n", (int)top, totalMs);
    else
        printf("[profile] top %d by self time (total %.2f ms)\n", (int)top, totalMs);
    printf("  %-30s %8s %11s %11s %7s\n", "func", "calls", "self ms", "total ms", "share");
    for (size_t i = 0; i < top; i++)
    {
        double selfMs = v[i].second.selfNs / 1e6;
        double totMs = v[i].second.ns / 1e6;
        double share = totalMs > 0.0 ? selfMs / totalMs * 100.0 : 0.0;
        printf("  %-30s %8lld %11.3f %11.3f %6.1f%%\n", v[i].first.c_str(), v[i].second.calls, selfMs, totMs, share);
    }
}
// 报错统一入口：自动带上行号
void perr(const char *fmt, ...)
{
    if (g_suppressErr) return;   // 重扫块尾：只吃语法，不再重复报
    char buf[1024];
    const char *fmtUse = fmt;
    if (g_errorLang == 1)
    {
        const char *z = errMsgZh(fmt);
        if (z) fmtUse = z;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmtUse, ap);
    va_end(ap);

    if (g_throwErrors && g_tryDepth > 0)
    {
        std::string m(buf);
        while (!m.empty() && (m.back() == '\n' || m.back() == ' ' || m.back() == '\r'))
            m.pop_back();                     // 去掉结尾换行，catch 里拼字符串好看点
        char full[1200];
        snprintf(full, sizeof(full), "line %d:%d: %s", g_errLine, g_errCol, m.c_str());
        EvalError ex;
        ex.msg = full;
        ex.stack = stackText();
        ex.line = g_errLine;
        throw ex;                             // try 块里：变成异常
    }
    // 「undefined var 名字」：报错列常常已经滑到后一个 token 上，先把它对齐到名字本身
    fixupErrToIdent(buf);
    if (g_diagJson)
    {
        // --diagnose：不打印，收集成一条 JSON 诊断
        std::string m(buf);
        while (!m.empty() && (m.back() == '\n' || m.back() == '\r' || m.back() == ' ')) m.pop_back();
        DiagItem d;
        d.file = g_diagFile;
        d.line = g_errLine;
        d.col = g_errCol;
        d.msg = m;
        // 去重 + 限条：循环里的同一个错误只留一条，免得 Problems 被刷爆、JSON 涨到几 MB
        std::string key = std::to_string(d.line) + ":" + std::to_string(d.col) + ":" + d.msg;
        if (g_diags.size() < kDiagMax && g_diagKeys.insert(key).second)
            g_diags.push_back(d);
        g_errorCount++;
        if (g_stopOnError && g_exec) throw EscFatal{2};
        return;
    }
    // 去重 + 限条（普通执行路径同样要挡：循环里同一行报错会被重复触发）
    std::string key = std::to_string(g_errLine) + ":" + std::to_string(g_errCol) + ":" + std::string(buf);
    if (!g_errSeenKeys.insert(key).second) { g_errDupHidden++; return; }
    if ((int)g_errSeenKeys.size() > kErrPrintMax) { g_errOverflow++; g_errorCount++; return; }

    printf("line %d:%d: error: ", g_errLine, g_errCol);
    printf("%s", buf);
    printErrLineCtx(buf);
    // 出错时把函数调用链打出来（太深会自动省略中间层）
    std::string st = stackText();
    if (!st.empty()) printf("%s", st.c_str());

    g_errorCount++;
    if (g_stopOnError && g_exec) throw EscFatal{2};   // 停在这里，别再拿 0 往下跑
}

// JSON 字符串转义（--diagnose 的输出；UTF-8 字节原样透传）
std::string jsonEsc(const std::string &s)
{
    std::string o;
    for (unsigned char c : s)
    {
        if (c == '"') o += "\\\"";
        else if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c == '\t') o += "\\t";
        else if (c < 0x20)
        {
            char b[8];
            snprintf(b, sizeof(b), "\\u%04x", c);
            o += b;
        }
        else o += (char)c;
    }
    return o;
}

// ---------- 编码桥 ----------
// 内部字符串统一 UTF-8（脚本文件、源码字面量都是 UTF-8），
// 但 Windows 的 argv / 文件 API 走 ANSI 代码页，两头各需要一个转换。
std::string ansiToUtf8(const std::string &s)
{
#ifdef _WIN32
    if (GetACP() == 65001) return s;                  // 系统已开 UTF-8 全局：本来就是一回事
    int n = MultiByteToWideChar(0, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return s;
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(0, 0, s.c_str(), (int)s.size(), &w[0], n);
    int m = WideCharToMultiByte(65001, 0, w.c_str(), n, nullptr, 0, nullptr, nullptr);
    if (m <= 0) return s;
    std::string r((size_t)m, '\0');
    WideCharToMultiByte(65001, 0, w.c_str(), n, &r[0], m, nullptr, nullptr);
    return r;
#else
    return s;
#endif
}

std::string ioPath(const std::string &u8)
{
#ifdef _WIN32
    if (GetACP() == 65001) return u8;
    int n = MultiByteToWideChar(65001, 0, u8.c_str(), (int)u8.size(), nullptr, 0);
    if (n <= 0) return u8;
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(65001, 0, u8.c_str(), (int)u8.size(), &w[0], n);
    int m = WideCharToMultiByte(0, 0, w.c_str(), n, nullptr, 0, nullptr, nullptr);
    if (m <= 0) return u8;
    std::string r((size_t)m, '\0');
    WideCharToMultiByte(0, 0, w.c_str(), n, &r[0], m, nullptr, nullptr);
    return r;
#else
    return u8;
#endif
}

struct Variant;

// ---------------- 任意精度整数 ----------------
// int 不封顶（和 Python 一样）：小整数还是 long long（快），一旦溢出就自动提升成 BigInt，
// 结果落回 long long 范围再降回去——用户看到的始终是一个 int 类型。
struct BigInt
{
    int sign = 0;                 // -1 / 0 / 1
    std::vector<uint32_t> mag;    // 小端 32 位 limb，无前导零

    static const int MAX_BITS = 1 << 22;    // 上限约 126 万位十进制，防止 2**100000000 撑爆内存

    int bits() const
    {
        if (mag.empty()) return 0;
        uint32_t top = mag.back();
        int b = 32 * ((int)mag.size() - 1);
        while (top) { b++; top >>= 1; }
        return b;
    }
    bool isZero() const { return sign == 0; }
    void norm()
    {
        while (!mag.empty() && mag.back() == 0) mag.pop_back();
        if (mag.empty()) sign = 0;
    }
    static BigInt zero() { return BigInt(); }
    static BigInt fromLL(long long v)
    {
        BigInt r;
        if (v == 0) return r;
        r.sign = (v < 0) ? -1 : 1;
        unsigned long long u = (v < 0) ? (0ULL - (unsigned long long)v) : (unsigned long long)v;
        while (u) { r.mag.push_back((uint32_t)(u & 0xFFFFFFFFu)); u >>= 32; }
        return r;
    }
    // 能塞进 long long 就塞，塞不进返回 false
    bool toLL(long long &out) const
    {
        if (sign == 0) { out = 0; return true; }
        if (mag.size() > 2) return false;
        unsigned long long u = mag[0];
        if (mag.size() > 1) u |= ((unsigned long long)mag[1]) << 32;
        if (sign > 0)
        {
            if (u > 0x7FFFFFFFFFFFFFFFULL) return false;
            out = (long long)u;
            return true;
        }
        if (u > 0x8000000000000000ULL) return false;
        out = (long long)(0ULL - u);
        return true;
    }
    std::string str() const
    {
        if (sign == 0) return "0";
        std::vector<uint32_t> t = mag;
        std::vector<uint32_t> parts;          // 低位段在前，每段 9 个十进制位
        const uint32_t BASE = 1000000000u;
        while (!t.empty())
        {
            unsigned long long rem = 0;
            for (int i = (int)t.size() - 1; i >= 0; i--)
            {
                unsigned long long cur = (rem << 32) | t[i];
                t[i] = (uint32_t)(cur / BASE);
                rem = cur % BASE;
            }
            while (!t.empty() && t.back() == 0) t.pop_back();
            parts.push_back((uint32_t)rem);
        }
        std::string out;
        char buf[16];
        snprintf(buf, sizeof(buf), "%u", parts.back());      // 最高段不补零
        out += buf;
        for (int i = (int)parts.size() - 2; i >= 0; i--)
        {
            snprintf(buf, sizeof(buf), "%09u", parts[i]);
            out += buf;
        }
        if (sign < 0) return "-" + out;
        return out;
    }
    static BigInt parse(const std::string &s, int base = 10)
    {
        BigInt r;
        size_t i = 0;
        bool neg = false;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) { neg = (s[i] == '-'); i++; }
        if (base == 10 && i + 1 < s.size() && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X'))
        {
            base = 16;
            i += 2;
        }
        else if (base == 10 && i + 1 < s.size() && s[i] == '0' && (s[i + 1] == 'b' || s[i + 1] == 'B'))
        {
            base = 2;
            i += 2;
        }
        else if (base == 10 && i + 1 < s.size() && s[i] == '0' && (s[i + 1] == 'o' || s[i + 1] == 'O'))
        {
            base = 8;
            i += 2;
        }
        for (; i < s.size(); i++)
        {
            int d;
            if (isdigit((unsigned char)s[i])) d = s[i] - '0';
            else if (isalpha((unsigned char)s[i])) d = tolower((unsigned char)s[i]) - 'a' + 10;
            else break;
            if (d < 0 || d >= base) break;
            r = mulSmallAdd(r, (uint32_t)base, (uint32_t)d);
        }
        if (neg && r.sign) r.sign = -1;
        return r;
    }
    // r = r * m + a（m、a 都是小整数，用来做十进制/十六进制累乘）
    static BigInt mulSmallAdd(const BigInt &r, uint32_t m, uint32_t a)
    {
        BigInt out;
        out.sign = r.sign;
        out.mag = r.mag;
        unsigned long long carry = a;
        for (size_t i = 0; i < out.mag.size() || carry; i++)
        {
            if (i == out.mag.size()) out.mag.push_back(0);
            unsigned long long cur = (unsigned long long)out.mag[i] * m + carry;
            out.mag[i] = (uint32_t)(cur & 0xFFFFFFFFu);
            carry = cur >> 32;
        }
        if (out.sign == 0 && a != 0) out.sign = 1;
        out.norm();
        return out;
    }
    static int cmpMag(const BigInt &a, const BigInt &b)
    {
        if (a.mag.size() != b.mag.size()) return a.mag.size() < b.mag.size() ? -1 : 1;
        for (int i = (int)a.mag.size() - 1; i >= 0; i--)
            if (a.mag[i] != b.mag[i]) return a.mag[i] < b.mag[i] ? -1 : 1;
        return 0;
    }
    static int cmp(const BigInt &a, const BigInt &b)
    {
        if (a.sign != b.sign) return a.sign < b.sign ? -1 : 1;
        if (a.sign == 0) return 0;
        int c = cmpMag(a, b);
        return (a.sign > 0) ? c : -c;
    }
    static BigInt addMag(const BigInt &a, const BigInt &b)
    {
        BigInt out;
        out.sign = 1;
        const size_t n = std::max(a.mag.size(), b.mag.size());
        out.mag.resize(n + 1, 0);
        unsigned long long carry = 0;
        for (size_t i = 0; i < n; i++)
        {
            unsigned long long cur = carry;
            if (i < a.mag.size()) cur += a.mag[i];
            if (i < b.mag.size()) cur += b.mag[i];
            out.mag[i] = (uint32_t)(cur & 0xFFFFFFFFu);
            carry = cur >> 32;
        }
        out.mag[n] = (uint32_t)carry;
        out.norm();
        return out;
    }
    // |a| - |b|，要求 |a| >= |b|
    static BigInt subMag(const BigInt &a, const BigInt &b)
    {
        BigInt out;
        out.sign = 1;
        out.mag.resize(a.mag.size(), 0);
        long long borrow = 0;
        for (size_t i = 0; i < a.mag.size(); i++)
        {
            long long cur = (long long)a.mag[i] - borrow - (i < b.mag.size() ? (long long)b.mag[i] : 0);
            if (cur < 0) { cur += 4294967296LL; borrow = 1; }
            else borrow = 0;
            out.mag[i] = (uint32_t)cur;
        }
        out.norm();
        return out;
    }
    static BigInt add(const BigInt &a, const BigInt &b)
    {
        if (a.sign == 0) return b;
        if (b.sign == 0) return a;
        if (a.sign == b.sign)
        {
            BigInt r = addMag(a, b);
            r.sign = a.sign;
            return r;
        }
        int c = cmpMag(a, b);
        if (c == 0) return BigInt();
        BigInt r = (c > 0) ? subMag(a, b) : subMag(b, a);
        r.sign = (c > 0) ? a.sign : b.sign;
        return r;
    }
    static BigInt neg(const BigInt &a)
    {
        BigInt r = a;
        r.sign = -r.sign;
        return r;
    }
    static BigInt sub(const BigInt &a, const BigInt &b) { return add(a, neg(b)); }
    static BigInt mul(const BigInt &a, const BigInt &b)
    {
        BigInt out;
        if (a.sign == 0 || b.sign == 0) return out;
        out.sign = a.sign * b.sign;
        out.mag.assign(a.mag.size() + b.mag.size() + 1, 0);
        for (size_t i = 0; i < a.mag.size(); i++)
        {
            unsigned long long carry = 0;
            for (size_t j = 0; j < b.mag.size(); j++)
            {
                unsigned long long cur = (unsigned long long)a.mag[i] * b.mag[j] + out.mag[i + j] + carry;
                out.mag[i + j] = (uint32_t)(cur & 0xFFFFFFFFu);
                carry = cur >> 32;
            }
            size_t k = i + b.mag.size();
            while (carry)
            {
                unsigned long long cur = (unsigned long long)out.mag[k] + carry;
                out.mag[k] = (uint32_t)(cur & 0xFFFFFFFFu);
                carry = cur >> 32;
                k++;
            }
        }
        out.norm();
        return out;
    }
    static BigInt shlBits(const BigInt &a, long long n)
    {
        if (a.sign == 0 || n == 0) return a;
        BigInt out;
        out.sign = a.sign;
        long long limbShift = n / 32, bitShift = n % 32;
        out.mag.assign(a.mag.size() + (size_t)limbShift + 1, 0);
        for (size_t i = 0; i < a.mag.size(); i++)
        {
            unsigned long long v = (unsigned long long)a.mag[i] << bitShift;
            out.mag[i + limbShift] |= (uint32_t)(v & 0xFFFFFFFFu);
            out.mag[i + limbShift + 1] |= (uint32_t)(v >> 32);
        }
        out.norm();
        return out;
    }
    // 算术右移（向负无穷），与 Python 的 >> 一致
    static BigInt shrBits(const BigInt &a, long long n)
    {
        if (a.sign == 0 || n == 0) return a;
        if (a.sign > 0)
        {
            BigInt out;
            out.sign = 1;
            long long limbShift = n / 32, bitShift = n % 32;
            if ((size_t)limbShift >= a.mag.size()) return BigInt();
            out.mag.assign(a.mag.size() - (size_t)limbShift, 0);
            for (size_t i = 0; i + (size_t)limbShift < a.mag.size(); i++)
            {
                unsigned long long v = a.mag[i + (size_t)limbShift] >> bitShift;
                if (bitShift && i + (size_t)limbShift + 1 < a.mag.size())
                    v |= ((unsigned long long)a.mag[i + (size_t)limbShift + 1]) << (32 - bitShift);
                out.mag[i] = (uint32_t)(v & 0xFFFFFFFFu);
            }
            out.norm();
            return out;
        }
        // 负数：floor(a / 2^n) = -ceil(|a| / 2^n)
        BigInt m = BigInt::neg(a);
        BigInt q = shrBits(m, n);
        bool exact = true;
        {   // 检查低 n 位是不是全 0
            long long limbShift = n / 32, bitShift = n % 32;
            for (long long i = 0; i < limbShift && (size_t)i < m.mag.size(); i++)
                if (m.mag[(size_t)i]) { exact = false; break; }
            if (exact && bitShift && (size_t)limbShift < m.mag.size())
                if (m.mag[(size_t)limbShift] & ((1u << bitShift) - 1)) exact = false;
        }
        if (!exact) q = add(q, fromLL(1));
        return neg(q);
    }
    // 截断除法（向零），返回商，余数给 rem；b 不能是 0
    static BigInt divMod(const BigInt &a, const BigInt &b, BigInt &rem)
    {
        BigInt q;
        rem = BigInt();
        if (b.sign == 0) return q;
        if (cmpMag(a, b) < 0) { rem = a; return q; }
        q.sign = a.sign * b.sign;
        q.mag.assign(a.mag.size(), 0);
        BigInt bb = b;
        bb.sign = 1;
        BigInt cur;      // 当前余数
        cur.sign = 0;
        for (int i = a.bits() - 1; i >= 0; i--)
        {
            cur = shlBits(cur, 1);
            if (a.mag[(size_t)(i / 32)] & (1u << (i % 32)))
            {
                if (cur.sign == 0) { cur.sign = 1; cur.mag.assign(1, 1); }
                else cur.mag[0] |= 1u;
            }
            if (cmpMag(cur, bb) >= 0)
            {
                cur = subMag(cur, bb);
                q.mag[(size_t)(i / 32)] |= (1u << (i % 32));
            }
        }
        q.norm();
        rem = cur;
        rem.sign = cur.sign ? a.sign : 0;
        return q;
    }
    static BigInt powLL(const BigInt &a, long long e)
    {
        BigInt r = fromLL(1), base = a;
        while (e > 0)
        {
            if (e & 1) r = mul(r, base);
            e >>= 1;
            if (e) base = mul(base, base);
        }
        return r;
    }
    // 位运算按「无限位二补码」算，和 Python 一致
    static void toTwos(const BigInt &a, std::vector<uint32_t> &out, size_t limbs)
    {
        out.assign(limbs, 0);
        for (size_t i = 0; i < a.mag.size() && i < limbs; i++) out[i] = a.mag[i];
        if (a.sign >= 0) return;
        for (size_t i = 0; i < limbs; i++) out[i] = ~out[i];
        unsigned long long carry = 1;
        for (size_t i = 0; i < limbs && carry; i++)
        {
            unsigned long long cur = (unsigned long long)out[i] + carry;
            out[i] = (uint32_t)(cur & 0xFFFFFFFFu);
            carry = cur >> 32;
        }
    }
    static BigInt fromTwos(const std::vector<uint32_t> &v)
    {
        BigInt r;
        if (v.empty()) return r;
        bool negv = (v.back() & 0x80000000u) != 0;
        if (!negv)
        {
            r.mag = v;
            r.sign = 1;
            r.norm();
            return r;
        }
        std::vector<uint32_t> t = v;
        for (auto &x : t) x = ~x;
        unsigned long long carry = 1;
        for (size_t i = 0; i < t.size() && carry; i++)
        {
            unsigned long long cur = (unsigned long long)t[i] + carry;
            t[i] = (uint32_t)(cur & 0xFFFFFFFFu);
            carry = cur >> 32;
        }
        r.mag = t;
        r.sign = -1;
        r.norm();
        return r;
    }
    static BigInt bitOp(const BigInt &a, const BigInt &b, char op)
    {
        size_t limbs = std::max(a.mag.size(), b.mag.size()) + 1;
        std::vector<uint32_t> x, y;
        toTwos(a, x, limbs);
        toTwos(b, y, limbs);
        for (size_t i = 0; i < limbs; i++)
        {
            if (op == '&') x[i] &= y[i];
            else if (op == '|') x[i] |= y[i];
            else x[i] ^= y[i];
        }
        return fromTwos(x);
    }
    static BigInt bitNot(const BigInt &a)
    {
        // ~a = -a - 1
        return sub(neg(a), fromLL(1));
    }
};
// ---- 引用环回收（trial deletion）--------------------------------------
// 数组/字典是 shared_ptr 的引用语义，两个容器互 push 就成环，引用计数永远
// 归不了零。所有容器创建时登记到池里；gc 时用「use_count - 池内引用数」判断
// 还有没有池外持有（变量表、C++ 栈上的临时 Variant、生成器栈、指针 holder
// 都算池外持有），只有完全没有池外持有的那批才是环垃圾，清空即断开。
// 判活非常保守：只要可能还有人用，就一律保留。
struct GcPoolEntry
{
    std::weak_ptr<void> w;
    int kind = 1;              // 1 = ArrayT，2 = DictT
};

std::vector<GcPoolEntry> &gcPool();
void gcCollect();
void gcMaybeCollect();

extern long long g_gcAllocCount;
extern long long g_gcThreshold;
extern long long g_gcLiveCount;      // 上一次 gc 之后判定存活的容器数

template <class T>
inline void gcReg(const std::shared_ptr<T> &sp, int kind)
{
    GcPoolEntry e;
    e.w = std::shared_ptr<void>(sp);
    e.kind = kind;
    gcPool().push_back(e);
    g_gcAllocCount++;
    gcMaybeCollect();
}

struct GenState;   // 生成器状态（惰性 yield），定义在 frames 之后
using ArrayT = std::vector<Variant>;

// 字典：底层仍是 std::map（查键快、键唯一），另外记一份插入顺序，
// 让 keys() / print / foreach / forEach 这些「用户看得见」的遍历按写入顺序走
struct DictT : std::map<std::string, Variant>
{
    std::vector<std::string> order;   // 插入顺序；删除时有对应清理
    int keyKind = 0;                  // 0 = 只有字符串键，1 = 有数字键，2 = 两种混用（泛型检查用）
    Variant &operator[](const std::string &k);
    size_t erase(const std::string &k);
    using std::map<std::string, Variant>::erase;   // 保留 erase(it) 重载
    void clear();
};

// 结构体实例：类型名 + 一组字段（字段也按 dict 存，.字段 访问和 dict 同一套代码）
struct ObjT {
    std::string type;
    DictT fields;
};

// 指针：指向某个变量（可选再带一串下标/键），解引用时按 frame + name 现场找，
// 不存裸地址——栈帧是 vector，随时可能重新分配
struct PtrT {
    bool isNull = true;
    int frame = -1;               // -1 = 全局 scope，>=0 = frames[frame]
    std::string name;
    std::vector<Variant> path;    // p 指向 name[path...]；空就是整个变量
    // 非空：不跟变量走，直接盯着这个值里面的 path（&this字段[i] / 方法里 &d[i] 用）
    // 容器（数组/字典/对象字段）都是共享的，所以写进去能同步回原对象
    std::shared_ptr<Variant> holder;
};

struct Variant {
    // 数组/字典挂 shared_ptr：Variant 之间一赋值就是共享同一份（引用语义），
    // 想要独立副本用 arrCopy / clone()。要拿真正的 vector/map 用 arrOf / dictOf。
    std::variant<std::monostate, long long, double, std::string,
                 std::shared_ptr<ArrayT>, std::shared_ptr<DictT>, PtrT, ObjT,
                 std::shared_ptr<GenState>, std::shared_ptr<BigInt>> data;

    enum TypeTag { TAG_NULL, TAG_INT, TAG_FLOAT, TAG_CHR, TAG_STR, TAG_ARRAY, TAG_DICT, TAG_FUNC, TAG_PTR, TAG_OBJ, TAG_GEN, TAG_BIG, TAG_DEC } tag;

    Variant() : data(std::monostate{}), tag(TAG_NULL) {}
    Variant(long long v) : data(v), tag(TAG_INT) {}
    Variant(double v) : data(v), tag(TAG_FLOAT) {}
    Variant(char v) : data(std::string(1, v)), tag(TAG_CHR) {}   // chr 存「一个字符」
    Variant(std::string v) : data(v), tag(TAG_STR) {}
    Variant(ArrayT v) : data(std::monostate{}), tag(TAG_ARRAY)
    {
        std::shared_ptr<ArrayT> sp = std::make_shared<ArrayT>(std::move(v));
        data = sp;
        gcReg(sp, 1);
    }
    Variant(DictT v) : data(std::monostate{}), tag(TAG_DICT)
    {
        std::shared_ptr<DictT> sp = std::make_shared<DictT>(std::move(v));
        data = sp;
        gcReg(sp, 2);
    }
    Variant(PtrT v) : data(std::move(v)), tag(TAG_PTR) {}
    Variant(ObjT v) : data(std::move(v)), tag(TAG_OBJ) {}
    Variant(std::shared_ptr<GenState> v) : data(std::move(v)), tag(TAG_GEN) {}   // 生成器（惰性 yield）
    Variant(BigInt v) : data(std::make_shared<BigInt>(std::move(v))), tag(TAG_BIG) {}

    // 数值回填：能塞回 long long 就塞回去（TAG_INT），否则留 TAG_BIG。
    // 用户看到的永远是一个 int，只是内部表示按大小切换。
    static Variant fromBig(BigInt b)
    {
        long long v;
        if (b.toLL(v)) return Variant(v);
        return Variant(b);
    }

    // 这个 int 其实是布尔：true/false 字面量、比较/逻辑运算、返回真假的那些内置函数。
    // 值仍然是 1/0（bool 就是 int 的别名，参与算术、比较都不变），只是打印成 true/false。
    bool isBool = false;

    // 只有 TAG_DEC 用：值是 decMant / 10^decScale
    int decScale = 0;

    // 造一个布尔（int 1/0，带 bool 标记）
    static Variant makeBool(bool b)
    {
        Variant v(b ? 1LL : 0LL);
        v.isBool = true;
        return v;
    }

    // 空值
    static Variant makeNull()
    {
        Variant v;
        return v;
    }

    // 造一个 chr：可以是一个多字节字符（'中' 也是一个字符）
    static Variant makeChar(std::string s)
    {
        Variant v(s);
        v.tag = TAG_CHR;
        return v;
    }

    // 函数名当值用（传给 .map / .filter 这类要回调的地方）
    static Variant makeFunc(std::string name)
    {
        Variant v(name);
        v.tag = TAG_FUNC;
        return v;
    }

    // 空指针
    static Variant makeNullPtr()
    {
        PtrT p;
        return Variant(p);
    }

    // 字典字面量
    static Variant makeDict(DictT d)
    {
        Variant v(std::move(d));
        v.tag = TAG_DICT;
        return v;
    }

    // 共享一份已有的字典（namespace 导出表要跟 math 变量是同一个 DictT）
    static Variant makeDictShared(std::shared_ptr<DictT> p)
    {
        Variant v;
        v.data = p;
        v.tag = TAG_DICT;
        return v;
    }
};

// 数组/字典的读写口：拿到的是 shared_ptr 里那份真正的容器
inline ArrayT &arrOf(Variant &v) { return *std::get<std::shared_ptr<ArrayT>>(v.data); }
inline const ArrayT &arrOf(const Variant &v) { return *std::get<std::shared_ptr<ArrayT>>(v.data); }
inline DictT &dictOf(Variant &v) { return *std::get<std::shared_ptr<DictT>>(v.data); }
inline const DictT &dictOf(const Variant &v) { return *std::get<std::shared_ptr<DictT>>(v.data); }

// DictT 的插入/删除要同步维护 order（写在 Variant 完整定义之后）
inline Variant &DictT::operator[](const std::string &k)
{
    auto it = this->find(k);
    if (it != this->end()) return it->second;
    order.push_back(k);
    return std::map<std::string, Variant>::operator[](k);
}
inline size_t DictT::erase(const std::string &k)
{
    for (size_t i = 0; i < order.size(); i++)
        if (order[i] == k) { order.erase(order.begin() + i); break; }
    return std::map<std::string, Variant>::erase(k);
}
inline void DictT::clear()
{
    order.clear();
    std::map<std::string, Variant>::clear();
}

// ---- 引用环回收的实现 -------------------------------------------------
std::vector<GcPoolEntry> &gcPool()
{
    static std::vector<GcPoolEntry> pool;
    return pool;
}
long long g_gcAllocCount = 0;
long long g_gcThreshold = 1 << 16;
long long g_gcLiveCount = 0;

// 一个 Variant 里直接握着哪些容器（只取裸指针，绝不拷贝 shared_ptr）
static void gcChildPtrs(const Variant &v, std::vector<const void *> &out)
{
    if (v.tag == Variant::TAG_ARRAY)
        out.push_back(std::get<std::shared_ptr<ArrayT>>(v.data).get());
    else if (v.tag == Variant::TAG_DICT)
        out.push_back(std::get<std::shared_ptr<DictT>>(v.data).get());
    else if (v.tag == Variant::TAG_PTR)
    {
        const PtrT &p = std::get<PtrT>(v.data);
        if (p.holder) gcChildPtrs(*p.holder, out);
    }
}

void gcCollect()
{
    auto &pool = gcPool();
    size_t w = 0;
    for (size_t i = 0; i < pool.size(); i++)
        if (!pool[i].w.expired())
        {
            if (w != i) pool[w] = pool[i];
            w++;
        }
    pool.resize(w);
    if (pool.empty())
    {
        g_gcAllocCount = 0;
        g_gcThreshold = 1 << 16;
        return;
    }

    std::vector<std::shared_ptr<void>> holds(pool.size());
    std::unordered_map<const void *, size_t> idx;
    idx.reserve(pool.size() * 2);
    std::vector<long long> ext(pool.size());
    for (size_t i = 0; i < pool.size(); i++)
    {
        holds[i] = pool[i].w.lock();
        idx[holds[i].get()] = i;
        ext[i] = (long long)holds[i].use_count() - 1;   // 减掉 holds 自己这一份
    }

    std::vector<const void *> kids;
    for (size_t i = 0; i < pool.size(); i++)
    {
        kids.clear();
        if (pool[i].kind == 1)
        {
            ArrayT &a = *static_cast<ArrayT *>(holds[i].get());
            for (auto &x : a) gcChildPtrs(x, kids);
        }
        else
        {
            DictT &d = *static_cast<DictT *>(holds[i].get());
            for (auto &kv : d) gcChildPtrs(kv.second, kids);
        }
        for (auto *k : kids)
        {
            auto it = idx.find(k);
            if (it != idx.end()) ext[it->second]--;
        }
    }

    std::vector<char> live(pool.size(), 0);
    std::vector<size_t> stk;
    for (size_t i = 0; i < pool.size(); i++)
        if (ext[i] > 0)
        {
            live[i] = 1;
            stk.push_back(i);
        }
    while (!stk.empty())
    {
        size_t i = stk.back();
        stk.pop_back();
        kids.clear();
        if (pool[i].kind == 1)
        {
            ArrayT &a = *static_cast<ArrayT *>(holds[i].get());
            for (auto &x : a) gcChildPtrs(x, kids);
        }
        else
        {
            DictT &d = *static_cast<DictT *>(holds[i].get());
            for (auto &kv : d) gcChildPtrs(kv.second, kids);
        }
        for (auto *k : kids)
        {
            auto it = idx.find(k);
            if (it != idx.end() && !live[it->second])
            {
                live[it->second] = 1;
                stk.push_back(it->second);
            }
        }
    }

    long long freed = 0;
    long long alive = 0;
    for (size_t i = 0; i < pool.size(); i++)
        if (!live[i])
        {
            freed++;
            if (pool[i].kind == 1) static_cast<ArrayT *>(holds[i].get())->clear();
            else static_cast<DictT *>(holds[i].get())->clear();
        }
        else alive++;
    g_gcLiveCount = alive;
    g_gcAllocCount = 0;
    g_gcThreshold = std::max<long long>(alive * 2, 4096);
}

void gcMaybeCollect()
{
    if (g_gcAllocCount >= g_gcThreshold) gcCollect();
}

// 按插入顺序拿键；order 里可能残留已被 map 丢掉的键（理论上不会），顺手跳过
inline std::vector<std::string> dictKeysOrdered(const DictT &d)
{
    std::vector<std::string> out;
    out.reserve(d.order.size());
    for (auto &k : d.order)
        if (d.find(k) != d.end()) out.push_back(k);
    if (out.size() != d.size())   // 兜底：没登记过的键（老数据/直接 insert）按 map 序补上
    {
        for (auto &kv : d)
        {
            bool seen = false;
            for (auto &k : out) if (k == kv.first) { seen = true; break; }
            if (!seen) out.push_back(kv.first);
        }
    }
    return out;
}

// 显式要一份独立副本（clone / 浅拷贝语义的地方用）
inline ArrayT arrCopy(const Variant &v) { return arrOf(v); }
inline DictT dictCopy(const Variant &v) { return dictOf(v); }

// ---------- yield：函数内的值收集器 ----------
// EasyScript 没有真协程，yield 走「收集式」：每次 yield 把值攒进当前调用的缓冲区，
// 函数结束时如果攒到了东西，就整体当成返回值（数组）交出去；没 yield 过就照常返回。
static std::vector<std::vector<Variant> *> g_yieldStack;
struct YieldScope
{
    std::vector<Variant> buf;
    YieldScope() { g_yieldStack.push_back(&buf); }
    ~YieldScope() { g_yieldStack.pop_back(); }
    YieldScope(const YieldScope &) = delete;
    YieldScope &operator=(const YieldScope &) = delete;
};
inline Variant yieldResult(const Variant &ret, const std::vector<Variant> &buf)
{
    if (buf.empty()) return ret;
    return Variant(buf);
}

// 深拷贝：连里层的数组/字典/对象一起复制一份新的。
// 用在「每次都该是全新初值」的地方：字段默认值（`array items = {}` 不能所有实例共用一份）
Variant deepCopy(const Variant &v);
Variant deepCopy(const Variant &v)
{
    if (v.tag == Variant::TAG_ARRAY)
    {
        ArrayT out;
        const ArrayT &src = arrOf(v);
        out.reserve(src.size());
        for (size_t i = 0; i < src.size(); i++) out.push_back(deepCopy(src[i]));
        return Variant(std::move(out));
    }
    if (v.tag == Variant::TAG_DICT)
    {
        DictT out;
        const DictT &src = dictOf(v);
        for (auto &k : dictKeysOrdered(src))
        {
            auto it = src.find(k);
            if (it != src.end()) out[k] = deepCopy(it->second);
        }
        return Variant(std::move(out));
    }
    if (v.tag == Variant::TAG_OBJ)
    {
        ObjT o = std::get<ObjT>(v.data);
        for (auto &kv : o.fields) kv.second = deepCopy(kv.second);
        return Variant(std::move(o));
    }
    return v;   // 数字/字符/字符串/指针/函数名：值拷贝就够了
}

struct Var {
    std::string name;
    Variant val;
    bool isConst = false;      // const 声明：赋值时报错
    bool loopLocal = false;    // 顶层循环体里声明的变量：闭包也按值捕获一份
    // 被闭包引用捕获过的变量会搬到堆上（盒子），之后所有读写都走盒子，
    // 这样闭包和外层看到的是同一份；没被捕获的变量 box 为空，行为跟以前一样
    std::shared_ptr<Variant> box;
};

inline Variant *varSlot(Var &v) { return v.box ? &*v.box : &v.val; }
inline Variant &varValue(Var &v) { return v.box ? *v.box : v.val; }
inline const Variant &varValue(const Var &v) { return v.box ? *v.box : v.val; }
inline void varAssign(Var &v, Variant x) { if (v.box) *v.box = std::move(x); else v.val = std::move(x); }

// 新建变量一律住进盒子：闭包捕获时直接把盒子共享出去，
// 不会出现「捕获瞬间搬家、别人手上的指针突然失效」这种问题
inline Var makeVar(const std::string &name, Variant v, bool isConst = false, bool loopLocal = false)
{
    Var x;
    x.name = name;
    x.isConst = isConst;
    x.loopLocal = loopLocal;
    x.box = std::make_shared<Variant>(std::move(v));
    return x;
}

std::vector<Var> scope;

// ---------- defer：函数出口统一执行（后写的先执行）----------
std::vector<std::vector<std::vector<Token>>> g_deferFrames;
std::vector<std::vector<Token>> *g_curDefers = nullptr;   // 正在录制的函数的 defer 列表

// 当前是否处于「真正要执行」的分支：if/elif/else 里没命中的分支只解析不执行
bool g_exec = true;

// --check：只查语法。这个模式下 import 也要跟着展开，被导入模块的语法错才算查得出来
bool g_checkMode = false;

// match 臂块体：块内最后一条「表达式语句」的值就是块的值（非空指针时每解析一条就记一次）
Variant *g_blockValPtr = nullptr;
bool g_blockHasVal = false;

// 控制流信号：break / continue / return 一路往上冒，由最近的循环 / switch / 函数消费
enum FlowState { FLOW_NORMAL, FLOW_BREAK, FLOW_CONTINUE, FLOW_RETURN };
FlowState g_flow = FLOW_NORMAL;
int g_loopDepth = 0;     // 判断 break/continue 是不是在循环里
int g_switchDepth = 0;   // switch 里也允许 break
int g_funcDepth = 0;     // 判断 return 是不是在函数里
bool g_curRetVoid = false;   // 当前正在执行的函数声明成 -> void：里面 return 值算错
Variant g_retVal(0LL);   // return 带回来的值
bool g_voidCall = false; // 刚执行的是「没有返回值的函数调用」，表达式语句就别打印它的 0 了
bool g_methodCall = false; // 刚执行的是 a.push(x) 这类方法调用，语句里不打印返回值

// 标签：name: while ... / break name
std::string g_pendingLabel;   // 下一个循环要用的标签
std::string g_breakLabel;     // 带标签的 break/continue 想跳去哪
bool g_fallThrough = false;   // switch 里刚执行了 fallthrough

// ---------- 函数表 ----------
// static 局部变量：跨调用保持；键 = 函数名 + "::" + 变量名
struct StaticVar {
    std::string name;
    std::string key;
    TokenType type = TOK_IDENT;
    std::vector<Token> defToks;
};
std::map<std::string, Variant> g_funcStatics;
std::vector<StaticVar> *g_curStatics = nullptr;   // 正在录制的函数的 static 列表

struct FuncDef {
    std::string name;
    std::vector<std::pair<TokenType, std::string>> params;   // (声明的类型, 参数名)
    std::vector<bool> byRef;                                 // 该参数是不是「引用参数」（int &v）
    std::vector<bool> hasDefault;                            // 该参数有没有默认值
    std::vector<Variant> defaults;                           // 默认值（没默认值时占位）
    std::vector<std::vector<Token>> defaultToks;             // 默认值表达式 token（调用时求值，能引用前参）
    std::vector<std::string> paramNames;                     // 形参名（命名实参重排用）
    TokenType retType = TOK_IDENT;                           // -> 后面写的类型；IDENT = 没写
    std::string retTypeName;                                 // -> 写的是类名时（-> Point）
    std::vector<std::string> retFuncParams;                  // -> func(int, str) -> bool：签名的参数类型
    std::string retFuncRet;                                  // -> func(...) -> bool：签名的返回类型
    bool hasRetFuncSig = false;                              // 写了带签名的 -> func(...) 才检查
    std::vector<Token> body;                                 // 函数体 token，调用时重放
    std::shared_ptr<DictT> modScope;                         // import 的模块函数：模块顶层变量（只读兜底）
    std::string modKey;                                      // 定义它的模块 key（空 = 主脚本）：类可见性检查用
    bool varargs = false;                                    // 最后一个参数是 ...xs，收成数组
    DictT captured;                                          // lambda 定义时抓到的外层变量（值捕获）
    std::map<std::string, std::shared_ptr<Variant>> capBox;  // 引用捕获：盒子和外层变量共用
    std::vector<std::vector<Token>> defers;                  // defer { ... } 的块（函数出口倒序执行）
    std::vector<StaticVar> statics;                          // static 局部变量
    std::vector<std::string> typeParams;                     // func f<T, U>：泛型参数名（实参一致性检查用）
    std::map<std::string, std::vector<std::string>> typeCons;  // T: int|float|str：类型参数的白名单约束（空 = 不限）
    std::vector<char> paramNullable;                         // int? x：允许实参是 null，跳过参数类型转换
    bool retNullable = false;                                // -> int?：返回值是 null 就原样保留，不转成 0
    std::vector<std::string> paramTypeName;                  // 形参类型描述："T" / "array<T>" / "int" / ""（没写）
    bool hasYield = false;                                   // 函数体里有 yield：调用时只造生成器，不执行
};
// deque 而不是 vector：扩容不搬已有元素，调用点可以放心拿着 FuncDef 的引用
std::deque<FuncDef> funcs;

// 泛型单态化的实例表：同一 (模板, 类型绑定) 只特化一次，之后反复调用直接复用这份
std::deque<FuncDef> g_specInsts;
std::map<std::string, size_t> g_specIndexOf;

// -> func(int, str) -> bool 的返回值检查：必须是函数值，参数个数要能对得上。
// 参数类型只做展示（值是 Variant），不强制转换。
static bool checkRetFuncSig(const Variant &ret, const std::vector<std::string> &sig, const std::string &nm)
{
    if (ret.tag != Variant::TAG_FUNC)
    {
        perr("%s declared as -> func(...) but returned a non-func value\n", nm.c_str());
        return false;
    }
    const std::string &fn = std::get<std::string>(ret.data);
    const FuncDef *fd = nullptr;
    for (auto &f : funcs)
        if (f.name == fn) { fd = &f; break; }
    if (!fd) return true;    // 绑定方法 / 闭包名字对不上：只确认是函数值就够了
    bool wantEllipsis = !sig.empty() && sig.back() == "...";
    size_t have = fd->params.size() - (fd->varargs ? 1 : 0);
    if (wantEllipsis)
    {
        if (!fd->varargs && have < sig.size() - 1)
        {
            perr("%s declared as -> func(%d+ param(s)) but returned a func taking %d\n", nm.c_str(), (int)(sig.size() - 1), (int)have);
            return false;
        }
        return true;
    }
    if (fd->varargs || have != sig.size())
    {
        perr("%s declared as -> func with %d param(s) but returned a func taking %d\n", nm.c_str(), (int)sig.size(), (int)have);
        return false;
    }
    return true;
}

// 正在解析的模块 key（空 = 顶层脚本）；模块里的函数按 "key#名字" 注册，避免跨模块同名覆盖
std::string g_curModKey;

// ---------- export ----------
// 模块里写了 export 的名字记在这里；import 时只暴露这些名字。
// 一个模块完全没写 export 时按老规矩全部公开，所以现有 lib\*.esc 不受影响。
bool g_exportNext = false;
std::map<std::string, std::set<std::string>> g_moduleExports;

// 当前刚定义的名字要不要算作导出（export 只能修饰顶层语句）
static void noteExportName(const std::string &name)
{
    if (!g_exportNext) return;
    g_exportNext = false;
    if (name.empty() || g_curModKey.empty()) return;   // 主脚本里的 export 只是写法，不影响任何东西
    g_moduleExports[g_curModKey].insert(name);
}

// 这个模块有没有写 export（没写 = 全部公开）
static bool moduleHasExports(const std::string &key)
{
    auto it = g_moduleExports.find(key);
    return it != g_moduleExports.end() && !it->second.empty();
}

static bool moduleExportsName(const std::string &key, const std::string &name)
{
    auto it = g_moduleExports.find(key);
    return it != g_moduleExports.end() && it->second.count(name) > 0;
}

// ---------- 结构体 / 类 表 ----------
// 一个方法：和 FuncDef 的结构一样，只是不注册进全局 funcs，而是挂在类上
struct MethodDef {
    std::string name;
    std::vector<std::pair<TokenType, std::string>> params;   // (声明的类型, 参数名)
    std::vector<std::string> paramTypeName;                  // 参数声明的类型描述（T / array<T> / int）：泛型实例化用
    std::vector<bool> byRef;                                 // 引用参数
    bool isPrivate = false;                                  // private func：类外不能调
    bool isStatic = false;                                   // static func：C.make() 直接调
    bool isGetter = false;                                   // func get y()：读 o.y 时调用
    bool isSetter = false;                                   // func set y(v)：写 o.y = v 时调用
    bool isAbstract = false;                                 // 抽象方法：只有签名没有体
    std::vector<bool> hasDefault;
    std::vector<Variant> defaults;
    std::vector<std::vector<Token>> defaultToks;
    TokenType retType = TOK_IDENT;                           // -> 后面写的类型；IDENT = 没写
    std::string retTypeName;                                 // -> 写的是类名时（-> Point）
    std::vector<std::string> retFuncParams;                  // -> func(int) -> bool：签名的参数类型
    std::string retFuncRet;                                  // -> func(...) -> bool：签名的返回类型
    bool hasRetFuncSig = false;                              // 写了带签名的 -> func(...) 才检查
    bool hasYield = false;                                   // 方法体里有 yield：调用时只造生成器
    std::vector<Token> body;                                 // 方法体 token，调用时重放
    std::vector<std::string> typeParams;                     // func map<T>(...)：方法级泛型参数名
    std::map<std::string, std::vector<std::string>> typeCons;  // T: int|float：方法级类型参数约束
    std::vector<char> paramNullable;                         // int? x：允许实参是 null
    bool retNullable = false;                                // -> int?：null 原样返回
    std::vector<std::vector<Token>> defers;                  // defer 块
    std::vector<StaticVar> statics;                          // static 局部变量
};

struct StructDef {
    std::string name;
    std::string base;                                        // class Dog : Animal 的 Animal（= bases[0]）
    std::vector<std::string> bases;                          // 多继承：class C : A, B 的 {A, B}
    bool isClass = false;
    bool isAbstract = false;                                 // abstract class：不能 new
    bool isInterface = false;                                // interface：只能被实现
    std::vector<std::pair<std::string, TokenType>> fields;   // (字段名, 字段类型)
    std::vector<std::string> fieldTypeNames;                 // 字段声明里写的类型（T / array<T> / Point）：泛型实例化要用
    std::vector<std::string> typeParams;                     // class Box<T>：模板的类型参数名；空 = 普通类
    std::map<std::string, std::vector<std::string>> typeCons;  // T: int|float：模板类型参数约束（空 = 不限）
    std::vector<bool> fieldPrivate;                          // private/protected 字段
    std::vector<bool> fieldStatic;                           // static 字段（所有实例共享）
    std::vector<bool> fieldHasDefault;                       // 字段有没有写 = 默认值
    std::vector<bool> fieldNullable;                         // int? n：字段可以是 null，构造时不转成 0
    std::vector<Variant> fieldDefaults;
    std::vector<MethodDef> methods;
    std::string modKey;                                      // 定义它的模块 key（空 = 主脚本）
};
std::vector<StructDef> structs;

// ---------- 异常值 ----------
// throw 的值原样存这里，catch 拿到的就是原值（dict/对象/数字都行），而不是字符串
bool g_throwHasVal = false;
Variant g_throwVal(0LL);
// 最近一次被 catch 住的异常信息（lastError() 用）
std::string g_lastErrType;
std::string g_lastErrMsg;
std::string g_lastErrStack;
int g_lastErrLine = 0;

// 值的类型名（异常匹配 / lastError().type 用）
std::string variantTypeName(const Variant &v)
{
    switch (v.tag)
    {
        case Variant::TAG_INT: return "int";
        case Variant::TAG_BIG: return "int";   // 大整数在语言里还是 int
        case Variant::TAG_FLOAT: return "float";
        case Variant::TAG_STR: return "str";
        case Variant::TAG_CHR: return "chr";
        case Variant::TAG_ARRAY: return "array";
        case Variant::TAG_DICT: return "dict";
        case Variant::TAG_PTR: return "ptr";
        case Variant::TAG_FUNC: return "func";
        case Variant::TAG_NULL: return "null";
        case Variant::TAG_OBJ: return std::get<ObjT>(v.data).type;
        case Variant::TAG_GEN: return "gen";
        case Variant::TAG_DEC: return "decimal";
    }
    return "?";
}

// ---------- 泛型实参一致性检查 ----------
// func f<T>(T a, T b) / func g<T>(array<T> xs)：同一次调用里同一个 T 收到的
// 实参类型必须一致（int 和 float 都算 num，null 当通配不参与绑定）。
// 返回空串 = 没问题，否则给出人话描述。
static std::string genericKind(const Variant &v)
{
    std::string t = variantTypeName(v);
    if (t == "int" || t == "float") return "num";
    return t;
}

static std::string genericKindOfName(const std::string &t)
{
    if (t == "int" || t == "float") return "num";
    return t;
}

// 泛型类型绑定表：模板一般就 1~2 个类型参数，用固定小数组线性查找就够了。
// 泛型调用是热路径（每次调用都要推断一次），这里刻意不用 std::map —— 省掉节点分配和析构。
// 参数超过 CAP 个的模板（基本不存在）直接标 overflow，整次调用退化成动态版，不做单态化。
struct TypeBind
{
    static const size_t CAP = 6;
    std::pair<std::string, std::string> kv[CAP];
    size_t n = 0;
    bool overflow = false;

    const std::string *find(const std::string &k) const
    {
        for (size_t i = 0; i < n; i++)
            if (kv[i].first == k) return &kv[i].second;
        return nullptr;
    }
    bool has(const std::string &k) const { return find(k) != nullptr; }
    // 取槽位；没有且 create=true 就追加一个
    std::string *slot(const std::string &k, bool create)
    {
        for (size_t i = 0; i < n; i++)
            if (kv[i].first == k) return &kv[i].second;
        if (!create) return nullptr;
        if (n >= CAP) { overflow = true; return nullptr; }
        kv[n].first = k;
        kv[n].second.clear();
        return &kv[n++].second;
    }
    void put(const std::string &k, const std::string &v)
    {
        std::string *p = slot(k, true);
        if (p) *p = v;
    }
    std::string get(const std::string &k) const
    {
        const std::string *p = find(k);
        return p ? *p : std::string();
    }
};

// 文件类内建的路径参数：必须是真字符串、非空。
// 以前是裸 toStr(args[0])，writeFile(0, 0) 会把数字 0 变成文件名 "0"，
// 在当前目录留下一个叫 0 的文件（内容 "0"），事后特别难查。
static bool filePathArg(const std::vector<Variant> &args, size_t i, const char *fn, std::string &out)
{
    if (i >= args.size()) return false;
    if (args[i].tag != Variant::TAG_STR)
    {
        if (g_exec) perr("%s: path must be a string, got %s (check the argument order)\n", fn, variantTypeName(args[i]).c_str());
        return false;
    }
    out = std::get<std::string>(args[i].data);
    if (out.empty() || out.find_first_not_of(" \t\r\n") == std::string::npos)
    {
        if (g_exec) perr("%s: path is empty\n", fn);
        return false;
    }
    return true;
}

static std::string inferGenericArgsCore(const std::vector<std::string> &typeParams,
                                        const std::vector<std::pair<TokenType, std::string>> &params,
                                        const std::vector<std::string> &paramTypeName,
                                        const std::vector<Variant> &args,
                                        TypeBind &bound)
{
    TypeBind at;      // T -> 第一次出现在哪个参数上
    TypeBind kinds;   // T -> 一致性比较用的粗类型（int/float 都算 num）
    std::string err;

    auto bindOne = [&](const std::string &tp, const Variant &v, const std::string &where) {
        std::string k = genericKind(v);
        if (k == "null") return;
        std::string c = variantTypeName(v);     // 具体类型（单态化要用）
        std::string *bp = bound.slot(tp, false);
        if (!bp)
        {
            bound.put(tp, c);
            at.put(tp, where);
            kinds.put(tp, k);
            return;
        }
        const std::string *kp = kinds.find(tp);
        if (!kp)                                // 调用点显式写了 <int>：拿它当基准
        {
            kinds.put(tp, genericKindOfName(*bp));
            at.put(tp, "the declared type argument");
            kp = kinds.find(tp);
        }
        if (kp && *kp != k)
        {
            if (err.empty())
                err = "generic " + tp + " was " + (kp ? *kp : std::string("?")) +
                      " (from " + at.get(tp) + "), but got " + k + " for " + where;
            return;
        }
        if (*bp != c) *bp = "num";   // int 和 float 混着来：不特化，保持动态
    };

    auto isTypeParam = [&](const std::string &nm) {
        for (auto &g : typeParams) if (nm == g) return true;
        return false;
    };

    // 拆 <a, b> 里的顶层实参（嵌套的 <> 里的逗号不算分隔）
    auto splitParts = [](const std::string &inner) {
        std::vector<std::string> parts;
        std::string cur;
        int depth = 0;
        for (char ch : inner)
        {
            if (ch == '<') { depth++; cur += ch; continue; }
            if (ch == '>') { depth--; cur += ch; continue; }
            if (ch == ',' && depth == 0) { parts.push_back(cur); cur.clear(); continue; }
            cur += ch;
        }
        if (!cur.empty()) parts.push_back(cur);
        return parts;
    };

    // 递归匹配「类型描述 vs 值」：T / array<T> / array<array<T>> / dict<str, T> 都能钻进去
    std::function<void(const std::string &, const Variant &, const std::string &)> matchTV;
    matchTV = [&](const std::string &pt, const Variant &v, const std::string &where) {
        if (pt.empty()) return;
        if (isTypeParam(pt)) { bindOne(pt, v, where); return; }
        size_t l = pt.find('<');
        if (l == std::string::npos) return;
        if (pt.empty() || pt.back() != '>') return;
        const std::string inner = pt.substr(l + 1, pt.size() - l - 2);
        const std::vector<std::string> parts = splitParts(inner);
        if (parts.empty()) return;
        if (pt.compare(0, 5, "array") == 0)
        {
            if (v.tag != Variant::TAG_ARRAY) return;
            const ArrayT &a = arrOf(v);
            for (size_t j = 0; j < a.size(); j++)
            {
                matchTV(parts[0], a[j], where + "[" + std::to_string(j) + "]");
                if (!err.empty()) return;
            }
        }
        else if (pt.compare(0, 4, "dict") == 0 && parts.size() >= 2)
        {
            if (v.tag != Variant::TAG_DICT) return;
            const DictT &d = dictOf(v);
            if (isTypeParam(parts[0]))          // K：键类型（数字键当 num，字符串键当 str）
            {
                if (d.keyKind == 2)
                {
                    if (err.empty())
                        err = where + " mixes str and num keys, so K cannot be one type";
                    return;
                }
                bindOne(parts[0], (d.keyKind == 1) ? Variant(0LL) : Variant(std::string("")),
                        where + "'s key");
                if (!err.empty()) return;
            }
            for (auto &kv : d)
            {
                matchTV(parts[1], kv.second, where + "[" + kv.first + "]");
                if (!err.empty()) return;
            }
        }
    };

    for (size_t i = 0; i < params.size() && i < args.size(); i++)
    {
        if (i >= paramTypeName.size()) break;
        const std::string &pt = paramTypeName[i];
        if (pt.empty()) continue;
        const std::string pname = params[i].second;
        matchTV(pt, args[i], pname);
        if (!err.empty()) return err;
    }
    return "";
}

// 函数版 / 方法版的包装
static std::string inferGenericArgs(const FuncDef &def, const std::vector<Variant> &args,
                                    TypeBind &bound)
{
    return inferGenericArgsCore(def.typeParams, def.params, def.paramTypeName, args, bound);
}

static std::string inferGenericArgsMethod(const MethodDef &md, const std::vector<Variant> &args,
                                          TypeBind &bound)
{
    return inferGenericArgsCore(md.typeParams, md.params, md.paramTypeName, args, bound);
}

// ---------- 泛型单态化 ----------
// 能推断出全部类型参数时，就把「T」在这一份函数副本里换成具体类型，
// 得到只为这一个调用点（这一组实参类型）服务的特化版本：
//   func first<T>(array<T> xs) -> T { T s = xs[0]; return s }
//   调 first({1,2}) 时副本变成 func first(array<int> xs) -> int { int s = xs[0]; ... }
// 值层面仍是 Variant（这是解释器，收益不是去掉动态分派），真正的收益有两条：
//   ① 函数体里 T 可以直接当类型名用（T s = xs[0]、T v）
//   ② 每个调用点各拿一份，互不影响；类型对不上时在调用点就报错
static TokenType typeKwOf(const std::string &s, bool &isClass)
{
    isClass = false;
    if (s == "int" || s == "bool") return TOK_INT;
    if (s == "float") return TOK_FLOAT;
    if (s == "str" || s == "string") return TOK_STR;
    if (s == "chr") return TOK_CHR;
    if (s == "array") return TOK_ARRAY;
    if (s == "dict") return TOK_DICT;
    if (s == "ptr") return TOK_PTR;
    isClass = true;   // 其余当类名 / 结构体名
    return TOK_IDENT;
}

static bool genericAllBound(const FuncDef &def, const TypeBind &bnd)
{
    if (bnd.overflow) return false;
    for (auto &tp : def.typeParams)
    {
        const std::string *p = bnd.find(tp);
        if (!p) return false;
        const std::string &t = *p;
        if (t.empty() || t == "num" || t == "null" || t == "func" || t == "?") return false;   // 混合数值 / 推不出：保留动态版
        bool isClass = false;
        typeKwOf(t, isClass);
        if (isClass)
        {
            bool found = false;
            for (auto &sd : structs) if (sd.name == t) { found = true; break; }
            if (!found) return false;
        }
    }
    return true;
}

// 泛型约束校验：func f<T: int|float|str> —— 返回错误串（空 = 通过）
static std::string checkTypeCons(const std::map<std::string, std::vector<std::string>> &cons,
                                 const TypeBind &bnd)
{
    for (const auto &c : cons)
    {
        const std::string t = bnd.get(c.first);
        if (t.empty() || t == "num" || t == "null" || t == "func" || t == "?") continue;   // 推不出：留给 genericAllBound
        bool ok = false;
        std::string allowTxt;
        for (const auto &a : c.second)
        {
            if (!allowTxt.empty()) allowTxt += "|";
            allowTxt += a;
            if (a == "any") ok = true;
            else if (a == t) ok = true;
            else if (a == "int" && t == "bool") ok = true;      // bool 在这是 int 的一种
            else if (a == "float" && t == "int") ok = true;     // int 能进 float
        }
        if (!ok) return c.first + " must be " + allowTxt + ", got " + t;
    }
    return "";
}

// 类型描述串里带类型参数？`T` / `array<T>` / `dict<str, T>` 都算（按词边界找，T2 不算 T）
static bool typeDescMentionsTP(const std::string &d, const TypeBind &bnd)
{
    auto wordch = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    };
    for (size_t i = 0; i < bnd.n; i++)
    {
        const std::string &k = bnd.kv[i].first;
        size_t p = 0;
        while ((p = d.find(k, p)) != std::string::npos)
        {
            bool lb = (p == 0) || !wordch(d[p - 1]);
            size_t e = p + k.size();
            bool rb = (e >= d.size()) || !wordch(d[e]);
            if (lb && rb) return true;
            p = e;
        }
    }
    return false;
}

static std::string substTypeArgs(const std::string &desc, const TypeBind &bnd);
static TokenType tokenTypeOfDesc(const std::string &d);

// 函数/方法体里的「T 名字」是类型位置，换成具体类型；T 出现在别处（表达式、字符串）不动
static void specializeTokens(std::vector<Token> &toks, const TypeBind &bnd)
{
    for (size_t i = 0; i < toks.size(); i++)
    {
        if (toks[i].type != TOK_IDENT) continue;
        const std::string *bp = bnd.find(toks[i].strVal);
        if (!bp) continue;
        // 形状一：`T x`（声明）——后面跟名字
        bool decl = (i + 1 < toks.size() && toks[i + 1].type == TOK_IDENT);
        // 形状二：`array<T>` / `dict<str, T>`（类型实参位置）——前后夹在 < 和 > / , 之间
        bool targ = (i > 0 && toks[i - 1].type == TOK_LT &&
                     i + 1 < toks.size() &&
                     (toks[i + 1].type == TOK_GT || toks[i + 1].type == TOK_COMMA || toks[i + 1].type == TOK_SHR));
        bool targ2 = (i > 0 && (toks[i - 1].type == TOK_COMMA) &&
                      i + 1 < toks.size() &&
                      (toks[i + 1].type == TOK_GT || toks[i + 1].type == TOK_SHR));
        if (!decl && !targ && !targ2) continue;
        const std::string tn = *bp;
        bool isClass = false;
        TokenType tt = typeKwOf(tn, isClass);
        toks[i].type = tt;
        toks[i].strVal = tn;
    }
}

static void specializeFunc(FuncDef &def, const TypeBind &bnd)
{
    auto isTP = [&](const std::string &s) { return bnd.has(s); };
    for (size_t i = 0; i < def.params.size() && i < def.paramTypeName.size(); i++)
    {
        const std::string d = def.paramTypeName[i];
        if (d.empty()) continue;
        if (isTP(d))
        {
            const std::string tn = bnd.get(d);
            bool isClass = false;
            TokenType tt = typeKwOf(tn, isClass);
            if (!isClass) def.params[i].first = tt;
            def.paramTypeName[i] = tn;
        }
        else if (typeDescMentionsTP(d, bnd))   // array<T> / dict<str, T>
        {
            const std::string tn = substTypeArgs(d, bnd);
            def.paramTypeName[i] = tn;
            def.params[i].first = tokenTypeOfDesc(tn);
        }
    }
    if (def.retType == TOK_IDENT && !def.retTypeName.empty())
    {
        if (isTP(def.retTypeName))
        {
            const std::string tn = bnd.get(def.retTypeName);
            bool isClass = false;
            TokenType tt = typeKwOf(tn, isClass);
            def.retType = tt;
            def.retTypeName = isClass ? tn : std::string();
        }
        else if (typeDescMentionsTP(def.retTypeName, bnd))
        {
            const std::string tn = substTypeArgs(def.retTypeName, bnd);
            def.retTypeName = tn;
            def.retType = tokenTypeOfDesc(tn);
        }
    }
    // 函数体里的「T 名字」是类型位置，换成具体类型；T 出现在别处（表达式、字符串）不动
    specializeTokens(def.body, bnd);
    for (auto &d : def.defers) specializeTokens(d, bnd);
    def.typeParams.clear();   // 已经固化，别再检查一遍
}

// 泛型方法（func map<T>(T x) -> T）：和函数一样，按这个调用点的实参特化
static void specializeMethod(MethodDef &md, const TypeBind &bnd)
{
    auto isTP = [&](const std::string &s) { return bnd.has(s); };
    for (size_t i = 0; i < md.params.size() && i < md.paramTypeName.size(); i++)
    {
        const std::string d = md.paramTypeName[i];
        if (d.empty()) continue;
        if (isTP(d))
        {
            const std::string tn = bnd.get(d);
            bool isClass = false;
            TokenType tt = typeKwOf(tn, isClass);
            if (!isClass) md.params[i].first = tt;
            md.paramTypeName[i] = tn;
        }
        else if (typeDescMentionsTP(d, bnd))
        {
            const std::string tn = substTypeArgs(d, bnd);
            md.paramTypeName[i] = tn;
            md.params[i].first = tokenTypeOfDesc(tn);
        }
    }
    if (!md.retTypeName.empty())
    {
        if (isTP(md.retTypeName))
        {
            const std::string tn = bnd.get(md.retTypeName);
            bool isClass = false;
            TokenType tt = typeKwOf(tn, isClass);
            md.retType = tt;
            md.retTypeName = isClass ? tn : std::string();
        }
        else if (typeDescMentionsTP(md.retTypeName, bnd))
        {
            const std::string tn = substTypeArgs(md.retTypeName, bnd);
            md.retTypeName = tn;
            md.retType = tokenTypeOfDesc(tn);
        }
    }
    specializeTokens(md.body, bnd);
    for (auto &d : md.defers) specializeTokens(d, bnd);
    md.typeParams.clear();
}

// ---------- 泛型类（class Box<T>）的单态化 ----------
// 类型描述串 -> TokenType（array<int> 取 base 部分）
static TokenType tokenTypeOfDesc(const std::string &d)
{
    std::string base = d;
    size_t l = base.find('<');
    if (l != std::string::npos) base = base.substr(0, l);
    if (base == "int" || base == "bool") return TOK_INT;
    if (base == "float") return TOK_FLOAT;
    if (base == "str" || base == "string") return TOK_STR;
    if (base == "chr") return TOK_CHR;
    if (base == "array") return TOK_ARRAY;
    if (base == "dict") return TOK_DICT;
    if (base == "ptr") return TOK_PTR;
    return TOK_IDENT;
}

// 把类型描述串里的类型参数换成实参：T -> int、array<T> -> array<int>、dict<str, V> -> dict<str, int>
static std::string substTypeArgs(const std::string &desc, const TypeBind &bnd)
{
    std::string out, word;
    auto flush = [&]() {
        if (word.empty()) return;
        const std::string *p = bnd.find(word);
        out += p ? *p : word;
        word.clear();
    };
    for (char ch : desc)
    {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')
            word += ch;
        else { flush(); out += ch; }
    }
    flush();
    return out;
}

extern std::map<std::string, Variant> g_statics;   // static 字段的真身，定义在后面

// class Box<T> 的实例化：Box<int> 造一份具体类（字段/方法里的 T 都换成 int）。
// 键是 "Box<int>"：同一组实参只造一份，之后再遇到直接复用。
static StructDef *instantiateStruct(const StructDef &tmpl, const std::vector<std::string> &targs)
{
    std::string key = tmpl.name + "<";
    for (size_t i = 0; i < targs.size(); i++) key += (i ? ", " : "") + targs[i];
    key += ">";
    for (auto &s : structs)
        if (s.name == key) return &s;

    TypeBind bnd;
    for (size_t i = 0; i < tmpl.typeParams.size() && i < targs.size(); i++)
        bnd.put(tmpl.typeParams[i], targs[i]);

    // 模板约束：class Box<T: int|float> —— 实参超出白名单就报错（实例照建，错误已经记下了）
    if (g_exec && !tmpl.typeCons.empty())
    {
        std::string cerr = checkTypeCons(tmpl.typeCons, bnd);
        if (!cerr.empty()) perr("%s: %s\n", tmpl.name.c_str(), cerr.c_str());
    }

    StructDef sd = tmpl;
    sd.name = key;
    sd.typeParams.clear();

    for (size_t k = 0; k < sd.fieldTypeNames.size() && k < sd.fields.size(); k++)
    {
        std::string d = substTypeArgs(sd.fieldTypeNames[k], bnd);
        sd.fieldTypeNames[k] = d;
        sd.fields[k].second = tokenTypeOfDesc(d);
    }

    auto isTP = [&](const std::string &s) { return bnd.has(s); };
    auto fixToks = [&](std::vector<Token> &toks, const TypeBind &bb) {
        for (size_t i = 0; i + 1 < toks.size(); i++)
        {
            if (toks[i].type != TOK_IDENT) continue;
            const std::string *bp = bb.find(toks[i].strVal);
            if (!bp) continue;
            if (toks[i + 1].type != TOK_IDENT) continue;
            const std::string tn = *bp;
            bool isClass = false;
            TokenType tt = typeKwOf(tn, isClass);
            toks[i].type = tt;
            toks[i].strVal = tn;
        }
    };

    // 方法自己声明了 <T> 时，这个 T 在方法内是独立的一套：类的实参不能把它替换掉
    auto bindForMethod = [&](const MethodDef &m) {
        TypeBind mb;
        for (size_t i = 0; i < bnd.n; i++)
        {
            bool own = false;
            for (auto &tp : m.typeParams)
                if (tp == bnd.kv[i].first) { own = true; break; }
            if (!own) mb.put(bnd.kv[i].first, bnd.kv[i].second);
        }
        mb.overflow = bnd.overflow;
        return mb;
    };

    for (auto &m : sd.methods)
    {
        const TypeBind mb = bindForMethod(m);
        for (size_t k = 0; k < m.params.size() && k < m.paramTypeName.size(); k++)
        {
            const std::string d = mb.n == 0 ? m.paramTypeName[k] : substTypeArgs(m.paramTypeName[k], mb);
            m.paramTypeName[k] = d;
            m.params[k].first = tokenTypeOfDesc(d);
        }
        if (isTP(m.retTypeName))
        {
            const std::string d = mb.n == 0 ? m.retTypeName : substTypeArgs(m.retTypeName, mb);
            m.retTypeName = d;
            m.retType = tokenTypeOfDesc(d);
        }
        fixToks(m.body, mb);
        for (auto &d : m.defers) fixToks(d, mb);
    }

    // static 字段：这个实例化的类也要有一份（没构造过对象也能读 Box<int>.count）
    for (size_t k = 0; k < sd.fields.size(); k++)
    {
        if (k >= sd.fieldStatic.size() || !sd.fieldStatic[k]) continue;
        const std::string skey = sd.name + "." + sd.fields[k].first;
        if (g_statics.find(skey) != g_statics.end()) continue;
        Variant dv(0LL);
        if (k < sd.fieldHasDefault.size() && sd.fieldHasDefault[k]) dv = deepCopy(sd.fieldDefaults[k]);
        else
        {
            TokenType ft = sd.fields[k].second;
            if (ft == TOK_FLOAT) dv = Variant(0.0);
            else if (ft == TOK_STR) dv = Variant(std::string(""));
            else if (ft == TOK_CHR) dv = Variant::makeChar("");
            else if (ft == TOK_ARRAY) dv = Variant(ArrayT{});
            else if (ft == TOK_DICT) dv = Variant::makeDict(DictT{});
            else if (ft == TOK_PTR) dv = Variant::makeNullPtr();
        }
        g_statics[skey] = dv;
    }

    structs.push_back(sd);
    return &structs.back();
}

// 值的文本形式（报错信息里用）
std::string toStr(const Variant &v);

// decimal 的前置声明：转换函数要用，定义放在 toDouble 之后
static bool isDec(const Variant &v);
static const BigInt &decMant(const Variant &v);
static BigInt pow10Dec(int n);
Variant makeDec(BigInt mant, int scale);
std::string throwText(const Variant &v)
{
    std::string t = variantTypeName(v);
    if (v.tag == Variant::TAG_OBJ || v.tag == Variant::TAG_ARRAY || v.tag == Variant::TAG_DICT)
        return t + ": " + toStr(v);
    return toStr(v);
}

// static 字段的真身：key = "类名.字段名"
std::map<std::string, Variant> g_statics;

// 当前执行的是哪个类的方法（super 和 this 的类型检查用）；空 = 不在方法里
std::string g_curClass;

extern std::string g_nsPrefix;   // 定义在 namespace 那一节

// ---------- 模块上下文 ----------
// 模块里的函数/方法执行时压一个模块 key 进来（主脚本压空串），用来判断
// "这段代码属于哪个模块" —— 模块没 export 的类/结构体只有它自己人看得见。
std::vector<std::string> g_modCtx;
static std::string curModCtx()
{
    return g_modCtx.empty() ? g_curModKey : g_modCtx.back();
}

// 类/结构体的可见性：模块写了 export 但没导出它 → 模块外按"不存在"处理
static bool structVisible(const StructDef *sd)
{
    if (!sd || sd->modKey.empty()) return true;
    if (curModCtx() == sd->modKey) return true;
    if (!moduleHasExports(sd->modKey)) return true;
    std::string bare = sd->name;
    size_t dot = bare.rfind('.');
    if (dot != std::string::npos) bare = bare.substr(dot + 1);
    return moduleExportsName(sd->modKey, bare);
}

// type 别名：名字 → (目标类型 token, 目标类型名)。
// 基本类型别名 first != TOK_IDENT（type Score = int）；类别名 first == TOK_IDENT（type P = Point）
std::map<std::string, std::pair<TokenType, std::string>> g_typeAlias;

// 模块别名 → 该模块的 class/struct 名单（成员名 → 真实注册名）。
// import "x.esc" as m 之后 m.Secret()、m.Secret 类型标注靠它还原成真类名。
std::map<std::string, std::vector<std::pair<std::string, std::string>>> g_modClasses;
// 别名 → 模块 key：还原 m.X 时确认那个类确实来自这个模块（两个模块同名类会覆盖，别静默拿错）
std::map<std::string, std::string> g_modKeyOfAlias;

// 模块 key → 类名前缀（"m2."）。两个模块各自定义同名类时，后导入那个模块的类统一挂别名前缀，
// 两份都能活着：m1.Point / m2.Point 各拿各的，is 判断也不会串。
std::map<std::string, std::string> g_modClassPrefix;
// 当前正在解析的模块自己定义了哪些类名（裸名），用来判断类型描述里的名字要不要加前缀
std::set<std::string> g_curModClassNames;

// 把类型描述里的本模块类名加前缀：array<Point> → array<m2.Point>；已经是 m.X / geo.X 的不动
static std::string addClassPrefix(const std::string &tn, const std::string &pre, const std::set<std::string> &names)
{
    std::string out;
    size_t i = 0;
    while (i < tn.size())
    {
        char c = tn[i];
        if (isalpha((unsigned char)c) || c == '_')
        {
            size_t j = i;
            while (j < tn.size() && (isalnum((unsigned char)tn[j]) || tn[j] == '_')) j++;
            std::string word = tn.substr(i, j - i);
            bool qualified = (i > 0 && tn[i - 1] == '.');
            if (!qualified && names.count(word)) out += pre + word;
            else out += word;
            i = j;
        }
        else { out += c; i++; }
    }
    return out;
}

// 类型名最后一段（m1.Point → Point，geo.Vec → Vec）
static std::string tailAfterDot(const std::string &s)
{
    size_t d = s.rfind('.');
    return (d == std::string::npos) ? s : s.substr(d + 1);
}

// 扫源码里 class/struct 声明的类名（裸名，跳过注释）。只用来判断「会不会跟别的模块撞名」。
static std::vector<std::string> scanDeclaredClassNames(const std::string &src)
{
    std::vector<std::string> out;
    size_t i = 0, n = src.size();
    while (i < n)
    {
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '/')            // 行注释
        {
            while (i < n && src[i] != '\n') i++;
            continue;
        }
        if (src[i] == '/' && i + 1 < n && src[i + 1] == '*')            // 块注释
        {
            i += 2;
            while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/')) i++;
            i = (i + 1 < n) ? i + 2 : n;
            continue;
        }
        if (src[i] == '#')                                              // 行内指令 / 字符串里的 # 不影响：粗扫
        {
            while (i < n && src[i] != '\n') i++;
            continue;
        }
        if (src[i] == '"' || src[i] == '\'')
        {
            char q = src[i++];
            while (i < n && src[i] != q) { if (src[i] == '\\') i++; i++; }
            i++;
            continue;
        }
        bool isKw = (src.compare(i, 5, "class") == 0 || src.compare(i, 6, "struct") == 0);
        if (isKw)
        {
            i += (src.compare(i, 5, "class") == 0) ? 5 : 6;
            while (i < n && (src[i] == ' ' || src[i] == '\t' || src[i] == '\r' || src[i] == '\n')) i++;
            size_t e = i;
            while (e < n && (isalnum((unsigned char)src[e]) || src[e] == '_')) e++;
            if (e > i) out.push_back(src.substr(i, e - i));
            i = e;
            continue;
        }
        if (isalnum((unsigned char)src[i]) || src[i] == '_')
        {
            while (i < n && (isalnum((unsigned char)src[i]) || src[i] == '_')) i++;
            continue;
        }
        i++;
    }
    return out;
}

// 枚举：名字 → 成员值集合。enum Color { RED } 之后 Color 能当类型标注用（Color c = Color.RED），
// 赋值时校验值确实来自这个枚举。
std::set<std::string> g_enumTypes;
std::map<std::string, std::set<long long>> g_enumVals;

const StructDef *findStructRaw(const std::string &nm)
{
    for (size_t i = 0; i < structs.size(); i++)
        if (structs[i].name == nm) return &structs[i];
    return nullptr;
}

// 原始查找 + 模块导出过滤
const StructDef *findStructVis(const std::string &nm)
{
    const StructDef *p = findStructRaw(nm);
    return structVisible(p) ? p : nullptr;
}

// 找结构体。裸名在命名空间里有兜底：namespace geo 里的类注册成 "geo.Vec"，
// 块内写 Vec 也能找到（解析期靠 g_nsPrefix，方法体重放时靠当前类的全名 g_curClass）。
const StructDef *findStruct(const std::string &nm)
{
    // 模块里的裸名：本模块的类挂了别名前缀（m2.Point），先按本模块找，再回退全表裸名
    if (nm.find('.') == std::string::npos)
    {
        auto kp = g_modClassPrefix.find(curModCtx());
        if (kp != g_modClassPrefix.end() && !kp->second.empty())
            if (const StructDef *p = findStructVis(kp->second + nm)) return p;
    }
    if (const StructDef *p = findStructVis(nm)) return p;
    if (nm.find('.') != std::string::npos)
    {
        // m.Secret：模块别名 + 类名 → 该模块里的类（import "x.esc" as m）
        size_t dot = nm.rfind('.');
        auto it = g_modClasses.find(nm.substr(0, dot));
        if (it != g_modClasses.end())
        {
            const std::string want = nm.substr(dot + 1);
            for (size_t i = 0; i < it->second.size(); i++)
                if (it->second[i].first == want)
                {
                    const StructDef *p = findStructVis(it->second[i].second);
                    // 同名类被后 import 的模块顶掉时，别把别人的类当自己的
                    if (p)
                    {
                        auto ka = g_modKeyOfAlias.find(nm.substr(0, dot));
                        if (ka != g_modKeyOfAlias.end() && !p->modKey.empty() && p->modKey != ka->second)
                            return nullptr;
                    }
                    if (p) return p;
                }
        }
        return nullptr;   // 已经是全名，不再兜底
    }
    // type P = Point：类名别名
    if (!g_typeAlias.empty())
    {
        auto it = g_typeAlias.find(nm);
        if (it != g_typeAlias.end() && it->second.first == TOK_IDENT && it->second.second != nm)
            if (const StructDef *p = findStructVis(it->second.second)) return p;
    }
    if (!g_nsPrefix.empty())
        if (const StructDef *p = findStructVis(g_nsPrefix + nm)) return p;
    size_t dot = g_curClass.rfind('.');
    if (dot != std::string::npos)
        if (const StructDef *p = findStructVis(g_curClass.substr(0, dot + 1) + nm)) return p;
    // 兜底：命名空间里的普通函数重放时不知道自己属于哪个命名空间，
    // 全表里只有唯一一个 xxx.nm 时就用它（有歧义就不猜）
    const StructDef *uniq = nullptr;
    const std::string suf = "." + nm;
    for (size_t i = 0; i < structs.size(); i++)
    {
        if (!structVisible(&structs[i])) continue;
        const std::string &s = structs[i].name;
        if (s.size() > suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0)
        {
            if (uniq) return nullptr;
            uniq = &structs[i];
        }
    }
    return uniq;
}

// 从 cls 往上摊开的类表：自己在前，然后按 BFS 走各基类（多继承时先左后右），去重
std::vector<const StructDef *> baseChainOf(const std::string &cls)
{
    std::vector<const StructDef *> out;
    std::vector<std::string> q;
    std::set<std::string> seen;
    q.push_back(cls);
    for (size_t i = 0; i < q.size() && out.size() < 64; i++)
    {
        const StructDef *sd = findStructRaw(q[i]);
        if (!sd) sd = findStruct(q[i]);   // 命名空间裸名兜底；内部链一律用 raw，不受模块导出过滤影响
        if (!sd) continue;
        if (!seen.insert(sd->name).second) continue;
        out.push_back(sd);
        for (size_t b = 0; b < sd->bases.size(); b++) q.push_back(sd->bases[b]);
    }
    return out;
}

// ---------- 命名实参（定义在 Parser 之后，先声明） ----------
// f(1, c = 3)：位置实参占前几位，`形参名 = 值` 按名字填到剩下对应位置。
static bool arrangeNamedArgs(const std::string &who,
                             const std::vector<std::string> &pnames,
                             std::vector<Variant> &args,
                             const std::vector<std::pair<std::string, Variant>> &named,
                             std::vector<char> &given,
                             std::vector<Variant *> *argSlots = nullptr,
                             const std::vector<Variant *> *namedSlots = nullptr);
static std::vector<std::string> paramNamesOfMethod(const MethodDef &md);
static const MethodDef *findMethodByNamed(const std::string &cls, const std::string &m,
                                          const std::vector<std::pair<std::string, Variant>> &named,
                                          std::string &owner, std::set<std::string> &seen);

// t 是不是 nm 本身或它的子类（沿 base 链往上走，含所有基类）
bool isA(const std::string &t, const std::string &nm)
{
    if (t == nm) return true;
    // 声明/判断里写的是 m.Point 这种「模块别名.类名」时还原成真类名再比
    if (nm.find('.') != std::string::npos)
        if (const StructDef *p = findStruct(nm))
            if (p->name != nm) return isA(t, p->name);
    std::vector<const StructDef *> chain = baseChainOf(t);
    for (size_t i = 0; i < chain.size(); i++)
        if (chain[i]->name == nm) return true;
    return false;
}

// 类外能不能碰这个字段：private/protected 只能在声明类（或子类）的方法里访问
bool fieldAccessible(const std::string &cls, const std::string &field)
{
    std::vector<const StructDef *> chain = baseChainOf(cls);
    for (size_t c = 0; c < chain.size(); c++)
    {
        const StructDef *s = chain[c];
        for (size_t i = 0; i < s->fields.size(); i++)
            if (s->fields[i].first == field)
            {
                bool priv = (i < s->fieldPrivate.size() && s->fieldPrivate[i]);
                if (!priv) return true;
                return !g_curClass.empty() && isA(g_curClass, s->name);
            }
    }
    return true;
}

// 类（含继承链）里有没有声明这个字段：读字段打错名字时靠它区分"没初始化"和"根本没这个字段"
bool classHasField(const std::string &cls, const std::string &field)
{
    std::vector<const StructDef *> chain = baseChainOf(cls);
    for (size_t c = 0; c < chain.size(); c++)
        for (auto &f : chain[c]->fields)
            if (f.first == field) return true;
    return false;
}

// 沿 base 链找方法定义；找不到返回 nullptr
const MethodDef *findMethod(const std::string &cls, const std::string &m, std::string *owner = nullptr)
{
    std::vector<const StructDef *> chain = baseChainOf(cls);
    for (size_t c = 0; c < chain.size(); c++)
    {
        const StructDef *sd = chain[c];
        for (size_t i = 0; i < sd->methods.size(); i++)
            if (sd->methods[i].name == m)
            {
                if (owner) *owner = sd->name;
                return &sd->methods[i];
            }
    }
    return nullptr;
}

// 父类名（"super" 用）：多继承时取第一个；没有父类返回空
std::string baseOf(const std::string &cls)
{
    const StructDef *sd = findStruct(cls);
    if (!sd) return std::string();
    if (!sd->bases.empty()) return sd->bases[0];
    return sd->base;
}

// 方法参数的匹配分：-1 = 不兼容，越大越匹配
static bool argFitsParam(const Variant &a, TokenType t, const std::string &ptd);

int methodScore(const MethodDef &md, std::vector<Variant> &args)
{
    size_t np = md.params.size();
    if (args.size() > np) return -1;
    for (size_t k = args.size(); k < np; k++)
        if (k >= md.hasDefault.size() || !md.hasDefault[k]) return -1;

    int score = 0;
    for (size_t k = 0; k < args.size() && k < np; k++)
    {
        TokenType t = md.params[k].first;
        const Variant &a = args[k];
        if (a.tag == Variant::TAG_NULL) continue;
        // 联合类型 int|str：任一支接得住就算这个重载可用
        if (k < md.paramTypeName.size() && md.paramTypeName[k].find('|') != std::string::npos)
        {
            if (argFitsParam(a, t, md.paramTypeName[k])) { score += 2; continue; }
            return -1;
        }
        switch (t)
        {
        case TOK_INT:
            if (a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG) score += 4;
            else if (a.tag == Variant::TAG_FLOAT) score += 1;
            else return -1;
            break;
        case TOK_FLOAT:
            if (a.tag == Variant::TAG_FLOAT) score += 3;
            else if (a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG) score += 2;
            else return -1;
            break;
        case TOK_STR:
            if (a.tag == Variant::TAG_STR) score += 4;
            else return -1;
            break;
        case TOK_CHR:
            if (a.tag == Variant::TAG_CHR) score += 4;
            else if (a.tag == Variant::TAG_STR) score += 1;
            else return -1;
            break;
        case TOK_ARRAY:
            if (a.tag != Variant::TAG_ARRAY) return -1;
            score += 4;
            break;
        case TOK_DICT:
            if (a.tag != Variant::TAG_DICT) return -1;
            score += 4;
            break;
        case TOK_PTR:
            if (a.tag != Variant::TAG_PTR) return -1;
            score += 4;
            break;
        default:
            break;
        }
    }
    return score;
}

// 沿 base 链找方法，同名多个时按实参挑最匹配的（子类优先）
const MethodDef *findMethodOverload(const std::string &cls, const std::string &m,
                                    std::vector<Variant> &args, std::string *owner = nullptr)
{
    const MethodDef *best = nullptr;
    int bestScore = -1;
    std::string bestOwner;
    std::vector<const StructDef *> chain = baseChainOf(cls);
    for (size_t c = 0; c < chain.size(); c++)
    {
        const StructDef *sd = chain[c];
        for (size_t i = 0; i < sd->methods.size(); i++)
        {
            if (sd->methods[i].name != m) continue;
            int s = methodScore(sd->methods[i], args);
            if (s < 0) continue;
            s += (int)(64 - c);           // 离自己越近（子类）优先级越高
            if (s > bestScore) { bestScore = s; best = &sd->methods[i]; bestOwner = sd->name; }
        }
    }
    if (best && owner) *owner = bestOwner;
    return best;
}

// 只按名字找方法（不管形参个数），给「方法当值」用
const MethodDef *findMethodByName(const std::string &cls, const std::string &m, std::string *owner = nullptr)
{
    std::vector<const StructDef *> chain = baseChainOf(cls);
    for (size_t c = 0; c < chain.size(); c++)
    {
        const StructDef *sd = chain[c];
        for (size_t i = 0; i < sd->methods.size(); i++)
        {
            if (sd->methods[i].name != m) continue;
            if (owner) *owner = sd->name;
            return &sd->methods[i];
        }
    }
    return nullptr;
}

// ---------- 方法当值：let g = o.add; g(5) ----------
struct BoundMethodRT {
    std::string cls;
    std::string m;
    Variant self;
    bool live = false;                      // true：self 只是快照，调用时沿 varName/path 取真身
    std::string varName;                    // 绑定时所在的根变量名
    std::vector<Variant> path;              // 从根变量到对象的路径
    Variant *livePtr = nullptr;             // 直接盯住值的住处（字段槽/元素槽）
};
std::map<std::string, BoundMethodRT> g_boundMethods;
long long g_boundSeq = 0;

bool isBoundKey(const std::string &k)
{
    return k.size() > 7 && k.compare(0, 7, "@bound:") == 0;
}

std::string makeBoundKey(const std::string &cls, const std::string &m, const Variant &self,
                         const std::string &varName = std::string(),
                         const std::vector<Variant> &path = std::vector<Variant>(),
                         Variant *livePtr = nullptr)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "@bound:%lld", ++g_boundSeq);
    std::string k = buf;
    BoundMethodRT bm;
    bm.cls = cls;
    bm.m = m;
    bm.self = self;
    if (livePtr) bm.livePtr = livePtr;
    if (!varName.empty())
    {
        bm.live = true;
        bm.varName = varName;
        bm.path = path;
    }
    g_boundMethods[k] = bm;
    return k;
}
// 把 base 链上的字段按「父在前、子覆盖」的顺序摊平
void collectFields(const std::string &cls, std::vector<std::string> &names, std::vector<TokenType> &types,
                   std::vector<bool> &hasDef, std::vector<Variant> &defs, std::vector<bool> &nullable)
{
    std::vector<const StructDef *> chain = baseChainOf(cls);
    // 子类先来：自己的字段排在前面，父类字段接在后面。
    // 构造实参按这个顺序往字段里填，所以 B(2) 给的是 B 自己的字段，不会先把父类的覆盖掉。
    for (size_t ci = 0; ci < chain.size(); ci++)
    {
        const StructDef *sd = chain[ci];
        for (size_t k = 0; k < sd->fields.size(); k++)
        {
            // static 字段不进实例：值放在 g_statics 里，全类共享一份
            if (k < sd->fieldStatic.size() && sd->fieldStatic[k])
            {
                std::string key = sd->name + "." + sd->fields[k].first;
                if (g_statics.find(key) == g_statics.end())
                {
                    Variant dv(0LL);
                    if (k < sd->fieldDefaults.size() && k < sd->fieldHasDefault.size() && sd->fieldHasDefault[k])
                        dv = sd->fieldDefaults[k];
                    else
                    {
                        TokenType ft = sd->fields[k].second;
                        if (ft == TOK_FLOAT) dv = Variant(0.0);
                        else if (ft == TOK_STR) dv = Variant(std::string(""));
                        else if (ft == TOK_CHR) dv = Variant::makeChar(std::string(""));
                        else if (ft == TOK_ARRAY) dv = Variant(ArrayT{});
                        else if (ft == TOK_DICT) dv = Variant::makeDict(DictT{});
                        else if (ft == TOK_PTR) dv = Variant::makeNullPtr();
                    }
                    g_statics[key] = dv;
                }
                continue;
            }
            const std::string &fn = sd->fields[k].first;
            bool replaced = false;
            for (size_t j = 0; j < names.size(); j++)
                if (names[j] == fn)   // 子类先到：父类这份同名字段不再覆盖
                {
                    replaced = true;
                    break;
                }
            if (!replaced)
            {
                names.push_back(fn);
                types.push_back(sd->fields[k].second);
                hasDef.push_back(k < sd->fieldHasDefault.size() ? sd->fieldHasDefault[k] : false);
                defs.push_back(k < sd->fieldDefaults.size() ? sd->fieldDefaults[k] : Variant(0LL));
                nullable.push_back(k < sd->fieldNullable.size() ? sd->fieldNullable[k] : false);
            }
        }
    }
}

// ---------- 名字别名（using 别名 replace 目标） ----------
// 只换名字、不复制值：别名和目标是同一份东西，读谁写谁都落在目标上。
// 查找顺序永远是「先找真名，找不到才顺着别名找」，所以同名的真变量能盖住别名。
std::map<std::string, std::string> g_aliases;

std::string resolveAliasName(const std::string &n)
{
    if (g_aliases.empty()) return n;
    auto it = g_aliases.find(n);
    if (it == g_aliases.end()) return n;
    std::string cur = it->second;
    std::set<std::string> seen;
    seen.insert(n);
    for (int i = 0; i < 64; i++)
    {
        auto jt = g_aliases.find(cur);
        if (jt == g_aliases.end()) return cur;
        if (!seen.insert(cur).second) return cur;   // 兜底：真成环就停在这
        cur = jt->second;
    }
    return cur;
}

void registerAlias(const std::string &al, const std::string &tg)
{
    if (al == tg)
    {
        perr("alias %s points to itself\n", al.c_str());
        return;
    }
    std::string cur = tg;
    std::set<std::string> seen;
    seen.insert(al);
    while (g_aliases.count(cur))
    {
        if (!seen.insert(cur).second)
        {
            perr("alias loop: %s -> %s\n", al.c_str(), tg.c_str());
            return;
        }
        cur = g_aliases[cur];
    }
    if (cur == al)
    {
        perr("alias loop: %s -> %s\n", al.c_str(), tg.c_str());
        return;
    }
    g_aliases[al] = tg;
}

// ---------- 变量表 ----------
// 全局变量在 scope；函数调用时压一个栈帧，查找从最内层往外走
// blockFrames 里 true 表示这是一个「块作用域」（if/while 的 {} 块），false 表示函数帧
std::vector<std::vector<Var>> frames;
std::vector<bool> frameLevel;      // true = 块作用域，false = 函数帧

// ---------- 生成器（惰性 yield） ----------
// 含 yield 的函数调用时不执行，只返回一个生成器；第一次 next 才真正开始跑。
// 之所以能在 yield 处「停住再继续」，用的是 Win32 Fiber：生成器跑在自己的 fiber 上，
// yield 时切回调用方 fiber，下次 next 再切回去，C++ 栈自动保留。
// Parser 的变量栈（frames 等）是全局的，所以切换时把这些全局状态整体换一遍。
struct GenState
{
    std::string fname;                 // 函数名（打印用）
    int callLine = 0;
    std::vector<Token> body;           // 函数体 token（已特化过的那份）
    std::vector<std::vector<Token>> defers;
    std::vector<Var> frame;            // 形参帧（调用时就已经建好，首次 next 装进 frames）
    bool retVoid = false;
    std::shared_ptr<DictT> modScopeVal;
    std::string modKey;
    std::string curClass;              // 方法生成器：跑的时候 g_curClass 要切回这个类（private / super 用）
    Variant *selfSlot = nullptr;       // 方法生成器：每次 next 之后把 this 写回调用方那个对象槽

    // 生成器自己的执行上下文
    std::vector<std::vector<Var>> frames;
    std::vector<bool> frameLevel;
    FlowState flow = FLOW_NORMAL;
    Variant retVal = Variant(0LL);
    bool exec = true;
    std::vector<CallFrameInfo> callStack;
    std::vector<std::shared_ptr<DictT>> modScope;
    std::vector<std::string> modCtx;
    std::vector<std::vector<std::vector<Token>>> deferFrames;
    bool curRetVoid = false;
    int funcDepth = 0;
    bool voidCall = false, methodCall = false;

    void *mainFiber = nullptr;         // 调用方 fiber
    void *genFiber = nullptr;
    bool done = false;                 // 函数体跑完了
    bool hasValue = false;             // 刚产出了一个值
    Variant value;                     // 刚产出的值
    bool hasError = false;             // 生成器里炸了：交给调用方去报/去 catch
    Variant errVal;                    // 炸出来的 throw 值
};

GenState *g_curGen = nullptr;                                    // 当前正在跑的生成器（yield 时切回调用方）
void *g_curFiberHandle = nullptr;                                // 当前代码跑在哪个 fiber 上（生成器嵌套用）

#ifndef _WIN32
// ---------- POSIX 协程（ucontext）----------
// Windows 的 SwitchToFiber 自己知道「从谁切到谁」，ucontext 要显式给两个上下文，
// 所以每次切换都把「当前在谁身上」记进 g_curFiberHandle，切回来再设回自己：
// 这样生成器里再 yield（嵌套生成器）也能落回正确的位置。
struct EscFiberCtx
{
    ucontext_t uc;
    char *stack = nullptr;
    size_t stackSize = 0;
    void (*start)(void *) = nullptr;
    void *param = nullptr;
};

// 当前跑在哪个上下文上：只由下面三个函数维护。
// 不能借 g_curFiberHandle 判断——yield 里会先把 g_curFiberHandle 改成调用方再切，
// 那样 from 和 to 会变成同一个，切换直接被跳过（生成器全变 null 的坑）。
static EscFiberCtx *g_curCtx = nullptr;

extern "C" void escFiberTramp(unsigned int lo, unsigned int hi)
{
    uintptr_t v = ((uintptr_t)hi << 32) | (uintptr_t)lo;
    EscFiberCtx *f = (EscFiberCtx *)v;
    f->start(f->param);
    // start 正常会在结束时自己切回调用方；真返回了也不能让线程掉进空栈
    for (;;) { }
}

// 相当于 ConvertThreadToFiber：给当前线程建一个上下文对象
static void *escFiberNewThread()
{
    if (!g_curCtx)
    {
        EscFiberCtx *f = new EscFiberCtx();
        if (getcontext(&f->uc) != 0) { delete f; return nullptr; }
        g_curCtx = f;
    }
    return (void *)g_curCtx;
}

static void *escFiberCreate(size_t stackSize, void (*start)(void *), void *param)
{
    char *st = (char *)malloc(stackSize);
    if (!st) return nullptr;
    EscFiberCtx *f = new EscFiberCtx();
    f->stack = st;
    f->stackSize = stackSize;
    f->start = start;
    f->param = param;
    if (getcontext(&f->uc) != 0) { free(st); delete f; return nullptr; }
    f->uc.uc_stack.ss_sp = st;
    f->uc.uc_stack.ss_size = stackSize;
    f->uc.uc_link = nullptr;
    uintptr_t v = (uintptr_t)f;
    makecontext(&f->uc, (void (*)())escFiberTramp, 2,
                (unsigned int)(v & 0xffffffffu), (unsigned int)((v >> 32) & 0xffffffffu));
    return (void *)f;
}

static void escFiberSwitch(void *h)
{
    if (!h) return;
    EscFiberCtx *from = g_curCtx;          // from 是各自栈上的局部变量，切回来还是自己的
    EscFiberCtx *to = (EscFiberCtx *)h;
    if (!from || from == to) return;
    g_curCtx = to;
    swapcontext(&from->uc, &to->uc);
    g_curCtx = from;
}

static void escFiberDelete(void *h)
{
    if (!h) return;
    EscFiberCtx *f = (EscFiberCtx *)h;
    if (f->stack) free(f->stack);
    delete f;
}
#else
static void *escFiberNewThread() { return ConvertThreadToFiber(nullptr); }
static void *escFiberCreate(size_t stackSize, void (*start)(void *), void *param)
{
    return CreateFiber((unsigned __int64)stackSize, start, param);
}
static void escFiberSwitch(void *h) { SwitchToFiber(h); }
static void escFiberDelete(void *h) { DeleteFiber(h); }
#endif
static bool genNext(std::shared_ptr<GenState> g);                // 取下一个值：真 = 有值，放在 g->value
std::set<std::string> g_globalDecls;   // 用 global 声明过的名字，函数里只认全局
// 用 global 声明过的名字真正住在这里：所有文件（import 进来的模块）共用同一份
std::map<std::string, Var> g_shared;
const int MAX_CALL_DEPTH = 12000;      // 递归深度上限（每层是一个栈帧；exe 用 32MB 栈放着）

// 正在执行的函数所属模块的顶层变量表（import 进来的模块函数读模块常量用）
std::vector<std::shared_ptr<DictT>> g_modScope;

// ---------- namespace ----------
// 解析 namespace 块时，导出表放在 g_nsDict 里，函数/变量的登记名加 g_nsPrefix 前缀。
// `math` 本身是个 dict 变量，共享同一个 DictT，所以 math.PI 与块内 PI 是同一份数据。
std::shared_ptr<DictT> g_nsDict;
std::string g_nsPrefix;

void setVar(const std::string &name, Variant v);
Var *findVarEntry(const std::string &name);

// makeConst=true：这是 const 声明；false：普通赋值
// 碰到已有的 const 变量就报错（普通赋值），或把标记补上（const 声明）
void setVarEx(const std::string &name0, Variant v, bool makeConst)
{
    // 写的要是别名，就写到它指向的那个名字上（别名不自己存值）
    std::string name = name0;
    if (!g_aliases.empty() && findVarEntry(name) == nullptr)
    {
        std::string al = resolveAliasName(name);
        if (al != name) name = al;
    }
    // global 名下：不管在顶层还是在函数里，都写共享表里那一份
    if (g_globalDecls.count(name))
    {
        auto it = g_shared.find(name);
        if (it == g_shared.end())
        {
            g_shared[name] = makeVar(name, v, makeConst);
            return;
        }
        if (it->second.isConst && !makeConst) { perr("%s is const\n", name.c_str()); return; }
        if (makeConst) it->second.isConst = true;
        varAssign(it->second, v);
        return;
    }
    if (!frames.empty())
    {
        // 从最内层往外找，撞到函数帧就不再往外（函数里碰不到全局，除非 global 声明过）
        for (int f = (int)frames.size() - 1; f >= 0; f--)
        {
            for (auto &x : frames[f])
                if (x.name == name)
                {
                    if (x.isConst && !makeConst) { perr("%s is const\n", name.c_str()); return; }
                    if (makeConst) x.isConst = true;
                    varAssign(x, v);
                    return;
                }
            if (!frameLevel[f]) break;   // 到函数帧了，打住
        }
        // 模块函数给自己模块的变量赋值（模块级计数器之类）
        if (!g_globalDecls.count(name) && !g_modScope.empty() && g_modScope.back())
        {
            auto it = g_modScope.back()->find(name);
            if (it != g_modScope.back()->end())
            {
                it->second = v;
                return;
            }
        }
        // 新建的变量落在当前最内层（块里建的就只在块里活着）
        frames.back().push_back(makeVar(name, v, makeConst));
        return;
    }
    for (auto &x : scope)
        if (x.name == name)
        {
            if (x.isConst && !makeConst) { perr("%s is const\n", name.c_str()); return; }
            if (makeConst) x.isConst = true;
            varAssign(x, v);
            return;
        }
    scope.push_back(makeVar(name, v, makeConst));
}

void setVar(const std::string &name, Variant v)
{
    setVarEx(name, v, false);
}

// 声明语句专用：强制在当前最内层帧新建/覆盖，绝不落到模块级或外层
// （否则函数里 `float m = ...` 会把模块级的 m 覆盖掉）
void declareLocal(const std::string &name, Variant v, bool isConst = false)
{
    noteExportName(name);   // 只在 export 修饰的顶层声明上生效
    if (frames.empty())
    {
        if (g_globalDecls.count(name))     // global 名下声明：还是住在共享表里
        {
            auto it = g_shared.find(name);
            if (it == g_shared.end()) g_shared[name] = makeVar(name, v, isConst);
            else
            {
                // 上一轮的盒子已经被闭包拿走：这一轮的声明要换一个新盒子，
                // 循环里 let 出来的变量才会各轮独立（和值捕获时的直觉一致）
                if (it->second.box && it->second.box.use_count() > 1)
                    it->second.box = std::make_shared<Variant>(v);
                else
                    varAssign(it->second, v);
                if (isConst) it->second.isConst = true;
            }
            return;
        }
        for (auto &x : scope)
            if (x.name == name)
            {
                if (x.box && x.box.use_count() > 1)
                    x.box = std::make_shared<Variant>(v);
                else
                    varAssign(x, v);
                if (isConst) x.isConst = true;
                if (g_loopDepth > 0) x.loopLocal = true;   // 顶层循环体里的变量
                return;
            }
        scope.push_back(makeVar(name, v, isConst, g_loopDepth > 0));
        return;
    }
    for (auto &x : frames.back())
        if (x.name == name)
        {
            if (x.box && x.box.use_count() > 1)
                x.box = std::make_shared<Variant>(v);
            else
                varAssign(x, v);
            if (isConst) x.isConst = true;
            return;
        }
    frames.back().push_back(makeVar(name, v, isConst));
}

// 循环变量每轮开头调用：若这个盒子已经被闭包拿走了，就换一个新盒子，
// 这样同一轮里创建的闭包各留各的值，不会最后一轮把所有闭包改成同一个数。
// （盒子没被别人拿着时原地复用，不额外分配）
void refreshLoopBox(const std::string &name)
{
    for (int f = (int)frames.size() - 1; f >= 0; f--)
    {
        for (auto &x : frames[f])
            if (x.name == name)
            {
                if (x.box && x.box.use_count() > 1) x.box = std::make_shared<Variant>(*x.box);
                return;
            }
        if (frameLevel[f]) return;
    }
    for (auto &x : scope)
        if (x.name == name)
        {
            if (x.box && x.box.use_count() > 1) x.box = std::make_shared<Variant>(*x.box);
            return;
        }
}

// 找到变量本身（要看 isConst 用这个，getVar/findVarRef 只给值）
// 方法体里直接写字段名（不写 this.）时，回退到当前 this 的同名字段。
// 只在真名找不到时用，所以局部变量 / 参数永远优先。
static Variant *thisFieldSlot(const std::string &name)
{
    if (g_curClass.empty()) return nullptr;
    for (int f = (int)frames.size() - 1; f >= 0; f--)
        for (auto &x : frames[f])
            if (x.name == "this")
            {
                Variant *self = varSlot(x);
                if (!self || self->tag != Variant::TAG_OBJ) return nullptr;
                DictT &fs = std::get<ObjT>(self->data).fields;
                auto it = fs.find(name);
                if (it == fs.end()) return nullptr;
                return &it->second;
            }
    return nullptr;
}

Var *findVarEntry(const std::string &name0)
{
    const std::string &name = name0;
    if (g_globalDecls.count(name))
    {
        auto it = g_shared.find(name);
        if (it != g_shared.end()) return &it->second;
    }
    else
    {
        for (int f = (int)frames.size() - 1; f >= 0; f--)
            for (auto &x : frames[f])
                if (x.name == name) return &x;
    }
    for (auto &x : scope)
        if (x.name == name) return &x;
    // 真名没这东西，才顺着 using 起的别名再找一遍
    if (!g_aliases.empty())
    {
        std::string al = resolveAliasName(name);
        if (al != name)
        {
            if (g_globalDecls.count(al))
            {
                auto it = g_shared.find(al);
                if (it != g_shared.end()) return &it->second;
            }
            else
            {
                for (int f = (int)frames.size() - 1; f >= 0; f--)
                    for (auto &x : frames[f])
                        if (x.name == al) return &x;
            }
            for (auto &x : scope)
                if (x.name == al) return &x;
        }
    }
    return nullptr;
}
Variant *getVar(const std::string &name);
Variant *findVarRef(const std::string &name);

Variant *findVarRef(const std::string &name0)
{
    const std::string &name = name0;
    if (g_globalDecls.count(name))
    {
        auto it = g_shared.find(name);
        if (it != g_shared.end()) return varSlot(it->second);   // global：所有文件共用这一份
    }
    else
    {
        for (int f = (int)frames.size() - 1; f >= 0; f--)
            for (auto &x : frames[f])
                if (x.name == name) return varSlot(x);
    }
    for (auto &x : scope)
        if (x.name == name) return varSlot(x);
    // 模块函数读自己模块的顶层变量 / const
    if (!g_modScope.empty() && g_modScope.back())
    {
        auto it = g_modScope.back()->find(name);
        if (it != g_modScope.back()->end()) return &it->second;
    }
    // 真名没这东西，才顺着别名再找一遍（using 别名 replace 目标）
    if (!g_aliases.empty())
    {
        std::string al = resolveAliasName(name);
        if (al != name)
        {
            if (g_globalDecls.count(al))
            {
                auto it = g_shared.find(al);
                if (it != g_shared.end()) return varSlot(it->second);
            }
            else
            {
                for (int f = (int)frames.size() - 1; f >= 0; f--)
                    for (auto &x : frames[f])
                        if (x.name == al) return varSlot(x);
            }
            for (auto &x : scope)
                if (x.name == al) return varSlot(x);
            if (!g_modScope.empty() && g_modScope.back())
            {
                auto it = g_modScope.back()->find(al);
                if (it != g_modScope.back()->end()) return &it->second;
            }
        }
    }
    // 都不在：方法体里裸写的字段名，回退到 this 的同名字段
    if (Variant *fld = thisFieldSlot(name)) return fld;
    return nullptr;
}

Variant *getVar(const std::string &name)
{
    Variant *p = findVarRef(name);
    if (p) return p;
    if (g_exec)   // 只解析不执行的分支里，未定义变量不报错
    {
        // 插入符指到那个名字上：token 已经被吃掉，用最近一个标识符的位置
        int sl = g_errLine, sc = g_errCol;
        if (g_lastIdentLine > 0) { g_errLine = g_lastIdentLine; g_errCol = g_lastIdentCol; }
        perr("undefined var %s\n", name.c_str());
        g_errLine = sl;
        g_errCol = sc;
    }
    return nullptr;
}

// ---------- UTF-8 编解码（chr 存一个字符，按字符算不按字节算） ----------
int utf8CharLen(unsigned char c)
{
    if (c < 0x80) return 1;
    if ((c >> 5) == 0x6) return 2;
    if ((c >> 4) == 0xE) return 3;
    if ((c >> 3) == 0x1E) return 4;
    return 1;   // 非法字节当 1，避免死循环
}

int utf8Len(const std::string &s)
{
    int n = 0;
    for (size_t i = 0; i < s.size(); i += utf8CharLen((unsigned char)s[i])) n++;
    return n;
}

// 第 i 个字符的起始字节位置，越界返回 (size_t)-1
size_t utf8Offset(const std::string &s, long long i)
{
    if (i < 0) return (size_t)-1;
    size_t pos = 0;
    for (long long k = 0; k < i; k++)
    {
        if (pos >= s.size()) return (size_t)-1;
        pos += utf8CharLen((unsigned char)s[pos]);
    }
    if (pos >= s.size()) return (size_t)-1;
    return pos;
}

// 串里第一个字符的码点（chr 当数字用时走这里）
long long utf8Decode(const std::string &s)
{
    if (s.empty()) return 0;
    unsigned char c = (unsigned char)s[0];
    int n = utf8CharLen(c);
    if (n == 1 || (int)s.size() < n) return (long long)c;
    long long cp = (n == 2) ? (c & 0x1F) : (n == 3) ? (c & 0x0F) : (c & 0x07);
    for (int i = 1; i < n; i++) cp = (cp << 6) | ((unsigned char)s[i] & 0x3F);
    return cp;
}

// 码点 -> UTF-8 字符
std::string utf8Encode(long long code)
{
    std::string out;
    if (code < 0) code = (long long)(unsigned char)code;
    if (code > 0x10FFFF) code = '?';
    if (code < 0x80)
        out.push_back((char)code);
    else if (code < 0x800)
    {
        out.push_back((char)(0xC0 | (code >> 6)));
        out.push_back((char)(0x80 | (code & 0x3F)));
    }
    else if (code < 0x10000)
    {
        out.push_back((char)(0xE0 | (code >> 12)));
        out.push_back((char)(0x80 | ((code >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (code & 0x3F)));
    }
    else
    {
        out.push_back((char)(0xF0 | (code >> 18)));
        out.push_back((char)(0x80 | ((code >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((code >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (code & 0x3F)));
    }
    return out;
}

// UTF-8 <-> UTF-16/32 宽串：正则按「字符」匹配要用宽串
std::wstring utf8ToW(const std::string &s)
{
    std::wstring out;
    size_t i = 0;
    while (i < s.size())
    {
        int n = utf8CharLen((unsigned char)s[i]);
        if (n < 1) n = 1;
        if (i + n > s.size()) n = (int)(s.size() - i);
        long long cp = utf8Decode(s.substr(i, n));
        i += n;
        if (sizeof(wchar_t) == 2 && cp > 0xFFFF)
        {
            cp -= 0x10000;
            out.push_back((wchar_t)(0xD800 + (cp >> 10)));
            out.push_back((wchar_t)(0xDC00 + (cp & 0x3FF)));
        }
        else out.push_back((wchar_t)cp);
    }
    return out;
}

std::string wToUtf8(const std::wstring &s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); i++)
    {
        unsigned int cp = (unsigned int)s[i];
        if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size())
        {
            unsigned int lo = (unsigned int)s[i + 1];
            if (lo >= 0xDC00 && lo <= 0xDFFF)
            {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                i++;
            }
        }
        out += utf8Encode((long long)cp);
    }
    return out;
}

// ---------- 类型转换（统一入口，避免 std::get 抛异常）----------
// 取出任意精度的值：int/大整数原样，其余按老规矩先转成本来的数
BigInt toBig(const Variant &v)
{
    if (v.tag == Variant::TAG_DEC)
    {
        if (v.decScale <= 0) return decMant(v);
        BigInt rem;
        return BigInt::divMod(decMant(v), pow10Dec(v.decScale), rem);
    }
    if (v.tag == Variant::TAG_BIG) return *std::get<std::shared_ptr<BigInt>>(v.data);
    if (v.tag == Variant::TAG_INT) return BigInt::fromLL(std::get<long long>(v.data));
    if (v.tag == Variant::TAG_FLOAT)
    {
        double d = std::get<double>(v.data);
        if (!(d == d) || d == 0.0) return BigInt();
        bool neg = (d < 0);
        if (neg) d = -d;
        if (d < 1.0) return BigInt();
        int e = 0;
        double m = std::frexp(d, &e);                       // d = m * 2^e, m ∈ [0.5, 1)
        unsigned long long mant = (unsigned long long)std::ldexp(m, 53);
        BigInt r = BigInt::fromLL((long long)mant);
        int sh = e - 53;
        if (sh > 0) r = BigInt::shlBits(r, sh);
        if (neg) r.sign = -r.sign;
        return r;
    }
    if (v.tag == Variant::TAG_CHR) return BigInt::fromLL(utf8Decode(std::get<std::string>(v.data)));
    if (v.tag == Variant::TAG_STR)
    {
        const std::string &s = std::get<std::string>(v.data);
        long long lv = 0;
        bool okNum = !s.empty();
        for (size_t i = 0; okNum && i < s.size(); i++)
            if (!isdigit((unsigned char)s[i]) && !(i == 0 && (s[i] == '-' || s[i] == '+'))) okNum = false;
        if (okNum)
        {
            try { lv = std::stoll(s); return BigInt::fromLL(lv); } catch (...) { return BigInt::parse(s); }
        }
        try { return BigInt::fromLL((long long)std::stod(s)); } catch (...) { return BigInt(); }
    }
    return BigInt();
}

// 大整数转 long long：超范围按低 64 位截断（和 C 的强制转换一个脾气，不崩）
long long bigToLL(const BigInt &b)
{
    long long v = 0;
    if (b.toLL(v)) return v;
    unsigned long long u = b.mag.empty() ? 0 : b.mag[0];
    if (b.mag.size() > 1) u |= ((unsigned long long)b.mag[1]) << 32;
    if (b.sign < 0) return (long long)(0ULL - u);
    return (long long)u;
}

// 大整数转 2~36 进制字符串（format 的 %x / %o 用；%d 直接走 BigInt::str）
// 不能先过 long long：2^64 之类会回绕成 0，用户看到的就是"大数写进去变 0"
static std::string bigToBase(const BigInt &b, int base, bool upper)
{
    if (b.sign == 0) return "0";
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    std::vector<uint32_t> t = b.mag;
    std::string rev;
    while (!t.empty())
    {
        unsigned long long rem = 0;
        for (int i = (int)t.size() - 1; i >= 0; i--)
        {
            unsigned long long cur = (rem << 32) | t[i];
            t[i] = (uint32_t)(cur / (unsigned)base);
            rem = cur % (unsigned)base;
        }
        while (!t.empty() && t.back() == 0) t.pop_back();
        rev += digits[rem % 36];
    }
    if (b.sign < 0) rev += '-';
    std::string out(rev.rbegin(), rev.rend());
    return out;
}

long long toInt(const Variant &v)
{
    switch (v.tag)
    {
        case Variant::TAG_INT: return std::get<long long>(v.data);
        case Variant::TAG_BIG: return bigToLL(*std::get<std::shared_ptr<BigInt>>(v.data));
        case Variant::TAG_FLOAT: return (long long)std::get<double>(v.data);   // 截断，和 C++ 一致
        case Variant::TAG_CHR: return utf8Decode(std::get<std::string>(v.data));
        case Variant::TAG_STR:
        {
            const std::string &s = std::get<std::string>(v.data);
            if (s.empty()) return 0;
            try { return std::stoll(s); } catch (...) { return 0; }
        }
        case Variant::TAG_ARRAY: return 0;
        case Variant::TAG_NULL: return 0;
        case Variant::TAG_DICT: return 0;
        case Variant::TAG_FUNC: return 0;
        case Variant::TAG_PTR: return 0;
        case Variant::TAG_DEC:
        {
            if (v.decScale <= 0) return bigToLL(decMant(v));
            BigInt rem;
            BigInt q = BigInt::divMod(decMant(v), pow10Dec(v.decScale), rem);
            return bigToLL(q);
        }
    }
    return 0;
}

double toDouble(const Variant &v)
{
    switch (v.tag)
    {
        case Variant::TAG_INT: return (double)std::get<long long>(v.data);
        case Variant::TAG_BIG:
        {
            const BigInt &b = *std::get<std::shared_ptr<BigInt>>(v.data);
            double d = 0.0;
            for (int i = (int)b.mag.size() - 1; i >= 0; i--) d = d * 4294967296.0 + (double)b.mag[i];
            return (b.sign < 0) ? -d : d;
        }
        case Variant::TAG_FLOAT: return std::get<double>(v.data);
        case Variant::TAG_CHR: return (double)utf8Decode(std::get<std::string>(v.data));
        case Variant::TAG_STR:
        {
            const std::string &s = std::get<std::string>(v.data);
            if (s.empty()) return 0.0;
            try { return std::stod(s); } catch (...) { return 0.0; }
        }
        case Variant::TAG_ARRAY: return 0.0;
        case Variant::TAG_NULL: return 0.0;
        case Variant::TAG_DICT: return 0.0;
        case Variant::TAG_FUNC: return 0.0;
        case Variant::TAG_PTR: return 0.0;
        case Variant::TAG_DEC:
        {
            const BigInt &b = decMant(v);
            double d = 0.0;
            for (int i = (int)b.mag.size() - 1; i >= 0; i--) d = d * 4294967296.0 + (double)b.mag[i];
            if (b.sign < 0) d = -d;
            return d / std::pow(10.0, (double)v.decScale);
        }
    }
    return 0.0;
}

// ---------- decimal：任意精度小数 = BigInt 尾数 / 10^标度 ----------
// 标度上限 40 位：再长就不是人看的数字了。归一化只去尾随零（1.50 -> 1.5）。
static const int kDecMaxScale = 40;

static bool isDec(const Variant &v) { return v.tag == Variant::TAG_DEC; }
static const BigInt &decMant(const Variant &v) { return *std::get<std::shared_ptr<BigInt>>(v.data); }
static BigInt pow10Dec(int n) { return BigInt::powLL(BigInt::fromLL(10), n); }

Variant makeDec(BigInt mant, int scale)
{
    if (scale < 0) { mant = BigInt::mul(mant, pow10Dec(-scale)); scale = 0; }
    if (scale > kDecMaxScale)
    {
        BigInt rem;
        mant = BigInt::divMod(mant, pow10Dec(scale - kDecMaxScale), rem);
        scale = kDecMaxScale;
    }
    while (scale > 0)
    {
        BigInt rem;
        BigInt q = BigInt::divMod(mant, BigInt::fromLL(10), rem);
        if (rem.sign != 0) break;
        mant = q;
        scale--;
    }
    Variant v;
    v.data = std::make_shared<BigInt>(std::move(mant));
    v.tag = Variant::TAG_DEC;
    v.decScale = scale;
    return v;
}

// dec 之外的操作数（int / 大整数 / 字符 / 数字串）当标度 0 用
static void decParts(const Variant &v, BigInt &mant, int &scale)
{
    if (v.tag == Variant::TAG_DEC) { mant = decMant(v); scale = v.decScale; return; }
    mant = toBig(v);
    scale = 0;
}

static void decAlign(const Variant &a, const Variant &b, BigInt &A, BigInt &B, int &S)
{
    BigInt am, bm; int as = 0, bs = 0;
    decParts(a, am, as);
    decParts(b, bm, bs);
    S = std::max(as, bs);
    A = (as < S) ? BigInt::mul(am, pow10Dec(S - as)) : am;
    B = (bs < S) ? BigInt::mul(bm, pow10Dec(S - bs)) : bm;
}

static Variant decAdd(const Variant &a, const Variant &b, bool sub)
{
    BigInt A, B; int S;
    decAlign(a, b, A, B, S);
    return makeDec(sub ? BigInt::sub(A, B) : BigInt::add(A, B), S);
}

static Variant decMulDec(const Variant &a, const Variant &b)
{
    BigInt am, bm; int as = 0, bs = 0;
    decParts(a, am, as);
    decParts(b, bm, bs);
    return makeDec(BigInt::mul(am, bm), as + bs);
}

static Variant decDivDec(const Variant &a, const Variant &b)
{
    BigInt am, bm; int as = 0, bs = 0;
    decParts(a, am, as);
    decParts(b, bm, bs);
    if (bm.sign == 0) { if (g_exec) perr("divide by zero\n"); return Variant(0LL); }
    int want = std::max(as, bs) + 18;
    if (want > kDecMaxScale) want = kDecMaxScale;
    BigInt num = BigInt::mul(am, pow10Dec(bs + want));
    BigInt den = BigInt::mul(bm, pow10Dec(as));
    BigInt rem;
    BigInt q = BigInt::divMod(num, den, rem);
    return makeDec(q, want);
}

static Variant decPowDec(const Variant &a, const Variant &b)
{
    BigInt base = decMant(a);
    long long e = toInt(b);
    int scale = a.decScale;
    if (e < 0) return Variant(std::pow(toDouble(a), toDouble(b)));
    if (e > 4000000) { if (g_exec) perr("exponent too large\n"); return Variant(0LL); }
    BigInt r = BigInt::powLL(base, e);
    long long sc = (long long)scale * e;
    if (sc > kDecMaxScale)
    {
        BigInt rem;
        r = BigInt::divMod(r, pow10Dec((int)(sc - kDecMaxScale)), rem);
        sc = kDecMaxScale;
    }
    return makeDec(r, (int)sc);
}

// "123.45" -> 尾数 12345 + 标度 2；不接受指数写法（"1e5" 请先写 int(1e5)）
static bool parseDecStr(const std::string &s, BigInt &mant, int &scale)
{
    std::string t;
    for (size_t k = 0; k < s.size(); k++)
        if (s[k] != ' ' && s[k] != '\t') t += s[k];
    if (t.empty()) return false;
    bool neg = false;
    size_t i = 0;
    if (t[0] == '+' || t[0] == '-') { neg = (t[0] == '-'); i = 1; }
    std::string digits;
    int sc = 0;
    bool dot = false, any = false;
    for (; i < t.size(); i++)
    {
        char ch = t[i];
        if (ch >= '0' && ch <= '9') { digits += ch; any = true; if (dot) sc++; }
        else if (ch == '.' && !dot) dot = true;
        else return false;
    }
    if (!any || sc > kDecMaxScale) return false;
    mant = BigInt::parse(digits);
    if (neg) mant.sign = -mant.sign;
    scale = sc;
    return true;
}

static Variant toDecimalValue(const Variant &v)
{
    if (v.tag == Variant::TAG_DEC) return v;
    if (v.tag == Variant::TAG_FLOAT)
    {
        char buf[64];
        snprintf(buf, sizeof(buf), "%.12g", std::get<double>(v.data));
        BigInt m; int s = 0;
        if (parseDecStr(buf, m, s)) return makeDec(m, s);
        return makeDec(BigInt(), 0);
    }
    if (v.tag == Variant::TAG_STR || v.tag == Variant::TAG_CHR)
    {
        std::string s = std::get<std::string>(v.data);
        BigInt m; int sc = 0;
        if (!parseDecStr(s, m, sc))
        {
            if (g_exec) perr("decimal: bad number '%s'\n", s.c_str());
            return makeDec(BigInt(), 0);
        }
        return makeDec(m, sc);
    }
    return makeDec(toBig(v), 0);
}

static std::string decToStr(const Variant &v)
{
    std::string ds = decMant(v).str();
    bool neg = (!ds.empty() && ds[0] == '-');
    std::string digits = neg ? ds.substr(1) : ds;
    int sc = v.decScale;
    std::string out;
    if (sc <= 0) out = digits;
    else if ((int)digits.size() <= sc) out = "0." + std::string(sc - (int)digits.size(), '0') + digits;
    else out = digits.substr(0, digits.size() - sc) + "." + digits.substr(digits.size() - sc);
    return neg ? ("-" + out) : out;
}

// 只要有一边是浮点，就走浮点运算（和 C++ 的类型提升一致）
bool anyFloat(const Variant &a, const Variant &b)
{
    return a.tag == Variant::TAG_FLOAT || b.tag == Variant::TAG_FLOAT;
}

// 字符串化对象时可能回调用户写的 toString()；用它挡住 toString 里再 print(this) 的递归
bool g_inToStr = false;
Variant callMethodOn(const std::string &cls, const std::string &m, Variant *selfSlot,
                     std::vector<Variant> &args, bool &found,
                     const std::vector<Variant *> *argSlots = nullptr,
                     const std::vector<char> *given = nullptr);

std::string toStr(const Variant &v)
{
    switch (v.tag)
    {
        case Variant::TAG_INT:
            if (v.isBool)
                return std::get<long long>(v.data) ? "true" : "false";
            return std::to_string(std::get<long long>(v.data));
        case Variant::TAG_BIG:
            return std::get<std::shared_ptr<BigInt>>(v.data)->str();
        case Variant::TAG_FLOAT:
        {
            char buf[64];
            snprintf(buf, sizeof(buf), "%.12g", std::get<double>(v.data));
            return std::string(buf);
        }
        case Variant::TAG_CHR:
            return std::get<std::string>(v.data);
        case Variant::TAG_STR:
            return std::get<std::string>(v.data);
        case Variant::TAG_DEC:
            return decToStr(v);
        case Variant::TAG_ARRAY:
        {
            std::string out = "[";
            const ArrayT &arr = arrOf(v);
            for (int i = 0; i < (int)arr.size(); i++)
            {
                if (i) out += ", ";
                out += toStr(arr[i]);
            }
            out += "]";
            return out;
        }
        case Variant::TAG_DICT:
        {
            std::string out = "{";
            const DictT &d = dictOf(v);
            bool first = true;
            for (auto &k : dictKeysOrdered(d))
            {
                auto it = d.find(k);
                if (it == d.end()) continue;
                if (!first) out += ", ";
                first = false;
                out += k + ": " + toStr(it->second);
            }
            out += "}";
            return out;
        }
        case Variant::TAG_NULL:
            return "null";
        case Variant::TAG_GEN:
        {
            // 生成器打成数组：打印/拼字符串本来就要全部值，这时候把它跑完
            std::shared_ptr<GenState> gp = std::get<std::shared_ptr<GenState>>(v.data);
            if (!gp) return "[]";
            if (!g_exec) return "<gen " + gp->fname + ">";
            std::string out = "[";
            bool first = true;
            while (genNext(gp))
            {
                if (!first) out += ", ";
                first = false;
                out += toStr(gp->value);
            }
            out += "]";
            return out;
        }
        case Variant::TAG_FUNC:
        {
            const std::string &fname = std::get<std::string>(v.data);
            if (fname.size() > 7 && fname.compare(0, 7, "@bound:") == 0)
            {
                auto it = g_boundMethods.find(fname);
                if (it != g_boundMethods.end())
                    return "<func " + it->second.m + " (bound)>";
                return "<func (bound)>";
            }
            return "<func " + fname + ">";
        }
        case Variant::TAG_PTR:
        {
            const PtrT &p = std::get<PtrT>(v.data);
            if (p.isNull) return "null";          // 空指针和 null 一样看待
            std::string out = "<ptr " + p.name;
            for (auto &k : p.path) out += "[" + toStr(k) + "]";
            out += ">";
            return out;
        }
        case Variant::TAG_OBJ:
        {
            const ObjT &o = std::get<ObjT>(v.data);
            // 类里写了 func toString() -> str 就用它（print / str() / f"" / 拼字符串都吃）
            if (g_exec && !g_inToStr)
            {
                Variant self = v;
                std::vector<Variant> noArgs;
                bool found = false;
                g_inToStr = true;
                Variant r = callMethodOn(o.type, "toString", &self, noArgs, found, nullptr);
                g_inToStr = false;
                if (found) return toStr(r);
            }
            std::string out = o.type + "{";
            bool first = true;
            for (auto &kv : o.fields)
            {
                if (!first) out += ", ";
                first = false;
                out += kv.first + ": " + toStr(kv.second);
            }
            out += "}";
            return out;
        }
    }
    return "";
}

bool isTruthy(const Variant &v)
{
    switch (v.tag)
    {
        case Variant::TAG_INT: return std::get<long long>(v.data) != 0;
        case Variant::TAG_BIG: return std::get<std::shared_ptr<BigInt>>(v.data)->sign != 0;
        case Variant::TAG_FLOAT: return std::get<double>(v.data) != 0.0;
        case Variant::TAG_CHR: return !std::get<std::string>(v.data).empty() &&
                                      utf8Decode(std::get<std::string>(v.data)) != 0;
        case Variant::TAG_STR: return !std::get<std::string>(v.data).empty();
        case Variant::TAG_ARRAY: return !arrOf(v).empty();
        case Variant::TAG_DICT: return !dictOf(v).empty();
        case Variant::TAG_NULL: return false;
        case Variant::TAG_FUNC: return true;
        case Variant::TAG_PTR: return !std::get<PtrT>(v.data).isNull;
        case Variant::TAG_OBJ: return true;
        case Variant::TAG_GEN: return true;
        case Variant::TAG_DEC: return decMant(v).sign != 0;
    }
    return false;
}

TokenType checkKeyword(const std::string &s)
{
    if (s == "let")    return TOK_LET;
    if (s == "var")    return TOK_VAR;
    if (s == "int")    return TOK_INT;
    if (s == "bool")   return TOK_INT;      // bool 当 int 用：bool b = true
    if (s == "float")  return TOK_FLOAT;
    if (s == "chr")    return TOK_CHR;
    if (s == "str")    return TOK_STR;
    if (s == "string") return TOK_STR;   // 类型别名：string 和 str 完全等价
    if (s == "array")  return TOK_ARRAY;
    if (s == "print")  return TOK_PRINT;
    if (s == "input")  return TOK_INPUT;
    if (s == "if")     return TOK_IF;
    if (s == "elif")   return TOK_ELIF;
    if (s == "else")   return TOK_ELSE;
    if (s == "pass")   return TOK_PASS;
    if (s == "while")  return TOK_WHILE;
    if (s == "repeat") return TOK_IDENT;   // 不是保留字：还能当函数名、方法名（"ab".repeat(3)）
    if (s == "loop")   return TOK_IDENT;
    if (s == "do")     return TOK_DO;
    if (s == "switch") return TOK_SWITCH;
    if (s == "case")   return TOK_CASE;
    if (s == "default") return TOK_DEFAULT;
    if (s == "func")   return TOK_FUNC;
    if (s == "funcref") return TOK_FUNC;   // 函数值类型的别名：funcref cb = f
    if (s == "return") return TOK_RETURN;
    if (s == "break")  return TOK_BREAK;
    if (s == "continue") return TOK_CONTINUE;
    if (s == "for")    return TOK_FOR;
    if (s == "foreach") return TOK_FOREACH;
    if (s == "in")     return TOK_IN;
    if (s == "null")   return TOK_NULL;
    if (s == "global") return TOK_GLOBAL;
    if (s == "fallthrough") return TOK_FALLTHROUGH;
    if (s == "try")    return TOK_TRY;
    if (s == "catch")  return TOK_CATCH;
    if (s == "import") return TOK_IMPORT;
    if (s == "namespace") return TOK_NAMESPACE;
    if (s == "dict")   return TOK_DICT;
    if (s == "void")   return TOK_VOID;
    if (s == "ptr")    return TOK_PTR;
    if (s == "const")  return TOK_CONST;
    if (s == "struct") return TOK_STRUCT;
    if (s == "class")  return TOK_CLASS;
    if (s == "enum")   return TOK_ENUM;
    if (s == "throw")  return TOK_THROW;
    if (s == "finally") return TOK_FINALLY;
    if (s == "is")     return TOK_IS;
    // Python 风格的逻辑词：和 && || ! 完全等价（同一批 token，优先级与短路语义都一致）
    if (s == "and")    return TOK_AND;
    if (s == "or")     return TOK_OR;
    if (s == "not")    return TOK_NOT;
    return TOK_IDENT;
}

// 类型关键字：在 "名字." 这种形状里允许当模块名用（import lib/str.esc 之后 str.upper("x")）
bool isTypeKwToken(TokenType t)
{
    return t == TOK_INT || t == TOK_FLOAT || t == TOK_CHR || t == TOK_STR ||
           t == TOK_ARRAY || t == TOK_DICT || t == TOK_VOID || t == TOK_PTR;
}

// 可以作为「类型写法」出现的 token：类型关键字 + 类名（IDENT）
static bool isTypeLikeTok(TokenType t)
{
    return isTypeKwToken(t) || t == TOK_FUNC || t == TOK_IDENT || t == TOK_LET || t == TOK_VAR;
}

// 处理字符串/字符里的转义：\n \t \r \0 \\ \' \" \a \b
std::string processEscapes(const std::string &raw)
{
    std::string out;
    for (size_t i = 0; i < raw.size(); i++)
    {
        if (raw[i] == '\\' && i + 1 < raw.size())
        {
            i++;
            switch (raw[i])
            {
                case 'n':  out += '\n'; break;
                case 't':  out += '\t'; break;
                case 'r':  out += '\r'; break;
                case '0':  out += '\0'; break;
                case 'a':  out += '\a'; break;
                case 'b':  out += '\b'; break;
                case 'f':  out += '\f'; break;
                case '\\': out += '\\'; break;
                case '\'': out += '\''; break;
                case '"':  out += '"';  break;
                // \u4e2d（4 位十六进制码点）/ \x41（2 位十六进制字节）
                case 'u':
                {
                    if (i + 4 < raw.size())
                    {
                        std::string hx = raw.substr(i + 1, 4);
                        bool okHex = true;
                        for (char c : hx) if (!isxdigit((unsigned char)c)) okHex = false;
                        if (okHex)
                        {
                            out += utf8Encode((long long)std::stoul(hx, nullptr, 16));
                            i += 4;
                            break;
                        }
                    }
                    out += "\\u";
                    break;
                }
                case 'x':
                {
                    if (i + 2 < raw.size())
                    {
                        std::string hx = raw.substr(i + 1, 2);
                        bool okHex = true;
                        for (char c : hx) if (!isxdigit((unsigned char)c)) okHex = false;
                        if (okHex)
                        {
                            out += (char)std::stoul(hx, nullptr, 16);
                            i += 2;
                            break;
                        }
                    }
                    out += "\\x";
                    break;
                }
                default:
                    out += '\\';
                    out += raw[i];
                    break;
            }
        }
        else
        {
            out += raw[i];
        }
    }
    return out;
}

// 最近一次「块头 + 冒号」那一行的行首缩进：报错时用来告诉用户下一行缩进是不是没加深
int g_colonIndent = 0;
// 当前这一行的行首缩进宽度（换行时更新）
int g_lineIndent = 0;

// 所有模板（class / struct / func）声明过的类型参数名（T、U、K、V ……）。
// 用途：泛型类的方法体里 `T v = ...` / `T v;` 也能当变量声明解析，不必真的实例化才知道 T 是什么。
std::set<std::string> g_typeParamNames;

static bool isTypeParamName(const std::string &n)
{
    return !n.empty() && g_typeParamNames.count(n) > 0;
}

// ---------- 词法 ----------
// 这些关键字开头的行，行尾是冒号时意味着「下一行开始一个缩进块」。
// 用来区分「真的块头 + 冒号」和多行字典字面量里的 `"key":`（后者的行首是字符串/名字，不是块头）。
static bool isBlockHeadTok(TokenType t)
{
    switch (t)
    {
    case TOK_IF: case TOK_ELIF: case TOK_ELSE:
    case TOK_WHILE: case TOK_FOR: case TOK_FOREACH: case TOK_DO:
    case TOK_REPEAT: case TOK_LOOP:
    case TOK_TRY: case TOK_CATCH: case TOK_FINALLY:
    case TOK_FUNC:
    case TOK_CLASS: case TOK_STRUCT: case TOK_ENUM:
        return true;
    // case / default / switch 刻意不在这里：switch 的 case 体是「读到下一个 case 或 } 为止」，
    // 不靠缩进分层，给它们发 INDENT 反而会把 case 体读坏
    default:
        return false;
    }
}
class Lexer {
public:
    std::string src;
    int mySrcId = -1;    // 在 g_srcPool 里的编号，Token 靠它回溯源码行
    int pos = 0;
    int line = 1;
    int col = 1;

    // 缩进栈 / 行首标记 / 待发 token（NEWLINE、INDENT、DEDENT）
    std::vector<int> indents{0};
    std::vector<bool> indColon{false};  // 每层缩进是怎么来的：true = 冒号块，false = {} 内的基准层
    std::vector<int> braceIndents;      // 每进一个 '{' 记下当时缩进栈深度，配对的 '}' 原样退回去
    bool prevLineColon = false;         // 上一行是「块头关键字 … 冒号」结尾（下一行可能是缩进块）
    int prevLineCol = 0;                // 上一行行首缩进
    int curLineCol = 0;                 // 本行行首缩进
    TokenType lastNonNl = TOK_NEWLINE;  // 上一个非换行 token（用来判断行尾是不是冒号）
    bool firstTokOfLine = true;         // 本行还没出过真 token
    bool firstTokBlockHead = false;     // 本行第一个 token 是 if/foreach/... 这类块头
    bool atLineStart = true;
    TokenType prevTok = TOK_NEWLINE;    // 上一次吐出去的 token（区分 a?[i] 和三元 a ? [..]）
    std::deque<Token> pending;
    int bracketDepth = 0;   // 括号内换行不算语句结束
    int braceDepth = 0;     // {} 块里不产生 INDENT / DEDENT（块内靠换行分句，不靠缩进）
    bool rawOpNext = false; // 刚读到 operator：下一个符号整串原样当一个 token

    // ---------- token 录制 / 回放（while 用） ----------
    // recording 时，所有吐出去的 token 追加进 recFrames 里的每个缓冲
    // （用「追加到所有帧」而不是只追加最上层，这样外层块的录制能完整包含嵌套 while 的 token）
    bool recording = false;
    std::vector<std::vector<Token> *> recFrames;

    // 回放模式：不读 src，直接把 token 一个个吐出去（只存指针，避免每轮拷贝整个块）
    bool replayMode = false;
    size_t replayIdx = 0;
    std::vector<Token> replayTokens;
    const std::vector<Token> *replaySrc = nullptr;

    Lexer(std::string s) : src(s) { mySrcId = registerSrc(src); }

    // 位置保存/回滚：回放模式下必须回到 replayIdx 上，光改 pos 没用
    int getPos() const { return replayMode ? (int)replayIdx : pos; }
    void setPos(int p)
    {
        if (replayMode) replayIdx = (size_t)p;
        else pos = p;
    }

    // 完整的词法状态快照（括号深度 / 缩进 / 待发队列都得一起回滚）
    struct Snap
    {
        int pos;
        size_t replayIdx;
        int bracketDepth;
        int braceDepth;
        // 用 vector 而不是 deque：vector 默认构造不分配内存（deque 会分配 map + 一个块）。
        // 回放模式下 pending 永远是空的，这时连这次分配都省掉。
        std::vector<Token> pending;
        bool atLineStart;
        std::vector<int> indents;
        std::vector<bool> indColon;
        std::vector<int> braceIndents;
        int line;
        int col;
        bool rawOpNext;   // operator 后面等符号的状态也得能回滚，否则探测/回退会把它吃掉
        bool prevLineColon;
        int prevLineCol;
        int curLineCol;
        int lastNonNl;
        bool firstTokOfLine;
        bool firstTokBlockHead;
    };
    Snap snapshot() const
    {
        Snap s;
        s.pos = pos;
        s.replayIdx = replayIdx;
        s.bracketDepth = bracketDepth;
        s.braceDepth = braceDepth;
        s.line = line;
        s.col = col;
        s.rawOpNext = rawOpNext;
        // 回放模式（循环体 / 条件的 token 回放）不碰源缓冲：pending 恒空、indents 恒 {0}、
        // atLineStart 恒 false，所以这三样不用存，省掉每次快照的两笔内存分配
        if (!replayMode)
        {
            s.pending.assign(pending.begin(), pending.end());
            s.atLineStart = atLineStart;
            s.indents = indents;
            s.indColon = indColon;
            s.braceIndents = braceIndents;
            s.prevLineColon = prevLineColon;
            s.prevLineCol = prevLineCol;
            s.curLineCol = curLineCol;
            s.firstTokOfLine = firstTokOfLine;
            s.firstTokBlockHead = firstTokBlockHead;
        }
        s.lastNonNl = (int)lastNonNl;
        return s;
    }
    void restore(const Snap &s)
    {
        pos = s.pos;
        replayIdx = s.replayIdx;
        bracketDepth = s.bracketDepth;
        braceDepth = s.braceDepth;
        if (!replayMode)
        {
            pending.assign(s.pending.begin(), s.pending.end());
            atLineStart = s.atLineStart;
            indents = s.indents;
            indColon = s.indColon;
            braceIndents = s.braceIndents;
            prevLineColon = s.prevLineColon;
            prevLineCol = s.prevLineCol;
            curLineCol = s.curLineCol;
            firstTokOfLine = s.firstTokOfLine;
            firstTokBlockHead = s.firstTokBlockHead;
        }
        lastNonNl = (TokenType)s.lastNonNl;
        line = s.line;
        col = s.col;
        rawOpNext = s.rawOpNext;
        g_tokLine = line;
        g_tokCol = col;
    }

    char peek()
    {
        if (pos >= (int)src.size()) return '\0';
        return src[pos];
    }
    char peekNext()
    {
        if (pos + 1 >= (int)src.size()) return '\0';
        return src[pos + 1];
    }
    char advance()
    {
        char c = src[pos++];
        g_tokSrcId = mySrcId;      // 后面的 Token 构造要用它记来源
        if (c == '\n')
        {
            line++;
            g_tokLine = line;
            col = 1;
            g_tokCol = col;
        }
        else
        {
            col++;
            g_tokCol = col;
        }
        return c;
    }
    void skipLineComment()
    {
        while (peek() != '\n' && peek() != '\0') advance();
    }

    void skipBlockComment()
    {
        advance(); // '/'
        advance(); // '*'
        int depth = 1;   // 支持嵌套：/* 外层 /* 内层 */ 还在外层 */ 整体算一个注释
        while (peek() != '\0')
        {
            if (peek() == '/' && peekNext() == '*') { advance(); advance(); depth++; continue; }
            if (peek() == '*' && peekNext() == '/')
            {
                advance();
                advance();
                if (--depth == 0) return;
                continue;
            }
            advance();
        }
        if (lexErrOnce("unclosed", mySrcId, line, col)) perr("unclosed /* block comment\n");
    }

    Token popPending()
    {
        Token t = pending.front();
        pending.pop_front();
        return t;
    }

    // 文件结束：把剩余 DEDENT 吐完，再给 EOF
    Token endOfFile()
    {
        while (indents.size() > 1)
        {
            indents.pop_back();
            pending.push_back(Token(TOK_DEDENT));
        }
        if (!pending.empty()) return popPending();
        return Token(TOK_EOF);
    }

    Token readIdent()
    {
        int start = pos;
        while (isalnum((unsigned char)peek()) || peek() == '_' || (unsigned char)peek() >= 0x80)
            advance();
        std::string name = src.substr(start, pos - start);
        if (name == "true")  { Token t(TOK_NUMBER, 1.0, "true"); t.isFloatLit = false; return t; }
        if (name == "false") { Token t(TOK_NUMBER, 0.0, "false"); t.isFloatLit = false; return t; }
        TokenType t = checkKeyword(name);
        // 类型关键字后面紧跟 '.'：那是模块命名空间（str.upper(...) / array.len(...)），
        // 类型声明里不会出现 "str." 这种写法，所以这里放宽成普通标识符是安全的
        if (isTypeKwToken(t) && peek() == '.' && peekNext() != '.') t = TOK_IDENT;
        // operator 后面那个符号要原样读（哪怕组合还不认识），留给下一次取 token 时处理
        rawOpNext = (name == "operator");
        return Token(t, 0, name);
    }

    Token readNumber()
    {
        int start = pos;
        // 0x / 0b 进制前缀
        if (peek() == '0' && (peekNext() == 'x' || peekNext() == 'X' ||
                              peekNext() == 'b' || peekNext() == 'B' ||
                              peekNext() == 'o' || peekNext() == 'O'))
        {
            advance();                  // 0
            char baseCh = advance();    // x / b / o
            bool hex = (baseCh == 'x' || baseCh == 'X');
            bool oct = (baseCh == 'o' || baseCh == 'O');
            std::string digits;
            while ((hex ? isxdigit((unsigned char)peek())
                        : oct ? (peek() >= '0' && peek() <= '7')
                              : (peek() == '0' || peek() == '1')) ||
                   peek() == '_')
            {
                char d0 = advance();
                if (d0 != '_') digits.push_back(d0);
            }
            long long v = 0;
            bool huge = false;
            for (char d : digits)
            {
                int dv = hex ? (isdigit((unsigned char)d) ? d - '0' : (tolower((unsigned char)d) - 'a' + 10)) : (d - '0');
                long long nv = 0;
                if (__builtin_mul_overflow(v, (long long)(hex ? 16 : (oct ? 8 : 2)), &nv) ||
                    __builtin_add_overflow(nv, (long long)dv, &nv)) { huge = true; break; }
                v = nv;
            }
            Token t(TOK_NUMBER, (double)v, src.substr(start, pos - start));
            t.isFloatLit = false;
            if (huge)
            {
                t.hasInt = false;       // 交给 parseAtom 按任意精度解析
                return t;
            }
            t.intVal = v;
            t.hasInt = true;
            return t;
        }
        bool isFloat = false;
        while (isdigit(peek()) || peek() == '_') advance();
        if (peek() == '.' && isdigit(peekNext()))
        {
            isFloat = true;
            advance();
            while (isdigit(peek()) || peek() == '_') advance();
        }
        // 科学计数法：1e3 / 1.5e-3 / 2E+8
        char pn = peekNext();
        bool expSigned = (pn == '+' || pn == '-');
        bool hasExp = (peek() == 'e' || peek() == 'E') &&
                      (isdigit((unsigned char)pn) ||
                       (expSigned && pos + 2 < (int)src.size() &&
                        isdigit((unsigned char)src[pos + 2])));
        if (hasExp)
        {
            isFloat = true;
            advance();                      // e
            if (peek() == '+' || peek() == '-') advance();
            while (isdigit(peek())) advance();
        }
        // 小数后缀 m：1.5m 是 decimal 字面量（和 1.5 的 float 分开）
        if ((peek() == 'm' || peek() == 'M') && !(isalnum((unsigned char)peekNext()) || peekNext() == '_')) advance();
        std::string numStr = src.substr(start, pos - start);
        std::string clean;
        for (char ch : numStr) if (ch != '_') clean += ch;
        if (clean.empty() || clean == ".") clean = "0";
        double v = std::stod(clean);
        Token t(TOK_NUMBER, v, numStr);
        t.isFloatLit = isFloat;
        if (!isFloat)
        {
            // 整数按 64 位精确解析：9223372036854775807 走 double 会变成 2^63
            // 超过 long long 的字面量不报错：标记成「大整数」，留给 parseAtom 按任意精度解析
            errno = 0;
            long long iv = std::strtoll(clean.c_str(), nullptr, 10);
            if (errno == ERANGE)
            {
                t.hasInt = false;
                t.isFloatLit = false;
                t.numberVal = std::stod(clean);
                return t;
            }
            t.intVal = iv;
            t.hasInt = true;
            t.numberVal = (double)iv;
        }
        return t;
    }

    // 从当前引号位置读到下一个引号，返回内容；pos 停在结束引号之后
    // r"" 不处理转义，其余都处理
    Token readQuoted(TokenType type)
    {
        advance(); // 吃掉 "
        std::string raw;
        while (peek() != '"' && peek() != '\0')
        {
            if (peek() == '\\' && peekNext() != '\0')
            {
                raw += advance(); // 反斜杠
                raw += advance(); // 被转义的字符
                continue;
            }
            raw += advance();
        }
        if (peek() == '"') advance();
        else perr("unclosed string\n");

        if (type == TOK_RSTRING)
            return Token(type, 0, raw);
        return Token(type, 0, processEscapes(raw));
    }

    // """...""" 跨行字符串：原样保留换行和缩进（只处理转义）
    Token readTriple()
    {
        advance(); advance(); advance(); // 吃掉三个 "
        std::string raw;
        while (true)
        {
            if (peek() == '\0')
            {
                perr("unclosed \"\"\" string\n");
                break;
            }
            if (peek() == '"' && peekNext() == '"' && pos + 2 < (int)src.size() && src[pos + 2] == '"')
            {
                advance(); advance(); advance();
                break;
            }
            if (peek() == '\\' && peekNext() != '\0')
            {
                raw += advance();
                raw += advance();
                continue;
            }
            raw += advance();
        }
        return Token(TOK_STRING, 0, processEscapes(raw));
    }

    // 'a' 字符字面量
    Token readChar()
    {
        advance(); // 吃掉 '
        std::string raw;
        while (peek() != '\'' && peek() != '\0' && peek() != '\n')
        {
            if (peek() == '\\' && peekNext() != '\0')
            {
                raw += advance();
                raw += advance();
                continue;
            }
            raw += advance();
        }
        if (peek() == '\'') advance();
        else perr("unclosed ' literal\n");

        std::string text = processEscapes(raw);
        if (utf8Len(text) != 1)
        {
            perr("char literal must contain exactly one character\n");
            text = text.empty() ? std::string(1, '\0')
                                : text.substr(0, utf8CharLen((unsigned char)text[0]));
        }
        return Token(TOK_CHAR, 0, text);
    }

    // 统一出口：回放模式直接吐录好的 token（录制由 Parser::advance 做）
    Token nextToken()
    {
        if (replayMode)
        {
            const std::vector<Token> &toks = replaySrc ? *replaySrc : replayTokens;
            return (replayIdx < toks.size()) ? toks[replayIdx++] : Token(TOK_EOF);
        }
        // Token 构造时取的是全局 g_tokLine / g_tokCol，而字符级 advance 只在换行时更新行号。
        // 这里每次取 token 前先对齐到本 lexer 的真实位置：
        // 否则 import 完另一个文件（另一份 lexer 把全局行号顶到那个文件末尾）之后，
        // 主脚本同一行的报错会显示成被导入文件的行号。
        g_tokLine = line;
        g_tokCol = col;
        Token t = fetchToken();
        // 记「上一行是不是『块头 … 冒号』」：下一行的缩进块要靠这个判断（{} 块里也一样）
        if (t.type == TOK_NEWLINE)
        {
            prevLineColon = (lastNonNl == TOK_COLON && firstTokBlockHead);
            prevLineCol = curLineCol;
            if (prevLineColon) g_colonIndent = prevLineCol;
            firstTokOfLine = true;
            firstTokBlockHead = false;
        }
        else if (t.type != TOK_INDENT && t.type != TOK_DEDENT)
        {
            if (firstTokOfLine)
            {
                firstTokBlockHead = isBlockHeadTok(t.type);
                firstTokOfLine = false;
            }
            lastNonNl = t.type;
        }
        prevTok = t.type;
        return t;
    }

    Token fetchToken()
    {
        if (!pending.empty()) return popPending();

        // ---------- 行首：缩进 / 空行 / 整行注释 ----------
        while (atLineStart)
        {
            int col = 0;
            while (true)
            {
                if (peek() == ' ')       { col += 1; advance(); }
                else if (peek() == '\t') { col += 4; advance(); }
                else break;
            }

            if (peek() == '\n') { advance(); continue; }   // 空行
            if (peek() == '\r') { advance(); continue; }
            if (peek() == '#') { skipLineComment(); continue; }
            if (peek() == '/' && peekNext() == '/') { skipLineComment(); continue; }
            if (peek() == '/' && peekNext() == '*') { skipBlockComment(); continue; }

            if (peek() == '\0')
            {
                atLineStart = false;
                return endOfFile();
            }

            atLineStart = false;
            curLineCol = col;
            g_lineIndent = col;

            // 缩进回退：{} 内的基准层静默丢掉（那是给冒号块垫的台阶），冒号层照常发 DEDENT
            if (col < indents.back())
            {
                while (indents.size() > 1 && col < indents.back())
                {
                    bool wasColon = indColon.size() > 1 ? indColon.back() : true;
                    indents.pop_back();
                    if (indColon.size() > 1) indColon.pop_back();
                    if (wasColon) pending.push_back(Token(TOK_DEDENT));
                }
                if (!pending.empty()) return popPending();
            }

            if (braceDepth > 0)
            {
                // {} 块里一般不发缩进 token（块内靠换行分句）；
                // 但「块头 + 冒号」的下一行是缩进块，只要比冒号那行更深，就照常深入一层
                bool inColon = indColon.size() > 1 && indColon.back();
                if (!inColon)
                {
                    if (!prevLineColon || col <= prevLineCol) break;
                    indents.push_back(col);
                    indColon.push_back(true);
                    return Token(TOK_INDENT);
                }
            }

            if (col > indents.back())
            {
                indents.push_back(col);
                indColon.push_back(true);
                return Token(TOK_INDENT);
            }
            break;
        }

        // ---------- 行内扫描：空白 / 换行 / 注释 ----------
        while (true)
        {
            char cc = peek();
            if (cc == '\0') return endOfFile();
            if (cc == '\n')
            {
                advance();
                if (bracketDepth == 0)
                {
                    atLineStart = true;
                    return Token(TOK_NEWLINE);
                }
                continue;
            }
            if (cc == ' ' || cc == '\t' || cc == '\r') { advance(); continue; }
            // 反斜杠续行：\ 后面直接换行，不产生 NEWLINE
            if (cc == '\\' && (peekNext() == '\n' || peekNext() == '\r'))
            {
                advance();
                if (peek() == '\r') advance();
                if (peek() == '\n') advance();
                continue;
            }
            if (cc == '#') { skipLineComment(); continue; }
            if (cc == '/' && peekNext() == '/') { skipLineComment(); continue; }
            if (cc == '/' && peekNext() == '*') { skipBlockComment(); continue; }
            // 孤立的 */：前面没有配对的 /*（* 后面跟 /* 是「乘号 + 块注释」，不算孤立）
            if (cc == '*' && peekNext() == '/' && !(pos + 2 < (int)src.size() && src[pos + 2] == '*'))
            {
                if (lexErrOnce("stray", mySrcId, line, col))
                {
                    g_errLine = line;
                    g_errCol = col;
                    perr("stray '*/' (no matching /*)\n");
                }
                advance();
                advance();
                continue;
            }
            break;
        }

        char c = peek();

        // r"..." / f"..." 前缀
        if ((c == 'r' || c == 'f') && peekNext() == '"')
        {
            advance(); // 吃掉前缀字母
            return readQuoted(c == 'r' ? TOK_RSTRING : TOK_FSTRING);
        }
        if (c == '"')
        {
            if (peekNext() == '"' && pos + 2 < (int)src.size() && src[pos + 2] == '"')
                return readTriple();
            return readQuoted(TOK_STRING);
        }
        if (c == '\'')
            return readChar();
        if (isalpha((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80)
            return readIdent();
        if (isdigit(c) || (c == '.' && isdigit(peekNext())))
            return readNumber();

        // operator 后面那一个符号：整串原样吃进来（还没注册也认得）
        if (rawOpNext && isUserOpChar(c))
        {
            rawOpNext = false;
            std::string sym;
            while (pos < (int)src.size() && isUserOpChar(peek()))
            {
                sym.push_back(peek());
                advance();
            }
            return Token(TOK_USEROP, 0.0, sym);
        }
        rawOpNext = false;

        // 已注册的自定义运算符：取最长匹配。必须排在标准 token 之前，
        // 否则 <=> 会先被 <= 吃掉
        if (!g_userOpSyms.empty() && isUserOpChar(c))
        {
            int savePos = pos, saveCol = col, saveLine = line;
            std::string acc, best;
            int bestPos = pos, bestCol = col, bestLine = line;
            while (pos < (int)src.size() && isUserOpChar(peek()))
            {
                acc.push_back(peek());
                advance();
                if (g_userOpSyms.count(acc))
                {
                    best = acc;
                    bestPos = pos; bestCol = col; bestLine = line;
                }
                if (!userOpHasPrefix(acc)) break;
            }
            if (!best.empty() && !isStdOpSym(best))
            {
                pos = bestPos; col = bestCol; line = bestLine;
                return Token(TOK_USEROP, 0.0, best);
            }
            pos = savePos; col = saveCol; line = saveLine;   // 没命中（或本来就是标准符号）：照旧走标准规则
        }

        advance();
        switch (c)
        {
            case '+':
                if (peek() == '=') { advance(); return Token(TOK_PLUS_EQ); }
                if (peek() == '+') { advance(); return Token(TOK_PLUSPLUS); }
                return Token(TOK_PLUS);
            case '-':
                if (peek() == '-' && peekNext() == '>') { advance(); advance(); return Token(TOK_LIMITARROW); }
                if (peek() == '=') { advance(); return Token(TOK_MINUS_EQ); }
                if (peek() == '-') { advance(); return Token(TOK_MINUSMINUS); }
                if (peek() == '>') { advance(); return Token(TOK_ARROW); }
                return Token(TOK_MINUS);
            case '*':
                if (peek() == '=') { advance(); return Token(TOK_STAR_EQ); }
                if (peek() == '*') { advance(); return Token(TOK_POW); }
                return Token(TOK_STAR);
            case '/':
                if (peek() == '=') { advance(); return Token(TOK_SLASH_EQ); }
                return Token(TOK_SLASH);
            case '%':
                if (peek() == '=') { advance(); return Token(TOK_PERCENT_EQ); }
                return Token(TOK_PERCENT);
            case '(': bracketDepth++; return Token(TOK_LPAREN);
            case ')': if (bracketDepth > 0) bracketDepth--; return Token(TOK_RPAREN);
            case '[': bracketDepth++; return Token(TOK_LBRACK);
            case ']': if (bracketDepth > 0) bracketDepth--; return Token(TOK_RBRACK);
            // 花括号既是语句块也是字面量：这里不压括号深度，
            // 否则块里的换行会被当成「括号内换行」吞掉，两句会粘成一句
            case '{': braceDepth++; braceIndents.push_back((int)indents.size()); return Token(TOK_LBRACE);
            case '}':
                if (braceDepth > 0) braceDepth--;
                // 花括号块结束：块里为冒号块垫的缩进层一起退回去（不配对时也不会把外层搞乱）
                if (!braceIndents.empty())
                {
                    int depth0 = braceIndents.back();
                    braceIndents.pop_back();
                    while ((int)indents.size() > depth0)
                    {
                        indents.pop_back();
                        if (indColon.size() > 1) indColon.pop_back();
                    }
                }
                return Token(TOK_RBRACE);
            case ',': return Token(TOK_COMMA);
            case '.':
                if (peek() == '.')
                {
                    advance();
                    if (peek() == '.') { advance(); return Token(TOK_ELLIPSIS); }
                    if (peek() == '=') { advance(); return Token(TOK_DOTDOTEQ); }
                    return Token(TOK_DOTDOT);
                }
                return Token(TOK_DOT);
            case ':': return Token(TOK_COLON);
            case ';': return Token(TOK_SEMI);
            case '&':
                if (peek() == '=') { advance(); return Token(TOK_BITAND_EQ); }
                if (peek() == '&') { advance(); return Token(TOK_AND); }
                return Token(TOK_BITAND);
            case '|':
                if (peek() == '=') { advance(); return Token(TOK_BITOR_EQ); }
                if (peek() == '|') { advance(); return Token(TOK_OR); }
                if (peek() == '>') { advance(); return Token(TOK_PIPE); }   // x |> f
                return Token(TOK_BITOR);
            case '!':
                if (peek() == '=') { advance(); return Token(TOK_NEQ); }
                if (peek() == '~') { advance(); return Token(TOK_NMATCH); }
                return Token(TOK_NOT);
            case '>':
                if (peek() == '=') { advance(); return Token(TOK_GE); }
                if (peek() == '>')
                {
                    advance();
                    if (peek() == '=') { advance(); return Token(TOK_SHR_EQ); }
                    return Token(TOK_SHR);
                }
                return Token(TOK_GT);
            case '<':
                if (peek() == '=') { advance(); return Token(TOK_LE); }
                if (peek() == '<')
                {
                    advance();
                    if (peek() == '=') { advance(); return Token(TOK_SHL_EQ); }
                    return Token(TOK_SHL);
                }
                return Token(TOK_LT);
            case '^':
                if (peek() == '=') { advance(); return Token(TOK_XOR_EQ); }
                return Token(TOK_XOR);
            case '~':
                return Token(TOK_TILDE);
            case '?':
                if (peek() == '?')
                {
                    advance();
                    if (peek() == '=') { advance(); return Token(TOK_NCASSIGN); }
                    return Token(TOK_NULLCOALESCE);
                }
                if (peek() == '.') { advance(); return Token(TOK_SAFEDOT); }
                // esc 里没有 [ 开头的表达式（数组/字典字面量用 { }），所以 ?[ 一定就是安全下标
                if (peek() == '[')
                {
                    advance();
                    return Token(TOK_SAFELBRACK);
                }
                return Token(TOK_QUESTION);
            case '=':
                if (peek() == '=') { advance(); return Token(TOK_EQEQ); }
                if (peek() == '>') { advance(); return Token(TOK_FATARROW); }
                if (peek() == '~') { advance(); return Token(TOK_MATCH); }
                return Token(TOK_EQ);
            case '\\':
                return Token(TOK_BACKSLASH);   // 路径分隔符（import lib\foo.esc 这种写法；续行在行内扫描那段已经处理）
            default:
                return Token(TOK_ERROR);
        }
    }
};

// ---------- f-string 展开 ----------
// 真正定义放在 Parser 之后：{...} 里要递归调用解析器，支持表达式
std::string resolveFString(const std::string &raw);

// ---------- 普通字符串里的 ${expr} 插值 ----------
// 定义同样放在 Parser 之后；其余字符原样，\${ 输出字面 ${
std::string resolveDollarInterp(const std::string &raw);

// 内置函数分派 / 按名调函数（callBuiltin 里 sorted(arr, cmp) 要用，得先声明）
bool isFuncName(const std::string &nm);
Variant callFuncByName(const std::string &nm, std::vector<Variant> &args, bool &found);

// 比较器语义探测（bool 谓词 or 三路），定义在数组方法一节
static bool cmpIsThreeWay(const std::string &fname, const ArrayT &arr);

// ---------- 语法 ----------
// 顶层运算符重载：operator+ (int a, int b) -> int { ... }
// 符号 → 候选函数名（按元数分组：同一符号可以既有一元又有二元）
std::map<std::string, std::vector<std::string>> g_userOps;

// 实参能不能填进这个形参位置（类型写空 = 什么都收）
static bool argFitsParam(const Variant &a, TokenType t, const std::string &ptd)
{
    // 联合类型 int|str：任一支匹配即可
    if (ptd.find('|') != std::string::npos)
    {
        size_t b = 0;
        while (b <= ptd.size())
        {
            size_t e = ptd.find('|', b);
            std::string one = (e == std::string::npos) ? ptd.substr(b) : ptd.substr(b, e - b);
            if (!one.empty() && argFitsParam(a, TOK_IDENT, one)) return true;
            if (e == std::string::npos) break;
            b = e + 1;
        }
        return false;
    }
    if (!ptd.empty())
    {
        if (ptd == "int" || ptd == "bool") return a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG;
        if (ptd == "float") return a.tag == Variant::TAG_FLOAT || a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG;
        if (ptd == "str" || ptd == "string") return a.tag == Variant::TAG_STR;
        if (ptd == "chr") return a.tag == Variant::TAG_CHR;
        if (ptd == "array") return a.tag == Variant::TAG_ARRAY;
        if (ptd == "dict") return a.tag == Variant::TAG_DICT;
        if (a.tag != Variant::TAG_OBJ) return false;
        return std::get<ObjT>(a.data).type == ptd;
    }
    switch (t)
    {
        case TOK_INT: return a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG;
        case TOK_FLOAT: return a.tag == Variant::TAG_FLOAT || a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG;
        case TOK_STR: return a.tag == Variant::TAG_STR;
        case TOK_CHR: return a.tag == Variant::TAG_CHR;
        case TOK_ARRAY: return a.tag == Variant::TAG_ARRAY;
        case TOK_DICT: return a.tag == Variant::TAG_DICT;
        case TOK_PTR: return a.tag == Variant::TAG_PTR;
        default: return true;
    }
}

// 正在执行的用户运算符符号：同名符号在它自己的函数体里不再重载，
// 否则 operator+(int a, int b) { return a + b } 会无限递归
static std::vector<std::string> g_userOpStack;

// 按符号 + 参数个数找一个能接住这组实参的用户运算符，找到就调用
static bool tryUserOp(const std::string &sym, std::vector<Variant> &args, Variant &out)
{
    if (!g_exec) return false;
    for (auto &s : g_userOpStack)
        if (s == sym) return false;          // 自己体内：退回内置语义
    auto it = g_userOps.find(sym + "#" + std::to_string(args.size()));
    if (it == g_userOps.end()) return false;
    for (auto &fn : it->second)
    {
        size_t fi = funcs.size();
        for (size_t i = 0; i < funcs.size(); i++)
            if (funcs[i].name == fn) { fi = i; break; }
        if (fi >= funcs.size()) continue;
        const FuncDef &fd = funcs[fi];
        if (fd.params.size() != args.size()) continue;
        bool ok = true;
        for (size_t i = 0; i < args.size(); i++)
            if (!argFitsParam(args[i], fd.params[i].first, fd.paramTypeName[i])) { ok = false; break; }
        if (!ok) continue;
        bool found = false;
        Variant r;
        {
            // 用个守卫：函数体里 throw 时也能把栈清干净
            struct OpGuard
            {
                OpGuard() { g_userOpStack.push_back(std::string()); }
                ~OpGuard() { g_userOpStack.pop_back(); }
            } guard;
            g_userOpStack.back() = sym;
            r = callFuncByName(fn, args, found);
        }
        if (found) { out = r; return true; }
    }
    return false;
}

// 有没有这个符号的任何重载（“符号#元数” 打头）——下标/调用重载要先问一句，
// 没有就别去碰求值路径，免得普通 a[i] / f(x) 被探一次
static bool hasUserOp(const std::string &sym)
{
    std::string p = sym + "#";
    for (auto &kv : g_userOps)
        if (kv.first.compare(0, p.size(), p) == 0) return true;
    return false;
}

Variant callMethodOn(const std::string &cls, const std::string &m, Variant *selfSlot,
                     std::vector<Variant> &args, bool &found,
                     const std::vector<Variant *> *argSlots,
                     const std::vector<char> *given);

static bool tryOpOverload(const Variant &a, const Variant &b, const char *op, Variant &out)
{
    if (!g_exec) return false;
    if (a.tag == Variant::TAG_OBJ)
    {
        Variant self = a;
        std::vector<Variant> args{b};
        bool found = false;
        Variant r = callMethodOn(std::get<ObjT>(a.data).type, op, &self, args, found, nullptr);
        if (found) { out = r; return true; }
    }
    if (b.tag == Variant::TAG_OBJ)
    {
        Variant self = b;
        std::vector<Variant> args{a};
        bool found = false;
        Variant r = callMethodOn(std::get<ObjT>(b.data).type, op, &self, args, found, nullptr);
        if (found) { out = r; return true; }
    }
    // 顶层 operator 定义（类方法没接住才走到这儿）
    {
        std::vector<Variant> args{a, b};
        if (tryUserOp(op, args, out)) return true;
    }
    return false;
}

// 一元运算符：先试类里的 func -() / func ~() / func !()，再试顶层 operator-(a)
static bool tryUnaryOp(const Variant &a, const char *op, Variant &out)
{
    if (!g_exec) return false;
    if (a.tag == Variant::TAG_OBJ)
    {
        Variant self = a;
        std::vector<Variant> noArgs;
        bool found = false;
        Variant r = callMethodOn(std::get<ObjT>(a.data).type, op, &self, noArgs, found, nullptr);
        if (found) { out = r; return true; }
    }
    std::vector<Variant> args{a};
    return tryUserOp(op, args, out);
}

// a[idx] / a(args...)：先试类里的 func [] / func ()，再试顶层 operator[] / operator()
// （base 是被下标的对象，args 是下标或实参）
static bool trySubscriptCall(const std::string &sym, const Variant &base,
                             std::vector<Variant> &args, Variant &out)
{
    if (!g_exec) return false;
    if (base.tag == Variant::TAG_OBJ)
    {
        Variant self = base;
        bool found = false;
        Variant r = callMethodOn(std::get<ObjT>(base.data).type, sym, &self, args, found, nullptr);
        if (found) { out = r; return true; }
    }
    std::vector<Variant> oa;
    oa.reserve(args.size() + 1);
    oa.push_back(base);
    for (auto &x : args) oa.push_back(x);
    return tryUserOp(sym, oa, out);
}

// 二元算术（表达式和复合赋值共用同一套语义，保证 a += b 和 a = a + b 完全一致）
// 整数不封顶：long long 算不下就升级成 BigInt 重算（不再回绕、不再报 overflow）
static Variant bigArith(const Variant &a, const Variant &b, char op)
{
    BigInt x = toBig(a), y = toBig(b), r;
    if (op == '+') r = BigInt::add(x, y);
    else if (op == '-') r = BigInt::sub(x, y);
    else if (op == '*') r = BigInt::mul(x, y);
    if (r.bits() > BigInt::MAX_BITS)
    {
        if (g_exec) perr("integer too large (%d bits, limit %d)\n", r.bits(), BigInt::MAX_BITS);
        return Variant(0LL);
    }
    return Variant::fromBig(r);
}

static bool isBigTag(const Variant &v) { return v.tag == Variant::TAG_BIG; }

// 声明成 int 的槽收值：大整数原样留着（toInt 会把它截成低位，那就不叫任意精度了），
// float / str 之类仍然照老规矩截断。
static Variant asIntSlot(const Variant &v)
{
    if (v.tag == Variant::TAG_BIG) return v;
    return Variant(toInt(v));
}

// 复合赋值里的移位：int 走原生，大整数走 BigInt（左移溢出就自动升成大整数）
static Variant shiftCalc(const Variant &v, long long n, bool left)
{
    if (n < 0) n = 0;
    if (n > 63) { if (g_exec) perr("shift count too large\n"); n = 0; }
    if (v.tag == Variant::TAG_INT)
    {
        long long a = std::get<long long>(v.data);
        if (left)
        {
            long long lim = (1LL << (63 - n)) - 1;
            if (a >= -lim - 1 && a <= lim) return Variant(a * (1LL << n));
            return Variant::fromBig(BigInt::shlBits(toBig(v), n));
        }
        return Variant(a >> n);
    }
    return Variant::fromBig(left ? BigInt::shlBits(toBig(v), n) : BigInt::shrBits(toBig(v), n));
}

// 复合赋值里的位运算（&= |= ^=）：大整数也认
static Variant bitCalc(const Variant &a, const Variant &b, char op)
{
    if (a.tag == Variant::TAG_BIG || b.tag == Variant::TAG_BIG)
        return Variant::fromBig(BigInt::bitOp(toBig(a), toBig(b), op));
    long long x = toInt(a), y = toInt(b);
    switch (op)
    {
    case '&': return Variant(x & y);
    case '|': return Variant(x | y);
    default:  return Variant(x ^ y);
    }
}

Variant opAdd(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "+", ov)) return ov; }
    // 两个数组 -> 拼接成一个新数组（值语义，不会动原来的）
    if (a.tag == Variant::TAG_ARRAY && b.tag == Variant::TAG_ARRAY)
    {
        ArrayT out = arrOf(a);
        const ArrayT &bb = arrOf(b);
        out.insert(out.end(), bb.begin(), bb.end());
        return Variant(out);
    }
    // 任一是字符串 / 数组 -> 拼接
    if (a.tag == Variant::TAG_STR || b.tag == Variant::TAG_STR ||
        a.tag == Variant::TAG_ARRAY || b.tag == Variant::TAG_ARRAY)
        return Variant(toStr(a) + toStr(b));
    if ((isDec(a) || isDec(b)) && !anyFloat(a, b)) return decAdd(a, b, false);
    if (anyFloat(a, b)) return Variant(toDouble(a) + toDouble(b));
    if (isBigTag(a) || isBigTag(b)) return bigArith(a, b, '+');
    long long x = toInt(a), y = toInt(b), r;
    if (__builtin_add_overflow(x, y, &r)) return bigArith(a, b, '+');
    return Variant(r);
}

Variant opSub(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "-", ov)) return ov; }
    if ((isDec(a) || isDec(b)) && !anyFloat(a, b)) return decAdd(a, b, true);
    if (anyFloat(a, b)) return Variant(toDouble(a) - toDouble(b));
    if (isBigTag(a) || isBigTag(b)) return bigArith(a, b, '-');
    long long x = toInt(a), y = toInt(b), r;
    if (__builtin_sub_overflow(x, y, &r)) return bigArith(a, b, '-');
    return Variant(r);
}

Variant opMul(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "*", ov)) return ov; }
    // 字符串 * 整数 = 重复： "ab" * 3 / 3 * "ab"
    bool aStr = (a.tag == Variant::TAG_STR || a.tag == Variant::TAG_CHR);
    bool bStr = (b.tag == Variant::TAG_STR || b.tag == Variant::TAG_CHR);
    bool aNum = (a.tag == Variant::TAG_INT || a.tag == Variant::TAG_FLOAT || a.tag == Variant::TAG_BIG);
    bool bNum = (b.tag == Variant::TAG_INT || b.tag == Variant::TAG_FLOAT || b.tag == Variant::TAG_BIG);
    if (aStr && bNum)
    {
        long long n = (b.tag == Variant::TAG_BIG) ? ((std::get<std::shared_ptr<BigInt>>(b.data)->sign > 0) ? LLONG_MAX : 0) : toInt(b);
        if (n < 0) n = 0;
        std::string out, unit = toStr(a);
        if (unit.size() * (size_t)n > 64u * 1024u * 1024u) { if (g_exec) perr("string too long\n"); return Variant(std::string("")); }
        for (long long i = 0; i < n; i++) out += unit;
        return Variant(out);
    }
    if (bStr && aNum)
    {
        long long n = (a.tag == Variant::TAG_BIG) ? ((std::get<std::shared_ptr<BigInt>>(a.data)->sign > 0) ? LLONG_MAX : 0) : toInt(a);
        if (n < 0) n = 0;
        std::string out, unit = toStr(b);
        if (unit.size() * (size_t)n > 64u * 1024u * 1024u) { if (g_exec) perr("string too long\n"); return Variant(std::string("")); }
        for (long long i = 0; i < n; i++) out += unit;
        return Variant(out);
    }
    if ((isDec(a) || isDec(b)) && !anyFloat(a, b)) return decMulDec(a, b);
    if (anyFloat(a, b)) return Variant(toDouble(a) * toDouble(b));
    if (isBigTag(a) || isBigTag(b)) return bigArith(a, b, '*');
    long long x = toInt(a), y = toInt(b), r;
    if (__builtin_mul_overflow(x, y, &r)) return bigArith(a, b, '*');
    return Variant(r);
}

// ** 幂：整数底数 + 非负整数指数 -> 整数结果（任意精度），其余走 double
Variant opPow(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "**", ov)) return ov; }
    bool intBase = (a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG || a.tag == Variant::TAG_CHR);
    bool intExp = (b.tag == Variant::TAG_INT || b.tag == Variant::TAG_CHR);
    if (intBase && intExp)
    {
        long long e = toInt(b);
        if (e < 0) return Variant(std::pow(toDouble(a), toDouble(b)));
        if (e > 4000000) { if (g_exec) perr("exponent too large\n"); return Variant(0LL); }
        BigInt base = toBig(a);
        // 估算结果位宽，太夸张就先挡掉，别把内存吃满
        if (base.bits() * e > BigInt::MAX_BITS)
        {
            if (g_exec) perr("integer too large (%lld bits, limit %d)\n", (long long)base.bits() * e, BigInt::MAX_BITS);
            return Variant(0LL);
        }
        return Variant::fromBig(BigInt::powLL(base, e));
    }
    if (isDec(a) && b.tag != Variant::TAG_FLOAT) return decPowDec(a, b);
    return Variant(std::pow(toDouble(a), toDouble(b)));
}

// a ?? b：左侧是 null（或空指针）就取右侧
Variant opNullCoalesce(Variant a, Variant b)
{
    bool isNull = (a.tag == Variant::TAG_NULL) ||
                  (a.tag == Variant::TAG_PTR && std::get<PtrT>(a.data).isNull);
    return isNull ? b : a;
}

Variant opDiv(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "/", ov)) return ov; }
    if (b.tag == Variant::TAG_BIG && std::get<std::shared_ptr<BigInt>>(b.data)->sign == 0)
    {
        if (g_exec) perr("divide by zero\n");
        return Variant(0LL);
    }
    double d = toDouble(b);
    if (d == 0.0)
    {
        if (!g_exec) return Variant(0LL);   // 仅录制/解析阶段（变量尚未就绪）不报错
        perr("divide by zero\n");
        return Variant(0LL);
    }
    if ((isDec(a) || isDec(b)) && !anyFloat(a, b)) return decDivDec(a, b);
    if (anyFloat(a, b)) return Variant(toDouble(a) / d);
    if (isBigTag(a) || isBigTag(b))
    {
        BigInt rem;
        BigInt q = BigInt::divMod(toBig(a), toBig(b), rem);
        return Variant::fromBig(q);
    }
    return Variant(toInt(a) / toInt(b));   // 整除，向零截断
}

Variant opMod(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "%", ov)) return ov; }
    if (b.tag == Variant::TAG_BIG && std::get<std::shared_ptr<BigInt>>(b.data)->sign == 0)
    {
        if (g_exec) perr("modulo by zero\n");
        return Variant(0LL);
    }
    double d = toDouble(b);
    if (d == 0.0)
    {
        if (!g_exec) return Variant(0LL);
        perr("modulo by zero\n");
        return Variant(0LL);
    }
    if ((isDec(a) || isDec(b)) && !anyFloat(a, b)) return Variant(std::fmod(toDouble(a), d));
    if (anyFloat(a, b)) return Variant(std::fmod(toDouble(a), d));
    if (isBigTag(a) || isBigTag(b))
    {
        BigInt rem;
        BigInt::divMod(toBig(a), toBig(b), rem);
        return Variant::fromBig(rem);
    }
    return Variant(toInt(a) % toInt(b));
}

Variant makeChr(Variant v);   // 定义在后面

// 负下标：a[-1] 取最后一个
long long normIdx(long long i, long long n)
{
    return (i < 0) ? i + n : i;
}

// 取「容器 + 键」指向的元素引用：数组按整数下标，字典按字符串键
// forWrite=true 时字典缺键会直接建出来
Variant *elemRef(Variant *slot, const Variant &key, bool forWrite)
{
    if (!slot) return nullptr;
    if (slot->tag == Variant::TAG_ARRAY)
    {
        ArrayT &a = arrOf(*slot);
        long long i = normIdx(toInt(key), (long long)a.size());
        if (i < 0 || i >= (long long)a.size()) return nullptr;
        return &a[i];
    }
    if (slot->tag == Variant::TAG_DICT)
    {
        DictT &d = dictOf(*slot);
        std::string k = toStr(key);
        if (forWrite) return &d[k];
        auto it = d.find(k);
        if (it == d.end()) return nullptr;
        return &it->second;
    }
    if (slot->tag == Variant::TAG_OBJ)
    {
        const std::string &cls = std::get<ObjT>(slot->data).type;
        std::string k = toStr(key);
        if (!fieldAccessible(cls, k))
        {
            if (g_exec) perr("%s.%s is private\n", cls.c_str(), k.c_str());
            return nullptr;
        }
        // static 字段：读写都落到类级共享槽
        const StructDef *sd = findStruct(cls);
        if (sd)
        {
            for (size_t i = 0; i < sd->fields.size(); i++)
                if (sd->fields[i].first == k && i < sd->fieldStatic.size() && sd->fieldStatic[i])
                    return &g_statics[cls + "." + k];
        }
        DictT &f = std::get<ObjT>(slot->data).fields;
        if (forWrite) return &f[k];
        auto it = f.find(k);
        if (it == f.end()) return nullptr;
        return &it->second;
    }
    return nullptr;
}

// ---------- 指针 ----------
// 找到名字所在的栈帧：-1 = 全局 scope，>=0 = frames 的下标，-2 = 没定义
int findFrameOfVar(const std::string &name)
{
    if (g_globalDecls.count(name)) return -3;   // global 名下：住在跨文件共享表 g_shared 里
    for (int f = (int)frames.size() - 1; f >= 0; f--)
        for (auto &x : frames[f])
            if (x.name == name) return f;
    for (auto &x : scope)
        if (x.name == name) return -1;
    return -2;
}

PtrT makePtrTo(const std::string &name, std::vector<Variant> path)
{
    PtrT p;
    p.isNull = false;
    p.frame = findFrameOfVar(name);
    p.name = name;
    p.path = std::move(path);
    return p;
}

// &this字段[i]：指向值内部元素（容器共享，写回得住）
PtrT makeSlotPtr(const Variant &base, std::vector<Variant> path)
{
    PtrT p;
    p.isNull = false;
    p.frame = -2;
    p.holder = std::make_shared<Variant>(base);
    p.path = std::move(path);
    return p;
}

// 解出指针指向的那个槽；写字典缺键时（forWrite）会顺手建键
Variant *ptrSlot(const PtrT &p, bool forWrite)
{
    if (p.isNull) return nullptr;
    Variant *slot = nullptr;
    if (p.holder) slot = p.holder.get();          // 值槽：直接盯着持有的那份值
    else if (p.frame >= 0)
    {
        if (p.frame >= (int)frames.size()) return nullptr;   // 指到的帧已经出栈了
        for (auto &x : frames[p.frame])
            if (x.name == p.name) { slot = varSlot(x); break; }
    }
    else if (p.frame == -3)
    {
        auto it = g_shared.find(p.name);          // global 名下的变量
        if (it != g_shared.end()) slot = varSlot(it->second);
    }
    else if (p.frame == -1)
    {
        for (auto &x : scope)
            if (x.name == p.name) { slot = varSlot(x); break; }
    }
    if (!slot) return nullptr;
    for (size_t k = 0; k < p.path.size(); k++)
    {
        bool last = (k + 1 == p.path.size());
        Variant *nx = elemRef(slot, p.path[k], forWrite && last);
        if (!nx) return nullptr;
        slot = nx;
    }
    return slot;
}

// *p 取值
Variant ptrRead(const Variant &pv, bool report)
{
    if (pv.tag != Variant::TAG_PTR)
    {
        if (report && g_exec) perr("deref needs a pointer\n");
        return Variant::makeNull();
    }
    const PtrT &p = std::get<PtrT>(pv.data);
    if (p.isNull)
    {
        if (report && g_exec) perr("null pointer dereference\n");
        return Variant::makeNull();
    }
    Variant *slot = ptrSlot(p, false);
    if (!slot)
    {
        if (report && g_exec) perr("dangling pointer %s\n", p.name.c_str());
        return Variant::makeNull();
    }
    return *slot;
}

// operator[] 返回 ptr 时，读位置把指针当槽用（自动 *）
// 读不到不吭声：字典缺键的写回要等 ptrWrite 去建键
static Variant slotValue(const Variant &v)
{
    if (v.tag != Variant::TAG_PTR) return v;
    return ptrRead(v, false);
}

// *p = v 写值
bool ptrWrite(const Variant &pv, Variant v, bool report)
{
    if (pv.tag != Variant::TAG_PTR)
    {
        if (report && g_exec) perr("deref needs a pointer\n");
        return false;
    }
    const PtrT &p = std::get<PtrT>(pv.data);
    if (p.isNull)
    {
        if (report && g_exec) perr("null pointer dereference\n");
        return false;
    }
    Variant *slot = ptrSlot(p, true);
    if (!slot)
    {
        if (report && g_exec) perr("dangling pointer %s\n", p.name.c_str());
        return false;
    }
    *slot = (slot->tag == Variant::TAG_CHR) ? makeChr(v) : v;
    return true;
}
Variant elemCopyKey(Variant *slot, const Variant &key, const std::string &name, bool quiet = false);

// 按同样的规则写回
bool elemWriteKey(Variant *slot, const Variant &key, Variant val);

// for / foreach 用的小工具
// 按声明的类型把值转一下（没写类型就原样保留）
Variant typedByDecl(TokenType t, Variant v)
{
    if (t == TOK_INT)   return asIntSlot(v);
    if (t == TOK_FLOAT) return Variant(toDouble(v));
    if (t == TOK_STR)   return Variant(toStr(v));
    if (t == TOK_CHR)   return makeChr(v);
    if (t == TOK_DICT)  return (v.tag == Variant::TAG_DICT) ? v : Variant::makeDict(DictT{});
    if (t == TOK_PTR)   return (v.tag == Variant::TAG_PTR) ? v : Variant::makeNullPtr();
    if (t == TOK_VOID)  return Variant::makeNull();
    return v;
}

// 按声明的类型转换实参 / 返回值；nullable（int? x）时 null 原样穿过，不当成 0
// asBool：声明写的是 bool（retTypeName == "bool"）时，按真值转成 true/false 而不是 1/0
Variant convByDecl(TokenType t, Variant v, bool nullable, bool asBool = false)
{
    if (nullable && v.tag == Variant::TAG_NULL) return v;
    if (asBool && t == TOK_INT) return Variant::makeBool(isTruthy(v));
    return typedByDecl(t, v);
}

// ---------- 字符（chr）相关 ----------
// chr 存的是「一个字符」的 UTF-8 串：'a' 是 1 字节，'中' 是 3 字节。
// 取第 i 个字符：单字节和多字节都返回 chr
Variant utf8AtVariant(const std::string &s, long long i)
{
    size_t pos = utf8Offset(s, i);
    if (pos == (size_t)-1) return Variant(0LL);
    return Variant::makeChar(s.substr(pos, utf8CharLen((unsigned char)s[pos])));
}

// 把第 i 个字符替换成 repl（repl 只取第一个字符）
bool utf8Set(std::string &s, long long i, const std::string &repl)
{
    size_t pos = utf8Offset(s, i);
    if (pos == (size_t)-1) return false;
    s.replace(pos, utf8CharLen((unsigned char)s[pos]), repl);
    return true;
}

// 把值当成一个字符（字符串）用：写字符串元素时用
std::string toCharString(Variant v)
{
    if (v.tag == Variant::TAG_CHR) return std::get<std::string>(v.data);
    if (v.tag == Variant::TAG_STR)
    {
        const std::string &s = std::get<std::string>(v.data);
        if (s.empty()) return std::string();
        return s.substr(0, utf8CharLen((unsigned char)s[0]));
    }
    return utf8Encode(toInt(v));
}

// 把一段 token 当表达式求值（默认参数、f-string 之类的「延迟求值」用）
Variant evalTokenExpr(const std::vector<Token> &toks, bool &ok);

// 按参数表建一帧：默认值 / 可变参数打包 / lambda 捕获的变量垫在后面（参数优先）
// given 非空时表示「哪些实参真的给了」（命名实参允许中间空着，走默认值）
std::vector<Var> buildFrame(const FuncDef &def, const std::vector<Variant> &args,
                            const std::vector<char> *given = nullptr)
{
    std::vector<Var> fr;
    size_t fixedNp = def.varargs ? (def.params.size() ? def.params.size() - 1 : 0) : def.params.size();
    auto hasArg = [&](size_t k) {
        if (given) return k < given->size() && (*given)[k];
        return k < args.size();
    };
    for (size_t k = 0; k < fixedNp; k++)
    {
        Variant av(0LL);
        if (hasArg(k)) av = args[k];
        else if (k < def.hasDefault.size() && def.hasDefault[k])
        {
            // 默认值在「已经填好前面参数」的帧里现场算，所以能写 int b = a * 2
            if (k < def.defaultToks.size() && !def.defaultToks[k].empty())
            {
                frames.push_back(fr);
                frameLevel.push_back(false);
                bool ok = false;
                av = evalTokenExpr(def.defaultToks[k], ok);
                frames.pop_back();
                frameLevel.pop_back();
            }
            else av = def.defaults[k];
        }
        bool uniP = (k < def.paramTypeName.size() && def.paramTypeName[k].find('|') != std::string::npos);
        fr.push_back(makeVar(def.params[k].second,
                             uniP ? av : convByDecl(def.params[k].first, av,
                                        k < def.paramNullable.size() && def.paramNullable[k])));
    }
    if (def.varargs && !def.params.empty())
    {
        ArrayT rest;
        for (size_t k = fixedNp; k < args.size(); k++)
        {
            if (given && !(k < given->size() && (*given)[k])) continue;
            rest.push_back(args[k]);
        }
        fr.push_back(makeVar(def.params.back().second, Variant(rest)));
    }
    // 闭包：引用捕获的走盒子（和外层是同一份），其余老路径按值塞进来
    for (auto &kv : def.capBox)
    {
        Var v;
        v.name = kv.first;
        v.box = kv.second;
        fr.push_back(std::move(v));
    }
    for (auto &kv : def.captured)
        if (def.capBox.find(kv.first) == def.capBox.end())
            fr.push_back(makeVar(kv.first, kv.second));
    return fr;
}

// ---------- 下标统一读写（数组 / 字典 / 字符串通吃）----------
Variant elemCopyKey(Variant *slot, const Variant &key, const std::string &name, bool quiet)
{
    if (!slot) return Variant(0LL);
    if (slot->tag == Variant::TAG_ARRAY)
    {
        ArrayT &a = arrOf(*slot);
        long long i = normIdx(toInt(key), (long long)a.size());
        if (i < 0 || i >= (long long)a.size())
        {
            if (g_exec && !quiet) perr("index %lld out of range (size %d)\n", toInt(key), (int)a.size());
            return Variant(0LL);
        }
        return a[i];
    }
    if (slot->tag == Variant::TAG_DICT)
    {
        Variant *p = elemRef(slot, key, false);
        return p ? *p : Variant::makeNull();
    }
    if (slot->tag == Variant::TAG_OBJ)
    {
        Variant *p = elemRef(slot, key, false);
        return p ? *p : Variant::makeNull();
    }
    if (slot->tag == Variant::TAG_STR)
    {
        std::string &s = std::get<std::string>(slot->data);
        long long i = normIdx(toInt(key), (long long)utf8Len(s));
        if (i < 0 || i >= (long long)utf8Len(s))
        {
            if (g_exec && !quiet) perr("index %lld out of range (size %d)\n", toInt(key), utf8Len(s));
            return Variant(0LL);
        }
        return utf8AtVariant(s, i);
    }
    if (g_exec) perr("%s is not indexable\n", name.c_str());
    return Variant(0LL);
}

bool elemWriteKey(Variant *slot, const Variant &key, Variant val)
{
    if (!slot) return false;
    if (slot->tag == Variant::TAG_ARRAY)
    {
        ArrayT &a = arrOf(*slot);
        long long n0 = (long long)a.size();
        long long i = toInt(key);
        if (i < 0) i = normIdx(i, n0);
        // a[len] = v 当作压入：按行构造二维表、DP 表全靠它，否则得先 push 占位
        if (i == n0) { a.push_back(std::move(val)); return true; }
        if (i < 0 || i > n0) return false;
        a[i] = std::move(val);
        return true;
    }
    if (slot->tag == Variant::TAG_DICT)
    {
        dictOf(*slot)[toStr(key)] = std::move(val);
        return true;
    }
    if (slot->tag == Variant::TAG_OBJ)
    {
        std::get<ObjT>(slot->data).fields[toStr(key)] = std::move(val);
        return true;
    }
    if (slot->tag == Variant::TAG_STR)
        return utf8Set(std::get<std::string>(slot->data), normIdx(toInt(key), (long long)utf8Len(std::get<std::string>(slot->data))), toCharString(val));
    return false;
}

// 把任意值当成一个字符：数字 -> 码点，字符串 -> 首字符，chr -> 原样
Variant makeChr(Variant v)
{
    if (v.tag == Variant::TAG_CHR) return v;
    if (v.tag == Variant::TAG_ARRAY)
    {
        if (g_exec) perr("cannot convert array to chr\n");
        return Variant::makeChar(std::string(1, '\0'));
    }
    if (v.tag == Variant::TAG_STR)
        return Variant::makeChar(toCharString(v));
    return Variant::makeChar(utf8Encode(toInt(v)));
}

// ---------- 字符串 / 通用内建 ----------
bool isBuiltinName(const std::string &n)
{
    return n == "len" || n == "substr" || n == "upper" || n == "lower" ||
           n == "split" || n == "join" || n == "find" || n == "trim" || n == "replace" ||
           n == "writeFile" || n == "appendFile" || n == "readText" || n == "import" ||
           n == "exit" || n == "type" || n == "typeof" || n == "format" ||
           n == "getenv" || n == "readDir" || n == "exists" || n == "fileSize" ||
           n == "removeFile" || n == "renameFile" || n == "mkdir" ||
           n == "now" || n == "nowMs" || n == "timeParts" || n == "sleep" ||
           n == "makeTime" || n == "cwd" || n == "isDir" || n == "isFile" || n == "ord" ||
           n == "abs" || n == "min" || n == "max" || n == "pow" || n == "decimal" || n == "dec" || n == "floor" ||
           n == "ceil" || n == "round" || n == "sqrt" || n == "clamp" || n == "assert" || n == "panic" ||
           n == "sin" || n == "cos" || n == "tan" || n == "asin" || n == "acos" || n == "atan" ||
           n == "atan2" || n == "hypot" ||
           n == "ln" || n == "log" || n == "log2" || n == "log10" || n == "exp" || n == "cbrt" ||
           n == "factorial" || n == "fac" || n == "gcd" || n == "lcm" || n == "comb" || n == "binom" ||
           n == "perm" || n == "isPrime" || n == "nextPrime" ||
           n == "limit" ||
           n == "winSupported" || n == "winOpen" || n == "winClose" || n == "winClosed" || n == "winPoll" || n == "winClear" ||
           n == "winRect" || n == "winLine" || n == "winCircle" || n == "winText" || n == "winFlip" ||
           n == "winKey" || n == "winMouseX" || n == "winMouseY" || n == "winMouseDown" || n == "winClick" ||
           n == "winWidth" || n == "winHeight" || n == "winTime" || n == "winFps" || n == "winTitle" ||
           n == "range" || n == "enumerate" || n == "zip" || n == "sorted" || n == "sum" ||
           n == "rand" || n == "randInt" || n == "lastError" || n == "stackTrace" ||
           n == "reMatch" || n == "reFullMatch" || n == "reFind" || n == "reFindAll" ||
           n == "reReplace" || n == "reReplaceFirst" || n == "reSplit" || n == "reGroups" ||
           n == "gc";
}

// str / int / float / chr 在语法里是关键字，但别名解析后要能当函数调，单独列出来
bool isCastName(const std::string &n)
{
    return n == "str" || n == "int" || n == "float" || n == "chr";
}

// 按字符取子串：从 start 开始取 count 个字符（count < 0 表示到结尾）
std::string utf8Substr(const std::string &s, long long start, long long count)
{
    long long n = utf8Len(s);
    if (start < 0) start = 0;
    if (start >= n) return "";
    long long end = (count < 0) ? n : start + count;
    if (end > n) end = n;
    if (end <= start) return "";
    size_t a = utf8Offset(s, start);
    if (a == (size_t)-1) return "";
    size_t b = (end >= n) ? s.size() : utf8Offset(s, end);
    if (b == (size_t)-1) b = s.size();
    return s.substr(a, b - a);
}

bool isBlankChar(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

// a[st:en]：end 不含，负值从尾部算（Python 风格），越界自动夹紧
// 实现放在 Parser 之后（要 utf8Substr）

// switch 的 case 比较：数字之间按数值，字符串之间按文本
// 能按数值比大小的类型；指针 / 字典 / 函数只按文本比，
// 否则指针和 null 都会被 toInt 成 0，`p == null` 就永远成立了
bool isNumericKind(const Variant &v)
{
    return v.tag == Variant::TAG_INT || v.tag == Variant::TAG_FLOAT ||
           v.tag == Variant::TAG_BIG || v.tag == Variant::TAG_DEC ||
           v.tag == Variant::TAG_CHR || v.tag == Variant::TAG_NULL;
}

// 有一边是任意精度整数：走 BigInt 比较
static bool anyBig(const Variant &a, const Variant &b)
{
    return a.tag == Variant::TAG_BIG || b.tag == Variant::TAG_BIG;
}

bool eqVariant(Variant a, Variant b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "==", ov)) return toInt(ov) != 0; }
    // null 只等于 null（空指针也算）：不再和 0 / "" 混为一谈
    bool aNull = (a.tag == Variant::TAG_NULL) ||
                 (a.tag == Variant::TAG_PTR && std::get<PtrT>(a.data).isNull);
    bool bNull = (b.tag == Variant::TAG_NULL) ||
                 (b.tag == Variant::TAG_PTR && std::get<PtrT>(b.data).isNull);
    if (aNull || bNull) return aNull && bNull;
    bool numeric = isNumericKind(a) && isNumericKind(b);
    if (numeric)
    {
        if (a.tag == Variant::TAG_FLOAT || b.tag == Variant::TAG_FLOAT)
            return toDouble(a) == toDouble(b);
        if (isDec(a) || isDec(b))
        {
            BigInt A, B; int S;
            decAlign(a, b, A, B, S);
            return BigInt::cmp(A, B) == 0;
        }
        if (anyBig(a, b)) return BigInt::cmp(toBig(a), toBig(b)) == 0;
        return toInt(a) == toInt(b);
    }
    return toStr(a) == toStr(b);
}

// 排序用的大小比较：数字之间按数值，其余按文本
bool variantLess(const Variant &a, const Variant &b)
{
    { Variant ov(0LL); if (tryOpOverload(a, b, "<", ov)) return toInt(ov) != 0; }
    bool numeric = isNumericKind(a) && isNumericKind(b);
    if (numeric)
    {
        if (a.tag == Variant::TAG_FLOAT || b.tag == Variant::TAG_FLOAT)
            return toDouble(a) < toDouble(b);
        if (isDec(a) || isDec(b))
        {
            BigInt A, B; int S;
            decAlign(a, b, A, B, S);
            return BigInt::cmp(A, B) < 0;
        }
        if (anyBig(a, b)) return BigInt::cmp(toBig(a), toBig(b)) < 0;
        return toInt(a) < toInt(b);
    }
    return toStr(a) < toStr(b);
}

// ---------- 文件读写（脚本里能直接用）----------
// 打包模式：--build 时把脚本 import 的 .esc 库也编进 exe，exe 目录里没有 lib\ 也能跑
static std::string pathBaseName(const std::string &p)
{
    size_t s = p.find_last_of("\\/");
    return (s == std::string::npos) ? p : p.substr(s + 1);
}

// ---------- 字节码（IR）：预编译的 token 流 ----------
// --pack 出来的 exe = 解释器本体 + 尾部追加这份 blob：不装编译器也能出包，跑起来跳过词法分析
// blob 格式 v1："ESCB" + u32 版本 + u32 单位数 + 单位*；单位 = 路径 源码 token 数 token*，字符串一律 u32 长度 + 字节
struct BcUnit
{
    std::string path;             // 编译期的路径
    std::string base;             // 文件名，磁盘上找不到时按它兜底
    std::string src;              // 源码：报错要显示那一行
    std::vector<Token> toks;      // 预编译 token 流（末尾带 TOK_EOF）
};
static std::vector<BcUnit> g_bcUnits;
static std::map<std::string, int> g_bcByBase;
static std::map<std::string, int> g_bcByPath;
static int g_bcMainUnit = -1;     // 主脚本用第几个单位（-1 = 没走字节码）

static void bcPutU8(std::string &b, unsigned v) { b.push_back((char)(v & 0xFFu)); }
static void bcPutU32(std::string &b, unsigned v)
{
    for (int i = 0; i < 4; i++) b.push_back((char)((v >> (i * 8)) & 0xFFu));
}
static void bcPutU64(std::string &b, unsigned long long v)
{
    for (int i = 0; i < 8; i++) b.push_back((char)((v >> (i * 8)) & 0xFFull));
}
static void bcPutStr(std::string &b, const std::string &s)
{
    bcPutU32(b, (unsigned)s.size());
    b += s;
}

struct BcReader
{
    const std::string &b;
    size_t p;
    bool ok;
    explicit BcReader(const std::string &s) : b(s), p(0), ok(true) {}
    unsigned u8()
    {
        if (p + 1 > b.size()) { ok = false; return 0; }
        return (unsigned)(unsigned char)b[p++];
    }
    unsigned u32()
    {
        if (p + 4 > b.size()) { ok = false; return 0; }
        unsigned v = 0;
        for (int i = 0; i < 4; i++) v |= ((unsigned)(unsigned char)b[p + i]) << (i * 8);
        p += 4;
        return v;
    }
    unsigned long long u64()
    {
        if (p + 8 > b.size()) { ok = false; return 0; }
        unsigned long long v = 0;
        for (int i = 0; i < 8; i++) v |= ((unsigned long long)(unsigned char)b[p + i]) << (i * 8);
        p += 8;
        return v;
    }
    std::string str()
    {
        unsigned n = u32();
        if (!ok || p + n > b.size()) { ok = false; return std::string(); }
        std::string r = b.substr(p, n);
        p += n;
        return r;
    }
};

static std::string bcSerialize()
{
    std::string out;
    out += "ESCB";
    bcPutU32(out, 1);
    bcPutU32(out, (unsigned)g_bcUnits.size());
    for (size_t i = 0; i < g_bcUnits.size(); i++)
    {
        BcUnit &u = g_bcUnits[i];
        bcPutStr(out, u.path);
        bcPutStr(out, u.src);
        bcPutU32(out, (unsigned)u.toks.size());
        for (size_t k = 0; k < u.toks.size(); k++)
        {
            const Token &t = u.toks[k];
            bcPutU8(out, (unsigned)t.type);
            unsigned fl = 0;
            if (t.hasInt) fl |= 1u;
            if (t.isFloatLit) fl |= 2u;
            bcPutU8(out, fl);
            bcPutU32(out, (unsigned)t.line);
            bcPutU32(out, (unsigned)t.col);
            unsigned long long bits = 0;
            std::memcpy(&bits, &t.numberVal, sizeof(double));   // 存位模式，别走文本
            bcPutU64(out, bits);
            bcPutU64(out, (unsigned long long)t.intVal);
            bcPutStr(out, t.strVal);
        }
    }
    return out;
}

static bool bcDeserialize(const std::string &blob)
{
    if (blob.size() < 12 || blob.compare(0, 4, "ESCB") != 0) return false;
    BcReader r(blob);
    r.p = 4;
    if (r.u32() != 1) return false;
    unsigned n = r.u32();
    if (!r.ok || n == 0 || n > 100000) return false;
    g_bcUnits.clear();
    g_bcByBase.clear();
    g_bcByPath.clear();
    for (unsigned i = 0; i < n && r.ok; i++)
    {
        BcUnit u;
        u.path = r.str();
        u.src = r.str();
        unsigned tc = r.u32();
        if (!r.ok || tc > 20000000u) return false;
        u.base = pathBaseName(u.path);
        u.toks.reserve(tc);
        for (unsigned k = 0; k < tc; k++)
        {
            Token t;
            t.type = (TokenType)r.u8();
            unsigned fl = r.u8();
            t.hasInt = (fl & 1u) != 0;
            t.isFloatLit = (fl & 2u) != 0;
            t.line = (int)r.u32();
            t.col = (int)r.u32();
            unsigned long long bits = r.u64();
            std::memcpy(&t.numberVal, &bits, sizeof(double));
            t.intVal = (long long)r.u64();
            t.strVal = r.str();
            t.srcId = 0;
            if (!r.ok) return false;
            u.toks.push_back(t);
        }
        g_bcUnits.push_back(u);
    }
    if (!r.ok) return false;
    for (size_t i = 0; i < g_bcUnits.size(); i++)
        if (!g_bcUnits[i].base.empty() && !g_bcByBase.count(g_bcUnits[i].base))
            g_bcByBase[g_bcUnits[i].base] = (int)i;
    return !g_bcUnits.empty();
}

// token 里的 srcId 要跟着这次运行重新绑（跨进程的编号没意义）
static void bcBindSrcId(int unitIdx, int srcId)
{
    if (unitIdx < 0 || unitIdx >= (int)g_bcUnits.size()) return;
    for (size_t i = 0; i < g_bcUnits[unitIdx].toks.size(); i++)
        g_bcUnits[unitIdx].toks[i].srcId = srcId;
}

// 按文件名找单位；skipMain = 不要把主脚本当成被 import 的库
static int findBcUnitByBase(const std::string &base, bool skipMain)
{
    std::map<std::string, int>::iterator it = g_bcByBase.find(base);
    if (it == g_bcByBase.end()) return -1;
    if (skipMain && it->second == 0) return -1;
    return it->second;
}
#ifdef ESC_EMBED_LIBS
extern const char *g_embedLibs[][2];

static bool findEmbeddedLib(const std::string &path, std::string &out)
{
    std::string base = pathBaseName(path);
    for (int i = 0; g_embedLibs[i][0] != nullptr; i++)
        if (base == std::string(g_embedLibs[i][0]))
        {
            out = std::string(g_embedLibs[i][1]);
            return true;
        }
    return false;
}
#endif

bool loadSourceFile(const std::string &path, std::string &out)
{
    std::ifstream f(ioPath(path));
    if (!f.is_open())
    {
        // 磁盘上没有：先看字节码里有没有这个文件（--pack 出来的 exe 靠这个跑 import）
        {
            int bu = findBcUnitByBase(pathBaseName(path), true);
            if (bu >= 0) { out = g_bcUnits[bu].src; return true; }
        }
#ifdef ESC_EMBED_LIBS
        // 磁盘上没有这个 .esc，就用编进 exe 的那份
        if (path.size() > 4 && path.compare(path.size() - 4, 4, ".esc") == 0 &&
            findEmbeddedLib(path, out))
            return true;
#endif
        return false;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    if (out.size() >= 3 && (unsigned char)out[0] == 0xEF &&
        (unsigned char)out[1] == 0xBB && (unsigned char)out[2] == 0xBF)
        out.erase(0, 3);
    return true;
}

bool saveTextFile(const std::string &path, const std::string &text, bool append)
{
    std::ofstream f(ioPath(path), append ? (std::ios::out | std::ios::app) : std::ios::out);
    if (!f.is_open()) return false;
    f << text;
    f.close();
    return true;
}

// 在「当前作用域」里跑一个文件（import / include 用），定义在 Parser 之后
void runFileInCurrentScope(const std::string &path);
// import "x.esc" as ns：把模块的变量/函数收进一个字典，不污染当前作用域
void importAsNamespace(const std::string &path, const std::string &alias, bool injectScope = false);
std::string dirOfPath(const std::string &p);
bool isAbsPath(const std::string &p);
bool resolveImportPath(const std::string &path, std::string &src, std::string &real);
static std::string moduleBaseName(const std::string &path);
extern int g_importDepth;
extern std::string g_scriptDir;

// format("%d-%s", 5, "x")：%d/%i/%s/%f/%x/%X/%o/%c/%%，
// 支持宽度和精度：%5.2f、%-8s、%05d、%.3s
Variant fmtArgs(std::vector<Variant> &args)
{
    if (args.empty()) return Variant(std::string(""));
    std::string f = toStr(args[0]);
    std::string out;
    size_t ai = 1;                       // 从第二个参数开始取
    size_t seq = 0;                      // {} 顺序占位符用到第几个
    for (size_t i = 0; i < f.size(); i++)
    {
        // {} / {0} / {{ / }} 风格的占位符
        if (f[i] == '{')
        {
            if (i + 1 < f.size() && f[i + 1] == '{') { out += '{'; i++; continue; }
            size_t j = i + 1;
            std::string num;
            while (j < f.size() && isdigit((unsigned char)f[j])) num += f[j++];
            if (j < f.size() && f[j] == '}')
            {
                size_t k = num.empty() ? seq++ : (size_t)atoi(num.c_str());
                out += (k + 1 < args.size()) ? toStr(args[k + 1]) : std::string("{}");
                i = j;
                continue;
            }
            out += '{';
            continue;
        }
        if (f[i] == '}')
        {
            if (i + 1 < f.size() && f[i + 1] == '}') { out += '}'; i++; continue; }
            out += '}';
            continue;
        }
        if (f[i] != '%') { out += f[i]; continue; }
        if (i + 1 >= f.size()) { out += '%'; break; }
        if (f[i + 1] == '%') { out += '%'; i++; continue; }

        size_t j = i + 1;
        std::string flags;
        while (j < f.size() && (f[j] == '-' || f[j] == '0' || f[j] == '+' || f[j] == ' '))
        { flags += f[j]; j++; }
        std::string widthStr, precStr;
        while (j < f.size() && isdigit((unsigned char)f[j])) widthStr += f[j++];
        bool hasPrec = false;
        if (j < f.size() && f[j] == '.')
        {
            hasPrec = true;
            j++;
            while (j < f.size() && isdigit((unsigned char)f[j])) precStr += f[j++];
        }
        if (j >= f.size()) { out += f.substr(i); break; }

        char conv = f[j];
        Variant a = (ai < args.size()) ? args[ai] : Variant(0LL);
        if (ai < args.size()) ai++;

        std::string piece;
        char buf[512];
        // 超出 long long 的 int 是 BigInt，不能过 toInt（那条路会回绕：2^64 直接变 0）
        const BigInt *big = (a.tag == Variant::TAG_BIG)
            ? std::get<std::shared_ptr<BigInt>>(a.data).get() : nullptr;
        switch (conv)
        {
        case 'd': case 'i':
            if (big) { piece = big->str(); break; }
            snprintf(buf, sizeof(buf), "%lld", (long long)toInt(a)); piece = buf; break;
        case 'u':
            if (big) { piece = big->str(); break; }
            snprintf(buf, sizeof(buf), "%llu", (unsigned long long)(long long)toInt(a)); piece = buf; break;
        case 'x':
            if (big) { piece = bigToBase(*big, 16, false); break; }
            snprintf(buf, sizeof(buf), "%llx", (long long)toInt(a)); piece = buf; break;
        case 'X':
            if (big) { piece = bigToBase(*big, 16, true); break; }
            snprintf(buf, sizeof(buf), "%llX", (long long)toInt(a)); piece = buf; break;
        case 'o':
            if (big) { piece = bigToBase(*big, 8, false); break; }
            snprintf(buf, sizeof(buf), "%llo", (long long)toInt(a)); piece = buf; break;
        case 'f':
        {
            std::string pf = "%." + (hasPrec ? precStr : std::string("6")) + "f";
            snprintf(buf, sizeof(buf), pf.c_str(), toDouble(a));
            piece = buf;
            break;
        }
        case 's': piece = toStr(a); break;
        case 'c': piece = std::string(1, (char)toInt(a)); break;
        default: piece = std::string(1, conv); break;
        }

        if (conv == 's' && hasPrec && !precStr.empty())
        {
            size_t lim = (size_t)atoi(precStr.c_str());
            if (piece.size() > lim) piece = piece.substr(0, lim);
        }
        int w = widthStr.empty() ? 0 : atoi(widthStr.c_str());
        if (w > (int)piece.size())
        {
            bool left = flags.find('-') != std::string::npos;
            std::string pad((size_t)(w - piece.size()),
                            (flags.find('0') != std::string::npos && !left) ? '0' : ' ');
            piece = left ? piece + pad : pad + piece;
        }
        out += piece;
        i = j;
    }
    return Variant(out);
}

// ================= 图形窗口（Win32 GDI）=================
// lib/window.esc / lib/game.esc 的底座：开一个固定尺寸窗口，直接在内存位图上画，
// 每帧 BitBlt 到窗口。脚本侧 API 都在 callBuiltin 里以 win* 暴露。
#ifdef ESC_WIN_GUI
namespace escgui
{
HWND hwnd = nullptr;
HDC memDC = nullptr;
HBITMAP memBmp = nullptr, oldBmp = nullptr;
int gw = 800, gh = 600;
bool closedFlag = false;
bool opened = false;
unsigned char keys[256] = {0};
int mouseX = 0, mouseY = 0;
bool mouseDown = false;
bool clickPending = false;
double t0 = 0.0;
int frameCount = 0;
long long fpsStamp = 0;
double fpsVal = 0.0;
std::map<int, HFONT> fontCache;

LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_CLOSE:
        closedFlag = true;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        closedFlag = true;
        return 0;
    case WM_KEYDOWN:
        if (wp < 256) keys[wp] = 1;
        return 0;
    case WM_KEYUP:
        if (wp < 256) keys[wp] = 0;
        return 0;
    case WM_MOUSEMOVE:
        mouseX = (int)(short)LOWORD(lp);
        mouseY = (int)(short)HIWORD(lp);
        return 0;
    case WM_LBUTTONDOWN:
        mouseDown = true;
        clickPending = true;
        return 0;
    case WM_LBUTTONUP:
        mouseDown = false;
        return 0;
    case WM_ERASEBKGND:
        return 1;   // 自己画整屏，系统别插手（不然闪）
    }
    return DefWindowProc(h, msg, wp, lp);
}

static std::wstring wide(const std::string &s)
{
    if (s.empty()) return std::wstring();
    int n = (int)s.size() + 1;
    std::vector<wchar_t> buf((size_t)n * 2 + 8);
    int got = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), buf.data(), (int)buf.size());
    if (got <= 0) return std::wstring();
    return std::wstring(buf.data(), (size_t)got);
}

static HFONT fontOf(int size)
{
    if (size < 4) size = 4;
    if (size > 200) size = 200;
    auto it = fontCache.find(size);
    if (it != fontCache.end()) return it->second;
    HFONT f = CreateFontW(-size, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                          DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");
    fontCache[size] = f;
    return f;
}

static COLORREF col(int rgb)
{
    int r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    return RGB(r, g, b);
}

bool open(const std::string &title, int w, int h)
{
    if (opened) return true;
    if (w < 64) w = 64;
    if (h < 64) h = 64;
    if (w > 4096) w = 4096;
    if (h > 4096) h = 4096;
    gw = w;
    gh = h;
    closedFlag = false;
    HINSTANCE inst = GetModuleHandleA(nullptr);

    static bool clsDone = false;
    if (!clsDone)
    {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
        wc.lpfnWndProc = wndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        wc.lpszClassName = L"EscWindowClass";
        if (!RegisterClassExW(&wc)) return false;
        clsDone = true;
    }

    RECT rc;
    rc.left = 0;
    rc.top = 0;
    rc.right = w;
    rc.bottom = h;
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX), FALSE);

    std::wstring wt = wide(title.empty() ? "EasyScript" : title);
    hwnd = CreateWindowExW(0, L"EscWindowClass", wt.c_str(),
                           WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX) & ~WS_MAXIMIZEBOX,
                           CW_USEDEFAULT, CW_USEDEFAULT,
                           rc.right - rc.left, rc.bottom - rc.top,
                           nullptr, nullptr, inst, nullptr);
    if (!hwnd) return false;
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    HDC wdc = GetDC(hwnd);
    memDC = CreateCompatibleDC(wdc);
    memBmp = CreateCompatibleBitmap(wdc, w, h);
    oldBmp = (HBITMAP)SelectObject(memDC, memBmp);
    ReleaseDC(hwnd, wdc);
    SetBkMode(memDC, TRANSPARENT);
    opened = true;
    t0 = (double)GetTickCount64() / 1000.0;
    fpsStamp = GetTickCount64();
    frameCount = 0;
    fpsVal = 0.0;
    return true;
}

void close()
{
    if (!opened) return;
    for (auto &kv : fontCache) DeleteObject(kv.second);
    fontCache.clear();
    if (memDC && oldBmp) SelectObject(memDC, oldBmp);
    if (memBmp) DeleteObject(memBmp);
    if (memDC) DeleteDC(memDC);
    memBmp = nullptr;
    memDC = nullptr;
    oldBmp = nullptr;
    if (hwnd) DestroyWindow(hwnd);
    hwnd = nullptr;
    opened = false;
    closedFlag = true;
}

// 抽消息：每帧调一次，窗口事件才会往下走
bool poll()
{
    if (!opened) return false;
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
    {
        if (m.message == WM_QUIT) { closedFlag = true; break; }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return !closedFlag;
}

void clear(int rgb)
{
    if (!memDC) return;
    HBRUSH br = CreateSolidBrush(col(rgb));
    RECT r;
    r.left = 0;
    r.top = 0;
    r.right = gw;
    r.bottom = gh;
    FillRect(memDC, &r, br);
    DeleteObject(br);
}

void rect(int x, int y, int w, int h, int rgb)
{
    if (!memDC) return;
    HBRUSH br = CreateSolidBrush(col(rgb));
    RECT r;
    r.left = x;
    r.top = y;
    r.right = x + w;
    r.bottom = y + h;
    FillRect(memDC, &r, br);
    DeleteObject(br);
}

void line(int x1, int y1, int x2, int y2, int rgb, int thick)
{
    if (!memDC) return;
    if (thick < 1) thick = 1;
    HPEN pen = CreatePen(PS_SOLID, thick, col(rgb));
    HPEN old = (HPEN)SelectObject(memDC, pen);
    MoveToEx(memDC, x1, y1, nullptr);
    LineTo(memDC, x2, y2);
    SelectObject(memDC, old);
    DeleteObject(pen);
}

void circle(int cx, int cy, int r, int rgb)
{
    if (!memDC) return;
    if (r < 1) r = 1;
    HBRUSH br = CreateSolidBrush(col(rgb));
    HBRUSH old = (HBRUSH)SelectObject(memDC, br);
    HPEN pen = CreatePen(PS_NULL, 0, col(rgb));
    HPEN oldp = (HPEN)SelectObject(memDC, pen);
    Ellipse(memDC, cx - r, cy - r, cx + r, cy + r);
    SelectObject(memDC, oldp);
    SelectObject(memDC, old);
    DeleteObject(pen);
    DeleteObject(br);
}

void text(int x, int y, const std::string &s, int rgb, int size)
{
    if (!memDC) return;
    HFONT f = fontOf(size);
    HFONT old = (HFONT)SelectObject(memDC, f);
    SetTextColor(memDC, col(rgb));
    std::wstring ws = wide(s);
    TextOutW(memDC, x, y, ws.c_str(), (int)ws.size());
    SelectObject(memDC, old);
}

void flip()
{
    if (!opened || !memDC) return;
    HDC wdc = GetDC(hwnd);
    BitBlt(wdc, 0, 0, gw, gh, memDC, 0, 0, SRCCOPY);
    ReleaseDC(hwnd, wdc);
    frameCount++;
    long long now = GetTickCount64();
    if (now - fpsStamp >= 500)
    {
        fpsVal = (double)frameCount * 1000.0 / (double)(now - fpsStamp);
        fpsStamp = now;
        frameCount = 0;
    }
}

int key(int vk)
{
    if (vk < 0 || vk > 255) return 0;
    return keys[vk] ? 1 : 0;
}

double timeSec()
{
    return (double)GetTickCount64() / 1000.0 - t0;
}
}   // namespace escgui
#endif

// ---------- 数论内建：走 BigInt，结果是精确整数 ----------
static BigInt biAbs(const BigInt &a)
{
    BigInt r = a;
    if (r.sign < 0) r.sign = 1;
    return r;
}

static BigInt biGcd(BigInt a, BigInt b)
{
    a = biAbs(a);
    b = biAbs(b);
    while (b.sign != 0)
    {
        BigInt rem;
        BigInt::divMod(a, b, rem);
        a = b;
        b = biAbs(rem);
    }
    return a;
}

static unsigned long long mulMod64(unsigned long long a, unsigned long long b, unsigned long long m)
{
    return (unsigned long long)((__uint128_t)a * b % m);
}

static unsigned long long powMod64(unsigned long long a, unsigned long long e, unsigned long long m)
{
    unsigned long long r = 1 % m;
    a %= m;
    while (e)
    {
        if (e & 1) r = mulMod64(r, a, m);
        a = mulMod64(a, a, m);
        e >>= 1;
    }
    return r;
}

// 64 位以内确定性 Miller-Rabin（这组基对 < 2^64 的数没有反例）
static bool isPrime64(unsigned long long n)
{
    if (n < 2) return false;
    static const unsigned long long smallPrimes[] = {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};
    for (int i = 0; i < 12; i++)
    {
        if (n == smallPrimes[i]) return true;
        if (n % smallPrimes[i] == 0) return false;
    }
    unsigned long long d = n - 1;
    int s = 0;
    while ((d & 1) == 0) { d >>= 1; s++; }
    static const unsigned long long bases[] = {2, 325, 9375, 28178, 450775, 9780504, 1795265022};
    for (int i = 0; i < 7; i++)
    {
        unsigned long long a = bases[i] % n;
        if (a == 0) continue;
        unsigned long long x = powMod64(a, d, n);
        if (x == 1 || x == n - 1) continue;
        bool ok = false;
        for (int j = 1; j < s; j++)
        {
            x = mulMod64(x, x, n);
            if (x == n - 1) { ok = true; break; }
            if (x == 1) break;
        }
        if (!ok) return false;
    }
    return true;
}

static const long long kBigMathLimit = 20000;
Variant callBuiltin(const std::string &fn, std::vector<Variant> &args)
{
    // win* 是动作类内置：顶层裸调用时不要把返回值回显出来（否则游戏循环每帧刷 0）
    if (fn.rfind("win", 0) == 0) g_voidCall = true;
    // 预扫 / 回滚录制 / 短路求值（g_exec=false）阶段绝不能真去开窗、画图
    if (fn.rfind("win", 0) == 0 && !g_exec) return Variant(0LL);
    if (fn.rfind("win", 0) == 0 && g_trial) return Variant(0LL);   // 试跑：别弹窗、别画图
    if (fn == "format") return fmtArgs(args);

    // 类型转换也能被别名调到（str/int/float/chr 在语法里是关键字，这里补一份同名实现）
    if (fn == "str" || fn == "int" || fn == "float" || fn == "chr")
    {
        Variant a = args.empty() ? Variant(0LL) : args[0];
        if (fn == "str")   return Variant(toStr(a));
        if (fn == "int")   return asIntSlot(a);
        if (fn == "float") return Variant(toDouble(a));
        return makeChr(a);
    }

    // ---------- 环境 / 目录 / 时间 ----------
    if (fn == "getenv")
    {
        if (args.empty()) return Variant(std::string(""));
        std::string name = toStr(args[0]);
        const char *v = std::getenv(ioPath(name).c_str());   // 环境变量名可能含中文
        if (!v) return (args.size() >= 2) ? args[1] : Variant(std::string(""));
        return Variant(ansiToUtf8(std::string(v)));          // 值是 ANSI，转成 UTF-8 才不乱码
    }
    if (fn == "readDir")
    {
        ArrayT out;
        if (args.empty()) return Variant(out);
        std::string p = toStr(args[0]);
        DIR *d = opendir(ioPath(p).c_str());
        if (!d)
        {
            if (g_exec) perr("cannot open dir %s\n", p.c_str());
            return Variant(out);
        }
        struct dirent *e;
        while ((e = readdir(d)))
        {
            std::string n = ansiToUtf8(e->d_name);   // 目录项名是 ANSI，转成 UTF-8 再交给脚本
            if (n == "." || n == "..") continue;
            out.push_back(Variant(n));
        }
        closedir(d);
        return Variant(out);
    }
    if (fn == "exists")
    {
        if (args.empty()) return Variant(0LL);
        struct stat st;
        return Variant::makeBool(stat(ioPath(toStr(args[0])).c_str(), &st) == 0);
    }
    if (fn == "fileSize")
    {
        if (args.empty()) return Variant(-1LL);
        struct stat st;
        if (stat(ioPath(toStr(args[0])).c_str(), &st) != 0) return Variant(-1LL);
        return Variant((long long)st.st_size);
    }
    if (fn == "removeFile")
    {
        if (args.empty()) return Variant(0LL);
        std::string p;
        if (!filePathArg(args, 0, "removeFile", p)) return Variant::makeBool(false);
        if (g_trial) return Variant::makeBool(true);   // 试跑：别真删
        return Variant::makeBool(std::remove(ioPath(p).c_str()) == 0);
    }
    if (fn == "renameFile")
    {
        if (args.size() < 2) return Variant(0LL);
        std::string from, to;
        if (!filePathArg(args, 0, "renameFile", from)) return Variant::makeBool(false);
        if (!filePathArg(args, 1, "renameFile", to)) return Variant::makeBool(false);
        if (g_trial) return Variant::makeBool(true);   // 试跑：别真改名
        return Variant::makeBool(std::rename(ioPath(from).c_str(), ioPath(to).c_str()) == 0);
    }
    if (fn == "mkdir")
    {
        if (args.empty()) return Variant(0LL);
        std::string p;
        if (!filePathArg(args, 0, "mkdir", p)) return Variant::makeBool(false);
        if (g_trial) return Variant::makeBool(true);   // 试跑：别真建目录
#ifdef _WIN32
        return Variant::makeBool(escMkdir(ioPath(p).c_str()) == 0);
#else
        return Variant::makeBool(mkdir(p.c_str(), 0755) == 0);
#endif
    }
    if (fn == "now" || fn == "nowMs")
    {
        // 毫秒时间戳（两者等价，nowMs 是旧名字）。原来 now() 只到秒，做计时不够用。
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::system_clock::now().time_since_epoch())
                      .count();
        return Variant((long long)ms);
    }
    if (fn == "timeParts")
    {
        // timeParts([ts]) → {年, 月, 日, 时, 分, 秒, 星期}（本地时区，星期 0=周日）
        // ts 可以是毫秒（新）也可以是秒（旧脚本），靠量级区分：1e11 秒已经是公元 5138 年
        long long ts = args.empty()
                           ? (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::system_clock::now().time_since_epoch())
                                 .count()
                           : (long long)toInt(args[0]);
        if (ts > 100000000000LL || ts < -100000000000LL) ts /= 1000;
        time_t t = (time_t)ts;
        struct tm *lt = localtime(&t);
        ArrayT out;
        if (lt)
        {
            out.push_back(Variant((long long)(lt->tm_year + 1900)));
            out.push_back(Variant((long long)(lt->tm_mon + 1)));
            out.push_back(Variant((long long)lt->tm_mday));
            out.push_back(Variant((long long)lt->tm_hour));
            out.push_back(Variant((long long)lt->tm_min));
            out.push_back(Variant((long long)lt->tm_sec));
            out.push_back(Variant((long long)lt->tm_wday));
        }
        return Variant(out);
    }
    if (fn == "sleep")
    {
        if (!args.empty())
        {
            g_voidCall = true;
            if (!g_exec) return Variant(0LL);   // 预扫阶段别真睡
            if (g_trial) return Variant(0LL);   // 试跑时也不真睡，否则三秒预算全耗在这
            double s = toDouble(args[0]);
            if (s > 0) std::this_thread::sleep_for(std::chrono::duration<double>(s));
        }
        return Variant(0LL);
    }
    if (fn == "makeTime")
    {
        // makeTime(年, 月, 日 [, 时, 分, 秒]) → 本地时区的毫秒时间戳（和 now() 同一单位）
        if (args.size() < 3) return Variant(0LL);
        struct tm t;
        memset(&t, 0, sizeof(t));
        t.tm_year = (int)toInt(args[0]) - 1900;
        t.tm_mon = (int)toInt(args[1]) - 1;
        t.tm_mday = (int)toInt(args[2]);
        t.tm_hour = args.size() > 3 ? (int)toInt(args[3]) : 0;
        t.tm_min = args.size() > 4 ? (int)toInt(args[4]) : 0;
        t.tm_sec = args.size() > 5 ? (int)toInt(args[5]) : 0;
        t.tm_isdst = -1;
        time_t ts = mktime(&t);
        return Variant((long long)ts * 1000);
    }
    if (fn == "cwd")
    {
        char buf[4096];
#ifdef _WIN32
        if (_getcwd(buf, sizeof(buf) - 1)) return Variant(ansiToUtf8(std::string(buf)));
#else
        if (getcwd(buf, sizeof(buf) - 1)) return Variant(std::string(buf));
#endif
        return Variant(std::string(""));
    }
    if (fn == "isDir" || fn == "isFile")
    {
        struct stat st;
        if (args.empty() || stat(ioPath(toStr(args[0])).c_str(), &st) != 0) return Variant(0LL);
        if (fn == "isDir") return Variant::makeBool(S_ISDIR(st.st_mode));
        return Variant::makeBool(S_ISREG(st.st_mode));
    }
    if (fn == "ord")
    {
        if (args.empty()) return Variant(0LL);
        std::string s = toStr(args[0]);
        if (s.empty()) return Variant(0LL);
        unsigned char c0 = (unsigned char)s[0];
        long long cp = c0;
        if ((c0 & 0xE0) == 0xC0 && s.size() >= 2)
            cp = (long long)(c0 & 0x1F) * 64 + ((unsigned char)s[1] & 0x3F);
        else if ((c0 & 0xF0) == 0xE0 && s.size() >= 3)
            cp = (long long)(c0 & 0x0F) * 4096 + (long long)((unsigned char)s[1] & 0x3F) * 64 + ((unsigned char)s[2] & 0x3F);
        else if ((c0 & 0xF8) == 0xF0 && s.size() >= 4)
            cp = (long long)(c0 & 0x07) * 262144 + (long long)((unsigned char)s[1] & 0x3F) * 4096 +
                 (long long)((unsigned char)s[2] & 0x3F) * 64 + ((unsigned char)s[3] & 0x3F);
        return Variant(cp);
    }
    // exit(0)：直接结束程序，返回码给系统；在 try 块里则变成异常，catch 能接住
    if (fn == "exit")
    {
        int code = args.empty() ? 0 : (int)toInt(args[0]);
        if (!g_exec) return Variant(0LL);   // 录制 / 重扫块尾：只吃语法，别真退
        if (g_trial) return Variant(0LL);   // 试跑时 exit 不该真的把诊断结果一起带走
        std::cout.flush();
        if (g_tryDepth > 0 && g_throwErrors)
        {
            EvalError ex;
            ex.msg = "exit(" + std::to_string(code) + ")";
            ex.fromExit = true;
            ex.exitCode = code;
            ex.stack = stackText();
            ex.line = g_errLine;
            throw ex;
        }
        throw ExitSignal{code};
    }
    // ---------- 数学 / 断言 / 迭代器 ----------
    if (fn == "abs")
    {
        if (args.empty()) return Variant(0LL);
        if (args[0].tag == Variant::TAG_DEC)
        {
            BigInt b = decMant(args[0]);
            if (b.sign < 0) b.sign = 1;
            return makeDec(b, args[0].decScale);
        }
        if (args[0].tag == Variant::TAG_FLOAT) return Variant(std::fabs(toDouble(args[0])));
        if (args[0].tag == Variant::TAG_BIG)
        {
            BigInt b = *std::get<std::shared_ptr<BigInt>>(args[0].data);
            if (b.sign < 0) b.sign = 1;
            return Variant::fromBig(b);
        }
        return Variant((long long)(toInt(args[0]) < 0 ? -toInt(args[0]) : toInt(args[0])));
    }
    if (fn == "min" || fn == "max")
    {
        ArrayT vals;
        if (args.size() == 1 && args[0].tag == Variant::TAG_ARRAY)
            vals = arrOf(args[0]);
        else
            vals = args;
        if (vals.empty()) return Variant::makeNull();
        bool wantMax = (fn == "max");
        Variant best = vals[0];
        for (size_t i = 1; i < vals.size(); i++)
        {
            bool better = wantMax ? variantLess(best, vals[i]) : variantLess(vals[i], best);
            if (better) best = vals[i];
        }
        return best;
    }
    if (fn == "factorial" || fn == "fac")
    {
        BigInt n = toBig(args.empty() ? Variant(0LL) : args[0]);
        if (n.sign < 0)
        {
            if (g_exec) perr("factorial needs a non-negative integer\n");
            return Variant(0LL);
        }
        long long v = 0;
        if (!n.toLL(v) || v > kBigMathLimit)
        {
            if (g_exec) perr("factorial argument is too large (limit %d)\n", (int)kBigMathLimit);
            return Variant(0LL);
        }
        BigInt r = BigInt::fromLL(1);
        for (long long i = 2; i <= v; i++) r = BigInt::mul(r, BigInt::fromLL(i));
        return Variant::fromBig(r);
    }
    if (fn == "gcd" || fn == "lcm")
    {
        if (args.size() < 2) return Variant(0LL);
        BigInt a = toBig(args[0]);
        BigInt b = toBig(args[1]);
        BigInt g = biGcd(a, b);
        if (fn == "gcd") return Variant::fromBig(g);
        if (g.sign == 0) return Variant(0LL);
        BigInt rem;
        BigInt q = BigInt::divMod(BigInt::mul(biAbs(a), biAbs(b)), g, rem);
        return Variant::fromBig(q);
    }
    if (fn == "comb" || fn == "binom" || fn == "perm")
    {
        if (args.size() < 2) return Variant(0LL);
        BigInt nn = toBig(args[0]);
        BigInt kk = toBig(args[1]);
        if (nn.sign < 0 || kk.sign < 0)
        {
            if (g_exec) perr("%s needs non-negative integers\n", fn.c_str());
            return Variant(0LL);
        }
        long long nv = 0, kv = 0;
        if (!nn.toLL(nv) || !kk.toLL(kv) || nv > kBigMathLimit || kv > nv)
        {
            if (nv > kBigMathLimit)
            {
                if (g_exec) perr("%s argument is too large (limit %d)\n", fn.c_str(), (int)kBigMathLimit);
                return Variant(0LL);
            }
            if (!nn.toLL(nv)) return Variant(0LL);
            return Variant(0LL);
        }
        BigInt r = BigInt::fromLL(1);
        if (fn == "perm")
        {
            for (long long i = 0; i < kv; i++) r = BigInt::mul(r, BigInt::fromLL(nv - i));
        }
        else
        {
            if (kv > nv - kv) kv = nv - kv;
            for (long long i = 1; i <= kv; i++)
            {
                r = BigInt::mul(r, BigInt::fromLL(nv - kv + i));
                BigInt rem;
                r = BigInt::divMod(r, BigInt::fromLL(i), rem);
            }
        }
        return Variant::fromBig(r);
    }
    if (fn == "isPrime" || fn == "nextPrime")
    {
        long long v = 0;
        BigInt n = toBig(args.empty() ? Variant(0LL) : args[0]);
        if (!n.toLL(v))
        {
            if (g_exec) perr("%s argument is too large (64-bit limit)\n", fn.c_str());
            return fn == "isPrime" ? Variant::makeBool(false) : Variant(0LL);
        }
        if (fn == "isPrime") return Variant::makeBool(isPrime64((unsigned long long)v));
        if (v < 2) return Variant(2LL);
        unsigned long long x = (unsigned long long)v + 1;
        if (x < 3) x = 3;
        if (x % 2 == 0) x++;
        while (!isPrime64(x)) x += 2;
        if (x > 0x7FFFFFFFFFFFFFFFULL)
        {
            if (g_exec) perr("nextPrime argument is too large (64-bit limit)\n");
            return Variant(0LL);
        }
        return Variant::fromBig(BigInt::fromLL((long long)x));
    }
    if (fn == "decimal" || fn == "dec")
    {
        if (args.empty()) return makeDec(BigInt(), 0);
        return toDecimalValue(args[0]);
    }
    if (fn == "pow")
    {
        if (args.size() < 2) return Variant(0LL);
        return opPow(args[0], args[1]);
    }
    if (fn == "sqrt")
    {
        if (args.empty()) return Variant(0.0);
        double v = toDouble(args[0]);
        if (v < 0)
        {
            if (g_exec) perr("sqrt needs a non-negative number\n");
            return Variant(0.0);
        }
        return Variant(std::sqrt(v));
    }
    if (fn == "ln" || fn == "log10" || fn == "log2" || fn == "exp")
    {
        if (args.empty()) return Variant(0.0);
        double v = toDouble(args[0]);
        if (fn != "exp" && v <= 0)
        {
            if (g_exec) perr("%s needs a positive number\n", fn.c_str());
            return Variant(0.0);
        }
        if (fn == "ln") return Variant(std::log(v));
        if (fn == "log10") return Variant(std::log10(v));
        if (fn == "log2") return Variant(std::log2(v));
        return Variant(std::exp(v));
    }
    if (fn == "log")
    {
        if (args.empty()) return Variant(0.0);
        double v = toDouble(args[0]);
        if (v <= 0)
        {
            if (g_exec) perr("log needs a positive number\n");
            return Variant(0.0);
        }
        if (args.size() < 2) return Variant(std::log10(v));
        double b = toDouble(args[1]);
        if (b <= 0 || b == 1.0)
        {
            if (g_exec) perr("log base needs a positive number other than 1\n");
            return Variant(0.0);
        }
        return Variant(std::log(v) / std::log(b));
    }
    if (fn == "cbrt")
    {
        if (args.empty()) return Variant(0.0);
        return Variant(std::cbrt(toDouble(args[0])));
    }
    if (fn == "sin" || fn == "cos" || fn == "tan" || fn == "asin" || fn == "acos" || fn == "atan")
    {
        if (args.empty()) return Variant(0.0);
        double v = toDouble(args[0]);
        if (fn == "sin") return Variant(std::sin(v));
        if (fn == "cos") return Variant(std::cos(v));
        if (fn == "tan") return Variant(std::tan(v));
        if (fn == "asin" || fn == "acos")
        {
            if (v < -1.0 || v > 1.0)
            {
                if (g_exec) perr("%s needs a number in [-1, 1]\n", fn.c_str());
                return Variant(0.0);
            }
            return Variant(fn == "asin" ? std::asin(v) : std::acos(v));
        }
        return Variant(std::atan(v));
    }
    if (fn == "atan2" || fn == "hypot")
    {
        if (args.size() < 2) return Variant(0.0);
        double a = toDouble(args[0]), b = toDouble(args[1]);
        if (fn == "atan2") return Variant(std::atan2(a, b));
        return Variant(std::hypot(a, b));
    }
    if (fn == "floor" || fn == "ceil" || fn == "round")
    {
        if (args.empty()) return Variant(0LL);
        double v = toDouble(args[0]);
        if (fn == "floor") return Variant((long long)std::floor(v));
        if (fn == "ceil") return Variant((long long)std::ceil(v));
        return Variant((long long)std::llround(v));
    }
    if (fn == "rand")
    {
        static bool seeded = false;
        if (!seeded) { std::srand((unsigned)std::time(nullptr)); seeded = true; }
        return Variant((double)std::rand() / (double)RAND_MAX);
    }
    if (fn == "randInt")
    {
        static bool seeded2 = false;
        if (!seeded2) { std::srand((unsigned)std::time(nullptr)); seeded2 = true; }
        long long lo = args.size() >= 1 ? toInt(args[0]) : 0;
        long long hi = args.size() >= 2 ? toInt(args[1]) : 100;
        if (hi < lo) std::swap(lo, hi);
        long long span = hi - lo + 1;
        return Variant(lo + (long long)(std::rand() % span));
    }
    if (fn == "assert")
    {
        if (args.empty()) return Variant(0LL);
        if (!isTruthy(args[0]))
        {
            std::string msg = (args.size() >= 2) ? toStr(args[1]) : std::string("assertion failed");
            if (g_exec) perr("assert failed: %s\n", msg.c_str());
            return Variant(0LL);
        }
        return Variant(1LL);
    }
    if (fn == "panic")
    {
        std::string msg = args.empty() ? std::string("panic") : toStr(args[0]);
        if (g_exec) perr("panic: %s\n", msg.c_str());
        return Variant(0LL);
    }
    // 结构化异常：最近一次被 catch 住的异常 / 当前调用栈
    if (fn == "lastError" || fn == "errorInfo")
    {
        DictT d;
        d["type"] = Variant(g_lastErrType.empty() ? std::string("null") : g_lastErrType);
        d["message"] = Variant(g_lastErrMsg);
        d["line"] = Variant((long long)g_lastErrLine);
        d["stack"] = Variant(g_lastErrStack);
        return Variant::makeDict(std::move(d));
    }
    if (fn == "stackTrace")
    {
        ArrayT a;
        for (int i = (int)g_callStack.size() - 1; i >= 0; i--)
        {
            DictT d;
            d["func"] = Variant(g_callStack[i].func);
            d["line"] = Variant((long long)g_callStack[i].line);
            a.push_back(Variant::makeDict(std::move(d)));
        }
        return Variant(a);
    }
    // ---------- 正则（ECMAScript 语法，按字符匹配，中文当一个字符）----------
    // \w / \W 的字符类跟着 locale 走：C locale 只认 ASCII（Linux），
    // Windows 的 msvcrt 却把中文也算字母——同一个脚本两边结果不一样。
    // 这里把 \w 显式展开成「ASCII 字母数字下划线 + CJK 统一汉字」，两个平台就一致了。
    // （脚本里写 \\\\w 这种转义过的字面反斜杠不受影响：反斜杠成对出现时整对原样带走）
    if (fn == "reMatch" || fn == "reFullMatch" || fn == "reFind" || fn == "reFindAll" ||
        fn == "reReplace" || fn == "reReplaceFirst" || fn == "reSplit" || fn == "reGroups")
    {
        if (args.size() < 2)
        {
            if (g_exec) perr("%s needs (text, pattern)\n", fn.c_str());
            return Variant(0LL);
        }
        std::string text = toStr(args[0]);
        std::string pat = toStr(args[1]);
        std::wstring wtext = utf8ToW(text);
        std::wstring wpat = utf8ToW(pat);
        // 把 \w / \W 展开成显式字符类：ASCII 字母数字下划线 + CJK 统一汉字。
        // 不展开的话，C locale 只认 ASCII（Linux），Windows 的 msvcrt 却把中文算字母，
        // 同一个脚本两个平台匹配结果不一样。成对的反斜杠（\\w 这种字面量）原样带走。
        auto expandWordClass = [](const std::wstring &in) -> std::wstring
        {
            std::wstring out;
            for (size_t i = 0; i < in.size(); i++)
            {
                wchar_t c = in[i];
                if (c == L'\\' && i + 1 < in.size())
                {
                    wchar_t nx = in[i + 1];
                    if (nx == L'w') { out += L"[0-9A-Za-z_\u4e00-\u9fff]"; i++; continue; }
                    if (nx == L'W') { out += L"[^0-9A-Za-z_\u4e00-\u9fff]"; i++; continue; }
                    // \d 也带上全角数字（U+FF10..FF19）：Windows 的 msvcrt 本来就认
                    if (nx == L'd') { out += L"[0-9\uff10-\uff19]"; i++; continue; }
                    if (nx == L'D') { out += L"[^0-9\uff10-\uff19]"; i++; continue; }
                    out += c;
                    out += nx;
                    i++;
                    continue;
                }
                out += c;
            }
            return out;
        };
        std::wregex re;
        try { re = std::wregex(expandWordClass(wpat)); }
        catch (const std::regex_error &e)
        {
            if (g_exec) perr("bad regex '%s': %s\n", pat.c_str(), e.what());
            return Variant(0LL);
        }
        if (fn == "reMatch")     return Variant::makeBool(std::regex_search(wtext, re));
        if (fn == "reFullMatch") return Variant::makeBool(std::regex_match(wtext, re));
        if (fn == "reFind")
        {
            std::wsmatch m;
            if (std::regex_search(wtext, m, re)) return Variant(wToUtf8(m.str(0)));
            return Variant(std::string(""));
        }
        if (fn == "reFindAll")
        {
            ArrayT out;
            auto begin = std::wsregex_iterator(wtext.begin(), wtext.end(), re);
            auto end = std::wsregex_iterator();
            for (auto it = begin; it != end; ++it)
            {
                out.push_back(Variant(wToUtf8(it->str(0))));
                if (out.size() > 1000000u) break;
            }
            return Variant(out);
        }
        if (fn == "reGroups")
        {
            std::wsmatch m;
            ArrayT out;
            if (std::regex_search(wtext, m, re))
                for (size_t i = 1; i < m.size(); i++)
                    out.push_back(Variant(wToUtf8(m.str(i))));
            return Variant(out);
        }
        if (fn == "reReplace" || fn == "reReplaceFirst")
        {
            std::string rep = (args.size() >= 3) ? toStr(args[2]) : std::string("");
            std::wstring wrep = utf8ToW(rep);
            // $1 / $2 反向引用交给 std::regex_replace；replaceFirst 只换第一个
            if (fn == "reReplaceFirst")
            {
                std::wsmatch m;
                if (!std::regex_search(wtext, m, re)) return Variant(text);
                std::wstring wout = m.prefix().str() + m.format(wrep) + m.suffix().str();
                return Variant(wToUtf8(wout));
            }
            return Variant(wToUtf8(std::regex_replace(wtext, re, wrep)));
        }
        // reSplit
        {
            ArrayT out;
            std::wstring rest = wtext;
            std::wsmatch m;
            while (std::regex_search(rest, m, re))
            {
                out.push_back(Variant(wToUtf8(m.prefix().str())));
                std::wstring m0 = m.str(0);
                rest = m.suffix().str();
                if (m0.empty())   // 空匹配：吃掉一个字符防止死循环
                {
                    if (rest.empty()) break;
                    rest = rest.substr(1);
                }
                if (out.size() > 1000000u) break;
            }
            out.push_back(Variant(wToUtf8(rest)));
            return Variant(out);
        }
    }
    if (fn == "range")
    {
        // range(n) / range(a, b[, step])：右开区间，和 0..n 一致
        long long a0 = 0, b0 = 0, step = 1;
        if (args.size() == 1) { b0 = toInt(args[0]); }
        else if (args.size() >= 2) { a0 = toInt(args[0]); b0 = toInt(args[1]); }
        if (args.size() >= 3)
        {
            step = toInt(args[2]);
            if (step == 0)
            {
                if (g_exec) perr("range step must not be 0\n");
                step = 1;
            }
        }
        ArrayT out;
        if (step > 0)
            for (long long i = a0; i < b0; i += step) { out.push_back(Variant(i)); if (out.size() > 1000000u) break; }
        else
            for (long long i = a0; i > b0; i += step) { out.push_back(Variant(i)); if (out.size() > 1000000u) break; }
        return Variant(out);
    }
    if (fn == "enumerate")
    {
        if (args.empty()) return Variant(ArrayT{});
        ArrayT out;
        if (args[0].tag == Variant::TAG_ARRAY)
        {
            ArrayT &a = arrOf(args[0]);
            for (size_t i = 0; i < a.size(); i++)
            {
                ArrayT pair{Variant((long long)i), a[i]};
                out.push_back(Variant(pair));
            }
        }
        else if (args[0].tag == Variant::TAG_STR)
        {
            std::string s = std::get<std::string>(args[0].data);
            for (int i = 0; i < utf8Len(s); i++)
            {
                ArrayT pair{Variant((long long)i), utf8AtVariant(s, i)};
                out.push_back(Variant(pair));
            }
        }
        return Variant(out);
    }
    if (fn == "zip")
    {
        ArrayT out;
        if (args.size() < 2) return Variant(out);
        size_t n = (size_t)-1;
        for (auto &x : args)
        {
            if (x.tag == Variant::TAG_ARRAY)
                n = std::min(n, arrOf(x).size());
            else
                n = 0;
        }
        for (size_t i = 0; i < n; i++)
        {
            ArrayT row;
            for (auto &x : args) row.push_back(arrOf(x)[i]);
            out.push_back(Variant(row));
        }
        return Variant(out);
    }
    if (fn == "sum")
    {
        // sum(数组) / sum(数组, 初值)：数字相加（大整数、浮点都跟着走）
        Variant acc = (args.size() >= 2) ? args[1] : Variant(0LL);
        if (!args.empty() && args[0].tag == Variant::TAG_ARRAY)
            for (auto &x : arrOf(args[0])) acc = opAdd(acc, x);
        return acc;
    }
#ifdef ESC_WIN_GUI
    // ---- 图形窗口（lib/window + lib/game）----
    if (fn == "winSupported") return Variant(1LL);
    if (fn == "winOpen")
    {
        std::string title = args.size() > 0 ? toStr(args[0]) : "EasyScript";
        int w = args.size() > 1 ? (int)toInt(args[1]) : 800;
        int h = args.size() > 2 ? (int)toInt(args[2]) : 600;
        return Variant((long long)(escgui::open(title, w, h) ? 1 : 0));
    }
    if (fn == "winClose") { escgui::close(); return Variant(0LL); }
    if (fn == "winClosed") { return Variant(escgui::closedFlag ? 1LL : 0LL); }
    if (fn == "winPoll") { return Variant((long long)(escgui::poll() ? 1 : 0)); }
    if (fn == "winClear") { escgui::clear(args.empty() ? 0 : (int)toInt(args[0])); return Variant(0LL); }
    if (fn == "winRect")
    {
        if (args.size() < 5) { perr("winRect 要 5 个参数：x y w h 颜色\n"); return Variant(0LL); }
        escgui::rect((int)toInt(args[0]), (int)toInt(args[1]), (int)toInt(args[2]),
                     (int)toInt(args[3]), (int)toInt(args[4]));
        return Variant(0LL);
    }
    if (fn == "winLine")
    {
        if (args.size() < 5) { perr("winLine 要 5 个参数：x1 y1 x2 y2 颜色 [线宽]\n"); return Variant(0LL); }
        escgui::line((int)toInt(args[0]), (int)toInt(args[1]), (int)toInt(args[2]), (int)toInt(args[3]),
                     (int)toInt(args[4]), args.size() > 5 ? (int)toInt(args[5]) : 1);
        return Variant(0LL);
    }
    if (fn == "winCircle")
    {
        if (args.size() < 4) { perr("winCircle 要 4 个参数：圆心x 圆心y 半径 颜色\n"); return Variant(0LL); }
        escgui::circle((int)toInt(args[0]), (int)toInt(args[1]), (int)toInt(args[2]), (int)toInt(args[3]));
        return Variant(0LL);
    }
    if (fn == "winText")
    {
        if (args.size() < 4) { perr("winText 要 4 个参数：x y 文本 颜色 [字号]\n"); return Variant(0LL); }
        escgui::text((int)toInt(args[0]), (int)toInt(args[1]), toStr(args[2]), (int)toInt(args[3]),
                     args.size() > 4 ? (int)toInt(args[4]) : 18);
        return Variant(0LL);
    }
    if (fn == "winFlip") { escgui::flip(); return Variant(0LL); }
    if (fn == "winKey") { return Variant((long long)escgui::key(args.empty() ? 0 : (int)toInt(args[0]))); }
    if (fn == "winMouseX") { return Variant((long long)escgui::mouseX); }
    if (fn == "winMouseY") { return Variant((long long)escgui::mouseY); }
    if (fn == "winMouseDown") { return Variant(escgui::mouseDown ? 1LL : 0LL); }
    if (fn == "winClick")
    {
        // 本帧内的左键按下：读到就清，避免一次点击被多帧当成按住
        long long r = escgui::clickPending ? 1 : 0;
        escgui::clickPending = false;
        return Variant(r);
    }
    if (fn == "winWidth") { return Variant((long long)escgui::gw); }
    if (fn == "winHeight") { return Variant((long long)escgui::gh); }
    if (fn == "winTime") { return Variant(escgui::timeSec()); }
    if (fn == "winFps") { return Variant(escgui::fpsVal); }
    if (fn == "winTitle")
    {
        if (!args.empty() && escgui::hwnd)
            SetWindowTextW(escgui::hwnd, escgui::wide(toStr(args[0])).c_str());
        return Variant(0LL);
    }
#else
    if (fn == "winOpen")
    {
        return Variant(0LL);
    }
    if (fn == "winSupported") return Variant(0LL);
    if (fn.rfind("win", 0) == 0) return Variant(0LL);   // 其余窗口函数：安静地什么都不做
#endif
    if (fn == "clamp")
    {
        // clamp(x, lo, hi)：把 x 夹进 [lo, hi]；只给 x 就原样返回
        if (args.empty()) return Variant(0LL);
        if (args.size() < 3) return args[0];
        if (args[0].tag == Variant::TAG_INT && args[1].tag == Variant::TAG_INT && args[2].tag == Variant::TAG_INT)
        {
            long long x = std::get<long long>(args[0].data);
            long long lo = std::get<long long>(args[1].data);
            long long hi = std::get<long long>(args[2].data);
            if (x < lo) return args[1];
            if (x > hi) return args[2];
            return args[0];
        }
        double x = toDouble(args[0]), lo = toDouble(args[1]), hi = toDouble(args[2]);
        if (x < lo) return args[1];
        if (x > hi) return args[2];
        return args[0];
    }
    if (fn == "sorted")
    {
        if (args.empty()) return Variant(ArrayT{});
        if (args[0].tag != Variant::TAG_ARRAY) return Variant(ArrayT{args[0]});
        ArrayT out = arrOf(args[0]);
        // 第二参：函数 = 比较器（bool 谓词或三路都认），真值 = 降序
        if (args.size() >= 2 && args[1].tag == Variant::TAG_FUNC)
        {
            std::string fname = std::get<std::string>(args[1].data);
            if (!isFuncName(fname)) return Variant(out);
            bool three = cmpIsThreeWay(fname, out);
            std::stable_sort(out.begin(), out.end(), [&](const Variant &x, const Variant &y) {
                std::vector<Variant> ca{x, y};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) return false;
                if (three) return toInt(r) < 0;
                return isTruthy(r);
            });
            return Variant(out);
        }
        bool desc = (args.size() >= 2) && isTruthy(args[1]);
        std::stable_sort(out.begin(), out.end(), [desc](const Variant &x, const Variant &y) {
            return desc ? variantLess(y, x) : variantLess(x, y);
        });
        return Variant(out);
    }
    if (fn == "type" || fn == "typeof")
    {
        // type(x) / typeof(x)：返回类型名，写库的时候用来分派
        if (args.empty()) return Variant(std::string("null"));
        switch (args[0].tag)
        {
        case Variant::TAG_INT: return Variant(std::string("int"));
        case Variant::TAG_BIG: return Variant(std::string("int"));
        case Variant::TAG_FLOAT: return Variant(std::string("float"));
        case Variant::TAG_CHR: return Variant(std::string("chr"));
        case Variant::TAG_STR: return Variant(std::string("str"));
        case Variant::TAG_ARRAY: return Variant(std::string("array"));
        case Variant::TAG_DICT: return Variant(std::string("dict"));
        case Variant::TAG_FUNC: return Variant(std::string("func"));
        case Variant::TAG_PTR: return Variant(std::string("ptr"));
        case Variant::TAG_OBJ: return Variant(std::get<ObjT>(args[0].data).type);   // 返回类名
        case Variant::TAG_DEC: return Variant(std::string("decimal"));
        case Variant::TAG_GEN: return Variant(std::string("gen"));
        default: return Variant(std::string("null"));
        }
    }
    if (fn == "writeFile" || fn == "appendFile")
    {
        if (args.size() < 2)
        {
            if (g_exec) perr("%s needs (path, text)\n", fn.c_str());
            return Variant(0LL);
        }
        std::string path;
        if (!filePathArg(args, 0, fn.c_str(), path)) return Variant::makeBool(false);
        std::string text = toStr(args[1]);
        // 文件名里带 <>:"|?* 一律拒绝：Windows 写不进去，Linux 虽然能写，
        // 但同一个脚本换到 Windows 就崩，不如两边行为一致、当场说清楚
        size_t badCh = path.find_first_of("<>:\"|?*");
        if (badCh != std::string::npos && !(path[badCh] == ':' && badCh == 1))
        {
            if (g_exec)
                perr("cannot write %s: '%c' is not allowed in Windows file names (use '-' or '_')\n",
                     path.c_str(), path[badCh]);
            return Variant::makeBool(false);
        }
        if (g_trial) return Variant::makeBool(true);   // 试跑：只验逻辑，不落盘
        bool ok = saveTextFile(path, text, fn == "appendFile");
        if (!ok && g_exec) perr("cannot write %s\n", path.c_str());
        return Variant::makeBool(ok);
    }
    if (fn == "readText")
    {
        if (args.empty())
        {
            if (g_exec) perr("readText needs (path)\n");
            return Variant(std::string(""));
        }
        std::string path, text;
        if (!filePathArg(args, 0, "readText", path)) return Variant(std::string(""));
        if (!loadSourceFile(path, text))
        {
            if (g_exec) perr("cannot read %s\n", path.c_str());
            return Variant(std::string(""));
        }
        return Variant(text);
    }
    if (fn == "import")
    {
        if (args.empty())
        {
            if (g_exec) perr("import needs (path)\n");
            return Variant(0LL);
        }
        std::string path = toStr(args[0]);
        if (!g_exec) { if (g_checkMode) runFileInCurrentScope(path); return Variant(0LL); }
        runFileInCurrentScope(path);
        return Variant(0LL);
    }
    if (fn == "gc")
    {
        gcCollect();
        return Variant(g_gcLiveCount);   // 回收后判定存活的容器数
    }
    if (fn == "len")
    {
        if (args.empty())
        {
            if (g_exec) perr("len needs (x)\n");
            return Variant(0LL);
        }
        if (args[0].tag == Variant::TAG_ARRAY) return Variant((long long)arrOf(args[0]).size());
        if (args[0].tag == Variant::TAG_STR) return Variant((long long)utf8Len(std::get<std::string>(args[0].data)));
        return Variant(1LL);   // chr / 数字都算 1 个
    }
    if (fn == "substr")
    {
        if (args.size() < 2)
        {
            if (g_exec) perr("substr needs (string, start [, count])\n");
            return Variant(std::string(""));
        }
        long long st = toInt(args[1]);
        long long cnt = (args.size() >= 3) ? toInt(args[2]) : -1;
        return Variant(utf8Substr(toStr(args[0]), st, cnt));
    }
    if (fn == "upper" || fn == "lower")
    {
        if (args.empty())
        {
            if (g_exec) perr("%s needs (string)\n", fn.c_str());
            return Variant(std::string(""));
        }
        std::string s = toStr(args[0]);
        bool up = (fn == "upper");
        for (auto &c : s)
        {
            if (up && c >= 'a' && c <= 'z')      c = (char)(c - 32);
            else if (!up && c >= 'A' && c <= 'Z') c = (char)(c + 32);
        }
        return Variant(s);
    }
    if (fn == "split")
    {
        if (args.size() < 2)
        {
            if (g_exec) perr("split needs (string, sep)\n");
            return Variant(ArrayT());
        }
        std::string s = toStr(args[0]), sep = toStr(args[1]);
        if (sep.empty())
        {
            if (g_exec) perr("split sep cannot be empty\n");
            return Variant(ArrayT());
        }
        ArrayT out;
        size_t pos = 0, f;
        while ((f = s.find(sep, pos)) != std::string::npos)
        {
            out.push_back(Variant(s.substr(pos, f - pos)));
            pos = f + sep.size();
        }
        out.push_back(Variant(s.substr(pos)));
        return Variant(out);
    }
    if (fn == "join")
    {
        if (args.size() < 2 || args[0].tag != Variant::TAG_ARRAY)
        {
            if (g_exec) perr("join needs (array, sep)\n");
            return Variant(std::string(""));
        }
        std::string sep = toStr(args[1]), out;
        const ArrayT &a = arrOf(args[0]);
        for (size_t i = 0; i < a.size(); i++)
        {
            if (i) out += sep;
            out += toStr(a[i]);
        }
        return Variant(out);
    }
    if (fn == "find")
    {
        if (args.size() < 2)
        {
            if (g_exec) perr("find needs (string, sub)\n");
            return Variant(-1LL);
        }
        std::string s = toStr(args[0]), sub = toStr(args[1]);
        size_t p = s.find(sub);
        if (p == std::string::npos) return Variant(-1LL);
        return Variant((long long)utf8Len(s.substr(0, p)));   // 返回的是字符下标
    }
    if (fn == "trim")
    {
        if (args.empty())
        {
            if (g_exec) perr("trim needs (string)\n");
            return Variant(std::string(""));
        }
        std::string s = toStr(args[0]);
        size_t a = 0, b = s.size();
        while (a < b && isBlankChar(s[a])) a++;
        while (b > a && isBlankChar(s[b - 1])) b--;
        return Variant(s.substr(a, b - a));
    }
    if (fn == "replace")
    {
        if (args.size() < 3)
        {
            if (g_exec) perr("replace needs (string, from, to)\n");
            return Variant(std::string(""));
        }
        std::string s = toStr(args[0]), from = toStr(args[1]), to = toStr(args[2]);
        if (from.empty()) return Variant(s);
        std::string out;
        size_t pos = 0, f;
        while ((f = s.find(from, pos)) != std::string::npos)
        {
            out += s.substr(pos, f - pos);
            out += to;
            pos = f + from.size();
        }
        out += s.substr(pos);
        return Variant(out);
    }
    return Variant(0LL);
}

// 取容器的第 i 个元素：数组 -> 元素，字符串 -> 字符
bool elemAt(const Variant &c, int i, Variant &out)
{
    if (c.tag == Variant::TAG_ARRAY)
    {
        const ArrayT &a = arrOf(c);
        if (i < 0 || i >= (int)a.size()) return false;
        out = a[i];
        return true;
    }
    if (c.tag == Variant::TAG_STR)
    {
        const std::string &s = std::get<std::string>(c.data);
        if (i < 0 || i >= utf8Len(s)) return false;
        out = utf8AtVariant(s, i);
        return true;
    }
    if (c.tag == Variant::TAG_DICT)
    {
        // 遍历字典给的是键（按 key 排序，稳定）
        const DictT &d = dictOf(c);
        if (i < 0 || i >= (int)d.size()) return false;
        auto it = d.begin();
        std::advance(it, i);
        out = Variant(it->first);
        return true;
    }
    return false;
}

// foreach 取一对：数组/字符串给 (下标, 元素)；字典给 (键, 值)
// 单变量形式（wantPair=false）时：数组给元素、字典给键
void foreachPair(const Variant &c, int i, bool wantPair, Variant &idx, Variant &elem)
{
    idx = Variant((long long)i);
    elem = Variant(0LL);
    if (c.tag == Variant::TAG_DICT)
    {
        const DictT &d = dictOf(c);
        std::vector<std::string> ks = dictKeysOrdered(d);
        if (i < 0 || i >= (int)ks.size()) return;
        idx = Variant(ks[i]);
        auto it = d.find(ks[i]);
        elem = wantPair ? (it == d.end() ? Variant(0LL) : it->second) : Variant(ks[i]);
        return;
    }
    elemAt(c, i, elem);
}

// 读一个元素（数组元素 / 字符串字符），越界或类型不对都报错，返回 0
Variant elemCopy(Variant &c, long long i, const std::string &name)
{
    if (c.tag == Variant::TAG_ARRAY)
    {
        ArrayT &arr = arrOf(c);
        if (i < 0 || i >= (long long)arr.size())
        {
            if (g_exec) perr("index %lld out of range (size %d)\n", i, (int)arr.size());
            return Variant(0LL);
        }
        return arr[i];
    }
    if (c.tag == Variant::TAG_STR)
    {
        std::string &s = std::get<std::string>(c.data);
        if (i < 0 || i >= (long long)utf8Len(s))
        {
            if (g_exec) perr("index %lld out of range (size %d)\n", i, utf8Len(s));
            return Variant(0LL);
        }
        return utf8AtVariant(s, i);
    }
    perr("%s is not an array or string\n", name.c_str());
    return Variant(0LL);
}

// 下面几个定义在 Parser 之后（要用到 execTokenBlock）
Variant callFuncByName(const std::string &nm, std::vector<Variant> &args, bool &found);

// 在 cls（含父类链）上调方法 m；selfSlot 指向对象本身，方法里改 this 会写回 *selfSlot
Variant callMethodOn(const std::string &cls, const std::string &m, Variant *selfSlot,
                     std::vector<Variant> &args, bool &found,
                     const std::vector<Variant *> *argSlots,
                     const std::vector<char> *given);
Variant callStaticMethod(const std::string &cls, const std::string &m,
                         std::vector<Variant> &args, bool &found,
                         const std::vector<Variant *> *argSlots = nullptr,
                         const std::vector<char> *given = nullptr);
Variant applyArrayMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok);
Variant applyStrMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok);
Variant applyDictMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok);
bool isFuncName(const std::string &nm);

// 报错位置对应的源码：优先按 Token 记的来源编号，取不到再退到当前 Parser 绑定的 Lexer
const std::string *errSrcText()
{
    if (g_errSrcId >= 0 && g_errSrcId < (int)g_srcPool.size() && !g_srcPool[g_errSrcId].empty())
        return &g_srcPool[g_errSrcId];
    if (g_curLex && !g_curLex->src.empty()) return &g_curLex->src;
    return nullptr;
}

// 「undefined var 名字」：把行列修正到当前行里那个名字上（找不到就原样返回 false）
bool fixupErrToIdent(const char *msg)
{
    const std::string *ps = errSrcText();
    if (!ps || !msg || g_errLine <= 0) return false;
    std::string m(msg);
    const std::string pf = "undefined var ";
    if (m.compare(0, pf.size(), pf) != 0) return false;
    std::string nmv = m.substr(pf.size());
    while (!nmv.empty() && (nmv.back() == '\n' || nmv.back() == ' ' || nmv.back() == '\r')) nmv.pop_back();
    if (nmv.empty()) return false;
    const std::string &s = *ps;
    int ln = 1;
    size_t b = 0;
    while (b < s.size() && ln < g_errLine)
    {
        if (s[b] == '\n') ln++;
        b++;
    }
    if (ln != g_errLine) return false;
    size_t e = s.find('\n', b);
    if (e == std::string::npos) e = s.size();
    std::string text = s.substr(b, e - b);
    size_t at = text.find(nmv);
    if (at == std::string::npos) return false;
    g_errCol = (int)at + 1;
    return true;
}

// 出错行的源码 + 插入符：列号是字节列，这里换成显示宽度（中文等全角按 2 列、tab 按 4 对齐）
void printErrLineCtx(const char *msg)
{
    const std::string *ps = errSrcText();
    if (!ps || g_errLine <= 0) return;
    (void)msg;
    const std::string &s = *ps;
    int ln = 1;
    size_t b = 0;
    while (b < s.size() && ln < g_errLine)
    {
        if (s[b] == '\n') ln++;
        b++;
    }
    if (ln != g_errLine) return;
    size_t e = s.find('\n', b);
    if (e == std::string::npos) e = s.size();
    std::string text = s.substr(b, e - b);
    if (!text.empty() && text.back() == '\r') text.pop_back();
    if (text.size() > 240)
    {
        text = text.substr(0, 240);
    }
    printf("    %s\n", text.c_str());

    int limit = (g_errCol > 0 ? g_errCol - 1 : 0);
    (void)msg;
    int width = 0;
    for (int i = 0; i < (int)text.size() && i < limit; i++)
    {
        unsigned char c = (unsigned char)text[i];
        if (c == '\t') { width += 4 - (width % 4); continue; }
        if (c < 0x80) { width += 1; continue; }
        if ((c & 0xC0) != 0x80) width += 2;   // UTF-8 首字节：全角字符按两列
    }
    printf("    ");
    for (int i = 0; i < width; i++) putchar(' ');
    printf("^\n");
}

// 解构模式树：let [a, [b, c]] = ... / let {"k": v, w} = ...
struct DestrPat
{
    int kind = 0;                                        // 0 名字 / 1 数组 / 2 字典
    std::string name;                                    // kind 0
    std::vector<DestrPat> items;                         // kind 1：按位置
    std::vector<std::pair<std::string, DestrPat>> pairs; // kind 2：key → 子模式
};

// 把解构模式里的叶子名字按顺序收出来（func f([a, b]) 展开成两个普通形参）
static void collectDestrNames(const DestrPat &p, std::vector<std::string> &out)
{
    if (p.kind == 0)
    {
        if (!p.name.empty()) out.push_back(p.name);
        return;
    }
    for (size_t i = 0; i < p.items.size(); i++) collectDestrNames(p.items[i], out);
    for (size_t i = 0; i < p.pairs.size(); i++) collectDestrNames(p.pairs[i].second, out);
}

class Parser {
public:
    Lexer &lex;
    Token current;

    Parser(Lexer &l) : lex(l) { prevLex = g_curLex; g_curLex = &lex; advance(); }
    ~Parser() { g_curLex = prevLex; }
    Lexer *prevLex = nullptr;

    // 注意：录制在「换掉当前 token」时做，这样录到的正好是真正被消费掉的 token，
    // 不会把最后一个前视 token（语句后紧跟的下一句开头）录进去
    void advance()
    {
        g_errLine = current.line;
        g_errCol = current.col;
        Token old = current;
        if (old.type == TOK_IDENT) { g_lastIdentLine = old.line; g_lastIdentCol = old.col; }
        g_errSrcId = old.srcId;
        current = lex.nextToken();
        if (lex.recording && old.type != TOK_EOF && old.type != TOK_ERROR)
            for (auto f : lex.recFrames) f->push_back(old);
    }

    Variant parseTernary();
    Variant parseCoalesce();
    Variant parseExpr(bool allowRange = true);
    Variant parsePrimary();   // 单元 + 下标
    Variant parseAtom();      // 最基础的单元
    Variant parsePower();
    Variant parseMul();
    Variant parseAdd();
    Variant parseShift();
    Variant parseCompare();
    Variant parseBitXor();
    Variant parseBitAnd();
    Variant parseBitOr();
    Variant parseLogicAnd();
    Variant parseLogicOr();

    bool isDictAhead();
    bool isLoopLabelAhead();
    bool parseLoopElse(std::vector<Token> &elseToks);   // while/for 后面的可选 else，录下来
    bool tryStructInit(Variant &out);                   // Point(1, 2)
    bool tryStaticCall(Variant &out);                   // Counter.make(3)：类名上的 static func
    std::string scanClassPath();                        // geo.Vec / a.b.C：贪心吃 ident(.ident)*，取最长的类名前缀
    bool peekIsIf();                                    // 看下一个 token 是不是 if（不消耗、不污染录制）
    void parseStruct(bool isClass = false);             // struct Point { ... } / class Dog : Animal { ... }
    void parseStructEx(bool isClass, bool isAbstract, bool isInterface, std::string namePrefix = "");   // abstract class / interface / 嵌套类
    void parseMethodDef(StructDef &sd, bool isPrivate = false, bool isStatic = false,
                        const std::string &forcedName = "", bool alreadyAdvanced = false);  // class 里的 func
    bool trySuperCall(Variant &out);                    // super.m(...)
    Variant sliceValue(const Variant &c, Variant st, bool hasSt, Variant en, bool hasEn, Variant sp, bool hasSp, std::string &err);
    // 实参：普通表达式，或 ...xs（把数组摊成多个实参）
    void pushArg(std::vector<Variant> &args, std::vector<Variant *> *slots = nullptr);
    // 解构模式：解析一棵模式树，再按值绑定到局部变量
    bool parseDestrPat(DestrPat &p);
    void bindDestrPat(const DestrPat &p, const Variant &src);
    void recoverToEOL();                                // 出错后把这一行剩下的 token 吃掉，避免连环报错
    void parseTry();
    void parseImport();
    void parseNamespace();
    void skipTypeArgs();   // 跳过 <T> / <K, V>（泛型标注，纯文档）
    void parseRetFuncSig(std::vector<std::string> &params, std::string &retName);   // -> func(int) -> bool
    std::vector<std::string> collectTypeParams(std::map<std::string, std::vector<std::string>> *cons = nullptr);   // func f<T, U: int|float>：把名字和约束收集起来
    bool scanExplicitTypeArgs(std::vector<std::string> &out);   // f<int>(...) 的显式类型实参
    std::string eatTypeArgsSuffix();                // 类型位置上的 <int> / <str, T>：读成串并吃掉
    std::string parseTypeDesc();                    // 把当前类型写法读成字符串：T / array<T> / int
    bool funcStartsDef();                           // 当前 TOK_FUNC 是定义（func f()）还是类型声明（funcref cb）
    Variant parseLambda();
    Variant parseLimit();
    void parseDefFunc();
    bool tryAssign();
    bool tryMultiAssign();      // a, b = 1, 2
    bool tryDerefAssign();
    void parseStmt();
    void parseOperatorDef();   // operator+ (int a, int b) -> int { ... }：顶层运算符重载
    void parseProgram();
    void prescanFuncs();               // 先扫一遍登记所有 func 签名，支持前向引用 / 互相递归
    bool prescanned = false;

    void parseIf(bool alreadyTaken = false);
    void parseWhile();
    Variant parseTryExpr();   // try { expr } catch e { expr } 当表达式用
    void parseRepeat();   // repeat n { ... }
    void parseLoop();     // loop { ... }（靠 break 退出）
    void parseDo();
    void parseFor();    void parseSwitch();
    Variant parseSwitchExpr();
    Variant doThrowVal(Variant v);
    Variant parseMatch();               // match x { 1: ...; default: ... } 当表达式用
    void parseYield();                  // yield 值
    void parseFunc();
    bool tryBuiltin(Variant &out);          // len / substr / upper ... 这些内建
    Variant parseArrowFunc();               // (x) => x * 2
    bool tryCallFunc(Variant &out);         // 调用用户定义的 func
    Variant invokeFuncValue(const Variant &fv, bool &ok);   // 函数值调用：g(1)（g 是 lambda / 函数名）
    Variant invokeFuncValueArgs(const Variant &fv, std::vector<Variant> &args, bool &ok);   // 同上，实参已备好（管道 |> 用）
    Variant parsePostfix(Variant v, Variant *root = nullptr);   // 值后面接 [i] / .method(...)
    Variant parseMethodCall(Variant *slot, Variant *root = nullptr); // 已吃掉 '.' 后面那串，按左值调用方法
    Variant *peekArgSlot();           // 当前实参若是单个变量（后面紧跟 , 或 )），返回它的槽
    bool namedAhead(std::string &pn); // 当前位置是「形参名 = 」的命名实参开头吗
    void parseSuite(bool exec);       // ':' 后面的语句块
    void parseBraceSuite(bool exec);  // '{ ... }' 语句块
    void parseBraceBody(bool exec, bool newScope = true);   // 已吃掉 '{' 之后的块体，负责吃掉 '}'
    void execTokenBlock(const std::vector<Token> &toks);   // 把录好的 token 重放执行一遍
    void execTokenBlockWith(Lexer &sub);                   // 同上，但复用外面准备好的回放 Lexer（热循环用）
    void skipSeparators();            // 吃掉 NEWLINE / ';'
    void skipNewlines();              // 只吃掉 NEWLINE（字面量跨行用）

    // 配合 lex.pos 回滚：把录制缓冲截回标记点，避免重读的 token 被记两遍
    std::vector<size_t> recSizes;
    std::vector<std::vector<size_t>> recStack;   // 嵌套的 markRecord 各占一层：内层探测不能把外层的标记冲掉
    void markRecord()
    {
        recSizes.clear();
        for (auto f : lex.recFrames) recSizes.push_back(f->size());
        recStack.push_back(recSizes);
    }
    void rollbackRecord()
    {
        if (!recStack.empty())
        {
            recSizes = recStack.back();
            recStack.pop_back();
        }
        if (lex.recFrames.size() != recSizes.size()) return;
        for (size_t i = 0; i < recSizes.size(); i++) lex.recFrames[i]->resize(recSizes[i]);
    }
};

// 判断当前是不是「键 后面跟 :」——是就当字典字面量解析
bool Parser::isDictAhead()
{
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    advance();
    // 键是数字时（{1: "a"}）再往后看一个 token 才是 ':'
    if (current.type == TOK_NUMBER) advance();
    bool colon = (current.type == TOK_COLON);
    lex.restore(snap);
    current = saveTok;
    rollbackRecord();
    return colon;
}

// 匿名函数：func(x) -> int { ... }，返回一个「函数值」
Variant Parser::parseLambda()
{
    advance();   // 吃掉 func
    FuncDef fd;
    static int lamSeq = 0;
    char nm[64];
    snprintf(nm, sizeof(nm), "__lambda%d", lamSeq++);
    fd.name = nm;

    if (current.type == TOK_LPAREN)
    {
        advance();
        while (current.type != TOK_RPAREN && current.type != TOK_EOF)
        {
            TokenType t = TOK_IDENT;
            if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
                current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
                current.type == TOK_FUNC)   // func f：参数是函数值
            {
                t = current.type;
                advance();
            }
            if (current.type != TOK_IDENT)
            {
                perr("need a param name in lambda\n");
                break;
            }
            std::string pname = current.strVal;
            advance();
            // int v = 5：默认值（token 录下来，调用时在帧里求值，能引用前面的形参）
            bool hasDef = false;
            std::vector<Token> dtoks;
            if (current.type == TOK_EQ)
            {
                advance();
                bool savedG = g_exec;
                bool savedRec = lex.recording;
                g_exec = false;
                lex.recFrames.push_back(&dtoks);
                lex.recording = true;
                parseExpr();
                lex.recording = savedRec;
                lex.recFrames.pop_back();
                g_exec = savedG;
                hasDef = true;
            }
            fd.params.push_back({t, pname});
            fd.paramTypeName.push_back("");
            fd.byRef.push_back(false);
            fd.hasDefault.push_back(hasDef);
            fd.defaults.push_back(Variant(0LL));
            fd.defaultToks.push_back(dtoks);
            fd.paramNames.push_back(pname);
            if (current.type == TOK_COMMA) { advance(); if (isListCloseTok(current.type)) break; continue; }
            break;
        }
        if (current.type == TOK_RPAREN) advance();
        else perr("lambda params missing )\n");
    }

    if (current.type == TOK_ARROW)
    {
        advance();
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
            current.type == TOK_VOID || current.type == TOK_FUNC)
        {
            fd.retType = current.type;
            if (current.type == TOK_INT && current.strVal == "bool") fd.retTypeName = "bool";   // -> bool：返回 true/false
            advance();
            skipTypeArgs();
            if (current.type == TOK_QUESTION) { fd.retNullable = true; advance(); }   // -> int?
            if (fd.retType == TOK_FUNC && current.type == TOK_LPAREN)   // -> func(int) -> bool
            {
                fd.hasRetFuncSig = true;
                parseRetFuncSig(fd.retFuncParams, fd.retFuncRet);
            }
        }
        else perr("need a type after -> in lambda\n");
    }

    if (current.type != TOK_LBRACE)
    {
        perr("need '{' for lambda body\n");
        return Variant(0LL);
    }
    advance();

    bool savedExec = g_exec;
    bool savedRec = lex.recording;
    g_curDefers = &fd.defers; g_curStatics = &fd.statics;
    g_exec = false;
    lex.recFrames.push_back(&fd.body);
    lex.recording = true;
    g_funcDepth++;
    g_loopDepth++;
    g_switchDepth++;
    parseBraceBody(false, false);
    g_switchDepth--;
    g_loopDepth--;
    g_funcDepth--;
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_curDefers = nullptr;
    g_exec = savedExec;

    // 闭包：把定义时看得见的局部变量搬到共享盒子里（引用捕获，内层优先；
    // 全局变量不捕获，随时读到的都是最新的）
    if (g_exec)
    {
        auto capOne = [&](Var &x) {
            if (fd.capBox.find(x.name) != fd.capBox.end()) return;
            if (!x.box) x.box = std::make_shared<Variant>(x.val);
            fd.capBox[x.name] = x.box;
        };
        for (int f = (int)frames.size() - 1; f >= 0; f--)
            for (auto &x : frames[f]) capOne(x);
        // 顶层循环体里声明的变量也捕获：循环每轮会给它们换新盒子，
        // 这样循环里创建的闭包各自记住当轮的值
        for (auto &x : scope) capOne(x);
    }

    funcs.push_back(fd);
    return Variant::makeFunc(fd.name);
}

// 箭头函数：(x) => x * 2 / (a, b) => { ... } / x => x + 1
Variant Parser::parseArrowFunc()
{
    FuncDef fd;
    static int arrowSeq = 0;
    char nm[64];
    snprintf(nm, sizeof(nm), "__arrow%d", arrowSeq++);
    fd.name = nm;

    // 跳过可选的参数类型注解：int x / str s / Vec v（两个标识符连写）
    auto skipTypeAnno = [&]()
    {
        if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_CHR ||
            current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
            current.type == TOK_PTR || current.type == TOK_VOID)
        {
            advance();
            return;
        }
        if (current.type == TOK_IDENT)
        {
            Lexer::Snap s0 = lex.snapshot();
            Token t0 = current;
            markRecord();
            advance();
            bool twoIdents = (current.type == TOK_IDENT);
            lex.restore(s0);
            current = t0;
            rollbackRecord();
            if (twoIdents) advance();       // 前一个标识符是类型名
        }
    };

    if (current.type == TOK_LPAREN)
    {
        advance();
        while (current.type != TOK_RPAREN && current.type != TOK_EOF && current.type != TOK_FATARROW)
        {
            skipTypeAnno();
            // ([a, b]) => ...：参数解构，展开成几个普通形参
            if (current.type == TOK_LBRACK || current.type == TOK_LBRACE)
            {
                DestrPat dp;
                if (!parseDestrPat(dp)) break;
                std::vector<std::string> names;
                collectDestrNames(dp, names);
                for (size_t ni = 0; ni < names.size(); ni++)
                {
                    fd.params.push_back({TOK_IDENT, names[ni]});
                    fd.byRef.push_back(false);
                }
                if (current.type == TOK_COMMA) { advance(); continue; }
                break;
            }
            if (current.type != TOK_IDENT)
            {
                perr("need a param name in arrow func\n");
                break;
            }
            fd.params.push_back({TOK_IDENT, current.strVal});
            fd.byRef.push_back(false);
            advance();
            if (current.type == TOK_COMMA) { advance(); if (isListCloseTok(current.type)) break; continue; }
            break;
        }
        if (current.type == TOK_RPAREN) advance();
        else if (g_exec) perr("arrow params missing )\n");
    }
    else if (current.type == TOK_IDENT)
    {
        fd.params.push_back({TOK_IDENT, current.strVal});
        fd.byRef.push_back(false);
        advance();
    }
    else
    {
        perr("need a param name before =>\n");
        return Variant(0LL);
    }

    if (current.type != TOK_FATARROW)
    {
        if (g_exec) perr("need => in arrow func\n");
        return Variant(0LL);
    }
    advance();

    bool savedExec = g_exec;
    bool savedRec = lex.recording;

    if (current.type == TOK_LBRACE)
    {
        advance();
        g_exec = false;
        g_curDefers = &fd.defers; g_curStatics = &fd.statics;
        lex.recFrames.push_back(&fd.body);
        lex.recording = true;
        g_funcDepth++;
        g_loopDepth++;
        g_switchDepth++;
        parseBraceBody(false, false);
        g_switchDepth--;
        g_loopDepth--;
        g_funcDepth--;
        lex.recFrames.pop_back();
        lex.recording = savedRec;
        g_curDefers = nullptr; g_curStatics = nullptr;
        g_exec = savedExec;
    }
    else if (current.type == TOK_PRINT || current.type == TOK_INPUT)
    {
        // 语句型表达式体：print(x) / input(提示) —— 直接当 body 的一条语句
        g_exec = false;
        lex.recFrames.push_back(&fd.body);
        lex.recording = true;
        g_funcDepth++;
        g_loopDepth++;
        g_switchDepth++;
        parseStmt();
        g_switchDepth--;
        g_loopDepth--;
        g_funcDepth--;
        lex.recFrames.pop_back();
        lex.recording = savedRec;
        g_exec = savedExec;
    }
    else
    {
        // 表达式体：自动包一层 return
        std::vector<Token> exprToks;
        g_exec = false;
        lex.recFrames.push_back(&exprToks);
        lex.recording = true;
        parseExpr();
        lex.recording = savedRec;
        lex.recFrames.pop_back();
        g_exec = savedExec;
        fd.body.push_back(Token(TOK_RETURN));
        for (auto &t : exprToks) fd.body.push_back(t);
        fd.body.push_back(Token(TOK_NEWLINE));
    }

    if (g_exec)
    {
        auto capOne = [&](Var &x) {
            if (fd.capBox.find(x.name) != fd.capBox.end()) return;
            if (!x.box) x.box = std::make_shared<Variant>(x.val);
            fd.capBox[x.name] = x.box;
        };
        for (int f = (int)frames.size() - 1; f >= 0; f--)
            for (auto &x : frames[f]) capOne(x);
        for (auto &x : scope) capOne(x);
    }

    funcs.push_back(fd);
    return Variant::makeFunc(fd.name);
}

// 判断当前是不是「标签名 : 循环」的写法
bool Parser::isLoopLabelAhead()
{
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    advance();
    bool ok = false;
    if (current.type == TOK_COLON)
    {
        advance();
        ok = (current.type == TOK_WHILE || current.type == TOK_FOR ||
              current.type == TOK_FOREACH || current.type == TOK_DO);
    }
    lex.restore(snap);
    current = saveTok;
    rollbackRecord();
    return ok;
}

// 把剩下的 token 一路吃到与当前 '{' 配对的 '}' 之后（try 里出错后用）
void skipToBraceEnd(Parser &p)
{
    int depth = 1;
    while (p.current.type != TOK_EOF)
    {
        if (p.current.type == TOK_LBRACE) depth++;
        else if (p.current.type == TOK_RBRACE)
        {
            depth--;
            if (depth == 0) { p.advance(); return; }
        }
        p.advance();
    }
}

// try { ... } catch e { ... }  /  try { ... } catch (e) { ... }
// try { expr } catch [ (类型) 名字 ] { expr }：块里只写一个表达式，命中哪一边就取哪边的值
Variant Parser::parseTryExpr()
{
    bool outer = g_exec;
    advance();   // try
    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after try\n");
        return Variant(0LL);
    }
    advance();

    Lexer::Snap bodySnap = lex.snapshot();
    Token bodyTok = current;

    size_t frameDepthBefore = frames.size();
    size_t stackDepthBefore = g_callStack.size();
    FlowState savedFlow = g_flow;
    bool savedThrow = g_throwErrors;
    bool savedExecIn = g_exec;

    Variant res(0LL);
    bool raised = false;
    Variant errVal(0LL);

    if (outer)
    {
        g_throwErrors = true;
        g_tryDepth++;
    }
    try
    {
        frames.push_back({});
        frameLevel.push_back(true);
        g_exec = outer;
        res = parseExpr();
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        if (current.type != TOK_RBRACE) perr("need '}' after try expression\n");
        else advance();
    }
    catch (const EvalError &e)
    {
        raised = true;
        if (e.fromThrow && g_throwHasVal) errVal = g_throwVal;
        else if (e.fromExit) errVal = Variant((long long)e.exitCode);
        else errVal = Variant(e.msg);
        g_lastErrMsg = e.msg;
        g_lastErrStack = e.stack.empty() ? stackText() : e.stack;
        g_lastErrLine = e.line ? e.line : g_errLine;
        g_lastErrType = e.fromExit ? "int" : variantTypeName(errVal);
        // 出错点可能停在表达式中间：回到块开头，静默重扫到 }
        lex.restore(bodySnap);
        current = bodyTok;
        rollbackRecord();
        bool se2 = g_exec;
        bool sThrow = g_throwErrors;
        int sDepth = g_tryDepth;
        bool sSup = g_suppressErr;
        g_exec = false;
        g_throwErrors = false;
        g_tryDepth = 0;
        g_suppressErr = true;
        while (current.type != TOK_EOF)
        {
            if (current.type == TOK_RBRACE) { advance(); break; }
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
            parseStmt();
        }
        g_suppressErr = sSup;
        g_throwErrors = sThrow;
        g_tryDepth = sDepth;
        g_exec = se2;
        g_flow = savedFlow;
    }

    if (outer)
    {
        g_tryDepth--;
        g_throwErrors = savedThrow;
    }
    while (frames.size() > frameDepthBefore)
    {
        frames.pop_back();
        frameLevel.pop_back();
    }
    if (g_callStack.size() > stackDepthBefore) g_callStack.resize(stackDepthBefore);
    g_exec = savedExecIn;
    g_flow = savedFlow;

    // ---- catch 子句 ----
    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
    if (current.type != TOK_CATCH)
    {
        perr("need catch after try expression\n");
        return res;
    }
    advance();

    std::string varName;
    if (current.type == TOK_LPAREN)
    {
        advance();
        if (isTypeLikeTok(current.type)) advance();
        if (current.type == TOK_IDENT) { varName = current.strVal; advance(); }
        while (current.type != TOK_RPAREN && current.type != TOK_EOF) advance();
        if (current.type == TOK_RPAREN) advance();
    }
    else if (current.type == TOK_IDENT)
    {
        varName = current.strVal;
        advance();
    }

    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after catch\n");
        return res;
    }
    advance();

    Variant catchVal(0LL);
    frames.push_back({});
    frameLevel.push_back(true);
    if (!varName.empty()) declareLocal(varName, errVal);
    g_exec = outer && raised;
    catchVal = parseExpr();
    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
    if (current.type != TOK_RBRACE) perr("need '}' after catch expression\n");
    else advance();
    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExecIn;

    if (!outer) return Variant(0LL);
    return raised ? catchVal : res;
}

void Parser::parseTry()
{
    bool outer = g_exec;
    advance();   // 吃掉 try

    // 关键字和后面的 { 之间允许换行：try\n{ ... } 与 try { ... } 等价
    auto skipBlockGap = [&]() {
        for (int g = 0; g < 64; g++)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_DEDENT || current.type == TOK_SEMI) advance();
            else break;
        }
    };
    skipBlockGap();

    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after try\n");
        return;
    }
    advance();

    // 记下块开头：出异常时从这里重扫，保证能准确停在 try 块尾
    Lexer::Snap trySnap = lex.snapshot();
    Token tryTok = current;

    bool ok = true;
    bool wasExit = false;          // 这次异常是 exit 变的（catch 没接住就继续退出）
    int exitCode = 0;
    Variant errVal(0LL);
    size_t frameDepthBefore = frames.size();
    size_t stackDepthBefore = g_callStack.size();   // 异常把函数帧掀了，调用栈也要一起回滚
    FlowState savedFlow = g_flow;
    bool savedThrow = g_throwErrors;
    bool savedExecIn = g_exec;

    if (outer)
    {
        g_throwErrors = true;
        g_tryDepth++;
    }

    try
    {
        frames.push_back({});
        frameLevel.push_back(true);
        g_exec = outer;
        while (current.type != TOK_RBRACE && current.type != TOK_EOF)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
            {
                advance();
                continue;
            }
            g_exec = outer && g_flow == FLOW_NORMAL;
            parseStmt();
        }
        if (current.type == TOK_RBRACE) advance();
    }
    catch (const EvalError &e)
    {
        ok = false;
        // throw 过来的：拿到原值（可以是 dict / 对象）；运行期错误：拿到错误文本
        if (e.fromThrow && g_throwHasVal) errVal = g_throwVal;
        else if (e.fromExit) errVal = Variant((long long)e.exitCode);
        else errVal = Variant(e.msg);
        wasExit = e.fromExit;
        exitCode = e.exitCode;
        g_lastErrMsg = e.msg;
        g_lastErrStack = e.stack.empty() ? stackText() : e.stack;
        g_lastErrLine = e.line ? e.line : g_errLine;
        g_lastErrType = e.fromExit ? "int" : variantTypeName(errVal);
        // 出错点可能停在嵌套块里：回到 try 块开头，不执行地重扫到块尾
        // 重扫期间静默：语法还是错的（比如 x = 后面空着），不该再抛一次把 catch 冲掉
        lex.restore(trySnap);
        current = tryTok;
        rollbackRecord();
        bool se2 = g_exec;
        bool sThrow = g_throwErrors;
        int  sDepth = g_tryDepth;
        bool sSup = g_suppressErr;
        g_exec = false;
        g_throwErrors = false;
        g_tryDepth = 0;
        g_suppressErr = true;
        while (current.type != TOK_EOF)
        {
            if (current.type == TOK_RBRACE) { advance(); break; }
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
            parseStmt();
        }
        g_suppressErr = sSup;
        g_throwErrors = sThrow;
        g_tryDepth = sDepth;
        g_exec = se2;
        g_flow = savedFlow;
    }

    if (outer)
    {
        g_tryDepth--;
        g_throwErrors = savedThrow;
    }
    while (frames.size() > frameDepthBefore)
    {
        frames.pop_back();
        frameLevel.pop_back();
    }
    if (g_callStack.size() > stackDepthBefore) g_callStack.resize(stackDepthBefore);
    g_exec = savedExecIn;

    // 块结束后允许换行再写 catch / finally：} catch e { 与 }\n catch e { 等价
    skipBlockGap();

    // ---------- catch（可以写多个，按异常类型从上往下匹配）----------
    bool hasCatch = (current.type == TOK_CATCH);
    if (!hasCatch)
    {
        if (current.type != TOK_FINALLY)
        {
            perr("need 'catch' or 'finally' after try block\n");
            return;
        }
    }

    bool caught = false;
    while (current.type == TOK_CATCH)
    {
        advance();
        std::string ev;
        TokenType et = TOK_EOF;          // 异常的期望类型（str / int / 类名 ...）
        std::string ecls;
        if (current.type == TOK_LPAREN)
        {
            advance();
            // catch (e) / catch (str e) / catch (MyError e)
            if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_STR ||
                current.type == TOK_CHR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
                current.type == TOK_PTR)
            {
                et = current.type;
                advance();
            }
            else if (current.type == TOK_IDENT)
            {
                // 类型名可以是 geo.Vec / a.b.C 这种全名
                std::string cls = scanClassPath();
                if (!cls.empty())
                {
                    ecls = cls;
                    if (current.type == TOK_IDENT) { ev = current.strVal; advance(); }   // catch (Point p)
                }
                else
                {
                    // 两个标识符连写 = 类名 + 变量名
                    Lexer::Snap s0 = lex.snapshot();
                    Token t0 = current;
                    markRecord();
                    std::string first = current.strVal;
                    advance();
                    bool two = (current.type == TOK_IDENT);
                    lex.restore(s0);
                    current = t0;
                    rollbackRecord();
                    if (two) { ecls = first; advance(); }
                }
            }
            if (current.type == TOK_IDENT && ev.empty()) { ev = current.strVal; advance(); }
            if (current.type == TOK_RPAREN) advance();
            else perr("catch missing )\n");
        }
        else if (current.type == TOK_IDENT)
        {
            ev = current.strVal;
            advance();
        }
        skipBlockGap();
        if (current.type != TOK_LBRACE)
        {
            perr("need '{' after catch\n");
            return;
        }
        advance();

        bool match = false;
        if (!ok)
        {
            if (!ecls.empty())
                match = (errVal.tag == Variant::TAG_OBJ &&
                         isA(std::get<ObjT>(errVal.data).type, ecls));
            else if (et != TOK_EOF)
            {
                switch (et)
                {
                    case TOK_INT:   match = (errVal.tag == Variant::TAG_INT || errVal.tag == Variant::TAG_BIG); break;
                    case TOK_FLOAT: match = (errVal.tag == Variant::TAG_FLOAT); break;
                    case TOK_STR:   match = (errVal.tag == Variant::TAG_STR); break;
                    case TOK_CHR:   match = (errVal.tag == Variant::TAG_CHR); break;
                    case TOK_ARRAY: match = (errVal.tag == Variant::TAG_ARRAY); break;
                    case TOK_DICT:  match = (errVal.tag == Variant::TAG_DICT); break;
                    case TOK_PTR:   match = (errVal.tag == Variant::TAG_PTR); break;
                    default:        match = true; break;
                }
            }
            else match = true;       // catch (e)：兜底
        }

        bool take = (!ok && !caught && match);
        if (take)
        {
            caught = true;
            g_lastErrType = ecls.empty() ? variantTypeName(errVal) : ecls;
            if (outer && !ev.empty()) setVar(ev, errVal);
        }
        parseBraceBody(outer && take, true);

        if (ok) g_exec = outer;
        skipBlockGap();
    }

    // ---------- finally ----------
    if (current.type == TOK_FINALLY)
    {
        advance();
        skipBlockGap();
        if (current.type != TOK_LBRACE)
        {
            perr("need '{' after finally\n");
            return;
        }
        advance();
        bool savedExecF = g_exec;
        FlowState flowBefore = g_flow;
        if (outer) g_exec = true;       // finally 一定跑，不管上面成没成
        g_flow = FLOW_NORMAL;           // try 里的 return/break 先存着
        parseBraceBody(outer, true);
        if (g_flow == FLOW_NORMAL) g_flow = flowBefore;   // finally 自己没 return/break 就还原
        g_exec = savedExecF;
    }

    // 没有 catch 接住：finally 跑完了继续往外抛
    if (!ok && !caught && g_exec)
    {
        if (wasExit) throw ExitSignal{exitCode};   // exit 没被接住：照原样退出
        EvalError ex;
        ex.fromExit = false;
        if (g_throwHasVal)
        {
            ex.fromThrow = true;
            int ln = g_lastErrLine ? g_lastErrLine : g_errLine;
            ex.msg = "line " + std::to_string(ln) + ": thrown: " + throwText(errVal);
        }
        else ex.msg = g_lastErrMsg.empty() ? toStr(errVal) : g_lastErrMsg;
        ex.stack = g_lastErrStack;
        ex.line = g_lastErrLine;
        throw ex;
    }
}

// import "other.esc"：读进来，在当前作用域里执行
bool loadSourceFile(const std::string &path, std::string &out);
int g_importDepth = 0;
// 当前正在执行的那个脚本所在目录，import 的相对路径按它找
std::string g_scriptDir;

std::string dirOfPath(const std::string &p)
{
    size_t s = p.find_last_of("\\/");
    return (s == std::string::npos) ? std::string("") : p.substr(0, s + 1);
}

bool isAbsPath(const std::string &p)
{
    if (p.size() > 1 && p[1] == ':') return true;
    return !p.empty() && (p[0] == '/' || p[0] == '\\');
}

// -> func(int, str) -> bool：读参数类型列表和可选返回类型。进来时 current 停在 '(' 上。
// 签名只用来做返回值检查（arity + 是不是函数值），不做运行期类型强转。
void Parser::parseRetFuncSig(std::vector<std::string> &params, std::string &retName)
{
    if (current.type != TOK_LPAREN) return;
    advance();   // '('
    if (current.type != TOK_RPAREN)
    {
        while (current.type != TOK_EOF)
        {
            if (current.type == TOK_ELLIPSIS) { params.push_back("..."); advance(); }
            else if (isTypeLikeTok(current.type))
            {
                params.push_back(current.strVal);
                advance();
                skipTypeArgs();   // func(array<int>) 这种
            }
            else { perr("bad type in -> func(...)\n"); return; }
            if (current.type == TOK_COMMA) { advance(); continue; }
            break;
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else { perr("-> func(...) missing )\n"); return; }
    if (current.type == TOK_ARROW)
    {
        advance();
        if (isTypeLikeTok(current.type))
        {
            retName = current.strVal;
            advance();
            skipTypeArgs();
        }
        else perr("need a type after '->' in -> func(...)\n");
    }
}

// 跳过 <T> / <K, V>：泛型标注只是文档，值都是 Variant，不做类型约束
void Parser::skipTypeArgs()
{
    if (current.type != TOK_LT) return;
    int depth = 0;
    while (current.type != TOK_EOF)
    {
        if (current.type == TOK_LT) depth++;
        else if (current.type == TOK_GT)
        {
            depth--;
            if (depth <= 0) { advance(); return; }
        }
        else if (current.type == TOK_GE)     // >= 当成 > 收尾（少见但别卡死）
        {
            depth -= 2;
            if (depth <= 0) { advance(); return; }
        }
        else if (current.type == TOK_SHR)    // array<array<int>>：`>>` 被词法当成右移
        {
            depth -= 2;
            if (depth <= 0) { advance(); return; }
        }
        advance();
    }
}

// func f<T, U>：把尖括号里的类型参数名收集出来（不收集的话 <T> 只是被跳过）
std::vector<std::string> Parser::collectTypeParams(std::map<std::string, std::vector<std::string>> *cons)
{
    std::vector<std::string> out;
    if (current.type != TOK_LT) return out;
    advance();
    int depth = 1;
    std::string cur;                 // 正在读的类型参数名
    while (current.type != TOK_EOF && depth > 0)
    {
        if (current.type == TOK_LT) depth++;
        else if (current.type == TOK_GT)
        {
            depth--;
            if (depth == 0) { advance(); break; }
        }
        else if (current.type == TOK_GE)
        {
            depth -= 2;
            if (depth <= 0) { advance(); break; }
        }
        else if (depth == 1 && current.type == TOK_IDENT && cur.empty())
        {
            cur = current.strVal;
            out.push_back(cur);
            g_typeParamNames.insert(cur);   // 记下来：方法体里 T v = ... 也算声明
            advance();
            continue;
        }
        else if (depth == 1 && current.type == TOK_COLON && !cur.empty())
        {
            // 约束：T: int|float|str —— 收集白名单，类型名可以是关键字也可以是自定义类名
            advance();
            std::vector<std::string> allow;
            while (true)
            {
                if (current.type == TOK_IDENT) allow.push_back(current.strVal);
                else if (current.type == TOK_INT) allow.push_back("int");
                else if (current.type == TOK_FLOAT) allow.push_back("float");
                else if (current.type == TOK_CHR) allow.push_back("chr");
                else if (current.type == TOK_STR) allow.push_back("str");
                else if (current.type == TOK_ARRAY) allow.push_back("array");
                else if (current.type == TOK_DICT) allow.push_back("dict");
                else break;
                advance();
                if (current.type == TOK_BITOR) { advance(); continue; }   // 多个白名单用 | 连
                break;
            }
            // T: any = 不设约束
            if (cons && !allow.empty() && !(allow.size() == 1 && allow[0] == "any")) (*cons)[cur] = allow;
            cur.clear();
            continue;
        }
        else if (depth == 1 && current.type == TOK_COMMA) cur.clear();
        advance();
    }
    return out;
}

// 把当前写着的类型读成一个描述串：int / str / T / array<T> / dict<str, T> / Point
std::string Parser::parseTypeDesc()
{
    std::string base;
    if (current.type == TOK_INT) base = "int";
    else if (current.type == TOK_FLOAT) base = "float";
    else if (current.type == TOK_CHR) base = "chr";
    else if (current.type == TOK_STR) base = "str";
    else if (current.type == TOK_ARRAY) base = "array";
    else if (current.type == TOK_DICT) base = "dict";
    else if (current.type == TOK_PTR) base = "ptr";
    else if (current.type == TOK_LET || current.type == TOK_VAR) base = "";
    else if (current.type == TOK_VOID) base = "void";
    else if (current.type == TOK_IDENT) base = current.strVal;   // 类名 / 泛型参数名
    else { base = ""; }

    if (!base.empty()) advance();
    else if (current.type != TOK_EOF) advance();

    if (current.type != TOK_LT) return base;

    std::vector<std::string> inner;
    std::string cur;
    advance();
    int depth = 1;
    while (current.type != TOK_EOF && depth > 0)
    {
        if (current.type == TOK_LT) { depth++; cur += "<"; }
        else if (current.type == TOK_GT)
        {
            depth--;
            if (depth == 0) { advance(); break; }
            cur += ">";
        }
        else if (current.type == TOK_GE)
        {
            if (depth == 2) { cur += ">"; depth = 0; advance(); break; }
            depth -= 2;
            if (depth <= 0) { advance(); break; }
            cur += ">";
        }
        else if (current.type == TOK_SHR)   // array<array<T>>：最后的 `>>` 被词法当成右移
        {
            if (depth == 2) { cur += ">"; depth = 0; advance(); break; }   // 前一个 `>` 闭合内层
            if (depth < 2) { depth = 0; advance(); break; }
            depth -= 2;
            cur += ">>";
        }
        else if (current.type == TOK_COMMA) { inner.push_back(cur); cur.clear(); }
        else if (current.type == TOK_IDENT) cur += current.strVal;
        else if (current.type == TOK_INT) cur += "int";
        else if (current.type == TOK_FLOAT) cur += "float";
        else if (current.type == TOK_CHR) cur += "chr";
        else if (current.type == TOK_STR) cur += "str";
        else if (current.type == TOK_ARRAY) cur += "array";
        else if (current.type == TOK_DICT) cur += "dict";
        advance();
    }
    if (!cur.empty()) inner.push_back(cur);

    std::string out = base + "<";
    for (size_t i = 0; i < inner.size(); i++)
    {
        if (i) out += ",";
        out += inner[i];
    }
    out += ">";
    return out;
}

void Parser::parseImport()
{

    advance();   // 吃掉 import
    std::string path;
    if (current.type == TOK_STRING || current.type == TOK_RSTRING)
    {
        path = current.strVal;
        advance();
    }
    else
    {
        // import math.esc / import lib/json.esc / import ../a.esc：允许不带引号
        std::string acc;
        while (current.type != TOK_NEWLINE && current.type != TOK_SEMI &&
               current.type != TOK_EOF && current.type != TOK_RBRACE)
        {
            if (current.type == TOK_IDENT && current.strVal == "as") break;
            if (current.type == TOK_DOT) acc += ".";
            else if (current.type == TOK_DOTDOT) acc += "..";
            else if (current.type == TOK_SLASH) acc += "/";
            else if (current.type == TOK_BACKSLASH) acc += "\\";   // Windows 习惯写法也认
            else if (current.type == TOK_COLON) acc += ":";        // import pkg:xxx 裸写法
            else if (current.type == TOK_USEROP) acc += current.strVal;   // import pkg:xxx@v1 的 @
            else if (current.type == TOK_IDENT) acc += current.strVal;
            else if (!current.strVal.empty()) acc += current.strVal;   // 关键字也当路径片段：lib/str.esc 里的 str
            else if (current.type == TOK_NUMBER)
            {
                char buf[64];
                if (current.isFloatLit) snprintf(buf, sizeof(buf), "%g", current.numberVal);
                else snprintf(buf, sizeof(buf), "%lld", (long long)(current.hasInt ? current.intVal : (long long)current.numberVal));
                acc += buf;
            }
            else break;
            advance();
        }
        path = acc;
        if (path.empty())
        {
            perr("need a file path after import\n");
            return;
        }
    }

    // import "x.esc" as ns：模块命名空间
    std::string alias;
    if (current.type == TOK_IDENT && current.strVal == "as")
    {
        advance();
        // 别名允许用类型关键字（as str / as array）：词法层已经把 "str." 当成员访问处理，
        // 所以 import "str.esc" as str 之后 str.upper(...) 能直接用
        if (current.type != TOK_IDENT && !isTypeKwToken(current.type))
        {
            perr("need a namespace name after 'as'\n");
            return;
        }
        alias = current.strVal;
        advance();
    }

    if (!g_exec)
    {
        // --check 下也要顺着 import 把模块解析一遍（只吃语法，不执行）
        if (g_checkMode && !path.empty()) runFileInCurrentScope(path);
        return;   // 没命中的分支里不执行
    }
    // 不带 as：按文件名自动挂一个命名空间，同时把成员并进当前作用域（老行为）
    // 于是 import time 之后，既可以直接 sleep()，也能写 time.sleep()
    if (!alias.empty())
    {
        importAsNamespace(path, alias);
        return;
    }
    std::string autoNs;
    if (path.compare(0, 4, "pkg:") == 0)
    {
        // import "pkg:demo" → 命名空间用 demo（去掉 pkg: 前缀、@版本、子路径）
        std::string r = path.substr(4);
        size_t sl = r.find_last_of('/');
        if (sl != std::string::npos) r = r.substr(sl + 1);   // pkg:a/sub/util.esc → 用 util
        size_t atv = r.find('@');
        if (atv != std::string::npos) r = r.substr(0, atv);  // pkg:a@v1 → a
        autoNs = moduleBaseName(r);
    }
    else autoNs = moduleBaseName(path);
    // 模块名是关键字时一般不能当命名空间；但类型关键字（str/int/array/dict...）放宽，
    // 词法层已经允许 "str." 当成员访问，所以 import lib/str.esc 之后 str.upper(...) 能用
    TokenType at = autoNs.empty() ? TOK_IDENT : checkKeyword(autoNs);
    if (autoNs.empty() || (at != TOK_IDENT && !isTypeKwToken(at))) runFileInCurrentScope(path);
    else importAsNamespace(path, autoNs, true);
}

// 找到 import 的真实路径：先按当前工作目录，再按脚本所在目录
// 库搜索路径：import "math.esc" 这种只给文件名的写法，依次搜
//   1) 当前脚本目录  2) 脚本目录/lib  3) exe 目录/lib  4) $ESC_LIB
// 解释器自身的完整路径（--pack 要复制自己）
static std::string selfExePath()
{
    char buf[4096];
#ifdef _WIN32
    unsigned long n = GetModuleFileNameA(nullptr, buf, sizeof(buf) - 1);
#elif defined(__APPLE__)
    uint32_t sz = (uint32_t)sizeof(buf) - 1;
    long n = (_NSGetExecutablePath(buf, &sz) == 0) ? (long)strlen(buf) : -1;
#else
    long n = (long)readlink("/proc/self/exe", buf, sizeof(buf) - 1);
#endif
    if (n <= 0) return std::string();
    buf[n] = 0;
    return ansiToUtf8(std::string(buf));
}

static std::string exeDirPath()
{
    char buf[4096];
#ifdef _WIN32
    unsigned long n = GetModuleFileNameA(nullptr, buf, sizeof(buf) - 1);
#elif defined(__APPLE__)
    uint32_t sz = (uint32_t)sizeof(buf) - 1;
    long n = (_NSGetExecutablePath(buf, &sz) == 0) ? (long)strlen(buf) : -1;
#else
    long n = (long)readlink("/proc/self/exe", buf, sizeof(buf) - 1);
#endif
    if (n <= 0) return std::string(".");
    buf[n] = 0;
    std::string p = ansiToUtf8(std::string(buf));   // GetModuleFileNameA 给的是 ANSI，内部统一 UTF-8
    size_t s = p.find_last_of("/\\");
    return (s == std::string::npos) ? std::string(".") : p.substr(0, s + 1);
}

// import 的搜索根目录：脚本所在目录及往上几级、exe 目录及上一级、环境变量 ESC_LIB、~/.esc/
static std::string homeDirPath();

static std::vector<std::string> importSearchRoots()
{
    std::vector<std::string> roots;
    auto pushRoot = [&roots](const std::string &d)
    {
        if (d.empty()) return;
        std::string x = d;
        if (x.back() != '/' && x.back() != '\\') x += "/";
        for (size_t i = 0; i < roots.size(); i++)
            if (roots[i] == x) return;
        roots.push_back(x);
    };
    if (!g_scriptDir.empty())
    {
        std::string d = g_scriptDir;
        for (int lv = 0; lv < 4 && !d.empty(); lv++)
        {
            pushRoot(d);
            std::string t = d;
            if (!t.empty() && (t.back() == '/' || t.back() == '\\')) t.pop_back();
            size_t s = t.find_last_of("/\\");
            if (s == std::string::npos) break;
            d = t.substr(0, s + 1);
            if (d.size() <= 3) { pushRoot(d); break; }   // 到盘根（E:/）就停
        }
    }
    std::string ed = exeDirPath();
    pushRoot(ed);
    {
        std::string up = ed;
        while (!up.empty() && (up.back() == '/' || up.back() == '\\')) up.pop_back();
        size_t s = up.find_last_of("/\\");
        if (s != std::string::npos) pushRoot(up.substr(0, s + 1));
    }
    const char *el = getenv("ESC_LIB");
    if (el && el[0]) pushRoot(ansiToUtf8(el));
    // 用户级库目录：~/.esc/lib/*.esc —— 放进去之后任何位置的脚本 import 名字就能用
    std::string hm = homeDirPath();
    if (!hm.empty()) pushRoot(hm + "/.esc/");
    return roots;
}

// 路径最后一段有没有扩展名："rand" 没有，"rand.esc" 有
static bool pathHasExt(const std::string &p)
{
    size_t s = p.find_last_of("/\\");
    std::string base = (s == std::string::npos) ? p : p.substr(s + 1);
    size_t dot = base.find_last_of('.');
    return dot != std::string::npos && dot > 0;
}

// 找到 import 的真实路径。
//   相对路径依次按「原样（当前工作目录）→ 脚本目录及往上几级 → exe 目录及上一级 → ESC_LIB」找；
//   没写扩展名自动补 .esc；
//   只给名字（不带目录）时还会去各根目录下的 lib/ 找，所以 import rand 和 import "rand.esc" 都能命中 lib/rand.esc。
// ---------------------------------------------------------------
// 包管理：esc --add <owner/repo[@tag]> / esc --pkg list|remove
//   包放在 ~/.esc/pkg/<repo>/<版本>/，版本默认 latest（仓库 HEAD）
//   脚本里 import "pkg:<repo>" 或 import "pkg:<repo>/util.esc"
//   下载解压借系统自带的 curl / tar（Win10 1803+、macOS、Linux 都有）
// ---------------------------------------------------------------
static std::string homeDirPath()
{
    const char *h = getenv("USERPROFILE");
    if (!h || !h[0]) h = getenv("HOME");
    if (!h || !h[0]) return std::string();
    std::string s = ansiToUtf8(std::string(h));
    while (!s.empty() && (s.back() == '/' || s.back() == '\\')) s.pop_back();
    return s;
}

static std::string pkgRootPath()
{
    std::string h = homeDirPath();
    if (h.empty()) h = ".";
    return h + "/.esc/pkg/";
}

static bool isDirPath(const std::string &p)
{
    struct stat st;
    if (stat(ioPath(p).c_str(), &st) != 0) return false;
    return (st.st_mode & S_IFDIR) != 0;
}

static bool fileExistsP(const std::string &p)
{
    std::ifstream f(ioPath(p), std::ios::binary);
    return f.good();
}

// 逐级建目录（"C:/a/b/c" 这种），已存在不算错
static bool makeDirsRec(const std::string &dir)
{
    if (dir.empty()) return false;
    std::string norm;
    for (size_t i = 0; i < dir.size(); i++) norm += (dir[i] == '\\') ? '/' : dir[i];
    std::string cur;
    for (size_t i = 0; i < norm.size(); i++)
    {
        cur += norm[i];
        if (norm[i] != '/') continue;
        if (cur.size() <= 1) continue;
        if (cur.size() == 3 && cur[1] == ':') continue;   // "C:/" 盘根不建
        escMkdir(ioPath(cur).c_str());
    }
    if (!isDirPath(norm)) escMkdir(ioPath(norm).c_str());
    return isDirPath(norm);
}

static void listDirNames(const std::string &dir, std::vector<std::string> &files, std::vector<std::string> &dirs)
{
    DIR *d = opendir(ioPath(dir).c_str());
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != nullptr)
    {
        std::string n = e->d_name;
        if (n == "." || n == "..") continue;
        if (isDirPath(dir + "/" + n)) dirs.push_back(n);
        else files.push_back(n);
    }
    closedir(d);
    std::sort(files.begin(), files.end());
    std::sort(dirs.begin(), dirs.end());
}

static bool removeDirRec(const std::string &dir)
{
    if (dir.empty()) return false;
    if (!isDirPath(dir)) { std::remove(ioPath(dir).c_str()); return true; }
    std::vector<std::string> fs, ds;
    listDirNames(dir, fs, ds);
    for (size_t i = 0; i < fs.size(); i++) std::remove(ioPath(dir + "/" + fs[i]).c_str());
    for (size_t i = 0; i < ds.size(); i++) removeDirRec(dir + "/" + ds[i]);
    escRmdir(ioPath(dir).c_str());
    return true;
}

static bool copyDirRec(const std::string &from, const std::string &to)
{
    if (!makeDirsRec(to)) return false;
    std::vector<std::string> fs, ds;
    listDirNames(from, fs, ds);
    for (size_t i = 0; i < fs.size(); i++)
    {
        std::ifstream in(ioPath(from + "/" + fs[i]), std::ios::binary);
        std::ofstream out(ioPath(to + "/" + fs[i]), std::ios::binary);
        if (!in.is_open() || !out.is_open()) return false;
        out << in.rdbuf();
    }
    for (size_t i = 0; i < ds.size(); i++)
        if (!copyDirRec(from + "/" + ds[i], to + "/" + ds[i])) return false;
    return true;
}

static bool pkgTokenOk(const std::string &s)
{
    if (s.empty() || s.size() > 100) return false;
    for (size_t i = 0; i < s.size(); i++)
    {
        char c = s[i];
        if (isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-') continue;
        return false;
    }
    return true;
}

struct PkgSpecT
{
    std::string owner, repo, ver;
};

// 认这些写法：owner/repo、owner/repo@v1.2、https://github.com/owner/repo[.git]
static bool parsePkgSpec(const std::string &in, PkgSpecT &out)
{
    std::string s = in;
    if (s.rfind("https://github.com/", 0) == 0) s = s.substr(19);
    else if (s.rfind("http://github.com/", 0) == 0) s = s.substr(18);
    while (!s.empty() && (s.back() == '/' || s.back() == ' ')) s.pop_back();
    out.ver = "latest";
    size_t at = s.find('@');
    if (at != std::string::npos) { out.ver = s.substr(at + 1); s = s.substr(0, at); }
    if (s.size() > 4 && s.compare(s.size() - 4, 4, ".git") == 0) s = s.substr(0, s.size() - 4);
    size_t sl = s.find('/');
    if (sl == std::string::npos) return false;
    out.owner = s.substr(0, sl);
    out.repo = s.substr(sl + 1);
    if (out.repo.find('/') != std::string::npos) return false;
    return pkgTokenOk(out.owner) && pkgTokenOk(out.repo) && pkgTokenOk(out.ver);
}

// import "pkg:xxx" 的真身：在 ~/.esc/pkg/<repo>/<ver>/ 里按 根目录 / lib/ / src/ 找
bool resolvePkgImport(const std::string &restIn, std::string &src, std::string &real)
{
    std::string rest = restIn;
    while (!rest.empty() && (rest[0] == ' ' || rest[0] == '\t')) rest.erase(rest.begin());
    while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\t' || rest.back() == ';')) rest.pop_back();
    if (rest.empty()) return false;

    std::string name = rest, sub;
    size_t sl = rest.find('/');
    if (sl != std::string::npos) { name = rest.substr(0, sl); sub = rest.substr(sl + 1); }
    std::string ver;
    size_t at = name.find('@');
    if (at != std::string::npos) { ver = name.substr(at + 1); name = name.substr(0, at); }
    if (name.empty()) return false;

    std::string base = pkgRootPath() + name + "/";
    std::vector<std::string> vers;
    if (!ver.empty()) vers.push_back(ver);
    else
    {
        std::vector<std::string> fs;
        listDirNames(base, fs, vers);
        for (size_t i = 0; i < vers.size(); i++)       // 没写版本时 latest 优先
            if (vers[i] == "latest")
            {
                std::string v = vers[i];
                vers.erase(vers.begin() + i);
                vers.insert(vers.begin(), v);
                break;
            }
    }

    std::vector<std::string> cands;
    for (size_t i = 0; i < vers.size(); i++)
    {
        std::string r = base + vers[i] + "/";
        std::string rel = sub.empty() ? (name + ".esc") : sub;
        bool hasExt = pathHasExt(rel);
        cands.push_back(r + rel);
        if (!hasExt) cands.push_back(r + rel + ".esc");
        cands.push_back(r + "lib/" + rel);
        if (!hasExt) cands.push_back(r + "lib/" + rel + ".esc");
        if (sub.empty())
        {
            cands.push_back(r + "src/" + name + ".esc");
            cands.push_back(r + "lib.esc");
            cands.push_back(r + "main.esc");
        }
    }
    // 包没装 / --build 出来的 exe：按文件名碰一下磁盘同名文件与内嵌库表
    cands.push_back(name + ".esc");
    cands.push_back("lib/" + name + ".esc");

    for (size_t i = 0; i < cands.size(); i++)
        if (loadSourceFile(cands[i], src)) { real = cands[i]; return true; }
    return false;
}

static int pkgInstall(const std::string &specIn)
{
    PkgSpecT sp;
    if (!parsePkgSpec(specIn, sp))
    {
        printf("包名写成 owner/repo（可加 @tag），例如： esc --add janasky/EasyScript-lib@v1\n");
        return 2;
    }
    std::string root = pkgRootPath();
    std::string dst = root + sp.repo + "/" + sp.ver;
    if (isDirPath(dst))
    {
        printf("已经装过：%s\n", dst.c_str());
        printf("要重装先删掉： esc --pkg remove %s@%s\n", sp.repo.c_str(), sp.ver.c_str());
        return 1;
    }
    if (!makeDirsRec(root)) { printf("建不了包目录：%s\n", root.c_str()); return 2; }

    std::string tmp = root + ".tmp-" + sp.repo + "-" + sp.ver;
    removeDirRec(tmp);
    if (!makeDirsRec(tmp)) { printf("建不了临时目录：%s\n", tmp.c_str()); return 2; }

    std::string url = "https://codeload.github.com/" + sp.owner + "/" + sp.repo + "/zip/" +
                      (sp.ver == "latest" ? std::string("HEAD") : ("refs/tags/" + sp.ver));
    std::string zip = tmp + "/pkg.zip";
    printf("下载 %s\n", url.c_str());
    std::string cmd = "curl -L -s -S -f --retry 3 --retry-delay 2 --connect-timeout 20 -o \"" +
                      ioPath(zip) + "\" \"" + url + "\"";
    int rc = system(cmd.c_str());
    if (rc != 0 || !fileExistsP(zip))
    {
        printf("下载失败：%s\n", url.c_str());
        printf("  包名/标签是否写对？GitHub 直连不稳时多试两遍\n");
        removeDirRec(tmp);
        return 1;
    }
    printf("解压…\n");
    cmd = "tar -xf \"" + ioPath(zip) + "\" -C \"" + ioPath(tmp) + "\"";
    rc = system(cmd.c_str());
    std::vector<std::string> fs, subs;
    listDirNames(tmp, fs, subs);
    if (rc != 0 || subs.size() != 1)
    {
        printf("解压失败（系统里要有 tar：Win10 1803+ / macOS / Linux 自带）\n");
        removeDirRec(tmp);
        return 1;
    }

    std::string srcDir = tmp + "/" + subs[0];
    makeDirsRec(root + sp.repo + "/");
    bool ok = (std::rename(ioPath(srcDir).c_str(), ioPath(dst).c_str()) == 0);
    if (!ok) ok = copyDirRec(srcDir, dst);
    if (!ok)
    {
        printf("放到 %s 失败\n", dst.c_str());
        removeDirRec(tmp);
        return 1;
    }
    saveTextFile(dst + "/.pkgmeta",
                 "owner=" + sp.owner + "\nrepo=" + sp.repo + "\nver=" + sp.ver + "\nurl=" + url + "\n", false);
    removeDirRec(tmp);
    printf("装好了：%s\n", dst.c_str());
    printf("脚本里这样用： import \"pkg:%s\"\n", sp.repo.c_str());
    return 0;
}

static int pkgListCmd()
{
    std::string root = pkgRootPath();
    std::vector<std::string> fs, repos;
    listDirNames(root, fs, repos);
    if (repos.empty())
    {
        printf("还没有装任何包（目录：%s）\n", root.c_str());
        printf("装一个： esc --add owner/repo[@tag]\n");
        return 0;
    }
    int shown = 0;
    for (size_t i = 0; i < repos.size(); i++)
    {
        if (repos[i].compare(0, 5, ".tmp-") == 0) continue;
        std::vector<std::string> vf, vers;
        listDirNames(root + repos[i] + "/", vf, vers);
        for (size_t k = 0; k < vers.size(); k++)
        {
            std::vector<std::string> ef, ed;
            listDirNames(root + repos[i] + "/" + vers[k] + "/", ef, ed);
            printf("  %-26s %-12s  %d 个文件\n", repos[i].c_str(), vers[k].c_str(), (int)ef.size());
            shown++;
        }
    }
    printf("\n共 %d 个已装包（%s）\n", shown, root.c_str());
    printf("用法： import \"pkg:<名字>\"   卸载： esc --pkg remove <名字>[@版本]\n");
    return 0;
}

static int pkgRemoveCmd(const std::string &specIn)
{
    std::string name = specIn, ver;
    size_t at = name.find('@');
    if (at != std::string::npos) { ver = name.substr(at + 1); name = name.substr(0, at); }
    size_t sl = name.find('/');
    if (sl != std::string::npos) name = name.substr(sl + 1);
    if (!pkgTokenOk(name)) { printf("包名不合法：%s\n", name.c_str()); return 2; }
    std::string root = pkgRootPath();
    std::vector<std::string> targets;
    if (!ver.empty()) targets.push_back(ver);
    else { std::vector<std::string> fs, vers; listDirNames(root + name + "/", fs, vers); targets = vers; }
    if (targets.empty()) { printf("没装过这个包：%s\n", name.c_str()); return 1; }
    for (size_t i = 0; i < targets.size(); i++)
    {
        std::string d = root + name + "/" + targets[i];
        if (!isDirPath(d)) { printf("没装过：%s@%s\n", name.c_str(), targets[i].c_str()); continue; }
        removeDirRec(d);
        printf("已删除 %s@%s\n", name.c_str(), targets[i].c_str());
    }
    std::vector<std::string> fs2, vers2;
    listDirNames(root + name + "/", fs2, vers2);
    if (vers2.empty()) removeDirRec(root + name + "/");
    return 0;
}

// ---------------------------------------------------------
// 包索引：esc --pkg update（强制刷新） / esc --pkg search <关键词>
// 索引是一份纯文本清单（每行「仓库 \t 描述 \t 标签」，# 开头是注释），
// 托管在 GitHub Pages 上，用系统 curl 拉下来缓存在 ~/.esc/pkg/index.txt。
// 故意不解析 JSON：清单是人手写的，纯文本既能直接编辑，也能一行行 grep。
// 清单地址可用环境变量 ESC_PKG_INDEX 覆盖（内网/镜像/自建索引）。
// ---------------------------------------------------------
static std::string pkgIndexUrl()
{
    const char *e = getenv("ESC_PKG_INDEX");
    if (e && e[0]) return std::string(e);
    return std::string("https://janasky.github.io/EasyScript/pkg-index.txt");
}

static std::string pkgIndexCachePath() { return pkgRootPath() + "index.txt"; }

static bool fetchPkgIndex(bool force)
{
    std::string cache = pkgIndexCachePath();
    if (!force && fileExistsP(cache)) return true;
    makeDirsRec(pkgRootPath());
    std::string tmp = cache + ".part";
    std::string url = pkgIndexUrl();
    std::string cmd = "curl -L -s -S -f --retry 2 --connect-timeout 15 -o \"" + ioPath(tmp) + "\" \"" + url + "\"";
    int rc = system(cmd.c_str());
    if (rc != 0 || !fileExistsP(tmp))
    {
        ::remove(ioPath(tmp).c_str());
        printf("拉索引失败（%s）\n", url.c_str());
        if (fileExistsP(cache)) printf("先用本地缓存继续：%s\n", cache.c_str());
        return fileExistsP(cache);
    }
    ::rename(ioPath(tmp).c_str(), ioPath(cache).c_str());
    printf("索引已更新：%s\n", cache.c_str());
    return true;
}

static std::string lowerAscii(std::string s)
{
    for (size_t i = 0; i < s.size(); i++)
        if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] - 'A' + 'a');
    return s;
}

static int pkgSearchCmd(const std::string &kwIn)
{
    if (!fetchPkgIndex(false)) return 1;
    std::ifstream f(ioPath(pkgIndexCachePath()).c_str());
    if (!f)
    {
        printf("读不到索引：%s\n", pkgIndexCachePath().c_str());
        return 1;
    }
    std::string kw = lowerAscii(kwIn);
    int hit = 0, total = 0;
    std::string line;
    while (std::getline(f, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> col;
        std::string cur;
        for (size_t i = 0; i <= line.size(); i++)
        {
            if (i == line.size() || line[i] == '\t') { col.push_back(cur); cur.clear(); }
            else cur += line[i];
        }
        while (!col.empty() && col.back().empty()) col.pop_back();
        if (col.empty() || col[0].empty()) continue;
        total++;
        if (!kw.empty())
        {
            bool match = false;
            for (size_t c = 0; c < col.size() && !match; c++)
                if (lowerAscii(col[c]).find(kw) != std::string::npos) match = true;
            if (!match) continue;
        }
        hit++;
        printf("  %-30s %s\n", col[0].c_str(), col.size() > 1 ? col[1].c_str() : "");
        if (col.size() > 2 && !col[2].empty()) printf("  %-30s [%s]\n", "", col[2].c_str());
    }
    if (hit == 0)
    {
        if (kw.empty()) printf("索引是空的（%s）\n", pkgIndexCachePath().c_str());
        else printf("索引里没有匹配「%s」的包（共 %d 条）\n", kwIn.c_str(), total);
        return 0;
    }
    printf("\n共 %d 个匹配%s（索引 %d 条，缓存 %s）\n", hit, kw.empty() ? "" : "，以下都能直接装",
           total, pkgIndexCachePath().c_str());
    printf("安装： esc --add <仓库名>[@tag]\n");
    return 0;
}

static int pkgCommand(const std::string &action, const std::string &arg)
{
    if (action == "list" || action == "ls") return pkgListCmd();
    if (action == "remove" || action == "rm" || action == "del")
    {
        if (arg.empty()) { printf("用法： esc --pkg remove <包名>[@版本]\n"); return 2; }
        return pkgRemoveCmd(arg);
    }
    if (action == "search" || action == "find") return pkgSearchCmd(arg);
    if (action == "update" || action == "refresh")
    {
        if (!fetchPkgIndex(true)) return 1;
        return 0;
    }
    printf("--pkg 认这些：list / search <kw> / update / remove <包名>[@版本]\n");
    return 2;
}
bool resolveImportPath(const std::string &pathIn, std::string &src, std::string &real)
{
    // 脚本里写 lib\time.esc 也行：POSIX 只认正斜杠，先把反斜杠换掉再找
    std::string path = pathIn;
    for (size_t i = 0; i < path.size(); i++)
        if (path[i] == '\\') path[i] = '/';

    real = path;
    if (path.empty()) return false;

    // import "pkg:xxx"：从 ~/.esc/pkg/ 里找（esc --add 装进来的包）
    if (path.compare(0, 4, "pkg:") == 0)
        return resolvePkgImport(path.substr(4), src, real);

    bool hasExt = pathHasExt(path);
    bool hasSep = path.find('/') != std::string::npos || path.find('\\') != std::string::npos;

    std::vector<std::string> cands;
    auto addCand = [&cands](const std::string &c)
    {
        if (c.empty()) return;
        for (size_t i = 0; i < cands.size(); i++)
            if (cands[i] == c) return;
        cands.push_back(c);
    };
    auto addFor = [&](const std::string &root)
    {
        addCand(root + path);
        if (!hasExt) addCand(root + path + ".esc");
        if (!hasSep)
        {
            addCand(root + "lib/" + path);
            if (!hasExt) addCand(root + "lib/" + path + ".esc");
        }
    };

    addFor("");                                  // 相对当前工作目录，保持老行为
    std::vector<std::string> roots = importSearchRoots();
    for (size_t i = 0; i < roots.size(); i++) addFor(roots[i]);

    for (size_t i = 0; i < cands.size(); i++)
        if (loadSourceFile(cands[i], src)) { real = cands[i]; return true; }
    return false;
}

// 把相对路径折成绝对路径，用来做 import 去重的 key
std::string canonicalPath(const std::string &p)
{
    char buf[4096];
#ifdef _WIN32
    if (_fullpath(buf, p.c_str(), sizeof(buf) - 1)) return std::string(buf);
#else
    if (realpath(p.c_str(), buf)) return std::string(buf);
#endif
    return p;
}

// import 去重：同一文件只解析执行一次；换别名时复用变量、只重做函数别名
static std::set<std::string> g_importedNoAlias;

struct ModCacheT {
    DictT vars;                            // 模块顶层变量（不含函数名条目）
    std::vector<std::string> funcNames;    // 模块里定义的函数原始名
    // 模块里的 class/struct：成员名（最后一段） → 真实注册名（可能带 namespace 前缀）。
    // import ... as m 之后 m.Secret() / m.Secret 类型标注靠它解析成真类名。
    std::vector<std::pair<std::string, std::string>> classNames;
    std::shared_ptr<DictT> modScope;       // 函数体读模块常量用
};
static std::map<std::string, ModCacheT> g_modCache;

// 按原始名找当前 funcs 里的下标（-1 = 没有）
static size_t findFuncIndex(const std::string &nm)
{
    for (size_t i = 0; i < funcs.size(); i++)
        if (funcs[i].name == nm) return i;
    return funcs.size();
}

// 两个函数签名是否相同（同名 + 参数个数 + 参数声明类型）
static bool sameSig(const FuncDef &a, const FuncDef &b)
{
    if (a.name != b.name) return false;
    if (a.params.size() != b.params.size()) return false;
    for (size_t k = 0; k < a.params.size(); k++)
        if (a.params[k].first != b.params[k].first) return false;
    return true;
}

// 实参和声明的匹配分：-1 = 不兼容，越大越匹配
static int argScore(const FuncDef &fd, std::vector<Variant> &args)
{
    size_t np = fd.params.size();
    size_t fixedNp = fd.varargs ? (np > 0 ? np - 1 : 0) : np;
    if (fd.varargs)
    {
        if (args.size() < fixedNp) return -1;    // 固定参数要给够
    }
    else
    {
        if (args.size() > np) return -1;
        for (size_t k = args.size(); k < np; k++)
            if (k >= fd.hasDefault.size() || !fd.hasDefault[k]) return -1;
    }

    int score = 0;
    for (size_t k = 0; k < args.size() && k < fixedNp; k++)
    {
        TokenType t = fd.params[k].first;
        const Variant &a = args[k];
        if (a.tag == Variant::TAG_NULL) continue;    // null 谁都能接
        switch (t)
        {
        case TOK_INT:
            if (a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG) score += 4;
            else if (a.tag == Variant::TAG_FLOAT) score += 1;
            else return -1;
            break;
        case TOK_FLOAT:
            if (a.tag == Variant::TAG_FLOAT) score += 3;
            else if (a.tag == Variant::TAG_INT || a.tag == Variant::TAG_BIG) score += 2;
            else return -1;
            break;
        case TOK_STR:
            if (a.tag == Variant::TAG_STR) score += 4;
            else return -1;
            break;
        case TOK_CHR:
            if (a.tag == Variant::TAG_CHR) score += 4;
            else if (a.tag == Variant::TAG_STR) score += 1;
            else return -1;
            break;
        case TOK_ARRAY:
            if (a.tag != Variant::TAG_ARRAY) return -1;
            score += 4;
            break;
        case TOK_DICT:
            if (a.tag != Variant::TAG_DICT) return -1;
            score += 4;
            break;
        case TOK_PTR:
            if (a.tag != Variant::TAG_PTR) return -1;
            score += 4;
            break;
        default:
            break;    // 没写类型 / 写的是类名：不挑
        }
    }
    if (fd.varargs) score -= 1;   // 能匹配时让定长重载优先
    return score;
}

// 同名多个重载里挑一个最匹配的；一个都不兼容时退回第一个
static size_t chooseOverload(const std::string &baseName, std::vector<Variant> &args, size_t fallback)
{
    size_t best = funcs.size();
    int bestScore = -1;
    for (size_t i = 0; i < funcs.size(); i++)
    {
        if (funcs[i].name != baseName) continue;
        int s = argScore(funcs[i], args);
        if (s > bestScore) { bestScore = s; best = i; }
    }
    if (best == funcs.size()) return fallback;
    return best;
}

// 带模块上下文的函数查找：模块自己的函数优先，其次模块作用域里登记的，最后全局原名
static size_t findFuncIndexCtx(const std::string &nm)
{
    if (!g_curModKey.empty())
    {
        size_t i = findFuncIndex(g_curModKey + "#" + nm);
        if (i < funcs.size()) return i;
    }
    if (!g_modScope.empty() && g_modScope.back())
    {
        auto it = g_modScope.back()->find(nm);
        if (it != g_modScope.back()->end() && it->second.tag == Variant::TAG_FUNC)
        {
            size_t i = findFuncIndex(std::get<std::string>(it->second.data));
            if (i < funcs.size()) return i;
        }
    }
    return findFuncIndex(nm);
}

// 取路径的文件名主干（去目录、去 .esc），用作自动命名空间名；名字不合法就返回空
static std::string moduleBaseName(const std::string &path)
{
    size_t s = path.find_last_of("/\\");
    std::string base = (s == std::string::npos) ? path : path.substr(s + 1);
    if (base.size() > 4 && base.compare(base.size() - 4, 4, ".esc") == 0)
        base = base.substr(0, base.size() - 4);
    if (base.empty()) return "";
    for (size_t i = 0; i < base.size(); i++)
    {
        char c = base[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return "";
    }
    if (base[0] >= '0' && base[0] <= '9') return "";
    return base;
}

// 把已经缓存过的模块按原名并进当前作用域（等价于 runFileInCurrentScope 的注入效果）
static void injectModuleIntoScope(const std::string &key)
{
    auto it = g_modCache.find(key);
    if (it == g_modCache.end()) return;
    ModCacheT &mc = it->second;
    bool filtered = moduleHasExports(key);   // 模块写了 export 才过滤，否则保持老行为
    for (auto &kv : mc.vars)
    {
        if (kv.first.empty()) continue;
        if (filtered && !moduleExportsName(key, kv.first)) continue;
        setVar(kv.first, kv.second);
    }
    for (size_t i = 0; i < mc.funcNames.size(); i++)
    {
        if (filtered && !moduleExportsName(key, mc.funcNames[i])) continue;
        size_t src = findFuncIndex(key + "#" + mc.funcNames[i]);
        if (src >= funcs.size()) continue;
        FuncDef fd = funcs[src];
        fd.name = mc.funcNames[i];
        bool dup = false;
        for (size_t j = 0; j < funcs.size(); j++)
            if (funcs[j].name == fd.name && sameSig(funcs[j], fd)) { dup = true; break; }
        if (!dup) funcs.push_back(fd);
    }
}
void importAsNamespace(const std::string &path, const std::string &alias, bool injectScope)
{
    if (g_importDepth > 8)
    {
        perr("import too deep (%s)\n", path.c_str());
        return;
    }
    std::string src, real;
    if (!resolveImportPath(path, src, real))
    {
        if (path.compare(0, 4, "pkg:") == 0)
            perr("package not installed: %s (install it with: esc --add owner/repo)\n", path.substr(4).c_str());
        else
            perr("cannot open %s for import\n", path.c_str());
        return;
    }

    std::string key = canonicalPath(real);
    ModCacheT *mc = nullptr;
    auto itc = g_modCache.find(key);

    if (itc != g_modCache.end())
    {
        mc = &itc->second;   // 已经解析过，不再跑模块顶层
    }
    else
    {
        size_t funcCountBefore = funcs.size();
        size_t structCountBefore = structs.size();

        // 用一层临时作用域跑模块顶层，声明都落在这层，跑完收走
        frames.push_back({});
        frameLevel.push_back(true);

        g_importDepth++;
        int savedErrLine = g_errLine;
        int savedErrCol = g_errCol;
        std::string savedDir = g_scriptDir;
        std::string savedModKey = g_curModKey;
        g_scriptDir = dirOfPath(real);
        g_curModKey = key;
        // 这个模块定义的类跟已导入模块的类重名 → 整模块的类都挂别名前缀，
        // 否则后导入的会把前一个顶掉（类名是一张全局表，对象的类型也只是字符串）
        bool needPrefix = false;
        if (!alias.empty())
        {
            std::vector<std::string> decl = scanDeclaredClassNames(src);
            g_curModClassNames.clear();
            for (auto &cn : decl)
            {
                g_curModClassNames.insert(cn);
                for (size_t i = 0; i < structs.size(); i++)
                    if (structs[i].modKey != key && tailAfterDot(structs[i].name) == cn) { needPrefix = true; break; }
            }
        }
        if (needPrefix) g_modClassPrefix[key] = alias + ".";
        Lexer sub(src);
        Parser ip(sub);
        ip.parseProgram();
        g_curModKey = savedModKey;
        g_curModClassNames.clear();
        g_scriptDir = savedDir;
        g_errLine = savedErrLine;
        g_errCol = savedErrCol;
        g_importDepth--;

        ModCacheT nc;
        for (auto &v : frames.back()) nc.vars[v.name] = varValue(v);
        frames.pop_back();
        frameLevel.pop_back();

        // 模块顶层变量留一份给函数用：函数体里读模块常量不再是 undefined
        nc.modScope = std::make_shared<DictT>(nc.vars);

        std::string prefix = key + "#";
        for (size_t i = funcCountBefore; i < funcs.size(); i++)
        {
            std::string fn = funcs[i].name;
            if (fn.compare(0, prefix.size(), prefix) != 0) continue;   // 嵌套 import 带进来的别的模块函数，不碰
            funcs[i].modScope = nc.modScope;
            fn = fn.substr(prefix.size());
            nc.funcNames.push_back(fn);
            // 模块自己的函数登记进模块作用域，模块内部调用（含递归）能找到自己那份
            (*nc.modScope)[fn] = Variant::makeFunc(key + "#" + fn);
        }
        // 模块里的 class/struct：记下 成员名 → 真实名，import ... as m 之后 m.X() 要用。
        // 同名重复定义会就地覆盖旧条目（structs[idx] = sd），所以整表扫一遍按 modKey 认领。
        for (size_t i = 0; i < structs.size(); i++)
        {
            if (structs[i].modKey != key) continue;
            if (moduleHasExports(key) && !moduleExportsName(key, structs[i].name) &&
                !moduleExportsName(key, tailAfterDot(structs[i].name))) continue;
            std::string full = structs[i].name;
            size_t dot = full.rfind('.');
            std::string member = (dot == std::string::npos) ? full : full.substr(dot + 1);
            nc.classNames.push_back({ member, full });
            if (member != full) nc.classNames.push_back({ full, full });   // m.geo.Vec 也认
        }
        (void)structCountBefore;
        g_modCache[key] = nc;
        mc = &g_modCache[key];
    }

    // 按别名挂函数：模块函数名唯一（key#name），两个模块同名函数不会互相覆盖
    // 模块写了 export 的话，命名空间里也只挂导出的那几个
    bool filteredNs = moduleHasExports(key);
    DictT ns;
    for (auto &kv : mc->vars)
        if (!filteredNs || moduleExportsName(key, kv.first)) ns[kv.first] = kv.second;
    for (auto &fn : mc->funcNames)
    {
        if (filteredNs && !moduleExportsName(key, fn)) continue;
        std::string target = key + "#" + fn;
        if (findFuncIndex(target) >= funcs.size()) continue;
        ns[fn] = Variant::makeFunc(target);
    }
    setVar(alias, Variant::makeDict(ns));
    // 让 findStruct 认识 m.Secret：别名 → 类名单（同一模块挂多个别名时各记各的）
    if (!mc->classNames.empty()) g_modClasses[alias] = mc->classNames;
    g_modKeyOfAlias[alias] = key;
    if (injectScope) injectModuleIntoScope(key);
}

// namespace a.b：把段拼回 "a.b"
static std::string joinDots(const std::vector<std::string> &segs)
{
    std::string r;
    for (size_t i = 0; i < segs.size(); i++) { if (i) r += "."; r += segs[i]; }
    return r;
}

// namespace 名字 { ... }：块内的 func 和变量都收进一个 dict，外面用 名字.xxx 访问。
// 块内的函数/变量登记名带 "名字." 前缀，函数读自己命名空间的常量靠 modScope。
void Parser::parseNamespace()
{
    advance();   // 吃掉 namespace
    if (current.type != TOK_IDENT)
    {
        perr("need a namespace name after namespace\n");
        return;
    }
    std::string nm = current.strVal;
    advance();
    std::vector<std::string> segs{ nm };
    while (current.type == TOK_DOT)          // namespace a.b { ... }：支持点号写法
    {
        Lexer::Snap s2 = lex.snapshot();
        Token t2 = current;
        advance();
        if (current.type != TOK_IDENT) { lex.restore(s2); current = t2; break; }
        segs.push_back(current.strVal);
        advance();
    }
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after namespace name\n");
        return;
    }

    auto savedDict = g_nsDict;
    std::string savedPrefix = g_nsPrefix;

    // 多段时建一条 dict 链（a -> b -> ...），最内层挂点内容
    std::vector<std::shared_ptr<DictT>> chain;
    for (size_t i = 0; i < segs.size(); i++)
    {
        auto d = std::make_shared<DictT>();
        chain.push_back(d);
        if (i > 0) (*chain[i - 1])[segs[i]] = Variant::makeDictShared(d);
    }
    auto dict = chain.back();

    g_nsDict = dict;
    g_nsPrefix = savedPrefix + joinDots(segs) + ".";
    g_modScope.push_back(dict);     // 块内的裸名先在本命名空间里找

    advance();   // 吃掉 '{'
    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI || current.type == TOK_DEDENT)
        {
            advance();
            continue;
        }
        parseStmt();
    }
    if (current.type == TOK_RBRACE) advance();

    g_modScope.pop_back();
    g_nsDict = savedDict;
    g_nsPrefix = savedPrefix;

    if (g_exec)
    {
        // 嵌套命名空间：挂到外层命名空间的导出表里；最外层就正常声明成变量
        if (savedDict) (*savedDict)[segs[0]] = Variant::makeDictShared(chain[0]);
        else setVar(segs[0], Variant::makeDictShared(chain[0]));
    }
}

void runFileInCurrentScope(const std::string &path)
{
    if (g_importDepth > 8)
    {
        perr("import too deep (%s)\n", path.c_str());
        return;
    }
    std::string src, real;
    if (!resolveImportPath(path, src, real))
    {
        if (path.compare(0, 4, "pkg:") == 0)
            perr("package not installed: %s (install it with: esc --add owner/repo)\n", path.substr(4).c_str());
        else
            perr("cannot open %s for import\n", path.c_str());
        return;
    }
    std::string ck = canonicalPath(real);
    if (g_importedNoAlias.count(ck)) return;   // 同一个文件只跑一次
    g_importedNoAlias.insert(ck);

    g_importDepth++;
    int savedErrLine = g_errLine;
    int savedErrCol = g_errCol;
    std::string savedDir = g_scriptDir;
    g_scriptDir = dirOfPath(real);   // 嵌套 import 按被导入文件所在目录找
    Lexer sub(src);
    if (!g_bcUnits.empty())
    {
        int bu = findBcUnitByBase(pathBaseName(real), true);
        if (bu >= 0)
        {
            bcBindSrcId(bu, sub.mySrcId);
            sub.replayMode = true;
            sub.replaySrc = &g_bcUnits[bu].toks;
            sub.replayIdx = 0;
        }
    }
    Parser ip(sub);
    ip.parseProgram();
    g_scriptDir = savedDir;
    g_errLine = savedErrLine;
    g_errCol = savedErrCol;
    g_importDepth--;
}

// throw 当表达式（和 throw 语句共用一套抛出/拦截逻辑）
Variant Parser::doThrowVal(Variant v)
{
    if (!g_exec) return Variant::makeNull();
    g_throwHasVal = true;
    g_throwVal = v;
    std::string msg = throwText(v);
    if (g_throwErrors && g_tryDepth > 0)
    {
        EvalError ex;
        ex.msg = "line " + std::to_string(g_errLine) + ": thrown: " + msg;
        ex.fromThrow = true;
        ex.stack = stackText();
        ex.line = g_errLine;
        throw ex;
    }
    printf(trMsg("line %d: error: thrown: %s\n", "line %d: error: 抛出异常：%s\n"), g_errLine, msg.c_str());
    printf("%s", stackText().c_str());
    g_errorCount++;
    throw EscFatal{2};
}

// switch 当表达式：var n = switch (x) { case 1: 10 case 2: 20 default: 0 }
// 每个 case 后面跟一个表达式，取第一个命中的值；都不命中给 null
Variant Parser::parseSwitchExpr()
{
    advance();   // switch
    if (current.type != TOK_LPAREN)
    {
        perr("need '(' after switch\n");
        return Variant::makeNull();
    }
    advance();
    bool outer = g_exec;
    g_exec = true;
    Variant sw = parseExpr();
    g_exec = outer;
    if (current.type != TOK_RPAREN)
    {
        perr("need ')' after switch subject\n");
        return Variant::makeNull();
    }
    advance();
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after switch subject\n");
        return Variant::makeNull();
    }
    advance();
    Variant result = Variant::makeNull();
    bool taken = false;
    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        {
            advance();
            continue;
        }
        bool hit = false;
        if (current.type == TOK_CASE)
        {
            advance();
            while (true)
            {
                Variant cv = parseExpr(false);
                if (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ)
                {
                    bool incl = (current.type == TOK_DOTDOTEQ);
                    advance();
                    Variant hi = parseExpr(false);
                    if (!taken && outer)
                    {
                        double lo = toDouble(cv), h = toDouble(hi), sv = toDouble(sw);
                        if (sv >= lo && (incl ? sv <= h : sv < h)) hit = true;
                    }
                }
                else if (!taken && outer && eqVariant(sw, cv)) hit = true;
                if (current.type == TOK_COMMA) { advance(); continue; }
                break;
            }
        }
        else if (current.type == TOK_DEFAULT || current.type == TOK_ELSE)
        {
            advance();
            hit = true;
        }
        else
        {
            perr("need case or default in switch expression\n");
            break;
        }
        if (current.type == TOK_IDENT && current.strVal == "when")
        {
            advance();
            bool savedG = g_exec;
            g_exec = outer && !taken;
            Variant gv = parseExpr();
            g_exec = savedG;
            if (!isTruthy(gv)) hit = false;
        }
        if (current.type != TOK_COLON)
        {
            perr("need ':' after case in switch expression\n");
            break;
        }
        advance();
        bool takeThis = hit && !taken;
        bool savedG2 = g_exec;
        g_exec = outer && takeThis;
        Variant val = parseExpr();
        g_exec = savedG2;
        if (outer && takeThis) { result = val; taken = true; }
    }
    if (current.type == TOK_RBRACE) advance();
    return result;
}
Variant Parser::parseAtom()
{
    // switch 当表达式：var n = switch (x) { case 1: 10 case 2: 20 }
    if (current.type == TOK_SWITCH) return parseSwitchExpr();
    // throw 当表达式：var v = cond ? 10 : throw E("bad")
    if (current.type == TOK_THROW)
    {
        advance();
        Variant tv = parseExpr();
        return doThrowVal(tv);
    }    // 自定义符号当前缀用：operator !!! (int a) -> int { ... } 然后 !!!x
    if (current.type == TOK_USEROP)
    {
        std::string sym = current.strVal;
        advance();
        Variant v = parsePrimary();
        if (g_exec)
        {
            Variant ov;
            if (tryUnaryOp(v, sym.c_str(), ov)) return ov;
            perr("operator %s has no unary form (define operator %s (T a) -> T ...)\n", sym.c_str(), sym.c_str());
            return Variant(0LL);
        }
        return Variant(0LL);
    }
    // 一元 ! + - ~：先给用户 operator 定义一个机会，没有定义才走内置语义
    if (current.type == TOK_NOT)
    {
        advance();
        Variant v = parsePrimary();
        if (g_exec)
        {
            Variant ov;
            if (tryUnaryOp(v, "!", ov)) return ov;
        }
        return Variant::makeBool(!isTruthy(v));
    }
    if (current.type == TOK_PLUS)
    {
        advance();
        Variant v = parsePrimary();
        if (g_exec)
        {
            Variant ov;
            if (tryUnaryOp(v, "+", ov)) return ov;
        }
        return v;
    }
    if (current.type == TOK_MINUS)
    {
        advance();
        Variant v = parsePrimary();
        if (g_exec)
        {
            Variant ov;
            if (tryUnaryOp(v, "-", ov)) return ov;
        }
        if (v.tag == Variant::TAG_DEC) return makeDec(BigInt::neg(decMant(v)), v.decScale);
        if (v.tag == Variant::TAG_FLOAT) return Variant(-toDouble(v));
        if (v.tag == Variant::TAG_BIG) return Variant::fromBig(BigInt::neg(*std::get<std::shared_ptr<BigInt>>(v.data)));
        if (v.tag == Variant::TAG_INT && std::get<long long>(v.data) == LLONG_MIN) return Variant::fromBig(BigInt::neg(toBig(v)));
        return Variant(-toInt(v));
    }
    if (current.type == TOK_TILDE)
    {
        advance();
        Variant v = parsePrimary();
        if (g_exec)
        {
            Variant ov;
            if (tryUnaryOp(v, "~", ov)) return ov;
        }
        if (v.tag == Variant::TAG_BIG) return Variant::fromBig(BigInt::bitNot(*std::get<std::shared_ptr<BigInt>>(v.data)));
        return Variant(~toInt(v));
    }
    // &x / &arr[i] / &d["k"]：取地址
    if (current.type == TOK_BITAND)
    {
        advance();
        if (current.type != TOK_IDENT)
        {
            perr("& needs a variable\n");
            return Variant::makeNullPtr();
        }
        std::string nm = current.strVal;
        advance();
        std::vector<Variant> path;
        while (current.type == TOK_LBRACK || current.type == TOK_DOT)
        {
            if (current.type == TOK_DOT)
            {
                advance();
                if (current.type != TOK_IDENT)
                {
                    perr("need a field name after '.' in &\n");
                    return Variant::makeNullPtr();
                }
                path.push_back(Variant(current.strVal));
                advance();
                continue;
            }
            advance();
            Variant k = parseExpr();
            if (current.type != TOK_RBRACK)
            {
                perr("missing ] after &\n");
                return Variant::makeNullPtr();
            }
            advance();
            path.push_back(k);
        }
        if (g_exec)
        {
            int fr = findFrameOfVar(nm);
            // 方法里的局部变量 / 参数优先，其次才是 this 的字段（和 d[i] 的解析顺序一致）
            bool isLocal = (fr >= 0 && fr == (int)frames.size() - 1);
            if (!isLocal && !g_curClass.empty() && classHasField(g_curClass, nm))
            {
                if (path.empty())
                {
                    // 整个字段是值拷贝，指过去写不回来，干脆不让指
                    perr("&%s: only container elements can be pointed to (&%s[0] / &%s[\"k\"])\n",
                         nm.c_str(), nm.c_str(), nm.c_str());
                    return Variant::makeNullPtr();
                }
                Variant *th = getVar("this");
                if (th)
                {
                    std::vector<Variant> full;
                    full.reserve(path.size() + 1);
                    full.push_back(Variant(nm));
                    for (auto &k : path) full.push_back(k);
                    return Variant(makeSlotPtr(*th, std::move(full)));
                }
            }
            if (fr == -2)
            {
                perr("&%s: undefined var\n", nm.c_str());
                return Variant::makeNullPtr();
            }
            // 取变量里的容器元素（&arr[i] / &d["k"] / &obj.arr[i]）：用 holder 指那份值。
            // array / dict 内部是共享的，写元素照样同步回原变量；
            // 而且函数帧出栈后指针依然有效（operator[] 返回 ptr 靠的就是这条）。
            if (!path.empty())
            {
                Variant *vs = getVar(nm);
                if (vs && (vs->tag == Variant::TAG_ARRAY || vs->tag == Variant::TAG_DICT ||
                           (vs->tag == Variant::TAG_OBJ && path.size() >= 2)))
                    return Variant(makeSlotPtr(*vs, std::move(path)));
            }
        }
        return Variant(makePtrTo(nm, std::move(path)));
    }
    // *p：解引用取值
    if (current.type == TOK_STAR)
    {
        advance();
        Variant pv = parsePrimary();
        return ptrRead(pv, true);
    }
    // null 字面量
    if (current.type == TOK_NULL)
    {
        advance();
        return Variant::makeNull();
    }
    // 匿名函数：func(x) { ... } 或 func(x) -> int { ... }，当回调传给 .map / .filter
    if (current.type == TOK_FUNC)
        return parseLambda();

    // input()  -> 返回字符串（Python 语义）
    if (current.type == TOK_INPUT)
    {
        advance();
        if (current.type != TOK_LPAREN)
        {
            perr("input need ()\n");
            return Variant(std::string(""));
        }
        advance();

        std::string prompt;
        if (current.type == TOK_STRING || current.type == TOK_RSTRING)
        {
            prompt = current.strVal;
            advance();
        }
        else if (current.type == TOK_FSTRING)
        {
            prompt = resolveFString(current.strVal);
            advance();
        }

        if (current.type != TOK_RPAREN)
        {
            perr("input accept at most one prompt string\n");
            return Variant(std::string(""));
        }
        advance();

        if (!g_exec || g_trial)
        {
            // 没命中的分支里不读输入；试跑时也不等键盘，免卡住。
            // 但交互脚本（while true 里反复 input）会拿空串无限转圈把诊断刷爆，所以调 8 次后刹车。
            if (g_trial && ++g_trialInputs > 8) throw TrialStop{};
            return Variant(std::string(""));
        }

        if (!prompt.empty())
        {
            std::cout << prompt;
            std::cout.flush();
        }
        std::string line;
        if (!std::getline(std::cin, line))
            line = "";
        return Variant(line);
    }

    // 类型转换内建：int(x) / float(x) / str(x) / chr(x)
    if (current.type == TOK_INT || current.type == TOK_FLOAT ||
        current.type == TOK_STR || current.type == TOK_CHR)
    {
        TokenType t = current.type;
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        advance();
        if (current.type == TOK_LPAREN)
        {
            advance();
            Variant v = parseExpr();
            if (current.type != TOK_RPAREN) printf("missing )\n");
            else advance();
            if (t == TOK_INT) return asIntSlot(v);
            if (t == TOK_FLOAT) return Variant(toDouble(v));
            if (t == TOK_STR) return Variant(toStr(v));
            return makeChr(v);   // chr(x)：数字按码点、字符串取首字符
        }
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
    }

    if (current.type == TOK_CHAR)
    {
        std::string s = current.strVal;
        advance();
        return Variant::makeChar(s.empty() ? std::string(1, '\0') : s);
    }
    if (current.type == TOK_STRING || current.type == TOK_RSTRING)
    {
        bool isRaw = (current.type == TOK_RSTRING);
        std::string s = current.strVal;
        advance();
        if (!isRaw && s.find("${") != std::string::npos) s = resolveDollarInterp(s);
        return Variant(s);
    }
    if (current.type == TOK_FSTRING)
    {
        std::string s = resolveFString(current.strVal);
        advance();
        return Variant(s);
    }
    if (current.type == TOK_NUMBER)
    {
        // true / false 字面量：值还是 1/0，但带上 bool 标记（打印成 true/false）
        if (current.strVal == "true" || current.strVal == "false")
        {
            bool bv = (current.strVal == "true");
            advance();
            return Variant::makeBool(bv);
        }
        if (current.strVal.size() > 1 &&
            (current.strVal.back() == 'm' || current.strVal.back() == 'M') &&
            (isdigit((unsigned char)current.strVal[0]) || current.strVal[0] == '.'))
        {
            std::string lit = current.strVal.substr(0, current.strVal.size() - 1);
            advance();
            BigInt m; int sc = 0;
            if (!parseDecStr(lit, m, sc))
            {
                if (g_exec) perr("decimal: bad number '%s'\n", lit.c_str());
                return makeDec(BigInt(), 0);
            }
            return makeDec(m, sc);
        }
        if (current.isFloatLit)
        {
            double v = current.numberVal;
            advance();
            return Variant(v);
        }
        if (!current.hasInt)
        {
            // 超过 64 位的整数字面量：按任意精度从原文解析（0x / 0b 前缀也认）
            std::string lit;
            for (char c : current.strVal) if (c != '_') lit += c;
            advance();
            return Variant(BigInt::parse(lit));
        }
        long long v = current.hasInt ? current.intVal : (long long)current.numberVal;
        advance();
        return Variant(v);
    }
    if (current.type == TOK_IDENT)
    {
        std::string n = current.strVal;
        advance();
        Variant *p = getVar(n);
        return p ? *p : Variant(0LL);
    }
    if (current.type == TOK_LPAREN)
    {
        advance();
        Variant v = parseExpr();
        if (current.type != TOK_RPAREN) printf("missing )\n");
        else advance();
        return v;
    }
    if (current.type == TOK_LBRACE)
    {
        advance();
        skipNewlines();   // 字面量可以跨行写
        // 空 {}：既是空数组也是空字典，按数组算
        if (current.type == TOK_RBRACE) { advance(); return Variant(ArrayT{}); }

        // {"a": 1, "b": 2} / {name: 1} / {1: "a"} —— 字典字面量
        if (isDictAhead())
        {
            DictT d;
            bool hasStrKey = false, hasNumKey = false;
            while (current.type != TOK_RBRACE && current.type != TOK_EOF)
            {
                skipNewlines();
                // {...d}：把 d 的键值全并进来（写在前面的先铺，后面的覆盖它）
                if (current.type == TOK_ELLIPSIS)
                {
                    advance();
                    Variant sv = parseExpr();
                    if (sv.tag == Variant::TAG_DICT)
                        for (auto &kv : dictOf(sv)) d[kv.first] = kv.second;
                    skipNewlines();
                    if (current.type == TOK_COMMA) { advance(); skipNewlines(); if (isListCloseTok(current.type)) break; continue; }
                    break;
                }
                std::string key;
                if (current.type == TOK_STRING) { key = current.strVal; advance(); hasStrKey = true; }
                else if (current.type == TOK_IDENT) { key = current.strVal; advance(); hasStrKey = true; }
                else if (current.type == TOK_NUMBER)
                {
                    // 数字键统一按字符串存：d[1] 和 d["1"] 是同一个键
                    if (current.isFloatLit) key = toStr(Variant(current.numberVal));
                    else key = toStr(Variant(current.hasInt ? current.intVal : (long long)current.numberVal));
                    advance();
                    hasNumKey = true;
                }
                else
                {
                    perr("dict key must be a string, name or number\n");
                    break;
                }
                if (current.type != TOK_COLON)
                {
                    perr("need ':' after dict key\n");
                    break;
                }
                advance();
                d[key] = parseExpr();
                skipNewlines();
                if (current.type == TOK_COMMA) { advance(); skipNewlines(); if (isListCloseTok(current.type)) break; continue; }
                break;
            }
            skipNewlines();
            if (current.type == TOK_RBRACE) advance();
            else perr("missing } in dict literal\n");
            d.keyKind = (hasStrKey && hasNumKey) ? 2 : (hasNumKey ? 1 : 0);
            return Variant::makeDict(std::move(d));
        }

        // 推导式：{x * 2 for x in 0..4} —— 先扫一遍看顶层是不是 "for 变量 in"
        {
            Lexer::Snap ps = lex.snapshot();
            Token pt = current;
            markRecord();
            int pdepth = 0;
            bool sawFor = false;
            while (current.type != TOK_EOF)
            {
                if (current.type == TOK_LPAREN || current.type == TOK_LBRACK || current.type == TOK_LBRACE) pdepth++;
                else if (current.type == TOK_RPAREN || current.type == TOK_RBRACK || current.type == TOK_RBRACE)
                {
                    if (pdepth == 0) break;
                    pdepth--;
                }
                else if (pdepth == 0 && (current.type == TOK_COMMA || current.type == TOK_COLON)) break;
                else if (pdepth == 0 && current.type == TOK_FOR) { sawFor = true; break; }
                advance();
            }
            std::string cName;
            if (sawFor)
            {
                advance();   // for
                if (current.type == TOK_IDENT) { cName = current.strVal; advance(); }
                if (current.type != TOK_IN) sawFor = false;
            }
            lex.restore(ps);
            current = pt;
            rollbackRecord();
            if (sawFor && !cName.empty())
            {
                size_t baseSz = frames.empty() ? 0 : frames.back().size();
                declareLocal(cName, Variant(0LL));   // 占位，让 body 里的 cName 不报 undefined
                std::vector<Token> cbody;
                bool savedRec4 = lex.recording;
                bool savedG4 = g_exec;
                lex.recFrames.push_back(&cbody);
                lex.recording = true;
                g_exec = false;
                parseExpr();
                g_exec = savedG4;
                lex.recording = savedRec4;
                lex.recFrames.pop_back();
                if (current.type == TOK_FOR) advance();
                if (current.type == TOK_IDENT) advance();
                if (current.type == TOK_IN) advance();
                Variant cit = parseExpr();
                skipNewlines();
                if (current.type == TOK_RBRACE) advance();
                ArrayT couts;
                if (cit.tag == Variant::TAG_ARRAY)
                {
                    ArrayT csrc = arrCopy(cit);
                    for (size_t ck = 0; ck < csrc.size(); ck++)
                    {
                        if (!frames.empty()) frames.back().resize(baseSz);
                        declareLocal(cName, csrc[ck]);
                        bool okd = false;
                        Variant one = evalTokenExpr(cbody, okd);
                        if (okd) couts.push_back(one);
                    }
                }
                else if (cit.tag == Variant::TAG_STR)
                {
                    std::string cs = std::get<std::string>(cit.data);
                    for (size_t ck = 0; ck < cs.size(); ck++)
                    {
                        if (!frames.empty()) frames.back().resize(baseSz);
                        declareLocal(cName, Variant::makeChar(std::string(1, cs[ck])));
                        bool okd = false;
                        Variant one = evalTokenExpr(cbody, okd);
                        if (okd) couts.push_back(one);
                    }
                }
                else perr("comprehension needs an array or string to iterate\n");
                if (!frames.empty()) frames.back().resize(baseSz);
                return Variant(couts);
            }
        }

        ArrayT arr;
        while (current.type != TOK_RBRACE && current.type != TOK_EOF)
        {
            skipNewlines();
            if (current.type == TOK_RBRACE) break;
            // {...a, 3}：把 a 的元素摊进来（数组 / 字典键值 / 字符串字符）
            if (current.type == TOK_ELLIPSIS)
            {
                advance();
                Variant sv = parseExpr();
                if (sv.tag == Variant::TAG_ARRAY)
                {
                    ArrayT &sa = arrOf(sv);
                    for (size_t si = 0; si < sa.size(); si++) arr.push_back(sa[si]);
                }
                else if (sv.tag == Variant::TAG_DICT)
                {
                    DictT &sd = dictOf(sv);
                    for (auto &kv : sd) { arr.push_back(Variant(kv.first)); arr.push_back(kv.second); }
                }
                else if (sv.tag == Variant::TAG_STR)
                {
                    std::string ss = std::get<std::string>(sv.data);
                    for (size_t si = 0; si < ss.size(); si++) arr.push_back(Variant::makeChar(std::string(1, ss[si])));
                }
                else perr("... can only spread array, dict or string\n");
                skipNewlines();
                if (current.type == TOK_COMMA) { advance(); skipNewlines(); if (isListCloseTok(current.type)) break; continue; }
                break;
            }
            arr.push_back(parseExpr());
            skipNewlines();
            if (current.type == TOK_COMMA) { advance(); skipNewlines(); if (isListCloseTok(current.type)) break; continue; }
            break;
        }
        skipNewlines();
        if (current.type == TOK_RBRACE) advance();
        else perr("missing }\n");
        return Variant(arr);
    }

    if (current.type == TOK_PLUSPLUS || current.type == TOK_MINUSMINUS)
    {
        perr("need a variable after '++' / '--'\n");
        recoverToEOL();
    }
    else
    {
        perr("unexpected token\n");
        recoverToEOL();
    }
    advance();
    return Variant(0LL);
}

// 出错之后把本行剩下的 token 吃掉，避免一条错误引发一串连带报错
void Parser::recoverToEOL()
{
    while (current.type != TOK_EOF && current.type != TOK_NEWLINE &&
           current.type != TOK_SEMI && current.type != TOK_RBRACE &&
           current.type != TOK_DEDENT && current.type != TOK_ELSE &&
           current.type != TOK_ELIF)
        advance();
}

// Counter.make(3)：类名上的 static func（不建对象，this 不可用）
// 也支持 geo.Vec.make(3) 这种带命名空间的全名
std::string Parser::scanClassPath()
{
    if (current.type != TOK_IDENT) return "";
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    std::vector<size_t> savedRec = recSizes;   // 嵌套调用：探测期用完要把录入游标还原回去
    markRecord();

    // 贪心吃完 ident(.ident)*，再从最长前缀往回找第一个能被 findStruct 命中的
    std::vector<std::string> segs{ current.strVal };
    advance();
    while (current.type == TOK_DOT)
    {
        Lexer::Snap s2 = lex.snapshot();
        Token t2 = current;
        advance();
        if (current.type != TOK_IDENT) { lex.restore(s2); current = t2; break; }
        segs.push_back(current.strVal);
        advance();
    }
    std::string acc;
    int best = 0;
    for (size_t i = 0; i < segs.size(); i++)
    {
        acc = acc.empty() ? segs[i] : acc + "." + segs[i];
        if (findStruct(acc)) best = (int)i + 1;
    }

    lex.restore(snap);
    current = saveTok;
    rollbackRecord();
    recSizes = savedRec;
    if (best == 0) return "";

    // 真实前进 best 段（这一段正常录制 token）
    std::string out = current.strVal;
    advance();
    for (int i = 1; i < best; i++)
    {
        advance();                       // '.'
        out += "." + current.strVal;
        advance();
    }
    return out;
}

bool Parser::tryStaticCall(Variant &out)
{
    if (current.type != TOK_IDENT) return false;

    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    std::string cls = scanClassPath();          // Counter / geo.Vec / a.b.C

    const StructDef *fs = cls.empty() ? nullptr : findStruct(cls);

    // 泛型类上的静态调用：Box<int>.make(3)
    if (fs && current.type == TOK_LT && !fs->typeParams.empty())
    {
        std::vector<std::string> tmp;
        if (scanExplicitTypeArgs(tmp) && current.type == TOK_DOT && tmp.size() == fs->typeParams.size())
        {
            cls = instantiateStruct(*fs, tmp)->name;
            fs = findStruct(cls);
        }
    }

    if (!fs || current.type != TOK_DOT)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;
    }
    cls = fs->name;                  // 用全名去定位类
    advance();                       // 吃掉 '.'
    if (current.type != TOK_IDENT)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;
    }
    std::string mname = current.strVal;
    advance();
    if (current.type != TOK_LPAREN)     // C.field 之类的走原来的字段分支
    {
        // 类级静态字段读取（Point.count / m.Point.count）：值在 g_statics 里
        auto it = g_statics.find(cls + "." + mname);
        if (it != g_statics.end())
        {
            out = it->second;
            return true;
        }
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;
    }
    advance();

    std::vector<Variant> args;
    std::vector<Variant *> argSlots;    // 引用参数要能写回
    std::vector<std::pair<std::string, Variant>> namedArgs;   // Counter.make(b = 2)
    std::vector<Variant *> namedSlots;
    bool anyNamed = false;
    if (current.type != TOK_RPAREN)
    {
        for (;;)
        {
            std::string pn;
            if (namedAhead(pn))
            {
                advance(); advance();
                Variant *sl = peekArgSlot();
                namedArgs.push_back({pn, parseExpr()});
                namedSlots.push_back(sl);
                argSlots.push_back(nullptr);
                anyNamed = true;
            }
            else
            {
                argSlots.push_back(peekArgSlot());
                if (anyNamed) perr("positional argument cannot follow a named one (in static call)\n");
                pushArg(args, &argSlots);
            }
            if (current.type != TOK_COMMA) break;
            advance();
            if (isListCloseTok(current.type)) break;
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("missing ) in %s.%s(...)\n", cls.c_str(), mname.c_str());

    out = Variant(0LL);
    if (!g_exec) return true;           // 录制阶段只吃语法

    std::vector<char> given;
    if (anyNamed)
    {
        const MethodDef *sm = nullptr;
        std::string sowner;
        for (const StructDef *s : baseChainOf(cls))
            for (auto &mm : s->methods)
                if (mm.name == mname && mm.isStatic) { sm = &mm; sowner = s->name; break; }
        if (sm && !arrangeNamedArgs(sowner + "." + mname, paramNamesOfMethod(*sm), args, namedArgs, given, &argSlots, &namedSlots))
            return true;
    }

    bool found = false;
    out = callStaticMethod(cls, mname, args, found, &argSlots, anyNamed ? &given : nullptr);
    if (!found && g_exec)
        perr("%s has no static method %s\n", cls.c_str(), mname.c_str());
    return true;
}

// Point(1, 2)：结构体构造（也支持 namespace 里的全名 geo.Vec(1, 2)）
static std::string kwTokenName(TokenType t);   // 定义在运算符重载那一节

bool Parser::tryStructInit(Variant &out)
{
    if (current.type != TOK_IDENT) return false;

    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();

    // 先把 ident(.ident)* 拼成可能的全名，只有拼出来的确实是类名才吃下去
    std::string nm = scanClassPath();          // Point / geo.Vec / a.b.C

    const StructDef *found = nm.empty() ? nullptr : findStruct(nm);

    // 泛型类构造：Box<int>(5) / Pair<str, int>("a", 1)
    std::vector<std::string> targs;
    if (found && current.type == TOK_LT && !found->typeParams.empty())
    {
        std::vector<std::string> tmp;
        if (scanExplicitTypeArgs(tmp) && current.type == TOK_LPAREN)
        {
            if (tmp.size() != found->typeParams.size())
            {
                perr("%s takes %d type argument(s), but %d given\n", nm.c_str(),
                     (int)found->typeParams.size(), (int)tmp.size());
                out = Variant();
                return true;
            }
            targs = tmp;
        }
    }

    if (!found || current.type != TOK_LPAREN)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;               // 不是构造，是个同名变量
    }
    StructDef sd = targs.empty() ? *found : *instantiateStruct(*found, targs);   // 拷一份，防止中途 structs 变长
    nm = sd.name;                   // 用全名（错误消息 / 对象类型名）

    // abstract class / interface 不能实例化（抽象方法没实现）
    if (g_exec && (sd.isAbstract || sd.isInterface))
    {
        bool stillAbstract = sd.isAbstract || sd.isInterface;
        for (auto &m : sd.methods) if (m.isAbstract) stillAbstract = true;
        if (stillAbstract)
        {
            perr("%s is abstract, cannot instantiate\n", nm.c_str());
        }
    }

    advance();   // 吃掉 '('

    std::vector<Variant> args;
    std::vector<std::pair<std::string, Variant>> namedArgs;   // P(b = 9, a = 2)
    bool anyNamed = false;
    if (current.type != TOK_RPAREN)
    {
        for (;;)
        {
            std::string pn;
            if (namedAhead(pn))
            {
                advance(); advance();
                namedArgs.push_back({pn, parseExpr()});
                anyNamed = true;
            }
            else
            {
                if (anyNamed) perr("positional argument cannot follow a named one (in %s(...))\n", nm.c_str());
                pushArg(args);
            }
            if (current.type != TOK_COMMA) break;
            advance();
            if (isListCloseTok(current.type)) break;
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("missing ) in %s(...)\n", nm.c_str());

    std::vector<std::string> fnames;
    std::vector<TokenType> ftypes;
    std::vector<bool> fHasDef;
    std::vector<Variant> fDefs;
    std::vector<bool> fNull;
    collectFields(sd.name, fnames, ftypes, fHasDef, fDefs, fNull);

    bool hasInit = (findMethod(sd.name, "init") != nullptr);

    // 命名实参：有 init 按 init 的形参名重排，没有 init 就按字段名重排
    std::vector<char> given;
    if (anyNamed)
    {
        const MethodDef *initMd = hasInit ? findMethod(sd.name, "init") : nullptr;
        if (initMd && !initMd->params.empty())
        {
            if (!arrangeNamedArgs(nm + "(...)", paramNamesOfMethod(*initMd), args, namedArgs, given))
            {
                out = Variant();
                return true;
            }
        }
        else if (!arrangeNamedArgs(nm, fnames, args, namedArgs, given))
        {
            out = Variant();
            return true;
        }
    }

    if (!hasInit && args.size() > fnames.size() && g_exec)
        perr("%s has only %d fields, got %d\n", nm.c_str(), (int)fnames.size(), (int)args.size());

    ObjT o;
    o.type = sd.name;
    for (size_t i = 0; i < fnames.size(); i++)
    {
        // 有 init 时实参归 init 管，别顺手按字段顺序塞进去（否则 init 之外的字段会被实参冲掉）
        bool has = !hasInit && (given.empty() ? (i < args.size()) : (i < given.size() && given[i]));
        bool nullable = i < fNull.size() && fNull[i];
        if (has)                      o.fields[fnames[i]] = convByDecl(ftypes[i], args[i], nullable);
        else if (fHasDef[i])          o.fields[fnames[i]] = deepCopy(fDefs[i]);   // 每个实例各一份初值
        else if (ftypes[i] == TOK_ARRAY) o.fields[fnames[i]] = Variant(ArrayT{});   // array 字段没写初值：空数组，不是 0
        else if (nullable)            o.fields[fnames[i]] = Variant::makeNull();    // str? tag 没写初值：null，不是 "0"
        else                          o.fields[fnames[i]] = convByDecl(ftypes[i], Variant(0LL), nullable);
    }

    // 有 init 就走 init：它负责把参数塞进字段
    if (hasInit && g_exec)
    {
        Variant self(o);
        bool found = false;
        callMethodOn(sd.name, "init", &self, args, found, nullptr, anyNamed ? &given : nullptr);
        if (self.tag == Variant::TAG_OBJ) o = std::get<ObjT>(self.data);
    }
    out = Variant(o);
    return true;
}

void Parser::parseStruct(bool isClass)
{
    parseStructEx(isClass, false, false);
}

// abstract class X : Base / interface I : J
static std::string opTokenName(TokenType t);   // 前置声明：类体里的 operator 分支要用

void Parser::parseStructEx(bool isClass, bool isAbstract, bool isInterface, std::string namePrefix)
{
    advance();   // 吃掉 struct / class / interface
    if (current.type != TOK_IDENT)
    {
        perr("need a %s name\n", isInterface ? "interface" : (isClass ? "class" : "struct"));
        return;
    }
    StructDef sd;
    sd.name = namePrefix + current.strVal;
    sd.isClass = isClass;
    sd.isAbstract = isAbstract || isInterface;
    sd.isInterface = isInterface;
    advance();

    // class Box<T> / struct Pair<K, V>：记下类型参数名，用的时候按实参造一份具体类
    if (current.type == TOK_LT) sd.typeParams = collectTypeParams(&sd.typeCons);

    // class Dog extends Animal：兼容写法，等价于 class Dog : Animal
    bool extKw = false;
    if (current.type == TOK_IDENT && current.strVal == "extends")
    {
        extKw = true;
        advance();
        if (!(isClass || isInterface))
        {
            perr("struct cannot extend another type (only class / interface do)\n");
            if (current.type == TOK_IDENT) advance();   // 吃掉基类名，免得再连带报错
        }
    }

    // class Dog : Animal, Pet / interface A : B, C（多继承）
    if ((isClass || isInterface) && (current.type == TOK_COLON || extKw))
    {
        if (current.type == TOK_COLON) advance();
        for (;;)
        {
            if (current.type != TOK_IDENT)
            {
                perr("need a base class name after ':'\n");
                return;
            }
            std::string bnm = current.strVal;
            advance();
            if (!findStruct(bnm)) perr("unknown base class %s\n", bnm.c_str());
            else if (bnm == sd.name) perr("%s cannot extend itself\n", bnm.c_str());
            else if (std::find(sd.bases.begin(), sd.bases.end(), bnm) == sd.bases.end())
                sd.bases.push_back(bnm);
            if (current.type == TOK_COMMA) { advance(); continue; }
            break;
        }
        if (!sd.bases.empty()) sd.base = sd.bases[0];
    }

    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after %s %s\n", isClass ? "class" : "struct", sd.name.c_str());
        return;
    }
    advance();

    std::vector<std::pair<std::string, Variant>> seenFields;   // 已算好的字段（默认值可以互相引用）
    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI || current.type == TOK_COMMA)
        {
            advance();
            continue;
        }
        // 嵌套类：class Outer { class Inner { ... } } → 登记成 Outer.Inner
        if (current.type == TOK_CLASS || current.type == TOK_STRUCT)
        {
            bool isC3 = (current.type == TOK_CLASS);
            parseStructEx(isC3, false, false, sd.name + ".");
            continue;
        }
        if (current.type == TOK_IDENT && (current.strVal == "abstract" || current.strVal == "interface"))
        {
            Lexer::Snap sn3 = lex.snapshot();
            Token tk3 = current;
            markRecord();
            advance();
            bool isCls3 = (current.type == TOK_CLASS || current.type == TOK_STRUCT);
            lex.restore(sn3);
            current = tk3;
            rollbackRecord();
            if (isCls3)
            {
                bool isAbs3 = (current.strVal == "abstract");
                advance();   // 吃掉 abstract / interface
                parseStructEx(true, isAbs3, !isAbs3, sd.name + ".");
                continue;
            }
        }
        // 修饰符：private / protected / public / static / abstract（可以连着写）
        bool fPriv = false, fStatic = false;
        while (current.type == TOK_IDENT &&
               (current.strVal == "private" || current.strVal == "public" ||
                current.strVal == "protected" || current.strVal == "static" ||
                current.strVal == "abstract"))
        {
            if (current.strVal == "private" || current.strVal == "protected") fPriv = true;
            else if (current.strVal == "static") fStatic = true;
            advance();
        }
        // 类内运算符：operator +(P o) -> P { ... }，等价于 func +(P o)
        if (current.type == TOK_IDENT && current.strVal == "operator")
        {
            advance();   // 吃掉 operator
            std::string sym;
            bool ateSym = false;
            if (current.type == TOK_USEROP)
            {
                sym = current.strVal;
                advance();
                ateSym = true;
            }
            else if (current.type == TOK_LBRACK)
            {
                advance();
                if (current.type != TOK_RBRACK) { perr("need ']' to make operator[]\n"); continue; }
                advance();
                sym = "[]";
                ateSym = true;
            }
            else if (current.type == TOK_LPAREN)
            {
                advance();
                if (current.type != TOK_RPAREN) { perr("need ')' to make operator()\n"); continue; }
                advance();
                sym = "()";
                ateSym = true;
            }
            if (!ateSym)
            {
                sym = opTokenName(current.type);
                if (sym.empty()) sym = kwTokenName(current.type);
                if (sym.empty())
                {
                    perr("need an operator symbol after operator\n");
                    continue;
                }
                advance();
            }
            parseMethodDef(sd, fPriv, fStatic, sym, true);
            continue;
        }
        // 构造函数：init func(参数) { ... }（名字写在 func 前面；老的 func init(...) 也照样能用）
        if (current.type == TOK_IDENT && current.strVal == "init")
        {
            Lexer::Snap cs = lex.snapshot();
            Token ct = current;
            markRecord();
            advance();
            bool isCtor = (current.type == TOK_FUNC);
            lex.restore(cs);
            current = ct;
            rollbackRecord();
            if (isCtor)
            {
                advance();    // 吃掉 init
                parseMethodDef(sd, fPriv, fStatic, "init");
                continue;
            }
        }
        // 方法：func name(...) -> type { ... }
        if (current.type == TOK_FUNC)
        {
            // func NAME ( → 方法定义（含 func get v() / func +(P o)）；funcref cb → 函数值类型的字段
            if (funcStartsDef())
            {
                parseMethodDef(sd, fPriv, fStatic);
                continue;
            }
        }
        TokenType ft = TOK_IDENT;
        std::string fTypeName;   // 字段声明的类型描述（T / array<T> / Point / Box<int>）：泛型实例化要把 T 换掉
        if (current.type == TOK_FUNC)   // funcref cb / func(int) -> int cb：函数值类型的字段
        {
            ft = TOK_FUNC;
            fTypeName = "func";
            advance();
            if (current.type == TOK_LPAREN)   // 跳过签名：func(int) -> bool cb
            {
                int d = 0;
                while (current.type != TOK_EOF)
                {
                    if (current.type == TOK_LPAREN) d++;
                    else if (current.type == TOK_RPAREN) { d--; if (d == 0) { advance(); break; } }
                    advance();
                }
                if (current.type == TOK_ARROW)
                {
                    advance();
                    if (isTypeLikeTok(current.type) || current.type == TOK_IDENT) advance();
                    skipTypeArgs();
                    if (current.type == TOK_LPAREN)   // -> func(int) -> int
                    {
                        int d2 = 0;
                        while (current.type != TOK_EOF)
                        {
                            if (current.type == TOK_LPAREN) d2++;
                            else if (current.type == TOK_RPAREN) { d2--; if (d2 == 0) { advance(); break; } }
                            advance();
                        }
                    }
                }
            }
        }
        else if (current.type == TOK_VAR || current.type == TOK_CONST)
        {
            // var v = 1 / const v = 1：不做类型转换，值原样存（和函数体里 var 一致）
            ft = TOK_IDENT;
            fTypeName.clear();
            advance();
        }
        else if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_CHR ||
                 current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
                 current.type == TOK_PTR)
        {
            ft = current.type;
            fTypeName = kwTokenName(current.type);
            advance();
            fTypeName += eatTypeArgsSuffix();     // array<T> / dict<str, T>
        }
        else if (current.type == TOK_IDENT)
        {
            // Point a / Line l：字段类型是另一个结构体，两个标识符连写
            Lexer::Snap s0 = lex.snapshot();
            Token t0 = current;
            markRecord();
            advance();
            bool typeAhead = (current.type == TOK_IDENT || current.type == TOK_LT);
            lex.restore(s0);
            current = t0;
            rollbackRecord();
            if (typeAhead)
            {
                fTypeName = current.strVal;
                advance();      // 吃掉类型名，字段按值原样存
                fTypeName += eatTypeArgsSuffix();   // Box<int> inner
                ft = tokenTypeOfDesc(fTypeName);
            }
        }
        bool fNull = false;
        if (current.type == TOK_QUESTION) { fNull = true; advance(); }   // int? n：字段允许 null
        if (current.type != TOK_IDENT)
        {
            perr("need a field name in %s %s\n", isClass ? "class" : "struct", sd.name.c_str());
            advance();
            continue;
        }
        sd.fields.push_back({current.strVal, ft});
        sd.fieldTypeNames.push_back(fTypeName);
        sd.fieldPrivate.push_back(fPriv);
        sd.fieldStatic.push_back(fStatic);
        sd.fieldNullable.push_back(fNull);
        advance();
        // 字段默认值：int age = 3（可以引用同类前面已经算好的字段，如 int b = a * 3）
        bool hasDef = false;
        Variant defV(0LL);
        if (current.type == TOK_EQ)
        {
            advance();
            bool savedG = g_exec;
            g_exec = true;
            frames.push_back({});
            frameLevel.push_back(false);
            for (auto &sf : seenFields)
            {
                Var sv;
                sv.name = sf.first;
                sv.val = sf.second;
                frames.back().push_back(sv);
            }
            defV = convByDecl(ft, parseExpr(), fNull);
            frames.pop_back();
            frameLevel.pop_back();
            g_exec = savedG;
            hasDef = true;
        }
        seenFields.push_back({sd.fields.back().first, defV});
        sd.fieldHasDefault.push_back(hasDef);
        sd.fieldDefaults.push_back(defV);
    }
    if (current.type == TOK_RBRACE) advance();

    // namespace 里的类/结构体登记成全名（geo.Vec）：外面只能写 geo.Vec，不污染全局
    if (!g_nsPrefix.empty())
    {
        sd.name = g_nsPrefix + sd.name;
        for (auto &b : sd.bases)
        {
            const StructDef *bp = findStruct(b);
            if (bp) b = bp->name;
        }
        if (!sd.base.empty())
        {
            const StructDef *bp = findStruct(sd.base);
            if (bp) sd.base = bp->name;
        }
    }

    // 同名重复定义：后一个覆盖前一个
    sd.modKey = g_curModKey;                            // 记下来源模块：没 export 出去的类模块外看不见
    std::string bareName = sd.name;                     // export 名单用裸名登记
    {
        auto itp = g_modClassPrefix.find(g_curModKey);
        std::string pre = (itp == g_modClassPrefix.end()) ? std::string() : itp->second;
        if (!pre.empty())
        {
            // 本模块有同名类被别的模块占了：自己的类统一改名成 别名.类名，两边都活着
            sd.name = pre + bareName;
            if (!sd.base.empty())
            {
                const StructDef *bp = findStructRaw(sd.base);
                std::string tn = tailAfterDot(sd.base);
                if (g_curModClassNames.count(tn) && (!bp || bp->modKey != g_curModKey)) sd.base = pre + tn;
            }
            for (auto &b : sd.bases) b = addClassPrefix(b, pre, g_curModClassNames);
            for (auto &ft : sd.fieldTypeNames) ft = addClassPrefix(ft, pre, g_curModClassNames);
            for (auto &m : sd.methods)
            {
                for (auto &pt : m.paramTypeName) pt = addClassPrefix(pt, pre, g_curModClassNames);
                m.retTypeName = addClassPrefix(m.retTypeName, pre, g_curModClassNames);
            }
        }
    }
    size_t idx = structs.size();
    for (size_t i = 0; i < structs.size(); i++)
        if (structs[i].name == sd.name) { idx = i; break; }
    if (idx == structs.size()) structs.push_back(sd);
    else structs[idx] = sd;
    noteExportName(bareName);

    // interface / abstract 类：没实现完的抽象方法留在自己身上，继续传给子类
    if (sd.isAbstract || sd.isInterface) structs[idx].isAbstract = true;
    else
    {
        // 具体类：父类链上的抽象方法必须都实现（含在自己祖先里实现的）
        auto implAny = [&](const std::string &from, const std::string &mnm, size_t argc) -> bool
        {
            std::vector<const StructDef *> ch = baseChainOf(from);
            for (size_t ci = 0; ci < ch.size(); ci++)
            {
                for (auto &m : ch[ci]->methods)
                    if (m.name == mnm && m.params.size() == argc && !m.isAbstract) return true;
            }
            return false;
        };
        std::vector<std::string> missing;
        std::vector<const StructDef *> chain = baseChainOf(sd.name);
        for (size_t ci = 1; ci < chain.size(); ci++)   // 跳过自己
        {
            const StructDef *bs = chain[ci];
            for (auto &bm : bs->methods)
            {
                if (!bm.isAbstract) continue;
                if (!implAny(sd.name, bm.name, bm.params.size()) &&
                    std::find(missing.begin(), missing.end(), bm.name) == missing.end())
                    missing.push_back(bm.name);
            }
        }
        if (!missing.empty())
        {
            std::string lst;
            for (size_t i = 0; i < missing.size(); i++) lst += (i ? ", " : "") + missing[i];
            perr("%s must implement abstract method(s): %s\n", sd.name.c_str(), lst.c_str());
            structs[idx].isAbstract = true;   // 没实现完，还是抽象的
        }
    }

    // 预初始化 static 字段：没构造过对象也能用 类名.字段 读
    for (size_t k = 0; k < sd.fields.size(); k++)
    {
        if (k >= sd.fieldStatic.size() || !sd.fieldStatic[k]) continue;
        std::string key = sd.name + "." + sd.fields[k].first;
        if (g_statics.find(key) != g_statics.end()) continue;
        Variant dv(0LL);
        if (k < sd.fieldHasDefault.size() && sd.fieldHasDefault[k]) dv = deepCopy(sd.fieldDefaults[k]);
        else
        {
            TokenType ft = sd.fields[k].second;
            if (ft == TOK_FLOAT) dv = Variant(0.0);
            else if (ft == TOK_STR) dv = Variant(std::string(""));
            else if (ft == TOK_CHR) dv = Variant::makeChar(std::string(""));
            else if (ft == TOK_ARRAY) dv = Variant(ArrayT{});
            else if (ft == TOK_DICT) dv = Variant::makeDict(DictT{});
            else if (ft == TOK_PTR) dv = Variant::makeNullPtr();
        }
        g_statics[key] = dv;
    }
}

// 运算符 token 当方法名：func +(P o) / func ==(P o)
static std::string opTokenName(TokenType t)
{
    switch (t)
    {
        case TOK_PLUS: return "+";
        case TOK_MINUS: return "-";
        case TOK_STAR: return "*";
        case TOK_SLASH: return "/";
        case TOK_PERCENT: return "%";
        case TOK_EQEQ: return "==";
        case TOK_NEQ: return "!=";
        case TOK_LT: return "<";
        case TOK_LE: return "<=";
        case TOK_GT: return ">";
        case TOK_GE: return ">=";
        case TOK_BITAND: return "&";
        case TOK_BITOR: return "|";
        case TOK_XOR: return "^";
        case TOK_SHL: return "<<";
        case TOK_SHR: return ">>";
        case TOK_TILDE: return "~";
        case TOK_NOT: return "!";
        case TOK_POW: return "**";
        case TOK_NULLCOALESCE: return "??";
        default: return "";
    }
}

// 关键字 token 当方法名：func str() / func int()
static std::string kwTokenName(TokenType t)
{
    switch (t)
    {
        case TOK_STR: return "str";
        case TOK_INT: return "int";
        case TOK_FLOAT: return "float";
        case TOK_CHR: return "chr";
        case TOK_ARRAY: return "array";
        case TOK_DICT: return "dict";
        case TOK_PTR: return "ptr";
        case TOK_IN: return "in";
        case TOK_IS: return "is";
        case TOK_NULL: return "null";
        default: return "";
    }
}

// class 体里的 func：和 parseFunc 一个套路，只是把 body 挂在类上，不注册进全局 funcs
void Parser::parseMethodDef(StructDef &sd, bool isPrivate, bool isStatic, const std::string &forcedName, bool alreadyAdvanced)
{
    if (!alreadyAdvanced) advance();   // 吃掉 func（类内 operator + 从别的入口进来时已吃过）
    MethodDef md;
    md.isPrivate = isPrivate;
    md.isStatic = isStatic;
    if (!forcedName.empty())
    {
        md.name = forcedName;      // init func(参数)：名字写在 func 前面了，这里不再读
    }
    else if (current.type == TOK_IDENT)
    {
        md.name = current.strVal;
        advance();
        if (current.type == TOK_LT) md.typeParams = collectTypeParams(&md.typeCons);   // func map<T>(...)：方法级泛型

        // func get y() / func set y(v)：属性访问器，注册成名为 y 的方法
        if ((md.name == "get" || md.name == "set") && current.type == TOK_IDENT)
        {
            std::string kind = md.name;
            std::string prop = current.strVal;
            advance();
            if (current.type == TOK_LPAREN)
            {
                md.name = prop;
                md.isGetter = (kind == "get");
                md.isSetter = (kind == "set");
            }
            else
            {
                perr("need '(' after %s %s\n", kind.c_str(), prop.c_str());
                return;
            }
        }
    }
    else
    {
        bool ateSym = false;
        // func [](int i) / func ()(int x)：下标和调用运算符（左操作数是 this）
        if (current.type == TOK_LBRACK)
        {
            advance();
            if (current.type != TOK_RBRACK)
            {
                perr("need ']' after '[' in operator\n");
                return;
            }
            advance();
            md.name = "[]";
            ateSym = true;
        }
        else if (current.type == TOK_LPAREN)
        {
            advance();
            if (current.type != TOK_RPAREN)
            {
                perr("need ')' after '(' in operator\n");
                return;
            }
            advance();
            md.name = "()";
            ateSym = true;
        }
        if (!ateSym)
        {
            std::string opn = opTokenName(current.type);
            if (opn.empty()) opn = kwTokenName(current.type);
            if (opn.empty())
            {
                perr("need a method name after func (token type %d)\n", (int)current.type);
                return;
            }
            md.name = opn;      // func +(P o)：运算符重载
            advance();
        }
    }

    if (current.type != TOK_LPAREN)
    {
        perr("need '(' after method name\n");
        return;
    }
    advance();

    bool hasFirstParam = false;      // 类内运算符误写成顶层形式时要看第一个形参的类型
    std::string firstParamType;
    while (current.type != TOK_RPAREN)
    {
        TokenType t = TOK_IDENT;
        std::string mptd;      // 参数类型描述（T / array<T> / Point）：泛型实例化要用
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR)
        {
            t = current.type;
            mptd = kwTokenName(current.type);
            advance();
            mptd += eatTypeArgsSuffix();
        }
        else if (current.type == TOK_FUNC)   // funcref cb / func(int) -> int cb：函数值参数
        {
            t = TOK_FUNC;
            mptd = "func";
            advance();
            if (current.type == TOK_LPAREN)   // 跳过签名
            {
                int d = 0;
                while (current.type != TOK_EOF)
                {
                    if (current.type == TOK_LPAREN) d++;
                    else if (current.type == TOK_RPAREN) { d--; if (d == 0) { advance(); break; } }
                    advance();
                }
                if (current.type == TOK_ARROW)
                {
                    advance();
                    if (isTypeLikeTok(current.type) || current.type == TOK_IDENT) advance();
                    skipTypeArgs();
                    if (current.type == TOK_LPAREN)   // -> func(int) -> int
                    {
                        int d2 = 0;
                        while (current.type != TOK_EOF)
                        {
                            if (current.type == TOK_LPAREN) d2++;
                            else if (current.type == TOK_RPAREN) { d2--; if (d2 == 0) { advance(); break; } }
                            advance();
                        }
                    }
                }
            }
        }
        else if (current.type == TOK_IDENT)
        {
            // Point a：两个标识符连写，前一个是类名；Box<int> a 也在这儿
            Lexer::Snap s0 = lex.snapshot();
            Token t0 = current;
            markRecord();
            advance();
            bool typeAhead = (current.type == TOK_IDENT || current.type == TOK_LT);
            lex.restore(s0);
            current = t0;
            rollbackRecord();
            if (typeAhead)
            {
                mptd = current.strVal;
                advance();
                mptd += eatTypeArgsSuffix();
                t = tokenTypeOfDesc(mptd);
            }
        }
        // 联合类型：int|str / Point|int|float —— 实参满足任一支就行
        while (current.type == TOK_BITOR)
        {
            advance();
            std::string uni;
            if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_CHR ||
                current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
                current.type == TOK_PTR)
            {
                uni = kwTokenName(current.type);
                advance();
                uni += eatTypeArgsSuffix();
            }
            else if (current.type == TOK_IDENT)
            {
                uni = current.strVal;
                advance();
                if (current.type == TOK_LT) uni += eatTypeArgsSuffix();
            }
            else { perr("need a type after '|' in param\n"); break; }
            mptd += "|" + uni;
        }
        bool mByRef = false;
        if (current.type == TOK_BITAND) { mByRef = true; advance(); }    // int &v
        bool mNull = false;
        if (current.type == TOK_QUESTION) { mNull = true; advance(); }    // int? x
        // func m([a, b])：参数解构，展开成几个普通形参
        if (current.type == TOK_LBRACK || current.type == TOK_LBRACE)
        {
            DestrPat dp;
            if (!parseDestrPat(dp)) return;
            std::vector<std::string> names;
            collectDestrNames(dp, names);
            for (size_t ni = 0; ni < names.size(); ni++)
            {
                md.params.push_back({TOK_LET, names[ni]});
                md.paramTypeName.push_back("");
                md.byRef.push_back(false);
                md.paramNullable.push_back(0);
                md.hasDefault.push_back(false);
                md.defaults.push_back(Variant(0LL));
                md.defaultToks.push_back({});
            }
            if (current.type == TOK_COMMA) advance();
            else break;
            continue;
        }
        if (current.type != TOK_IDENT)
        {
            perr("need a param name in method %s\n", md.name.c_str());
            return;
        }
        std::string pname = current.strVal;
        advance();

        bool hasDef = false;
        Variant defV(0LL);
        std::vector<Token> mdtoks;
        if (current.type == TOK_EQ)
        {
            advance();
            bool savedG = g_exec;
            bool savedRec = lex.recording;
            g_exec = false;
            lex.recFrames.push_back(&mdtoks);
            lex.recording = true;
            parseExpr();
            lex.recording = savedRec;
            lex.recFrames.pop_back();
            g_exec = savedG;
            hasDef = true;
        }
        md.params.push_back({t, pname});
        md.paramTypeName.push_back(mptd);
        if (!hasFirstParam) { hasFirstParam = true; firstParamType = mptd; }
        md.byRef.push_back(mByRef);
        md.paramNullable.push_back(mNull ? 1 : 0);
        md.hasDefault.push_back(hasDef);
        md.defaults.push_back(defV);
        md.defaultToks.push_back(mdtoks);
        if (current.type == TOK_COMMA) advance();
        else break;
    }
    if (current.type == TOK_RPAREN) advance();
    else perr("method params missing )\n");

    // 类内运算符写成顶层形式（operator [](Vec a, int i)）：第一个形参就是 this，
    // 以前这种写法静默失效（v[0] 给 null / m(3) 报 no match），现在直接指出错误
    // 注意别误伤 func +(P o)：那是「右侧操作数就是同类」，只有一个参数，合法
    bool isSubscriptOp = (md.name == "[]" || md.name == "()");
    if (hasFirstParam && !md.name.empty() &&
        !(isalpha((unsigned char)md.name[0]) || md.name[0] == '_') &&
        firstParamType == sd.name && (isSubscriptOp || md.params.size() >= 2))
    {
        perr("operator %s inside a class must not repeat the left operand '%s' "
             "(write %s(...) and use `this`)\n",
             md.name.c_str(), sd.name.c_str(), md.name.c_str());
        // 把整个方法体吃掉再返回，否则 { ... } 里的每个记号都会被当成类成员再报一串
        while (current.type != TOK_EOF && current.type != TOK_LBRACE && current.type != TOK_RBRACE)
            advance();
        if (current.type == TOK_LBRACE)
        {
            int depth = 0;
            while (current.type != TOK_EOF)
            {
                if (current.type == TOK_LBRACE) depth++;
                else if (current.type == TOK_RBRACE) { depth--; advance(); if (depth <= 0) break; }
                advance();
            }
        }
        return;
    }

    if (current.type == TOK_ARROW)
    {
        advance();
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
            current.type == TOK_VOID || current.type == TOK_FUNC)
        {
            md.retType = current.type;
            if (current.type == TOK_INT && current.strVal == "bool") md.retTypeName = "bool";   // -> bool：返回 true/false
            advance();
            skipTypeArgs();
            if (current.type == TOK_QUESTION) { md.retNullable = true; advance(); }   // -> int?
            if (md.retType == TOK_FUNC && current.type == TOK_LPAREN)   // -> func(int) -> bool
            {
                md.hasRetFuncSig = true;
                parseRetFuncSig(md.retFuncParams, md.retFuncRet);
            }
        }
        else if (current.type == TOK_IDENT)     // -> Counter / -> geo.Vec：返回一个类/结构体
        {
            std::string cls = scanClassPath();
            if (cls.empty()) { cls = current.strVal; advance(); }
            if (current.type == TOK_LT) cls += eatTypeArgsSuffix();   // -> Box<int>
            if (current.type == TOK_QUESTION) { md.retNullable = true; advance(); }   // -> Point?
            md.retTypeName = cls;
        }
        else
        {
            perr("need a type after ->\n");
            return;
        }
    }

    if (current.type != TOK_LBRACE)
    {
        // 抽象方法：func area() -> int（没有 {} 体）
        if (sd.isAbstract || sd.isInterface)
        {
            md.isAbstract = true;
            sd.methods.push_back(md);
            return;
        }
        perr("need '{' for method body\n");
        return;
    }
    advance();

    // 先登记再录体：这样方法体内的 this.other() 能找到兄弟方法
    sd.methods.push_back(md);
    size_t mi = sd.methods.size() - 1;

    bool savedExec = g_exec;
    bool savedRec = lex.recording;
    std::string savedClass = g_curClass;
    g_exec = false;
    g_curClass = sd.name;      // 录制期让 super 能认出「我在哪个类里」
    g_curDefers = &sd.methods[mi].defers; g_curStatics = &sd.methods[mi].statics;
    lex.recFrames.push_back(&sd.methods[mi].body);
    lex.recording = true;
    g_funcDepth++;      // 体内 return 合法
    g_loopDepth++;      // 定义阶段不追究 break 的位置
    g_switchDepth++;
    parseBraceBody(false, false);
    g_switchDepth--;
    g_loopDepth--;
    g_funcDepth--;
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_curDefers = nullptr;
    g_curStatics = nullptr;
    for (auto &sv : sd.methods[mi].statics) sv.key = sd.name + "::" + md.name + "::" + sv.name;
    sd.methods[mi].hasYield = false;
    for (auto &t : sd.methods[mi].body)
        if (t.type == TOK_IDENT && t.strVal == "yield") { sd.methods[mi].hasYield = true; break; }   // 生成器
    g_curClass = savedClass;
    g_exec = savedExec;
}

// super.m(...)：current 是 "super"
bool Parser::trySuperCall(Variant &out)
{
    if (g_curClass.empty()) return false;     // 不在方法里：只是个叫 super 的变量

    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    advance();
    if (current.type != TOK_DOT)               // 没有 .method：当普通变量
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;
    }
    advance();
    if (current.type != TOK_IDENT)
    {
        perr("need a method name after super.\n");
        return true;
    }
    std::string m = current.strVal;
    advance();
    if (current.type != TOK_LPAREN)
    {
        perr("need ( after super.%s\n", m.c_str());
        return true;
    }
    advance();

    std::vector<Variant> args;
    if (current.type != TOK_RPAREN)
    {
        pushArg(args);
        while (current.type == TOK_COMMA)
        {
            advance();
            pushArg(args);
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("missing ) in super.%s(...)\n", m.c_str());

    if (!g_exec)
    {
        out = Variant(0LL);                    // 录制阶段只吃 token
        return true;
    }

    std::string base = baseOf(g_curClass);
    if (base.empty())
    {
        perr("%s has no base class\n", g_curClass.c_str());
        out = Variant(0LL);
        return true;
    }
    Variant *self = findVarRef("this");
    bool found = false;
    Variant r = callMethodOn(base, m, self, args, found);
    if (!found)
    {
        perr("%s has no method %s\n", base.c_str(), m.c_str());
        out = Variant(0LL);
        return true;
    }
    g_methodCall = false;
    out = r;
    return true;
}

// 内建调用：名字后面紧跟 '(' 才算，否则当普通变量
bool Parser::tryBuiltin(Variant &out)
{
    if (current.type != TOK_IDENT) return false;
    std::string nm = current.strVal;
    if (!g_aliases.empty())
    {
        // 别名指向内置函数（含 str/int/float/chr 这类转换名）也能调
        std::string al = resolveAliasName(nm);
        if (al != nm && (isBuiltinName(al) || isCastName(al)) && findFuncIndexCtx(al) == funcs.size())
            nm = al;
    }
    if (!isBuiltinName(nm) && !isCastName(nm)) return false;
    // 用户自己定义过同名函数（lib/math.esc 里的 sqrt/abs/...）就以用户的为准
    if (findFuncIndexCtx(nm) != funcs.size()) return false;
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    advance();
    if (current.type != TOK_LPAREN)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;      // 只是个同名变量
    }
    advance();
    if (nm == "limit") { out = parseLimit(); return true; }

    std::vector<Variant> args;
    if (current.type != TOK_RPAREN)
    {
        pushArg(args);
        while (current.type == TOK_COMMA)
        {
            advance();
            pushArg(args);
        }
    }
    if (current.type != TOK_RPAREN)
    {
        if (g_exec) perr("missing ) in %s(...)\n", nm.c_str());
    }
    else advance();

    out = callBuiltin(nm, args);
    return true;
}

// a[st:en]：end 不含，负值从尾部算（Python 风格），越界自动夹紧
Variant Parser::sliceValue(const Variant &c, Variant st, bool hasSt, Variant en, bool hasEn, Variant sp, bool hasSp, std::string &err)
{
    err.clear();
    if (c.tag == Variant::TAG_ARRAY)
    {
        const ArrayT &src = arrOf(c);
        long long n = (long long)src.size();
        long long step = hasSp ? toInt(sp) : 1;
        if (step == 0)
        {
            err = trMsg("slice step cannot be 0", "切片步长不能是 0");
            return Variant(0LL);
        }
        long long s = hasSt ? normIdx(toInt(st), n) : (step > 0 ? 0 : n - 1);
        long long e = hasEn ? normIdx(toInt(en), n) : (step > 0 ? n : -1);
        if (step > 0)
        {
            if (s < 0) s = 0;
            if (e > n) e = n;
            if (e < s) e = s;
        }
        else
        {
            if (s >= n) s = n - 1;
            if (e < -1) e = -1;
        }
        ArrayT out;
        if (step > 0)
            for (long long i = s; i < e; i += step) out.push_back(src[i]);
        else
            for (long long i = s; i > e; i += step) out.push_back(src[i]);
        return Variant(out);
    }
    if (c.tag == Variant::TAG_STR)
    {
        const std::string &s0 = std::get<std::string>(c.data);
        long long n = utf8Len(s0);
        long long step = hasSp ? toInt(sp) : 1;
        if (step == 0)
        {
            err = trMsg("slice step cannot be 0", "切片步长不能是 0");
            return Variant(0LL);
        }
        long long s = hasSt ? normIdx(toInt(st), n) : (step > 0 ? 0 : n - 1);
        long long e = hasEn ? normIdx(toInt(en), n) : (step > 0 ? n : -1);
        if (step > 0)
        {
            if (s < 0) s = 0;
            if (e > n) e = n;
            if (e < s) e = s;
            if (step == 1) return Variant(utf8Substr(s0, s, e - s));
            std::string out2;
            for (long long i = s; i < e; i += step) out2 += utf8Substr(s0, i, 1);
            return Variant(out2);
        }
        if (s >= n) s = n - 1;
        if (e < -1) e = -1;
        std::string out;
        for (long long i = s; i > e; i += step) out += utf8Substr(s0, i, 1);
        return Variant(out);
    }
    err = trMsg("slice needs an array or a string", "切片只支持数组和字符串");
    return Variant(0LL);
}

// 实参：通常是一个表达式；写成 ...xs 就是把这个数组摊成多个实参
// （slots 是引用参数的可写槽，摊出来的实参没有槽，一律补 nullptr）
void Parser::pushArg(std::vector<Variant> &args, std::vector<Variant *> *slots)
{
    if (current.type == TOK_ELLIPSIS)
    {
        advance();
        Variant v = parseExpr();
        if (slots && !slots->empty()) slots->pop_back();   // 调用方给 '...' 整体留的那个槽不要了
        if (!g_exec)
        {
            if (slots) slots->push_back(nullptr);
            return;
        }
        int cnt = 0;
        if (v.tag == Variant::TAG_ARRAY)
        {
            for (auto &x : arrOf(v)) { args.push_back(x); cnt++; }
        }
        else
        {
            args.push_back(v);
            cnt = 1;
        }
        if (slots)
            for (int i = 0; i < cnt; i++) slots->push_back(nullptr);
        return;
    }
    args.push_back(parseExpr());
}

// 解构模式：名字 / [子模式, ...] / {"key": 子模式, 名字, ...]
bool Parser::parseDestrPat(DestrPat &p)
{
    if (current.type == TOK_IDENT)
    {
        p.kind = 0;
        p.name = current.strVal;
        advance();
        return true;
    }
    if (current.type == TOK_LBRACK)
    {
        p.kind = 1;
        advance();
        while (current.type != TOK_RBRACK && current.type != TOK_EOF)
        {
            if (current.type == TOK_COMMA) { advance(); continue; }
            DestrPat sub;
            if (!parseDestrPat(sub)) return false;
            p.items.push_back(sub);
        }
        if (current.type == TOK_RBRACK) advance();
        else { perr("destructuring pattern missing ]\n"); return false; }
        return true;
    }
    if (current.type == TOK_LBRACE)
    {
        p.kind = 2;
        advance();
        while (current.type != TOK_RBRACE && current.type != TOK_EOF)
        {
            if (current.type == TOK_COMMA) { advance(); continue; }
            if (current.type == TOK_STRING)
            {
                std::string key = current.strVal;
                advance();
                if (current.type != TOK_COLON)
                {
                    perr("dict destructuring needs ':' after key\n");
                    return false;
                }
                advance();
                DestrPat sub;
                if (!parseDestrPat(sub)) return false;
                p.pairs.push_back({key, sub});
                continue;
            }
            if (current.type == TOK_IDENT)
            {
                std::string key = current.strVal;
                advance();
                if (current.type == TOK_COLON)
                {
                    advance();
                    DestrPat sub;
                    if (!parseDestrPat(sub)) return false;
                    p.pairs.push_back({key, sub});
                }
                else
                {
                    DestrPat sub;
                    sub.kind = 0;
                    sub.name = key;
                    p.pairs.push_back({key, sub});
                }
                continue;
            }
            perr("bad destructuring pattern\n");
            return false;
        }
        if (current.type == TOK_RBRACE) advance();
        else { perr("destructuring pattern missing }\n"); return false; }
        return true;
    }
    perr("bad destructuring pattern\n");
    return false;
}

void Parser::bindDestrPat(const DestrPat &p, const Variant &src)
{
    if (p.kind == 0)
    {
        declareLocal(p.name, src);
        return;
    }
    if (p.kind == 1)
    {
        ArrayT none;
        const ArrayT *arr = (src.tag == Variant::TAG_ARRAY) ? &arrOf(src) : &none;
        for (size_t i = 0; i < p.items.size(); i++)
            bindDestrPat(p.items[i], (i < arr->size()) ? (*arr)[i] : Variant::makeNull());
        return;
    }
    DictT noDict;
    const DictT *dd = (src.tag == Variant::TAG_DICT) ? &dictOf(src) : &noDict;
    for (auto &kv : p.pairs)
    {
        auto it = dd->find(kv.first);
        bindDestrPat(kv.second, (it != dd->end()) ? it->second : Variant::makeNull());
    }
}

// 单元后面可以接任意多个 [index]，支持 arr[0]、arr[1][2]
Variant Parser::parsePrimary()
{
    // match 表达式：match x { 1: "one"; 2, 3: "few"; default: "many" }
    if (current.type == TOK_IDENT && current.strVal == "match") return parseMatch();

    // try 表达式：var x = try { panic("x") } catch e { 2 }
    if (current.type == TOK_TRY) return parsePostfix(parseTryExpr());

    // 箭头函数：(x) => x * 2 / x => x * 2 / (a, b) => { ... }
    if (current.type == TOK_LPAREN || current.type == TOK_IDENT)
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        bool arrow = false;
        if (current.type == TOK_LPAREN)
        {
            int d = 0;
            while (current.type != TOK_EOF)
            {
                if (current.type == TOK_LPAREN) d++;
                else if (current.type == TOK_RPAREN) { d--; if (d == 0) { advance(); break; } }
                advance();
            }
            arrow = (current.type == TOK_FATARROW);
        }
        else
        {
            advance();
            arrow = (current.type == TOK_FATARROW);
        }
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        if (arrow) return parsePostfix(parseArrowFunc());
    }

    // 前缀 ++i / --i：先加减，再取（加完之后）的值
    if (current.type == TOK_PLUSPLUS || current.type == TOK_MINUSMINUS)
    {
        bool plus = (current.type == TOK_PLUSPLUS);
        advance();
        if (current.type != TOK_IDENT)
        {
            if (g_exec) perr("need a variable after '%s'\n", plus ? "++" : "--");
            return Variant(0LL);
        }
        std::string nm = current.strVal;
        advance();
        Variant *base = findVarRef(nm);
        if (!base)
        {
            if (g_exec) perr("undefined var %s\n", nm.c_str());
            return Variant(0LL);
        }
        Var *entry = findVarEntry(nm);
        if (entry && entry->isConst && g_exec)
        {
            perr("%s is const\n", nm.c_str());
            return Variant(0LL);
        }
        Variant *target = base;
        if (current.type == TOK_LBRACK)
        {
            advance();
            Variant idxV = parseExpr();
            if (current.type != TOK_RBRACK)
            {
                perr("missing ]\n");
                return Variant(0LL);
            }
            advance();
            target = elemRef(base, idxV, true);
            if (!target)
            {
                if (g_exec) perr("%s: no element for index %s\n", nm.c_str(), toStr(idxV).c_str());
                return Variant(0LL);
            }
        }
        else if (current.type == TOK_DOT || current.type == TOK_SAFEDOT)
        {
            advance();
            if (current.type != TOK_IDENT)
            {
                perr("need a field name after '.'\n");
                return Variant(0LL);
            }
            std::string fn = current.strVal;
            advance();
            target = elemRef(base, Variant(fn), true);
            if (!target)
            {
                if (g_exec) perr("%s.%s is not a field\n", nm.c_str(), fn.c_str());
                return Variant(0LL);
            }
        }
        if (g_exec)
        {
            Variant nv = plus ? opAdd(*target, Variant(1LL)) : opSub(*target, Variant(1LL));
            *target = (target->tag == Variant::TAG_CHR) ? makeChr(nv) : nv;
        }
        return parsePostfix(*target);
    }

    // super.m(...)：在当前类的父类链上调方法，作用在同一个 this 上
    if (current.type == TOK_IDENT && current.strVal == "super")
    {
        Variant sup(0LL);
        if (trySuperCall(sup)) return parsePostfix(sup);
    }

    Variant bt(0LL);
    if (tryStaticCall(bt)) return parsePostfix(bt);    // Counter.make(3)
    if (tryStructInit(bt)) return parsePostfix(bt);   // Point(1, 2)
    if (tryBuiltin(bt)) return parsePostfix(bt);      // len / substr / upper ... 这些内建
    if (tryCallFunc(bt)) return parsePostfix(bt);     // 用户定义的 func（结果还能 .len() 之类）
    // 变量（含下标）单独走一条路：这样 a++ / a-- 能直接改左值，并返回「加之前」的值
    if (current.type == TOK_IDENT)
    {
        std::string name = current.strVal;
        int nameLine = current.line, nameCol = current.col;   // 报错时插入符要指到名字本身
        advance();
        Variant *slot = findVarRef(name);
        Var *entry = findVarEntry(name);

        std::vector<Variant> path;
        while (current.type == TOK_LBRACK || current.type == TOK_SAFELBRACK)
        {
            if (current.type == TOK_SAFELBRACK)
            {
                // a?[k]：基变量是 null 就整段跳过，给 null
                Variant *base0 = slot;
                for (size_t k = 0; k < path.size() && base0; k++) base0 = elemRef(base0, path[k], false);
                if (g_exec && (!base0 || base0->tag == Variant::TAG_NULL))
                {
                    int depth = 0;
                    advance();
                    while (current.type != TOK_EOF)
                    {
                        if (current.type == TOK_LBRACK || current.type == TOK_LPAREN || current.type == TOK_LBRACE) depth++;
                        else if (current.type == TOK_RBRACK || current.type == TOK_RPAREN || current.type == TOK_RBRACE)
                        {
                            if (depth == 0) { advance(); break; }
                            depth--;
                        }
                        advance();
                    }
                    return parsePostfix(Variant::makeNull());
                }
                current.type = TOK_LBRACK;
            }
            advance();
            // 切片：a[1:3] / a[:3] / a[1:] / a[:]
            bool hasSt = true;
            Variant stV(0LL);
            if (current.type == TOK_COLON) hasSt = false;
            else stV = parseExpr();

            if (hasSt && current.type == TOK_COMMA)
            {
                // a[0, 1]：多参下标，快速路径交给 operator[]
                std::vector<Variant> args{stV};
                while (current.type == TOK_COMMA)
                {
                    advance();
                    args.push_back(parseExpr());
                }
                if (current.type != TOK_RBRACK)
                {
                    perr("missing ]\n");
                    return Variant(0LL);
                }
                advance();
                if (!g_exec) return parsePostfix(Variant(0LL));
                Variant base(0LL);
                bool okBase = (slot != nullptr);
                if (okBase)
                {
                    Variant *t = slot;
                    for (size_t k = 0; k < path.size(); k++)
                    {
                        Variant *nx = elemRef(t, path[k], false);
                        if (!nx) { okBase = false; break; }
                        t = nx;
                    }
                    if (okBase) base = *t;
                }
                if (okBase)
                {
                    Variant opOut;
                    if (trySubscriptCall("[]", base, args, opOut)) return parsePostfix(slotValue(opOut));
                }
                perr("multi-arg subscript needs operator[]\n");
                return Variant(0LL);
            }

            if (current.type == TOK_COLON)
            {
                advance();
                bool hasEn = false;
                Variant enV(0LL);
                if (current.type != TOK_RBRACK && current.type != TOK_COLON)
                {
                    enV = parseExpr();
                    hasEn = true;
                }
                // 步长：a[0:6:2] / a[::-1] / a[::2]（第三段空着就是 1）
                bool hasSp = false;
                Variant spV(1LL);
                if (current.type == TOK_COLON)
                {
                    advance();
                    if (current.type != TOK_RBRACK)
                    {
                        spV = parseExpr();
                        hasSp = true;
                    }
                }
                if (current.type != TOK_RBRACK)
                {
                    perr("missing ] after slice\n");
                    return Variant(0LL);
                }
                advance();

                Variant container(0LL);
                bool bad = false;
                if (slot)
                {
                    Variant *t = slot;
                    for (size_t k = 0; k < path.size(); k++)
                    {
                        Variant *nx = elemRef(t, path[k], false);
                        if (!nx) { bad = true; break; }
                        t = nx;
                    }
                    if (!bad) container = *t;
                }
                std::string err;
                Variant sv = sliceValue(container, stV, hasSt, enV, hasEn, spV, hasSp, err);
                if (!err.empty())
                {
                    if (g_exec)
                    {
                        perr("%s: %s\n", name.c_str(), err.c_str());
                        return Variant(0LL);
                    }
                    // 录制阶段（变量还不存在）：照样把后面的 .method() / [i] 吃干净
                    return parsePostfix(Variant(0LL));
                }
                return parsePostfix(sv);   // 切出来的值还能接着 .method()
            }

            if (current.type != TOK_RBRACK)
            {
                perr("missing ]\n");
                return Variant(0LL);
            }
            advance();
            // 类/字典定义了 operator[](基, 下标)：这一级由它接手，剩下的后缀交给 parsePostfix
            if (g_exec && slot)
            {
                Variant base;
                bool okBase = true;
                Variant *t = slot;
                for (size_t k = 0; k < path.size(); k++)
                {
                    Variant *nx = elemRef(t, path[k], false);
                    if (!nx) { okBase = false; break; }
                    t = nx;
                }
                if (okBase)
                {
                    base = *t;
                    std::vector<Variant> oa{stV};
                    Variant opOut;
                    if (trySubscriptCall("[]", base, oa, opOut)) return parsePostfix(slotValue(opOut));
                }
            }
            path.push_back(stV);
        }

        bool isInc = (current.type == TOK_PLUSPLUS || current.type == TOK_MINUSMINUS);
        bool plus = (current.type == TOK_PLUSPLUS);
        if (isInc)
        {
            if (entry && entry->isConst && g_exec) { perr("%s is const\n", name.c_str()); return Variant(0LL); }
            advance();
        }

        // 定位左值：前面几级必须是数组，最后一级可以是数组元素，也可以是字符串里的字符
        if (!slot)
        {
            // 泛型类名：Box<int>.count → 先按实参造出具体类，name 换成全名
            if (findStruct(name) && current.type == TOK_LT)
            {
                std::vector<std::string> ta;
                if (scanExplicitTypeArgs(ta))
                {
                    const StructDef *tpl = findStruct(name);
                    if (tpl && !tpl->typeParams.empty() && ta.size() == tpl->typeParams.size())
                        name = instantiateStruct(*tpl, ta)->name;
                }
            }
            // 类名.静态字段：A.count
            if (findStruct(name) && current.type == TOK_DOT)
            {
                Lexer::Snap s3 = lex.snapshot();
                Token tk3 = current;
                markRecord();
                advance();
                bool got = false;
                Variant sv(0LL);
                if (current.type == TOK_IDENT)
                {
                    std::string key = name + "." + current.strVal;
                    auto it = g_statics.find(key);
                    if (it != g_statics.end())
                    {
                        advance();
                        sv = it->second;
                        got = true;
                    }
                }
                if (got) return parsePostfix(sv);
                lex.restore(s3);
                current = tk3;
                rollbackRecord();
            }

            // 不是变量，但可能是函数名：当值传给 .map / .filter 这种要回调的地方
            if (isFuncName(name))
                return parsePostfix(Variant::makeFunc(name));
            if (!g_aliases.empty())
            {
                std::string al = resolveAliasName(name);
                if (al != name && isFuncName(al)) return parsePostfix(Variant::makeFunc(al));
            }

            // 录制期常见：方法体里构造泛型类，而类还没注册进 structs（Box<T>(x)）
            if (!g_exec && current.type == TOK_LT)
            {
                Lexer::Snap s5 = lex.snapshot();
                Token tk5 = current;
                markRecord();
                std::vector<std::string> ta;
                if (scanExplicitTypeArgs(ta) && current.type == TOK_LPAREN)
                {
                    advance();
                    if (current.type != TOK_RPAREN)
                    {
                        parseExpr();
                        while (current.type == TOK_COMMA)
                        {
                            advance();
                            parseExpr();
                        }
                    }
                    if (current.type == TOK_RPAREN) advance();
                    return parsePostfix(Variant::makeNull());
                }
                lex.restore(s5);
                current = tk5;
                rollbackRecord();
            }

            // 录制期常见：方法体里构造 Point(...)，而类还没注册进 structs
            if (!g_exec && current.type == TOK_LPAREN)
            {
                advance();
                if (current.type != TOK_RPAREN)
                {
                    parseExpr();
                    while (current.type == TOK_COMMA)
                    {
                        advance();
                        parseExpr();
                    }
                }
                if (current.type == TOK_RPAREN) advance();
                return parsePostfix(Variant::makeNull());
            }

            // 变量还没定义（录制方法体时的 this.xxx 就是这种情况）：
            // .方法(...) 要把语法吃干净，.字段 就当读到 null
            if (current.type == TOK_DOT)
            {
                Lexer::Snap snap2 = lex.snapshot();
                Token save2 = current;
                markRecord();
                advance();
                bool isCall = false;
                if (current.type == TOK_IDENT)
                {
                    advance();
                    isCall = (current.type == TOK_LPAREN);
                }
                lex.restore(snap2);
                current = save2;
                rollbackRecord();

                if (!isCall) return parsePostfix(Variant::makeNull());

                Variant dummy(0LL);
                advance();
                if (current.type != TOK_IDENT)
                {
                    perr("need a method name after '.'\n");
                    return Variant(0LL);
                }
                bool savedExec = g_exec;
                g_exec = false;
                Variant r = parseMethodCall(&dummy);
                g_exec = savedExec;
                return r;
            }

            if (g_exec)
            {
                g_errLine = nameLine;
                g_errCol = nameCol;
                perr("undefined var %s\n", name.c_str());
            }
            return Variant(0LL);
        }

        // 逐级钻进去：数组按整数下标、字典按字符串键，最后一级留给取值/方法/自增
        for (int k = 0; k + 1 < (int)path.size(); k++)
        {
            Variant *nx = elemRef(slot, path[k], false);
            if (!nx)
            {
                if (g_exec) perr("%s: no element for index %s\n", name.c_str(), toStr(path[k]).c_str());
                return Variant(0LL);
            }
            slot = nx;
        }

        // 方法调用 or 字段读：a.push(x) / p.x / d.k
        if (current.type == TOK_DOT || current.type == TOK_SAFEDOT)
        {
            bool safe = (current.type == TOK_SAFEDOT);
            Variant *target = slot;
            if (!path.empty())
            {
                target = elemRef(slot, path.back(), false);
                if (!target)
                {
                    if (g_exec) perr("%s: no element for index %s\n", name.c_str(), toStr(path.back()).c_str());
                    return Variant(0LL);
                }
            }
            if (safe && target && target->tag == Variant::TAG_NULL)
            {
                // o?.x / o?.m(...)：左边是 null 就整段跳过，实参不求值
                advance();
                if (current.type == TOK_IDENT) advance();
                else { perr("need a field or method name after '?.'\n"); return Variant(0LL); }
                if (current.type == TOK_LPAREN)
                {
                    bool savedE = g_exec;
                    g_exec = false;
                    advance();
                    if (current.type != TOK_RPAREN)
                    {
                        parseExpr();
                        while (current.type == TOK_COMMA) { advance(); parseExpr(); }
                    }
                    if (current.type == TOK_RPAREN) advance();
                    else perr("missing ) in ?. call\n");
                    g_exec = savedE;
                }
                return parsePostfix(Variant::makeNull());
            }
            advance();   // 吃掉 '.'
            if (current.type != TOK_IDENT)
            {
                perr("need a method name after '.'\n");
                return Variant(0LL);
            }
            // 后面是 '(' 就是方法调用，否则当字段读（结构体字段 / 字典键）
            Lexer::Snap snap = lex.snapshot();
            Token saveTok = current;
            markRecord();
            std::string fname = current.strVal;
            advance();
            if (current.type == TOK_LPAREN)
            {
                lex.restore(snap);
                current = saveTok;
                rollbackRecord();
                return parseMethodCall(target, target);   // parseMethodCall 自己会吃掉名字和 '('
            }
            if (target && target->tag == Variant::TAG_OBJ && g_exec &&
                std::get<ObjT>(target->data).fields.find(fname) == std::get<ObjT>(target->data).fields.end())
            {
                // func get y()：o.y 就是调用 getter
                std::string cls0 = std::get<ObjT>(target->data).type;
                std::string own0;
                std::vector<Variant> noArgs0;
                const MethodDef *pm0 = findMethodOverload(cls0, fname, noArgs0, &own0);
                if (pm0 && pm0->isGetter)
                {
                    std::vector<Variant> noArgs;
                    bool okm = false;
                    Variant r = callMethodOn(cls0, fname, target, noArgs, okm);
                    if (!okm && g_exec) perr("%s has no getter %s\n", cls0.c_str(), fname.c_str());
                    g_methodCall = true;
                    return parsePostfix(r);
                }
                // o.add（后面没有括号，且不是字段）：把方法绑上 this，当值用
                std::string cls = std::get<ObjT>(target->data).type;
                std::string owner;
                if (findMethodByName(cls, fname, &owner))
                {
                    // 记住根变量名 + 路径，调用时取回真身，字段改动才能写回
                    std::string key = makeBoundKey(cls, fname, *target, name, path);
                    return parsePostfix(Variant::makeFunc(key));
                }
            }
            Variant *fv = elemRef(target, Variant(fname), false);
            if (!fv && g_exec && target && target->tag == Variant::TAG_OBJ &&
                !classHasField(std::get<ObjT>(target->data).type, fname))
            {
                // 类里没声明过、对象上也没有：打错字段名直接报错（不再是静默 null）
                perr("%s.%s is not a field\n", std::get<ObjT>(target->data).type.c_str(), fname.c_str());
            }
            Variant res = fv ? *fv : Variant::makeNull();
            return parsePostfix(res, fv);   // 带上字段槽，a.b.push(x) 才改得到原字段
        }

        Variant old(0LL);
        bool isStrIdx = false;
        long long strIdx = 0;
        if (path.empty())
        {
            old = *slot;
        }
        else if (slot->tag == Variant::TAG_STR)
        {
            std::string &s = std::get<std::string>(slot->data);
            strIdx = normIdx(toInt(path.back()), (long long)utf8Len(s));
            if (strIdx < 0 || strIdx >= (long long)utf8Len(s))
            {
                if (g_exec) perr("index %lld out of range (size %d)\n", toInt(path.back()), utf8Len(s));
                return Variant(0LL);
            }
            old = utf8AtVariant(s, strIdx);
            isStrIdx = true;
        }
        else
        {
            // func [] / operator[] 命中就交给它（obj[0] 这种自定义下标）
            if (g_exec)
            {
                std::vector<Variant> oa{path.back()};
                Variant opOut;
                if (trySubscriptCall("[]", *slot, oa, opOut)) return parsePostfix(slotValue(opOut));
            }
            Variant *nx = elemRef(slot, path.back(), false);
            if (nx) old = *nx;
            else if (slot->tag == Variant::TAG_DICT || slot->tag == Variant::TAG_OBJ)
                old = Variant::makeNull();   // 字典缺键 / 结构体缺字段给 null
            else
            {
                if (g_exec) perr("%s: no element for index %s\n", name.c_str(), toStr(path.back()).c_str());
                return Variant(0LL);
            }
        }

        if (isInc && g_exec)
        {
            Variant nv = plus ? opAdd(old, Variant(1LL)) : opSub(old, Variant(1LL));
            if (path.empty()) *slot = (slot->tag == Variant::TAG_CHR) ? makeChr(nv) : nv;
            else if (isStrIdx) utf8Set(std::get<std::string>(slot->data), strIdx, toCharString(nv));
            else
            {
                // v[i]++：写版本 → 返回 ptr 的槽 → 内建槽
                std::vector<Variant> sa{path.back(), nv};
                Variant sink;
                bool wrote = trySubscriptCall("[]", *slot, sa, sink);
                if (!wrote)
                {
                    std::vector<Variant> ra{path.back()};
                    Variant pv2;
                    if (trySubscriptCall("[]", *slot, ra, pv2) && pv2.tag == Variant::TAG_PTR)
                        wrote = ptrWrite(pv2, nv, true);
                }
                if (!wrote && slot->tag == Variant::TAG_OBJ)
                {
                    std::string ocls = std::get<ObjT>(slot->data).type;
                    std::string own0;
                    std::vector<Variant> probeR{path.back()};
                    if (findMethodOverload(ocls, "[]", probeR, &own0))
                    {
                        perr("%s: operator[] has no write form, add func [](idx, value)\n", ocls.c_str());
                        return Variant(0LL);
                    }
                }
                if (!wrote)
                {
                    Variant *nx = elemRef(slot, path.back(), true);
                    if (nx) *nx = nv;
                }
            }
        }
        // 函数值直接调用：g(1) 里的 g
        if (old.tag == Variant::TAG_FUNC && current.type == TOK_LPAREN)
        {
            bool ok2 = false;
            Variant r = invokeFuncValue(old, ok2);
            if (ok2) return parsePostfix(r);
        }
        return parsePostfix(old);   // 先用再加：表达式取的是加/减之前的值
    }

    Variant v = parseAtom();
    return parsePostfix(v);
}

// 值后面接 [i] / .method(...)，可以连着写
Variant Parser::parsePostfix(Variant v, Variant *root)
{
    while (true)
    {
        // 函数值后面跟 '('：当成调用（g(1)，g 是 lambda 或函数名）
        if (current.type == TOK_LPAREN && v.tag == Variant::TAG_FUNC)
        {
            bool ok2 = false;
            Variant r = invokeFuncValue(v, ok2);
            if (ok2) { v = r; continue; }
        }
        // func () / operator()：对象当函数用 a(1)
        bool hasCallOp = g_exec && (v.tag == Variant::TAG_OBJ || hasUserOp("()"));
        if (current.type == TOK_LPAREN && v.tag != Variant::TAG_FUNC && hasCallOp)
        {
            advance();
            std::vector<Variant> oa;
            if (current.type != TOK_RPAREN)
            {
                pushArg(oa);
                while (current.type == TOK_COMMA) { advance(); if (isListCloseTok(current.type)) break; pushArg(oa); }
            }
            if (current.type != TOK_RPAREN)
            {
                perr("missing ) in call\n");
                return Variant(0LL);
            }
            advance();
            Variant opOut;
            if (trySubscriptCall("()", v, oa, opOut)) { v = opOut; continue; }
            perr("no operator() matches this call\n");
            return Variant(0LL);
        }
        if (current.type == TOK_SAFELBRACK)
        {
            // a?[i]：a 是 null 就整个下标跳过，给 null；否则按普通下标走
            if (v.tag == Variant::TAG_NULL)
            {
                int depth = 0;
                advance();   // '?['
                while (current.type != TOK_EOF)
                {
                    if (current.type == TOK_LBRACK || current.type == TOK_LPAREN || current.type == TOK_LBRACE) depth++;
                    else if (current.type == TOK_RBRACK || current.type == TOK_RPAREN || current.type == TOK_RBRACE)
                    {
                        if (depth == 0) { advance(); break; }
                        depth--;
                    }
                    advance();
                }
                continue;
            }
            current.type = TOK_LBRACK;
        }
        if (current.type == TOK_LBRACK)
        {
            advance();
            bool hasSt = true;
            std::vector<Variant> multi;   // v[a, b]：多参下标，只有 operator[] 接得住
            Variant idxV(0LL);
            if (current.type == TOK_COLON) hasSt = false;
            else
            {
                idxV = parseExpr();
                while (current.type == TOK_COMMA)
                {
                    advance();
                    multi.push_back(idxV);
                    idxV = parseExpr();
                }
            }
            if (!multi.empty())
            {
                multi.push_back(idxV);
                if (current.type != TOK_RBRACK)
                {
                    perr("missing ]\n");
                    return Variant(0LL);
                }
                advance();
                if (!g_exec) { v = Variant(0LL); continue; }
                Variant opOut;
                if (trySubscriptCall("[]", v, multi, opOut)) { v = slotValue(opOut); continue; }
                perr("multi-arg subscript needs operator[]\n");
                return Variant(0LL);
            }

            // 切片（值形式）：f()[1:3] / "abc"[1:]
            if (current.type == TOK_COLON)
            {
                advance();
                bool hasEn = false;
                Variant enV(0LL);
                if (current.type != TOK_RBRACK && current.type != TOK_COLON) { enV = parseExpr(); hasEn = true; }
                bool hasSp = false;
                Variant spV(1LL);
                if (current.type == TOK_COLON)
                {
                    advance();
                    if (current.type != TOK_RBRACK) { spV = parseExpr(); hasSp = true; }
                }
                if (current.type != TOK_RBRACK)
                {
                    perr("missing ] after slice\n");
                    return Variant(0LL);
                }
                advance();
                std::string err;
                Variant sv = sliceValue(v, idxV, hasSt, enV, hasEn, spV, hasSp, err);
                if (!err.empty())
                {
                    if (g_exec)
                    {
                        perr("%s\n", err.c_str());
                        return Variant(0LL);
                    }
                    v = Variant(0LL);   // 录制阶段：值不合法也继续把后面的后缀吃掉
                    continue;
                }
                v = sv;
                continue;
            }

            if (current.type != TOK_RBRACK)
            {
                perr("missing ]\n");
                return Variant(0LL);
            }
            advance();

            // func [] / operator[](_ a, idx) 命中就先走重载（obj[0] 这种自定义下标）
            if (g_exec)
            {
                std::vector<Variant> oa{idxV};
                Variant opOut;
                if (trySubscriptCall("[]", v, oa, opOut))
                {
                    v = slotValue(opOut);   // 返回 ptr 就是可写槽，读位置自动解引用
                    continue;
                }
            }

            if (v.tag == Variant::TAG_ARRAY || v.tag == Variant::TAG_DICT || v.tag == Variant::TAG_OBJ)
            {
                Variant *nx = elemRef(&v, idxV, false);
                Variant elem;
                if (nx) elem = *nx;
                else if (v.tag == Variant::TAG_DICT || v.tag == Variant::TAG_OBJ) elem = Variant::makeNull();   // 缺键给 null
                else
                {
                    if (g_exec) perr("index %lld out of range (size %d)\n", toInt(idxV), (int)arrOf(v).size());
                    return Variant(0LL);
                }
                v = elem;   // 先拷出来，再覆盖 v（避免引用失效）
            }
            else if (v.tag == Variant::TAG_STR)
            {
                const std::string &s = std::get<std::string>(v.data);
                long long i = normIdx(toInt(idxV), (long long)utf8Len(s));
                if (i < 0 || i >= (long long)utf8Len(s))
                {
                    if (g_exec) perr("index %lld out of range (size %d)\n", toInt(idxV), utf8Len(s));
                    return Variant(0LL);
                }
                v = utf8AtVariant(s, i);
            }
            else
            {
                if (!g_exec) { v = Variant(0LL); continue; }   // 预扫阶段只想把 token 吃掉
                perr("value is not an array, dict or string\n");
                return Variant(0LL);
            }
            continue;
        }

        if (current.type == TOK_DOT || current.type == TOK_SAFEDOT)
        {
            bool safe = (current.type == TOK_SAFEDOT);
            advance();
            if (current.type != TOK_IDENT)
            {
                perr("need a method name after '.'\n");
                return Variant(0LL);
            }
            if (safe && v.tag == Variant::TAG_NULL)
            {
                // o?.x / o?.m(...)：左边是 null 就整段跳过，实参不求值，结果还是 null
                advance();
                if (current.type == TOK_LPAREN)
                {
                    bool savedE = g_exec;
                    g_exec = false;      // 只把括号吃干净
                    advance();
                    if (current.type != TOK_RPAREN)
                    {
                        parseExpr();
                        while (current.type == TOK_COMMA) { advance(); parseExpr(); }
                    }
                    if (current.type == TOK_RPAREN) advance();
                    else perr("missing ) in ?. call\n");
                    g_exec = savedE;
                }
                v = Variant::makeNull();
                continue;
            }
            // 后面是 '(' 就是方法调用，否则当字段读（结构体字段 / 字典键）
            Lexer::Snap snap = lex.snapshot();
            Token saveTok = current;
            markRecord();
            std::string fname = current.strVal;
            advance();
            if (current.type == TOK_LPAREN)
            {
                lex.restore(snap);
                current = saveTok;
                rollbackRecord();
                Variant res = parseMethodCall(&v, root);
                v = res;
                continue;
            }
            if (v.tag == Variant::TAG_OBJ && g_exec &&
                std::get<ObjT>(v.data).fields.find(fname) == std::get<ObjT>(v.data).fields.end())
            {
                // func get y()：值形式也走 getter
                std::string cls0 = std::get<ObjT>(v.data).type;
                std::string own0;
                std::vector<Variant> noArgs0;
                const MethodDef *pm0 = findMethodOverload(cls0, fname, noArgs0, &own0);
                if (pm0 && pm0->isGetter)
                {
                    Variant selfCopy = v;
                    std::vector<Variant> noArgs;
                    bool okm = false;
                    Variant r = callMethodOn(cls0, fname, &selfCopy, noArgs, okm);
                    g_methodCall = true;
                    v = r;
                    continue;
                }
                // o.add（后面没有括号，字段里也没有 add）：把方法绑上 this，让它能当值传/存
                std::string cls = std::get<ObjT>(v.data).type;
                std::string owner;
                if (findMethodByName(cls, fname, &owner))
                {
                    // root 是值的真实住处（字段槽/元素槽），有它绑上去就能回写
                    std::string key = makeBoundKey(cls, fname, v, std::string(), std::vector<Variant>(),
                                                   (root && root->tag == Variant::TAG_OBJ) ? root : nullptr);
                    v = Variant::makeFunc(key);
                    continue;
                }
            }
            Variant *fv = elemRef(&v, Variant(fname), false);
            if (!fv && g_exec && v.tag == Variant::TAG_OBJ &&
                !classHasField(std::get<ObjT>(v.data).type, fname))
            {
                // 类里没声明过这个字段、对象上也没有：打错名字直接报错，不再静默给 null
                perr("%s.%s is not a field\n", std::get<ObjT>(v.data).type.c_str(), fname.c_str());
            }
            v = fv ? *fv : Variant::makeNull();
            continue;
        }
        break;
    }
    return v;
}

// 当前位置是「形参名 = 」的命名实参开头吗（'==' 是另一个 token，不会误判）
bool Parser::namedAhead(std::string &pn)
{
    if (current.type != TOK_IDENT) return false;
    Lexer::Snap s = lex.snapshot();
    Token tk = current;
    markRecord();
    pn = current.strVal;
    advance();
    bool named = (current.type == TOK_EQ);
    lex.restore(s);
    current = tk;
    rollbackRecord();
    return named;
}

// 把「位置实参 + 命名实参」重排成按形参顺序摆好的 args：
//   f(1, c = 3)  →  args[0] = 1、args[2] = 3，given = {1, 0, 1}
// given 标出哪些位置真的给了值，没给的地方交给调用方填默认值。
// 出错返回 false（已经 perr 过），调用方别再往下走。
static bool arrangeNamedArgs(const std::string &who,
                             const std::vector<std::string> &pnames,
                             std::vector<Variant> &args,
                             const std::vector<std::pair<std::string, Variant>> &named,
                             std::vector<char> &given,
                             std::vector<Variant *> *argSlots,
                             const std::vector<Variant *> *namedSlots)
{
    // 形参位置 → 实参槽（引用参数写回要用，命名实参乱序时不能直接按下标取）
    std::vector<Variant *> ns(pnames.size(), nullptr);
    auto fillSlots = [&]() {
        if (!argSlots) return;
        for (size_t i = 0; i < args.size() && i < ns.size(); i++)
            if (i < argSlots->size()) ns[i] = (*argSlots)[i];
    };
    given.assign(pnames.size(), 0);
    if (named.empty())
    {
        for (size_t i = 0; i < args.size() && i < given.size(); i++) given[i] = 1;
        return true;
    }
    if (args.size() > pnames.size())
    {
        perr("%s takes %d argument(s), but %d positional given\n", who.c_str(), (int)pnames.size(), (int)args.size());
        return false;
    }
    std::vector<Variant> na(pnames.size());
    std::vector<char> ng(pnames.size(), 0);
    for (size_t i = 0; i < args.size(); i++) { na[i] = args[i]; ng[i] = 1; }
    if (argSlots) { fillSlots(); }
    bool bad = false;
    for (size_t j = 0; j < named.size(); j++)
    {
        auto &pr = named[j];
        int idx = -1;
        for (size_t i = 0; i < pnames.size(); i++)
            if (pnames[i] == pr.first) { idx = (int)i; break; }
        if (idx < 0)
        {
            perr("%s has no param named %s\n", who.c_str(), pr.first.c_str());
            bad = true;
            continue;
        }
        if (ng[idx])
        {
            perr("%s: param %s given twice\n", who.c_str(), pr.first.c_str());
            bad = true;
            continue;
        }
        na[idx] = pr.second;
        ng[idx] = 1;
        if (argSlots && namedSlots && j < namedSlots->size()) ns[idx] = (*namedSlots)[j];
    }
    args = na;
    given = ng;
    if (argSlots) *argSlots = ns;
    return !bad;
}

static std::vector<std::string> paramNamesOfMethod(const MethodDef &md)
{
    std::vector<std::string> out;
    for (auto &p : md.params) out.push_back(p.second);
    return out;
}

// 沿继承链找「形参名能对得上这组命名实参」的同名方法（方法当值调用时用）
static const MethodDef *findMethodByNamed(const std::string &cls, const std::string &m,
                                          const std::vector<std::pair<std::string, Variant>> &named,
                                          std::string &owner, std::set<std::string> &seen)
{
    if (!seen.insert(cls).second) return nullptr;
    const StructDef *sd = findStructRaw(cls);
    if (!sd) return nullptr;
    for (auto &mm : sd->methods)
    {
        if (mm.name != m) continue;
        bool ok = true;
        for (auto &pr : named)
        {
            bool hit = false;
            for (auto &pp : mm.params) if (pp.second == pr.first) { hit = true; break; }
            if (!hit) { ok = false; break; }
        }
        if (ok) { owner = sd->name; return &mm; }
    }
    for (auto &b : sd->bases)
        if (const MethodDef *r = findMethodByNamed(b, m, named, owner, seen)) return r;
    return nullptr;
}

// 当前实参若恰好是单个变量名（后面紧跟 , 或 )），返回它的槽；否则 nullptr。
Variant *Parser::peekArgSlot()
{
    if (current.type != TOK_IDENT) return nullptr;
    Lexer::Snap s = lex.snapshot();
    Token tk = current;
    markRecord();
    std::string vn = current.strVal;
    advance();
    bool simple = (current.type == TOK_COMMA || current.type == TOK_RPAREN);
    lex.restore(s);
    current = tk;
    rollbackRecord();
    return simple ? findVarRef(vn) : nullptr;
}

// 已经吃掉 '.'，current 是方法名
Variant Parser::parseMethodCall(Variant *slot, Variant *root)
{
    std::string m = current.strVal;
    advance();
    if (current.type != TOK_LPAREN)
    {
        perr("need ( after .%s\n", m.c_str());
        return Variant(0LL);
    }
    advance();

    std::vector<Variant> args;
    std::vector<Variant *> argSlots;   // 实参是单个变量时的槽（引用参数要写回）
    std::vector<std::pair<std::string, Variant>> namedArgs;   // 命名实参 p.add(e = 5)
    std::vector<Variant *> namedSlots;
    bool anyNamed = false;
    if (current.type != TOK_RPAREN)
    {
        for (;;)
        {
            std::string pn;
            if (namedAhead(pn))
            {
                advance();      // 形参名
                advance();      // '='
                Variant *sl = peekArgSlot();
                namedArgs.push_back({pn, parseExpr()});
                namedSlots.push_back(sl);
                argSlots.push_back(nullptr);
                anyNamed = true;
            }
            else
            {
                argSlots.push_back(peekArgSlot());
                if (anyNamed) perr("positional argument cannot follow a named one (in .%s(...))\n", m.c_str());
                pushArg(args, &argSlots);
            }
            if (current.type != TOK_COMMA) break;
            advance();
            if (isListCloseTok(current.type)) break;
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("missing ) in .%s(...)\n", m.c_str());

    if (!g_exec)
    {
        // 死分支/预扫：仍要把后面的 .xxx(...) / [i] 吃掉，否则链式会被截断
        g_methodCall = true;
        return parsePostfix(Variant::makeNull());
    }

    bool ok = false;
    Variant res;
    if (slot && slot->tag == Variant::TAG_DICT)
    {
        // 命名空间模块：ns.f(...) 里存的是函数名
        DictT &d = dictOf(*slot);
        auto it = d.find(m);
        if (it != d.end() && it->second.tag == Variant::TAG_FUNC)
        {
            bool found = false;
            res = callFuncByName(std::get<std::string>(it->second.data), args, found);
            if (!found)
                perr("no such func %s\n", m.c_str());
            g_methodCall = false;
            return parsePostfix(res);
        }
        res = applyDictMethod(m, slot, args, ok);
    }
    else if (slot && slot->tag == Variant::TAG_OBJ)
    {
        // 结构体里字段如果是函数（后面留扩展用），也按调用处理
        DictT &f = std::get<ObjT>(slot->data).fields;
        auto it = f.find(m);
        if (it != f.end() && it->second.tag == Variant::TAG_FUNC)
        {
            bool found = false;
            res = callFuncByName(std::get<std::string>(it->second.data), args, found);
            g_methodCall = false;
            return parsePostfix(res);
        }
        // class 上定义的方法（含父类链）
        std::string cls = std::get<ObjT>(slot->data).type;
        std::vector<char> given;
        if (anyNamed)
        {
            // 先按命名实参挑出那个方法，再把实参重排到它的形参顺序上
            std::string owner;
            std::set<std::string> seen;
            const MethodDef *md = findMethodByNamed(cls, m, namedArgs, owner, seen);
            if (md)
            {
                if (!arrangeNamedArgs(owner + "." + m, paramNamesOfMethod(*md), args, namedArgs, given, &argSlots, &namedSlots))
                    return Variant();
            }
        }
        bool found = false;
        Variant r = callMethodOn(cls, m, slot, args, found, &argSlots, anyNamed ? &given : nullptr);
        if (!found)
        {
            perr("%s has no method %s\n", cls.c_str(), m.c_str());
            return Variant(0LL);
        }
        if (root && root != slot) *root = *slot;   // a.m().n()：改过的对象同步回根变量
        g_methodCall = true;         // 语句级 a.m() 不回显返回值
        return parsePostfix(r, root);      // 返回值还能接着 .xxx / [i]
    }
    else if (slot && slot->tag == Variant::TAG_GEN)
    {
        // 生成器：next() 取下一个值（结束给 null），done() 问是否跑完
        std::shared_ptr<GenState> gs = std::get<std::shared_ptr<GenState>>(slot->data);
        ok = true;
        if (!args.empty()) perr(".%s takes no arguments\n", m.c_str());
        else if (m == "next")
        {
            bool hv = genNext(gs);
            res = hv ? gs->value : Variant::makeNull();
        }
        else if (m == "done") res = Variant::makeBool(gs->done);
        else if (m == "reset") { perr("a generator cannot be restarted, call the func again\n"); res = Variant::makeNull(); }
        else { perr("gen has no method %s (only next() and done())\n", m.c_str()); res = Variant(0LL); }
    }
    else if (slot && (slot->tag == Variant::TAG_STR || slot->tag == Variant::TAG_CHR))
        res = applyStrMethod(m, slot, args, ok);
    else
        res = applyArrayMethod(m, slot, args, ok);
    if (root && root != slot) *root = *slot;   // 改过的容器同步回根槽（a.b.push(x) 才改得到字段）
    g_methodCall = true;
    return parsePostfix(res);           // 结果还能继续 .xxx / [i]
}

// ** 幂运算：比 * / 高一级，右结合（2 ** 3 ** 2 = 2 ** 9）
Variant Parser::parsePower()
{
    Variant base = parsePrimary();
    if (current.type == TOK_POW)
    {
        advance();
        Variant exp = parsePower();
        return opPow(base, exp);
    }
    return base;
}

Variant Parser::parseMul()
{
    Variant val = parsePower();
    while (current.type == TOK_STAR || current.type == TOK_SLASH || current.type == TOK_PERCENT)
    {
        TokenType op = current.type;
        advance();
        Variant rhs = parsePower();

        if (op == TOK_STAR)         val = opMul(val, rhs);
        else if (op == TOK_PERCENT)  val = opMod(val, rhs);
        else                        val = opDiv(val, rhs);
    }
    return val;
}

Variant Parser::parseAdd()
{
    Variant val = parseMul();
    while (current.type == TOK_PLUS || current.type == TOK_MINUS)
    {
        TokenType op = current.type;
        advance();
        Variant rhs = parseMul();
        val = (op == TOK_PLUS) ? opAdd(val, rhs) : opSub(val, rhs);
    }
    return val;
}

Variant Parser::parseShift()
{
    Variant val = parseAdd();
    while (current.type == TOK_SHL || current.type == TOK_SHR)
    {
        TokenType op = current.type;
        advance();
        Variant rhs = parseAdd();
        {
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, (op == TOK_SHL) ? "<<" : ">>", ov)) { val = ov; continue; }
        }
        long long n = toInt(rhs);
        if (n < 0)
        {
            if (g_exec) perr("shift count %lld is negative\n", n);
            n = 0;
        }
        if (n > BigInt::MAX_BITS)
        {
            if (g_exec) perr("shift count too large\n");
            n = 0;
        }
        if (op == TOK_SHL)
        {
            if (val.tag == Variant::TAG_INT && n <= 31)
            {
                long long a = std::get<long long>(val.data);
                long long lim = (1LL << (63 - n)) - 1;
                if (a >= -lim - 1 && a <= lim) { val = Variant(a * (1LL << n)); continue; }
            }
            val = Variant::fromBig(BigInt::shlBits(toBig(val), n));
        }
        else
        {
            if (val.tag == Variant::TAG_INT)
            {
                val = Variant(std::get<long long>(val.data) >> std::min<long long>(n, 63));
                continue;
            }
            val = Variant::fromBig(BigInt::shrBits(toBig(val), n));
        }
    }
    return val;
}

Variant Parser::parseCompare()
{
    Variant val = parseShift();
    auto containsIn = [](const Variant &hay, const Variant &needle) -> bool {
        if (hay.tag == Variant::TAG_ARRAY)
        {
            for (auto &x : arrOf(hay))
                if (eqVariant(x, needle)) return true;
            return false;
        }
        if (hay.tag == Variant::TAG_DICT)
        {
            const DictT &dd = dictOf(hay);
            if (needle.tag == Variant::TAG_CHR)
                return dd.count(toCharString(needle)) > 0;
            return dd.count(toStr(needle)) > 0;
        }
        if (hay.tag == Variant::TAG_STR)
        {
            const std::string &hs = std::get<std::string>(hay.data);
            if (needle.tag == Variant::TAG_CHR)
                return hs.find(toCharString(needle)) != std::string::npos;
            return hs.find(toStr(needle)) != std::string::npos;
        }
        return false;
    };
    bool chained = false;      // 已经比较过一次：后面再来比较符就走链式（1<x<5）
    bool allTrue = true;
    Variant prevRhs = val;
    while (current.type == TOK_GT || current.type == TOK_LT ||
           current.type == TOK_GE || current.type == TOK_LE ||
           current.type == TOK_EQEQ || current.type == TOK_NEQ ||
           current.type == TOK_MATCH || current.type == TOK_NMATCH ||
           current.type == TOK_IS || current.type == TOK_IN)
    {
        // s =~ 模式 / s !~ 模式：等价于 reMatch(s, 模式)
        if (current.type == TOK_MATCH || current.type == TOK_NMATCH)
        {
            bool neg = (current.type == TOK_NMATCH);
            advance();
            Variant rhsM = parseShift();
            Variant lhsM = chained ? prevRhs : val;
            std::vector<Variant> ra;
            ra.push_back(lhsM);
            ra.push_back(rhsM);
            bool hit = toInt(callBuiltin("reMatch", ra)) != 0;
            if (neg) hit = !hit;
            allTrue = allTrue && hit;
            prevRhs = lhsM;
            chained = true;
            val = Variant::makeBool(allTrue);
            continue;
        }
        // x in arr / k in dict / sub in str / n in 1..5
        if (current.type == TOK_IN)
        {
            advance();
            Variant rhs = parseShift();
            Variant lhs = chained ? prevRhs : val;
            bool hit = false;
            if (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ)
            {
                // 区间：3 in 1..5 → 1 <= 3 < 5；0..=5 两端都含
                bool incl = (current.type == TOK_DOTDOTEQ);
                advance();
                Variant hi = parseShift();
                double lo = toDouble(rhs), h = toDouble(hi), v = toDouble(lhs);
                hit = (v >= lo && (incl ? v <= h : v < h));
            }
            else hit = containsIn(rhs, lhs);
            allTrue = allTrue && hit;
            prevRhs = lhs;
            chained = true;
            val = Variant::makeBool(allTrue);
            continue;
        }

        // o is B：右边是类名，判断运行时类型（子类算）
        if (current.type == TOK_IS)
        {
            advance();
            std::string target = scanClassPath();       // 支持 geo.Vec / a.b.C
            if (target.empty())
            {
                if (current.type != TOK_IDENT)
                {
                    if (g_exec) perr("need a class name after 'is'\n");
                    val = Variant(0LL);
                    continue;
                }
                target = current.strVal;               // 不认识的类名：照样收下，isA 会返回 false
                advance();
            }
            if (!target.empty() && current.type == TOK_LT) target += eatTypeArgsSuffix();   // x is Box<int>
            Variant lhs = chained ? prevRhs : val;
            bool hit = (lhs.tag == Variant::TAG_OBJ) && isA(std::get<ObjT>(lhs.data).type, target);
            allTrue = allTrue && hit;
            prevRhs = lhs;
            chained = true;
            val = Variant::makeBool(allTrue);
            continue;
        }
        TokenType op = current.type;
        advance();
        Variant rhs = parseShift();
        if (chained) val = prevRhs;      // 链式：拿上一段右操作数当左操作数
        prevRhs = rhs;

        bool res = false;
        // 用户 operator 定义优先：定义了就用它，没定义照旧走内置比较
        bool opHandled = false;
        if (g_exec)
        {
            std::string opName;
            switch (op)
            {
                case TOK_EQEQ: opName = "=="; break;
                case TOK_NEQ:  opName = "!="; break;
                case TOK_LT:   opName = "<";  break;
                case TOK_GT:   opName = ">";  break;
                case TOK_LE:   opName = "<="; break;
                case TOK_GE:   opName = ">="; break;
                default: break;
            }
            if (!opName.empty())
            {
                std::vector<Variant> oa{val, rhs};
                Variant ov;
                if (tryUserOp(opName, oa, ov)) { res = (toInt(ov) != 0); opHandled = true; }
            }
        }
        if (opHandled)
        {
        }
        else
        // 指针：只支持 == / !=，比「指向谁」；和 null 比就是比空不空
        if (val.tag == Variant::TAG_PTR || rhs.tag == Variant::TAG_PTR)
        {
            if (op == TOK_EQEQ) res = eqVariant(val, rhs);
            else if (op == TOK_NEQ) res = !eqVariant(val, rhs);
            else
            {
                if (g_exec) perr("pointer only supports == / !=\n");
                res = false;
            }
        }
        else if (val.tag == Variant::TAG_NULL || rhs.tag == Variant::TAG_NULL)
        {
            // null 只和 null 相等；比大小属于没定义，直接报错
            bool an = (val.tag == Variant::TAG_NULL);
            bool bn = (rhs.tag == Variant::TAG_NULL);
            if (op == TOK_EQEQ) res = (an && bn);
            else if (op == TOK_NEQ) res = !(an && bn);
            else
            {
                if (g_exec) perr("null only supports == / !=\n");
                res = false;
            }
        }
        else if (val.tag == Variant::TAG_OBJ || rhs.tag == Variant::TAG_OBJ)
        {
            // 结构体 / 类：== / != 按类型名和字段内容比；< > <= >= 走运算符重载
            if (op == TOK_EQEQ) res = eqVariant(val, rhs);
            else if (op == TOK_NEQ) res = !eqVariant(val, rhs);
            else
            {
                std::string opName = (op == TOK_GT) ? ">" : (op == TOK_LT) ? "<" :
                                     (op == TOK_GE) ? ">=" : (op == TOK_LE) ? "<=" : "";
                Variant ov(0LL);
                if (!opName.empty() && tryOpOverload(val, rhs, opName.c_str(), ov))
                    res = (toInt(ov) != 0);
                else
                {
                    if (g_exec) perr("objects only support == / != / < / > / <= / >=\n");
                    res = false;
                }
            }
        }
        else if ((val.tag == Variant::TAG_STR || val.tag == Variant::TAG_CHR) &&
                 (rhs.tag == Variant::TAG_STR || rhs.tag == Variant::TAG_CHR) &&
                 (val.tag == Variant::TAG_STR || rhs.tag == Variant::TAG_STR))
        {
            // 一边是 str 就当文本比：chr 与 str 直接比（s[0] == "a"）也走得通
            std::string a = val.tag == Variant::TAG_STR ? std::get<std::string>(val.data) : toCharString(val);
            std::string b = rhs.tag == Variant::TAG_STR ? std::get<std::string>(rhs.data) : toCharString(rhs);
            switch (op)
            {
                case TOK_GT:   res = a > b; break;
                case TOK_LT:   res = a < b; break;
                case TOK_GE:   res = a >= b; break;
                case TOK_LE:   res = a <= b; break;
                case TOK_EQEQ: res = (a == b); break;
                case TOK_NEQ:  res = (a != b); break;
                default: break;
            }
        }
        else if (anyFloat(val, rhs))
        {
            double a = toDouble(val);
            double b = toDouble(rhs);
            // 浮点比较带相对容差：0.1+0.2 == 0.3 算相等
            double eps = 1e-9 * std::max(1.0, std::max(std::fabs(a), std::fabs(b)));
            switch (op)
            {
                case TOK_GT:   res = a > b; break;
                case TOK_LT:   res = a < b; break;
                case TOK_GE:   res = a >= b || std::fabs(a - b) <= eps; break;
                case TOK_LE:   res = a <= b || std::fabs(a - b) <= eps; break;
                case TOK_EQEQ: res = std::fabs(a - b) <= eps; break;
                case TOK_NEQ:  res = std::fabs(a - b) > eps; break;
                default: break;
            }
        }
        else if (val.tag == Variant::TAG_BIG || rhs.tag == Variant::TAG_BIG)
        {
            int c = BigInt::cmp(toBig(val), toBig(rhs));
            switch (op)
            {
                case TOK_GT:   res = c > 0; break;
                case TOK_LT:   res = c < 0; break;
                case TOK_GE:   res = c >= 0; break;
                case TOK_LE:   res = c <= 0; break;
                case TOK_EQEQ: res = (c == 0); break;
                case TOK_NEQ:  res = (c != 0); break;
                default: break;
            }
        }
        else
        {
            long long a = toInt(val);
            long long b = toInt(rhs);
            switch (op)
            {
                case TOK_GT:   res = a > b; break;
                case TOK_LT:   res = a < b; break;
                case TOK_GE:   res = a >= b; break;
                case TOK_LE:   res = a <= b; break;
                case TOK_EQEQ: res = (a == b); break;
                case TOK_NEQ:  res = (a != b); break;
                default: break;
            }
        }
        allTrue = allTrue && res;
        chained = true;
        val = Variant::makeBool(allTrue);
    }
    if (chained) val = Variant::makeBool(allTrue);
    return val;
}

Variant Parser::parseBitAnd()
{
    Variant val = parseCompare();
    while (current.type == TOK_BITAND)
    {
        advance();
        Variant rhs = parseCompare();
        {
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, "&", ov)) { val = ov; continue; }
        }
        if (val.tag == Variant::TAG_BIG || rhs.tag == Variant::TAG_BIG)
            val = Variant::fromBig(BigInt::bitOp(toBig(val), toBig(rhs), '&'));
        else
            val = Variant(toInt(val) & toInt(rhs));
    }
    return val;
}

Variant Parser::parseBitXor()
{
    Variant val = parseBitAnd();
    while (current.type == TOK_XOR)
    {
        advance();
        Variant rhs = parseBitAnd();
        {
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, "^", ov)) { val = ov; continue; }
        }
        if (val.tag == Variant::TAG_BIG || rhs.tag == Variant::TAG_BIG)
            val = Variant::fromBig(BigInt::bitOp(toBig(val), toBig(rhs), '^'));
        else
            val = Variant(toInt(val) ^ toInt(rhs));
    }
    return val;
}

Variant Parser::parseBitOr()
{
    Variant val = parseBitXor();
    while (current.type == TOK_BITOR)
    {
        advance();
        Variant rhs = parseBitXor();
        {
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, "|", ov)) { val = ov; continue; }
        }
        if (val.tag == Variant::TAG_BIG || rhs.tag == Variant::TAG_BIG)
            val = Variant::fromBig(BigInt::bitOp(toBig(val), toBig(rhs), '|'));
        else
            val = Variant(toInt(val) | toInt(rhs));
    }
    return val;
}

Variant Parser::parseLogicAnd()
{
    Variant val = parseBitOr();
    while (current.type == TOK_AND)
    {
        advance();
        bool left = isTruthy(val);
        bool savedExec = g_exec;
        if (!left) g_exec = false;   // 短路：右边照样解析吃干净，但不做赋值/打印/自增
        Variant rhs = parseBitOr();
        g_exec = savedExec;
        val = Variant::makeBool(left && isTruthy(rhs));
    }
    return val;
}

Variant Parser::parseLogicOr()
{
    Variant val = parseLogicAnd();
    while (current.type == TOK_OR)
    {
        advance();
        bool left = isTruthy(val);
        bool savedExec = g_exec;
        if (left) g_exec = false;    // 短路：右边只解析不执行
        Variant rhs = parseLogicAnd();
        g_exec = savedExec;
        val = Variant::makeBool(left || isTruthy(rhs));
    }
    return val;
}

Variant Parser::parseTernary()
{
    Variant cond = parseLogicOr();
    if (current.type != TOK_QUESTION) return cond;

    advance();
    bool outer = g_exec;
    // a ?: b：? 后面紧跟 :，null 才走右边（Elvis）
    if (current.type == TOK_COLON)
    {
        advance();
        bool isNull = (cond.tag == Variant::TAG_NULL);
        g_exec = outer && isNull;
        Variant bElvis = parseTernary();
        g_exec = outer;
        return isNull ? bElvis : cond;
    }
    bool takeTrue = isTruthy(cond);

    g_exec = outer && takeTrue;      // 只有选中的那支会执行（副作用/报错都跟着走）
    Variant a = parseExpr();
    g_exec = outer;

    if (current.type != TOK_COLON)
    {
        perr("need ':' in ?: expression\n");
        return a;
    }
    advance();

    g_exec = outer && !takeTrue;
    Variant b = parseTernary();      // 右结合：a ? b : c ? d : e 等价于 a ? b : (c ? d : e)
    g_exec = outer;

    return takeTrue ? a : b;
}

// a ?? b ?? c：优先级最低，右结合
Variant Parser::parseCoalesce()
{
    Variant val = parseTernary();
    // 定义了 operator?? 就完全交给用户：两边都求值（不再短路），重载没接住才退回内置语义
    if (current.type == TOK_NULLCOALESCE && g_exec && hasUserOp("??"))
    {
        while (current.type == TOK_NULLCOALESCE)
        {
            advance();
            Variant rhs = parseCoalesce();
            Variant ov(0LL);
            if (tryOpOverload(val, rhs, "??", ov)) { val = ov; continue; }
            bool isnull = (val.tag == Variant::TAG_NULL) ||
                          (val.tag == Variant::TAG_PTR && std::get<PtrT>(val.data).isNull);
            if (isnull) val = rhs;
        }
        return val;
    }
    while (current.type == TOK_NULLCOALESCE)
    {
        advance();
        bool outer = g_exec;
        bool isNull = (val.tag == Variant::TAG_NULL) ||
                      (val.tag == Variant::TAG_PTR && std::get<PtrT>(val.data).isNull);
        // 左边已经非 null，右边只解析不执行（副作用不跟着走）
        g_exec = outer && isNull;
        Variant rhs = parseCoalesce();
        g_exec = outer;
        if (isNull) val = rhs;
    }
    return val;
}

Variant Parser::parseExpr(bool allowRange)
{
    Variant v = parseCoalesce();
    // 用户自定义运算符：优先级最低、左结合（a %% b %% c 按 (a %% b) %% c 算）
    while (current.type == TOK_USEROP)
    {
        std::string sym = current.strVal;
        advance();
        Variant r = parseCoalesce();
        if (!g_exec) continue;
        std::vector<Variant> args{v, r};
        Variant out;
        if (tryUserOp(sym, args, out)) v = out;
        else
        {
            perr("no operator %s matches these operands\n", sym.c_str());
            v = Variant::makeNullPtr();
        }
    }
    // 管道：x |> f |> g(a) 相当于 g(f(x), a)
    while (current.type == TOK_PIPE)
    {
        advance();
        if (current.type != TOK_IDENT)
        {
            perr("|> needs a function name on the right\n");
            break;
        }
        std::string pnm = current.strVal;
        advance();
        std::vector<Variant> pargs;
        pargs.push_back(v);
        if (current.type == TOK_LPAREN)
        {
            advance();
            if (current.type != TOK_RPAREN)
            {
                pushArg(pargs);
                while (current.type == TOK_COMMA)
                {
                    advance();
                    if (current.type == TOK_RPAREN) break;
                    pushArg(pargs);
                }
            }
            if (current.type == TOK_RPAREN) advance();
            else perr("|> call missing )\n");
        }
        if (!g_exec) { v = Variant(0LL); continue; }
        bool pfound = false;
        Variant pr = callFuncByName(pnm, pargs, pfound);
        if (!pfound)
        {
            Variant *pfs = findVarRef(pnm);
            if (pfs && pfs->tag == Variant::TAG_FUNC) pr = invokeFuncValueArgs(*pfs, pargs, pfound);
        }
        if (!pfound)
        {
            perr("%s is not a function (|>)\n", pnm.c_str());
            v = Variant::makeNull();
            continue;
        }
        v = pr;
    }
    // 区间当值：a..b（右开）/ a..=b（右闭）；可带步长 a..b:2 / a..b step 2
    // 区间在这里当场展开成数组，凡是能收数组的地方都能用（print / 赋值 / 实参 / for in）
    while (allowRange && (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ))
    {
        bool inclR = (current.type == TOK_DOTDOTEQ);
        advance();
        Variant hiR = parseCoalesce();
        long long stepR = 0;
        bool hasStepR = false;
        if (current.type == TOK_IDENT && current.strVal == "step")
        {
            advance();
            hasStepR = true;
            stepR = (long long)toInt(parseCoalesce());
        }
        else if (current.type == TOK_COLON)
        {
            // 冒号步长只认「: 数字」，否则把 : 留给调用方（for 体 / case 标签）
            Lexer::Snap snR = lex.snapshot();
            Token tokR = current;
            markRecord();
            advance();
            if (current.type == TOK_NUMBER || current.type == TOK_MINUS)
            {
                hasStepR = true;
                stepR = (long long)toInt(parseCoalesce());
                if (!recStack.empty()) recStack.pop_back();   // 提交：保留已录制的 token，只丢掉回滚点
            }
            else
            {
                lex.restore(snR);
                current = tokR;
                rollbackRecord();
            }
        }
        if (!g_exec) { v = Variant(ArrayT()); continue; }
        long long sR = (long long)toInt(v);
        long long eR = (long long)toInt(hiR);
        long long stp = (hasStepR && stepR != 0) ? stepR : ((sR <= eR) ? 1 : -1);
        if (stp == 0) stp = 1;
        if (inclR) eR += (stp > 0 ? 1 : -1);
        long long span = (stp > 0) ? (eR - sR) : (sR - eR);
        long long nR = (span <= 0) ? 0 : ((span + (stp > 0 ? stp : -stp) - 1) / (stp > 0 ? stp : -stp));
        if (nR > 2000000)
        {
            perr("range too large (%lld)\n", nR);
            nR = 0;
        }
        ArrayT seqR;
        seqR.reserve((size_t)nR);
        for (long long kR = 0; kR < nR; ++kR) seqR.push_back(Variant(sR + kR * stp));
        v = Variant(seqR);
    }
    return v;
}

// 尝试按「赋值」解析：
//   a = ... / a[0] = ... / a += b / a -= b / a *= b / a /= b / a %= b / a++（只支持后缀）
// 不是赋值返回 false，调用方回滚词法位置
// a, b = 1, 2 / a, b = b, a：多重赋值（先算完右边再统一写）
bool Parser::tryMultiAssign()
{
    // 探测：IDENT (, IDENT)+ '='
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        int cnt = 0;
        bool ok = false;
        while (current.type == TOK_IDENT)
        {
            cnt++;
            advance();
            if (current.type == TOK_COMMA) { advance(); continue; }
            break;
        }
        ok = (cnt >= 2 && current.type == TOK_EQ);
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        if (!ok) return false;
    }

    std::vector<std::string> names;
    while (current.type == TOK_IDENT)
    {
        names.push_back(current.strVal);
        advance();
        if (current.type == TOK_COMMA) { advance(); continue; }
        break;
    }
    advance();   // 吃掉 =

    std::vector<Variant> vals;
    vals.push_back(parseExpr());
    while (current.type == TOK_COMMA)
    {
        advance();
        vals.push_back(parseExpr());
    }
    if (!g_exec) return true;

    // 右边只有一个数组、左边多个名字 → 按位置解构：x, y = pair()
    std::vector<Variant> finalVals;
    if (names.size() > 1 && vals.size() == 1 && vals[0].tag == Variant::TAG_ARRAY)
    {
        ArrayT &da = arrOf(vals[0]);
        if (da.size() < names.size())
        {
            perr("multi-assign needs %d values, got %d\n", (int)names.size(), (int)da.size());
            g_voidCall = true;
            return true;
        }
        for (size_t k = 0; k < names.size(); k++) finalVals.push_back(da[k]);
    }
    else
    {
        if (vals.size() > names.size())
        {
            perr("multi-assign has %d names but %d values\n", (int)names.size(), (int)vals.size());
            g_voidCall = true;
            return true;
        }
        finalVals = vals;   // 值给少了就只赋前几个，剩下的保持原值（不清零）
    }

    for (size_t i = 0; i < finalVals.size() && i < names.size(); i++)
    {
        Variant v = finalVals[i];
        Variant *slot = getVar(names[i]);
        if (!slot) continue;
        Var *entry = findVarEntry(names[i]);
        if (entry && entry->isConst)
        {
            perr("%s is const\n", names[i].c_str());
            continue;
        }
        *slot = (slot->tag == Variant::TAG_CHR) ? makeChr(v) : v;
    }
    g_voidCall = true;
    return true;
}

bool Parser::tryAssign()
{
    std::string name = current.strVal;
    advance();

    std::vector<Variant> path;
    std::vector<std::vector<Variant>> lvl;   // 每一级的参数组：多参下标 m["a", 0] 就是 2 个
    std::vector<bool> safeLvl;               // 这一级用的是 ?. / ?[
    bool anySafe = false;
    while (current.type == TOK_LBRACK || current.type == TOK_DOT || current.type == TOK_SAFEDOT)
    {
        if (current.type == TOK_DOT || current.type == TOK_SAFEDOT)
        {
            bool isSafe = (current.type == TOK_SAFEDOT);
            if (isSafe) anySafe = true;
            // p.x = 5 / p?.x = 5：字段/键当成一级下标
            advance();
            if (current.type != TOK_IDENT)
            {
                perr("need a field name after '.'\n");
                return true;
            }
            path.push_back(Variant(current.strVal));
            lvl.push_back({Variant(current.strVal)});
            safeLvl.push_back(isSafe);
            advance();
            continue;
        }
        advance();
        if (current.type == TOK_COLON)
        {
            perr("cannot assign to a slice\n");
            return true;
        }
        Variant idxV = parseExpr();
        std::vector<Variant> grp{idxV};
        while (current.type == TOK_COMMA)
        {
            advance();
            grp.push_back(parseExpr());
        }
        if (current.type != TOK_RBRACK)
        {
            perr("missing ]\n");
            return true;
        }
        advance();
        if (grp.size() == 1) path.push_back(idxV);
        else path.push_back(Variant::makeNull());   // 多参级：单值没意义，真正用的是 lvl 里那组参数
        lvl.push_back(std::move(grp));
        safeLvl.push_back(false);
    }

    TokenType op = current.type;
    bool isInc = (op == TOK_PLUSPLUS || op == TOK_MINUSMINUS);
    bool plus = (op == TOK_PLUSPLUS);
    bool isCompound = (op == TOK_PLUS_EQ || op == TOK_MINUS_EQ || op == TOK_STAR_EQ ||
                       op == TOK_SLASH_EQ || op == TOK_PERCENT_EQ || op == TOK_NCASSIGN ||
                       op == TOK_SHL_EQ || op == TOK_SHR_EQ || op == TOK_BITAND_EQ ||
                       op == TOK_BITOR_EQ || op == TOK_XOR_EQ);
    if (op != TOK_EQ && !isCompound && !isInc)
        return false;

    // m.Point.made = 8：模块别名前缀先折成真类名，后面按「类名.静态字段」处理
    if (!g_modClasses.empty() && path.size() >= 2 && g_modClasses.count(name))
    {
        const StructDef *sd0 = findStruct(name + "." + toStr(path[0]));
        if (sd0 && g_statics.find(sd0->name + "." + toStr(path[1])) != g_statics.end())
        {
            name = sd0->name;
            path.erase(path.begin());
            lvl.erase(lvl.begin());
        }
    }

    advance();   // 吃掉运算符

    Variant rhs(0LL);
    if (!isInc) rhs = parseExpr();   // a++ 不带右操作数

    // 类名.静态字段 = x / Counter.count++
    if (findStruct(name) && path.size() == 1)
    {
        std::string key = name + "." + toStr(path[0]);
        auto it = g_statics.find(key);
        if (it != g_statics.end())
        {
            Variant cur = it->second;
            if (isInc)
                it->second = plus ? opAdd(cur, Variant(1LL)) : opSub(cur, Variant(1LL));
            else if (isCompound)
            {
                if (op == TOK_PLUS_EQ)         it->second = opAdd(cur, rhs);
                else if (op == TOK_MINUS_EQ)   it->second = opSub(cur, rhs);
                else if (op == TOK_STAR_EQ)    it->second = opMul(cur, rhs);
                else if (op == TOK_SLASH_EQ)   it->second = opDiv(cur, rhs);
                else if (op == TOK_NCASSIGN)   it->second = (cur.tag == Variant::TAG_NULL) ? rhs : cur;
                else if (op == TOK_SHL_EQ)     it->second = shiftCalc(cur, toInt(rhs), true);
                else if (op == TOK_SHR_EQ)     it->second = shiftCalc(cur, toInt(rhs), false);
                else if (op == TOK_BITAND_EQ)  it->second = bitCalc(cur, rhs, '&');
                else if (op == TOK_BITOR_EQ)   it->second = bitCalc(cur, rhs, '|');
                else if (op == TOK_XOR_EQ)     it->second = bitCalc(cur, rhs, '^');
                else                           it->second = opMod(cur, rhs);
            }
            else it->second = rhs;
            g_voidCall = true;
            return true;
        }
    }

    // 定位左值：前面几级必须是数组，最后一级可以是数组元素或字符串里的字符
    Variant *slot = getVar(name);
    if (!slot) return true;

    std::vector<Variant> keepAlive;   // 中间层 operator[] 返回的 ptr：留着，别让 holder 提前释放
    if (!path.empty() && safeLvl[0] && slot->tag == Variant::TAG_NULL)
    {
        g_voidCall = true;   // x?.v = 5 里 x 是 null：整条赋值跳过
        return true;
    }
    for (int k = 0; k + 1 < (int)path.size(); k++)
    {
        if (k < (int)safeLvl.size() && safeLvl[k] && slot->tag == Variant::TAG_NULL)
        {
            g_voidCall = true;   // x?.v = 5 里 x 是 null：整条赋值跳过
            return true;
        }
        if (lvl[k].size() != 1)
        {
            if (g_exec) perr("%s: multi-arg subscript can only be the last level\n", name.c_str());
            return true;
        }
        Variant *nx = elemRef(slot, path[k], false);
        if (!nx && g_exec)
        {
            // 这一级不是数组/字典/字段，但对象自己定义了 func [] → 用读版本钻进去
            std::vector<Variant> ra{path[k]};
            Variant r;
            if (trySubscriptCall("[]", *slot, ra, r))
            {
                if (r.tag == Variant::TAG_PTR)
                {
                    keepAlive.push_back(r);
                    nx = ptrSlot(std::get<PtrT>(keepAlive.back().data), false);
                }
                else
                {
                    perr("%s: chained write needs the read form of operator[] to return ptr\n", name.c_str());
                    return true;
                }
            }
        }
        if (!nx)
        {
            if (g_exec) perr("%s: no element for index %s\n", name.c_str(), toStr(path[k]).c_str());
            return true;
        }
        slot = nx;
    }

    // 算出要写进去的值
    bool objNoField = false;
    if (!path.empty() && slot->tag == Variant::TAG_OBJ)
    {
        if (lvl.back().size() != 1) objNoField = true;
        else objNoField = (std::get<ObjT>(slot->data).fields.find(toStr(path.back())) ==
                           std::get<ObjT>(slot->data).fields.end());
    }
    Variant cur(0LL);
    Variant curPtr;               // operator[] 返回 ptr 时留着，写回直接写指针目标
    bool gotCur = false;
    // v[0] += 1：先问一遍读取重载，别拿内建元素的值
    if (!path.empty() && g_exec)
    {
        std::vector<Variant> ra = lvl.back();
        Variant r;
        if (trySubscriptCall("[]", *slot, ra, r))
        {
            gotCur = true;
            if (r.tag == Variant::TAG_PTR) { curPtr = r; cur = ptrRead(r, false); }
            else cur = r;
        }
    }
    if (!gotCur) cur = path.empty() ? *slot
                    : (lvl.back().size() == 1 ? elemCopyKey(slot, path.back(), name, true) : Variant(0LL));
    // o.y++ / o.y += 1：字段不存在但有 getter 就先取 getter 的值
    if (objNoField && g_exec)
    {
        std::string ocls = std::get<ObjT>(slot->data).type;
        std::string fn = toStr(path.back());
        std::string own;
        std::vector<Variant> noArgs0;
        const MethodDef *pm = findMethodOverload(ocls, fn, noArgs0, &own);
        if (pm && pm->isGetter)
        {
            std::vector<Variant> noArgs;
            bool okm = false;
            cur = callMethodOn(ocls, fn, slot, noArgs, okm);
            g_methodCall = true;
        }
    }
    Variant newVal(0LL);
    if (isInc)                        newVal = plus ? opAdd(cur, Variant(1LL)) : opSub(cur, Variant(1LL));
    else if (op == TOK_EQ)            newVal = rhs;
    else if (op == TOK_PLUS_EQ)       newVal = opAdd(cur, rhs);
    else if (op == TOK_MINUS_EQ)      newVal = opSub(cur, rhs);
    else if (op == TOK_STAR_EQ)       newVal = opMul(cur, rhs);
    else if (op == TOK_SLASH_EQ)      newVal = opDiv(cur, rhs);
    else if (op == TOK_NCASSIGN)      newVal = (cur.tag == Variant::TAG_NULL) ? rhs : cur;
    else if (op == TOK_SHL_EQ)        newVal = shiftCalc(cur, toInt(rhs), true);
    else if (op == TOK_SHR_EQ)        newVal = shiftCalc(cur, toInt(rhs), false);
    else if (op == TOK_BITAND_EQ)     newVal = bitCalc(cur, rhs, '&');
    else if (op == TOK_BITOR_EQ)      newVal = bitCalc(cur, rhs, '|');
    else if (op == TOK_XOR_EQ)        newVal = bitCalc(cur, rhs, '^');
    else                              newVal = opMod(cur, rhs);

    if (!g_exec) return true;   // 只解析不执行

    if (path.empty())
    {
        Var *entry = findVarEntry(name);
        if (entry && entry->isConst)
        {
            perr("%s is const\n", name.c_str());
            return true;
        }
        *slot = (slot->tag == Variant::TAG_CHR) ? makeChr(newVal) : newVal;
        return true;
    }
    // func [](idx, v) / operator[](_ a, idx, v)：自定义下标写回（参数多一个就是写）
    // 放在字段/setter 之前：v[0] = x 里 obj 本来就没有名为 "0" 的字段
    if (g_exec)
    {
        std::vector<Variant> sa = lvl.back();
        sa.push_back(newVal);
        Variant sink;
        if (trySubscriptCall("[]", *slot, sa, sink))
        {
            g_voidCall = true;
            return true;
        }
    }
    // 读版本返回 ptr：它就是个可写槽，直接写指针目标
    if (g_exec && curPtr.tag == Variant::TAG_PTR)
    {
        if (ptrWrite(curPtr, newVal, true))
        {
            g_voidCall = true;
            return true;
        }
    }
    // func set y(v)：字段不存在但有 setter → 调到 setter，不建字段
    if (objNoField)
    {
        std::string ocls = std::get<ObjT>(slot->data).type;
        std::string fn = toStr(path.back());
        if (!fn.empty() && fn[0] != '@')
        {
            std::string own;
            std::vector<Variant> probe{newVal};
            const MethodDef *pm = findMethodOverload(ocls, fn, probe, &own);
            if (pm && pm->isSetter && pm->params.size() == 1)
            {
                std::vector<Variant> a{newVal};
                bool okm = false;
                callMethodOn(ocls, fn, slot, a, okm);
                g_voidCall = true;
                return true;
            }
        }
    }
    // 类只有读版本：写回是做不到的，别静默丢掉
    if (g_exec && objNoField && slot->tag == Variant::TAG_OBJ)
    {
        std::string ocls = std::get<ObjT>(slot->data).type;
        std::string own0;
        std::vector<Variant> probeR{path.back()};
        if (findMethodOverload(ocls, "[]", probeR, &own0))
        {
            perr("%s: operator[] has no write form, add func [](idx, value)\n", ocls.c_str());
            return true;
        }
    }
    if (lvl.back().size() != 1)
    {
        if (g_exec) perr("%s: multi-arg subscript has no operator[] write form\n", name.c_str());
        return true;
    }
    if (!elemWriteKey(slot, path.back(), newVal))
    {
        if (g_exec) perr("%s: cannot write index %s\n", name.c_str(), toStr(path.back()).c_str());
    }
    return true;
}

// *p = v / *p += v / *p++ ：通过指针改值（当前 token 是 '*'）
bool Parser::tryDerefAssign()
{
    advance();   // 吃掉 '*'
    if (current.type != TOK_IDENT) return false;
    std::string nm = current.strVal;
    advance();

    TokenType op = current.type;
    bool isInc = (op == TOK_PLUSPLUS || op == TOK_MINUSMINUS);
    bool plus = (op == TOK_PLUSPLUS);
    bool isCompound = (op == TOK_PLUS_EQ || op == TOK_MINUS_EQ || op == TOK_STAR_EQ ||
                       op == TOK_SLASH_EQ || op == TOK_PERCENT_EQ || op == TOK_NCASSIGN ||
                       op == TOK_SHL_EQ || op == TOK_SHR_EQ || op == TOK_BITAND_EQ ||
                       op == TOK_BITOR_EQ || op == TOK_XOR_EQ);
    if (op != TOK_EQ && !isCompound && !isInc) return false;

    advance();   // 吃掉运算符

    Variant rhs(0LL);
    if (!isInc) rhs = parseExpr();
    if (!g_exec) return true;   // 只解析不执行的分支

    Variant *pslot = findVarRef(nm);
    if (!pslot)
    {
        perr("undefined var %s\n", nm.c_str());
        return true;
    }
    Variant pv = *pslot;
    if (pv.tag != Variant::TAG_PTR)
    {
        perr("*%s: not a pointer\n", nm.c_str());
        return true;
    }

    Variant cur = ptrRead(pv, true);
    Variant newVal(0LL);
    if (isInc)                        newVal = plus ? opAdd(cur, Variant(1LL)) : opSub(cur, Variant(1LL));
    else if (op == TOK_EQ)            newVal = rhs;
    else if (op == TOK_PLUS_EQ)       newVal = opAdd(cur, rhs);
    else if (op == TOK_MINUS_EQ)      newVal = opSub(cur, rhs);
    else if (op == TOK_STAR_EQ)       newVal = opMul(cur, rhs);
    else if (op == TOK_SLASH_EQ)      newVal = opDiv(cur, rhs);
    else if (op == TOK_NCASSIGN)      newVal = (cur.tag == Variant::TAG_NULL) ? rhs : cur;
    else if (op == TOK_SHL_EQ)        newVal = shiftCalc(cur, toInt(rhs), true);
    else if (op == TOK_SHR_EQ)        newVal = shiftCalc(cur, toInt(rhs), false);
    else if (op == TOK_BITAND_EQ)     newVal = bitCalc(cur, rhs, '&');
    else if (op == TOK_BITOR_EQ)      newVal = bitCalc(cur, rhs, '|');
    else if (op == TOK_XOR_EQ)        newVal = bitCalc(cur, rhs, '^');
    else                              newVal = opMod(cur, rhs);

    ptrWrite(pv, newVal, true);
    return true;
}

void Parser::skipSeparators()
{
    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        advance();
}

void Parser::skipNewlines()
{
    while (current.type == TOK_NEWLINE)
        advance();
}

// ':' 后面的语句块：缩进块 或 同行单条语句
void Parser::parseSuite(bool exec)
{
    bool outer = g_exec;

    if (current.type == TOK_NEWLINE)
    {
        advance();
        if (current.type != TOK_INDENT)
        {
            int nc = g_lineIndent;
            if (nc <= g_colonIndent)
                perr("expected an indented block after ':' (next line indent %d, same as or shallower than %d; Tab counts as 4 spaces)\n", nc, g_colonIndent);
            else
                perr("expected an indented block after ':'\n");
            return;
        }
        advance();

        g_exec = outer && exec;
        while (current.type != TOK_EOF && current.type != TOK_DEDENT)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
            {
                advance();
                continue;
            }
            // break/continue 之后剩下的语句只解析、不执行
            g_exec = outer && exec && g_flow == FLOW_NORMAL;
            parseStmt();
        }
        if (current.type == TOK_DEDENT) advance();
        g_exec = outer;
        return;
    }

    // 同行单条语句：if cond: stmt
    g_exec = outer && exec;
    parseStmt();
    g_exec = outer;
    // 行尾的 NEWLINE 故意不吃，留给外层（parseProgram / elif 链）去跳
}

// '{' 后面的语句块（C 风格）
void Parser::parseBraceSuite(bool exec)
{
    advance();   // 吃掉 '{'
    parseBraceBody(exec);
}

// 已经吃掉 '{'，这里跑到配对的 '}'（含吃掉 '}'）
void Parser::parseBraceBody(bool exec, bool newScope)
{
    bool outer = g_exec;

    if (newScope)
    {
        frames.push_back({});        // {} 块自己一层作用域：块里新声明的变量出块就没了
        frameLevel.push_back(true);
    }

    g_exec = outer && exec;
    while (current.type != TOK_EOF && current.type != TOK_RBRACE)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        {
            advance();
            continue;
        }
        // break/continue 之后剩下的语句只解析、不执行
        g_exec = outer && exec && g_flow == FLOW_NORMAL;
        parseStmt();
    }
    if (current.type == TOK_RBRACE) advance();
    if (newScope)
    {
        frames.pop_back();
        frameLevel.pop_back();
    }
    g_exec = outer;
}

// 循环后面的可选 else：while cond { ... } else { ... }
// 有的话把块体 token 录进 elseToks（只解析不执行），返回 true
bool Parser::parseLoopElse(std::vector<Token> &elseToks)
{
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
    if (current.type != TOK_ELSE)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;
    }
    advance();   // 吃掉 else

    // 先把块的开头（':' / '{'）吃掉，再开始录 —— 否则分隔符会被录进块体
    int mode;   // 0 = ':'，1 = '{'，2 = 直接换行进缩进块
    if (current.type == TOK_COLON) { advance(); mode = 0; }
    else if (current.type == TOK_LBRACE) { advance(); mode = 1; }
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT) mode = 2;
    else
    {
        perr("need ':' or '{' after loop else\n");
        return true;
    }

    bool savedRec = lex.recording;
    bool savedExec = g_exec;
    lex.recFrames.push_back(&elseToks);
    lex.recording = true;
    g_exec = false;              // 先只录不跑，循环结束后再决定要不要执行

    if (mode == 1)
    {
        parseBraceBody(false);
    }
    else if (mode == 0)
    {
        parseSuite(false);
    }
    else
    {
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        if (current.type == TOK_INDENT) advance();
        while (current.type != TOK_EOF && current.type != TOK_DEDENT)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
            parseStmt();
        }
        if (current.type == TOK_DEDENT) advance();
    }

    g_exec = savedExec;
    lex.recording = savedRec;
    lex.recFrames.pop_back();
    return true;
}

// 把录好的一段 token 当成语句块重放执行（while 第 2 轮往后用）
// 抽成自由函数，生成器 fiber 里也要用（那里没有 Parser 实例）
void execTokenBlockFree(const std::vector<Token> &toks)
{
    Lexer sub("");
    sub.replayMode = true;
    sub.replaySrc = &toks;
    Parser p(sub);
    while (p.current.type == TOK_NEWLINE || p.current.type == TOK_SEMI || p.current.type == TOK_INDENT)
        p.advance();

    bool savedExec = g_exec;
    while (p.current.type != TOK_EOF && p.current.type != TOK_DEDENT &&
           p.current.type != TOK_RBRACE)
    {
        if (p.current.type == TOK_NEWLINE || p.current.type == TOK_SEMI)
        {
            p.advance();
            continue;
        }
        g_exec = savedExec && g_flow == FLOW_NORMAL;
        size_t before = p.lex.replayIdx;
        p.parseStmt();
        if (p.lex.replayIdx == before) break;   // 解析卡住不前进，直接收手，别死循环
    }
    g_exec = savedExec;
    if (p.current.type == TOK_RBRACE) p.advance();
}

// ---------------------------------------------------------------
// 循环体「一条简单语句」的预编译执行
//   慢路径每轮把 body 的 token 重新走一遍 词法→语法→求值，一条
//   `s = s + i % 7` 就是 4.5µs。这里在进循环前把这种语句编译成
//   一串后缀（RPN」）操作，之后每轮只做「读变量 → opAdd/opMul → 写回」。
//   只认三类形态，认不出或多于一条语句就整块退回原路径：
//     1) IDENT = 由 IDENT / 数字 用 + - * / % 连起来的表达式
//     2) IDENT.push(由数字 / IDENT 组成的单值表达式)
//   判定「能不能直接写回」也严格：新值与目标原值的类型必须一致且都是
//   普通 int/float，否则当轮退回慢路径（慢路径会做声明类型检查）。
// ---------------------------------------------------------------
struct FastPlanOp
{
    int kind = 0;          // 0=读变量 1=常量 2=运算符
    std::string name;      // kind 0
    Variant cst;           // kind 1
    TokenType op = TOK_PLUS;   // kind 2
};

struct FastBodyPlan
{
    bool ok = false;
    int kind = 0;                    // 1 = IDENT = expr；2 = IDENT.push(expr)
    std::string target;
    std::vector<FastPlanOp> ops;
};

static bool fpSkipStruct(const Token &t)
{
    return t.type == TOK_NEWLINE || t.type == TOK_SEMI || t.type == TOK_INDENT ||
           t.type == TOK_DEDENT || t.type == TOK_LBRACE || t.type == TOK_RBRACE;
}

static bool fpAtom(const std::vector<const Token *> &ts, size_t &i, std::vector<FastPlanOp> &out)
{
    if (i >= ts.size()) return false;
    const Token &t = *ts[i];
    if (t.type == TOK_IDENT)
    {
        FastPlanOp o;
        o.kind = 0;
        o.name = t.strVal;
        out.push_back(o);
        i++;
        return true;
    }
    if (t.type == TOK_NUMBER)
    {
        FastPlanOp o;
        o.kind = 1;
        o.cst = t.hasInt ? Variant(t.intVal) : Variant(t.numberVal);
        out.push_back(o);
        i++;
        return true;
    }
    return false;
}

static bool fpMulLevel(const std::vector<const Token *> &ts, size_t &i, std::vector<FastPlanOp> &out)
{
    if (!fpAtom(ts, i, out)) return false;
    while (i < ts.size())
    {
        TokenType op = ts[i]->type;
        if (op != TOK_STAR && op != TOK_SLASH && op != TOK_PERCENT) break;
        i++;
        if (!fpAtom(ts, i, out)) return false;
        FastPlanOp o;
        o.kind = 2;
        o.op = op;
        out.push_back(o);
    }
    return true;
}

static bool fpAddLevel(const std::vector<const Token *> &ts, size_t &i, std::vector<FastPlanOp> &out)
{
    if (!fpMulLevel(ts, i, out)) return false;
    while (i < ts.size())
    {
        TokenType op = ts[i]->type;
        if (op != TOK_PLUS && op != TOK_MINUS) break;
        i++;
        if (!fpMulLevel(ts, i, out)) return false;
        FastPlanOp o;
        o.kind = 2;
        o.op = op;
        out.push_back(o);
    }
    return true;
}

static FastBodyPlan analyzeFastBody(const std::vector<Token> &toks)
{
    FastBodyPlan plan;
    std::vector<const Token *> ts;
    ts.reserve(toks.size());
    for (auto &t : toks)
        if (!fpSkipStruct(t)) ts.push_back(&t);
    if (ts.size() < 3) return plan;

    // 形态二：NAME . push ( expr )
    if (ts.size() >= 6 && ts[0]->type == TOK_IDENT && ts[1]->type == TOK_DOT &&
        ts[2]->type == TOK_IDENT && ts[2]->strVal == "push" && ts[3]->type == TOK_LPAREN)
    {
        size_t i = 4;
        std::vector<FastPlanOp> ops;
        if (!fpAddLevel(ts, i, ops)) return plan;
        if (i + 1 != ts.size() || ts[i]->type != TOK_RPAREN) return plan;
        plan.ok = true;
        plan.kind = 2;
        plan.target = ts[0]->strVal;
        plan.ops = std::move(ops);
        return plan;
    }

    // 形态一：NAME = expr
    if (ts[1]->type != TOK_EQ) return plan;
    size_t i = 2;
    std::vector<FastPlanOp> ops;
    if (!fpAddLevel(ts, i, ops)) return plan;
    if (i != ts.size()) return plan;     // 后面还有 token（多条语句 / 多余符号）就不认
    plan.ok = true;
    plan.kind = 1;
    plan.target = ts[0]->strVal;
    plan.ops = std::move(ops);
    return plan;
}

// 按后缀指令求值；失败返回 false（调用方退回慢路径）
static bool evalFastOps(const std::vector<FastPlanOp> &ops, std::vector<Variant> &st)
{
    st.clear();
    st.reserve(ops.size());
    for (auto &o : ops)
    {
        if (o.kind == 1)
        {
            st.push_back(o.cst);
            continue;
        }
        if (o.kind == 0)
        {
            Var *e = findVarEntry(o.name);
            if (!e) return false;
            st.push_back(varValue(*e));
            continue;
        }
        if (st.size() < 2) return false;
        Variant b = std::move(st.back());
        st.pop_back();
        Variant a = std::move(st.back());
        st.pop_back();
        Variant r;
        switch (o.op)
        {
            case TOK_PLUS:    r = opAdd(a, b); break;
            case TOK_MINUS:   r = opSub(a, b); break;
            case TOK_STAR:    r = opMul(a, b); break;
            case TOK_SLASH:   r = opDiv(a, b); break;
            default:          r = opMod(a, b); break;
        }
        st.push_back(std::move(r));
    }
    return st.size() == 1;
}

static bool execFastBody(const FastBodyPlan &plan)
{
    if (!plan.ok) return false;
    std::vector<Variant> st;
    if (!evalFastOps(plan.ops, st)) return false;

    Var *e = findVarEntry(plan.target);
    if (!e || e->isConst) return false;

    if (plan.kind == 2)
    {
        Variant *slot = varSlot(*e);
        if (slot->tag != Variant::TAG_ARRAY) return false;
        arrOf(*slot).push_back(std::move(st[0]));
        return true;
    }

    // 赋值：只有「新值与旧值同类、且都是普通 int/float」才直接写回，
    // 其余（跨类型、big、decimal、对象…）交给慢路径做声明类型检查
    Variant *slot = varSlot(*e);
    if (slot->tag != st[0].tag) return false;
    if (slot->tag != Variant::TAG_INT && slot->tag != Variant::TAG_FLOAT) return false;
    *slot = std::move(st[0]);
    return true;
}

void Parser::execTokenBlock(const std::vector<Token> &toks)
{
    execTokenBlockFree(toks);
}

// ---------- 生成器 fiber ----------
// 生成器函数体在它自己的 fiber 上跑：yield 时切回调用方，下次 next 再切回来。
// C++ 调用栈由 fiber 自己保留，所以「停在 yield 处、下次接着跑」不用手工状态机。
static void ESC_STDCALL genFiberProc(void *p)
{
    GenState *g = (GenState *)p;

    // 这时 frames 已经是生成器自己的上下文（genNext 装好的）
    frames.push_back(g->frame);
    frameLevel.push_back(false);
    g_flow = FLOW_NORMAL;
    g_exec = true;
    g_funcDepth++;
    g_curRetVoid = g->retVoid;
    g_callStack.push_back({g->fname, g->callLine});
    g_modScope.push_back(g->modScopeVal);
    g_modCtx.push_back(g->modKey);

    g_deferFrames.push_back({});
    // 生成器里没接住的错误不能穿过 fiber 边界（会 terminate），在这儿兜住报出来
    try
    {
        execTokenBlockFree(g->body);
        std::vector<std::vector<Token>> defs = g->defers;
        if (!g_deferFrames.empty())
        {
            for (auto &d : g_deferFrames.back()) defs.push_back(d);
            g_deferFrames.pop_back();
        }
        for (int i = (int)defs.size() - 1; i >= 0; i--)
        {
            Variant savedRet = g_retVal;
            FlowState savedFl = g_flow;
            bool se = g_exec;
            g_exec = true;
            g_flow = FLOW_NORMAL;
            execTokenBlockFree(defs[i]);
            if (g_flow != FLOW_RETURN) g_flow = savedFl;
            g_retVal = savedRet;
            g_exec = se;
        }
    }
    catch (EvalError &e)
    {
        // 别在这儿报：交给调用方的 next() 去报或者去 catch（fiber 里不能再抛出去）
        g->hasError = true;
        g->errVal = e.fromThrow ? g_throwVal : Variant(e.msg);
        if (!g_deferFrames.empty()) g_deferFrames.pop_back();
        g_flow = FLOW_NORMAL;
    }
    catch (...)
    {
        g->hasError = true;
        g->errVal = Variant("error inside generator " + g->fname);
        if (!g_deferFrames.empty()) g_deferFrames.pop_back();
        g_flow = FLOW_NORMAL;
    }

    g_flow = FLOW_NORMAL;
    if (!g_modCtx.empty()) g_modCtx.pop_back();
    if (!g_modScope.empty()) g_modScope.pop_back();
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;

    g->done = true;
    g->hasValue = false;
    escFiberSwitch(g->mainFiber);       // 回调用方；这句之后本 fiber 就结束了
    for (;;) escFiberSwitch(g->mainFiber);
}

// 取生成器的下一个值：真 = 有值（放在 g->value），假 = 生成器结束了
static bool genNext(std::shared_ptr<GenState> gsp)
{
    GenState *g = gsp.get();
    if (!g || g->done) return false;

    if (!g->genFiber)
    {
        if (!g_curFiberHandle) g_curFiberHandle = escFiberNewThread();
        if (!g_curFiberHandle)
        {
            perr("cannot switch this thread to a fiber, generator unavailable\n");
            g->done = true;
            return false;
        }
        g->mainFiber = g_curFiberHandle;
        g->genFiber = escFiberCreate(1024 * 1024, genFiberProc, g);
        if (!g->genFiber)
        {
            perr("cannot create generator fiber\n");
            g->done = true;
            return false;
        }
    }

    g->hasValue = false;

    // 调用方上下文：整体挪出来（vector move 不搬元素，指针型变量不会失效）
    std::vector<std::vector<Var>> mFrames = std::move(frames); frames.clear();
    std::vector<bool> mLevel = std::move(frameLevel); frameLevel.clear();
    FlowState mFlow = g_flow;
    Variant mRet = g_retVal;
    bool mExec = g_exec;
    std::vector<CallFrameInfo> mStack = std::move(g_callStack); g_callStack.clear();
    std::vector<std::shared_ptr<DictT>> mScope = std::move(g_modScope); g_modScope.clear();
    std::vector<std::string> mCtx = std::move(g_modCtx); g_modCtx.clear();
    std::vector<std::vector<std::vector<Token>>> mDefers = std::move(g_deferFrames); g_deferFrames.clear();
    bool mRetVoid = g_curRetVoid;
    int mDepth = g_funcDepth;
    bool mVoidCall = g_voidCall, mMethodCall = g_methodCall;
    std::string mClass = g_curClass;
    GenState *mGen = g_curGen;
    std::string mErrStack = g_lastErrStack;
    int mErrLine = g_lastErrLine;

    // 生成器上下文：装回去
    frames = std::move(g->frames); g->frames.clear();
    frameLevel = std::move(g->frameLevel); g->frameLevel.clear();
    g_flow = g->flow;
    g_retVal = g->retVal;
    g_exec = g->exec;
    g_callStack = std::move(g->callStack); g->callStack.clear();
    g_modScope = std::move(g->modScope); g->modScope.clear();
    g_modCtx = std::move(g->modCtx); g->modCtx.clear();
    g_deferFrames = std::move(g->deferFrames); g->deferFrames.clear();
    g_curRetVoid = g->curRetVoid;
    g_funcDepth = g->funcDepth;
    g_voidCall = g->voidCall;
    g_methodCall = g->methodCall;
    g_curClass = g->curClass;
    g_curGen = g;

    void *prevFiber = g_curFiberHandle;
    g_curFiberHandle = g->genFiber;
    escFiberSwitch(g->genFiber);
    g_curFiberHandle = prevFiber;

    // 生成器上下文：收回来
    g->frames = std::move(frames); frames.clear();
    g->frameLevel = std::move(frameLevel); frameLevel.clear();
    g->flow = g_flow;
    g->retVal = g_retVal;
    g->exec = g_exec;
    g->callStack = std::move(g_callStack); g_callStack.clear();
    g->modScope = std::move(g_modScope); g_modScope.clear();
    g->modCtx = std::move(g_modCtx); g_modCtx.clear();
    g->deferFrames = std::move(g_deferFrames); g_deferFrames.clear();
    g->curRetVoid = g_curRetVoid;
    g->funcDepth = g_funcDepth;
    g->voidCall = g_voidCall;
    g->methodCall = g_methodCall;
    g->curClass = g_curClass;

    // 方法生成器：yield 之间改过的字段要立刻同步回调用方的对象
    // （和普通方法调用末尾的 *selfSlot = self 是一回事；对象在生成器存活期间不能销毁）
    if (g->selfSlot && !g->frames.empty() && !g->frames.back().empty())
    {
        Variant tv = varValue(g->frames.back()[0]);
        if (tv.tag == Variant::TAG_OBJ) *g->selfSlot = tv;
    }

    // 调用方上下文：还回去
    frames = std::move(mFrames);
    frameLevel = std::move(mLevel);
    g_flow = mFlow;
    g_retVal = mRet;
    g_exec = mExec;
    g_callStack = std::move(mStack);
    g_modScope = std::move(mScope);
    g_modCtx = std::move(mCtx);
    g_deferFrames = std::move(mDefers);
    g_curRetVoid = mRetVoid;
    g_funcDepth = mDepth;
    g_voidCall = mVoidCall;
    g_methodCall = mMethodCall;
    g_curClass = mClass;
    g_curGen = mGen;
    g_lastErrStack = mErrStack;
    g_lastErrLine = mErrLine;

    // 生成器里炸了：在调用方这边报出去（在 try 里就当 throw 交给 catch）
    if (g->hasError)
    {
        g->hasError = false;
        std::string what = toStr(g->errVal);
        if (g_throwErrors)
        {
            g_throwVal = g->errVal;
            EvalError te;
            te.fromThrow = true;
            te.msg = what;
            te.line = g->callLine;
            throw te;
        }
        perr("uncaught error in generator %s: %s\n", g->fname.c_str(), what.c_str());
    }

    return g->hasValue;
}

void Parser::execTokenBlockWith(Lexer &sub)
{
    Parser p(sub);
    // 跳过块的入口：NEWLINE / ';'，以及块体自身的那个 INDENT（只跳最外层一个）
    while (p.current.type == TOK_NEWLINE || p.current.type == TOK_SEMI || p.current.type == TOK_INDENT)
        p.advance();

    bool savedExec = g_exec;
    while (p.current.type != TOK_EOF && p.current.type != TOK_DEDENT &&
           p.current.type != TOK_RBRACE)
    {
        if (p.current.type == TOK_NEWLINE || p.current.type == TOK_SEMI)
        {
            p.advance();
            continue;
        }
        g_exec = savedExec && g_flow == FLOW_NORMAL;
        size_t before = p.lex.replayIdx;
        p.parseStmt();
        if (p.lex.replayIdx == before) break;   // 解析卡住不前进，直接收手，别死循环
    }
    g_exec = savedExec;
    if (p.current.type == TOK_RBRACE) p.advance();
}

// 把一段 token 当表达式求值（默认参数这种「延迟求值」用）
Variant evalTokenExpr(const std::vector<Token> &toks, bool &ok)
{
    ok = false;
    if (toks.empty()) return Variant(0LL);
    Lexer sub("");
    sub.replayMode = true;
    sub.replaySrc = &toks;
    Parser p(sub);
    while (p.current.type == TOK_NEWLINE || p.current.type == TOK_SEMI || p.current.type == TOK_EOF)
    {
        if (p.current.type == TOK_EOF) break;
        p.advance();
    }
    Variant v = p.parseExpr();
    ok = true;
    return v;
}

// 执行函数体，之后按 LIFO 把 defer 的块跑掉
void runWithDefers(Parser &runner, const std::vector<Token> &body,
                   const std::vector<std::vector<Token>> &defers = {},
                   const std::vector<StaticVar> &statics = {})
{
    // static 局部：从全局表注入本帧，函数结束再写回
    size_t injected = 0;
    if (!frames.empty())
    {
        for (auto &sv : statics)
        {
            Variant v(0LL);
            auto it = g_funcStatics.find(sv.key);
            if (it != g_funcStatics.end()) v = it->second;
            else if (!sv.defToks.empty())
            {
                bool okd = false;
                v = evalTokenExpr(sv.defToks, okd);
            }
            frames.back().push_back(makeVar(sv.name, typedByDecl(sv.type, v)));
            injected++;
        }
    }

    g_deferFrames.push_back({});
    runner.execTokenBlock(body);
    std::vector<std::vector<Token>> defs = defers;
    if (!g_deferFrames.empty())
    {
        for (auto &d : g_deferFrames.back()) defs.push_back(d);
        g_deferFrames.pop_back();
    }
    for (int i = (int)defs.size() - 1; i >= 0; i--)
    {
        Variant savedRet = g_retVal;
        FlowState savedFl = g_flow;
        bool savedExec = g_exec;
        g_exec = true;
        g_flow = FLOW_NORMAL;
        runner.execTokenBlock(defs[i]);
        if (g_flow != FLOW_RETURN) g_flow = savedFl;
        g_retVal = savedRet;
        g_exec = savedExec;
    }

    // static 局部：把这一帧里改过的值写回全局表，再把注入的变量摘掉
    if (injected > 0 && !frames.empty())
    {
        size_t base = frames.back().size() - injected;
        for (size_t i = 0; i < injected; i++)
            g_funcStatics[statics[i].key] = varValue(frames.back()[base + i]);
        frames.back().resize(base);
    }
}

// 带标签的 break/continue 要不要往外层交
bool flowPassesOut(const std::string &myLabel)
{
    return !g_breakLabel.empty() && g_breakLabel != myLabel;
}

void Parser::parseWhile()
{
    bool outer = g_exec;
    std::string myLabel = g_pendingLabel;
    g_pendingLabel.clear();
    advance();   // 吃掉 while

    // ---------- 条件：解析一次，同时把 token 录下来，之后每轮重放重算 ----------
    std::vector<Token> condToks;

    bool savedRec = lex.recording;
    lex.recFrames.push_back(&condToks);
    lex.recording = true;
    Variant cond = parseExpr();
    lex.recFrames.pop_back();
    lex.recording = savedRec;

    bool brace;
    if (current.type == TOK_COLON) brace = false;
    else if (current.type == TOK_LBRACE) brace = true;
    else
    {
        perr("need ':' or '{' after while condition\n");
        return;
    }

    bool runFirst = outer && isTruthy(cond);

    // ':' / '{' 不属于循环体，先换掉再开始录
    advance();

    // ---------- 循环体：先走一遍（要不要真执行由条件决定），同时录下来 ----------
    g_loopDepth++;   // 这一遍解析期间，循环体里的 break/continue 是合法的
    std::vector<Token> bodyToks;
    bool savedRec2 = lex.recording;
    lex.recFrames.push_back(&bodyToks);
    lex.recording = true;
    if (brace) parseBraceBody(runFirst);
    else parseSuite(runFirst);
    lex.recFrames.pop_back();
    lex.recording = savedRec2;
    g_loopDepth--;

    // ---------- 可选的 else（正常走完、没 break 才执行）----------
    std::vector<Token> elseToks;
    bool hasElse = parseLoopElse(elseToks);

    if (!outer) return;   // 在没执行的分支里，只解析一遍就够了

    // 第一轮可能已经撞上 break / continue / return
    if (g_flow == FLOW_RETURN) return;
    if (g_flow == FLOW_BREAK)
    {
        if (flowPassesOut(myLabel)) return;
        g_breakLabel.clear();
        g_flow = FLOW_NORMAL;
        return;          // break 出来的，不跑 else
    }
    g_flow = FLOW_NORMAL;

    // ---------- 之后每轮：重算条件 → 重放循环体 ----------
    bool broke = false;
    g_loopDepth++;
    while (true)
    {
        Lexer clex("");
        clex.replayMode = true;
        clex.replayTokens = condToks;
        Parser cp(clex);
        if (!isTruthy(cp.parseExpr())) break;

        execTokenBlock(bodyToks);

        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            broke = true;
            break;
        }
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;   // 直接下轮重算条件
        }
    }
    g_loopDepth--;
    if (hasElse && !broke && g_flow == FLOW_NORMAL)
        execTokenBlock(elseToks);
}


// repeat n { ... }：循环体跑 n 次
void Parser::parseRepeat()
{
    bool outer = g_exec;
    std::string myLabel = g_pendingLabel;
    g_pendingLabel.clear();
    advance();   // repeat

    long long n = toInt(parseExpr());
    bool brace;
    if (current.type == TOK_COLON)
    {
        advance();
        brace = (current.type == TOK_LBRACE);   // repeat 3: { ... } 也认
        if (brace) advance();
    }
    else if (current.type == TOK_LBRACE) { brace = true; advance(); }
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT) brace = false;   // repeat n 换行 + 缩进体
    else
    {
        perr("need ':' or '{' after repeat count\n");
        return;
    }

    g_loopDepth++;
    std::vector<Token> bodyToks;
    bool savedRec = lex.recording;
    lex.recFrames.push_back(&bodyToks);
    lex.recording = true;
    if (brace) parseBraceBody(outer && n > 0);
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT)
    {
        // 缩进块形式：repeat 3 换行 + 缩进体
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        if (current.type == TOK_INDENT) advance();
        bool run1 = outer && n > 0;
        g_exec = run1;
        while (current.type != TOK_EOF && current.type != TOK_DEDENT)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
            g_exec = run1 && g_flow == FLOW_NORMAL;
            parseStmt();
        }
        if (current.type == TOK_DEDENT) advance();
        g_exec = outer;
    }
    else
    {
        // 单行形式：repeat 3: stmt。多行体请用 { }，别写成缩进续行（会被漏掉）
        bool run1 = outer && n > 0;
        g_exec = run1;
        parseStmt();
        g_exec = outer;
        int nextIndent = -1;
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        {
            Lexer::Snap s1 = lex.snapshot();
            Token t1 = current;
            markRecord();
            advance();
            nextIndent = g_lineIndent;
            lex.restore(s1);
            current = t1;
            rollbackRecord();
        }
        if (nextIndent > g_colonIndent)
        {
            lex.recFrames.pop_back();
            lex.recording = savedRec;
            g_loopDepth--;
            perr("only one statement after 'repeat :', use { } for a multi-line body\n");
            return;
        }
    }
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_loopDepth--;

    std::vector<Token> elseToks;
    bool hasElse = parseLoopElse(elseToks);

    if (!outer) return;
    if (g_flow == FLOW_RETURN) return;
    if (g_flow == FLOW_BREAK)
    {
        if (flowPassesOut(myLabel)) return;
        g_breakLabel.clear();
        g_flow = FLOW_NORMAL;
        return;
    }
    g_flow = FLOW_NORMAL;

    bool broke = false;
    g_loopDepth++;
    for (long long i = 1; i < n; i++)
    {
        execTokenBlock(bodyToks);
        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            broke = true;
            break;
        }
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
        }
    }
    g_loopDepth--;
    if (hasElse && !broke && g_flow == FLOW_NORMAL) execTokenBlock(elseToks);
}

// loop { ... }：一直转，靠 break 退出
void Parser::parseLoop()
{
    bool outer = g_exec;
    std::string myLabel = g_pendingLabel;
    g_pendingLabel.clear();
    advance();   // loop

    bool brace;
    if (current.type == TOK_COLON)
    {
        advance();
        brace = (current.type == TOK_LBRACE);   // loop: { ... } 也认
        if (brace) advance();
    }
    else if (current.type == TOK_LBRACE) { brace = true; advance(); }
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT) brace = false;   // loop 换行 + 缩进体
    else
    {
        perr("need ':' or '{' after loop\n");
        return;
    }

    g_loopDepth++;
    std::vector<Token> bodyToks;
    bool savedRec = lex.recording;
    lex.recFrames.push_back(&bodyToks);
    lex.recording = true;
    if (brace) parseBraceBody(outer);
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT)
    {
        // 缩进块形式：loop 换行 + 缩进体
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        if (current.type == TOK_INDENT) advance();
        g_exec = outer;
        while (current.type != TOK_EOF && current.type != TOK_DEDENT)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
            g_exec = outer && g_flow == FLOW_NORMAL;
            parseStmt();
        }
        if (current.type == TOK_DEDENT) advance();
        g_exec = outer;
    }
    else
    {
        // 单行形式：loop: stmt。多行体请用 { }，别写成缩进续行（会被漏掉）
        g_exec = outer;
        parseStmt();
        g_exec = outer;
        int nextIndent = -1;
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        {
            Lexer::Snap s1 = lex.snapshot();
            Token t1 = current;
            markRecord();
            advance();
            nextIndent = g_lineIndent;
            lex.restore(s1);
            current = t1;
            rollbackRecord();
        }
        if (nextIndent > g_colonIndent)
        {
            lex.recFrames.pop_back();
            lex.recording = savedRec;
            g_loopDepth--;
            perr("only one statement after 'loop :', use { } for a multi-line body\n");
            return;
        }
    }
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_loopDepth--;

    std::vector<Token> elseToks;
    bool hasElse = parseLoopElse(elseToks);

    if (!outer) return;
    if (g_flow == FLOW_RETURN) return;
    bool broke = false;
    if (g_flow == FLOW_BREAK)
    {
        if (flowPassesOut(myLabel)) return;
        g_breakLabel.clear();
        broke = true;
    }
    if (g_flow == FLOW_CONTINUE) g_flow = FLOW_NORMAL;
    g_flow = FLOW_NORMAL;

    g_loopDepth++;
    while (!broke)
    {
        execTokenBlock(bodyToks);
        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            broke = true;
            break;
        }
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
        }
    }
    g_loopDepth--;
    if (hasElse && !broke && g_flow == FLOW_NORMAL) execTokenBlock(elseToks);
}

// do { body } while cond  /  do: stmt while cond  /  缩进块 do <换行> 体
void Parser::parseDo()
{
    bool outer = g_exec;
    std::string myLabel = g_pendingLabel;
    g_pendingLabel.clear();
    advance();   // 吃掉 do

    int mode;   // 1 = 花括号，0 = ':' 单行/缩进，2 = 直接换行进缩进块
    if (current.type == TOK_COLON)
    {
        advance();
        mode = 0;
    }
    else if (current.type == TOK_LBRACE)
    {
        advance();
        mode = 1;
    }
    else if (current.type == TOK_NEWLINE || current.type == TOK_INDENT)
    {
        mode = 2;
    }
    else
    {
        perr("need ':' / '{' / 缩进块 after do\n");
        return;
    }

    // ---------- 循环体：先执行一遍（do-while 无条件先跑），同时录下来 ----------
    g_loopDepth++;
    std::vector<Token> bodyToks;
    bool savedRec = lex.recording;
    lex.recFrames.push_back(&bodyToks);
    lex.recording = true;
    if (mode == 1) parseBraceBody(outer);
    else if (mode == 2)
    {
        // 缩进块：跳过行首换行/INDENT，一直读到 DEDENT
        while (current.type == TOK_NEWLINE || current.type == TOK_SEMI) advance();
        if (current.type == TOK_INDENT) advance();
        g_exec = outer;
        while (current.type != TOK_EOF && current.type != TOK_DEDENT)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
            {
                advance();
                continue;
            }
            g_exec = outer && g_flow == FLOW_NORMAL;
            parseStmt();
        }
        if (current.type == TOK_DEDENT) advance();
        g_exec = outer;
    }
    else parseSuite(outer);
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_loopDepth--;

    // ---------- while 后面的条件 ----------
    if (current.type != TOK_WHILE)
    {
        perr("need 'while cond' after do block\n");
        return;
    }
    advance();

    std::vector<Token> condToks;
    bool savedRec2 = lex.recording;
    lex.recFrames.push_back(&condToks);
    lex.recording = true;
    Variant cond = parseExpr();
    lex.recFrames.pop_back();
    lex.recording = savedRec2;

    if (!outer) return;   // 没执行的分支里，只解析一遍

    if (g_flow == FLOW_BREAK)
    {
        if (flowPassesOut(myLabel)) return;
        g_breakLabel.clear();
        g_flow = FLOW_NORMAL;
        return;
    }
    if (g_flow == FLOW_RETURN) return;
    g_flow = FLOW_NORMAL;

    // ---------- 之后每轮：重算条件 → 真就重放循环体 ----------
    g_loopDepth++;
    while (isTruthy(cond))
    {
        execTokenBlock(bodyToks);
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            break;
        }
        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
        }
        g_flow = FLOW_NORMAL;   // continue 也落到这里：直接去重算条件

        Lexer clex("");
        clex.replayMode = true;
        clex.replayTokens = condToks;
        Parser cp(clex);
        cond = cp.parseExpr();
    }
    g_loopDepth--;
}

// switch expr { case 1: ... case 2, 3: ... default: ... }，贯通执行，break 跳出
void Parser::parseSwitch()
{
    bool outer = g_exec;
    advance();   // 吃掉 switch

    bool paren = false;
    if (current.type == TOK_LPAREN) { paren = true; advance(); }

    Variant sw = parseExpr();

    if (paren)
    {
        if (current.type == TOK_RPAREN) advance();
        else perr("switch missing )\n");
    }
    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after switch expression\n");
        return;
    }
    advance();

    g_switchDepth++;
    bool matched = false;   // 已命中某个 case，后面贯通执行直到 break
    bool broken = false;    // 撞到 break 了，后面的分支全都不执行
    bool anyHit = false;    // 有 case 命中过（default 只在没命中时兜底）

    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
        {
            advance();
            continue;
        }

        // ---------- 标签 ----------
        if (current.type == TOK_CASE)
        {
            advance();
            bool hit = false;
            while (true)
            {
                Variant cv = parseExpr(false);
                if (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ)
                {
                    // 区间标签：case 1..5: / case 0..=9:（1..5 含 1 不含 5）
                    bool incl = (current.type == TOK_DOTDOTEQ);
                    advance();
                    Variant hi = parseExpr(false);
                    if (!hit && !broken && outer)
                    {
                        double lo = toDouble(cv), h = toDouble(hi), sv = toDouble(sw);
                        if (sv >= lo && (incl ? sv <= h : sv < h)) hit = true;
                    }
                }
                else if (!hit && !broken && outer && eqVariant(sw, cv)) hit = true;
                if (current.type == TOK_COMMA) { advance(); continue; }
                break;
            }
            // case n when n > 3：守卫，条件为假就当没命中
            if (current.type == TOK_IDENT && current.strVal == "when")
            {
                advance();
                bool savedWG = g_exec;
                g_exec = outer && !broken;
                Variant gvW = parseExpr();
                g_exec = savedWG;
                if (!isTruthy(gvW)) hit = false;
            }
            if (current.type != TOK_COLON)
            {
                perr("need ':' after case\n");
                break;
            }
            advance();
            if (hit)
            {
                matched = true;
                anyHit = true;
            }
        }
        else if (current.type == TOK_DEFAULT || current.type == TOK_ELSE)
        {
            advance();
            if (current.type != TOK_COLON)
            {
                perr("need ':' after default\n");
                break;
            }
            advance();
            // 兜底：一个 case 都没命中才进 default（fallthrough 掉进来的另说）
            if (!broken && !anyHit) matched = true;
        }

        // ---------- 语句体 ----------
        while (current.type != TOK_RBRACE && current.type != TOK_CASE &&
               current.type != TOK_DEFAULT && current.type != TOK_ELSE &&
               current.type != TOK_EOF)
        {
            if (current.type == TOK_NEWLINE || current.type == TOK_SEMI)
            {
                advance();
                continue;
            }
            g_exec = outer && matched && g_flow == FLOW_NORMAL;
            parseStmt();
        }

        // break 只跳出 switch：后面的分支只解析不执行
        if (g_flow == FLOW_BREAK)
        {
            g_flow = FLOW_NORMAL;
            matched = false;
            broken = true;
        }
        else if (g_fallThrough)
        {
            g_fallThrough = false;   // 写了 fallthrough：保持命中，接着执行下一个分支
        }
        else
        {
            matched = false;         // 默认不贯通（和 C 的 break 习惯对齐）
        }
    }

    if (current.type == TOK_RBRACE) advance();
    g_switchDepth--;
    g_exec = outer;
}

// match 表达式：
//   var r = match x {
//       1: "one"
//       2, 3: "few"
//       default: "many"
//   }
// 每个臂的冒号后面是一个表达式，整个 match 的值就是命中那臂的表达式值。
// 一个都不命中且没有 default 时给 null。臂之间用换行或 ';' 隔开，不贯通。
bool Parser::peekIsIf()
{
    Lexer::Snap s0 = lex.snapshot();
    Token t0 = current;
    std::vector<size_t> savedRec = recSizes;
    markRecord();
    advance();
    bool r = (current.type == TOK_IF);
    lex.restore(s0);
    current = t0;
    rollbackRecord();
    recSizes = savedRec;
    return r;
}

Variant Parser::parseMatch()
{
    bool outer = g_exec;
    advance();   // 吃掉 match

    bool paren = false;
    if (current.type == TOK_LPAREN) { paren = true; advance(); }
    Variant subject = parseExpr();
    if (paren && current.type == TOK_RPAREN) advance();

    if (current.type != TOK_LBRACE)
    {
        perr("need '{' after match expression\n");
        return Variant::makeNull();
    }
    advance();

    Variant result = Variant::makeNull();
    bool taken = false;    // 已经取到值了，后面的臂只解析不执行
    bool anyHit = false;   // 有臂命中过（default 只在没命中时兜底）

    while (current.type != TOK_RBRACE && current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }

        bool hit = false;
        std::string bindName;          // n if n > 5：绑定的模式变量名
        std::vector<std::pair<std::string, Variant>> pbinds;   // {a, b} / {"k": v} 解构出来的绑定
        if (current.type == TOK_DEFAULT || current.type == TOK_ELSE)
        {
            advance();
            if (!anyHit) hit = true;
        }
        else if (current.type == TOK_IDENT && peekIsIf())
        {
            // 绑定 + 守卫：n if n > 5: "..."
            bindName = current.strVal;
            advance();          // 吃掉变量名
            advance();          // 吃掉 if
            frames.push_back({ makeVar(bindName, subject) });
            frameLevel.push_back(true);
            bool savedG = g_exec;
            g_exec = outer;
            Variant g = parseExpr();
            g_exec = savedG;
            frames.pop_back();
            frameLevel.pop_back();
            hit = !outer || isTruthy(g);      // 只解析的时候当作命中，保证臂体也被扫一遍
        }
        else if (current.type == TOK_LBRACE)
        {
            // 解构模式：{a, b} 数组按位置 / 对象按字段名；{"k": v} 字典按键名
            advance();
            std::vector<std::pair<std::string, std::string>> pat;   // (键, 绑定名)，键空 = 按位置 / 字段名
            bool bad = false;
            while (current.type != TOK_RBRACE && current.type != TOK_EOF)
            {
                if (current.type == TOK_NEWLINE || current.type == TOK_COMMA) { advance(); continue; }
                std::string key;
                if (current.type == TOK_STRING || current.type == TOK_RSTRING)
                {
                    key = current.strVal;
                    advance();
                    if (current.type != TOK_COLON) { bad = true; break; }
                    advance();
                }
                if (current.type != TOK_IDENT) { bad = true; break; }
                pat.push_back({key, current.strVal});
                advance();
            }
            if (current.type == TOK_RBRACE) advance();
            else { perr("need '}' in match pattern\n"); break; }
            std::vector<Variant> vals;
            bool ok = !pat.empty();
            for (size_t k = 0; ok && k < pat.size(); k++)
            {
                Variant one(0LL);
                if (subject.tag == Variant::TAG_ARRAY)
                {
                    if (!pat[k].first.empty()) { ok = false; break; }
                    ArrayT &a = arrOf(subject);
                    if (k >= a.size()) { ok = false; break; }
                    one = a[k];
                }
                else if (subject.tag == Variant::TAG_DICT)
                {
                    std::string kk = pat[k].first.empty() ? pat[k].second : pat[k].first;
                    DictT &d = dictOf(subject);
                    auto it = d.find(kk);
                    if (it == d.end()) { ok = false; break; }
                    one = it->second;
                }
                else if (subject.tag == Variant::TAG_OBJ)
                {
                    std::string kk = pat[k].first.empty() ? pat[k].second : pat[k].first;
                    Variant *fv = elemRef(&subject, Variant(kk), false);
                    if (!fv) { ok = false; break; }
                    one = *fv;
                }
                else { ok = false; break; }
                vals.push_back(one);
            }
            if (bad) { perr("bad {} pattern in match\n"); break; }
            if (!outer || !ok)
            {
                // 只解析（预扫 / 录制）时结构还不确定，或结构不匹配：名字用占位值绑上，
                // 免得守卫和臂体里报 undefined var（不匹配时 run 本来就是 false，不会真执行）
                if (!outer) ok = true;
                vals.assign(pat.size(), Variant(0LL));
            }
            hit = ok;
            for (size_t k = 0; k < pat.size(); k++) pbinds.push_back({pat[k].second, vals[k]});
            // 解构后面还能跟守卫：{a, b} if a > b: ...
            if (current.type == TOK_IF)
            {
                advance();
                std::vector<Var> gfr;
                for (auto &b : pbinds) gfr.push_back(makeVar(b.first, b.second));
                frames.push_back(gfr);
                frameLevel.push_back(true);
                bool savedG2 = g_exec;
                g_exec = outer;
                Variant g = parseExpr();
                g_exec = savedG2;
                frames.pop_back();
                frameLevel.pop_back();
                if (outer && !isTruthy(g)) hit = false;
            }
        }
        else
        {
            while (true)
            {
                Variant pv = parseExpr(false);
                if (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ)
                {
                    // 区间模式：0..5 / 0..=5
                    bool incl = (current.type == TOK_DOTDOTEQ);
                    advance();
                    Variant hi = parseExpr(false);
                    if (outer)
                    {
                        double lo = toDouble(pv), h = toDouble(hi), sv = toDouble(subject);
                        if (sv >= lo && (incl ? sv <= h : sv < h)) hit = true;
                    }
                }
                else if (outer && eqVariant(subject, pv)) hit = true;
                if (current.type == TOK_COMMA) { advance(); continue; }
                break;
            }
        }

        if (current.type != TOK_COLON)
        {
            perr("need ':' after match pattern\n");
            break;
        }
        advance();

        bool run = outer && hit && !taken;
        bool savedExec = g_exec;
        g_exec = run;
        if (!bindName.empty()) { frames.push_back({ makeVar(bindName, subject) }); frameLevel.push_back(true); }
        else if (!pbinds.empty())
        {
            std::vector<Var> pfr;
            for (auto &b : pbinds) pfr.push_back(makeVar(b.first, b.second));
            frames.push_back(pfr);
            frameLevel.push_back(true);
        }

        Variant v = Variant::makeNull();
        if (current.type == TOK_LBRACE)
        {
            // 块体：{ var t = 5; t * 2 } —— 值取块内最后一条表达式语句
            advance();
            Variant cur = Variant::makeNull();
            Variant *savedPtr = g_blockValPtr;
            bool savedHas = g_blockHasVal;
            g_blockValPtr = &cur;
            g_blockHasVal = false;
            frames.push_back({});
            frameLevel.push_back(true);
            while (current.type != TOK_RBRACE && current.type != TOK_EOF)
            {
                if (current.type == TOK_NEWLINE || current.type == TOK_SEMI) { advance(); continue; }
                parseStmt();
            }
            frames.pop_back();
            frameLevel.pop_back();
            if (current.type == TOK_RBRACE) advance();
            bool has = g_blockHasVal;
            g_blockValPtr = savedPtr;
            g_blockHasVal = savedHas;
            if (has) v = cur;
        }
        else v = parseExpr();

        if (!bindName.empty()) { frames.pop_back(); frameLevel.pop_back(); }
        else if (!pbinds.empty()) { frames.pop_back(); frameLevel.pop_back(); }
        g_exec = savedExec;
        if (run)
        {
            result = v;
            taken = true;
            anyHit = true;
        }

        if (current.type == TOK_COMMA || current.type == TOK_SEMI || current.type == TOK_NEWLINE)
            advance();
    }

    if (current.type == TOK_RBRACE) advance();
    g_exec = outer;
    return result;
}

// yield 值：塞进当前函数调用的收集缓冲区
void Parser::parseYield()
{
    advance();   // 吃掉 yield
    bool atEnd = (current.type == TOK_NEWLINE || current.type == TOK_SEMI ||
                  current.type == TOK_RBRACE || current.type == TOK_EOF);
    Variant v = Variant::makeNull();
    if (!atEnd) v = parseExpr();
    if (!g_exec) return;

    // 生成器里：把值交给调用方，然后停在这——下次 next 从这里接着往下跑
    if (g_curGen)
    {
        g_curGen->value = v;
        g_curGen->hasValue = true;
        void *prevFiber = g_curFiberHandle;
        g_curFiberHandle = g_curGen->mainFiber;
        escFiberSwitch(g_curGen->mainFiber);
        g_curFiberHandle = prevFiber;
        return;
    }

    if (g_yieldStack.empty())
    {
        perr("yield can only be used inside a function\n");
        return;
    }
    g_yieldStack.back()->push_back(v);
}

// func name(a, b) -> type { ... }
// 第一遍：只线性扫 token，把每个 func 的「名字 + 参数 + 返回类型」登记进 funcs。
// 这样函数体里调用「本文件后面才定义的函数」也能解析到（前向引用 / 互相递归）。
// 真正的定义出现时会覆盖这条占位（parseFunc 里按名字回填）。
void Parser::prescanFuncs()
{
    if (prescanned) return;
    prescanned = true;

    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();

    auto isTypeTok = [](TokenType t) {
        return t == TOK_LET || t == TOK_VAR || t == TOK_INT || t == TOK_FLOAT ||
               t == TOK_CHR || t == TOK_STR || t == TOK_ARRAY || t == TOK_DICT ||
               t == TOK_PTR || t == TOK_VOID;
    };

    while (current.type != TOK_EOF)
    {
        if (current.type != TOK_FUNC) { advance(); continue; }
        if (!funcStartsDef()) { advance(); continue; }   // funcref cb = f 不是函数定义，别登记
        advance();
        if (current.type != TOK_IDENT) continue;

        FuncDef fd;
        fd.name = current.strVal;
        advance();
        fd.typeParams = collectTypeParams(&fd.typeCons);   // func f<T>(...)：记下类型参数名

        bool bad = false;
        if (current.type == TOK_LPAREN)
        {
            advance();
            while (current.type != TOK_RPAREN && current.type != TOK_EOF && current.type != TOK_NEWLINE)
            {
                TokenType t = TOK_IDENT;
                std::string ptd;
                // func cb / func(int) -> int cb：func 是「函数值」类型，不是新函数定义的开始
                if (current.type == TOK_FUNC)
                {
                    t = TOK_FUNC;
                    ptd = "func";
                    advance();
                    if (current.type == TOK_LPAREN)   // func(int) -> bool cb：跳过签名
                    {
                        int d = 0;
                        while (current.type != TOK_EOF)
                        {
                            if (current.type == TOK_LPAREN) d++;
                            else if (current.type == TOK_RPAREN) { d--; if (d == 0) { advance(); break; } }
                            advance();
                        }
                        if (current.type == TOK_ARROW)
                        {
                            advance();
                            while (current.type != TOK_EOF && current.type != TOK_COMMA &&
                                   current.type != TOK_RPAREN && current.type != TOK_IDENT)
                                advance();
                        }
                    }
                }
                else if (isTypeTok(current.type)) { t = current.type; ptd = parseTypeDesc(); }
                else if (current.type == TOK_IDENT)
                {
                    // Point a / Box<int> a：前一个是类型名
                    Lexer::Snap s0 = lex.snapshot();
                    Token t0 = current;
                    markRecord();
                    advance();
                    bool typeAhead = (current.type == TOK_IDENT || current.type == TOK_LT);
                    lex.restore(s0);
                    current = t0;
                    rollbackRecord();
                    if (typeAhead)
                    {
                        ptd = current.strVal;
                        advance();
                        ptd += eatTypeArgsSuffix();
                        t = tokenTypeOfDesc(ptd);
                    }
                }
                if (current.type == TOK_ELLIPSIS) { fd.varargs = true; advance(); }   // ...xs
                if (current.type == TOK_BITAND) advance();      // int &v（引用参数，预扫只跳过）
                if (current.type != TOK_IDENT) { bad = true; break; }
                std::string pn = current.strVal;
                advance();
                if (current.type == TOK_EQ)
                {
                    advance();
                    int d = 0;   // 跳过默认值表达式，注意嵌套括号
                    while (current.type != TOK_EOF)
                    {
                        if (current.type == TOK_LPAREN || current.type == TOK_LBRACK || current.type == TOK_LBRACE) d++;
                        else if (current.type == TOK_RPAREN || current.type == TOK_RBRACK || current.type == TOK_RBRACE)
                        {
                            if (d == 0) break;
                            d--;
                        }
                        else if (current.type == TOK_COMMA && d == 0) break;
                        advance();
                    }
                }
                fd.params.push_back({t, pn});
                fd.paramTypeName.push_back(ptd);
                fd.byRef.push_back(false);
                fd.hasDefault.push_back(false);
                fd.defaults.push_back(Variant(0LL));
                if (current.type == TOK_COMMA) { advance(); if (isListCloseTok(current.type)) break; continue; }
                break;
            }
            if (bad) continue;
            if (current.type == TOK_RPAREN) advance();
        }
        if (current.type == TOK_ARROW)
        {
            advance();
            if (isTypeTok(current.type)) { fd.retType = current.type; advance(); }
        }

        std::string reg = (g_curModKey.empty() ? "" : g_curModKey + "#") + g_nsPrefix + fd.name;
        fd.name = reg;
        bool exists = false;
        for (auto &f : funcs)
            if (sameSig(f, fd)) { exists = true; break; }
        if (!exists) funcs.push_back(fd);
    }

    lex.restore(snap);
    current = saveTok;
    rollbackRecord();
}

// 当前位置是 TOK_FUNC：是函数/方法定义，还是「函数值类型」的变量声明？
//   定义：func f( / func f<T>( / func get v() / func +(P o)
//   声明：funcref cb / funcref cb = f / func(int) -> int cb = f
bool Parser::funcStartsDef()
{
    if (current.type != TOK_FUNC) return false;
    Lexer::Snap s = lex.snapshot();
    Token t = current;
    markRecord();
    advance();
    bool isDef = true;
    if (current.type == TOK_LPAREN)
    {
        // func ()(int x) -> int 是类内 operator() 定义；func (int) -> int cb = f 是函数值声明
        int d = 0;
        while (current.type != TOK_EOF)
        {
            if (current.type == TOK_LPAREN) d++;
            else if (current.type == TOK_RPAREN) { d--; if (d == 0) { advance(); break; } }
            advance();
        }
        isDef = (current.type == TOK_LPAREN);
    }
    else if (current.type == TOK_IDENT)
    {
        advance();
        if (current.type == TOK_EQ || current.type == TOK_NEWLINE || current.type == TOK_SEMI ||
            current.type == TOK_COMMA || current.type == TOK_RBRACE || current.type == TOK_EOF ||
            current.type == TOK_QUESTION || current.type == TOK_RPAREN)
            isDef = false;   // funcref cb / funcref cb = f / func cb)（参数位置）
    }
    lex.restore(s);
    current = t;
    rollbackRecord();
    return isDef;
}

void Parser::parseFunc()
{
    advance();   // 吃掉 func
    if (current.type != TOK_IDENT)
    {
        perr("need a func name after func\n");
        return;
    }

    FuncDef fd;
    fd.name = current.strVal;
    advance();
    fd.typeParams = collectTypeParams(&fd.typeCons);   // func f<T>(...)：记下类型参数名

    if (current.type != TOK_LPAREN)
    {
        perr("need '(' after func name\n");
        return;
    }
    advance();

    // 参数：类型可写可不写
    while (current.type != TOK_RPAREN)
    {
        TokenType t = TOK_IDENT;
        std::string ptd;
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
            current.type == TOK_FUNC)   // func f：参数是函数值（回调）
        {
            t = current.type;
            ptd = parseTypeDesc();
        }
        else if (current.type == TOK_IDENT)
        {
            // Point a / geo.Vec v：两个标识符连写，前一个是类名（可以是带命名空间的全名）
            std::string cls = scanClassPath();
            if (!cls.empty()) ptd = cls;                       // 类名（可带命名空间全名）
            if (!ptd.empty() && current.type == TOK_LT) ptd += eatTypeArgsSuffix();   // Box<int> a / array<T> a
            if (ptd.empty())
            {
                Lexer::Snap s0 = lex.snapshot();
                Token t0 = current;
                markRecord();
                advance();
                bool twoIdents = (current.type == TOK_IDENT);
                lex.restore(s0);
                current = t0;
                rollbackRecord();
                if (twoIdents) { ptd = t0.strVal; advance(); }
            }
        }
        // 联合类型：int|str / Point|int|float
        while (current.type == TOK_BITOR)
        {
            advance();
            std::string uni;
            if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_CHR ||
                current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
                current.type == TOK_PTR)
            {
                uni = kwTokenName(current.type);
                advance();
                uni += eatTypeArgsSuffix();
            }
            else if (current.type == TOK_IDENT)
            {
                uni = current.strVal;
                advance();
                if (current.type == TOK_LT) uni += eatTypeArgsSuffix();
            }
            else { perr("need a type after '|' in param\n"); break; }
            ptd += "|" + uni;
        }
        bool paramByRef = false;
        if (current.type == TOK_ELLIPSIS) { fd.varargs = true; advance(); }   // int ...xs
        if (current.type == TOK_BITAND) { paramByRef = true; advance(); }   // int &v
        bool paramNull = false;
        if (current.type == TOK_QUESTION) { paramNull = true; advance(); }   // int? x：允许传 null
        // func f([a, b]) / func f({"k": v, n})：参数解构，展开成几个普通形参
        if (current.type == TOK_LBRACK || current.type == TOK_LBRACE)
        {
            DestrPat dp;
            if (!parseDestrPat(dp)) return;
            std::vector<std::string> names;
            collectDestrNames(dp, names);
            for (size_t ni = 0; ni < names.size(); ni++)
            {
                fd.params.push_back({TOK_LET, names[ni]});
                fd.paramTypeName.push_back("");
                fd.byRef.push_back(false);
                fd.paramNullable.push_back(0);
                fd.hasDefault.push_back(false);
                fd.defaults.push_back(Variant(0LL));
                fd.defaultToks.push_back({});
                fd.paramNames.push_back(names[ni]);
            }
            if (current.type == TOK_COMMA) advance();
            else break;
            continue;
        }
        if (current.type != TOK_IDENT)
        {
            perr("need a param name\n");
            return;
        }
        std::string pname = current.strVal;
        advance();

        // int x = 5：默认参数（token 先录下来，调用时在帧里求值，所以能引用前面的参数）
        bool hasDef = false;
        Variant defV(0LL);
        std::vector<Token> dtoks;
        if (current.type == TOK_EQ)
        {
            advance();
            bool savedG = g_exec;
            bool savedRec = lex.recording;
            g_exec = false;
            lex.recFrames.push_back(&dtoks);
            lex.recording = true;
            parseExpr();
            lex.recording = savedRec;
            lex.recFrames.pop_back();
            g_exec = savedG;
            // 再算一次「定义处能看到什么就算什么」的常量值，作为兜底
            if (dtoks.empty())
            {
                g_exec = true;
                defV = typedByDecl(t, parseExpr());
                g_exec = false;
            }
            hasDef = true;
        }

        fd.params.push_back({t, pname});
        fd.paramTypeName.push_back(ptd);
        fd.byRef.push_back(paramByRef);
        fd.paramNullable.push_back(paramNull ? 1 : 0);
        fd.hasDefault.push_back(hasDef);
        fd.defaults.push_back(defV);
        fd.defaultToks.push_back(dtoks);
        fd.paramNames.push_back(pname);
        if (current.type == TOK_COMMA) advance();
        else break;
    }
    if (current.type == TOK_RPAREN) advance();
    else perr("func params missing )\n");

    // -> 返回类型
    if (current.type == TOK_ARROW)
    {
        advance();
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
            current.type == TOK_VOID || current.type == TOK_FUNC)
        {
            fd.retType = current.type;
            if (current.type == TOK_INT && current.strVal == "bool") fd.retTypeName = "bool";   // -> bool：返回 true/false
            advance();
            skipTypeArgs();
            if (current.type == TOK_QUESTION) { fd.retNullable = true; advance(); }   // -> int?
            if (fd.retType == TOK_FUNC && current.type == TOK_LPAREN)   // -> func(int) -> bool
            {
                fd.hasRetFuncSig = true;
                parseRetFuncSig(fd.retFuncParams, fd.retFuncRet);
            }
        }
        else if (current.type == TOK_LBRACE)    // -> {int, str}：多返回值，按数组返回
        {
            advance();
            int dpt = 1;
            while (current.type != TOK_EOF && dpt > 0)
            {
                if (current.type == TOK_LBRACE) dpt++;
                else if (current.type == TOK_RBRACE) dpt--;
                advance();
            }
            fd.retType = TOK_ARRAY;
            fd.retTypeName = "array";
        }
        else if (current.type == TOK_IDENT)     // -> Point / -> geo.Vec：返回一个类/结构体
        {
            std::string cls = scanClassPath();
            if (cls.empty()) { cls = current.strVal; advance(); }
            if (current.type == TOK_LT) cls += eatTypeArgsSuffix();   // -> Box<int>
            if (current.type == TOK_QUESTION) { fd.retNullable = true; advance(); }   // -> Point?
            fd.retTypeName = cls;
        }
        else
        {
            perr("need a type after ->\n");
            return;
        }
    }

    if (current.type != TOK_LBRACE)
    {
        perr("need '{' for func body\n");
        return;
    }
    advance();   // 吃掉 '{'

    // 先把名字登记进 funcs，再录函数体：这样体内的自递归调用能解析到
    // 模块里的函数用「模块key#函数名」注册，避免不同模块同名函数互相覆盖
    std::string plainName = fd.name;   // export 登记用原始名（不带模块前缀）
    std::string regName = (g_curModKey.empty() ? "" : g_curModKey + "#") + g_nsPrefix + fd.name;
    fd.name = regName;
    fd.modKey = g_curModKey;          // 运行时压模块上下文用（模块没 export 的类只有它能看见）
    if (g_nsDict)
    {
        fd.modScope = g_nsDict;    // 命名空间里的函数：裸名能看到同命名空间的常量和函数
        (*g_nsDict)[fd.name.substr(g_nsPrefix.size())] = Variant::makeFunc(regName);
    }
    size_t fdIdx = funcs.size();
    for (size_t i = 0; i < funcs.size(); i++)
        if (sameSig(funcs[i], fd)) { fdIdx = i; break; }
    if (fdIdx == funcs.size()) { funcs.push_back(fd); fdIdx = funcs.size() - 1; }
    else funcs[fdIdx] = fd;
    noteExportName(plainName);

    // 函数体：只解析不执行，token 录下来，调用时重放
    bool savedExec = g_exec;
    bool savedRec = lex.recording;
    g_curDefers = &fd.defers; g_curStatics = &fd.statics;
    g_exec = false;
    lex.recFrames.push_back(&fd.body);
    lex.recording = true;
    g_funcDepth++;          // 体内 return 合法
    g_loopDepth++;          // 体内的 break 在定义阶段也别报错（真跑的时候按实际深度走）
    g_switchDepth++;
    parseBraceBody(false, false);
    g_switchDepth--;
    g_loopDepth--;
    g_funcDepth--;
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_curDefers = nullptr;
    g_curStatics = nullptr;
    g_exec = savedExec;

    for (auto &sv : fd.statics) sv.key = regName + "::" + sv.name;
    fd.hasYield = false;
    for (auto &t : fd.body)
        if (t.type == TOK_IDENT && t.strVal == "yield") { fd.hasYield = true; break; }   // 生成器：调用时不执行
    if (g_nsDict) fd.modScope = g_nsDict;   // 命名空间里的函数：裸名能读到本命名空间的变量/enum
    funcs[fdIdx] = fd;   // 函数体录完，填回完整定义
}

// 显式类型实参 first<int>(xs) / f<array<str>>(xs)：
// 在 `<` 处试探着扫一遍，成功时 consume 并停在 `>` 之后（current 是 `(`）；
// 失败（是普通的小于号）就回滚，调用方按原来的逻辑走。
bool Parser::scanExplicitTypeArgs(std::vector<std::string> &out)
{
    if (current.type != TOK_LT) return false;
    Lexer::Snap s = lex.snapshot();
    Token tk = current;
    std::vector<std::string> tmp;
    std::string cur;
    int depth = 1;          // 已经吃掉的 `<`
    bool closed = false;
    advance();
    while (current.type != TOK_EOF)
    {
        if (current.type == TOK_LT) { depth++; cur += "<"; advance(); continue; }
        if (current.type == TOK_GT)
        {
            depth--;
            if (depth == 0) { closed = true; advance(); break; }
            cur += ">"; advance(); continue;
        }
        if (current.type == TOK_SHR)   // array<array<int>> 里最后只剩一个 `>`
        {
            if (depth < 2) break;
            if (depth == 2) { cur += ">"; depth = 0; closed = true; advance(); break; }
            depth -= 2;
            cur += ">>"; advance(); continue;
        }
        if (current.type == TOK_COMMA && depth == 1)
        {
            if (cur.empty()) break;
            tmp.push_back(cur); cur.clear(); advance(); continue;
        }
        std::string txt;
        if (current.type == TOK_IDENT) txt = current.strVal;
        else if (isTypeKwToken(current.type)) txt = kwTokenName(current.type);
        if (txt.empty()) break;
        cur += txt;
        advance();
    }
    if (!closed || (cur.empty() && tmp.empty()))
    {
        lex.restore(s);
        current = tk;
        return false;
    }
    if (!cur.empty()) tmp.push_back(cur);
    out = tmp;
    return true;
}

// 类型位置上写的 <int> / <str, T>（Box<int> b、-> Pair<str, int>）：读成 "<int>" 串并吃掉。
// 空串表示这里没有尖括号。
std::string Parser::eatTypeArgsSuffix()
{
    if (current.type != TOK_LT) return "";
    std::vector<std::string> ta;
    if (!scanExplicitTypeArgs(ta)) return "";
    std::string s = "<";
    for (size_t i = 0; i < ta.size(); i++) s += (i ? ", " : "") + ta[i];
    return s + ">";
}

// 调用用户定义的 func
bool Parser::tryCallFunc(Variant &out)
{
    if (current.type != TOK_IDENT) return false;
    std::string nm = current.strVal;
    int callLine = current.line;   // 调用发生在哪一行（报错的调用栈要用）

    size_t fidx = findFuncIndexCtx(nm);
    if (fidx == funcs.size() && !g_aliases.empty())
    {
        // 别名指向的函数也能调：using p replace print 之后 p(...) 就是那个函数
        std::string al = resolveAliasName(nm);
        if (al != nm)
        {
            fidx = findFuncIndexCtx(al);
            if (fidx != funcs.size()) nm = al;
        }
    }
    if (fidx == funcs.size()) return false;
    Lexer::Snap snap = lex.snapshot();
    Token saveTok = current;
    markRecord();
    advance();

    // 显式类型实参：first<int>(xs) / f<array<str>, int>(...)
    std::vector<std::string> targs;
    if (current.type == TOK_LT)
    {
        std::vector<std::string> tmp;
        if (scanExplicitTypeArgs(tmp) && current.type == TOK_LPAREN) targs = tmp;
        else
        {
            lex.restore(snap);
            current = saveTok;
            rollbackRecord();
            return false;      // 不是类型实参，也不是调用：当同名变量
        }
    }

    if (current.type != TOK_LPAREN)
    {
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
        return false;      // 只是个同名变量
    }
    advance();

    std::vector<Variant> args;
    std::vector<Variant *> argSlots;      // 实参是单个变量时的槽（引用参数要写回）
    std::vector<std::pair<std::string, Variant>> namedArgs;   // 命名实参 f(b=1)
    std::vector<Variant *> namedSlots;                        // 命名实参分别是哪个变量（引用参数写回）
    bool anyNamed = false;

    // 探测 "名字 ="（'==' 是另一个 token，不会误判成命名实参）
    auto isNamedAhead = [&](std::string &pn) -> bool {
        if (current.type != TOK_IDENT) return false;
        Lexer::Snap s2 = lex.snapshot();
        Token tk2 = current;
        markRecord();
        pn = current.strVal;
        advance();
        bool named = (current.type == TOK_EQ);
        lex.restore(s2);
        current = tk2;
        rollbackRecord();
        return named;
    };

    auto takeOneArg = [&]() {
        std::string pn;
        if (isNamedAhead(pn))
        {
            advance();      // 形参名
            advance();      // '='
            Variant *sl = peekArgSlot();   // v = 变量 时也要能写回
            namedArgs.push_back({pn, parseExpr()});
            namedSlots.push_back(sl);
            argSlots.push_back(nullptr);
            anyNamed = true;
            return;
        }
        if (current.type == TOK_IDENT)
        {
            Lexer::Snap s2 = lex.snapshot();
            Token tk2 = current;
            markRecord();
            std::string vn = current.strVal;
            advance();
            bool simple = (current.type == TOK_COMMA || current.type == TOK_RPAREN);
            lex.restore(s2);
            current = tk2;
            rollbackRecord();
            argSlots.push_back(simple ? findVarRef(vn) : nullptr);
        }
        else argSlots.push_back(nullptr);
        if (anyNamed) perr("positional argument cannot follow a named one in %s(...)\n", nm.c_str());
        pushArg(args, &argSlots);
    };

    if (current.type != TOK_RPAREN)
    {
        takeOneArg();
        while (current.type == TOK_COMMA)
        {
            advance();
            if (isListCloseTok(current.type)) break;
            takeOneArg();
        }
    }
    if (current.type == TOK_RPAREN) advance();
    else
    {
        if (g_exec) perr("missing ) in call %s(...)\n", nm.c_str());
    }

    if (!g_exec)   // 死分支里只解析不调用
    {
        out = Variant(0LL);
        return true;
    }

    fidx = chooseOverload(funcs[fidx].name, args, fidx);   // 同名重载挑最匹配的

    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        perr("call too deep (%s)\n", nm.c_str());
        out = Variant(0LL);
        return true;
    }

    FuncDef *dfp = &funcs[fidx];   // deque 扩容不搬元素，指针一直有效；泛型会改指向单态化实例

    // 命名实参：按形参名重排到位，缺的走默认值
    std::vector<char> given;
    if (anyNamed)
    {
        std::vector<std::string> pnames;
        for (auto &p : dfp->params) pnames.push_back(p.second);
        if (!arrangeNamedArgs(nm, pnames, args, namedArgs, given, &argSlots, &namedSlots))
        {
            out = Variant();
            return true;
        }
    }

    // 泛型单态化：推断 T 的绑定，能推全就用（或建）这个类型组合的专用实例——
    // 同一个模板 + 同一组类型只特化一次，之后每次调用直接复用，不再重复替换 token。
    // 这样函数体里 T 也能当类型名用（T s = xs[0]）；推不全就保持动态版，只做一致性检查
    if (g_exec && !dfp->typeParams.empty())
    {
        TypeBind bnd;
        if (!targs.empty())          // 调用点写明了：first<int>(xs)
        {
            if (targs.size() != dfp->typeParams.size())
            {
                perr("%s takes %d type argument(s), but %d given\n", nm.c_str(),
                     (int)dfp->typeParams.size(), (int)targs.size());
                out = Variant();
                return true;
            }
            for (size_t k = 0; k < targs.size(); k++) bnd.put(dfp->typeParams[k], targs[k]);
        }
        std::string gerr = inferGenericArgs(*dfp, args, bnd);
        if (!gerr.empty())
        {
            perr("%s: %s\n", nm.c_str(), gerr.c_str());
            out = Variant();   // 类型都对不上，别再进函数体刷一堆 undefined var
            return true;
        }
        std::string consErr = checkTypeCons(dfp->typeCons, bnd);
        if (!consErr.empty())
        {
            perr("%s: %s\n", nm.c_str(), consErr.c_str());
            out = Variant();
            return true;
        }
        if (genericAllBound(*dfp, bnd))
        {
            std::string sig;
            sig.reserve(24);
            sig += std::to_string(fidx);
            std::string sfx;
            for (auto &tp : dfp->typeParams)
            {
                const std::string t = bnd.get(tp);
                sig += '|';
                sig += t;
                sfx += (sfx.empty() ? "<" : ",") + t;
            }
            sfx += ">";
            auto itc = g_specIndexOf.find(sig);
            if (itc == g_specIndexOf.end())
            {
                FuncDef inst = funcs[fidx];
                specializeFunc(inst, bnd);
                inst.name = funcs[fidx].name + sfx;   // 名字带类型后缀：错误信息 / --profile 里看得出是哪一份
                g_specInsts.push_back(std::move(inst));
                g_specIndexOf[sig] = g_specInsts.size() - 1;
                itc = g_specIndexOf.find(sig);
            }
            dfp = &g_specInsts[itc->second];
        }
        else if (targs.empty())
        {
            for (auto &tp : dfp->typeParams)
                if (!bnd.has(tp))
                {
                    perr("%s: cannot infer %s (no argument mentions it), pass it explicitly\n",
                         nm.c_str(), tp.c_str());
                    out = Variant();
                    return true;
                }
        }
    }
    const FuncDef &def = *dfp;

    // 含 yield 的函数：调用时只造一个生成器返回，函数体等第一次 next 才跑（惰性）
    if (g_exec && def.hasYield)
    {
        auto gs = std::make_shared<GenState>();
        gs->fname = def.name;
        gs->callLine = callLine;
        gs->body = def.body;          // 泛型已按调用点特化过
        gs->defers = def.defers;
        gs->retVoid = (def.retType == TOK_VOID);
        gs->modScopeVal = def.modScope;
        gs->modKey = def.modKey;
        gs->frame = buildFrame(def, args, anyNamed ? &given : nullptr);
        out = Variant(gs);
        return true;
    }

    std::vector<Var> fr = buildFrame(def, args, anyNamed ? &given : nullptr);
    frames.push_back(fr);
    frameLevel.push_back(false);   // 函数帧

    YieldScope __ys;   // 这个调用里的 yield 收集器

    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (def.retType == TOK_VOID);
    g_callStack.push_back({def.name, callLine});
    g_modScope.push_back(def.modScope);
    g_modCtx.push_back(def.modKey);
    ProfTimer __pt(def.name);
    runWithDefers(*this, def.body, def.defers, def.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();
    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;

    Variant ret(0LL);
    if (g_flow == FLOW_RETURN)
    {
        ret = g_retVal;
        g_flow = FLOW_NORMAL;
    }
    else g_flow = savedFlow;

    // 引用参数：把函数里改过的值写回调用方的变量
    for (size_t k = 0; k < def.byRef.size() && k < frames.back().size(); k++)
    {
        if (!def.byRef[k]) continue;
        if (k < argSlots.size() && argSlots[k])
            *argSlots[k] = varValue(frames.back()[k]);
        else if (g_exec)
            perr("argument %d of %s must be a variable (declared as type &name)\n", (int)k + 1, nm.c_str());
    }

    // 闭包状态：这次调用改过的捕获变量存回函数值，下次调用接着用
    if (!def.captured.empty())
    {
        DictT &cap = (dfp == &funcs[fidx]) ? funcs[fidx].captured : dfp->captured;
        for (auto &x : frames.back())
        {
            auto it = cap.find(x.name);
            if (it != cap.end()) it->second = varValue(x);
        }
    }

    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    // -> 类型：按声明的类型把返回值转一下
    ret = convByDecl(def.retType, ret, def.retNullable, def.retTypeName == "bool");
    if (def.hasRetFuncSig) checkRetFuncSig(ret, def.retFuncParams, nm);   // -> func(int) -> bool

    g_voidCall = ((def.retType == TOK_IDENT && def.retTypeName.empty()) || def.retType == TOK_VOID);   // 没写返回类型 / 写的 void = 空函数
    out = yieldResult(ret, __ys.buf);
    return true;
}

// ---------- 函数值调用：let g = func(x) { ... }; g(1) ----------
// current 指向 '('，参数在这里解析
Variant Parser::invokeFuncValue(const Variant &fv, bool &ok)
{
    ok = false;
    if (fv.tag != Variant::TAG_FUNC) return Variant(0LL);
    std::string nm = std::get<std::string>(fv.data);
    bool bound = isBoundKey(nm);
    size_t fidx = funcs.size();
    for (size_t i = 0; i < funcs.size(); i++)
        if (funcs[i].name == nm) { fidx = i; break; }
    if (!bound && fidx == funcs.size()) return Variant(0LL);
    ok = true;

    int callLine = current.line;
    advance();   // '('
    std::vector<Variant> args;
    std::vector<Variant *> argSlots;
    std::vector<std::pair<std::string, Variant>> namedArgs;   // g(b = 1)
    std::vector<Variant *> namedSlots;
    bool anyNamed = false;
    if (current.type != TOK_RPAREN)
    {
        auto takeArg = [&]() {
            std::string pn;
            if (namedAhead(pn))
            {
                advance(); advance();
                Variant *sl = peekArgSlot();
                namedArgs.push_back({pn, parseExpr()});
                namedSlots.push_back(sl);
                argSlots.push_back(nullptr);
                anyNamed = true;
                return;
            }
            if (current.type == TOK_IDENT)
            {
                Lexer::Snap s2 = lex.snapshot();
                Token tk2 = current;
                markRecord();
                std::string vn = current.strVal;
                advance();
                bool simple = (current.type == TOK_COMMA || current.type == TOK_RPAREN);
                lex.restore(s2);
                current = tk2;
                rollbackRecord();
                argSlots.push_back(simple ? findVarRef(vn) : nullptr);
            }
            else argSlots.push_back(nullptr);
            if (anyNamed) perr("positional argument cannot follow a named one (in %s(...))\n", nm.c_str());
            pushArg(args, &argSlots);
        };
        takeArg();
        while (current.type == TOK_COMMA) { advance(); if (isListCloseTok(current.type)) break; takeArg(); }
    }
    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("missing ) in function value call\n");

    if (!g_exec) return Variant(0LL);

    std::vector<char> given;
    // 命名实参重排：方法当值按方法形参名，函数值按函数形参名
    if (anyNamed)
    {
        const MethodDef *bmd = nullptr;
        if (bound)
        {
            std::string bowner;
            std::set<std::string> bseen;
            bmd = findMethodByNamed(g_boundMethods[nm].cls, g_boundMethods[nm].m, namedArgs, bowner, bseen);
        }
        if (bmd)
        {
            if (!arrangeNamedArgs(nm, paramNamesOfMethod(*bmd), args, namedArgs, given, &argSlots, &namedSlots)) return Variant(0LL);
        }
        else if (!bound && fidx < funcs.size())
        {
            std::vector<std::string> pnames;
            for (auto &p : funcs[fidx].params) pnames.push_back(p.second);
            if (!arrangeNamedArgs(nm, pnames, args, namedArgs, given, &argSlots, &namedSlots)) return Variant(0LL);
        }
        else
        {
            perr("%s does not take named arguments\n", nm.c_str());
            return Variant(0LL);
        }
    }

    // 方法当值：找回绑定时那个真实对象再调，字段改动会写回原对象
    if (bound)
    {
        BoundMethodRT bm = g_boundMethods[nm];
        Variant *selfPtr = nullptr;
        if (bm.livePtr && bm.livePtr->tag == Variant::TAG_OBJ &&
            std::get<ObjT>(bm.livePtr->data).type == bm.cls)
            selfPtr = bm.livePtr;
        if (!selfPtr && bm.live)
        {
            Var *root = findVarEntry(bm.varName);
            if (root)
            {
                Variant *cur = varSlot(*root);
                for (size_t pi = 0; pi < bm.path.size() && cur; pi++)
                    cur = elemRef(cur, bm.path[pi], false);
                if (cur && cur->tag == Variant::TAG_OBJ) selfPtr = cur;
            }
        }
        Variant selfCopy;
        if (!selfPtr)
        {
            selfCopy = bm.self;
            selfPtr = &selfCopy;
        }
        bool f2 = false;
        Variant r = callMethodOn(bm.cls, bm.m, selfPtr, args, f2, nullptr, anyNamed ? &given : nullptr);
        if (!f2 && g_exec) perr("%s has no method %s\n", bm.cls.c_str(), bm.m.c_str());
        if (!f2 && g_exec) perr("%s has no method %s\n", bm.cls.c_str(), bm.m.c_str());
        g_methodCall = true;
        return r;
    }

    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        perr("call too deep (%s)\n", nm.c_str());
        return Variant(0LL);
    }

    fidx = chooseOverload(funcs[fidx].name, args, fidx);

    FuncDef def = funcs[fidx];

    std::vector<Var> fr = buildFrame(def, args, anyNamed ? &given : nullptr);
    frames.push_back(fr);
    frameLevel.push_back(false);

    YieldScope __ys;   // 函数值调用里的 yield 收集器
    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (def.retType == TOK_VOID);
    g_callStack.push_back({def.name, callLine});
    g_modScope.push_back(def.modScope);
    g_modCtx.push_back(def.modKey);
    ProfTimer __pt(def.name);
    runWithDefers(*this, def.body, def.defers, def.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();
    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;

    Variant ret(0LL);
    if (g_flow == FLOW_RETURN)
    {
        ret = g_retVal;
        g_flow = FLOW_NORMAL;
    }
    else g_flow = savedFlow;

    // 引用参数写回
    for (size_t k = 0; k < def.byRef.size() && k < frames.back().size(); k++)
    {
        if (!def.byRef[k]) continue;
        if (k < argSlots.size() && argSlots[k])
            *argSlots[k] = varValue(frames.back()[k]);
    }

    // 闭包状态：这次调用改过的捕获变量存回函数值，下次调用接着用
    if (!def.captured.empty())
    {
        for (auto &x : frames.back())
        {
            auto it = funcs[fidx].captured.find(x.name);
            if (it != funcs[fidx].captured.end()) it->second = varValue(x);
        }
    }

    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    if (!def.retTypeName.empty())
    {
        g_voidCall = false;
        return yieldResult(ret, __ys.buf);
    }
    ret = convByDecl(def.retType, ret, def.retNullable, def.retTypeName == "bool");
    g_voidCall = (def.retType == TOK_IDENT || def.retType == TOK_VOID);
    return yieldResult(ret, __ys.buf);
}

// 管道 |> 用：实参已经算好，直接按函数值调用（不支持命名实参 / 引用参数写回）
Variant Parser::invokeFuncValueArgs(const Variant &fv, std::vector<Variant> &args, bool &ok)
{
    ok = false;
    if (fv.tag != Variant::TAG_FUNC) return Variant(0LL);
    std::string nm = std::get<std::string>(fv.data);
    size_t fidx = funcs.size();
    for (size_t i = 0; i < funcs.size(); i++)
        if (funcs[i].name == nm) { fidx = i; break; }
    if (fidx == funcs.size()) return Variant(0LL);
    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        perr("call too deep (%s)\n", nm.c_str());
        return Variant(0LL);
    }
    fidx = chooseOverload(funcs[fidx].name, args, fidx);
    FuncDef def = funcs[fidx];
    std::vector<Var> fr = buildFrame(def, args, nullptr);
    frames.push_back(fr);
    frameLevel.push_back(false);

    YieldScope __ys;
    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (def.retType == TOK_VOID);
    g_callStack.push_back({def.name, 0});
    g_modScope.push_back(def.modScope);
    g_modCtx.push_back(def.modKey);
    runWithDefers(*this, def.body, def.defers, def.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();
    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;

    Variant ret(0LL);
    if (g_flow == FLOW_RETURN) { ret = g_retVal; g_flow = FLOW_NORMAL; }
    else g_flow = savedFlow;

    if (!def.captured.empty())
        for (auto &x : frames.back())
        {
            auto it = funcs[fidx].captured.find(x.name);
            if (it != funcs[fidx].captured.end()) it->second = varValue(x);
        }
    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    ret = convByDecl(def.retType, ret, def.retNullable, def.retTypeName == "bool");
    g_voidCall = (def.retType == TOK_IDENT || def.retType == TOK_VOID);
    ok = true;
    return yieldResult(ret, __ys.buf);
}

// limit(x --> a, 表达式)：把表达式包成匿名 lambda，左右采样 + 一阶外推
Variant Parser::parseLimit()
{
    // 进来时 'limit' 和 '(' 已经吃掉
    if (current.type != TOK_IDENT)
    {
        if (g_exec) perr("limit needs a variable name, e.g. limit(x --> 2, x*x)\n");
        return Variant(0.0);
    }
    std::string vn = current.strVal;
    advance();
    if (current.type != TOK_LIMITARROW)
    {
        if (g_exec) perr("limit needs --> for the approach, e.g. limit(x --> 2, x*x)\n");
        return Variant(0.0);
    }
    advance();

    // 趋近目标：支持 inf / -inf / +inf，其余按表达式求值
    bool atInf = false, atNegInf = false;
    Variant target(0.0);
    auto isInfName = [&](const Token &t) {
        return t.type == TOK_IDENT && (t.strVal == "inf" || t.strVal == "INF" || t.strVal == "Infinity");
    };
    if (isInfName(current))
    {
        atInf = true;
        advance();
    }
    else if (current.type == TOK_MINUS || current.type == TOK_PLUS)
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        bool neg = (current.type == TOK_MINUS);
        advance();
        if (isInfName(current))
        {
            atInf = true;
            atNegInf = neg;
            advance();
        }
        else
        {
            lex.restore(s0);
            current = t0;
            rollbackRecord();
            target = parseExpr();
        }
    }
    else
    {
        target = parseExpr();
    }

    if (current.type != TOK_COMMA)
    {
        if (g_exec) perr("limit needs a comma: limit(x --> 2, expression)\n");
        return Variant(0.0);
    }
    advance();

    // 函数体 = return 表达式;，录成 token 供反复求值
    FuncDef fd;
    static int limSeq = 0;
    char nmbuf[64];
    snprintf(nmbuf, sizeof(nmbuf), "__limit%d", limSeq++);
    fd.name = nmbuf;
    fd.params.push_back({TOK_IDENT, vn});
    fd.paramTypeName.push_back("");
    fd.byRef.push_back(false);
    fd.hasDefault.push_back(false);
    fd.defaults.push_back(Variant(0LL));
    fd.defaultToks.push_back(std::vector<Token>());
    fd.paramNames.push_back(vn);
    fd.paramNullable.push_back(0);

    bool savedExec = g_exec;
    bool savedRec = lex.recording;
    lex.recFrames.push_back(&fd.body);
    lex.recording = true;
    g_exec = false;
    fd.body.push_back(Token(TOK_RETURN));
    parseExpr();
    lex.recording = savedRec;
    lex.recFrames.pop_back();
    g_exec = savedExec;

    if (current.type == TOK_RPAREN) advance();
    else if (g_exec) perr("limit missing )\n");

    if (g_exec)
    {
        auto capOne = [&](Var &x) {
            if (fd.capBox.find(x.name) != fd.capBox.end()) return;
            if (!x.box) x.box = std::make_shared<Variant>(x.val);
            fd.capBox[x.name] = x.box;
        };
        for (int f = (int)frames.size() - 1; f >= 0; f--)
            for (auto &x : frames[f]) capOne(x);
        for (auto &x : scope) capOne(x);
    }
    funcs.push_back(fd);

    Variant fnv = Variant::makeFunc(fd.name);
    auto at = [&](double t) -> double {
        std::vector<Variant> aa;
        aa.push_back(Variant(t));
        bool ok2 = false;
        Variant r = invokeFuncValueArgs(fnv, aa, ok2);
        if (!ok2) return std::nan("");
        return toDouble(r);
    };
    auto fmtNum = [&](double v) {
        char b[64];
        snprintf(b, sizeof(b), "%.10g", v);
        return std::string(b);
    };

    if (atInf || atNegInf)
    {
        double dir = atNegInf ? -1.0 : 1.0;
        double prev = 0.0, last = 0.0;
        for (int k = 0; k <= 6; k++)
        {
            prev = last;
            last = at(dir * std::pow(10.0, 3 + k));
            if (!std::isfinite(last))
            {
                if (g_exec) perr("the limit goes to infinity\n");
                return Variant(0.0);
            }
        }
        if (std::abs(last) < 1e-7)
        {
            last = 0.0;
        }
        else if (std::abs(last) > 1.0 && std::abs(last - prev) > 1e-3 * std::abs(last) + 1e-9)
        {
            if (g_exec) perr("the limit goes to infinity\n");
            return Variant(0.0);
        }
        return Variant(last);
    }

    double tgt = toDouble(target);
    if (!std::isfinite(tgt))
    {
        if (g_exec) perr("limit target is not a finite number\n");
        return Variant(0.0);
    }
    double vL0 = at(tgt - 1e-4), vR0 = at(tgt + 1e-4);
    double vL1 = at(tgt - 1e-5), vR1 = at(tgt + 1e-5);
    if (!std::isfinite(vL0) || !std::isfinite(vR0))
    {
        if (g_exec) perr("the limit goes to infinity\n");
        return Variant(0.0);
    }
    if (!std::isfinite(vL1) || !std::isfinite(vR1)) { vL1 = vL0; vR1 = vR0; }
    double vL = (10.0 * vL1 - vL0) / 9.0;
    double vR = (10.0 * vR1 - vR0) / 9.0;
    double scale = std::max(1.0, std::max(std::abs(vL), std::abs(vR)));
    if (std::abs(vL - vR) > 1e-6 * scale)
    {
        if (g_exec)
        {
            std::string a = fmtNum(vL), b = fmtNum(vR);
            perr("left and right limits differ (left %s, right %s)\n", a.c_str(), b.c_str());
        }
        return Variant(0.0);
    }
    double v = (vL + vR) / 2.0;
    if (std::abs(v) < 1e-9) v = 0.0;
    double r0 = std::round(v);
    if (std::abs(v - r0) < 1e-8 * scale) v = r0;
    return Variant(v);
}
// def f(x) = 表达式：注册成一个普通函数（body = return 表达式;）
void Parser::parseDefFunc()
{
    advance();                                    // def
    std::string fname = current.strVal;
    advance();                                    // 函数名
    advance();                                    // '('
    FuncDef fd;
    fd.name = fname;
    bool first = true;
    while (current.type != TOK_RPAREN && current.type != TOK_EOF)
    {
        if (!first && current.type == TOK_COMMA) advance();
        if (current.type != TOK_IDENT)
        {
            if (g_exec) perr("need a param name in def\n");
            return;
        }
        std::string pn = current.strVal;
        advance();
        fd.params.push_back({TOK_IDENT, pn});
        fd.paramTypeName.push_back("");
        fd.byRef.push_back(false);
        fd.hasDefault.push_back(false);
        fd.defaults.push_back(Variant(0LL));
        fd.defaultToks.push_back(std::vector<Token>());
        fd.paramNames.push_back(pn);
        fd.paramNullable.push_back(0);
        first = false;
    }
    if (current.type == TOK_RPAREN) advance();
    else
    {
        if (g_exec) perr("def missing )\n");
        return;
    }
    if (current.type != TOK_EQ)
    {
        if (g_exec) perr("def needs '=' before the expression, e.g. def f(x) = x*x\n");
        return;
    }
    advance();

    bool savedExec = g_exec;
    bool savedRec = lex.recording;
    lex.recFrames.push_back(&fd.body);
    lex.recording = true;
    g_exec = false;
    fd.body.push_back(Token(TOK_RETURN));
    parseExpr();
    lex.recording = savedRec;
    lex.recFrames.pop_back();
    g_exec = savedExec;
    if (current.type == TOK_SEMI) advance();

    if (g_exec)
    {
        auto capOne = [&](Var &x) {
            if (fd.capBox.find(x.name) != fd.capBox.end()) return;
            if (!x.box) x.box = std::make_shared<Variant>(x.val);
            fd.capBox[x.name] = x.box;
        };
        for (int f = (int)frames.size() - 1; f >= 0; f--)
            for (auto &x : frames[f]) capOne(x);
        for (auto &x : scope) capOne(x);
        // 同名旧定义先删掉，后定义覆盖前定义
        for (size_t i = 0; i < funcs.size(); i++)
        {
            if (funcs[i].name == fname) { funcs.erase(funcs.begin() + (long long)i); break; }
        }
    }
    funcs.push_back(fd);
}
void Parser::parseFor()
{
    // 循环自带一层作用域：循环变量、体内新声明的变量都活在这里，出了循环就没了
    // （也让循环里创建的闭包能按值捕获到「当轮」的循环变量）
    struct LoopScope
    {
        LoopScope() { frames.push_back({}); frameLevel.push_back(true); }
        ~LoopScope() { frames.pop_back(); frameLevel.pop_back(); }
    } loopScope;
    bool outer = g_exec;
    std::string myLabel = g_pendingLabel;
    g_pendingLabel.clear();
    bool forceForeach = (current.type == TOK_FOREACH);
    advance();   // 吃掉 for / foreach

    // init 段可以为空：for ; ; / for , , 都等价于死循环 while 1
    bool hasInit = !(current.type == TOK_COMMA || current.type == TOK_SEMI);
    TokenType declType = TOK_IDENT;   // 没写类型就当 IDENT（typedByDecl 原样返回）
    std::string name;

    if (!hasInit && forceForeach)
    {
        perr("need a var name after foreach\n");
        return;
    }

    bool exprInit = false;            // for ++i, cond, step：init 是一句表达式，不是声明
    if (hasInit)
    {
        if (current.type == TOK_PLUSPLUS || current.type == TOK_MINUSMINUS)
        {
            exprInit = true;
            parseExpr();
        }
        else
        {
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR)
        {
            declType = current.type;
            advance();
        }
        // foreach T a in ...：允许在变量前写类型（T 这类泛型参数、类名都行）
        bool varTaken = false;
        if (forceForeach && current.type == TOK_IDENT)
        {
            Lexer::Snap tSnap = lex.snapshot();
            Token tType = current;
            advance();
            if (current.type == TOK_IDENT)
            {
                Token tVar = current;
                advance();
                if (current.type == TOK_IN || current.type == TOK_COMMA)
                {
                    declType = TOK_IDENT;      // 类型只作提示，不参与元素类型检查
                    name = tVar.strVal;
                    varTaken = true;
                }
                else { lex.restore(tSnap); current = tType; }
            }
            else { lex.restore(tSnap); current = tType; }
        }
        if (!varTaken)
        {
            if (current.type != TOK_IDENT)
            {
                perr("need a var name after for\n");
                return;
            }
            name = current.strVal;
            advance();
        }
        }
    }

    // for i, v in arr：两个变量时，第一个是下标、第二个是元素
    bool hasIdx = false;
    std::string idxName;
    TokenType idxType = TOK_IDENT;
    if (hasInit && !exprInit && current.type == TOK_COMMA)
    {
        advance();
        hasIdx = true;
        idxName = name;
        idxType = declType;
        declType = TOK_IDENT;
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR)
        {
            declType = current.type;
            advance();
        }
        if (current.type != TOK_IDENT)
        {
            perr("need a var name after ','\n");
            return;
        }
        name = current.strVal;
        advance();
    }

    // ================= foreach var in 容器 =================
    if (hasInit && !exprInit && (forceForeach || current.type == TOK_IN))
    {
        if (current.type != TOK_IN)
        {
            perr("need 'in' after foreach var\n");
            return;
        }
        advance();

        // 容器表达式：开始时求值一次；也支持区间 0..n / 0..=n
        // 区间已由 parseExpr 当场展开成数组，这里只留旧的兜底路径
        Variant cont = parseExpr();
        bool isRange = (current.type == TOK_DOTDOT || current.type == TOK_DOTDOTEQ);
        bool rangeIncl = (current.type == TOK_DOTDOTEQ);
        Variant rangeEnd(0LL);
        if (isRange)
        {
            advance();
            rangeEnd = parseExpr();
        }

        // 区间可带步长：0..10 step 2 / 10..0 step -2；不给就按方向自动 ±1
        long long stepVal = 1;
        bool hasStep = false;
        if (isRange && current.type == TOK_IDENT && current.strVal == "step")
        {
            advance();
            hasStep = true;
            stepVal = toInt(parseExpr());
            if (stepVal == 0)
            {
                if (g_exec) perr("range step cannot be 0\n");
                stepVal = 1;
            }
        }

        if (isRange)
        {
            // 区间当场展开成数组：0..n 右开，0..=n 右闭
            long long s0 = toInt(cont);
            long long e0 = toInt(rangeEnd);
            if (!hasStep && s0 > e0) stepVal = -1;
            if (rangeIncl) e0 += (stepVal > 0 ? 1 : -1);
            long long total = (e0 > s0) ? (e0 - s0) : (s0 - e0);
            long long steps = (total + (stepVal > 0 ? stepVal : -stepVal) - 1) / (stepVal > 0 ? stepVal : -stepVal);
            if (steps > 1000000)
            {
                if (g_exec) perr("range too large (%lld)\n", steps);
                e0 = s0;
            }
            ArrayT seq;
            if (stepVal > 0)
                for (long long k = s0; k < e0; k += stepVal) seq.push_back(Variant(k));
            else
                for (long long k = s0; k > e0; k += stepVal) seq.push_back(Variant(k));
            cont = Variant(seq);
        }

        // 快照一次：body 里改容器（remove / push / clear）不会让遍历错位
        Variant iterSrc = cont;
        // for x in 对象：类里写了 iter() 就迭代它的返回值（数组 / 字符串 / 字典 / 生成器，最多 8 层）
        // hold 必须活到本次遍历结束：iter() 返回生成器时，fiber 的栈上还指着 this 那块自存
        // （曾用栈上临时 self，macOS 上直接段错误）
        std::vector<std::shared_ptr<Variant>> hold;
        if (iterSrc.tag == Variant::TAG_OBJ)
        {
            Variant cur = iterSrc;
            for (int guard = 0; guard < 8; ++guard)
            {
                std::string ccls = std::get<ObjT>(cur.data).type;
                hold.push_back(std::make_shared<Variant>(cur));
                Variant *self = hold.back().get();
                std::vector<Variant> noArgs;
                bool found = false;
                Variant got = callMethodOn(ccls, "iter", self, noArgs, found, nullptr, nullptr);
                if (!found) break;
                if (got.tag == Variant::TAG_OBJ && std::get<ObjT>(got.data).type == ccls) break;   // 自返回：防死循环
                cur = got;
                if (cur.tag != Variant::TAG_OBJ) break;
            }
            if (cur.tag == Variant::TAG_ARRAY || cur.tag == Variant::TAG_STR ||
                cur.tag == Variant::TAG_DICT || cur.tag == Variant::TAG_GEN)
                iterSrc = cur;
        }
        if (iterSrc.tag == Variant::TAG_ARRAY) iterSrc = Variant(arrCopy(iterSrc));
        else if (iterSrc.tag == Variant::TAG_DICT) iterSrc = Variant(dictCopy(iterSrc));

        bool brace;
        if (current.type == TOK_COLON) brace = false;
        else if (current.type == TOK_LBRACE) brace = true;
        else
        {
            perr("need ':' or '{' after foreach ... in ...\n");
            return;
        }

        // 生成器：边取边跑（真惰性），不预先展开成数组
        if (iterSrc.tag == Variant::TAG_GEN)
        {
            std::shared_ptr<GenState> gs = std::get<std::shared_ptr<GenState>>(iterSrc.data);
            advance();   // 吃掉 ':' / '{'

            bool hasFirst = outer && genNext(gs);
            if (hasFirst)
            {
                if (hasIdx) declareLocal(idxName, typedByDecl(idxType, Variant(0LL)));
                declareLocal(name, typedByDecl(declType, gs->value));
            }

            std::vector<Token> bodyToks;
            bool savedRec2 = lex.recording;
            g_loopDepth++;   // 第一轮就地执行，体里的 break/continue 要算数
            lex.recFrames.push_back(&bodyToks);
            lex.recording = true;
            if (brace) parseBraceBody(hasFirst);
            else parseSuite(hasFirst);
            lex.recFrames.pop_back();
            lex.recording = savedRec2;
            g_loopDepth--;

            std::vector<Token> elseToks;
            bool hasElse = parseLoopElse(elseToks);

            if (!outer) return;
            if (g_flow == FLOW_RETURN) return;
            if (g_flow == FLOW_BREAK)
            {
                if (flowPassesOut(myLabel)) return;
                g_breakLabel.clear();
                g_flow = FLOW_NORMAL;
                return;
            }
            g_flow = FLOW_NORMAL;

            bool broke = false;
            long long idxNo = 1;
            g_loopDepth++;
            while (genNext(gs))
            {
                if (hasIdx) refreshLoopBox(idxName);
                refreshLoopBox(name);
                if (hasIdx) declareLocal(idxName, typedByDecl(idxType, Variant(idxNo)));
                declareLocal(name, typedByDecl(declType, gs->value));
                idxNo++;
                execTokenBlock(bodyToks);
                if (g_flow == FLOW_RETURN) break;
                if (g_flow == FLOW_BREAK)
                {
                    if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
                    g_breakLabel.clear();
                    g_flow = FLOW_NORMAL;
                    broke = true;
                    break;
                }
                if (g_flow == FLOW_CONTINUE)
                {
                    if (flowPassesOut(myLabel)) break;
                    g_breakLabel.clear();
                    g_flow = FLOW_NORMAL;
                }
            }
            g_loopDepth--;
            if (hasElse && !broke && g_flow == FLOW_NORMAL) execTokenBlock(elseToks);
            return;
        }

        int count = 0;
        if (iterSrc.tag == Variant::TAG_ARRAY) count = (int)arrOf(iterSrc).size();
        else if (iterSrc.tag == Variant::TAG_STR) count = utf8Len(std::get<std::string>(iterSrc.data));
        else if (iterSrc.tag == Variant::TAG_DICT) count = (int)dictOf(iterSrc).size();
        else if (g_exec) perr("foreach needs an array, dict, a string or an object with iter()\n");

        advance();   // 吃掉 ':' / '{'

        bool runFirst = outer && count > 0;
        Variant firstElem(0LL);
        Variant firstIdx(0LL);
        if (runFirst)
        {
            foreachPair(iterSrc, 0, hasIdx, firstIdx, firstElem);
            if (hasIdx) declareLocal(idxName, typedByDecl(idxType, firstIdx));
            declareLocal(name, typedByDecl(declType, firstElem));
        }

        g_loopDepth++;   // 第一轮是就地执行，体里的 break/continue 要算数
        std::vector<Token> bodyToks;
        bool savedRec2 = lex.recording;
        lex.recFrames.push_back(&bodyToks);
        lex.recording = true;
        if (brace) parseBraceBody(runFirst);
        else parseSuite(runFirst);
        lex.recFrames.pop_back();
        lex.recording = savedRec2;
        g_loopDepth--;

        std::vector<Token> elseToks;
        bool hasElse = parseLoopElse(elseToks);

        if (!outer) return;   // 不执行的分支里，只解析一遍
        if (g_flow == FLOW_RETURN) return;
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) return;
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            return;          // break 出来的不跑 else
        }
        g_flow = FLOW_NORMAL;

        bool broke = false;
        g_loopDepth++;
        for (int i = 1; i < count; i++)
        {
            Variant c2 = iterSrc;

            Variant elem(0LL);
            Variant idx(0LL);
            foreachPair(c2, i, hasIdx, idx, elem);
            if (hasIdx) refreshLoopBox(idxName);
            refreshLoopBox(name);
            if (hasIdx) declareLocal(idxName, typedByDecl(idxType, idx));
            declareLocal(name, typedByDecl(declType, elem));

            execTokenBlock(bodyToks);
            if (g_flow == FLOW_RETURN) break;
            if (g_flow == FLOW_BREAK)
            {
                if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
                g_breakLabel.clear();
                g_flow = FLOW_NORMAL;
                broke = true;
                break;
            }
            if (g_flow == FLOW_CONTINUE)
            {
                if (flowPassesOut(myLabel)) break;
                g_breakLabel.clear();
                g_flow = FLOW_NORMAL;
            }
        }
        g_loopDepth--;
        if (hasElse && !broke && g_flow == FLOW_NORMAL)
            execTokenBlock(elseToks);
        return;
    }

    // ================= for init , cond , step =================
    if (hasInit && !exprInit)
    {
        if (current.type != TOK_EQ)
        {
            perr("need '=' after for var\n");
            return;
        }
        advance();
        Variant initVal = parseExpr();
        if (outer)
        {
            // 不写类型（for n = 0）时，若外层已有同名变量，就复用/改写它，
            // 而不是在循环作用域里新开一个把外层遮住
            bool reused = false;
            if (declType == TOK_IDENT)
            {
                for (int f = (int)frames.size() - 2; f >= 0 && !reused; f--)
                {
                    for (auto &x : frames[f])
                        if (x.name == name) { varAssign(x, initVal); reused = true; break; }
                    if (!frameLevel[f]) break;
                }
                if (!reused)
                    for (auto &x : scope)
                        if (x.name == name) { varAssign(x, initVal); reused = true; break; }
            }
            if (!reused) declareLocal(name, typedByDecl(declType, initVal));
        }
    }

    if (current.type == TOK_COMMA || current.type == TOK_SEMI) advance();
    else { perr("need ',' or ';' after for init\n"); return; }

    // 条件：可以为空（空 = 恒真）
    bool hasCond = !(current.type == TOK_COMMA || current.type == TOK_SEMI);
    std::vector<Token> condToks;
    Variant cond(1LL);
    if (hasCond)
    {
        bool savedRec = lex.recording;
        lex.recFrames.push_back(&condToks);
        lex.recording = true;
        cond = parseExpr();
        lex.recFrames.pop_back();
        lex.recording = savedRec;
    }

    if (current.type == TOK_COMMA || current.type == TOK_SEMI) advance();
    else { perr("need ',' or ';' after for condition\n"); return; }

    // step：可以为空；只解析不执行，录下来每轮重放
    bool hasStep = !(current.type == TOK_COLON || current.type == TOK_LBRACE);
    std::vector<Token> stepToks;
    if (hasStep)
    {
        bool savedRec2 = lex.recording;
        bool savedExec = g_exec;
        lex.recFrames.push_back(&stepToks);
        lex.recording = true;
        g_exec = false;
        parseStmt();
        g_exec = savedExec;
        lex.recFrames.pop_back();
        lex.recording = savedRec2;
    }

    bool brace;
    if (current.type == TOK_COLON) brace = false;
    else if (current.type == TOK_LBRACE) brace = true;
    else { perr("need ':' or '{' after for header\n"); return; }

    bool runFirst = outer && isTruthy(cond);
    advance();   // 吃掉 ':' / '{'

    g_loopDepth++;
    std::vector<Token> bodyToks;
    bool savedRec3 = lex.recording;
    lex.recFrames.push_back(&bodyToks);
    lex.recording = true;
    if (brace) parseBraceBody(runFirst);
    else parseSuite(runFirst);
    lex.recFrames.pop_back();
    lex.recording = savedRec3;
    g_loopDepth--;

    std::vector<Token> elseToks;
    bool hasElse = parseLoopElse(elseToks);

    if (!outer) return;
    if (g_flow == FLOW_RETURN) return;
    if (g_flow == FLOW_BREAK)
    {
        if (flowPassesOut(myLabel)) return;
        g_breakLabel.clear();
        g_flow = FLOW_NORMAL;
        return;          // break 出来的不跑 else
    }
    g_flow = FLOW_NORMAL;

    bool broke = false;
    g_loopDepth++;
    // 三个回放用的 Lexer 只在进循环前建一次，每轮只重置下标复用：
    // 每轮新建 Lexer（容器分配）在百万级循环里是主要开销
    Lexer stepLex("");
    stepLex.replayMode = true;
    stepLex.replaySrc = &stepToks;
    Lexer condLex("");
    condLex.replayMode = true;
    condLex.replaySrc = &condToks;
    Lexer bodyLex("");
    bodyLex.replayMode = true;
    bodyLex.replaySrc = &bodyToks;

    // 循环体只有一条简单语句时，进循环前编译成后缀指令，每轮直接求值
    FastBodyPlan fBody = analyzeFastBody(bodyToks);
    int fBodyCrashes = 0;

    // ---- 标准计数循环快路径 ---------------------------------------------------
    // 每轮把条件 "i < n" 和步进 "i++" 重新走一遍词法→语法→求值链，是空循环
    // 3.7µs/轮（30 万轮 1.1s）的主因。这里只认最简单、确定无副作用的形式：
    //   条件：IDENT  ( < <= > >= == != )  ( 数字 | 另一个变量 )
    //   步进：IDENT ++ / IDENT --
    // 形态不匹配，或运行时值不是普通 int/float（dec、big、bool、对象…），
    // 当轮就整条退回原来的解析路径，语义与之前完全一致。
    int fCondOp = 0;                 // 0=不走快路径；1 < 2 <= 3 > 4 >= 5 == 6 !=
    std::string fCondRhsVar;
    Variant fCondRhsNum(0LL);
    bool fCondRhsConst = false;
    if (hasCond && condToks.size() == 3 && condToks[0].type == TOK_IDENT && condToks[0].strVal == name)
    {
        TokenType cop = condToks[1].type;
        if (cop == TOK_LT) fCondOp = 1;
        else if (cop == TOK_LE) fCondOp = 2;
        else if (cop == TOK_GT) fCondOp = 3;
        else if (cop == TOK_GE) fCondOp = 4;
        else if (cop == TOK_EQEQ) fCondOp = 5;
        else if (cop == TOK_NEQ) fCondOp = 6;
        if (fCondOp)
        {
            const Token &r = condToks[2];
            if (r.type == TOK_IDENT) fCondRhsVar = r.strVal;
            else if (r.type == TOK_NUMBER)
            {
                fCondRhsConst = true;
                fCondRhsNum = r.hasInt ? Variant(r.intVal) : Variant(r.numberVal);
            }
            else fCondOp = 0;        // 右值不是简单数字/变量：整条退回慢路径
        }
    }
    int fStep = 0;                   // 1 = ++, 2 = --
    if (hasStep && stepToks.size() == 2 && stepToks[0].type == TOK_IDENT && stepToks[0].strVal == name &&
        (stepToks[1].type == TOK_PLUSPLUS || stepToks[1].type == TOK_MINUSMINUS))
        fStep = (stepToks[1].type == TOK_PLUSPLUS) ? 1 : 2;

    while (true)
    {
        if (hasStep)
        {
            bool stepped = false;
            if (fStep)
            {
                Var *e = findVarEntry(name);
                Variant *slot = e ? varSlot(*e) : nullptr;
                if (slot && !slot->isBool &&
                    (slot->tag == Variant::TAG_INT || slot->tag == Variant::TAG_FLOAT))
                {
                    if (slot->tag == Variant::TAG_INT)
                        *slot = Variant(std::get<long long>(slot->data) + (fStep == 1 ? 1 : -1));
                    else
                        *slot = Variant(std::get<double>(slot->data) + (fStep == 1 ? 1.0 : -1.0));
                    stepped = true;
                }
            }
            if (!stepped) { stepLex.replayIdx = 0; execTokenBlockWith(stepLex); }   // continue 也会落到这里（先做 step 再判条件）
        }
        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            broke = true;
            break;
        }
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
        }
        g_flow = FLOW_NORMAL;

        if (hasCond)
        {
            bool condDone = false;
            if (fCondOp)
            {
                Var *le = findVarEntry(name);
                Variant *ls = le ? varSlot(*le) : nullptr;
                const Variant *rs = nullptr;
                if (fCondRhsConst) rs = &fCondRhsNum;
                else
                {
                    Var *re = findVarEntry(fCondRhsVar);
                    rs = re ? varSlot(*re) : nullptr;
                }
                if (ls && rs && !ls->isBool && !rs->isBool &&
                    (ls->tag == Variant::TAG_INT || ls->tag == Variant::TAG_FLOAT) &&
                    (rs->tag == Variant::TAG_INT || rs->tag == Variant::TAG_FLOAT))
                {
                    if (ls->tag == Variant::TAG_INT && rs->tag == Variant::TAG_INT)
                    {
                        long long a = std::get<long long>(ls->data);
                        long long b = std::get<long long>(rs->data);
                        bool t = (fCondOp == 1) ? (a < b) : (fCondOp == 2) ? (a <= b) :
                                 (fCondOp == 3) ? (a > b) : (fCondOp == 4) ? (a >= b) :
                                 (fCondOp == 5) ? (a == b) : (a != b);
                        condDone = true;
                        if (!t) break;
                    }
                    else
                    {
                        double a = (ls->tag == Variant::TAG_INT) ? (double)std::get<long long>(ls->data)
                                                                : std::get<double>(ls->data);
                        double b = (rs->tag == Variant::TAG_INT) ? (double)std::get<long long>(rs->data)
                                                                : std::get<double>(rs->data);
                        bool t = (fCondOp == 1) ? (a < b) : (fCondOp == 2) ? (a <= b) :
                                 (fCondOp == 3) ? (a > b) : (fCondOp == 4) ? (a >= b) :
                                 (fCondOp == 5) ? (a == b) : (a != b);
                        condDone = true;
                        if (!t) break;
                    }
                }
            }
            if (!condDone)
            {
                condLex.replayIdx = 0;
                Parser cp(condLex);
                if (!isTruthy(cp.parseExpr())) break;
            }
        }

        refreshLoopBox(name);
        if (fBody.ok && execFastBody(fBody)) { /* 快路径已执行 */ }
        else
        {
            fBodyCrashes++;
            if (fBodyCrashes > 3) fBody.ok = false;   // 中间形态变了，就别再试了
            bodyLex.replayIdx = 0;
            execTokenBlockWith(bodyLex);
        }
        if (g_flow == FLOW_RETURN) break;
        if (g_flow == FLOW_BREAK)
        {
            if (flowPassesOut(myLabel)) { g_loopDepth--; return; }
            g_breakLabel.clear();
            g_flow = FLOW_NORMAL;
            broke = true;
            break;
        }
        if (g_flow == FLOW_CONTINUE)
        {
            if (flowPassesOut(myLabel)) break;
            g_breakLabel.clear();
        }
        g_flow = FLOW_NORMAL;
    }
    g_loopDepth--;
    if (hasElse && !broke && g_flow == FLOW_NORMAL)
        execTokenBlock(elseToks);
}

void Parser::parseIf(bool alreadyTaken)
{
    advance();   // 吃掉 if
    // if let a = expr：expr 不是 null 才进，并把值绑到 a（else / elif 照常用）
    bool isLet = false;
    std::string letName;
    if (current.type == TOK_LET || current.type == TOK_VAR)
    {
        advance();
        if (current.type != TOK_IDENT)
        {
            perr("need a name after if let\n");
            return;
        }
        letName = current.strVal;
        advance();
        if (current.type != TOK_EQ)
        {
            perr("need '=' after if let name\n");
            return;
        }
        advance();
        isLet = true;
    }
    Variant cond = parseExpr();
    bool condTrue;
    if (isLet)
    {
        condTrue = (cond.tag != Variant::TAG_NULL);
        if (condTrue && g_exec) declareLocal(letName, cond);
    }
    else condTrue = isTruthy(cond);
    bool taken = !alreadyTaken && condTrue && g_exec;
    bool anyTaken = taken || alreadyTaken;

    if (current.type == TOK_COLON)
    {
        advance();
        parseSuite(taken);
    }
    else if (current.type == TOK_LBRACE)
    {
        parseBraceSuite(taken);
    }
    else
    {
        perr("need ':' or '{' after if condition\n");
        return;
    }
    if (g_flow != FLOW_NORMAL) anyTaken = true;   // 命中的分支里 break/continue 了

    // elif 链
    while (true)
    {
        skipSeparators();
        if (current.type == TOK_ELIF)
        {
            advance();
            Variant c2 = parseExpr();
            bool t2 = !anyTaken && g_exec && isTruthy(c2);
            anyTaken = anyTaken || t2;

            if (current.type == TOK_COLON) { advance(); parseSuite(t2); }
            else if (current.type == TOK_LBRACE) parseBraceSuite(t2);
            else { perr("need ':' or '{' after elif condition\n"); return; }
            if (g_flow != FLOW_NORMAL) anyTaken = true;   // 分支里 break/continue 了，后面的分支不再跑
            continue;
        }
        if (current.type == TOK_ELSE)
        {
            advance();
            bool t3 = !anyTaken && g_flow == FLOW_NORMAL;
            if (current.type == TOK_IF)          // else if：当成嵌套 if，把已命中状态带下去
            {
                parseIf(!t3);
                return;
            }
            if (current.type == TOK_COLON) { advance(); parseSuite(t3); }
            else if (current.type == TOK_LBRACE) parseBraceSuite(t3);
            else perr("need ':' or '{' after else\n");
        }
        break;
    }
}

// 标准运算符 token → 符号串（operator 定义时兜底用：万一 rawOpNext 被探测消耗掉了）
static std::string stdOpTokenSym(TokenType t)
{
    switch (t)
    {
        case TOK_PLUS: return "+";
        case TOK_MINUS: return "-";
        case TOK_STAR: return "*";
        case TOK_SLASH: return "/";
        case TOK_PERCENT: return "%";
        case TOK_POW: return "**";
        case TOK_EQEQ: return "==";
        case TOK_NEQ: return "!=";
        case TOK_LT: return "<";
        case TOK_GT: return ">";
        case TOK_LE: return "<=";
        case TOK_GE: return ">=";
        case TOK_AND: return "&&";
        case TOK_OR: return "||";
        case TOK_BITAND: return "&";
        case TOK_BITOR: return "|";
        case TOK_XOR: return "^";
        case TOK_TILDE: return "~";
        case TOK_NOT: return "!";
        case TOK_SHL: return "<<";
        case TOK_SHR: return ">>";
        case TOK_NULLCOALESCE: return "??";
        default: return "";
    }
}

// operator+ (int a, int b) -> int { ... }
// operator-(P a) -> P { ... }            一元
// operator%% (int a, int b) -> int { ... }  全新的符号（先定义后使用）
void Parser::parseOperatorDef()
{
    advance();   // 吃掉 operator
    std::string sym;
    bool ateSym = false;
    if (current.type == TOK_USEROP) sym = current.strVal;
    else if (current.type == TOK_LBRACK)
    {
        // operator[]：下标重载，符号是 "[]"
        advance();
        if (current.type != TOK_RBRACK)
        {
            perr("need ']' to make operator[]\n");
            return;
        }
        advance();
        sym = "[]";
        ateSym = true;
    }
    else if (current.type == TOK_LPAREN)
    {
        // operator()：调用重载，符号是 "()"；后面紧跟的 '(' 才是形参列表
        advance();
        if (current.type != TOK_RPAREN)
        {
            perr("need ')' to make operator()\n");
            return;
        }
        advance();
        sym = "()";
        ateSym = true;
    }
    else sym = stdOpTokenSym(current.type);
    if (sym.empty())
    {
        perr("need an operator symbol after operator\n");
        return;
    }
    int symLine = current.line;
    if (!ateSym) advance();

    FuncDef fd;
    if (current.type != TOK_LPAREN)
    {
        perr("need '(' after operator %s\n", sym.c_str());
        return;
    }
    advance();

    while (current.type != TOK_RPAREN)
    {
        TokenType t = TOK_IDENT;
        std::string ptd;
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR)
        {
            t = current.type;
            ptd = parseTypeDesc();
        }
        else if (current.type == TOK_IDENT)
        {
            std::string cls = scanClassPath();
            if (!cls.empty()) ptd = cls;
        }
        bool byRef = false;
        if (current.type == TOK_BITAND) { byRef = true; advance(); }   // int &x
        if (current.type != TOK_IDENT)
        {
            perr("need a param name in operator %s\n", sym.c_str());
            return;
        }
        std::string pname = current.strVal;
        advance();
        fd.params.push_back({t, pname});
        fd.paramTypeName.push_back(ptd);
        fd.byRef.push_back(byRef);
        fd.hasDefault.push_back(false);
        fd.defaults.push_back(Variant(0LL));
        fd.defaultToks.push_back({});
        fd.paramNames.push_back(pname);
        if (current.type == TOK_COMMA) advance();
        else break;
    }
    if (current.type == TOK_RPAREN) advance();
    else { perr("operator params missing )\n"); return; }

    // -> 返回类型
    if (current.type == TOK_ARROW)
    {
        advance();
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
            current.type == TOK_VOID || current.type == TOK_FUNC)
        {
            fd.retType = current.type;
            if (current.type == TOK_INT && current.strVal == "bool") fd.retTypeName = "bool";   // -> bool：返回 true/false
            advance();
            skipTypeArgs();
        }
        else if (current.type == TOK_IDENT)
        {
            std::string cls = scanClassPath();
            if (cls.empty()) { cls = current.strVal; advance(); }
            fd.retTypeName = cls;
        }
        else
        {
            perr("need a type after ->\n");
            return;
        }
    }

    if (current.type != TOK_LBRACE)
    {
        perr("need '{' for operator body\n");
        return;
    }
    advance();

    int arity = (int)fd.params.size();
    // 同一符号可以被不同类型各重载一份，所以注册名带序号，避免互相覆盖
    std::string key = sym + "#" + std::to_string(arity);
    int seq = (int)g_userOps[key].size();
    std::string regName = "op@" + sym + "@" + std::to_string(arity) + "#" + std::to_string(seq);
    fd.name = regName;

    size_t fdIdx = funcs.size();
    funcs.push_back(fd);
    fdIdx = funcs.size() - 1;

    // 登记到符号表：一是给 Lexer 认这个符号，二是给求值时查
    {
        auto &lst = g_userOps[key];
        bool have = false;
        for (auto &x : lst) if (x == regName) { have = true; break; }
        if (!have) lst.push_back(regName);
    }
    g_userOpSyms.insert(sym);
    if (isStdOpSym(sym)) g_userOpSyms.erase(sym);   // 标准符号不需要词法层插手

    // 函数体：只解析不执行，token 录下来，调用时重放
    bool savedExec = g_exec;
    bool savedRec = lex.recording;
    g_curDefers = &fd.defers; g_curStatics = &fd.statics;
    g_exec = false;
    lex.recFrames.push_back(&fd.body);
    lex.recording = true;
    g_funcDepth++;
    g_loopDepth++;
    g_switchDepth++;
    parseBraceBody(false, false);
    g_switchDepth--;
    g_loopDepth--;
    g_funcDepth--;
    lex.recFrames.pop_back();
    lex.recording = savedRec;
    g_curDefers = nullptr;
    g_curStatics = nullptr;
    g_exec = savedExec;

    for (auto &sv : fd.statics) sv.key = regName + "::" + sv.name;
    funcs[fdIdx] = fd;
    (void)symLine;
}

// ---------- 断点调试（esc --debug 脚本 [--break 5] [--break 12,20]） ----------
// 做法很直接：每条语句执行前看一眼「这一行有没有断点 / 是不是刚按了下一步」，命中就停下来进小 REPL。
// 因为挂在 parseStmt 上，函数体、循环每一轮、import 进来的模块语句都能停。
bool g_debugMode = false;
std::set<int> g_breakpoints;
bool g_debugStepOnce = false;    // 下一步：执行完当前语句就停在下一句
bool g_debugBusy = false;        // 正在 REPL 里（防重入）
bool g_debugEOF = false;         // stdin 断了：后面不再停，直接跑完
std::vector<std::string> g_dbgSrcLines;

static void dbgHelp()
{
    printf("  n / s        下一步（进函数）\n");
    printf("  c            继续到下一个断点\n");
    printf("  p <表达式>    求值并打印，如 p x + 1\n");
    printf("  v            看当前可见变量\n");
    printf("  b <行号>      加断点        db <行号>  删断点        bl  列断点\n");
    printf("  l            看当前行附近的源码\n");
    printf("  bt           调用栈\n");
    printf("  q            结束调试\n");
}

static void dbgShowLine(int ln, int ctx)
{
    int from = std::max(1, ln - ctx);
    int to = std::min((int)g_dbgSrcLines.size(), ln + ctx);
    for (int k = from; k <= to; k++)
        printf("%s%4d | %s\n", k == ln ? "-> " : "   ", k, g_dbgSrcLines[k - 1].c_str());
}

static void dbgRepl(int ln)
{
    printf("\n[break] 第 %d 行\n", ln);
    dbgShowLine(ln, 1);
    std::string cmd;
    while (true)
    {
        printf("(dbg) ");
        fflush(stdout);
        if (!std::getline(std::cin, cmd))
        {
            printf("\n[debug] 输入结束，后面的断点不再停\n");
            g_debugEOF = true;
            g_debugStepOnce = false;
            return;
        }
        while (!cmd.empty() && (cmd.back() == '\r' || cmd.back() == '\n')) cmd.pop_back();
        std::string t = cmd;
        while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(t.begin());
        if (t.empty()) continue;

        if (t == "n" || t == "next" || t == "s" || t == "step")
        {
            g_debugStepOnce = true;
            return;
        }
        if (t == "c" || t == "continue")
        {
            g_debugStepOnce = false;
            return;
        }
        if (t == "q" || t == "quit" || t == "exit")
        {
            printf("[debug] 停止\n");
            throw EscFatal{0};
        }
        if (t == "v" || t == "vars" || t == "locals")
        {
            bool any = false;
            for (int f = (int)frames.size() - 1; f >= 0; f--)
                for (auto &v : frames[f])
                {
                    printf("  %-22s = %s\n", v.name.c_str(), toStr(varValue(v)).c_str());
                    any = true;
                }
            for (auto &v : scope)
            {
                printf("  %-22s = %s\n", v.name.c_str(), toStr(varValue(v)).c_str());
                any = true;
            }
            if (!any) printf("  (没有可见变量)\n");
            continue;
        }
        if (t == "bl" || t == "breaks")
        {
            if (g_breakpoints.empty()) printf("  (没有断点)\n");
            for (int b : g_breakpoints) printf("  第 %d 行\n", b);
            continue;
        }
        if (t.rfind("b ", 0) == 0)
        {
            int n = atoi(t.c_str() + 2);
            if (n <= 0) printf("  用法：b 行号\n");
            else { g_breakpoints.insert(n); printf("  断点已加：第 %d 行\n", n); }
            continue;
        }
        if (t.rfind("db ", 0) == 0)
        {
            int n = atoi(t.c_str() + 3);
            if (g_breakpoints.erase(n)) printf("  断点已删：第 %d 行\n", n);
            else printf("  这一行没有断点\n");
            continue;
        }
        if (t == "l" || t == "list")
        {
            dbgShowLine(ln, 3);
            continue;
        }
        if (t == "bt" || t == "stack")
        {
            if (g_callStack.empty()) printf("  (在顶层)\n");
            for (int i = (int)g_callStack.size() - 1; i >= 0; i--)
                printf(trMsg("  in %s() (called at line %d)\n", "  在 %s() 里（第 %d 行调用）\n"),
                       g_callStack[i].func.c_str(), g_callStack[i].line);
            continue;
        }
        if (t.rfind("p ", 0) == 0)
        {
            std::string expr = t.substr(2);
            Lexer le(expr);
            Parser pe(le);
            Variant v = pe.parseExpr();
            printf("  %s\n", toStr(v).c_str());
            continue;
        }
        if (t == "h" || t == "help" || t == "?")
        {
            dbgHelp();
            continue;
        }
        printf("  不认识的命令，按 h 看帮助\n");
    }
}

// 语句执行前的钩子：断点命中或「下一步」就停
static void dbgHook(int ln)
{
    if (!g_debugMode || g_debugEOF || g_debugBusy) return;
    bool hit = g_breakpoints.count(ln) > 0;
    if (!hit && !g_debugStepOnce) return;
    g_debugStepOnce = false;
    g_debugBusy = true;
    dbgRepl(ln);
    g_debugBusy = false;
}

void Parser::parseStmt()
{
    // --diagnose --run 的试跑刹车：语句预算 + 时间上限，死循环也最多跑三秒
    if (g_trial)
    {
        if (g_trialBudget <= 0) throw TrialStop{};
        --g_trialBudget;
        if ((g_trialBudget & 2047) == 0 && std::chrono::steady_clock::now() > g_trialDeadline)
            throw TrialStop{};
    }
    // --debug：每条语句执行前看一眼断点 / 单步（录制、预扫阶段不触发）
    if (g_debugMode && g_exec) dbgHook(current.line);
    // --trace：每条语句执行前打一行位置（录制/预扫阶段不打）
    if (g_trace && g_exec)
    {
        printf("  [trace] %d:%d  %s\n", current.line, current.col,
               current.type == TOK_IDENT ? current.strVal.c_str() : "");
    }
    // def f(x) = 表达式：等价 func f(x) { return 表达式; }（表达式级函数）
    if (current.type == TOK_IDENT && current.strVal == "def")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();
        bool okName = (current.type == TOK_IDENT);
        if (okName) advance();
        bool isDef = okName && current.type == TOK_LPAREN;
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        if (isDef) { parseDefFunc(); return; }
    }
    // operator+ (int a, int b) -> int { ... }：顶层运算符重载（含全新的符号）
    if (current.type == TOK_IDENT && current.strVal == "operator")
    {
        parseOperatorDef();
        return;
    }
    // type 名字 = 目标类型：类型别名（type Score = int / type P = Point）
    if (current.type == TOK_IDENT && current.strVal == "type")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();                              // type
        bool real = (current.type == TOK_IDENT);
        std::string an;
        if (real) { an = current.strVal; advance(); }
        if (real && current.type == TOK_EQ)
        {
            advance();
            TokenType at = current.type;
            std::string an2;
            if (at == TOK_IDENT) { an2 = current.strVal; advance(); }
            else if (at == TOK_LET || at == TOK_VAR || at == TOK_INT || at == TOK_FLOAT || at == TOK_CHR ||
                     at == TOK_STR || at == TOK_ARRAY || at == TOK_DICT || at == TOK_PTR || at == TOK_VOID) advance();
            else
            {
                if (g_exec) perr("need a type after 'type %s ='\n", an.c_str());
                rollbackRecord();
                return;
            }
            if (g_exec)
            {
                if (at == TOK_IDENT && !findStruct(an2))
                    perr("%s is not a type, cannot alias it\n", an2.c_str());
                else g_typeAlias[an] = {at, an2};
            }
            rollbackRecord();
            return;
        }
        lex.restore(s0);
        current = t0;
        rollbackRecord();
    }
    // export 修饰下一个顶层定义（func / class / struct / enum / 变量）
    if (current.type == TOK_IDENT && current.strVal == "export")
    {
        advance();
        g_exportNext = true;
        parseStmt();
        g_exportNext = false;
        return;
    }
    // if / elif / else
    if (current.type == TOK_IF)
    {
        parseIf();
        return;
    }
    // namespace 名字 { ... }
    if (current.type == TOK_NAMESPACE)
    {
        parseNamespace();
        return;
    }
    // pass：空语句，什么都不做（占位用）
    if (current.type == TOK_PASS)
    {
        advance();
        return;
    }
    // yield 值：交给当前函数的收集器（函数结束时整体作为返回值）
    if (current.type == TOK_IDENT && current.strVal == "yield")
    {
        parseYield();
        return;
    }
    // using 别名 replace 目标：给名字起个别号，两个名字都能正常用
    if (current.type == TOK_IDENT && current.strVal == "using")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();                     // using
        std::string al, tg;
        bool ok = false;
        if (current.type == TOK_IDENT)
        {
            al = current.strVal;
            advance();
            if (current.type == TOK_IDENT && current.strVal == "replace")
            {
                advance();
                // 目标可以是名字、内置函数名，也可以是 str/int/float/chr 这类转换名
                if (current.type == TOK_IDENT || current.type == TOK_STR || current.type == TOK_INT ||
                    current.type == TOK_FLOAT || current.type == TOK_CHR)
                {
                    tg = current.strVal;
                    advance();
                    ok = true;
                }
            }
        }
        if (!ok)
        {
            bool hadAliasName = !al.empty();   // 读到了名字，说明确实是 using 语句，只是写错了
            lex.restore(s0);
            current = t0;
            rollbackRecord();
            if (hadAliasName && g_exec)
            {
                perr("expected: using 别名 replace 目标\n");
                return;
            }
        }
        else
        {
            if (g_exec) registerAlias(al, tg);
            return;
        }
    }
    // static int n = 0：函数级静态局部变量（跨调用保持）
    if (current.type == TOK_IDENT && current.strVal == "static")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();      // static
        TokenType st = TOK_IDENT;
        bool okProbe = false;
        if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
            current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
            current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR)
        { st = current.type; advance(); }
        else if (current.type == TOK_IDENT) advance();   // 类名类型
        if (current.type == TOK_IDENT) okProbe = true;
        if (!okProbe)
        {
            lex.restore(s0);
            current = t0;
            rollbackRecord();
        }
        else
        {
            std::string vn = current.strVal;
            advance();
            std::vector<Token> dtoks;
            if (current.type == TOK_EQ)
            {
                advance();
                bool savedRec = lex.recording;
                bool savedG = g_exec;
                g_exec = false;
                lex.recFrames.push_back(&dtoks);
                lex.recording = true;
                parseExpr();
                lex.recording = savedRec;
                lex.recFrames.pop_back();
                g_exec = savedG;
            }
            if (g_curStatics)
            {
                StaticVar sv;
                sv.name = vn;
                sv.type = st;
                sv.defToks = dtoks;
                sv.key = "";     // parseFunc/parseMethodDef 录完再补（那时才知道函数名）
                bool dup = false;
                for (auto &x : *g_curStatics)
                    if (x.name == vn) { dup = true; break; }
                if (!dup) g_curStatics->push_back(sv);
            }
            rollbackRecord();     // 声明语句本身不进函数体（值由 runWithDefers 注入）
            return;
        }
    }
    // defer { ... }：函数出口统一执行（后写的先执行）
    if (current.type == TOK_IDENT && current.strVal == "defer")
    {
        bool canDefer = !g_deferFrames.empty();
        if (!canDefer && g_exec) perr("defer only works inside a func\n");
        markRecord();          // 连 "defer"/"{" 也要从外层 body 里删掉
        advance();             // 吃掉 defer
        if (current.type != TOK_LBRACE)
        {
            // defer 一条语句（defer print("bye") / defer cleanup()）：
            // 录成一条语句，同样留到函数出口按 LIFO 跑
            std::vector<Token> dts;
            bool savedRec = lex.recording;
            bool savedG = g_exec;
            lex.recFrames.push_back(&dts);
            lex.recording = true;
            g_exec = false;
            parseStmt();
            g_exec = savedG;
            lex.recording = savedRec;
            lex.recFrames.pop_back();
            std::vector<Token> copy1 = dts;
            rollbackRecord();
            if (g_curDefers) g_curDefers->push_back(copy1);
            else if (canDefer) g_deferFrames.back().push_back(copy1);
            return;
        }
        advance();             // 吃掉 '{'（在开录之前，块内容里就不会有它）
        std::vector<Token> dts;
        bool savedRec = lex.recording;
        lex.recFrames.push_back(&dts);
        lex.recording = true;
        bool savedG = g_exec;
        g_exec = false;
        parseBraceBody(false, false);
        g_exec = savedG;
        lex.recording = savedRec;
        lex.recFrames.pop_back();
        std::vector<Token> copy = dts;
        rollbackRecord();      // 这段 token 不要留在外层函数体里（出口才跑）
        if (g_curDefers) g_curDefers->push_back(copy);
        else if (canDefer) g_deferFrames.back().push_back(copy);
        return;
    }
    // while
    if (current.type == TOK_WHILE)
    {
        parseWhile();
        return;
    }
    if (current.type == TOK_IDENT && current.strVal == "repeat")
    {
        // repeat(3) 是对同名函数/方法的普通调用；其余按 repeat 语句解析
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();
        bool isCall = (current.type == TOK_LPAREN);
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        if (!isCall)
        {
            parseRepeat();
            return;
        }
    }
    if (current.type == TOK_IDENT && current.strVal == "loop")
    {
        Lexer::Snap s0 = lex.snapshot();
        Token t0 = current;
        markRecord();
        advance();
        bool isStmt = (current.type == TOK_LBRACE || current.type == TOK_COLON ||
                       current.type == TOK_NEWLINE || current.type == TOK_INDENT);
        lex.restore(s0);
        current = t0;
        rollbackRecord();
        if (isStmt)
        {
            parseLoop();
            return;
        }
    }
    // do ... while
    if (current.type == TOK_DO)
    {
        parseDo();
        return;
    }
    // switch
    if (current.type == TOK_SWITCH)
    {
        parseSwitch();
        return;
    }
    // func 定义
    if (current.type == TOK_FUNC)
    {
        // func NAME (  → 函数定义
        // func ( / funcref NAME → 函数值类型的变量声明：funcref cb = add / func(int) -> int cb = add
        if (funcStartsDef()) { parseFunc(); return; }
    }
    // return
    if (current.type == TOK_RETURN)
    {
        advance();
        bool hasValue = !(current.type == TOK_NEWLINE || current.type == TOK_SEMI ||
                          current.type == TOK_RBRACE || current.type == TOK_EOF ||
                          current.type == TOK_DEDENT || current.type == TOK_ELSE ||
                          current.type == TOK_ELIF || current.type == TOK_CASE);
        Variant rv(0LL);
        if (hasValue)
            rv = parseExpr();
            // return 1, 2：多值返回打包成数组
            if (current.type == TOK_COMMA)
            {
                ArrayT multi;
                multi.push_back(rv);
                while (current.type == TOK_COMMA)
                {
                    advance();
                    multi.push_back(parseExpr());
                }
                rv = Variant(multi);
            }
        if (!g_exec) return;                 // 没命中的分支里不算数
        if (g_funcDepth == 0)
        {
            perr("return outside func\n");
            return;
        }
        if (hasValue && g_curRetVoid)
            perr("this function is declared -> void; return without a value\n");
        g_retVal = rv;
        g_flow = FLOW_RETURN;
        return;
    }
    // for / foreach
    if (current.type == TOK_FOR || current.type == TOK_FOREACH)
    {
        parseFor();
        return;
    }
    // global a, b：函数里声明「这几个名字指全局」
    if (current.type == TOK_GLOBAL)
    {
        advance();
        while (current.type == TOK_IDENT)
        {
            std::string nm = current.strVal;
            advance();
            if (g_exec)
            {
                g_globalDecls.insert(nm);
                if (g_shared.find(nm) == g_shared.end())
                {
                    // 第一次声明：把这个名字原有的值搬进共享表，各文件看到的就是同一份
                    Variant init(0LL);
                    bool got = false;
                    if (!frames.empty())
                        for (auto &x : frames.back())
                            if (x.name == nm) { init = varValue(x); got = true; break; }
                    if (!got)
                        for (auto &x : scope)
                            if (x.name == nm) { init = varValue(x); got = true; break; }
                    if (!got && !g_modScope.empty() && g_modScope.back())
                    {
                        auto it = g_modScope.back()->find(nm);
                        if (it != g_modScope.back()->end()) init = it->second;
                    }
                    g_shared[nm] = makeVar(nm, init);
                }
            }
            // 可选初始化：global x = 0
            if (current.type == TOK_EQ)
            {
                advance();
                Variant v = parseExpr();
                if (g_exec) setVar(nm, v);
            }
            if (current.type == TOK_COMMA) { advance(); continue; }
            break;
        }
        return;
    }
    // fallthrough：switch 里接着执行下一个分支
    if (current.type == TOK_FALLTHROUGH)
    {
        advance();
        if (g_exec) g_fallThrough = true;
        return;
    }
    // try / catch
    if (current.type == TOK_TRY)
    {
        parseTry();
        return;
    }
    // import "file.esc"
    if (current.type == TOK_IMPORT)
    {
        parseImport();
        return;
    }
    // 标签：outer: while ...
    if (current.type == TOK_IDENT && isLoopLabelAhead())
    {
        g_pendingLabel = current.strVal;
        advance();   // 标签名
        advance();   // ':'
        if (current.type == TOK_WHILE) parseWhile();
        else if (current.type == TOK_DO) parseDo();
        else parseFor();
        return;
    }
    // break / continue
    if (current.type == TOK_BREAK || current.type == TOK_CONTINUE)
    {
        bool isBreak = (current.type == TOK_BREAK);
        advance();
        std::string lbl;
        if (current.type == TOK_IDENT)
        {
            lbl = current.strVal;   // break outer
            advance();
        }
        if (!g_exec) return;                 // 没命中的分支里不算数
        if (g_loopDepth == 0)
        {
            if (!isBreak || g_switchDepth == 0)
            {
                perr("%s outside loop\n", isBreak ? "break" : "continue");
                return;
            }
        }
        g_breakLabel = lbl;
        g_flow = isBreak ? FLOW_BREAK : FLOW_CONTINUE;
        return;
    }
    if (current.type == TOK_ELIF || current.type == TOK_ELSE)
    {
        perr("'elif' / 'else' without matching 'if'\n");
        advance();
        return;
    }

    // print(expr[, expr...])
    if (current.type == TOK_PRINT)
    {
        advance();
        if (current.type != TOK_LPAREN)
        {
            perr("print need ()\n");
            return;
        }
        advance();
        int errBefore = g_errorCount;      // 参数求值里有错，就别把这个 0 打出来了
        std::vector<Variant> vals;
        bool empty = (current.type == TOK_RPAREN);
        if (!empty)
        {
            vals.push_back(parseExpr());
            while (current.type == TOK_COMMA)
            {
                advance();
                vals.push_back(parseExpr());
            }
        }
        if (current.type != TOK_RPAREN) perr("print missing )\n");
        else advance();
        if (g_exec && !g_trial && g_errorCount == errBefore)
        {
            std::string line;
            for (size_t i = 0; i < vals.size(); i++)
            {
                if (i) line += " ";               // 多参数用空格隔开
                line += toStr(vals[i]);
            }
            std::cout << line << "\n";
        }
        return;
    }

    // throw expr：主动抛错，try 里能被 catch 接住（值原样带走）
    if (current.type == TOK_THROW)
    {
        advance();
        Variant v = parseExpr();
        if (!g_exec) return;
        g_throwHasVal = true;
        g_throwVal = v;
        std::string msg = throwText(v);
        if (g_throwErrors && g_tryDepth > 0)
        {
            EvalError ex;
            ex.msg = "line " + std::to_string(g_errLine) + ": thrown: " + msg;
            ex.fromThrow = true;
            ex.stack = stackText();
            ex.line = g_errLine;
            throw ex;
        }
        printf(trMsg("line %d: error: thrown: %s\n", "line %d: error: 抛出异常：%s\n"), g_errLine, msg.c_str());
        printf("%s", stackText().c_str());
        g_errorCount++;
        throw EscFatal{2};
    }

    // enum Color { RED, GREEN, BLUE = 10, NEXT }
    if (current.type == TOK_ENUM)
    {
        advance();
        if (current.type != TOK_IDENT)
        {
            perr("need an enum name\n");
            return;
        }
        std::string en = current.strVal;
        advance();
        if (current.type != TOK_LBRACE)
        {
            perr("need '{' after enum %s\n", en.c_str());
            return;
        }
        advance();
        DictT ed;
        std::vector<long long> enumVals;
        long long nextVal = 0;
        while (current.type != TOK_RBRACE && current.type != TOK_EOF)
        {
            if (current.type == TOK_COMMA || current.type == TOK_NEWLINE || current.type == TOK_SEMI)
            {
                advance();
                continue;
            }
            if (current.type != TOK_IDENT)
            {
                perr("need a member name in enum %s\n", en.c_str());
                advance();
                continue;
            }
            std::string mn = current.strVal;
            advance();
            if (current.type == TOK_EQ)
            {
                advance();
                bool savedG = g_exec;
                g_exec = true;
                nextVal = toInt(parseExpr());
                g_exec = savedG;
            }
            ed[mn] = Variant(nextVal);
            if (g_exec)
            {
                // namespace 里的枚举成员只进本命名空间，不往全局漏
                if (g_nsDict) (*g_nsDict)[mn] = Variant(nextVal);
                else declareLocal(mn, Variant(nextVal), true);   // 裸名也能直接用
            }
            enumVals.push_back(nextVal);
            nextVal++;
        }
        if (current.type == TOK_RBRACE) advance();
        if (g_exec)
        {
            Variant edv = Variant::makeDict(ed);
            if (g_nsDict) (*g_nsDict)[en] = edv;      // geo.Color.RED
            else declareLocal(en, edv, true);         // Color.RED
        }
        // Color 从此可以当类型名：Color c = Color.RED（值要来自这个枚举）
        g_enumTypes.insert(en);
        g_enumVals[en] = std::set<long long>(enumVals.begin(), enumVals.end());
        return;
    }

    // struct / class 定义
    if (current.type == TOK_STRUCT)
    {
        parseStruct(false);
        return;
    }
    if (current.type == TOK_CLASS)
    {
        parseStruct(true);
        return;
    }
    // abstract class X ... / interface I ...
    if (current.type == TOK_IDENT &&
        (current.strVal == "abstract" || current.strVal == "interface"))
    {
        std::string kw = current.strVal;
        Lexer::Snap sk = lex.snapshot();
        Token tk = current;
        markRecord();
        advance();
        bool isCls = (current.type == TOK_CLASS || current.type == TOK_STRUCT);
        bool isNamed = (current.type == TOK_IDENT || current.type == TOK_STR);
        lex.restore(sk);
        current = tk;
        rollbackRecord();
        if (kw == "abstract" && isCls)
        {
            advance();
            parseStructEx(true, true, false);
            return;
        }
        if (kw == "interface" && isNamed)
        {
            parseStructEx(true, true, true);
            return;
        }
    }

    // const 常量声明：const int x = 3 / const x = 3
    if (current.type == TOK_CONST)
    {
        advance();
        TokenType ct = TOK_IDENT;
        if (current.type == TOK_INT || current.type == TOK_FLOAT || current.type == TOK_CHR ||
            current.type == TOK_STR || current.type == TOK_ARRAY || current.type == TOK_DICT ||
            current.type == TOK_PTR)
        {
            ct = current.type;
            advance();
        }
        if (current.type != TOK_IDENT)
        {
            perr("need a name after const\n");
            return;
        }
        std::string cname = current.strVal;
        advance();
        if (current.type != TOK_EQ)
        {
            perr("need = after const name\n");
            return;
        }
        advance();
        Variant cval = parseExpr();
        if (g_exec)
        {
            if (g_nsDict) (*g_nsDict)[cname] = typedByDecl(ct, cval);   // namespace 里的常量住导出表
            else declareLocal(cname, typedByDecl(ct, cval), true);
        }
        return;
    }

    // 基本类型别名：Score s = 90 → 把 Score 这个 token 就地当成 int
    if (current.type == TOK_IDENT && !g_typeAlias.empty())
    {
        auto ita = g_typeAlias.find(current.strVal);
        if (ita != g_typeAlias.end() && ita->second.first != TOK_IDENT)
        {
            Lexer::Snap sa = lex.snapshot();
            Token ta0 = current;
            markRecord();
            advance();
            bool declAhead = (current.type == TOK_IDENT || current.type == TOK_QUESTION || current.type == TOK_LBRACK);
            lex.restore(sa);
            current = ta0;
            rollbackRecord();
            if (declAhead) current.type = ita->second.first;
        }
    }

    // 声明：int/float/str/chr/array/let/var name = expr
    TokenType declType = current.type;
    if (declType == TOK_FUNC || declType == TOK_LET || declType == TOK_VAR || declType == TOK_INT ||
        declType == TOK_FLOAT || declType == TOK_CHR || declType == TOK_STR ||
        declType == TOK_ARRAY || declType == TOK_DICT || declType == TOK_PTR || declType == TOK_VOID)
    {
        advance();
        // funcref cb = add / func(int) -> int cb = add：签名只是文档，跳过不校验
        if (declType == TOK_FUNC && current.type == TOK_LPAREN)
        {
            int d = 0;
            while (current.type != TOK_EOF)
            {
                if (current.type == TOK_LPAREN) d++;
                else if (current.type == TOK_RPAREN) { d--; if (d == 0) { advance(); break; } }
                advance();
            }
            if (current.type == TOK_ARROW)
            {
                advance();
                if (isTypeLikeTok(current.type) || current.type == TOK_IDENT) advance();
                skipTypeArgs();
            }
        }
        skipTypeArgs();   // array<int> a = {} / dict<str, int> d = {}：泛型标注只是文档
        // int? x = null：可空标注 —— 只是说这个变量允许 null，不做强制转换
        bool nullableDecl = false;
        if (current.type == TOK_QUESTION) { nullableDecl = true; advance(); }
        // let [a, b] = {1, 2} / let {"k": v, w} = d：解构（支持嵌套、字典键名）
        if (current.type == TOK_LBRACK || current.type == TOK_LBRACE)
        {
            DestrPat pat;
            if (!parseDestrPat(pat)) return;
            if (current.type != TOK_EQ)
            {
                perr("need = after destructuring pattern\n");
                return;
            }
            advance();
            Variant dv = parseExpr();
            if (!g_exec) return;
            if (pat.kind == 1 && dv.tag != Variant::TAG_ARRAY)
            {
                perr("destructuring needs an array, got %s\n", toStr(dv).c_str());
                return;
            }
            if (pat.kind == 2 && dv.tag != Variant::TAG_DICT)
            {
                perr("dict destructuring needs a dict, got %s\n", toStr(dv).c_str());
                return;
            }
            bindDestrPat(pat, dv);
            return;
        }
        if (current.type != TOK_IDENT)
        {
            perr("need var name after type keyword\n");
            return;
        }
        // 一行声明多个变量，每个名字自带可选的初值：
        //   int c, d          两个都是默认值
        //   int a = 1, b = 2, c
        //   int c, d = 3, 4   右值比名字多时按顺序一一对应
        //   var x, y = pair() 右边只有一个数组 → 按位置解构
        std::vector<std::string> dnames;
        std::vector<Variant> dvals;
        auto convDecl = [&](Variant v) -> Variant
        {
            if (nullableDecl) return v;                               // int? x：允许原样存 null
            if (declType == TOK_CHR) v = makeChr(v);                  // chr 变量里存的永远是一个字符
            if (declType == TOK_STR) v = Variant(toStr(v));           // str 变量里存的永远是字符串
            if (declType == TOK_DICT && v.tag != Variant::TAG_DICT) v = Variant::makeDict(DictT{});
            if (declType == TOK_PTR && v.tag != Variant::TAG_PTR) v = Variant::makeNullPtr();
            if (declType == TOK_VOID) v = Variant::makeNull();
            return v;
        };
        for (;;)
        {
            // int a, int b = pair()：逗号后面可以再写一遍类型（每个名字自带注解）
            if (current.type == TOK_LET || current.type == TOK_VAR || current.type == TOK_INT ||
                current.type == TOK_FLOAT || current.type == TOK_CHR || current.type == TOK_STR ||
                current.type == TOK_ARRAY || current.type == TOK_DICT || current.type == TOK_PTR ||
                current.type == TOK_VOID)
            {
                advance();
                skipTypeArgs();
                if (current.type == TOK_QUESTION) advance();
            }
            if (current.type != TOK_IDENT)
            {
                perr("need var name after ','\n");
                return;
            }
            dnames.push_back(current.strVal);
            advance();
            if (current.type == TOK_EQ)
            {
                advance();
                dvals.push_back(parseExpr());
                if (current.type != TOK_COMMA) break;
                Lexer::Snap s2 = lex.snapshot();
                Token t2 = current;
                markRecord();
                advance();   // ,
                bool nextIsName = (current.type == TOK_IDENT);
                rollbackRecord();
                lex.restore(s2);
                current = t2;
                if (nextIsName) { advance(); continue; }   // 逗号后面还是名字
                while (current.type == TOK_COMMA)          // 否则是同一批多值：a, b = 1, 2
                {
                    advance();
                    dvals.push_back(parseExpr());
                }
                break;
            }
            if (current.type == TOK_COMMA) { advance(); continue; }
            break;
        }
        if (!g_exec) return;
        // 名字 N 个、值 M 个：等量就一一对应；只有一个数组则解构；值少于名字的，剩下的给类型默认值
        std::vector<Variant> dfl;
        if (dnames.size() > 1 && dvals.size() == 1 && dvals[0].tag == Variant::TAG_ARRAY)
        {
            ArrayT &da = arrOf(dvals[0]);
            if (da.size() < dnames.size())
            {
                perr("declaration needs %d values, got %d\n", (int)dnames.size(), (int)da.size());
                return;
            }
            for (size_t k = 0; k < dnames.size(); k++) dfl.push_back(convDecl(da[k]));
        }
        else if (dvals.size() > dnames.size())
        {
            perr("declaration has %d names but %d values\n", (int)dnames.size(), (int)dvals.size());
            return;
        }
        else
        {
            for (size_t k = 0; k < dnames.size(); k++)
            {
                if (k < dvals.size()) { dfl.push_back(convDecl(dvals[k])); continue; }
                Variant def(0LL);
                if (nullableDecl) def = Variant::makeNull();      // int? a／str? b 没写初值：null
                else if (declType == TOK_FLOAT) def = Variant(0.0);
                else if (declType == TOK_STR) def = Variant(std::string());
                else if (declType == TOK_CHR) def = Variant::makeChar("");
                else if (declType == TOK_DICT) def = Variant::makeDict(DictT{});
                else if (declType == TOK_PTR) def = Variant::makeNullPtr();
                else if (declType == TOK_VOID) def = Variant::makeNull();
                dfl.push_back(def);
            }
        }
        for (size_t k = 0; k < dnames.size(); k++)
        {
            if (g_nsDict) (*g_nsDict)[dnames[k]] = dfl[k];   // namespace 里的变量住导出表
            else declareLocal(dnames[k], dfl[k]);
        }
        return;
    }

    // 枚举变量声明：Color c = Color.RED（值必须来自这个枚举）
    if (current.type == TOK_IDENT && g_enumTypes.count(current.strVal))
    {
        std::string saveName = current.strVal;
        Lexer::Snap s2 = lex.snapshot();
        Token t2 = current;
        markRecord();
        advance();
        bool looksDecl = (current.type == TOK_IDENT);
        std::string nm;
        if (looksDecl)
        {
            nm = current.strVal;
            advance();
            looksDecl = (current.type == TOK_EQ);
        }
        if (looksDecl)
        {
            advance();
            Variant v = parseExpr();
            if (!g_exec) return;
            if (v.tag == Variant::TAG_NULL) { declareLocal(nm, v); return; }
            long long iv = 0;
            bool num = false;
            if (v.tag == Variant::TAG_INT) { iv = std::get<long long>(v.data); num = true; }
            else if (v.tag == Variant::TAG_BIG) { iv = toInt(v); num = true; }
            const std::set<long long> &vs = g_enumVals[saveName];
            if (!num || !vs.count(iv))
            {
                perr("%s is not a member of enum %s\n", toStr(v).c_str(), saveName.c_str());
                return;
            }
            declareLocal(nm, v);
            return;
        }
        lex.restore(s2);
        current = t2;
        rollbackRecord();
    }

    // 结构体变量声明：Point p = Point(1, 2) / geo.Vec v = geo.Vec(3)
    if (current.type == TOK_IDENT)
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        std::string tn = scanClassPath();
        // type P = Point：类别名，声明 / 构造都按真名走
        if (!tn.empty() && !g_typeAlias.empty())
        {
            auto ita = g_typeAlias.find(tn);
            if (ita != g_typeAlias.end() && ita->second.first == TOK_IDENT && ita->second.second != tn)
                tn = ita->second.second;
        }
        if (tn.empty() && !g_exec)
        {
            // 录制期：方法体里用到的正是当前正在定义的类（Box<T> b = Box<T>(x)），
            // 此时模板还没进 structs，scanClassPath 认不出来，按“类型名 变量名 =”的形状兜住
            std::string guess = current.strVal;
            advance();
            if (current.type == TOK_LT)
            {
                std::vector<std::string> ta2;
                if (scanExplicitTypeArgs(ta2))
                {
                    std::string s = "<";
                    for (size_t i = 0; i < ta2.size(); i++) s += (i ? ", " : "") + ta2[i];
                    tn = guess + s + ">";
                }
            }
            else if (current.type == TOK_IDENT) tn = guess;
        }
        if (!tn.empty() && current.type == TOK_LT)
        {
            // Box<int> b / Pair<str, int> p：按实参造出一份具体类，类型名用全名
            std::vector<std::string> ta;
            if (scanExplicitTypeArgs(ta))
            {
                const StructDef *tpl = findStruct(tn);
                if (tpl && !tpl->typeParams.empty() && ta.size() == tpl->typeParams.size())
                    tn = instantiateStruct(*tpl, ta)->name;
                else
                {
                    std::string s = "<";
                    for (size_t i = 0; i < ta.size(); i++) s += (i ? ", " : "") + ta[i];
                    tn += s + ">";
                }
            }
        }
        // m.Point p = ...：声明用的名字还原成真类名，否则赋值检查会拿 "m.Point" 去比对象的 "Point"
        if (tn.find('.') != std::string::npos)
            if (const StructDef *sdn = findStruct(tn)) tn = sdn->name;
        if (!tn.empty() && current.type == TOK_QUESTION) advance();   // P? q = null：类变量也可空
        if (!tn.empty() && current.type == TOK_IDENT)
        {
            std::string nm = current.strVal;
            bool tnIsParam = isTypeParamName(tn);   // tn 是泛型参数（T v = ...）：真实类型要等实例化才知道
            advance();
            if (current.type == TOK_SEMI && tnIsParam)
            {
                // T v; —— 泛型参数上的变量可以先声明、后赋值（值先给 null）
                advance();
                if (g_exec) declareLocal(nm, Variant());
                return;
            }
            // Box? b：类变量也允许可空（写的值是 null 就照收）
            if (current.type == TOK_QUESTION) advance();
            if (current.type != TOK_EQ)
            {
                const StructDef *sdD = findStruct(tn);
                if (sdD)
                {
                    // P p（不写初值）：按字段初值造一个实例，跟 int n / str s 一样不用强制写 = P()
                    const MethodDef *initM = findMethod(tn, "init");
                    size_t needArgs = 0;
                    if (initM)
                        for (size_t k = 0; k < initM->params.size(); k++)
                            if (!(k < initM->hasDefault.size() && initM->hasDefault[k])) needArgs++;
                    if (needArgs > 0)
                    {
                        perr("%s has init with %d required argument(s), write %s %s = %s(...)\n",
                             tn.c_str(), (int)needArgs, tn.c_str(), nm.c_str(), tn.c_str());
                        return;
                    }
                    std::vector<std::string> fns2;
                    std::vector<TokenType> fts2;
                    std::vector<bool> fhd2, fnl2;
                    std::vector<Variant> fdf2;
                    collectFields(tn, fns2, fts2, fhd2, fdf2, fnl2);
                    ObjT o2;
                    o2.type = tn;
                    for (size_t k = 0; k < fns2.size(); k++)
                    {
                        if (fhd2[k])                  o2.fields[fns2[k]] = deepCopy(fdf2[k]);
                        else if (fts2[k] == TOK_ARRAY) o2.fields[fns2[k]] = Variant(ArrayT{});
                        else if (fnl2[k])             o2.fields[fns2[k]] = Variant::makeNull();
                        else                          o2.fields[fns2[k]] = convByDecl(fts2[k], Variant(0LL), fnl2[k]);
                    }
                    if (initM && g_exec)
                    {
                        Variant self2(o2);
                        bool found2 = false;
                        std::vector<Variant> noArgs2;
                        callMethodOn(tn, "init", &self2, noArgs2, found2, nullptr);
                        if (self2.tag == Variant::TAG_OBJ) o2 = std::get<ObjT>(self2.data);
                    }
                    if (g_exec) declareLocal(nm, Variant(o2));
                    return;
                }
                if (tnIsParam)
                {
                    // 泛型参数上的变量不写初值：先给 null
                    if (g_exec) declareLocal(nm, Variant());
                    return;
                }
                perr("need = after %s %s\n", tn.c_str(), nm.c_str());
                return;
            }
            advance();
            Variant v = parseExpr();
            if (v.tag == Variant::TAG_NULL)          // A o = null：先声明，后面再赋值
            {
                if (g_exec) declareLocal(nm, v);
                return;
            }
            if (tnIsParam)                           // 泛型参数的值类型随实例化而定，不做静态检查
            {
                if (g_exec) declareLocal(nm, v);
                return;
            }
            if (v.tag != Variant::TAG_OBJ)
            {
                if (g_exec) perr("%s expects a %s value\n", nm.c_str(), tn.c_str());
                return;
            }
            if (!isA(std::get<ObjT>(v.data).type, tn))   // 子类可以当父类用
            {
                if (g_exec) perr("%s is %s, not %s\n", nm.c_str(), std::get<ObjT>(v.data).type.c_str(), tn.c_str());
                return;
            }
            if (g_exec) declareLocal(nm, v);
            return;
        }
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
    }

    // *p = v / *p += v / *p++ ：通过指针赋值
    if (current.type == TOK_STAR)
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        if (tryDerefAssign()) return;
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
    }

    if (current.type == TOK_IDENT)
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        if (tryMultiAssign()) return;
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
    }

    // 赋值语句（含数组下标赋值），失败则回滚成表达式
    if (current.type == TOK_IDENT)
    {
        Lexer::Snap snap = lex.snapshot();
        Token saveTok = current;
        markRecord();
        if (tryAssign()) return;
        lex.restore(snap);
        current = saveTok;
        rollbackRecord();
    }

    // 表达式语句
    g_voidCall = false;
    g_methodCall = false;
    int errBeforeExpr = g_errorCount;
    Variant ret = parseExpr();
    if (g_exec && g_blockValPtr) { *g_blockValPtr = ret; g_blockHasVal = true; }   // match 臂块体：记最后一条表达式语句的值
    if (g_exec && !g_trial && g_funcDepth == 0 && !g_voidCall && !g_methodCall &&
        g_errorCount == errBeforeExpr && !g_blockValPtr)   // match 臂块体里的表达式不当顶层回显
        std::cout << toStr(ret) << "\n";
}

void Parser::parseProgram()
{
    if (!lex.recording && g_funcDepth == 0) prescanFuncs();
    while (current.type != TOK_EOF)
    {
        if (current.type == TOK_NEWLINE || current.type == TOK_SEMI ||
            current.type == TOK_DEDENT)
        {
            advance();
            continue;
        }
        parseStmt();
    }
}

// ---------- 函数当回调调用（.map / .filter 用）----------
bool isFuncName(const std::string &nm)
{
    for (size_t i = 0; i < funcs.size(); i++)
        if (funcs[i].name == nm) return true;
    if (!g_aliases.empty())
    {
        std::string al = resolveAliasName(nm);
        if (al != nm)
            for (size_t i = 0; i < funcs.size(); i++)
                if (funcs[i].name == al) return true;
    }
    return false;
}

Variant callFuncByName(const std::string &nm_, std::vector<Variant> &args, bool &found)
{
    std::string nm = nm_;
    found = false;
    size_t fidx = funcs.size();
    for (size_t i = 0; i < funcs.size(); i++)
        if (funcs[i].name == nm) { fidx = i; break; }
    if (fidx == funcs.size() && !g_aliases.empty())
    {
        std::string al = resolveAliasName(nm);
        if (al != nm)
        {
            for (size_t i = 0; i < funcs.size(); i++)
                if (funcs[i].name == al) { fidx = i; nm = al; break; }
        }
    }
    if (fidx == funcs.size()) return Variant(0LL);
    found = true;

    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        if (g_exec) perr("call too deep (%s)\n", nm.c_str());
        return Variant(0LL);
    }

    FuncDef def = funcs[fidx];

    std::vector<Var> fr = buildFrame(def, args);
    frames.push_back(fr);
    frameLevel.push_back(false);   // 函数帧

    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (def.retType == TOK_VOID);
    g_callStack.push_back({def.name, g_errLine});

    Lexer tmp("");
    Parser runner(tmp);
    g_modScope.push_back(def.modScope);
    g_modCtx.push_back(def.modKey);
    ProfTimer __pt(def.name);
    runWithDefers(runner, def.body, def.defers, def.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();

    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;
    Variant ret(0LL);
    if (g_flow == FLOW_RETURN)
    {
        ret = g_retVal;
        g_flow = FLOW_NORMAL;
    }
    else g_flow = savedFlow;

    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    if (!def.retTypeName.empty() && findStruct(def.retTypeName))          // -> Point：原样返回对象
    {
        if (ret.tag != Variant::TAG_OBJ && g_exec)
            perr("%s should return a %s\n", nm.c_str(), def.retTypeName.c_str());
        g_voidCall = false;
        return ret;
    }
    ret = convByDecl(def.retType, ret, def.retNullable, def.retTypeName == "bool");

    g_voidCall = ((def.retType == TOK_IDENT && def.retTypeName.empty()) || def.retType == TOK_VOID);   // 没写返回类型 / 写的 void = 空函数
    return ret;
}

// ---------- 类的方法 ----------
// 对象按值传进来（*selfSlot），方法体里的 this 就是这个副本；
// 执行完把 this 写回 *selfSlot，所以 a.m() 能改到 a 的字段。
Variant callMethodOn(const std::string &cls, const std::string &m, Variant *selfSlot,
                     std::vector<Variant> &args, bool &found,
                     const std::vector<Variant *> *argSlots,
                     const std::vector<char> *given)
{
    found = false;
    if (!selfSlot || selfSlot->tag != Variant::TAG_OBJ) return Variant(0LL);

    std::string owner;
    const MethodDef *mdp = findMethodOverload(cls, m, args, &owner);
    if (!mdp) return Variant(0LL);
    MethodDef md = *mdp;          // 拷一份，防止中途 structs 变长
    found = true;

    if (md.isPrivate && (g_curClass.empty() || !isA(g_curClass, owner)))
    {
        if (g_exec) perr("%s.%s is private\n", owner.c_str(), m.c_str());
        found = false;
        return Variant(0LL);
    }

    // 泛型方法：按这个调用点的实参推断 T，能推全就特化一份（方法体里 T 也能当类型名用）
    if (g_exec && !md.typeParams.empty())
    {
        TypeBind bnd;
        std::string gerr = inferGenericArgsMethod(md, args, bnd);
        if (!gerr.empty())
        {
            perr("%s.%s: %s\n", owner.c_str(), m.c_str(), gerr.c_str());
            found = false;
            return Variant(0LL);
        }
        std::string consErr = checkTypeCons(md.typeCons, bnd);
        if (!consErr.empty())
        {
            perr("%s.%s: %s\n", owner.c_str(), m.c_str(), consErr.c_str());
            found = false;
            return Variant(0LL);
        }
        bool allBound = true, usable = true;
        if (bnd.overflow) allBound = false;
        for (auto &tp : md.typeParams)
        {
            const std::string *bp = bnd.find(tp);
            if (!bp) { allBound = false; continue; }
            const std::string &t = *bp;
            if (t.empty() || t == "num" || t == "null" || t == "func" || t == "?") { usable = false; continue; }
            bool isClass = false;
            typeKwOf(t, isClass);
            if (isClass && !findStructRaw(t)) usable = false;
        }
        if (!allBound)
        {
            perr("%s.%s: cannot infer %s (no argument mentions it)\n", owner.c_str(), m.c_str(),
                 md.typeParams.front().c_str());
            found = false;
            return Variant(0LL);
        }
        if (usable) specializeMethod(md, bnd);
    }

    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        if (g_exec) perr("call too deep (%s)\n", m.c_str());
        return Variant(0LL);
    }

    std::vector<Var> fr;
    fr.push_back(makeVar("this", *selfSlot));     // this 永远在参数前面
    for (size_t k = 0; k < md.params.size(); k++)
    {
        Variant av(0LL);
        bool hasArg = given ? (k < given->size() && (*given)[k]) : (k < args.size());
        if (hasArg) av = args[k];
        else if (k < md.hasDefault.size() && md.hasDefault[k])
        {
            if (k < md.defaultToks.size() && !md.defaultToks[k].empty())
            {
                frames.push_back(fr);
                frameLevel.push_back(false);
                bool okd = false;
                av = evalTokenExpr(md.defaultToks[k], okd);
                frames.pop_back();
                frameLevel.pop_back();
            }
            else av = md.defaults[k];
        }
        bool uniM = (k < md.paramTypeName.size() && md.paramTypeName[k].find('|') != std::string::npos);
        fr.push_back(makeVar(md.params[k].second,
                             uniM ? av : convByDecl(md.params[k].first, av,
                                        k < md.paramNullable.size() && md.paramNullable[k])));
    }

    // 含 yield 的方法：和顶层函数一样，调用时只造生成器，方法体等 next() 才跑（惰性）
    if (g_exec && md.hasYield)
    {
        auto gs = std::make_shared<GenState>();
        gs->fname = owner + "." + m;
        gs->callLine = g_errLine;
        gs->body = md.body;
        gs->defers = md.defers;
        gs->retVoid = (md.retType == TOK_VOID);
        gs->frame = fr;                 // this 在第一个
        gs->curClass = owner;
        gs->selfSlot = selfSlot;        // 每次 next 之后把 this 写回这个槽
        gs->modKey = findStructRaw(owner) ? findStructRaw(owner)->modKey : "";
        g_methodCall = true;
        return Variant(gs);
    }

    frames.push_back(fr);
    frameLevel.push_back(false);

    YieldScope __ys;   // 方法里的 yield 收集器
    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    std::string savedClass = g_curClass;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    g_curClass = owner;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (md.retType == TOK_VOID);
    g_callStack.push_back({owner + "." + m, g_errLine});

    Lexer tmp("");
    Parser runner(tmp);
    g_modScope.push_back(nullptr);
    g_modCtx.push_back(findStructRaw(owner) ? findStructRaw(owner)->modKey : "");
    ProfTimer __pt(owner + "." + m);
    runWithDefers(runner, md.body, md.defers, md.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();

    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;
    g_curClass = savedClass;
    Variant ret(0LL);
    if (g_flow == FLOW_RETURN)
    {
        ret = g_retVal;
        g_flow = FLOW_NORMAL;
    }
    else g_flow = savedFlow;

    // 取回方法里改过的 this（可能整个被赋值成别的对象）
    Variant self = *selfSlot;
    for (size_t i = 0; i < frames.back().size(); i++)
        if (frames.back()[i].name == "this") { self = varValue(frames.back()[i]); break; }

    // 引用参数：把方法里改过的值写回调用方的变量（fr[0] 是 this，实参从 1 开始）
    if (argSlots)
    {
        for (size_t k = 0; k < md.byRef.size(); k++)
        {
            if (!md.byRef[k]) continue;
            if (k + 1 >= frames.back().size()) break;
            if (k < argSlots->size() && (*argSlots)[k])
                *(*argSlots)[k] = varValue(frames.back()[k + 1]);
            else if (g_exec)
                perr("argument %d of %s must be a variable (declared as type &name)\n",
                     (int)k + 1, m.c_str());
        }
    }

    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    *selfSlot = self;

    if (!md.retTypeName.empty() && findStruct(md.retTypeName))           // -> Counter：原样返回对象
    {
        if (ret.tag != Variant::TAG_OBJ && g_exec)
            perr("%s should return a %s\n", m.c_str(), md.retTypeName.c_str());
        g_voidCall = false;
        return yieldResult(ret, __ys.buf);
    }
    if (md.retType == TOK_VOID)
    {
        // 显式 -> void：把对象还回去，方便 a.m().n() 这么连着写
        g_voidCall = true;
        return yieldResult(self, __ys.buf);
    }
    ret = convByDecl(md.retType, ret, md.retNullable, md.retTypeName == "bool");
    if (md.hasRetFuncSig) checkRetFuncSig(ret, md.retFuncParams, md.name);   // -> func(int) -> bool

    // 没写返回类型：动态返回 body 里 return 的值（语句级不回显）
    g_voidCall = (md.retType == TOK_IDENT && md.retTypeName.empty());
    return yieldResult(ret, __ys.buf);
}

// 内置基类：Error。
// 用一段源码自己注册进去，而不是手工拼 StructDef，这样继承、super.init、e.message
// 全都走普通类的同一条路径，行为和用户自己写的类完全一致。
static void bootstrapBuiltinClasses()
{
    static bool done = false;
    if (done) return;
    done = true;
    if (findStruct("Error")) return;

    static const char *src =
        "class Error {\n"
        "    str message\n"
        "    init func(str m) { message = m }\n"
        "    func toString() -> str { return message }\n"
        "}\n";

    bool savedExec = g_exec;
    int savedErrs = g_errorCount;
    size_t savedFrames = frames.size();
    g_exec = true;
    try
    {
        Lexer lx(src);
        Parser p(lx);
        p.parseProgram();
    }
    catch (...)
    {
        // 内置类注册失败不该拖垮用户脚本，静默跳过
    }
    while (frames.size() > savedFrames) frames.pop_back();
    g_errorCount = savedErrs;
    g_exec = savedExec;
}

// ---------- 类的 static 方法 ----------
// Counter.make(3)：不建对象，本类的 static 字段以裸名临时进帧，执行完写回
Variant callStaticMethod(const std::string &cls, const std::string &m,
                         std::vector<Variant> &args, bool &found,
                         const std::vector<Variant *> *argSlots,
                         const std::vector<char> *given)
{
    found = false;
    std::string owner;
    const MethodDef *mdp = nullptr;
    std::vector<const StructDef *> schain = baseChainOf(cls);
    for (size_t ci = 0; ci < schain.size() && !mdp; ci++)      // 沿继承链往上找
    {
        const StructDef *s = schain[ci];
        for (auto &mm : s->methods)
            if (mm.name == m && mm.isStatic) { mdp = &mm; owner = s->name; break; }
    }
    if (!mdp) return Variant(0LL);
    MethodDef md = *mdp;              // 拷一份，防止中途变长
    found = true;

    if (md.isPrivate && (g_curClass.empty() || !isA(g_curClass, owner)))
    {
        if (g_exec) perr("%s.%s is private\n", owner.c_str(), m.c_str());
        found = false;
        return Variant(0LL);
    }
    if ((int)frames.size() > MAX_CALL_DEPTH)
    {
        if (g_exec) perr("call too deep (%s)\n", m.c_str());
        return Variant(0LL);
    }

    std::vector<Var> fr;
    std::vector<std::string> staticKeys;
    std::vector<Variant> staticOrig;      // 注入时的原值：裸名没被改就不写回
    const StructDef *os = findStruct(owner);
    if (os)
    {
        for (size_t i = 0; i < os->fields.size(); i++)
        {
            if (i >= os->fieldStatic.size() || !os->fieldStatic[i]) continue;
            std::string key = owner + "." + os->fields[i].first;
            auto it = g_statics.find(key);
            Variant v = (it != g_statics.end()) ? it->second : Variant(0LL);
            fr.push_back(makeVar(os->fields[i].first, v));
            staticKeys.push_back(key);
            staticOrig.push_back(v);
        }
    }
    for (size_t k = 0; k < md.params.size(); k++)
    {
        Variant av(0LL);
        bool hasArg = given ? (k < given->size() && (*given)[k]) : (k < args.size());
        if (hasArg) av = args[k];
        else if (k < md.hasDefault.size() && md.hasDefault[k])
        {
            if (k < md.defaultToks.size() && !md.defaultToks[k].empty())
            {
                frames.push_back(fr);
                frameLevel.push_back(false);
                bool okd = false;
                av = evalTokenExpr(md.defaultToks[k], okd);
                frames.pop_back();
                frameLevel.pop_back();
            }
            else av = md.defaults[k];
        }
        bool uniM2 = (k < md.paramTypeName.size() && md.paramTypeName[k].find('|') != std::string::npos);
        fr.push_back(makeVar(md.params[k].second,
                             uniM2 ? av : convByDecl(md.params[k].first, av,
                                        k < md.paramNullable.size() && md.paramNullable[k])));
    }
    size_t paramBase = fr.size() - md.params.size();   // 前面可能有注入的 static 字段
    frames.push_back(fr);
    frameLevel.push_back(false);

    YieldScope __ys;   // static 方法里的 yield 收集器
    FlowState savedFlow = g_flow;
    bool savedExec = g_exec;
    std::string savedClass = g_curClass;
    g_flow = FLOW_NORMAL;
    g_funcDepth++;
    g_curClass = owner;
    bool savedRetVoid = g_curRetVoid;
    g_curRetVoid = (md.retType == TOK_VOID);
    g_callStack.push_back({owner + "::" + m, g_errLine});

    Lexer tmp("");
    Parser runner(tmp);
    g_modScope.push_back(nullptr);
    g_modCtx.push_back(findStructRaw(owner) ? findStructRaw(owner)->modKey : "");
    ProfTimer __pt(owner + "::" + m);
    runWithDefers(runner, md.body, md.defers, md.statics);
    g_modCtx.pop_back();
    g_modScope.pop_back();

    g_curRetVoid = savedRetVoid;
    if (!g_callStack.empty()) g_callStack.pop_back();
    g_funcDepth--;
    g_curClass = savedClass;

    Variant ret(0LL);
    if (g_flow == FLOW_RETURN)
    {
        ret = g_retVal;
        g_flow = FLOW_NORMAL;
    }
    else g_flow = savedFlow;

    // 方法里用裸名改过的 static 字段写回（没改过的别覆盖 Counter.made 这类写法）
    for (size_t i = 0; i < staticKeys.size() && i < frames.back().size(); i++)
    {
        const Variant &now = varValue(frames.back()[i]);
        if (!eqVariant(now, staticOrig[i])) g_statics[staticKeys[i]] = now;
    }

    // 引用参数：把方法里改过的值写回调用方的变量
    if (argSlots)
    {
        for (size_t k = 0; k < md.byRef.size(); k++)
        {
            if (!md.byRef[k]) continue;
            size_t idx = paramBase + k;
            if (idx >= frames.back().size()) break;
            if (k < argSlots->size() && (*argSlots)[k])
                *(*argSlots)[k] = varValue(frames.back()[idx]);
            else if (g_exec)
                perr("argument %d of %s.%s must be a variable (declared as type &name)\n",
                     (int)k + 1, owner.c_str(), m.c_str());
        }
    }

    frames.pop_back();
    frameLevel.pop_back();
    g_exec = savedExec;

    if (!md.retTypeName.empty())
    {
        g_voidCall = false;
        return yieldResult(ret, __ys.buf);
    }
    ret = convByDecl(md.retType, ret, md.retNullable, md.retTypeName == "bool");
    if (md.hasRetFuncSig) checkRetFuncSig(ret, md.retFuncParams, md.name);   // -> func(int) -> bool
    g_voidCall = ((md.retType == TOK_IDENT && md.retTypeName.empty()) || md.retType == TOK_VOID);
    return yieldResult(ret, __ys.buf);
}

// ---------- 数组方法 ----------
// 判断一个比较器是 bool 谓词（真 = x 在前）还是三路（负 = x 在前）：
// 拿一对不相等的元素正反各调一次，bool 谓词只会回 0/1 而且两个方向必然相反；
// 出现负数或大于 1 的返回值，就说明作者写的是 C 风格的三路比较。
static bool cmpIsThreeWay(const std::string &fname, const ArrayT &arr)
{
    for (size_t i = 0; i + 1 < arr.size(); i++)
    {
        if (eqVariant(arr[i], arr[i + 1])) continue;
        std::vector<Variant> p1{arr[i], arr[i + 1]};
        std::vector<Variant> p2{arr[i + 1], arr[i]};
        bool f1 = false, f2 = false;
        Variant r1 = callFuncByName(fname, p1, f1);
        Variant r2 = callFuncByName(fname, p2, f2);
        if (!f1 || !f2) return false;
        long long v1 = toInt(r1), v2 = toInt(r2);
        return (v1 < 0 || v1 > 1 || v2 < 0 || v2 > 1);
    }
    return false;
}

// slot 指向真正的数组（变量本身或某个元素），所以 push/pop 这些能改到原数组
Variant applyArrayMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok)
{
    ok = true;
    if (slot->tag != Variant::TAG_ARRAY)
    {
        if (g_exec) perr(".%s needs an array, but got %s\n", m.c_str(), toStr(*slot).c_str());
        ok = false;
        return Variant(0LL);
    }
    ArrayT &a = arrOf(*slot);
    long long n = (long long)a.size();

    auto bad = [&](const char *msg) {
        if (g_exec) perr(".%s %s\n", m.c_str(), msg);
        ok = false;
        return Variant(0LL);
    };

    if (m == "push" || m == "append")
    {
        if (args.empty()) return bad("needs (value)");
        a.push_back(args[0]);
        return Variant((long long)a.size());
    }
    if (m == "pop")
    {
        if (a.empty()) return Variant::makeNull();   // 空数组弹空：给 null，不报错
        Variant v = a.back();
        a.pop_back();
        return v;
    }
    if (m == "insert")
    {
        if (args.size() < 2) return bad("needs (index, value)");
        long long i = toInt(args[0]);
        if (i < 0) i = 0;
        if (i > n) i = n;
        a.insert(a.begin() + i, args[1]);
        return Variant((long long)a.size());
    }
    if (m == "remove")
    {
        if (args.empty()) return bad("needs (index)");
        long long i = toInt(args[0]);
        if (i < 0 || i >= n) return bad("index out of range");
        Variant v = a[i];
        a.erase(a.begin() + i);
        return v;
    }
    if (m == "clear")
    {
        a.clear();
        return Variant(0LL);
    }
    if (m == "reverse")
    {
        std::reverse(a.begin(), a.end());
        return Variant(*slot);          // 返回自身，方便链式 a.reverse().join(",")
    }
    if (m == "sort" || m == "rsort")
    {
        bool desc = (m == "rsort");
        if (!args.empty() && args[0].tag == Variant::TAG_FUNC)
        {
            std::string fname = std::get<std::string>(args[0].data);
            if (!isFuncName(fname)) return bad("needs the name of a func");
            bool three = cmpIsThreeWay(fname, a);
            std::stable_sort(a.begin(), a.end(), [&](const Variant &x, const Variant &y) {
                std::vector<Variant> ca{x, y};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) return false;
                if (three) return toInt(r) < 0;   // 三路：负 = x 在前
                return isTruthy(r);               // bool 谓词：真 = x 在前
            });
            return Variant(*slot);
        }
        std::stable_sort(a.begin(), a.end(), [desc](const Variant &x, const Variant &y) {
            return desc ? variantLess(y, x) : variantLess(x, y);
        });
        return Variant(*slot);          // 返回自身，方便链式 a.sort().join(",")
    }
    // 不动的版本，方便链式：a.sorted().join(",")
    if (m == "sorted" || m == "rsorted")
    {
        bool desc = (m == "rsorted");
        ArrayT out = a;
        if (!args.empty() && args[0].tag == Variant::TAG_FUNC)
        {
            std::string fname = std::get<std::string>(args[0].data);
            if (!isFuncName(fname)) return bad("needs the name of a func");
            bool three = cmpIsThreeWay(fname, out);
            std::stable_sort(out.begin(), out.end(), [&](const Variant &x, const Variant &y) {
                std::vector<Variant> ca{x, y};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) return false;
                if (three) return toInt(r) < 0;   // 三路：负 = x 在前
                return isTruthy(r);               // bool 谓词：真 = x 在前
            });
            return Variant(out);
        }
        std::stable_sort(out.begin(), out.end(), [desc](const Variant &x, const Variant &y) {
            return desc ? variantLess(y, x) : variantLess(x, y);
        });
        return Variant(out);
    }
    if (m == "reversed")
    {
        ArrayT out = a;
        std::reverse(out.begin(), out.end());
        return Variant(out);
    }
    if (m == "len" || m == "size") return Variant(n);
    if (m == "first")
    {
        if (a.empty()) return Variant::makeNull();
        return a.front();
    }
    if (m == "last")
    {
        if (a.empty()) return Variant::makeNull();
        return a.back();
    }
    if (m == "clone")
    {
        ArrayT out = a;   // 浅拷贝：元素是值，改 out 不影响 a
        return Variant(out);
    }
    if (m == "unique")
    {
        ArrayT out;
        for (long long i = 0; i < n; i++)
        {
            bool dup = false;
            for (size_t k = 0; k < out.size(); k++)
                if (eqVariant(out[k], a[i])) { dup = true; break; }
            if (!dup) out.push_back(a[i]);
        }
        return Variant(out);
    }
    if (m == "avg")
    {
        if (n == 0) return Variant(0.0);
        double s = 0;
        for (long long i = 0; i < n; i++) s += toDouble(a[i]);
        return Variant(s / (double)n);
    }
    if (m == "flat" || m == "flatten")
    {
        long long depth = (args.empty()) ? 1 : toInt(args[0]);
        ArrayT out;
        std::function<void(const ArrayT &, long long)> go = [&](const ArrayT &src, long long d) {
            for (auto &x : src)
            {
                if (d > 0 && x.tag == Variant::TAG_ARRAY)
                    go(arrOf(x), d - 1);
                else
                    out.push_back(x);
            }
        };
        go(a, depth);
        return Variant(out);
    }
    if (m == "flatMap")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        ArrayT out;
        for (long long i = 0; i < n; i++)
        {
            std::vector<Variant> ca{a[i], Variant(i)};
            bool found = false;
            Variant r = callFuncByName(fname, ca, found);
            if (!found) break;
            if (r.tag == Variant::TAG_ARRAY)
            {
                const ArrayT &part = arrOf(r);
                for (auto &x : part) out.push_back(x);
            }
            else out.push_back(r);
        }
        return Variant(out);
    }
    if (m == "chunk")
    {
        if (args.empty()) return bad("needs (size)");
        long long k = toInt(args[0]);
        if (k <= 0) return bad("chunk size must be > 0");
        ArrayT out;
        for (long long i = 0; i < n; i += k)
        {
            ArrayT part;
            for (long long j = i; j < i + k && j < n; j++) part.push_back(a[j]);
            out.push_back(Variant(part));
        }
        return Variant(out);
    }
    if (m == "zip")
    {
        if (args.empty()) return bad("needs (array)");
        if (args[0].tag != Variant::TAG_ARRAY) return bad("needs (array)");
        const ArrayT &b = arrOf(args[0]);
        ArrayT out;
        long long k = std::min(n, (long long)b.size());
        for (long long i = 0; i < k; i++)
        {
            ArrayT pair{a[i], b[i]};
            out.push_back(Variant(pair));
        }
        return Variant(out);
    }
    if (m == "fill")
    {
        if (args.empty()) return bad("needs (value [, start, end])");
        long long s0 = (args.size() >= 2) ? toInt(args[1]) : 0;
        long long e0 = (args.size() >= 3) ? toInt(args[2]) : n;
        if (s0 < 0) s0 += n;
        if (e0 < 0) e0 += n;
        s0 = std::max(0LL, std::min(s0, n));
        e0 = std::max(0LL, std::min(e0, n));
        for (long long i = s0; i < e0; i++) a[i] = args[0];
        return Variant(*slot);
    }
    if (m == "shuffle")
    {
        static bool seeded = false;
        if (!seeded) { std::srand((unsigned)std::time(nullptr)); seeded = true; }
        for (long long i = n - 1; i > 0; i--)
        {
            long long j = (long long)(std::rand() % (i + 1));
            std::swap(a[i], a[j]);
        }
        return Variant(*slot);
    }
    if (m == "maxBy" || m == "minBy")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        if (a.empty()) return Variant::makeNull();
        bool wantMax = (m == "maxBy");
        Variant best = a[0], bestKey;
        bool haveKey = false;
        for (long long i = 0; i < n; i++)
        {
            std::vector<Variant> ca{a[i], Variant(i)};
            bool found = false;
            Variant key = callFuncByName(fname, ca, found);
            if (!found) break;
            if (!haveKey || (wantMax ? variantLess(bestKey, key) : variantLess(key, bestKey)))
            {
                bestKey = key;
                best = a[i];
                haveKey = true;
            }
        }
        return best;
    }
    if (m == "removeIf")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        ArrayT keep;
        long long removed = 0;
        for (long long i = 0; i < n; i++)
        {
            std::vector<Variant> ca{a[i], Variant(i)};
            bool found = false;
            Variant r = callFuncByName(fname, ca, found);
            if (!found) break;
            if (isTruthy(r)) removed++;
            else keep.push_back(a[i]);
        }
        a = keep;
        return Variant(removed);
    }
    if (m == "splice")
    {
        // splice(start, count [,...])：删掉一段并返回被删的元素，多余的实参插到原位置
        if (args.size() < 2) return bad("needs (start, count)");
        long long s0 = toInt(args[0]);
        long long cnt = toInt(args[1]);
        if (s0 < 0) s0 += n;
        s0 = std::max(0LL, std::min(s0, n));
        if (cnt < 0) cnt = 0;
        cnt = std::min(cnt, n - s0);
        ArrayT removed;
        for (long long i = 0; i < cnt; i++) removed.push_back(a[s0 + i]);
        a.erase(a.begin() + s0, a.begin() + s0 + cnt);
        for (size_t k = 2; k < args.size(); k++)
            a.insert(a.begin() + s0 + (long long)(k - 2), args[k]);
        return Variant(removed);
    }
    // find / findIndex：参数是回调就按谓词找，是普通值就当等值查找
    if (m == "find" || m == "findIndex")
    {
        if (args.empty()) return bad("needs (value or func)");
        bool byFunc = (args[0].tag == Variant::TAG_FUNC);
        std::string fname;
        if (byFunc) fname = std::get<std::string>(args[0].data);
        for (long long i = 0; i < n; i++)
        {
            bool hit = false;
            if (byFunc)
            {
                std::vector<Variant> ca{a[i], Variant(i)};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) break;
                hit = isTruthy(r);
            }
            else hit = eqVariant(a[i], args[0]);
            if (hit) return (m == "find") ? a[i] : Variant(i);
        }
        return (m == "find") ? Variant::makeNull() : Variant(-1LL);
    }
    if (m == "findLast" || m == "findLastIndex")
    {
        if (args.empty()) return bad("needs (value or func)");
        bool byFunc = (args[0].tag == Variant::TAG_FUNC);
        std::string fname;
        if (byFunc) fname = std::get<std::string>(args[0].data);
        for (long long i = (long long)a.size() - 1; i >= 0; i--)
        {
            bool hit = false;
            if (byFunc)
            {
                std::vector<Variant> ca{a[i], Variant(i)};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) break;
                hit = isTruthy(r);
            }
            else hit = eqVariant(a[i], args[0]);
            if (hit) return (m == "findLast") ? a[i] : Variant(i);
        }
        return (m == "findLast") ? Variant::makeNull() : Variant(-1LL);
    }
    if (m == "groupBy")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        DictT out;
        for (long long i = 0; i < n; i++)
        {
            if (i >= (long long)a.size()) break;
            std::vector<Variant> ca{a[i], Variant(i)};
            bool found = false;
            Variant k = callFuncByName(fname, ca, found);
            if (!found) break;
            std::string key = toStr(k);
            auto it = out.find(key);
            if (it == out.end()) out[key] = Variant(ArrayT{a[i]});
            else arrOf(it->second).push_back(a[i]);
        }
        return Variant::makeDict(out);
    }
    if (m == "every" || m == "some")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        bool wantAll = (m == "every");
        for (long long i = 0; i < n; i++)
        {
            if (i >= (long long)a.size()) break;
            std::vector<Variant> ca{a[i], Variant(i)};
            bool found = false;
            Variant r = callFuncByName(fname, ca, found);
            if (!found) break;
            bool t = isTruthy(r);
            if (wantAll && !t) return Variant(0LL);
            if (!wantAll && t) return Variant(1LL);
        }
        return Variant::makeBool(wantAll);
    }
    if (m == "contains" || m == "has")
    {
        if (args.empty()) return bad("needs (value)");
        for (long long i = 0; i < n; i++)
            if (eqVariant(a[i], args[0])) return Variant::makeBool(true);
        return Variant::makeBool(false);
    }
    if (m == "index" || m == "indexOf" || m == "indexof")
    {
        if (args.empty()) return bad("needs (value)");
        for (long long i = 0; i < n; i++)
            if (eqVariant(a[i], args[0])) return Variant(i);
        return Variant(-1LL);
    }
    if (m == "count")
    {
        if (args.empty()) return Variant(n);          // count() 就是 len()
        long long c = 0;
        for (long long i = 0; i < n; i++)
            if (eqVariant(a[i], args[0])) c++;
        return Variant(c);
    }
    if (m == "slice")
    {
        if (args.empty()) return bad("needs (start [, end])");
        long long s0 = toInt(args[0]);
        long long e0 = (args.size() >= 2) ? toInt(args[1]) : n;
        if (s0 < 0) s0 += n;
        if (e0 < 0) e0 += n;
        s0 = std::max(0LL, std::min(s0, n));
        e0 = std::max(0LL, std::min(e0, n));
        ArrayT out;
        for (long long i = s0; i < e0; i++) out.push_back(a[i]);
        return Variant(out);
    }
    if (m == "concat")
    {
        if (args.empty()) return bad("needs (array or value)");
        ArrayT out = a;   // 拷一份，不改自己
        if (args[0].tag == Variant::TAG_ARRAY)
        {
            const ArrayT &b = arrOf(args[0]);
            for (size_t i = 0; i < b.size(); i++) out.push_back(b[i]);
        }
        else out.push_back(args[0]);
        return Variant(out);
    }
    if (m == "join")
    {
        std::string sep = args.empty() ? std::string("") : toStr(args[0]);
        std::string out;
        for (long long i = 0; i < n; i++)
        {
            if (i) out += sep;
            out += toStr(a[i]);
        }
        return Variant(out);
    }
    if (m == "sum")
    {
        bool anyF = false;
        for (long long i = 0; i < n; i++)
            if (a[i].tag == Variant::TAG_FLOAT) anyF = true;
        if (anyF)
        {
            double s = 0;
            for (long long i = 0; i < n; i++) s += toDouble(a[i]);
            return Variant(s);
        }
        long long s = 0;
        for (long long i = 0; i < n; i++) s += toInt(a[i]);
        return Variant(s);
    }
    if (m == "min" || m == "max")
    {
        if (a.empty()) return Variant::makeNull();   // 空数组给 null（和 first/last 一致）
        bool wantMax = (m == "max");
        Variant best = a[0];
        for (long long i = 1; i < n; i++)
        {
            bool better = wantMax ? variantLess(best, a[i]) : variantLess(a[i], best);
            if (better) best = a[i];
        }
        return best;
    }
    if (m == "map" || m == "filter" || m == "each" || m == "reduce")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");

        if (m == "map")
        {
            ArrayT out;
            for (long long i = 0; i < n; i++)
            {
                if (i >= (long long)a.size()) break;
                Variant elem = a[i];
                std::vector<Variant> ca{elem, Variant(i)};
                bool found = false;
                out.push_back(callFuncByName(fname, ca, found));
                if (!found) break;
            }
            return Variant(out);
        }
        if (m == "filter")
        {
            ArrayT out;
            for (long long i = 0; i < n; i++)
            {
                if (i >= (long long)a.size()) break;
                Variant elem = a[i];
                std::vector<Variant> ca{elem, Variant(i)};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) break;
                if (isTruthy(r)) out.push_back(elem);
            }
            return Variant(out);
        }
        if (m == "each")
        {
            for (long long i = 0; i < n; i++)
            {
                if (i >= (long long)a.size()) break;
                Variant elem = a[i];
                std::vector<Variant> ca{elem, Variant(i)};
                bool found = false;
                callFuncByName(fname, ca, found);
                if (!found || g_flow != FLOW_NORMAL) break;
            }
            return Variant(0LL);
        }
        // reduce
        Variant acc = (args.size() >= 2) ? args[1] : Variant(0LL);
        for (long long i = 0; i < n; i++)
        {
            if (i >= (long long)a.size()) break;
            Variant elem = a[i];
            std::vector<Variant> ca{acc, elem, Variant(i)};
            bool found = false;
            acc = callFuncByName(fname, ca, found);
            if (!found) break;
        }
        return acc;
    }

    if (g_exec) perr("unknown method .%s\n", m.c_str());
    ok = false;
    return Variant(0LL);
}

// ---------- 字符串方法：s.upper() / s.trim() / s.split(",") ... ----------
// 会改自身的：upper / lower / trim（顺便把新值返回，赋值和直接调用都能用）
Variant applyStrMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok)
{
    ok = true;
    std::string s = toStr(*slot);
    auto bad = [&](const char *msg) {
        if (g_exec) perr(".%s %s\n", m.c_str(), msg);
        ok = false;
        return Variant(0LL);
    };

    if (m == "upper" || m == "lower" || m == "toUpper" || m == "toLower")
    {
        bool up = (m == "upper" || m == "toUpper");
        for (auto &c : s)
            if ((unsigned char)c < 128) c = (char)(up ? toupper((unsigned char)c) : tolower((unsigned char)c));
        *slot = Variant(s);
        return Variant(s);
    }
    if (m == "trim" || m == "strip")
    {
        int b = 0, e = (int)s.size();
        while (b < e && isspace((unsigned char)s[b])) b++;
        while (e > b && isspace((unsigned char)s[e - 1])) e--;
        s = s.substr(b, e - b);
        *slot = Variant(s);
        return Variant(s);
    }
    if (m == "ltrim" || m == "trimLeft")
    {
        int b = 0;
        while (b < (int)s.size() && isspace((unsigned char)s[b])) b++;
        s = s.substr(b);
        *slot = Variant(s);
        return Variant(s);
    }
    if (m == "rtrim" || m == "trimRight")
    {
        int e = (int)s.size();
        while (e > 0 && isspace((unsigned char)s[e - 1])) e--;
        s = s.substr(0, e);
        *slot = Variant(s);
        return Variant(s);
    }
    if (m == "reverse")
    {
        std::string out;
        int total = utf8Len(s);
        for (int i = total - 1; i >= 0; i--) out += toCharString(utf8AtVariant(s, i));
        *slot = Variant(out);
        return Variant(out);
    }
    if (m == "padLeft" || m == "padRight" || m == "padStart" || m == "padEnd")
    {
        if (args.empty()) return bad("needs (width [, fill])");
        long long width = toInt(args[0]);
        std::string fill = (args.size() >= 2) ? toStr(args[1]) : std::string(" ");
        if (fill.empty()) fill = " ";
        long long cur = utf8Len(s);
        if (width <= cur) return Variant(s);
        std::string pad;
        while ((long long)utf8Len(pad) < width - cur) pad += fill;
        pad = utf8Substr(pad, 0, width - cur);
        bool left = (m == "padLeft" || m == "padStart");
        return Variant(left ? pad + s : s + pad);
    }
    if (m == "capitalize")
    {
        if (s.empty()) return Variant(s);
        std::string out = s;
        if ((unsigned char)out[0] < 128) out[0] = (char)toupper((unsigned char)out[0]);
        for (size_t i = 1; i < out.size(); i++)
            if ((unsigned char)out[i] < 128) out[i] = (char)tolower((unsigned char)out[i]);
        return Variant(out);
    }
    if (m == "title")
    {
        std::string out = s;
        bool start = true;
        for (size_t i = 0; i < out.size(); i++)
        {
            unsigned char c = (unsigned char)out[i];
            if (c >= 128) { start = false; continue; }
            if (isspace(c)) { start = true; continue; }
            out[i] = (char)(start ? toupper(c) : tolower(c));
            start = false;
        }
        return Variant(out);
    }
    if (m == "charAt" || m == "char")
    {
        if (args.empty()) return bad("needs (index)");
        long long i = toInt(args[0]);
        if (i < 0) i += utf8Len(s);
        if (i < 0 || i >= (long long)utf8Len(s)) return Variant(std::string(""));
        return utf8AtVariant(s, i);
    }
    if (m == "lines" || m == "splitLines")
    {
        ArrayT out;
        std::string cur;
        for (size_t i = 0; i < s.size(); i++)
        {
            if (s[i] == '\n')
            {
                if (!cur.empty() && cur.back() == '\r') cur.pop_back();
                out.push_back(Variant(cur));
                cur.clear();
            }
            else cur += s[i];
        }
        if (!cur.empty())
        {
            if (cur.back() == '\r') cur.pop_back();
            out.push_back(Variant(cur));
        }
        return Variant(out);
    }
    if (m == "substring")
    {
        if (args.empty()) return bad("needs (start [, end])");
        long long st = toInt(args[0]);
        long long en = (args.size() >= 2) ? toInt(args[1]) : utf8Len(s);
        if (st < 0) st += utf8Len(s);
        if (en < 0) en += utf8Len(s);
        if (st < 0) st = 0;
        if (en > (long long)utf8Len(s)) en = utf8Len(s);
        if (en <= st) return Variant(std::string(""));
        return Variant(utf8Substr(s, st, en - st));
    }
    if (m == "byteLen")
    {
        return Variant((long long)s.size());
    }
    if (m == "len" || m == "size") return Variant((long long)utf8Len(s));
    // count()：长度；count(子串)：不重叠出现次数
    if (m == "count")
    {
        if (args.empty()) return Variant((long long)utf8Len(s));
        std::string sub = toStr(args[0]);
        if (sub.empty()) return Variant(0LL);
        long long c = 0;
        size_t p = 0;
        while ((p = s.find(sub, p)) != std::string::npos) { c++; p += sub.size(); }
        return Variant(c);
    }
    // 字符串转数字：解析到第一个非数字为止，读不到数字给 0
    if (m == "toInt")
    {
        size_t b = 0;
        while (b < s.size() && isspace((unsigned char)s[b])) b++;
        bool neg = false;
        if (b < s.size() && (s[b] == '+' || s[b] == '-')) { neg = (s[b] == '-'); b++; }
        long long v = 0;
        bool any = false;
        while (b < s.size() && isdigit((unsigned char)s[b])) { v = v * 10 + (s[b] - '0'); b++; any = true; }
        if (!any) return Variant(0LL);
        return Variant((long long)(neg ? -v : v));
    }
    if (m == "toFloat")
    {
        const char *cs = s.c_str();
        char *endp = nullptr;
        double d = strtod(cs, &endp);
        if (endp == cs) return Variant(0.0);
        return Variant(d);
    }
    if (m == "contains" || m == "has")
    {
        if (args.empty()) return bad("needs (sub)");
        return Variant::makeBool(s.find(toStr(args[0])) != std::string::npos);
    }
    if (m == "find" || m == "index" || m == "indexOf" || m == "indexof")
    {
        if (args.empty()) return bad("needs (sub)");
        size_t p = s.find(toStr(args[0]));
        if (p == std::string::npos) return Variant(-1LL);
        return Variant((long long)utf8Len(s.substr(0, p)));   // 返回字符下标
    }
    if (m == "startsWith" || m == "startswith")
    {
        if (args.empty()) return bad("needs (prefix)");
        std::string p = toStr(args[0]);
        return Variant::makeBool(s.compare(0, p.size(), p) == 0);
    }
    if (m == "endsWith" || m == "endswith")
    {
        if (args.empty()) return bad("needs (suffix)");
        std::string p = toStr(args[0]);
        if (p.size() > s.size()) return Variant(0LL);
        return Variant::makeBool(s.compare(s.size() - p.size(), p.size(), p) == 0);
    }
    if (m == "replace" || m == "replaceAll")
    {
        if (args.size() < 2) return bad("needs (from, to)");
        std::string from = toStr(args[0]), to = toStr(args[1]);
        if (from.empty()) return bad("from must not be empty");
        std::string out;
        size_t i = 0;
        while (true)
        {
            size_t p = s.find(from, i);
            if (p == std::string::npos) { out += s.substr(i); break; }
            out += s.substr(i, p - i) + to;
            i = p + from.size();
        }
        return Variant(out);
    }
    if (m == "repeat")
    {
        if (args.empty()) return bad("needs (n)");
        long long n = toInt(args[0]);
        if (n < 0) return bad("repeat count must be >= 0");
        std::string out;
        for (long long i = 0; i < n; i++) out += s;
        return Variant(out);
    }
    if (m == "substr" || m == "slice")
    {
        if (args.empty()) return bad("needs (start [, count])");
        long long st = toInt(args[0]);
        long long cnt = (args.size() >= 2) ? toInt(args[1]) : -1;
        return Variant(utf8Substr(s, st, cnt));
    }
    if (m == "at")
    {
        if (args.empty()) return bad("needs (index)");
        long long i = normIdx(toInt(args[0]), (long long)utf8Len(s));
        if (i < 0 || i >= (long long)utf8Len(s)) return bad("index out of range");
        return utf8AtVariant(s, i);
    }
    if (m == "charCodeAt" || m == "codePointAt" || m == "ord")
    {
        if (args.empty()) return bad("needs (index)");
        long long i = normIdx(toInt(args[0]), (long long)utf8Len(s));
        if (i < 0 || i >= (long long)utf8Len(s)) return bad("index out of range");
        return Variant(toInt(utf8AtVariant(s, i)));
    }
    if (m == "split")
    {
        if (args.empty()) return bad("needs (sep)");
        std::string sep = toStr(args[0]);
        if (sep.empty()) return bad("sep must not be empty");
        ArrayT out;
        size_t i = 0;
        while (true)
        {
            size_t p = s.find(sep, i);
            if (p == std::string::npos) { out.push_back(Variant(s.substr(i))); break; }
            out.push_back(Variant(s.substr(i, p - i)));
            i = p + sep.size();
        }
        return Variant(out);
    }
    if (m == "chars")
    {
        ArrayT out;
        for (int i = 0; i < utf8Len(s); i++) out.push_back(utf8AtVariant(s, i));
        return Variant(out);
    }
    if (m == "join")
    {
        if (args.empty()) return bad("needs (array)");
        if (args[0].tag != Variant::TAG_ARRAY) return bad("needs (array)");
        ArrayT &a = arrOf(args[0]);
        std::string out;
        for (size_t i = 0; i < a.size(); i++)
        {
            if (i) out += s;
            out += toStr(a[i]);
        }
        return Variant(out);
    }

    if (g_exec) perr("unknown string method .%s\n", m.c_str());
    ok = false;
    return Variant(0LL);
}

// ---------- 字典方法：d.keys() / d.has(k) / d.remove(k) ... ----------
Variant applyDictMethod(const std::string &m, Variant *slot, std::vector<Variant> &args, bool &ok)
{
    ok = true;
    DictT &d = dictOf(*slot);
    auto bad = [&](const char *msg) {
        if (g_exec) perr(".%s %s\n", m.c_str(), msg);
        ok = false;
        return Variant(0LL);
    };

    // 用户可见的遍历统一按插入顺序（DictT 内部仍是 map 序，这里取一份快照）
    std::vector<std::string> ord = dictKeysOrdered(d);

    if (m == "map" || m == "filter" || m == "forEach" || m == "each")
    {
        if (args.empty()) return bad("needs (func)");
        std::string fname;
        if (args[0].tag == Variant::TAG_FUNC) fname = std::get<std::string>(args[0].data);
        else fname = toStr(args[0]);
        if (!isFuncName(fname)) return bad("needs the name of a func");
        if (m == "map")
        {
            ArrayT out;
            for (auto &k : ord)
            {
                auto it = d.find(k);
                if (it == d.end()) continue;
                std::vector<Variant> ca{Variant(k), it->second};
                bool found = false;
                out.push_back(callFuncByName(fname, ca, found));
                if (!found) break;
            }
            return Variant(out);
        }
        if (m == "filter")
        {
            DictT out;
            for (auto &k : ord)
            {
                auto it = d.find(k);
                if (it == d.end()) continue;
                std::vector<Variant> ca{Variant(k), it->second};
                bool found = false;
                Variant r = callFuncByName(fname, ca, found);
                if (!found) break;
                if (isTruthy(r)) out[k] = it->second;
            }
            return Variant::makeDict(out);   // 返回新字典，不动原字典
        }
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it == d.end()) continue;
            std::vector<Variant> ca{Variant(k), it->second};
            bool found = false;
            callFuncByName(fname, ca, found);
            if (!found || g_flow != FLOW_NORMAL) break;
        }
        return Variant(0LL);
    }
    if (m == "invert")
    {
        DictT out;
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it == d.end()) continue;
            out[toStr(it->second)] = Variant(k);
        }
        return Variant::makeDict(out);
    }
    if (m == "pick" || m == "omit")
    {
        if (args.empty()) return bad("needs (keys array)");
        ArrayT keys;
        if (args[0].tag == Variant::TAG_ARRAY) keys = arrOf(args[0]);
        else keys = ArrayT{args[0]};
        std::set<std::string> ks;
        for (auto &k : keys) ks.insert(toStr(k));
        DictT out;
        bool wantPick = (m == "pick");
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it == d.end()) continue;
            bool in = ks.count(k) > 0;
            if (in == wantPick) out[k] = it->second;
        }
        return Variant::makeDict(out);
    }
    if (m == "clone")
    {
        DictT out;   // 浅拷贝：键顺序也照抄
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it != d.end()) out[k] = it->second;
        }
        return Variant::makeDict(out);
    }
    if (m == "len" || m == "size" || m == "count") return Variant((long long)d.size());
    if (m == "keys")
    {
        ArrayT out;
        for (auto &k : ord) out.push_back(Variant(k));
        return Variant(out);
    }
    if (m == "name" || m == "keyOf")
    {
        // 按值反查键名：enum 用 Color.name(1) → "GREEN"，找不到给 null
        if (args.empty()) return bad("needs (value)");
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it != d.end() && eqVariant(it->second, args[0])) return Variant(k);
        }
        return Variant::makeNull();
    }
    if (m == "value")
    {
        // 按键名取值：Color.value("RED") → 0，没有这个键给 null
        if (args.empty()) return bad("needs (key)");
        auto it = d.find(toStr(args[0]));
        return it == d.end() ? Variant::makeNull() : it->second;
    }
    if (m == "values")
    {
        ArrayT out;
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it != d.end()) out.push_back(it->second);
        }
        return Variant(out);
    }
    if (m == "items")
    {
        ArrayT out;
        for (auto &k : ord)
        {
            auto it = d.find(k);
            if (it == d.end()) continue;
            ArrayT pair{Variant(k), it->second};
            out.push_back(Variant(pair));
        }
        return Variant(out);
    }
    if (m == "has" || m == "contains" || m == "containsKey")
    {
        if (args.empty()) return bad("needs (key)");
        return Variant::makeBool(d.count(toStr(args[0])));
    }
    if (m == "get")
    {
        if (args.empty()) return bad("needs (key [, default])");
        auto it = d.find(toStr(args[0]));
        if (it == d.end()) return (args.size() >= 2) ? args[1] : Variant::makeNull();
        return it->second;
    }
    if (m == "set")
    {
        if (args.size() < 2) return bad("needs (key, value)");
        d[toStr(args[0])] = args[1];
        return args[1];
    }
    if (m == "remove" || m == "delete")
    {
        if (args.empty()) return bad("needs (key)");
        std::string k = toStr(args[0]);
        auto it = d.find(k);
        if (it == d.end()) return Variant::makeNull();
        Variant v = it->second;
        d.erase(it);
        return v;
    }
    if (m == "clear")
    {
        d.clear();
        return Variant(0LL);
    }
    if (m == "merge")
    {
        if (args.empty() || args[0].tag != Variant::TAG_DICT) return bad("needs (dict)");
        DictT &o = dictOf(args[0]);
        for (auto &kv : o) d[kv.first] = kv.second;
        return Variant((long long)d.size());
    }

    // 模块命名空间里没有这个名字时退回内置函数：import time 之后 time.sleep(...) 也能用
    if (isBuiltinName(m) && g_exec)
    {
        std::vector<Variant> a2 = args;
        return callBuiltin(m, a2);
    }

    if (g_exec) perr("unknown dict method .%s\n", m.c_str());
    ok = false;
    return Variant(0LL);
}
std::string evalSnippet(const std::string &code)
{
    // 片段前面常带空格（${ (a+b) * 2 } 这种写法），而 Lexer 会把行首空格当缩进 → INDENT token，
    // 所以先裁掉首尾空白再解析
    size_t b = code.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = code.find_last_not_of(" \t\r\n");
    std::string clean = code.substr(b, e - b + 1);
    Lexer lex(clean);
    Parser p(lex);
    return toStr(p.parseExpr());
}

Variant evalSnippetVar(const std::string &code)
{
    size_t b = code.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return Variant();
    size_t e = code.find_last_not_of(" \t\r\n");
    std::string clean = code.substr(b, e - b + 1);
    Lexer lex(clean);
    Parser p(lex);
    return p.parseExpr();
}

// f-string 里的格式说明符：{v:.2f} {v:8.2f} {v:<6} {v:,} {v:x} {v:%}
// 判断一段字符串像不像格式说明符（.2f / >8 / 05d / ,d …），
// 用来在 ${expr:spec} 里区分「格式说明符」和三元表达式的冒号
static bool isFmtSpecStr(const std::string &s)
{
    if (s.empty() || s.size() > 12) return false;
    int digits = 0;
    for (char c : s)
    {
        if (c >= '0' && c <= '9') { digits++; continue; }
        if (strchr(".<>^,+-#fsdxXeEgGob% ", c)) continue;
        return false;
    }
    return digits > 0 || s[0] == '.' || s[0] == '>' || s[0] == '<' || s[0] == '^' || s[0] == ',' ||
           (s.size() == 1 && strchr("dfsexXobg%", s[0]) != nullptr);
}

std::string applyFmtSpec(const Variant &v, const std::string &spec)
{
    if (spec.empty()) return toStr(v);

    char align = 0, fillc = ' ';
    size_t i = 0;
    if (spec.size() >= 2 && (spec[1] == '<' || spec[1] == '>' || spec[1] == '^'))
    {
        fillc = spec[0];
        align = spec[1];
        i = 2;
    }
    else if (spec[0] == '<' || spec[0] == '>' || spec[0] == '^')
    {
        align = spec[0];
        i = 1;
    }
    long long width = 0;
    bool hasWidth = false;
    while (i < spec.size() && isdigit((unsigned char)spec[i]))
    {
        width = width * 10 + (spec[i] - '0');
        hasWidth = true;
        i++;
    }
    bool comma = false;
    if (i < spec.size() && spec[i] == ',') { comma = true; i++; }
    int prec = -1;
    if (i < spec.size() && spec[i] == '.')
    {
        i++;
        prec = 0;
        while (i < spec.size() && isdigit((unsigned char)spec[i]))
        {
            prec = prec * 10 + (spec[i] - '0');
            i++;
        }
        if (prec < 0) prec = 0;
    }
    char type = 0;
    bool percent = false;
    if (i < spec.size())
    {
        type = spec[i];
        if (type == '%') percent = true;
        i++;
    }

    std::string body;
    char buf[160];
    bool isFloatVal = (v.tag == Variant::TAG_FLOAT);

    // 千分位分组：整数部分每三位插一个逗号，符号 / 小数 / 科学计数法指数都保留
    auto groupCommas = [](const std::string &s) -> std::string {
        std::string sign, t = s;
        if (!t.empty() && (t[0] == '-' || t[0] == '+')) { sign = t.substr(0, 1); t = t.substr(1); }
        std::string exp;
        size_t ep = t.find_first_of("eE");
        if (ep != std::string::npos) { exp = t.substr(ep); t = t.substr(0, ep); }
        std::string ip = t, fp;
        size_t dot = t.find('.');
        if (dot != std::string::npos) { ip = t.substr(0, dot); fp = t.substr(dot); }
        bool allDigits = true;
        for (char ch : ip) if (!isdigit((unsigned char)ch)) { allDigits = false; break; }
        if (!allDigits) return s;   // inf / nan / 别的东西原样返回
        std::string grouped;
        int c = 0;
        for (int k = (int)ip.size() - 1; k >= 0; k--)
        {
            grouped = ip[k] + grouped;
            if (++c % 3 == 0 && k > 0) grouped = "," + grouped;
        }
        return sign + grouped + fp + exp;
    };

    if (percent)
    {
        double d = toDouble(v) * 100.0;
        snprintf(buf, sizeof(buf), "%.*f%%", prec < 0 ? 1 : prec, d);
        body = buf;
        if (comma) body = groupCommas(body);
    }
    else if (type == 'd' || type == 'i')
    {
        snprintf(buf, sizeof(buf), "%lld", toInt(v));
        body = buf;
        if (comma) body = groupCommas(body);
    }
    else if (type == 'f' || type == 'e' || type == 'E' || type == 'g' || type == 'G')
    {
        double d = toDouble(v);
        std::string f = "%." + std::to_string(prec < 0 ? 6 : prec);
        f += type;
        snprintf(buf, sizeof(buf), f.c_str(), d);
        body = buf;
        if (comma) body = groupCommas(body);
    }
    else if (type == 'x' || type == 'X' || type == 'o' || type == 'b')
    {
        long long n = toInt(v);
        bool neg = n < 0;
        unsigned long long u = neg ? (unsigned long long)(-n) : (unsigned long long)n;
        std::string dg;
        if (type == 'b')
        {
            if (u == 0) dg = "0";
            while (u) { dg = char('0' + (u & 1)) + dg; u >>= 1; }
        }
        else
        {
            int base = (type == 'o') ? 8 : 16;
            const char *tab = (type == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
            if (u == 0) dg = "0";
            while (u) { dg = tab[u % base] + dg; u /= base; }
        }
        if (prec > 0) while ((int)dg.size() < prec) dg = "0" + dg;
        body = (neg ? "-" : "") + dg;
    }
    else
    {
        if (prec >= 0)
        {
            snprintf(buf, sizeof(buf), "%.*f", prec, toDouble(v));
            body = buf;
        }
        else body = toStr(v);
        if (comma) body = groupCommas(body);
    }
    (void)isFloatVal;

    if (hasWidth && (long long)body.size() < width)
    {
        long long pad = width - (long long)body.size();
        if (align == '<') body = body + std::string(pad, fillc);
        else if (align == '^')
        {
            long long l = pad / 2;
            body = std::string(l, fillc) + body + std::string(pad - l, fillc);
        }
        else body = std::string(pad, fillc) + body;
    }
    return body;
}

// {name}、{a + 1}、{arr[0]}、{int(c)} 都支持；{{ }} 输出字面量花括号
std::string resolveFString(const std::string &raw)
{
    std::string out;
    int i = 0;
    int n = (int)raw.size();
    while (i < n)
    {
        // f"${x}" 和 f"{x}" 等价：$ 只是装饰，跳过它；\${ 输出字面 ${
        if (raw[i] == '\\' && i + 2 < n && raw[i + 1] == '$' && raw[i + 2] == '{')
        {
            out += "${";
            i += 3;
            continue;
        }
        if (raw[i] == '$' && i + 1 < n && raw[i + 1] == '{')
        {
            i++;
            continue;
        }
        if (raw[i] == '{')
        {
            if (i + 1 < n && raw[i + 1] == '{')
            {
                out += '{';
                i += 2;
                continue;
            }
            i++;
            std::string code;
            int depth = 0;
            while (i < n && !(raw[i] == '}' && depth == 0))
            {
                if (raw[i] == '{') depth++;
                else if (raw[i] == '}') depth--;
                code += raw[i];
                i++;
            }
            if (i < n) i++; // 吃掉 }
            // {expr:spec}：顶层冒号后面是格式说明符
            std::string spec;
            {
                int d2 = 0;
                bool inQ = false;
                char qc = 0;
                for (size_t k = 0; k < code.size(); k++)
                {
                    char ch = code[k];
                    if (inQ)
                    {
                        if (ch == qc && (k == 0 || code[k - 1] != '\\')) inQ = false;
                        continue;
                    }
                    if (ch == '"' || ch == '\'') { inQ = true; qc = ch; continue; }
                    if (ch == '(' || ch == '[' || ch == '{') d2++;
                    else if (ch == ')' || ch == ']' || ch == '}') d2--;
                    else if (ch == ':' && d2 == 0)
                    {
                        spec = code.substr(k + 1);
                        code = code.substr(0, k);
                        break;
                    }
                }
                if (spec.find('{') != std::string::npos) spec.clear();
            }
            if (spec.empty()) out += evalSnippet(code);
            else out += applyFmtSpec(evalSnippetVar(code), spec);
        }
        else if (raw[i] == '}' && i + 1 < n && raw[i + 1] == '}')
        {
            out += '}';
            i += 2;
        }
        else
        {
            out += raw[i];
            i++;
        }
    }
    return out;
}

// 普通字符串里的 ${expr} 插值：只有 ${...} 会被求值，其他字符（包括单独的 { }）原样保留。
// 想输出字面 ${ 就写 \${。
std::string resolveDollarInterp(const std::string &raw)
{
    std::string out;
    size_t i = 0, n = raw.size();
    while (i < n)
    {
        if (raw[i] == '\\' && i + 2 < n && raw[i + 1] == '$' && raw[i + 2] == '{')
        {
            out += "${";
            i += 3;
            continue;
        }
        if (raw[i] == '$' && i + 1 < n && raw[i + 1] == '{')
        {
            i += 2;
            std::string code;
            int depth = 1;
            bool inQ = false;
            char qc = 0;
            while (i < n)
            {
                char ch = raw[i];
                if (inQ)
                {
                    if (ch == '\\' && i + 1 < n) { code += ch; code += raw[i + 1]; i += 2; continue; }
                    if (ch == qc) inQ = false;
                    code += ch;
                    i++;
                    continue;
                }
                if (ch == '"' || ch == '\'') { inQ = true; qc = ch; code += ch; i++; continue; }
                if (ch == '{') depth++;
                else if (ch == '}')
                {
                    depth--;
                    if (depth == 0) { i++; break; }
                }
                code += ch;
                i++;
            }
            if (depth != 0) perr("unclosed ${ in string\n");
            // ${expr:spec}：顶层冒号后面是格式说明符（和 f"{expr:spec}" 同一套）
            std::string dspec;
            {
                int d2 = 0;
                bool inQ2 = false;
                char qc2 = 0;
                for (size_t k = 0; k < code.size(); k++)
                {
                    char ch = code[k];
                    if (inQ2)
                    {
                        if (ch == qc2 && (k == 0 || code[k - 1] != '\\')) inQ2 = false;
                        continue;
                    }
                    if (ch == '"' || ch == '\'') { inQ2 = true; qc2 = ch; continue; }
                    if (ch == '(' || ch == '[' || ch == '{') d2++;
                    else if (ch == ')' || ch == ']' || ch == '}') d2--;
                    else if (ch == ':' && d2 == 0 && code.find('?') == std::string::npos)
                    {
                        std::string cand = code.substr(k + 1);
                        if (isFmtSpecStr(cand))
                        {
                            dspec = cand;
                            code = code.substr(0, k);
                        }
                        break;
                    }
                }
            }
            if (dspec.empty()) out += evalSnippet(code);
            else out += applyFmtSpec(evalSnippetVar(code), dspec);
            continue;
        }
        out += raw[i];
        i++;
    }
    return out;
}

// ---------- 入口 ----------
std::string readFile(const char *path)
{
    std::ifstream f(ioPath(path));
    if (!f.is_open())
    {
        perr("cannot open file %s\n", path);
        exit(1);
    }
    std::string content;
    char ch;
    while (f.get(ch))
        content.push_back(ch);
    f.close();

    // 去掉 Windows 记事本/VS Code 可能写入的 UTF-8 BOM，否则第一个 token 会解析失败
    if (content.size() >= 3 &&
        (unsigned char)content[0] == 0xEF &&
        (unsigned char)content[1] == 0xBB &&
        (unsigned char)content[2] == 0xBF)
    {
        content.erase(0, 3);
    }
    return content;
}

#ifdef _WIN32
// 控制台里只有自己一个进程 => 这个窗口是系统为本次运行新建的
// （双击 / 把 .es 拖到 esc.exe 上就是这种情况），程序结束窗口会立刻消失，必须停住
static bool isOwnConsole()
{
    // stdout 不是字符设备（ConPTY / 管道 / 重定向），说明外面有人在接输出，
    // 不是「系统为本程序新建的控制台窗口」，不能停住等回车
    if (GetFileType(GetStdHandle(-11)) != 2 /* FILE_TYPE_CHAR */) return false;
    unsigned long list[16];
    unsigned long n = GetConsoleProcessList(list, 16);
    return n <= 1;
}
#endif

#ifdef ESC_EMBED_SCRIPT
// 打包模式：脚本内容编进 exe 里，运行时不再读文件
static const char *g_embedSrc = ESC_EMBED_SCRIPT;
#endif

static bool pathExists(const std::string &p)
{
    std::ifstream f(ioPath(p).c_str(), std::ios::binary);
    return f.good();
}

// 扫源码里的 import "x.esc"，把依赖文件内容收集起来（key = 文件名）
static void collectLibImports(const std::string &filePath,
                              std::map<std::string, std::string> &libs, int depth)
{
    if (depth > 6) return;
    std::string src = readFile(filePath.c_str());
    size_t pos = 0;
    while ((pos = src.find("import", pos)) != std::string::npos)
    {
        if (pos > 0)
        {
            char pc = src[pos - 1];
            if (isalnum((unsigned char)pc) || pc == '_') { pos += 6; continue; }
        }
        size_t q = pos + 6;
        while (q < src.size() && (src[q] == ' ' || src[q] == '\t')) q++;
        std::string rel;
        if (q < src.size() && src[q] == '"')
        {
            size_t e = src.find('"', q + 1);
            if (e == std::string::npos) break;
            rel = src.substr(q + 1, e - q - 1);
            pos = e + 1;
        }
        else
        {
            // 裸写法也要收：import lib/time.esc as tm / import io.esc
            // 以前只认 import "x.esc"，用裸写法的脚本打出来的 exe 里一个库都没有，
            // 运行时满屏 cannot open lib/xxx.esc
            size_t e = q;
            while (e < src.size() && !isspace((unsigned char)src[e]) && src[e] != ';' && src[e] != ',' && src[e] != '#')
                e++;
            rel = src.substr(q, e - q);
            pos = (e > q) ? e : q + 1;
        }
        if (rel.empty()) continue;

        // import "pkg:xxx"：把 ~/.esc/pkg 里那个文件也收进来（按文件名进内嵌表）
        if (rel.compare(0, 4, "pkg:") == 0)
        {
            std::string psrc, preal;
            if (resolvePkgImport(rel.substr(4), psrc, preal))
            {
                std::string pbase = pathBaseName(preal);
                if (!libs.count(pbase)) { libs[pbase] = psrc; collectLibImports(preal, libs, depth + 1); }
            }
            continue;
        }

        // 裸模块名（import math）运行期会自动补 .esc，收集时也得补，否则打出来的 exe 里缺这个库
        std::string relEsc = rel;
        bool hasEsc = relEsc.size() > 4 && relEsc.compare(relEsc.size() - 4, 4, ".esc") == 0;
        if (!hasEsc) relEsc += ".esc";
        std::vector<std::string> cands;
        cands.push_back(dirOfPath(filePath) + relEsc);
        cands.push_back(relEsc);
        // 兜底：按文件名去标准库目录找一遍（脚本被拷到别处时 import "../lib/x.esc" 也能打包）
        std::string base0 = pathBaseName(relEsc);
        cands.push_back(dirOfPath(filePath) + "lib/" + base0);
        cands.push_back(exeDirPath() + "lib/" + base0);
        cands.push_back(exeDirPath() + "../lib/" + base0);
        for (size_t i = 0; i < cands.size(); i++)
        {
            if (!pathExists(cands[i])) continue;
            std::string base = pathBaseName(cands[i]);
            if (libs.count(base)) break;        // 同名库只收一份
            libs[base] = readFile(cands[i].c_str());
            collectLibImports(cands[i], libs, depth + 1);
            break;
        }
    }
}

// ---------- 字节码编译 / 打包 ----------
static bool readBinaryAll(const std::string &path, std::string &out)
{
    std::ifstream f(ioPath(path).c_str(), std::ios::binary);
    if (!f.is_open()) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

static bool writeBinaryAll(const std::string &path, const std::string &data)
{
    std::ofstream f(ioPath(path).c_str(), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(data.data(), (std::streamsize)data.size());
    return f ? true : false;
}

// 词法一把梭：源码 -> token 数组（末尾带 TOK_EOF）
static bool bcLexAll(const std::string &src, std::vector<Token> &out)
{
    Lexer lx(src);
    for (int guard = 0; guard < 40000000; guard++)
    {
        Token t = lx.nextToken();
        bool bad = (t.type == TOK_ERROR);
        out.push_back(t);
        if (bad) return false;
        if (t.type == TOK_EOF) return true;
    }
    return false;
}

static std::string bcDefaultOut(const std::string &scriptPath, const char *ext)
{
    std::string out = scriptPath;
    size_t dot = out.find_last_of('.');
    size_t sep = out.find_last_of("\\/");
    if (dot != std::string::npos && (sep == std::string::npos || dot > sep)) out = out.substr(0, dot);
    out += ext;
    return out;
}

// 编译：主脚本 + 它 import 的库（复用 collectLibImports），全词法化后序列化
static bool bcCompile(const std::string &scriptPath, std::string &blob)
{
    std::string src;
    if (!loadSourceFile(scriptPath, src))
    {
        printf("找不到脚本: %s\n", scriptPath.c_str());
        return false;
    }
    std::map<std::string, std::string> libs;
    collectLibImports(scriptPath, libs, 0);

    g_bcUnits.clear();
    BcUnit main;
    main.path = scriptPath;
    main.base = pathBaseName(scriptPath);
    main.src = src;
    if (!bcLexAll(src, main.toks))
    {
        printf("词法错误，编译中止: %s\n", scriptPath.c_str());
        g_bcUnits.clear();
        return false;
    }
    g_bcUnits.push_back(main);
    for (auto &kv : libs)
    {
        BcUnit u;
        u.path = kv.first;
        u.base = kv.first;
        u.src = kv.second;
        if (!bcLexAll(u.src, u.toks))
        {
            printf("词法错误，编译中止: %s\n", kv.first.c_str());
            g_bcUnits.clear();
            return false;
        }
        g_bcUnits.push_back(u);
    }
    blob = bcSerialize();
    return true;
}

// esc --bc script.esc [out.escb]：只编字节码，交给 esc 或别的机器跑
static int bcCommand(int argc, char **argv)
{
    if (argc < 3)
    {
        printf("用法: esc --bc script.esc [输出.escb]\n");
        return 1;
    }
    std::string scriptPath = argv[2];
    if (!pathExists(scriptPath))
    {
        printf("找不到脚本: %s\n", scriptPath.c_str());
        return 1;
    }
    std::string blob;
    if (!bcCompile(scriptPath, blob)) return 1;
    std::string outPath = (argc >= 4) ? std::string(argv[3]) : bcDefaultOut(scriptPath, ".escb");
    if (!writeBinaryAll(outPath, blob))
    {
        printf("写不了 %s\n", outPath.c_str());
        return 1;
    }
    printf("已生成: %s（%d 个单位，%d 字节）\n", outPath.c_str(), (int)g_bcUnits.size(), (int)blob.size());
    return 0;
}

// 自身尾部有没有 --pack 追加的字节码
static bool selfPackedBlob(std::string &blob)
{
    std::string self = selfExePath();
    if (self.empty()) return false;
    std::ifstream f(ioPath(self).c_str(), std::ios::binary);
    if (!f.is_open()) return false;
    f.seekg(0, std::ios::end);
    std::streamoff size = f.tellg();
    if (size < 24) return false;
    // 先只读尾部 8 字节：普通 esc.exe 走到这里就回退，不用把 1.5MB 读进来
    f.seekg(size - 8, std::ios::beg);
    char tail[8];
    f.read(tail, 8);
    if (f.gcount() != 8 || std::memcmp(tail, "ESCAPP00", 8) != 0) return false;
    f.seekg(size - 16, std::ios::beg);
    unsigned char lenb[8];
    f.read((char *)lenb, 8);
    if (f.gcount() != 8) return false;
    unsigned long long n = 0;
    for (int i = 0; i < 8; i++) n |= ((unsigned long long)lenb[i]) << (i * 8);
    if (n == 0 || (std::streamoff)n > size - 16) return false;
    f.seekg(size - 16 - (std::streamoff)n, std::ios::beg);
    blob.resize((size_t)n);
    f.read(&blob[0], (std::streamsize)n);
    return f.gcount() == (std::streamsize)n;
}

// esc --pack script.esc [out.exe]：复制解释器自己 + 尾部追加字节码（不需要编译器）
static int packExe(int argc, char **argv)
{
    if (argc < 3)
    {
        printf("用法: esc --pack script.esc [输出.exe]\n");
        return 1;
    }
    std::string scriptPath = argv[2];
    if (!pathExists(scriptPath))
    {
        printf("找不到脚本: %s\n", scriptPath.c_str());
        return 1;
    }
    std::string blob;
    if (!bcCompile(scriptPath, blob)) return 1;

    std::string outExe = (argc >= 4) ? std::string(argv[3]) : bcDefaultOut(scriptPath, ".exe");

    std::string self = selfExePath();
    std::string body;
    if (self.empty() || !readBinaryAll(self, body))
    {
        printf("读不了解释器自身（%s），--pack 需要能定位到自己\n", self.c_str());
        return 1;
    }

    std::string outData = body;
    outData += blob;
    unsigned long long n = (unsigned long long)blob.size();
    for (int i = 0; i < 8; i++) outData.push_back((char)((n >> (i * 8)) & 0xFFull));
    outData += "ESCAPP00";

    if (!writeBinaryAll(outExe, outData))
    {
        printf("写不了 %s\n", outExe.c_str());
        return 1;
    }
#ifndef _WIN32
    chmod(ioPath(outExe).c_str(), 0755);
#endif
    printf("已生成: %s\n", outExe.c_str());
    printf("  解释器 %d 字节 + 字节码 %d 字节（%d 个单位）\n", (int)body.size(), (int)blob.size(), (int)g_bcUnits.size());
    return 0;
}

// esc --build script.esc [out.exe]：把脚本 + 解释器一起编成独立 exe
static int buildExe(int argc, char **argv)
{
    if (argc < 3)
    {
        printf("用法: esc --build script.esc [输出.exe]\n");
        return 1;
    }

    std::string scriptPath = argv[2];
    if (!pathExists(scriptPath))
    {
        printf("找不到脚本: %s\n", scriptPath.c_str());
        return 1;
    }

    // 找 esc.cpp：先看 esc.exe 所在目录，再看当前目录，最后几个常见位置
    std::string escDir = dirOfPath(argv[0]);
    std::vector<std::string> cppCands;
    if (!escDir.empty()) cppCands.push_back(escDir + "esc.cpp");
    cppCands.push_back("esc.cpp");
    std::string escCpp;
    for (size_t i = 0; i < cppCands.size(); i++)
        if (pathExists(cppCands[i])) { escCpp = cppCands[i]; break; }
    if (escCpp.empty())
    {
        printf("找不到 esc.cpp（要跟 esc.exe 放在同一个目录里）\n");
        printf("  GitHub 发布包 zip 里已经带了 esc.cpp，把它放到 esc.exe 旁边即可\n");
        return 1;
    }
#ifdef _WIN32
    {
        // 变成绝对路径：生成的 cpp 在别的目录，相对 include 会找不到
        char full[4096];
        if (_fullpath(full, escCpp.c_str(), 4096)) escCpp = std::string(full);
    }
#endif
    for (size_t i = 0; i < escCpp.size(); i++)
        if (escCpp[i] == '\\') escCpp[i] = '/';

    // 找 g++：优先磁盘上确实存在的绝对路径，最后才靠 PATH
    std::vector<std::string> gxxCands;
    gxxCands.push_back("D:/Program Files/mingw64/bin/g++.exe");
    gxxCands.push_back("C:/mingw64/bin/g++.exe");
    gxxCands.push_back("C:/Program Files/mingw64/bin/g++.exe");
    gxxCands.push_back("C:/msys64/mingw64/bin/g++.exe");
    std::string gxx;
    for (size_t i = 0; i < gxxCands.size(); i++)
        if (pathExists(gxxCands[i])) { gxx = gxxCands[i]; break; }
    if (gxx.empty()) gxx = "g++";

    // 输出名：默认跟脚本同名 .exe
    std::string outExe;
    if (argc >= 4) outExe = argv[3];
    else
    {
        outExe = scriptPath;
        size_t dot = outExe.find_last_of('.');
        size_t sep = outExe.find_last_of("\\/");
        if (dot != std::string::npos && (sep == std::string::npos || dot > sep))
            outExe = outExe.substr(0, dot);
        outExe += ".exe";
    }

    // 读脚本，生成一个把脚本文本嵌进去的 cpp
    std::string src = readFile(scriptPath.c_str());
    std::string genPath = outExe + ".gen.cpp";

    // 把脚本 import 的 .esc 库也收进来：exe 目录不带 lib\ 也能跑
    std::map<std::string, std::string> libs;
    collectLibImports(scriptPath, libs, 0);
    if (!libs.empty())
    {
        printf("嵌入库: %d 个\n", (int)libs.size());
        for (auto &kv : libs) printf("  - %s\n", kv.first.c_str());
    }

    // 选一个所有内容里都没出现过的 raw string 分隔符
    std::string delim = "ESCEMB";
    for (;;)
    {
        bool clash = src.find(")" + delim + "\"") != std::string::npos;
        if (!clash)
            for (auto &kv : libs)
                if (kv.second.find(")" + delim + "\"") != std::string::npos) { clash = true; break; }
        if (!clash) break;
        delim += "X";
    }

    {
        std::ofstream out(ioPath(genPath).c_str(), std::ios::binary);
        if (!out)
        {
            printf("写不了临时文件: %s\n", genPath.c_str());
            return 1;
        }
        out << "#define ESC_EMBED_SCRIPT R\"" << delim << "(\n";
        out << src;
        out << "\n)" << delim << "\"\n";
        out << "#define ESC_EMBED_LIBS 1\n";
        out << "const char *g_embedLibs[][2] = {\n";
        for (auto &kv : libs)
            out << "{\"" << kv.first << "\", R\"" << delim << "(\n"
                << kv.second << "\n)" << delim << "\"},\n";
        out << "{nullptr, nullptr}\n};\n";
        out << "#include \"" << escCpp << "\"\n";
    }

    // cmd 里路径用反斜杠才不会被当成开关
    std::string gxxCmd = gxx, outCmd = outExe, genCmd = genPath;
    for (size_t i = 0; i < gxxCmd.size(); i++) if (gxxCmd[i] == '/') gxxCmd[i] = '\\';
    for (size_t i = 0; i < outCmd.size(); i++) if (outCmd[i] == '/') outCmd[i] = '\\';
    for (size_t i = 0; i < genCmd.size(); i++) if (genCmd[i] == '/') genCmd[i] = '\\';

    // 图标资源：exe 旁边有 esc.res.o 就一起链进去，没有就算了
    std::string resObj = exeDirPath() + "esc.res.o";
    std::string resArg;
    if (pathExists(resObj))
    {
        std::string r = resObj;
        for (size_t i = 0; i < r.size(); i++) if (r[i] == '/') r[i] = '\\';
        resArg = " \"" + r + "\"";
    }

    // 注意 cmd 的怪癖：/c 后整条命令的首尾要再包一层引号，否则路径里的空格会把它拆开
    // 三个 -static* 不能省，少了打出来的 exe 换台机器就缺 libstdc++-6.dll
    std::string cmd = "\"\"" + gxxCmd + "\" -std=c++17 -O2 -static -static-libgcc -static-libstdc++ -Wl,--stack,33554432 -o \"" + outCmd + "\" \"" + genCmd + "\"" + resArg + " -lgdi32 -luser32\"";
    printf("编译中: %s\n", cmd.c_str());
    // system() 走的是 ANSI 代码页，中文路径要先转一次，否则 g++ 找不到文件
    int rc = std::system(ioPath(cmd).c_str());
    std::remove(ioPath(genPath).c_str());

    if (rc != 0)
    {
        printf("编译失败（返回码 %d）\n", rc);
        printf("  --build 是现编 exe，需要两样东西：\n");
        printf("    1) esc.cpp 和 esc.exe 放同一个目录（发布 zip 里已经带了）\n");
        printf("    2) MinGW-w64 的 g++ 在 PATH 里（或装在 D:/Program Files/mingw64）\n");
        printf("  不想装编译器就别用 --build，直接 esc 脚本.esc 跑\n");
        return 1;
    }
    printf("已生成: %s\n", outExe.c_str());
    return 0;
}

// ---------- --fmt / --lint：只按行处理，不改语义 ----------
static std::vector<std::string> readLinesOf(const std::string &path)
{
    std::vector<std::string> out;
    std::string src;
    if (!loadSourceFile(path, src)) return out;
    std::string cur;
    for (char c : src)
    {
        if (c == '\n')
        {
            if (!cur.empty() && cur.back() == '\r') cur.pop_back();
            out.push_back(cur);
            cur.clear();
        }
        else cur += c;
    }
    if (!cur.empty())
    {
        if (cur.back() == '\r') cur.pop_back();
        out.push_back(cur);
    }
    return out;
}

// 保守格式化：行尾空白、TAB 缩进、连续空行、CRLF、文件末尾换行
// 一行里的「# 注释」拆出来（# 在字符串里不算注释）
static void splitCodeComment(const std::string &l, std::string &code, std::string &cmt)
{
    code = l;
    cmt.clear();
    bool inStr = false;
    char q = 0;
    for (size_t i = 0; i < l.size(); i++)
    {
        char c = l[i];
        if (inStr)
        {
            if (c == '\\') { i++; continue; }
            if (c == q) inStr = false;
            continue;
        }
        if (c == '"' || c == '\'') { inStr = true; q = c; continue; }
        if (c == '#') { code = l.substr(0, i); cmt = l.substr(i); return; }
        if (c == '/' && i + 1 < l.size() && l[i + 1] == '/')
        {
            code = l.substr(0, i);
            cmt = l.substr(i);
            return;
        }
    }
}

// --fmt 会统一空格的运算符：只挑「两边加空格一定不改变含义」的那些。
// 故意不碰 + - * / % < >（负号 / 指针 / 泛型 f<T> 都会歧义）和 => <=> =~（各自有语义）
static bool isFmtOp(const std::string &t)
{
    static const char *ops[] = {"**=", "<<=", ">>=", "==", "!=", "<=", ">=",
                                "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=",
                                "&&", "||", "??", "->", "=", nullptr};
    for (int i = 0; ops[i]; i++)
        if (t == ops[i]) return true;
    return false;
}

// 代码段的空格规范化：逗号后一个空格、上面那些运算符两边各一个空格、'{' 前一个空格。
// 字符串/字符字面量原样带走，所以不会动到文本内容。
static std::string fmtTidyCode(const std::string &code)
{
    std::string out;
    size_t i = 0;
    int inBracket = 0;   // [] 里面：切片的冒号不加空格
    auto isOpChar = [](char c) { return strchr("=!<>+-*/%&|^?", c) != nullptr; };
    while (i < code.size())
    {
        char c = code[i];
        if (c == '"' || c == '\'')
        {
            size_t j = i + 1;
            while (j < code.size())
            {
                if (code[j] == '\\') { j += 2; continue; }
                if (code[j] == c) { j++; break; }
                j++;
            }
            out += code.substr(i, j - i);
            i = j;
            continue;
        }
        if (c == '=' && i > 0 && code[i - 1] == '.')
        {
            out += c;   // 0..=5 / 0.. 这类区间运算符里的等号，别拆成「.. =」
            i++;
            continue;
        }
        if (isOpChar(c))
        {
            std::string op;
            for (size_t len = 3; len >= 1; len--)
            {
                if (i + len > code.size()) continue;
                std::string t = code.substr(i, len);
                if (!isFmtOp(t)) continue;
                if (t == "<=" && i + 2 < code.size() && code[i + 2] == '>') continue;   // <=>
                if (t == "=" && i + 1 < code.size() && (code[i + 1] == '>' || code[i + 1] == '~')) continue;   // => =~
                op = t;
                break;
            }
            if (op.empty()) { out += c; i++; continue; }
            while (!out.empty() && out.back() == ' ') out.pop_back();
            char prev = out.empty() ? '\0' : out.back();
            if (!out.empty() && prev != '(' && prev != '[' && prev != '{' && prev != ',' && !isOpChar(prev))
                out += ' ';
            out += op;
            i += op.size();
            while (i < code.size() && code[i] == ' ') i++;
            if (i < code.size() && code[i] != ')' && code[i] != ']' && code[i] != '}' && code[i] != ',')
                out += ' ';
            continue;
        }
        if (c == ',')
        {
            out += ',';
            i++;
            while (i < code.size() && code[i] == ' ') i++;
            if (i < code.size() && code[i] != ')' && code[i] != ']' && code[i] != '}')
                out += ' ';
            continue;
        }
        if (c == ':')
        {
            // 区间步长 0..10:2 / 0..10:-1：冒号两侧都是数字，紧凑着写
            char pch = out.empty() ? '\0' : out.back();
            size_t j = i + 1;
            if (inBracket == 0 && isdigit((unsigned char)pch))
            {
                while (j < code.size() && code[j] == ' ') j++;
                if (j < code.size() && (isdigit((unsigned char)code[j]) || code[j] == '-'))
                {
                    out += ':';
                    i = j;
                    continue;
                }
            }
            if (i + 1 < code.size() && code[i + 1] == '=') { out += ":="; i += 2; continue; }
            // 字典 {"a":1}、三元 a ? b : c 后面补一个空格；切片 a[1:3] 和块头 if x: 不动
            out += ':';
            i++;
            while (i < code.size() && code[i] == ' ') i++;
            if (i < code.size() && inBracket == 0 && code[i] != '\n') out += ' ';
            continue;
        }
        if (c == '[') { inBracket++; out += c; i++; continue; }
        if (c == ']') { if (inBracket > 0) inBracket--; out += c; i++; continue; }
        if (c == '{')
        {
            char prev = out.empty() ? '\0' : out.back();
            if (!out.empty() && prev != ' ' && prev != '(' && prev != '[' && prev != '{')
                out += ' ';
            out += '{';
            i++;
            continue;
        }
        out += c;
        i++;
    }
    return out;
}

// 一行的「代码骨架」：注释去掉、字符串/字符字面量压成一个 Z（只看结构、不看内容）
static std::string fmtCodeShape(const std::string &line, bool &inBlock)
{
    std::string out;
    bool inStr = false;
    char q = 0;
    for (size_t i = 0; i < line.size(); i++)
    {
        char c = line[i];
        if (inBlock)
        {
            if (c == '*' && i + 1 < line.size() && line[i + 1] == '/') { inBlock = false; i++; }
            continue;
        }
        if (inStr)
        {
            if (c == '\\') { i++; continue; }
            if (c == q) { inStr = false; out += 'Z'; }
            continue;
        }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '*') { inBlock = true; i++; continue; }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
        if (c == '#') break;
        if (c == '"' || c == '\'') { inStr = true; q = c; out += 'Z'; continue; }
        out += c;
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) out.pop_back();
    return out;
}

// 一行里代码部分的 { } 个数（跳过字符串、字符、// 与 # 行注释、/* */ 块注释）
static void fmtScanBraces(const std::string &line, bool &inBlock, int &opens, int &closes)
{
    opens = closes = 0;
    bool inStr = false;
    char q = 0;
    for (size_t i = 0; i < line.size(); i++)
    {
        char c = line[i];
        if (inBlock)
        {
            if (c == '*' && i + 1 < line.size() && line[i + 1] == '/') { inBlock = false; i++; }
            continue;
        }
        if (inStr)
        {
            if (c == '\\') { i++; continue; }
            if (c == q) inStr = false;
            continue;
        }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '*') { inBlock = true; i++; continue; }
        if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
        if (c == '#') break;
        if (c == '"' || c == '\'') { inStr = true; q = c; continue; }
        if (c == '{') opens++;
        else if (c == '}') closes++;
    }
}

// 文本层面的「块头行」判定：行首第一个词是块头词、且整行以 ':' 收尾（冒号后面还有内容的是单行块，不算）。
// case / default / switch / match 也算：它们不靠缩进分层，但格式化时给它们的体缩进一层是纯视觉的、不改语义。
static bool fmtIsBlockHeadLine(const std::string &code)
{
    if (code.empty()) return false;
    std::string w;
    for (size_t i = 0; i < code.size(); i++)
    {
        char c = code[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') w += c;
        else break;
    }
    static const char *KW[] = {"if", "elif", "else", "while", "for", "foreach", "do",
                               "try", "catch", "finally", "func", "class", "struct", "enum",
                               "switch", "case", "default", "match", nullptr};
    bool isKw = false;
    for (int k = 0; KW[k]; k++)
        if (w == KW[k]) { isKw = true; break; }
    if (!isKw) return false;
    if (code.back() == ':') return true;
    // do / else / try / finally 后面可以不带冒号，直接下一行缩进当体（`do {` 这种花括号体不算）
    return code.size() == w.size();
}

static std::string fmtLines(const std::vector<std::string> &lines)
{
    std::string out;
    int blank = 0;
    int depth = 0;                     // 花括号层级
    std::vector<int> indStack{0};      // 缩进块的层级：存每层的原始行首宽度
    int prevInd = 0;                   // 上一行（非空、非纯注释）的行首宽度
    bool prevHead = false;             // 上一行是「块头 + 冒号」吗
    bool inBlock = false;              // 块注释跨行状态（原本就在注释里的行不重排缩进）
    bool inTriple = false;             // """ 多行字符串跨行状态：里面的内容一个字符都不动
    for (const auto &l0 : lines)
    {
        std::string l = l0;
        // """ 里的行原样输出（缩进、空格都是字符串内容的一部分）
        {
            int q3 = 0;
            size_t pq = 0;
            while ((pq = l0.find("\"\"\"", pq)) != std::string::npos) { q3++; pq += 3; }
            if (inTriple)
            {
                out += l0 + "\n";
                if (q3 % 2 == 1) inTriple = false;
                continue;
            }
            if (q3 % 2 == 1) inTriple = true;   // 本行开始一段 """，下一行起原样
        }
        while (!l.empty() && (l.back() == ' ' || l.back() == '\t')) l.pop_back();
        std::string led, body;
        size_t i = 0;
        while (i < l.size() && (l[i] == ' ' || l[i] == '\t'))
        {
            led += (l[i] == '\t' ? "    " : " ");   // TAB 一律按 4 空格
            i++;
        }
        body = l.substr(i);
        if (body.empty()) { blank++; if (blank >= 2) continue; out += "\n"; continue; }
        blank = 0;
        int origInd = (int)led.size();
        int opens = 0, closes = 0;
        bool wasInBlock = inBlock;
        fmtScanBraces(body, inBlock, opens, closes);
        // 代码部分统一空格，注释原样留着（和代码之间固定两个空格）
        std::string code, cmt;
        splitCodeComment(body, code, cmt);
        while (!code.empty() && code.back() == ' ') code.pop_back();
        size_t k = 0;
        while (k < code.size() && (code[k] == ' ' || code[k] == '\t')) k++;
        bool startsClose = (k < code.size() && code[k] == '}');
        if (!wasInBlock)
        {
            // 缩进块栈：先退回到本行所在的层，再看「上一行块头 + 本行更深」要不要新开一层
            while (indStack.size() > 1 && origInd < indStack.back()) indStack.pop_back();
            if (prevHead && origInd > prevInd) indStack.push_back(origInd);
            int show = depth - (startsClose ? 1 : 0) + (int)indStack.size() - 1;
            if (show < 0) show = 0;
            led.assign((size_t)show * 4, ' ');
        }
        depth += opens - closes;
        if (depth < 0) depth = 0;
        code = fmtTidyCode(code);
        if (code.empty() && !cmt.empty())
        {
            out += led + cmt + "\n";             // 整行只有注释：别在前面塞两个空格
            continue;                            // 注释行不参与结构判断
        }
        if (cmt.empty()) out += led + code + "\n";
        else out += led + code + "  " + cmt + "\n";
        if (!wasInBlock)
        {
            prevInd = origInd;
            prevHead = fmtIsBlockHeadLine(code);
        }
    }
    while (out.size() >= 2 && out[out.size() - 1] == '\n' && out[out.size() - 2] == '\n')
        out.pop_back();                              // 末尾最多留一个换行
    return out;
}

// lint 用的块头判定：只算真正靠缩进分层的块（case / default / switch / match 不吃缩进，不提示）
static bool lintBlockHead(const std::string &code)
{
    if (code.empty() || code.back() != ':') return false;
    std::string w;
    for (size_t i = 0; i < code.size(); i++)
    {
        char c = code[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') w += c;
        else break;
    }
    static const char *KW[] = {"if", "elif", "else", "while", "for", "foreach", "do",
                               "try", "catch", "finally", "func", "class", "struct", "enum", nullptr};
    for (int k = 0; KW[k]; k++)
        if (w == KW[k]) return true;
    return false;
}

static int doLint(const std::string &path)
{
    std::vector<std::string> lines = readLinesOf(path);
    std::string raw;
    bool canRead = loadSourceFile(path, raw);
    if (!canRead)
    {
        printf(trMsg("error: cannot open file %s\n", "error: 打不开文件 %s\n"), path.c_str());
        return 1;
    }

    int issues = 0, errs = 0, fixes = 0;
    auto say = [&](int ln, const char *lv, const std::string &m)
    {
        printf("%s:%d: %s %s\n", path.c_str(), ln, lv, m.c_str());
        issues++;
        if (lv[0] == 'E') errs++;
        else if (lv[0] == 'F') fixes++;
    };

    if (!raw.empty() && (unsigned char)raw[0] == 0xEF &&
        raw.size() > 2 && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF)
        say(1, "F", "文件带 UTF-8 BOM，去掉更省事（--fmt 会处理）");
    if (raw.find("\r\n") != std::string::npos)
        say(1, "F", "CRLF 换行（--fmt 会统一成 LF）");
    if (!raw.empty() && raw.back() != '\n')
        say((int)lines.size(), "F", "文件末尾没有换行");

    int blankRun = 0;
    int prevInd = -1;            // 上一行（非空、非纯注释）的行首宽度
    bool prevHead = false;       // 上一行是「吃缩进的块头 + 冒号」吗
    int prevHeadLine = 0;
    for (size_t i = 0; i < lines.size(); i++)
    {
        int no = (int)i + 1;
        const std::string &l = lines[i];
        if (l.find_first_not_of(" \t") == std::string::npos)
        {
            blankRun++;
            if (blankRun >= 3) say(no, "F", "连续空行太多（--fmt 会压成一行）");
            continue;
        }
        blankRun = 0;

        std::string trimmed = l;
        while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '\t')) trimmed.pop_back();
        if (trimmed.size() != l.size()) say(no, "F", "行尾多余空白");

        if (l.find('\t') != std::string::npos) say(no, "F", "TAB 缩进（--fmt 会换成 4 空格）");
        if (utf8Len(l) > 100) say(no, "W", "这行超过 100 个字符");

        // 注释里的东西不算
        std::string code = l;
        for (size_t c = 0; c < code.size(); c++)
        {
            if (code[c] == '#') { code = code.substr(0, c); break; }
            if (code[c] == '"' || code[c] == '\'')
            {
                char q = code[c];
                for (size_t k = c + 1; k < code.size(); k++)
                {
                    if (code[k] == '\\') { k++; continue; }
                    if (code[k] == q) { c = k; break; }
                }
            }
        }
        if (code.find("else if") != std::string::npos) say(no, "W", "else if 能跑，风格上更常用 elif");

        // ---- 缩进块体检（和 --fmt 配套）----
        int ind = 0;
        for (size_t q2 = 0; q2 < l.size() && (l[q2] == ' ' || l[q2] == '\t'); q2++)
            ind += (l[q2] == '\t' ? 4 : 1);
        if (prevHead && ind <= prevInd)
            say(prevHeadLine, "E", "':' 后面应该是一个缩进块（下一行缩进没加深，运行会报错）");
        if (ind % 4 != 0)
            say(no, "W", "缩进宽度 " + std::to_string(ind) + " 不是 4 的倍数（--fmt 会按每层 4 空格重排）");
        {
            std::string c2 = code;
            while (!c2.empty() && (c2.back() == ' ' || c2.back() == '\t')) c2.pop_back();
            size_t b2 = 0;
            while (b2 < c2.size() && (c2[b2] == ' ' || c2[b2] == '\t')) b2++;
            c2 = c2.substr(b2);
            prevHead = lintBlockHead(c2);
            prevHeadLine = no;
            prevInd = ind;
        }
    }

    if (issues == 0) printf("lint OK: %s（%d 行）\n", path.c_str(), (int)lines.size());
    else printf("lint: %d 个问题（%d 个必须改，%d 个可自动修）\n", issues, errs, fixes);
    return errs ? 1 : 0;
}

static const char *ESC_VERSION = "0.44.0";

static void printUsage()
{
    printf("EasyScript %s  ·  脚本解释器\n\n", ESC_VERSION);
    printf("用法:\n");
    printf("  esc <脚本.esc> [参数...]            运行脚本（脚本里可读 args / argc）\n");
    printf("  esc                                不带参数：交互模式（一行一条语句，exit 退出）\n");
    printf("  esc --pack  <脚本.esc> [输出.exe]   复制解释器 + 追加字节码，不需要编译器（毫秒级）\n");
    printf("  esc --bc    <脚本.esc> [输出.escb]  只编字节码，用 esc xxx.escb 跑（跳过词法分析）\n");
    printf("  esc --build <脚本.esc> [输出.exe]   把脚本和它 import 的库打包成独立 exe（需要 g++）\n");
    printf("  esc --check <脚本.esc>             只查语法（括号/关键字/结构），不执行、不查未定义变量\n");
    printf("  esc --diagnose <脚本.esc>          只查语法，把问题以 JSON 打出来（VS Code 扩展用）\n");
    printf("  esc --diagnose --run <脚本.esc>    再真跑一遍（不写盘/不开窗/不读输入，最多 3 秒），运行期错误一并进 JSON\n");
    printf("  esc --lint <脚本.esc>              按行查风格问题（TAB、行尾空白、缩进块没加深、缩进不是 4 的倍数 ...）\n");
    printf("  esc --fmt <脚本.esc> [--write]     格式化输出到屏幕；加 --write 原地重写\n");
    printf("  esc --fmt <脚本.esc> --verify      只判断是否已格式化（没格式化退出码 1，CI 里用）\n");
    printf("  esc --stop-on-error <脚本.esc>     第一条错就停（默认是把错收齐再汇总）\n");
    printf("  esc --continue-on-error <脚本.esc> 兼容旧写法，等同默认行为\n");
    printf("  esc --trace <脚本.esc>             每条语句执行前打印它的行列位置\n");
    printf("  esc --debug <脚本.esc> [--break 行] 断点调试：--break 12,20 预置断点，进去后 h 看命令\n");
    printf("  esc --time <脚本.esc>              跑完打印总耗时（毫秒）\n");
    printf("  esc --errorlang ZH-CN <脚本.esc>   错误消息用中文（默认 EN-US；编辑器里由 esc.errorLang 控制）\n");
    printf("  esc --profile <脚本.esc>           跑完按函数打印耗时表（self / total / 调用次数 / 占比）\n\n");
    printf("包管理（包放在 ~/.esc/pkg/，脚本里 import \"pkg:名字\" 用）:\n");
    printf("  esc --add <owner/repo[@tag]>       从 GitHub 装一个包装到 ~/.esc/pkg/（不写 @tag 就是 latest）\n");
    printf("  esc --pkg list                     列出已装的包\n");
    printf("  esc --pkg search <kw>              在包索引里搜（第一次自动下载索引，ESC_PKG_INDEX 可换索引地址）\n");
    printf("  esc --pkg update                   强制刷新包索引\n");
    printf("  esc --pkg remove <名字>[@版本]      卸载\n\n");
    printf("  esc -v | --version                 显示版本\n");
    printf("  esc -h | --help                    显示本帮助\n\n");
    printf("退出码: 0 正常 · 1 有错误被收集 · 2 参数/文件错误（--stop-on-error 时的首错）· n 脚本 exit(n)\n");
}

// ---------- 交互模式的两个小工具 ----------
// 括号/引号/注释还没闭合，或者最后一行以 ':' 结尾 → 这条语句还没写完，继续收行
static bool needMoreInput(const std::string &txt)
{
    int depth = 0;
    bool inStr = false, inCom = false;
    char q = 0;
    for (size_t i = 0; i < txt.size(); i++)
    {
        char c = txt[i];
        if (inCom) { if (c == '\n') inCom = false; continue; }
        if (inStr)
        {
            if (c == '\\') { i++; continue; }
            if (c == q) inStr = false;
            continue;
        }
        if (c == '#') { inCom = true; continue; }
        if (c == '"' || c == '\'') { inStr = true; q = c; continue; }
        if (c == '{' || c == '(' || c == '[') depth++;
        else if (c == '}' || c == ')' || c == ']') depth--;
    }
    if (depth > 0 || inStr) return true;
    size_t e = txt.find_last_not_of(" \t\r\n");
    return e != std::string::npos && txt[e] == ':';
}

// :help / :funcs 的实现（:load 在 main 里直接读文件交给 replExec）
static void replMetaHelp()
{
    printf("\n  :help         这条帮助\n");
    printf("  :funcs        列出已定义的函数（def / func 都算）\n");
    printf("  :load 文件    执行一个 .esc 文件（相对当前目录，可写绝对路径）\n");
    printf("  :clear        清屏\n");
    printf("  :version      版本号\n");
    printf("  :quit         退出（和 exit 一样）\n\n");
    printf("  其余输入按脚本语句执行：一行一条，括号/花括号没闭合或行尾是 ':' 会自动续行，空行收块。\n\n");
}

static void replListFuncs()
{
    int n = 0;
    for (size_t i = 0; i < funcs.size(); i++)
    {
        const FuncDef &fd = funcs[i];
        if (fd.name.rfind("__limit", 0) == 0) continue;      // limit 内部录的匿名函数不列出来
        if (isBuiltinName(fd.name)) continue;                // 内建也注册在 funcs 里，这里只列用户写的
        if (fd.name == "toString") continue;                  // REPL 内部注册的打印辅助
        std::string sig = fd.name + "(";
        for (size_t k = 0; k < fd.params.size(); k++)
        {
            if (k) sig += ", ";
            sig += fd.params[k].second;
        }
        sig += ")";
        printf("  %s\n", sig.c_str());
        n++;
    }
    if (n == 0) printf("  （还没有函数：def f(x) = x*x 定义一个试试）\n");
}

// 执行一条（可能多行的）输入；纯表达式会把结果直接回显，省得每次敲 print
static void replExec(const std::string &code)
{
    Lexer probe(code);
    Token t0 = probe.nextToken();
    bool stmtHead = false;
    switch (t0.type)
    {
        case TOK_PRINT: case TOK_IF: case TOK_ELIF: case TOK_ELSE: case TOK_WHILE:
        case TOK_DO: case TOK_FOR: case TOK_FOREACH: case TOK_SWITCH: case TOK_CASE:
        case TOK_DEFAULT: case TOK_FUNC: case TOK_RETURN: case TOK_BREAK: case TOK_CONTINUE:
        case TOK_PASS: case TOK_IMPORT: case TOK_TRY: case TOK_CATCH: case TOK_STRUCT:
        case TOK_CONST: case TOK_VAR: case TOK_LET: case TOK_INT: case TOK_FLOAT:
        case TOK_CHR: case TOK_STR: case TOK_ARRAY: case TOK_DICT: case TOK_PTR:
        case TOK_VOID: case TOK_GLOBAL: case TOK_FALLTHROUGH:
            stmtHead = true;
            break;
        default:
            break;
    }

    if (!stmtHead && t0.type == TOK_IDENT && (t0.strVal == "using" || t0.strVal == "def")) stmtHead = true;

    if (!stmtHead && t0.type != TOK_NEWLINE && t0.type != TOK_EOF)
    {
        Lexer le(code);
        Parser pe(le);
        Variant v = pe.parseExpr();
        if (pe.current.type == TOK_NEWLINE || pe.current.type == TOK_SEMI ||
            pe.current.type == TOK_EOF)
        {
            if (v.tag != Variant::TAG_NULL) printf("%s\n", toStr(v).c_str());
            return;
        }
        // 不是完整表达式（例如 x = 1）：下面按整句重新执行，这次读变量没有副作用
    }

    Lexer lex(code);
    Parser p(lex);
    p.parseProgram();
}

// ===================== 语言服务器（esc --lsp） =====================
// 极简 JSON-RPC over stdio：initialize / 文档同步 / completion / hover，
// 诊断直接起一个自己的 --diagnose 子进程来做，保证和命令行报的错一模一样。
// 一个进程只服务一个编辑器窗口，吃不掉 UI 线程，也不需要额外依赖。
namespace lsp
{
struct JVal;
using JP = std::shared_ptr<JVal>;

struct JVal
{
    int kind = 0;                 // 0 null 1 bool 2 num 3 str 4 arr 5 obj
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<JP> arr;
    std::vector<std::pair<std::string, JP>> obj;

    JP get(const std::string &k) const
    {
        if (kind != 5) return JP();
        for (auto &kv : obj)
            if (kv.first == k) return kv.second;
        return JP();
    }
};

static unsigned hexv(char c)
{
    if (c >= '0' && c <= '9') return (unsigned)(c - '0');
    if (c >= 'a' && c <= 'f') return (unsigned)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (unsigned)(c - 'A' + 10);
    return 0;
}

static void utf8Of(unsigned cp, std::string &out)
{
    if (cp < 0x80) { out += (char)cp; return; }
    if (cp < 0x800)
    {
        out += (char)(0xC0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3F));
        return;
    }
    if (cp < 0x10000)
    {
        out += (char)(0xE0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3F));
        out += (char)(0x80 | (cp & 0x3F));
        return;
    }
    out += (char)(0xF0 | (cp >> 18));
    out += (char)(0x80 | ((cp >> 12) & 0x3F));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
}

struct Parser
{
    const std::string &t;
    size_t i = 0;
    explicit Parser(const std::string &src) : t(src) {}

    void ws()
    {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n')) i++;
    }

    std::string str()
    {
        std::string out;
        if (i >= t.size() || t[i] != '"') return out;
        i++;
        while (i < t.size())
        {
            char c = t[i];
            if (c == '"') { i++; break; }
            if (c == '\\')
            {
                i++;
                if (i >= t.size()) break;
                char e = t[i++];
                switch (e)
                {
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'u':
                    {
                        unsigned cp = 0;
                        for (int k = 0; k < 4 && i < t.size(); k++) cp = cp * 16 + hexv(t[i++]);
                        // 代理对：合起来再输出
                        if (cp >= 0xD800 && cp <= 0xDBFF && i + 5 < t.size() && t[i] == '\\' && t[i + 1] == 'u')
                        {
                            i += 2;
                            unsigned lo = 0;
                            for (int k = 0; k < 4 && i < t.size(); k++) lo = lo * 16 + hexv(t[i++]);
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        }
                        if (cp < 0xD800 || cp > 0xDFFF) utf8Of(cp, out);
                        break;
                    }
                    default: out += e; break;
                }
                continue;
            }
            out += c;
            i++;
        }
        return out;
    }

    JP val()
    {
        ws();
        JP v = std::make_shared<JVal>();
        if (i >= t.size()) return v;
        char c = t[i];
        if (c == '{')
        {
            v->kind = 5;
            i++;
            ws();
            if (i < t.size() && t[i] == '}') { i++; return v; }
            while (i < t.size())
            {
                ws();
                if (i >= t.size() || t[i] != '"') break;
                std::string k = str();
                ws();
                if (i < t.size() && t[i] == ':') i++;
                v->obj.emplace_back(k, val());
                ws();
                if (i < t.size() && t[i] == ',') { i++; continue; }
                if (i < t.size() && t[i] == '}') i++;
                break;
            }
            return v;
        }
        if (c == '[')
        {
            v->kind = 4;
            i++;
            ws();
            if (i < t.size() && t[i] == ']') { i++; return v; }
            while (i < t.size())
            {
                v->arr.push_back(val());
                ws();
                if (i < t.size() && t[i] == ',') { i++; continue; }
                if (i < t.size() && t[i] == ']') i++;
                break;
            }
            return v;
        }
        if (c == '"') { v->kind = 3; v->s = str(); return v; }
        if (c == 't') { v->kind = 1; v->b = true; i += 4; return v; }
        if (c == 'f') { v->kind = 1; v->b = false; i += 5; return v; }
        if (c == 'n') { v->kind = 0; i += 4; return v; }
        size_t st = i;
        while (i < t.size() && (isdigit((unsigned char)t[i]) || t[i] == '-' || t[i] == '+' ||
                                t[i] == '.' || t[i] == 'e' || t[i] == 'E')) i++;
        v->kind = 2;
        v->n = atof(t.substr(st, i - st).c_str());
        return v;
    }
};

static std::string esc(const std::string &s)
{
    std::string o;
    o.reserve(s.size() + 8);
    for (size_t i = 0; i < s.size(); i++)
    {
        unsigned char c = (unsigned char)s[i];
        switch (c)
        {
            case '"':  o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char buf[8]; snprintf(buf, sizeof buf, "\\u%04x", c); o += buf; }
                else o += (char)c;
        }
    }
    return o;
}

// ---- 文档里能认出来的符号（够补全/hover 用，不做完整语义分析）----
struct Sym
{
    std::string name;
    std::string kind;         // func / class / struct / var / import
    std::string detail;       // 签名或类型
    int line = 0;             // 0 基
};

struct DocInfo
{
    std::vector<Sym> vars;
    std::vector<Sym> funcs;
    std::vector<Sym> types;
    std::vector<Sym> imports;
    std::map<std::string, std::vector<Sym>> members;   // 类名 → 成员
};

static bool isIdChar(char c) { return isalnum((unsigned char)c) || c == '_'; }

static bool isTypeWord(const std::string &w)
{
    static const char *k[] = {"int", "float", "bool", "str", "string", "chr", "array", "dict",
                              "ptr", "void", "funcref", "let", "var", "const", "decimal", "bigint", nullptr};
    for (int i = 0; k[i]; i++)
        if (w == k[i]) return true;
    return false;
}

// 从 pos 起跳空白
static void skipSp(const std::string &s, size_t &p)
{
    while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) p++;
}

static std::string takeId(const std::string &s, size_t &p)
{
    size_t st = p;
    while (p < s.size() && isIdChar(s[p])) p++;
    return s.substr(st, p - st);
}

// 找这一行里「类型 名字」的名字与类型（粗略但够用）
static DocInfo scan(const std::string &text)
{
    DocInfo d;
    std::vector<std::string> lines;
    {
        std::string cur;
        for (size_t i = 0; i < text.size(); i++)
        {
            if (text[i] == '\n') { lines.push_back(cur); cur.clear(); }
            else if (text[i] != '\r') cur += text[i];
        }
        lines.push_back(cur);
    }

    std::string cls;                 // 当前所在类
    int depth = 0;
    for (size_t ln = 0; ln < lines.size(); ln++)
    {
        const std::string &raw = lines[ln];
        // 去掉注释
        std::string line;
        for (size_t i = 0; i < raw.size(); i++)
        {
            if (raw[i] == '#') break;
            line += raw[i];
        }
        size_t p = 0;
        skipSp(line, p);
        if (p >= line.size()) continue;

        // 花括号深度：用来判断是否还在类体里
        int braces = 0;
        for (char c : line) { if (c == '{') braces++; else if (c == '}') braces--; }

        std::string w1 = takeId(line, p);
        skipSp(line, p);
        std::string w2, w3;
        if (w1 == "func")
        {
            std::string name = takeId(line, p);
            if (!name.empty())
            {
                // 签名：从名字往后到 { 或行尾
                size_t q = p;
                while (q < line.size() && line[q] != '{') q++;
                std::string sig = line.substr(p, q - p);
                while (sig.size() && sig.back() == ' ') sig.pop_back();
                Sym s;
                s.name = name;
                s.kind = "func";
                s.detail = "func " + name + sig;
                s.line = (int)ln;
                if (cls.empty()) d.funcs.push_back(s);
                else d.members[cls].push_back(s);
            }
        }
        else if (w1 == "class" || w1 == "struct" || w1 == "interface" || w1 == "enum" || w1 == "abstract")
        {
            size_t q = p;
            std::string kw = w1;
            if (w1 == "abstract")
            {
                kw = "class";
                skipSp(line, q);
                std::string nx = takeId(line, q);
                if (nx != "class" && nx != "struct") nx.clear();
            }
            std::string name = takeId(line, q);
            if (!name.empty())
            {
                Sym s;
                s.name = name;
                s.kind = (kw == "struct") ? "struct" : "class";
                s.detail = s.kind + " " + name;
                s.line = (int)ln;
                d.types.push_back(s);
                cls = name;
                depth = braces;          // 本行的 { 已计入
            }
        }
        else if (w1 == "import")
        {
            std::string mod = takeId(line, p);   // import lib/xxx.esc 这种取不到全路径，取文件名主干
            Sym s;
            s.name = mod;
            s.kind = "import";
            s.detail = "import " + line.substr(line.find("import") + 6);
            s.line = (int)ln;
            d.imports.push_back(s);
        }
        else
        {
            // 变量：类型 名字（类型可能是已知类名）
            std::string t2 = takeId(line, p);
            if (!t2.empty())
            {
                skipSp(line, p);
                // 跳过泛型 array<int>
                if (p < line.size() && line[p] == '<')
                {
                    int dep = 0;
                    while (p < line.size())
                    {
                        if (line[p] == '<') dep++;
                        else if (line[p] == '>') { dep--; if (dep == 0) { p++; break; } }
                        p++;
                    }
                    skipSp(line, p);
                }
                std::string name = takeId(line, p);
                if (!name.empty() && (isTypeWord(w1) || w1 == t2))
                {
                    Sym s;
                    s.name = name;
                    s.kind = "var";
                    s.detail = w1 + " " + name;
                    s.line = (int)ln;
                    if (cls.empty()) d.vars.push_back(s);
                    else d.members[cls].push_back(s);
                }
            }
        }
        depth += braces;
        if (depth <= 0 && !cls.empty())
        {
            depth = 0;
            cls.clear();
        }
    }
    return d;
}

// 光标所在前缀：返回本行到 cursor 的文本
static std::string linePrefix(const std::string &text, int line, int ch)
{
    size_t pos = 0;
    int cur = 0;
    while (pos < text.size() && cur < line)
    {
        if (text[pos] == '\n') cur++;
        pos++;
    }
    std::string out;
    int n = 0;
    while (pos < text.size() && text[pos] != '\n' && n < ch)
    {
        out += text[pos];
        pos++;
        n++;
    }
    return out;
}

static const std::vector<std::string> &keywordList()
{
    static const std::vector<std::string> k = {
        "func", "return", "if", "elif", "else", "while", "do", "for", "foreach", "in", "step",
        "break", "continue", "switch", "case", "default", "fallthrough", "match", "when", "yield", "pass",
        "try", "catch", "finally", "throw", "defer",
        "let", "var", "int", "float", "bool", "str", "string", "chr", "array", "dict", "ptr", "void",
        "const", "funcref", "class", "struct", "enum", "interface", "abstract", "private", "protected",
        "public", "static", "override", "super", "this", "init", "get", "set", "extends",
        "namespace", "import", "as", "using", "replace", "global", "export", "operator", "input",
        "null", "true", "false", "and", "or", "not", "is"};
    return k;
}

static const std::vector<std::string> &builtinList()
{
    static const std::vector<std::string> b = {
        "abs", "appendFile", "assert", "ceil", "chr", "cwd", "enumerate", "errorInfo", "exists", "exit",
        "fileSize", "find", "float", "floor", "format", "gc", "getenv", "import", "int", "isDir",
        "isFile", "join", "lastError", "len", "lower", "makeTime", "max", "min", "mkdir", "now", "nowMs",
        "ord", "panic", "pow", "print", "rand", "randInt", "range", "readDir", "readText", "reFind",
        "reFindAll", "reFullMatch", "reGroups", "reMatch", "removeFile", "renameFile", "replace",
        "reReplace", "reReplaceFirst", "reSplit", "round", "sleep", "sorted", "split", "sqrt",
        "sin", "cos", "tan", "asin", "acos", "atan", "atan2", "hypot",
        "ln", "log", "log2", "log10", "exp", "cbrt",
        "factorial", "fac", "gcd", "decimal", "dec", "limit", "lcm", "comb", "binom", "perm",
        "isPrime", "nextPrime", "stackTrace", "str", "substr", "timeParts", "trim", "type", "typeof",
        "upper", "writeFile", "zip"};
    return b;
}

static const std::vector<std::string> &methodList(const std::string &type)
{
    static const std::vector<std::string> arr = {
        "push(v)", "pop()", "insert(i, v)", "remove(i)", "sort(cmp?)", "rsort()", "reverse()",
        "clear()", "len()", "size()", "count(v?)", "contains(v)", "index(v)", "indexOf(v)",
        "slice(st, en?)", "concat(x)", "join(sep)", "sum()", "min()", "max()", "first()", "last()",
        "clone()", "unique()", "find(v|fn)", "findIndex(v|fn)", "every(fn)", "some(fn)",
        "sorted(cmp?)", "rsorted(cmp?)", "reversed()", "map(fn)", "filter(fn)", "each(fn)",
        "forEach(fn)", "reduce(fn, init?)", "avg()", "maxBy(fn)", "minBy(fn)", "flat(d?)",
        "flatMap(fn)", "chunk(n)", "fill(v)", "shuffle()", "removeIf(fn)", "splice(i, n)",
        "findLast(fn)", "findLastIndex(fn)", "groupBy(fn)", "length"};
    static const std::vector<std::string> strm = {
        "len()", "size()", "upper()", "lower()", "toUpper()", "toLower()", "trim()", "ltrim()",
        "rtrim()", "trimLeft()", "trimRight()", "contains(x)", "has(x)", "find(x)", "index(x)",
        "indexOf(x)", "reverse()", "startsWith(x)", "endsWith(x)", "replace(a, b)", "replaceAll(a, b)",
        "repeat(n)", "substr(st, n?)", "slice(st, en?)", "substring(st, en?)", "at(i)", "charAt(i)",
        "char(i)", "split(sep)", "chars()", "lines()", "splitLines()", "count(x?)", "toInt()",
        "toFloat()", "padLeft(n, s)", "padStart(n, s)", "padRight(n, s)", "padEnd(n, s)",
        "capitalize()", "title()", "byteLen()", "charCodeAt(i)", "codePointAt(i)", "ord(i)", "length"};
    static const std::vector<std::string> dictm = {
        "len()", "size()", "count()", "keys()", "values()", "items()", "has(k)", "contains(k)",
        "get(k, def?)", "set(k, v)", "remove(k)", "delete(k)", "clear()", "merge(d)", "map(fn)",
        "filter(fn)", "forEach(fn)", "each(fn)", "invert()", "pick(keys)", "omit(keys)", "clone()",
        "name(v)", "keyOf(v)", "value(k)", "length"};
    static const std::vector<std::string> empty;
    if (type == "array") return arr;
    if (type == "string" || type == "str") return strm;
    if (type == "dict") return dictm;
    return empty;
}

// 生成一条补全项 JSON
static std::string item(const std::string &label, int kind, const std::string &detail)
{
    std::string o = "{\"label\":\"" + esc(label) + "\",\"kind\":" + std::to_string(kind) +
                    ",\"insertText\":\"" + esc(label) + "\"";
    if (!detail.empty()) o += ",\"detail\":\"" + esc(detail) + "\"";
    o += "}";
    return o;
}

static std::string completion(const std::string &text, int line, int ch)
{
    DocInfo d = scan(text);
    std::string pre = linePrefix(text, line, ch);
    // 去掉行尾空白
    std::vector<std::string> items;
    bool afterDot = false;
    {
        size_t p = pre.size();
        while (p > 0 && (pre[p - 1] == ' ' || pre[p - 1] == '\t')) p--;
        if (p > 0 && pre[p - 1] == '.')
        {
            afterDot = true;
            p--;
            size_t e = p;
            while (p > 0 && isIdChar(pre[p - 1])) p--;
            std::string recv = pre.substr(p, e - p);
            // 接收者的类型：变量表里查，查不到就当未知
            std::string typ;
            for (auto &v : d.vars)
                if (v.name == recv)
                {
                    size_t sp = v.detail.find(' ');
                    typ = v.detail.substr(0, sp);
                    break;
                }
            if (typ == "array" || typ == "string" || typ == "str" || typ == "dict")
            {
                for (auto &m : methodList(typ)) items.push_back(item(m.substr(0, m.find('(')), 2, "func " + m));
            }
            else
            {
                // 类成员优先，类不认识就给所有类的成员 + 三种容器方法
                if (!typ.empty() && d.members.count(typ))
                    for (auto &m : d.members[typ]) items.push_back(item(m.name, m.kind == "func" ? 2 : 5, m.detail));
                else
                {
                    for (auto &kv : d.members)
                        for (auto &m : kv.second) items.push_back(item(m.name, m.kind == "func" ? 2 : 5, m.detail));
                    for (auto &t : {"array", "string", "dict"})
                        for (auto &m : methodList(t)) items.push_back(item(m.substr(0, m.find('(')), 2, "func " + m));
                }
            }
        }
    }
    if (!afterDot)
    {
        for (auto &v : d.vars) items.push_back(item(v.name, 6, v.detail));
        for (auto &f : d.funcs) items.push_back(item(f.name, 3, f.detail));
        for (auto &t : d.types) items.push_back(item(t.name, 7, t.detail));
        for (auto &i : d.imports) items.push_back(item(i.name, 9, i.detail));
        for (auto &b : builtinList()) items.push_back(item(b, 3, "builtin"));
        for (auto &k : keywordList()) items.push_back(item(k, 14, "keyword"));
    }
    std::string out = "[";
    for (size_t i = 0; i < items.size(); i++)
    {
        if (i) out += ",";
        out += items[i];
    }
    out += "]";
    return out;
}

// 取第 line 行的整行文本（0 基）
static std::string lineText(const std::string &text, int line)
{
    size_t pos = 0;
    int cur = 0;
    while (pos < text.size() && cur < line)
    {
        if (text[pos] == '\n') cur++;
        pos++;
    }
    size_t e = pos;
    while (e < text.size() && text[e] != '\n' && text[e] != '\r') e++;
    std::string s = text.substr(pos, e - pos);
    return s;
}

static std::string hover(const std::string &text, int line, int ch)
{
    DocInfo d = scan(text);
    std::string full = lineText(text, line);
    size_t p = (size_t)(ch < 0 ? 0 : ch);
    if (p > full.size()) p = full.size();
    size_t e = p;
    while (p > 0 && isIdChar(full[p - 1])) p--;
    while (e < full.size() && isIdChar(full[e])) e++;
    std::string word = full.substr(p, e - p);
    if (word.empty()) return "null";
    std::string found;
    for (auto &f : d.funcs) if (f.name == word) { found = f.detail; break; }
    if (found.empty())
        for (auto &t : d.types) if (t.name == word) { found = t.detail; break; }
    if (found.empty())
        for (auto &v : d.vars) if (v.name == word) { found = v.detail; break; }
    if (found.empty())
        for (auto &b : builtinList()) if (b == word) { found = "builtin " + word; break; }
    if (found.empty()) return "null";
    std::string md = "```esc\n" + found + "\n```";
    return "{\"contents\":{\"kind\":\"markdown\",\"value\":\"" + esc(md) + "\"}}";
}

static std::string exePath(const std::string &argv0)
{
#ifdef _WIN32
    char buf[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (n > 0) return std::string(buf, n);
#endif
    return argv0;
}

static std::string tmpPath()
{
    const char *t = getenv("TEMP");
    if (!t) t = getenv("TMPDIR");
    if (!t) t = "/tmp";
    return std::string(t) + "/esc_lsp_diag.esc";
}

// 诊断直接在进程内跑一遍「只解析不执行」（和 --check 同一套 g_exec=false 路径），
// 比起子进程快，也不用担心管道/路径；跑完把全局状态原样恢复。
static std::string diagnostics(const std::string &exe, const std::string &text)
{
    (void)exe;
    bool se = g_exec, sc = g_checkMode, ss = g_stopOnError, sj = g_diagJson;
    auto sd = g_diags;
    auto sk = g_errSeenKeys;
    int sErr = g_errorCount, sDup = g_errDupHidden, sOvf = g_errOverflow;

    g_diags.clear();
    g_errSeenKeys.clear();
    g_errDupHidden = 0;
    g_errOverflow = 0;
    g_errorCount = 0;
    g_exec = false;
    g_checkMode = true;
    g_stopOnError = false;
    g_diagJson = true;

    try
    {
        ::Lexer lex(text);
        ::Parser p(lex);
        p.parseProgram();
    }
    catch (...)
    {
    }

    std::string out = "[";
    bool first = true;
    for (auto &d : g_diags)
    {
        int L = d.line - 1, C = d.col - 1;
        if (L < 0) L = 0;
        if (C < 0) C = 0;
        if (!first) out += ",";
        first = false;
        out += "{\"range\":{\"start\":{\"line\":" + std::to_string(L) + ",\"character\":" + std::to_string(C) +
               "},\"end\":{\"line\":" + std::to_string(L) + ",\"character\":" + std::to_string(C + 1) +
               "}},\"severity\":1,\"source\":\"esc\",\"message\":\"" + esc(d.msg) + "\"}";
    }
    out += "]";

    g_exec = se;
    g_checkMode = sc;
    g_stopOnError = ss;
    g_diagJson = sj;
    g_diags = sd;
    g_errSeenKeys = sk;
    g_errorCount = sErr;
    g_errDupHidden = sDup;
    g_errOverflow = sOvf;
    return out;
}
}   // namespace lsp

// ---- LSP 主循环（消息收发全从这里走）----
static int lspRun(int argc, char **argv)
{
    std::string exe = lsp::exePath(argc > 0 ? argv[0] : "esc");
    std::map<std::string, std::string> docs;

    std::cout.setf(std::ios::unitbuf);   // 每条消息立刻刷出去，编辑器才不会等

    while (true)
    {
        size_t len = 0;
        bool any = false;
        std::string line;
        bool eof = false;
        while (true)
        {
            int c = std::cin.get();
            if (c == EOF) { eof = true; break; }
            if (c == '\n')
            {
                std::string l = line;
                if (!l.empty() && l.back() == '\r') l.pop_back();
                if (l.empty()) break;
                if (l.size() > 15 && l.compare(0, 15, "Content-Length:") == 0) len = (size_t)atoll(l.c_str() + 15);
                any = true;
                line.clear();
            }
            else line += (char)c;
        }
        if (eof) break;
        if (!any || len == 0) continue;

        std::string body;
        body.resize(len);
        std::cin.read(&body[0], (std::streamsize)len);
        if ((size_t)std::cin.gcount() != len) break;

        lsp::Parser jp(body);
        lsp::JP req = jp.val();
        if (!req || req->kind != 5) continue;
        lsp::JP m = req->get("method");
        lsp::JP idv = req->get("id");
        std::string method = (m && m->kind == 3) ? m->s : "";
        std::string idraw;
        if (idv)
        {
            if (idv->kind == 2) idraw = (idv->n == (double)(long long)idv->n) ? std::to_string((long long)idv->n) : std::to_string(idv->n);
            else if (idv->kind == 3) idraw = "\"" + lsp::esc(idv->s) + "\"";
        }
        auto reply = [&](const std::string &result) {
            std::string o = "{\"jsonrpc\":\"2.0\",\"id\":" + (idraw.empty() ? "null" : idraw) + ",\"result\":" + result + "}";
            std::cout << "Content-Length: " << o.size() << "\r\n\r\n" << o;
        };
        auto notify = [&](const std::string &method2, const std::string &params) {
            std::string o = "{\"jsonrpc\":\"2.0\",\"method\":\"" + method2 + "\",\"params\":" + params + "}";
            std::cout << "Content-Length: " << o.size() << "\r\n\r\n" << o;
        };

        lsp::JP params = req->get("params");
        if (method == "initialize")
        {
            std::string caps = "{\"capabilities\":{\"textDocumentSync\":1,\"completionProvider\":{\"triggerCharacters\":[\".\"]},"
                               "\"hoverProvider\":true},\"serverInfo\":{\"name\":\"esc-lsp\",\"version\":\"" + std::string(ESC_VERSION) + "\"}}";
            reply(caps);
        }
        else if (method == "shutdown")
        {
            reply("null");
        }
        else if (method == "exit")
        {
            break;
        }
        else if (method == "textDocument/didOpen" || method == "textDocument/didChange")
        {
            lsp::JP td = params ? params->get("textDocument") : lsp::JP();
            if (!td) continue;
            lsp::JP uri = td->get("uri");
            std::string u = (uri && uri->kind == 3) ? uri->s : "";
            std::string text;
            if (method == "textDocument/didOpen")
            {
                lsp::JP t = td->get("text");
                if (t && t->kind == 3) text = t->s;
            }
            else
            {
                lsp::JP ch = params->get("contentChanges");
                if (ch && ch->kind == 4 && !ch->arr.empty())
                {
                    lsp::JP t = ch->arr.back()->get("text");
                    if (t && t->kind == 3) text = t->s;
                }
            }
            docs[u] = text;
            std::string diags = lsp::diagnostics(exe, text);
            notify("textDocument/publishDiagnostics", "{\"uri\":\"" + lsp::esc(u) + "\",\"diagnostics\":" + diags + "}");
        }
        else if (method == "textDocument/didClose")
        {
            lsp::JP td = params ? params->get("textDocument") : lsp::JP();
            lsp::JP uri = td ? td->get("uri") : lsp::JP();
            std::string u = (uri && uri->kind == 3) ? uri->s : "";
            docs.erase(u);
            notify("textDocument/publishDiagnostics", "{\"uri\":\"" + lsp::esc(u) + "\",\"diagnostics\":[]}");
        }
        else if (method == "textDocument/completion" || method == "textDocument/hover")
        {
            lsp::JP td = params ? params->get("textDocument") : lsp::JP();
            lsp::JP pos = params ? params->get("position") : lsp::JP();
            if (!td || !pos) { reply("null"); continue; }
            lsp::JP uri = td->get("uri");
            std::string u = (uri && uri->kind == 3) ? uri->s : "";
            int L = (int)(pos->get("line") ? pos->get("line")->n : 0);
            int C = (int)(pos->get("character") ? pos->get("character")->n : 0);
            std::string text = docs.count(u) ? docs[u] : std::string();
            if (method == "textDocument/completion")
                reply("{\"isIncomplete\":false,\"items\":" + lsp::completion(text, L, C) + "}");
            else
                reply(lsp::hover(text, L, C));
        }
        else if (!idraw.empty())
        {
            reply("null");   // 其它请求一律回 null，别让编辑器卡住
        }
    }
    return 0;
}

static int escMain(int argc, char **argv)
{
#ifdef _WIN32
    // 控制台统一 UTF-8，避免双击运行时中文变成乱码。
    // 只在「真正的控制台字符设备」上改：VS Code 集成终端走 ConPTY，子进程的 stdout 是管道，
    // 此时改控制台输出代码页会把整个终端会话的输出搞坏（之后连 where/g++ 都没输出）。
    if (GetFileType(GetStdHandle(-11)) == 2 /* FILE_TYPE_CHAR */)
    {
        if (GetConsoleOutputCP() != 65001) SetConsoleOutputCP(65001);
        if (GetConsoleCP() != 65001) SetConsoleCP(65001);
    }
#endif

    // argv 是 ANSI 代码页（中文路径在系统里是 GBK 字节），先统一转成 UTF-8，
// 之后内部一律 UTF-8，落盘/opendir 时再由 ioPath() 转回去
    std::vector<std::string> argStore;
    for (int i = 0; i < argc; i++) argStore.push_back(ansiToUtf8(argv[i]));
    std::vector<char *> argPtrs;
    for (auto &s : argStore) argPtrs.push_back((char *)s.c_str());
    if (!argPtrs.empty())
    {
        argc = (int)argPtrs.size();
        argv = argPtrs.data();
    }

    // 内置基类（Error）：任何模式先注册好，--check 和 REPL 里也能继承
    bootstrapBuiltinClasses();

#ifndef ESC_EMBED_SCRIPT

    // ---- 选项：可以放在脚本路径前后，顺序随意 ----
    std::vector<std::string> rest;
    bool doBuild = false;
    bool doBc = false;
    bool doPack = false;
    bool doCheck = false;
    bool doDiag = false;    // --diagnose：JSON 诊断（VS Code 扩展用）
bool doLsp = false;     // --lsp：以语言服务器方式跑（stdio JSON-RPC）
    bool doTrialRun = false;   // --run：配 --diagnose 用，真跑一遍把运行期错误也收进诊断
    bool doFmt = false;
    bool doLintMode = false;
    bool writeBack = false;
    bool fmtVerify = false;   // --fmt --verify：只判断有没有需要格式化的地方
    bool doTime = false;
    bool doProfile = false;
    for (int i = 1; i < argc; i++)
    {
        std::string a = argv[i];
        if (a == "--help" || a == "-h" || a == "/?") { printUsage(); return 0; }
        if (a == "--version" || a == "-v") { printf("EasyScript %s\n", ESC_VERSION); return 0; }
        if (a == "--add")
        {
            if (i + 1 >= argc) { printf("用法： esc --add owner/repo[@tag]\n"); return 2; }
            return pkgInstall(argv[++i]);
        }
        if (a.rfind("--add=", 0) == 0) return pkgInstall(a.substr(6));
        if (a == "--pkg")
        {
            if (i + 1 >= argc) { printf("用法： esc --pkg list | search <kw> | update | remove <包名>[@版本]\n"); return 2; }
            std::string pkgAct = argv[++i];
            std::string pkgArg;
            if (i + 1 < argc && argv[i + 1][0] != '-') pkgArg = argv[++i];
            return pkgCommand(pkgAct, pkgArg);
        }
        if (a == "--build") { doBuild = true; continue; }
        if (a == "--bc") { doBc = true; continue; }
        if (a == "--pack") { doPack = true; continue; }
        if (a == "--check") { doCheck = true; continue; }
        if (a == "--lsp")   // 语言服务器：stdio 上跑 JSON-RPC，给任意编辑器用
        {
            doLsp = true;
            continue;
        }
        if (a == "--diagnose")   // 只解析不执行，把问题以 JSON 打给扩展
        {
            doDiag = true;
            doCheck = true;
            g_diagJson = true;
            g_stopOnError = false;
            continue;
        }
        if (a == "--fmt") { doFmt = true; continue; }
        if (a == "--run") { doTrialRun = true; continue; }   // 配 --diagnose：试跑一遍找运行期错误（无副作用）
        if (a == "--verify") { fmtVerify = true; continue; }   // 配 --fmt：只报告是否需要格式化，不动文件
        if (a == "--lint") { doLintMode = true; continue; }
        if (a == "--write") { writeBack = true; continue; }
        if (a == "--trace") { g_trace = true; continue; }
        if (a == "--debug") { g_debugMode = true; continue; }
        if (a == "--break" && i + 1 < argc)   // --break 5 / --break 12,20
        {
            std::string spec = argv[++i];
            std::string cur;
            for (size_t k = 0; k <= spec.size(); k++)
            {
                if (k == spec.size() || spec[k] == ',')
                {
                    int n = atoi(cur.c_str());
                    if (n > 0) g_breakpoints.insert(n);
                    cur.clear();
                }
                else cur.push_back(spec[k]);
            }
            continue;
        }
        if (a == "--errorlang")
        {
            std::string v = (i + 1 < argc) ? argv[++i] : "";
            std::string u;
            for (size_t k = 0; k < v.size(); k++) u += (char)tolower((unsigned char)v[k]);
            if (u == "zh-cn" || u == "zh" || u == "cn" || u == "chinese") g_errorLang = 1;
            else if (u == "en-us" || u == "en" || u == "english" || u.empty()) g_errorLang = 0;
            else { printf("--errorlang 只认 ZH-CN / EN-US，收到：%s\n", v.c_str()); return 2; }
            continue;
        }
        if (a.rfind("--errorlang=", 0) == 0)
        {
            std::string v = a.substr(12), u;
            for (size_t k = 0; k < v.size(); k++) u += (char)tolower((unsigned char)v[k]);
            if (u == "zh-cn" || u == "zh" || u == "cn" || u == "chinese") g_errorLang = 1;
            else if (u == "en-us" || u == "en" || u == "english") g_errorLang = 0;
            else { printf("--errorlang 只认 ZH-CN / EN-US，收到：%s\n", v.c_str()); return 2; }
            continue;
        }
        if (a == "--time") { doTime = true; continue; }
                if (a == "--profile" || a == "--prof") { doProfile = true; g_profMode = true; continue; }
        if (a == "--continue-on-error") { g_stopOnError = false; continue; }
        if (a == "--stop-on-error") { g_stopOnError = true; continue; }
        rest.push_back(a);
    }

    if (doLsp) return lspRun(argc, argv);

    // --pack 出来的 exe：脚本在自己的尾部，rest 里全是脚本参数
    bool packedSelf = false;
    if (g_bcMainUnit < 0)
    {
        std::string selfBlob;
        if (selfPackedBlob(selfBlob) && bcDeserialize(selfBlob))
        {
            g_bcMainUnit = 0;
            packedSelf = true;
        }
    }

    if (rest.empty() && !packedSelf)
    {
        printf("EasyScript %s  ·  交互模式（:help 看命令，exit 退出）`n", ESC_VERSION);
        // 交互模式：作用域和函数表都留着；未闭合的 { ( [ 和行尾 ':' 会自动续行
        std::string pending;
        std::string carry;
        int quitCode = -1;

        auto execPending = [&]()
        {
            if (pending.empty()) return;
            try
            {
                replExec(pending);
            }
            catch (const EvalError &e)
            {
                printf("%s\n", e.msg.c_str());
            }
            catch (const EscFatal &)
            {
                // 错误信息上面已经打印了：交互模式不要一错就退出
                g_errorCount = 0;
            }
            catch (const ExitSignal &x)
            {
                quitCode = x.code;
            }
            g_flow = FLOW_NORMAL;
            g_breakLabel.clear();
            g_loopDepth = 0;
            g_switchDepth = 0;
            g_funcDepth = 0;
            g_exec = true;
            pending.clear();
        };

        while (true)
        {
            std::string line;
            if (!carry.empty())
            {
                line = carry;
                carry.clear();
            }
            else
            {
                printf(pending.empty() ? "\nesc> " : "  ...> ");
                fflush(stdout);
                if (!std::getline(std::cin, line)) break;
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
                    line.pop_back();                       // 去掉 CRLF 的尾巴
            }

            std::string t = line;                          // 去掉行首空白后的版本
            while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(t.begin());
            // : 开头是元命令，不进解释器（只在没在多行输入中间时生效）
            if (pending.empty() && !t.empty() && t[0] == ':')
            {
                std::string cmd = t.substr(1), arg;
                size_t sp = cmd.find_first_of(" \t");
                if (sp != std::string::npos) { arg = cmd.substr(sp + 1); cmd = cmd.substr(0, sp); }
                while (!arg.empty() && (arg.front() == ' ' || arg.front() == '\t')) arg.erase(arg.begin());
                if (cmd == "help" || cmd == "h" || cmd == "?") { replMetaHelp(); continue; }
                if (cmd == "quit" || cmd == "q" || cmd == "exit") break;
                if (cmd == "clear" || cmd == "cls")
                {
                    printf("\x1b[2J\x1b[H");
                    fflush(stdout);
                    continue;
                }
                if (cmd == "version" || cmd == "v") { printf("EasyScript %s\n", ESC_VERSION); continue; }
                if (cmd == "funcs" || cmd == "f") { replListFuncs(); continue; }
                if (cmd == "load" || cmd == "run")
                {
                    if (arg.empty()) { printf(":load 后面要跟文件路径\n"); continue; }
                    std::ifstream fin(ioPath(arg).c_str(), std::ios::binary);
                    if (!fin) { printf("读不到文件：%s\n", arg.c_str()); continue; }
                    std::string all((std::istreambuf_iterator<char>(fin)), std::istreambuf_iterator<char>());
                    fin.close();
                    try { replExec(all); }
                    catch (const EvalError &e) { printf("%s\n", e.msg.c_str()); }
                    catch (const EscFatal &) { g_errorCount = 0; }
                    g_flow = FLOW_NORMAL;
                    g_exec = true;
                    continue;
                }
                printf("不认识的命令 :%s（:help 看全部）\n", cmd.c_str());
                continue;
            }

            if (t == "exit" || t == "quit")
            {
                if (pending.empty()) break;
            }
            if (pending.empty() && t.empty()) continue;

            if (!pending.empty())
            {
                bool indented = !line.empty() && (line[0] == ' ' || line[0] == '\t');
                if (indented) { pending += line + "\n"; continue; }   // 缩进块继续吃
                if (!t.empty() && needMoreInput(pending))             // 花括号还没闭合，继续吃
                {
                    pending += line + "\n";
                    continue;
                }
                if (!t.empty()) carry = line;                         // 这一行属于下一条
                execPending();                                        // 空行 / 非缩进行 → 收块
                if (quitCode >= 0) return quitCode;
                continue;
            }

            pending = line + "\n";
            if (needMoreInput(pending)) continue;         // 等后续行
            execPending();
            if (quitCode >= 0) return quitCode;
        }
        return 0;
    }

    // esc --build x.esc [out.exe]  ->  生成独立 exe
    if (doBuild)
    {
        std::vector<char *> bv;
        bv.push_back(argv[0]);
        bv.push_back((char *)"--build");
        for (auto &s : rest) bv.push_back((char *)s.c_str());
        int rc = buildExe((int)bv.size(), bv.data());
#ifdef _WIN32
        if (isOwnConsole())
        {
            printf("\n[打包结束] 按回车键退出...");
            std::cin.clear();
            std::cin.get();
        }
#endif
        return rc;
    }

    // esc --bc x.esc [out.escb]  ->  只编字节码
    if (doBc)
    {
        std::vector<char *> bv;
        bv.push_back(argv[0]);
        bv.push_back((char *)"--bc");
        for (auto &s : rest) bv.push_back((char *)s.c_str());
        return bcCommand((int)bv.size(), bv.data());
    }

    // esc --pack x.esc [out.exe]  ->  复制解释器自己 + 尾部追加字节码
    if (doPack)
    {
        std::vector<char *> bv;
        bv.push_back(argv[0]);
        bv.push_back((char *)"--pack");
        for (auto &s : rest) bv.push_back((char *)s.c_str());
        int rc = packExe((int)bv.size(), bv.data());
#ifdef _WIN32
        if (isOwnConsole())
        {
            printf("\n[打包结束] 按回车键退出...");
            std::cin.clear();
            std::cin.get();
        }
#endif
        return rc;
    }

    // 主脚本从哪来：① packed exe 的尾部字节码 ② .escb 文件 ③ .esc 源码
    std::string scriptArg;
    std::string src;
    size_t argStart = 1;   // args 从 rest 的第几个开始（打包 exe 没有脚本名，从 0 起）
    if (packedSelf)
    {
        scriptArg = g_bcUnits[0].path;
        src = g_bcUnits[0].src;
        argStart = 0;
    }
    else
    {
        scriptArg = rest[0];
        bool isBc = scriptArg.size() > 5 && scriptArg.compare(scriptArg.size() - 5, 5, ".escb") == 0;
        if (isBc)
        {
            std::string blob;
            if (!readBinaryAll(scriptArg, blob) || !bcDeserialize(blob))
            {
                printf(trMsg("error: broken bytecode %s\n", "error: 字节码文件坏了 %s\n"), scriptArg.c_str());
                return 1;
            }
            g_bcMainUnit = 0;
            src = g_bcUnits[0].src;
        }
        else if (!loadSourceFile(scriptArg, src))
        {
            printf(trMsg("error: cannot open file %s\n", "error: 打不开文件 %s\n"), scriptArg.c_str());
            return 1;
        }
    }

    if (doLintMode) return doLint(scriptArg);
    if (doFmt)
    {
        std::vector<std::string> src = readLinesOf(scriptArg);
        std::string out = fmtLines(src);
        if (fmtVerify)
        {
            std::string raw;
            if (!loadSourceFile(scriptArg, raw)) { printf(trMsg("error: cannot open file %s\n", "error: 打不开文件 %s\n"), scriptArg.c_str()); return 1; }
            std::string norm = raw;
            if (norm.size() >= 3 && (unsigned char)norm[0] == 0xEF && (unsigned char)norm[1] == 0xBB && (unsigned char)norm[2] == 0xBF)
                norm = norm.substr(3);                     // BOM 不算差异以外的内容，照样算「要格式化」
            if (norm == out)
            {
                printf("fmt: %s 已经是格式化后的样子\n", scriptArg.c_str());
                return 0;
            }
            printf("fmt: %s 需要格式化（esc --fmt %s --write）\n", scriptArg.c_str(), scriptArg.c_str());
            return 1;
        }
        if (writeBack)
        {
            if (!saveTextFile(scriptArg, out, false)) { printf(trMsg("error: cannot write %s\n", "error: 写不了 %s\n"), scriptArg.c_str()); return 1; }
            printf("fmt: 已重写 %s\n", scriptArg.c_str());
        }
        else
        {
            printf("%s", out.c_str());
        }
        return 0;
    }
    if (g_debugMode)
    {
        // 调试时要把「当前行」原样显示出来，先把源码按行存好（1-based）
        g_dbgSrcLines.clear();
        std::string cur;
        for (char ch : src)
        {
            if (ch == '\n') { g_dbgSrcLines.push_back(cur); cur.clear(); }
            else if (ch != '\r') cur.push_back(ch);
        }
        if (!cur.empty()) g_dbgSrcLines.push_back(cur);
        printf("[debug] %s  ·  断点 %d 个  ·  h 看命令，n 下一步，c 继续，q 退出\n",
               scriptArg.c_str(), (int)g_breakpoints.size());
    }
    g_scriptDir = packedSelf ? dirOfPath(argv[0]) : dirOfPath(scriptArg);   // import 相对路径按脚本所在目录找
    g_diagFile = scriptArg;   // --diagnose 的 file 字段

    // 命令行参数：esc x.esc a b c  ->  args = {"a","b","c"}、argc = 3
    ArrayT argvList;
    for (size_t i = argStart; i < rest.size(); i++) argvList.push_back(Variant(rest[i]));
    scope.push_back(makeVar("args", Variant(argvList)));
    scope.push_back(makeVar("argc", Variant((long long)argvList.size())));
    if (doCheck) { g_exec = false; g_checkMode = true; }   // --check：只解析、预扫，不执行任何语句
    if (doDiag && doTrialRun)
    {
        // --diagnose --run：真跑一遍，但 print/input/sleep/exit 吞掉、写盘开窗假成功，
        // 语句预算 + 3 秒上限兜住死循环，跑出来的运行期错误会照常进 g_diags
        g_exec = true;
        g_checkMode = false;
        g_trial = true;
        g_trialBudget = 20000000LL;
        g_trialDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        g_trialInputs = 0;
    }

#else
    // 打包后的 exe：脚本来自编译期嵌入的字符串，参数从 argv[1] 起
    std::string src = g_embedSrc;
    g_scriptDir = dirOfPath(argv[0]);

    ArrayT argvList;
    for (int i = 1; i < argc; i++) argvList.push_back(Variant(std::string(argv[i])));
    scope.push_back(makeVar("args", Variant(argvList)));
    scope.push_back(makeVar("argc", Variant((long long)argvList.size())));
#endif
    Lexer lex(src);
    if (g_bcMainUnit >= 0)
    {
        // 有字节码：跳过词法分析，Parser 直接吃 token 数组
        bcBindSrcId(g_bcMainUnit, lex.mySrcId);
        lex.replayMode = true;
        lex.replaySrc = &g_bcUnits[g_bcMainUnit].toks;
        lex.replayIdx = 0;
    }
    Parser p(lex);
    auto tStart = std::chrono::steady_clock::now();
    try
    {
        p.parseProgram();
    }
    catch (const EvalError &e)
    {
        printf("%s\n", e.msg.c_str());
        if (!e.stack.empty()) printf("%s", e.stack.c_str());
        g_errorCount++;
    }
    catch (const TrialStop &)
    {
        // 试跑刹车（死循环 / 超三秒）：不报错，已经收集到的诊断照常吐出去
    }
    catch (const EscFatal &f)
    {
        return f.code;
    }
    catch (const ExitSignal &x)
    {
        return x.code;   // exit(n) 的返回码
    }

#ifndef ESC_EMBED_SCRIPT
    if (doDiag)
    {
        // --diagnose：只吐一行 JSON，扩展拿去显示 Problems
        std::string out = "{\"file\":\"" + jsonEsc(scriptArg) + "\",\"diags\":[";
        for (size_t k = 0; k < g_diags.size(); k++)
        {
            const DiagItem &d = g_diags[k];
            if (k) out += ",";
            out += "{\"line\":" + std::to_string(d.line) + ",\"col\":" + std::to_string(d.col) +
                   ",\"msg\":\"" + jsonEsc(d.msg) + "\"}";
        }
        out += "]}";
        printf("%s\n", out.c_str());
    }
    if (doCheck && !doDiag)
    {
        if (g_errorCount == 0) printf(trMsg("syntax OK: %s\n", "语法通过: %s\n"), scriptArg.c_str());
        else printf(trMsg("syntax FAIL: %s (%d issue(s))\n", "语法错误: %s（%d 处）\n"), scriptArg.c_str(), g_errorCount);
    }
    if (doTime)
    {
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
        printf("[time] %.2f ms\n", ms);
    }
    if (doProfile)
    {
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
        printProfile(ms);
    }
    if (g_errorCount > 0 && !doCheck)
        printf(trMsg("[%d error(s)]\n", "[共 %d 处错误]\n"), g_errorCount);   // 收集模式的汇总行（不含 "error:" 字样）
    if (g_errDupHidden > 0)
        printf(trMsg("[same error repeated %d more time(s), collapsed]\n",
                     "[同一处错误又重复了 %d 次，已合并]\n"), g_errDupHidden);
    if (g_errOverflow > 0)
        printf(trMsg("[%d more issue(s) not shown]\n",
                     "[还有 %d 处错误未显示]\n"), g_errOverflow);
#endif

#ifdef _WIN32
    if (isOwnConsole())
    {
        printf("\n[运行结束] 按回车键退出...");
        std::cin.clear();
        std::cin.get();
    }
#endif
    return g_errorCount ? 1 : 0;   // 出过错 → 非 0 退出码，脚本串联/CI 能判出来
}

// 递归和深层表达式都在啃原生栈，默认 1MB 太浅（400 层左右就爆），
// 所以真正的执行放到一个开了大栈的线程里跑（Windows 用 CreateThread，POSIX 用 pthread）
struct EscRunCtx
{
    int argc;
    char **argv;
    int rc;
};

#ifdef _WIN32
static unsigned long __stdcall escRunThread(void *p)
#else
static void *escRunThread(void *p)
#endif
{
    EscRunCtx *c = (EscRunCtx *)p;
    try
    {
        c->rc = escMain(c->argc, c->argv);
    }
    catch (...)
    {
        c->rc = 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    EscRunCtx ctx{argc, argv, 0};
    void *h = CreateThread(nullptr, 256ull * 1024ull * 1024ull, escRunThread, &ctx, 0, nullptr);
    if (h)
    {
        WaitForSingleObject(h, 0xFFFFFFFFu);
        CloseHandle(h);
        return ctx.rc;
    }
#else
    EscRunCtx ctx{argc, argv, 0};
    // 线程栈要够大：解析器是深递归（无 AST），默认栈跑稍复杂的脚本就爆
    // 但各系统允许的上限不同，macOS 上 256MB 会 setstacksize 失败 → 退回默认 512KB → 解析直接崩
    static const size_t kStackSizes[] = {
#ifdef __APPLE__
        (size_t)64 * 1024 * 1024, (size_t)32 * 1024 * 1024, (size_t)16 * 1024 * 1024
#else
        (size_t)256 * 1024 * 1024, (size_t)64 * 1024 * 1024, (size_t)32 * 1024 * 1024
#endif
    };
    pthread_t th;
    bool started = false;
    for (size_t si = 0; si < sizeof(kStackSizes) / sizeof(kStackSizes[0]) && !started; ++si)
    {
        pthread_attr_t attr;
        if (pthread_attr_init(&attr) != 0) break;
        if (pthread_attr_setstacksize(&attr, kStackSizes[si]) == 0)
            started = (pthread_create(&th, &attr, escRunThread, &ctx) == 0);
        pthread_attr_destroy(&attr);
    }
    if (started)
    {
        pthread_join(th, nullptr);
        return ctx.rc;
    }
#endif
    return escMain(argc, argv);
}



