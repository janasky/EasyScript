#if defined(__APPLE__) && !defined(_XOPEN_SOURCE)
// macOS 把 ucontext 标成 deprecated，不声明 XOPEN 就直接 #error
#define _XOPEN_SOURCE 700
#endif

// wasm 目标（浏览器 playground）：wasi-sdk 直接编，或者 emscripten 的 standalone wasm。
// 两者都没有 ucontext / fiber / 子进程，相关能力在下面用 ESC_WASM 分支退化成「不可用 + 明确报错」
#if (defined(__wasi__) || defined(__EMSCRIPTEN__)) && !defined(ESC_WASM)
#define ESC_WASM 1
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
#include <unordered_set>
#include <cstring>
#include <cstdarg>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <functional>
#include <chrono>
#include <regex>
#include <atomic>
#include <mutex>
#include <deque>
#include <condition_variable>
#ifndef ESC_WASM
#include <thread>   // wasi-sysroot 的 libc++ 编的时候没开线程支持，<thread> 直接 #error
#endif
#ifdef ESC_WASM
// wasi 的 libc++ 编译时没开线程（_LIBCPP_HAS_NO_THREADS），<mutex> 里根本不定义 std::mutex /
// std::lock_guard。wasm 是单线程，补一套空壳让带锁的代码原样编过，运行时就是直通。
namespace std {
struct mutex {
    void lock() {}
    void unlock() {}
    bool try_lock() { return true; }
};
template <class _M> struct lock_guard {
    explicit lock_guard(_M &) {}
    lock_guard(_M &, bool) {}
};
template <class _M> struct unique_lock {
    _M &m_;
    explicit unique_lock(_M &m) : m_(m) {}
    void lock() { m_.lock(); }
    void unlock() { m_.unlock(); }
};
}  // namespace std
// wasi 里没有线程，但 libc++abi 的 cxa_thread_atexit.o 仍引用这两个 TLS 接口
// （只要程序里有带析构的 thread_local 就会把它拉进来）。补两个空桩，链接就能过；
// wasm 是单线程，TLS 析构注册走不到这里。
extern "C" int pthread_key_create(unsigned *key, void (*)(void *)) {
    if (key) *key = 0;
    return 0;
}
extern "C" int pthread_setspecific(unsigned key, const void *val) {
    (void)key;
    (void)val;
    return 0;
}
#endif
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#include <climits>
#ifdef _WIN32
#include <direct.h>
#include <process.h>   // _spawnvp：--watch 重跑时绕开 cmd，免得路径里的引号被 cmd 吃掉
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
// socket：winsock2.h 必须在 windows.h 之后、且上面定义了 WIN32_LEAN_AND_MEAN
// （它挡住了旧 winsock.h，不然两个头会打架）。链接时加 -lws2_32。
#ifndef ESC_WASM
#include <winsock2.h>
#include <ws2tcpip.h>
#endif
#else
#include <unistd.h>
#ifndef ESC_WASM
#include <ucontext.h>     // wasi 没有协程上下文：生成器在 wasm 下走「不可用」分支
#include <pthread.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <fcntl.h>
#include <poll.h>
#include <errno.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>   // macOS 没有 /proc/self/exe，取 exe 路径要用这个
#endif
#endif

// 跨平台小件：编目录/删目录，以及协程入口的调用约定
// （协程本身：Windows 用 Fiber，POSIX 用 ucontext，都是同一个线程里手动切栈）
// Linux 上的图形窗口走 X11（运行期 dlopen，不引入编译依赖）
#if defined(__linux__) && !defined(ESC_WASM)
#define ESC_USE_X11 1
#endif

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

// 睡一会儿（sleep 内置函数、watch 重试间隔都走它）。
// wasm 里没有线程也不能阻塞浏览器主线程：直接返回，语义退化成「不睡」。
inline void escSleepMs(double ms)
{
#ifdef ESC_WASM
    (void)ms;
#else
    if (ms > 0) std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(ms));
#endif
}

#ifdef ESC_WASM
// wasm 目标缺两个东西，只在这里补垫片：
//   1) system：wasi-libc 声明了但没有实现（没法 fork/exec）。playground 里
//      --run / g++ 编译 / git 这些能力本来就不可用，一律返回 -1 让调用处照常报错。
//   2) pthread_mutex_lock/unlock：无线程版 sysroot 的 libc++abi 的 fallback_malloc 会调它们，
//      单线程下拿锁永远成功，直接返回 0。
// 注意：只有异常版 libc++abi 才需要这里，见 wasm\README-wasm.md。
#include <pthread.h>
extern "C" int system(const char *cmd)
{
    (void)cmd;
    return -1;
}
extern "C" int pthread_mutex_lock(pthread_mutex_t *m)
{
    (void)m;
    return 0;
}
extern "C" int pthread_mutex_unlock(pthread_mutex_t *m)
{
    (void)m;
    return 0;
}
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
    TOK_CMP3,        // <=> 三路比较
    TOK_MATCH, TOK_NMATCH,
    TOK_AND, TOK_OR, TOK_BITAND, TOK_BITOR, TOK_NOT,
    TOK_XOR, TOK_TILDE, TOK_SHL, TOK_SHR, TOK_QUESTION,
    TOK_POW, TOK_NULLCOALESCE, TOK_NCASSIGN, TOK_PIPE,
    TOK_EQ, TOK_COMMA, TOK_COLON, TOK_COLONEQ, TOK_SEMI,
    TOK_NEWLINE, TOK_INDENT, TOK_DEDENT,
    TOK_LPAREN, TOK_RPAREN,
    TOK_LBRACK, TOK_RBRACK,
    TOK_LBRACE, TOK_RBRACE,
    TOK_DOT,
    TOK_LET, TOK_VAR, TOK_INT, TOK_FLOAT, TOK_CHR, TOK_STR, TOK_ARRAY,
    TOK_IF, TOK_ELIF, TOK_ELSE, TOK_PASS, TOK_WHILE, TOK_UNTIL, TOK_DO, TOK_REPEAT, TOK_LOOP, TOK_BREAK, TOK_CONTINUE,
    TOK_FOR, TOK_FOREACH, TOK_IN,
    TOK_CASE, TOK_DEFAULT, TOK_SWITCH,
    TOK_FUNC, TOK_RETURN, TOK_ARROW, TOK_LIMITARROW,
    TOK_PRINT, TOK_INPUT,
    TOK_NULL, TOK_GLOBAL, TOK_FALLTHROUGH, TOK_TRY, TOK_CATCH, TOK_IMPORT, TOK_DICT,
    TOK_VOID, TOK_PTR, TOK_CONST, TOK_STRUCT, TOK_CLASS, TOK_ENUM, TOK_THROW, TOK_DOTDOT, TOK_DOTDOTEQ,
    TOK_ELLIPSIS, TOK_SAFEDOT, TOK_SAFELBRACK, TOK_SAFECALL, TOK_FINALLY, TOK_IS, TOK_FATARROW, TOK_NAMESPACE, TOK_BACKSLASH,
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
        ".", "..", "...", "..=", ":", ";", ",", "(", ")", "[", "]", "{", "}", "<=>"};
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

// 下面这几个都是「当前线程正在解析/执行到哪」的游标，worker 是真线程，
// 共享一份就会互相串行号，所以一律 thread_local。
thread_local int g_tokLine = 1;   // 最近一次取字符时的行号，Token 构造时取它
thread_local int g_tokCol = 1;    // 最近一次取字符时的列号（从 1 开始）
thread_local int g_tokSrcId = 0;  // 最近一次取字符时用的是哪份源码，Token 构造时取它
thread_local int g_errSrcId = 0;  // 报错位置所在的那份源码

// 报错要能显示源码行，连回放（函数体/循环体）也要对得上：
// 每份被词法分析过的源码留一份，Token 记住自己在哪一份里。
std::vector<std::string> g_srcPool;
// worker 线程执行回放时也会登记源码 / 读它回溯行号，所以这里必须加锁。
static std::mutex g_srcPoolMutex;
int registerSrc(const std::string &s)
{
    if (s.empty()) return -1;
    std::lock_guard<std::mutex> lk(g_srcPoolMutex);
    if (s.size() > 4096)      // 整份脚本：内容相同就复用，别每次重存
    {
        for (size_t i = 0; i < g_srcPool.size(); i++)
            if (g_srcPool[i].size() == s.size() && g_srcPool[i] == s) return (int)i;
    }
    g_srcPool.push_back(s);
    return (int)g_srcPool.size() - 1;
}
// 取某份源码（报错回显用）；池子在执行期还会增长，拷贝出来避免引用失效
std::string srcText(int id)
{
    std::lock_guard<std::mutex> lk(g_srcPoolMutex);
    if (id >= 0 && id < (int)g_srcPool.size()) return g_srcPool[id];
    return std::string();
}
thread_local int g_errLine = 1;   // 报错时打印的行号
thread_local int g_errCol = 1;    // 报错时打印的列号
thread_local int g_lastIdentLine = 0;   // 最近吃掉的那个标识符的位置：报「未定义变量」时插入符指它
thread_local int g_lastIdentCol = 0;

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
std::mutex g_diagMutex;                        // worker 线程报错时也会写 g_diags / g_diagKeys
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

// ---- 线程本地容器（给 worker 用）----
// MinGW + 静态链接时，线程里首次初始化的 thread_local 非平凡对象（vector / set / string…）
// 会在线程退出时走 __cxa_thread_atexit 析构；老版本 gcc 上这条路径会二次释放，
// 把堆写坏（CI 上就是 worker_basic / worker_sync 必崩、stdout 一个字都没 flush，rc=0xC0000374）。
// 所以这些变量一律包一层「析构平凡」的壳：真正的容器放在堆上、永不回收
// （每线程一份、进程结束就还给系统，量很小）。
template <class T>
struct TlsVec
{
    T *p = nullptr;
    T &v()
    {
        if (!p) p = new T();
        return *p;
    }
    T &get() { return v(); }
    operator T &() { return v(); }   // 让 std::move(g_x)、传引用形参这类写法照旧可用
    void push_back(const typename T::value_type &x) { v().push_back(x); }
    void push_back(typename T::value_type &&x) { v().push_back(std::move(x)); }
    void pop_back() { v().pop_back(); }
    typename T::reference back() { return v().back(); }
    typename T::const_reference back() const { return const_cast<TlsVec *>(this)->v().back(); }
    bool empty() const { return p == nullptr || p->empty(); }   // 只读，不分配
    size_t size() const { return p ? p->size() : 0; }
    void clear()
    {
        if (p) p->clear();
    }
    void resize(size_t n) { v().resize(n); }
    void reserve(size_t n) { v().reserve(n); }
    typename T::reference operator[](size_t i) { return v()[i]; }
    typename T::const_reference operator[](size_t i) const { return (*p)[i]; }
    typename T::iterator begin() { return v().begin(); }
    typename T::iterator end() { return v().end(); }
    TlsVec &operator=(const T &x)
    {
        v() = x;
        return *this;
    }
    TlsVec &operator=(T &&x)
    {
        v() = std::move(x);
        return *this;
    }
};

thread_local bool g_throwErrors = false;   // 在 try 块里：报错改成抛异常，交给 catch
thread_local int g_tryDepth = 0;

// 运行期报错默认「收集起来继续跑」，最后统一汇总报错条数；
// --stop-on-error 可以恢复「第一条错就停」。
// 预扫 / 录制阶段（g_exec = false）不触发，免得好几条预扫路径被同一条错误炸掉
struct EscFatal { int code; };
extern thread_local bool g_exec;   // 定义在下面
extern thread_local bool g_recOnly;   // 录制阶段（只收 token 不执行）的粘性标志
bool g_stopOnError = false;   // --stop-on-error 打开：第一处错就退出
bool g_suppressErr = false;   // try 出错后重扫块尾：静默吃语法，不再报
bool g_trace = false;         // --trace：每条语句执行前打印位置
// --cov：语句覆盖率。g_covAll 是「扫到的语句行」（预扫也记），g_covHit 是「真的执行过的」
bool g_covOn = false;
std::map<std::string, std::set<int>> g_covAll;
std::map<std::string, std::set<int>> g_covHit;
// --cov 时每条语句都往上面两张表里插行号；worker 是真线程，不锁就是并发改 map/set → 堆损坏。
// 只在 g_covOn 时加锁，正常执行零开销。
std::mutex g_covMutex;
thread_local int g_errorCount = 0;   // 本次运行累计报错条数，决定进程退出码（worker 各线程各算，错了靠 hasErr 回流）
// 同一个位置同一条消息只打一遍：循环体里写错一行，以前会刷几十万条、
// 控制台直接卡死（实测 30 万次循环喷出 46 MB 文本）。重复的只计数，末尾合并成一行。
thread_local TlsVec<std::set<std::string>> g_errSeenKeys;
thread_local int g_errDupHidden = 0;       // 被合并掉的重复错误次数
thread_local int g_errOverflow = 0;        // 超过打印上限、没显示出来的错误处数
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
// worker 是同一个进程里的真线程，每个线程各跑各的函数调用；调用栈必须是 thread_local，
// 否则多个 worker 并发 push_back / pop_back 同一个 vector，直接把堆写坏
// （Windows 上 0xC0000374，Linux 上是 SIGSEGV）。语义不变：报错时打印当前线程的调用栈。
thread_local std::vector<CallFrameInfo> g_callStack;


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
thread_local Lexer *g_curLex = nullptr;
std::string errLineCtxText(const char *msg);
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
    {"need '{' after with\n", "with 后面要一个 '{' 块\n"},
    {"need a field name or key inside with\n", "with 里要一个字段名或键\n"},
    {"need = or ':' after %s in with\n", "with 里的 %s 后面要 = 或 :\n"},
    {"missing } in with\n", "with 快缺少 }\n"},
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
    {"generators need a fiber to switch stacks, and wasm has none; collect the values into an array instead (or run this natively)\n", "生成器需要协程切栈，而 wasm 没有协程；请把值收进数组，或者用原生版跑\n"},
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
    {"need ':' after when\n", "when 后面要 ':'\n"},
    {"multi-assign needs a variable name\n", "多重赋值需要一个变量名\n"},
    {"multi-assign needs ')' before '='\n", "多重赋值 '=' 前面少了 ')'\n"},
    {"multi-assign needs '='\n", "多重赋值少了 '='\n"},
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
    {"need case, default or when in switch expression\n", "switch 表达式里要 case、default 或 when\n"},
    {"need ':' after case in switch expression\n", "switch 表达式里 case 后面要 ':'\n"},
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
// g_prof 是各线程汇总到一处的（--profile 要打整体报告），写入必须加锁；
// 只有 g_profMode 打开时才会走这条路，平时零开销。
static std::mutex g_profMutex;

struct ProfFrame { std::string key; long long t0; double childNs; };
// 调用栈是「当前线程正在调谁」，必须每线程一份，不然 worker 会往主线程的栈里塞帧
static thread_local TlsVec<std::vector<ProfFrame>> g_profStack;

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
        {
            std::lock_guard<std::mutex> plk(g_profMutex);   // worker 线程也会记
            ProfEntry &e = g_prof[k];
            e.calls++;
            e.ns += total;
            e.selfNs += (child < total) ? (total - child) : 0.0;
        }
        if (!g_profStack.empty()) g_profStack.back().childNs += total;
    }
};

// --cov：跑完打印每个文件的语句覆盖率，以及没被覆盖到的行号
static void printCoverage()
{
    if (g_covAll.empty()) return;
    // 汇总期间可能还有 worker 线程在记命中（超时没 join 掉的那种），这里也拿同一把锁
    std::lock_guard<std::mutex> covLk(g_covMutex);
    printf("[cov] %-38s %8s %8s %8s\n", trMsg("file", "文件"), trMsg("hit", "命中"), trMsg("all", "语句"), trMsg("cover", "覆盖率"));
    int tAll = 0, tHit = 0;
    for (std::map<std::string, std::set<int>>::iterator it = g_covAll.begin(); it != g_covAll.end(); ++it)
    {
        int all = (int)it->second.size();
        std::set<int> &hitSet = g_covHit[it->first];
        int hit = 0;
        std::string missed;
        for (std::set<int>::iterator s = it->second.begin(); s != it->second.end(); ++s)
        {
            if (hitSet.count(*s)) hit++;
            else
            {
                if (missed.size() < 600) { if (!missed.empty()) missed += ","; missed += std::to_string(*s); }
            }
        }
        tAll += all;
        tHit += hit;
        printf("[cov] %-38s %8d %8d %7.1f%%\n", it->first.c_str(), hit, all, all ? 100.0 * hit / all : 0.0);
        if (!missed.empty()) printf("[cov]   未覆盖行: %s%s\n", missed.c_str(), missed.size() >= 600 ? " ..." : "");
    }
    printf("[cov] %-38s %8d %8d %7.1f%%\n", trMsg("total", "合计"), tHit, tAll, tAll ? 100.0 * tHit / tAll : 0.0);
}

static void printProfile(double totalMs)
{
    if (!g_profMode || g_prof.empty()) return;
    std::vector<std::pair<std::string, ProfEntry>> v;
    {
        std::lock_guard<std::mutex> plk(g_profMutex);
        v.assign(g_prof.begin(), g_prof.end());
    }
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
// ---------- 输出分流：DAP 调试会话里 print / 报错得走 output 事件，混进 stdout 会撕坏协议流 ----------
extern bool g_dapMode;                                       // 定义在 40_runtime（调试段）
extern bool g_debugMode;                                     // 同上
void (*g_dapOut)(const std::string &s, int cat) = nullptr;   // 1 = stdout，2 = stderr
inline void outEmit(const std::string &s, int cat = 1)
{
    if (g_dapOut) { g_dapOut(s, cat); return; }
    fwrite(s.data(), 1, s.size(), cat == 2 ? stderr : stdout);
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
        {
            std::lock_guard<std::mutex> dgLk(g_diagMutex);   // worker 线程也会走到这里
            if (g_diags.size() < kDiagMax && g_diagKeys.insert(key).second)
                g_diags.push_back(d);
        }
        g_errorCount++;
        if (g_stopOnError && g_exec) throw EscFatal{2};
        return;
    }
    // 去重 + 限条（普通执行路径同样要挡：循环里同一行报错会被重复触发）
    std::string key = std::to_string(g_errLine) + ":" + std::to_string(g_errCol) + ":" + std::string(buf);
    if (!g_errSeenKeys.get().insert(key).second) { g_errDupHidden++; return; }
    if ((int)g_errSeenKeys.size() > kErrPrintMax) { g_errOverflow++; g_errorCount++; return; }

    char head[64];
    snprintf(head, sizeof head, "line %d:%d: error: ", g_errLine, g_errCol);
    std::string out = head;
    out += buf;
    out += errLineCtxText(buf);
    // 出错时把函数调用链打出来（太深会自动省略中间层）
    std::string st = stackText();
    if (!st.empty()) out += st;
    outEmit(out, 2);

    g_errorCount++;
    if (g_stopOnError && g_exec) throw EscFatal{2};   // 停在这里，别再拿 0 往下跑
}

// 警告统一入口：带行号，但不计错误数、不进 --diagnose 的诊断列表
void pwarn(const char *fmt, ...)
{
    if (g_suppressErr) return;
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
    std::string s = "line " + std::to_string(g_errLine) + ": warning: " + std::string(buf);
    if (s.empty() || s.back() != '\n') s += "\n";
    outEmit(s, 2);   // 走 stderr：不吃 --diagnose 的 JSON，也不撕 DAP 协议流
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

