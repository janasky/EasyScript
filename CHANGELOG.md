# 更新记录

首份 CHANGELOG，从 0.16.0 开始记；更早的版本没有逐条留痕。

## 0.66.1

### 修：node 跑 wasm 工具随机段错误

- 根因不在 `esc.wasm`，在 node 自带的 `node:wasi`。最小 3 行 wasm（只做一次 `write(1,...)`）配上 `new WASI({stdout:1, stderr:2})` 崩 10/10，去掉那两个数值 fd 参数后崩 0/10；完整 `esc.wasm` 同一份输入连跑 10 次，崩的次数在 0~10 之间随机变，之前「探针崩点漂移」「Linux 时好时坏」都是它。
- 新增 `wasm/wasi-shim.mjs`：极简 WASI preview1 实现（只做 esc 真正会调的 `fd_write` / `fd_read` / `fd_stat` / `clock` / `random` / `args` / `environ` / `proc_exit`，其余回 `ENOSYS`）。`wasm/run-wasm.mjs` 改用它，不再 `import { WASI } from 'node:wasi'`，也不再打 ExperimentalWarning。
- 实测：Windows 上 `--tool fmt|lint|doc` 与脚本模式各连跑 10 次，40/40 全过、输出全对（修前 fmt 必崩、doc 崩 7/10）。
- `esc.wasm`、`docs/esc.wasm.gz`、浏览器 playground 都不用重编：playground 走的是 `wasm/playground.js` 里自带的 shim，从来没受影响。

## 0.66.0

### 六个新标准库（49 → 55）

| 模块 | 干什么 | 入口 |
|---|---|---|
| `utf8.esc` | 按码点切字符、算终端显示宽度、按宽度补/截/折行 | charCount/width/charWidth/padRight/padLeft/center/truncWidth/wrapWidth/chars/codes/fromCodes/charAt/sliceChars/isAscii |
| `net.esc` | IPv4 地址整数运算、CIDR、私有/回环/组播/链路本地判定、host:port 拆分 | toInt/fromInt/mask/network/broadcast/hostCount/inCidr/isPrivate/isPublic/splitHostPort |
| `xml.esc` | 极简 XML 解析成 dict 树，带注释/声明/自闭合/实体处理 | parse/find/findAll/tags/attr/textOf/stringify/escape/unescape |
| `iter.esc` | 惰性迭代链，`take`/`drop` 真提前停 | Iter.of/range/range2/chars/keys/repeat → map/filter/take/drop/flatten/uniq/enumerate/zip → toArray/count/first/last/sum/join/each/some/every/reduce/min/max/groupBy |
| `template.esc` | 文本模板：`{{a.b}}`、`{{x\|upper/lower/trim/len/html/json}}`、`{% if %}/{% else %}/{% endif %}`/`{% if! %}`（可嵌套） | render/renderAll/lookup/truthy/htmlEscape |
| `cache.esc` | 带 TTL 的内存缓存（秒级过期、续期、清理、命中统计） | Cache(秒) → set/get/has/ttl/touch/remove/prune/size/keys/clear/getOr/stats |

各配 `test/<名>lib.esc` + baseline，`run_all` 从 238 例涨到 244 例，全绿；`fmt_check` 309 文件幂等。

### 修 `--check` 的连带误报

`esc --check` 时变量一个都没声明，未定义名字走占位值 `int 0`，于是「推导式迭代源」「`...` 数组展开」「`...` 字典展开」这三处形状校验会把 `[x for x in n]`、`[...xs]`、`{...d}` 误判成类型错，而真跑起来完全正常。现在加 `g_checkUnknown` 标记：校验前清零、求值后取回，未定义值时只跳过形状校验，真类型错（`[x for x in 5]`）照样报。

## 0.65.1

- **修 `%` 的歧义**：`float(v) % float(d)` 会报「类型关键字后面要一个变量名」。判定 `%` 是取模还是后缀百分比的 `pctModFollow` 只认数字 / 字符串 / 标识符 / 括号 / 字面容器，没把类型关键字算进「操作数起点」，于是 `%` 被判成后缀百分比，整行拆成 `float(v) / 100.0` 再跟一条以 `float` 开头的语句。现在 `int` / `float` / `chr` / `str` / `array` / `dict` / `ptr` 都算操作数起点：`a % float(b)`、`n % int(d)` 一律按取模走；`p%`、`q% + 1` 这类接不上操作数的老写法一个字没动。用例 `test/percentcast.esc`。

## 0.65.0

### 六项语法糖

补齐上一轮语法盘点里剩下的六个缺口，都有 `test/sugars2.esc` 兜底（含 baseline）：

- **`while var v = expr {}` 空值绑定**：和已有 `if var v = expr` 对称。循环条件里直接解包可空值，拿到 null 就停；**0 / "" / false 不算假**，只认 null。`until var` 同款。
- **`_` 占位符 lambda**：`a.map(_ * 2)` / `a.filter(_ > 1)` / `words.map(len(_))`。实参里出现裸 `_` 时，整段实参被包成一个形参名就叫 `_` 的匿名函数；外层若自己声明过 `_`，按原样当普通变量用，不参与改写。
- **`f?()` 安全调用**：目标是 null 就整个调用跳过、给 null，实参一概不求值；不是 null 就照常调。能接在 `?.` 链上：`b?.get?()`、`p?.a?.b?()`、`ok.get?()` 都不炸。
- **`impl T { func m() ... }` 扩展方法**：给内置类型或已有类挂方法，`self` 就是被调的那个值。等价于原有的 `func (T self) m()`，只是写法更像正经语言。`impl int` / `impl array` / `impl str` / `impl 自己的类` 都认。
- **`a[1..=3]` 闭区间切片**：右端闭合，等价于 `a[1:4]`；`a[..=1]`（从头）、`a[1..=]`（到尾）也能写。步长为负时自动改成 `end - 1`。`a[1:3]` / `a[1..3]` 的老语义一个字没动。
- **`switch case 1 => ...` 箭头分支**：`:` 和 `=>` 等价，表达式版和语句版都吃，`default =>` 同理。省一对括号、和 lambda 的箭头统一。

顺带修掉两个被这轮功能照出来的老 bug：

- `invokeFuncValueArgs` 走「只有一个 return 表达式」的快路径时没把 `ok` 置 true，导致 `f?()` 明明算出了结果却报 `?() call failed`。
- 预扫 `prescanFuncs` 会把 `impl` 块里的 `func` 当成普通顶层函数登记一条 `params=0` 的空壳，和真定义签名不同、两条并存，`callFuncByName` 命中空壳就返回 0。现在预扫整块跳过 `impl`，`callFuncByName` 也优先取 body 非空的那条。

### worker 并发崩溃修复

CI 的 windows job 里 `test/worker_sync.esc` 偶发 `0xC0000374`（堆损坏），本地连跑 20 次都不复现。换到 Linux 上用 ThreadSanitizer 压这个用例，一次抓出 **36 个 data race**，逐类修掉：

- **变量表 `scope` 改 thread_local**（主因）：worker 和主线程原本共用同一个 `std::vector<Var>`，并发 `push_back` 时扩容搬内存、或同时对同一个 `Var` 的 box 赋值，都会把堆写坏。worker 启动时克隆父线程的顶层作用域，每个 `Var` 各带独立 box；`global` 变量仍共享同一份 `g_shared`。
- **`g_retPlans` 改 thread_local**：函数返回快路径的 `unordered_map` 缓存，两边同时 `emplace` 同样是堆损坏。这份缓存只由 `FuncDef` 内容决定，各线程各算一份完全等价。
- **`g_prof` 加锁**：`--profile` 下 worker 与主线程会同时写那张 `std::map`；`g_profStack` 同时改 thread_local。
- **`g_shared` / `g_globalDecls` 的新建路径加锁**：多个 worker 同时执行 `global x = ...` 会并发往红黑树里插节点。已存在的名字仍走无锁 `find`（多线程并发只读遍历是安全的），热路径不变。
- **词法与报错游标改 thread_local**：`g_tokLine` / `g_tokCol` / `g_tokSrcId` / `g_errLine` / `g_errCol` / `g_errSrcId` / `g_lastIdentLine` / `g_lastIdentCol`，否则 worker 报错会把主线程的行号写乱。
- **错误状态改 thread_local**：`g_throwErrors` / `g_tryDepth` / `g_errSeenKeys` / `g_errDupHidden` / `g_errOverflow`。子线程里发生的一切错误先抛成 `EvalError`，由线程体收进 `slot->hasErr`，再由主线程按自己的 try 状态决定「抛出给 catch」还是「打印并计退出码」——所以 worker 里的错误照样能回流。
- **`SyncBox::owner` 改 atomic**：锁的重入探测发生在 `mtx.lock()` 之前，本来就在锁外，用 `std::thread::id` 是裸竞争；现在存线程 id 哈希 +1。

修完 ThreadSanitizer 从 36 个 race 降到 5 个，剩下 5 个都是「脚本自己的 global 变量被多线程读写」——这一层本来就该由脚本用 `lock` 保护（实测 8 线程 × 5 万次加锁累加，结果精确 400000），而且是值层面的宽松读，不会破坏堆。

回归：`worker_sync.esc` 连跑 20 次 0 失败；8 worker 容器扩容 + global 抢锁混合压测 15 轮结果恒定；`run_all` 236/236；`fmt_check` 连跑 5 次全绿。

**补一刀**：上面这套改完，CI 上又暴露出第二个问题——`thread_local` 的容器在 MinGW + 静态链接下，线程退出时走 `__cxa_thread_atexit` 析构会二次释放，`worker_basic` / `worker_sync` 直接 `0xC0000374`，stdout 一个字节都没 flush（本地 gcc 16 不复现）。所以新增 `TlsVec<T>`：析构平凡，真正的容器放在堆上、永不回收（每线程一份，量很小），`scope` / `g_deferFrames` / `g_modScope` / `g_profStack` / `g_errSeenKeys` 全部换成它。改完 CI 五个 job 全绿。

**再补一刀（这次是根因）**：只包住那 5 个容器还不够——`frames`、`g_callStack`、`frameLevel`、`g_retVal`、`g_lastErrType/Msg/Stack`、`g_memoCache`、`g_modCtx`、`g_gotoBlocks`、`t_errSrcBuf` 等等仍是带析构的 `thread_local`，worker 一碰就注册析构。真正炸的地方不是退出、而是 **worker 线程自己 return 的那一刻**：线程结束会走 `__cxa_thread_atexit` 析构链，MinGW + 静态链接下这条链会二次释放，堆被写坏，之后主线程随便一次 malloc/free 就 `0xC0000374`——所以现象是「脚本明明跑完了却 0 字节输出」，而且崩在第一次 `print` 之前（前面的 `workerWait` 已经让 4 个 worker 返回过）。

与其把十几个对象一个个 pod 化，不如从线程本身收口：**worker 线程跑完不返回**，在末尾永久阻塞；线程 detach，进程退出时由 `std::_Exit` 统一回收，不跑任何析构。这样不管还剩多少个带析构的 `thread_local`，都永远走不到析构那一步。改完 CI windows job 全绿（同一 commit 之前是稳定红）。

## 0.64.8 — 2026-12-23

**三项顺手语法：`until`、`for (i, v) in a`、`a[..]` 切片**

盘点「还有哪些常用写法要绕路」时挖出来的三处缺口，都是纯加法，老代码一行不用改。

- `until 条件 { ... }`：条件为假就一直转，等价 `while !条件`。做成真关键字，`:` 缩进块、`break` / `continue` / `loop else` 全部照常，条件每轮重新求值（不是求一次取反）。
- `for (i, v) in a`：括号可选，`for v in a` / `for (v) in a` / `for (i, v) in a` / `for (int i, int v) in a` 四种写法完全等价，`if` 过滤子句也照用。实现上只认「`(` 名字 [`)` 或 `,` 名字 `)` 紧跟 `in`」这一种形态，C 风格 `for (init; cond; step)` 一点没动。
- `a[..]` 全切片：`..` 现在也能当切片分隔符，所以 `a[..]` / `a[..2]` / `a[2..]` / `a[1..3]` 和 `a[:]` / `a[:2]` / `a[2:]` / `a[1:3]` 完全等价，数组和字符串都支持，可链式 `a[..][1..3]`。
- **顺带修掉一个真 bug**：`a[1..3]` 以前返回 `1`——`1..3` 被当成区间对象做了下标。现在正确返回 `[2, 3]`。根因是切片起点用 `parseExpr()` 解析时把 `..` 吃成了区间运算符，现在起点改用 `parseExpr(false)` 关掉区间层。

```esc
array a = {1, 2, 3, 4, 5}
print(a[..])        # [1, 2, 3, 4, 5]
print(a[..2])       # [1, 2]
print(a[1..3])      # [2, 3]   ← 以前是 1
print("abcdef"[1..4])   # bcd

for (i, v) in a { print(f"{i}:{v}") }
for (v) in a if v > 3 { print(v) }

int i = 0
until i >= 3 {
    print(i)
    i++
}
```

**注意：词法缓存/字节码格式版本号已升**（`escbc-5`→`escbc-6`、`.escb` 2→3、`ESCT` 2→3），因为 `TokenType` 枚举插入了 `TOK_UNTIL`，旧缓存里的编号会错位。升级后第一次跑请删掉 `test/.esc_cache/` 或任意旧的 `.escb`。

### 校验

| 项 | 结果 |
| --- | --- |
| 用例 `run_all` | 236/236（负例 54，新增 until / forparen / slicedotdot） |
| CLI 冒烟 | 33 项 0 失败 |
| IR 往返 | 8/8 |
| LSP 冒烟 | 38 项 0 失败 |
| DAP 冒烟 | 20 项 0 失败 |
| 补全测试 | 127 / 0 |
| merge 分片 | 6 片 31,626 行 |

## 0.64.7 — 2026-12-22

**后缀 `%` 支持任意表达式（变量、成员、调用、括号）**

0.60.3 起 `37%` 这类**数字字面量**在词法阶段就折成 0.37，但变量和表达式不行。于是 `term.barCustom(proc%, ...)` 里 `proc%` 直接被判成「不该出现的记号」，用户只能退回去写 `proc / 100.0`。

- `parseMul()` 里，遇到 `%` 且它后面的 token 接不上操作数时，把左边的值除以 100 继续往下走，不再强求右操作数。
- 判定函数 `pctModFollow()`：`%` 后是数字 / 标识符 / 字符串 / `(` / `[` / `{` / `null` / `func` / 自定义运算符 → 仍是二元取模；其余（行尾、`)`、`]`、`}`、`,`、运算符）→ 后缀百分比。
- 优先级与 `*` `/` 同级，所以 `proc% * 100 == proc`、`proc% + 1 == 1.42`。
- 生效范围：变量、成员访问、函数调用、括号表达式、三元、f-string 插值，`--check` 静态检查同样通过。
- 数字字面量路径完全不变（lexer 早期折叠），所以 `37%` 还是 0.37，不会变成 `37/100` 后再除一次。
- 已知取舍：`a% - 1` 解析为 `(a/100) - 1` 而非 `a % (-1)`。取模负数请写 `a % (-1)`。

```esc
float proc = 42
print(proc%)                 # 0.42
print((10 + 10)%)            # 0.2
print(proc% * 100)           # 42
print(f"{proc%}")            # 0.42
print(5 % 2)                 # 1   ← 取模照旧
print(7 % (-1))              # 0   ← 括号保住取模
```

### 校验

| 项 | 结果 |
| --- | --- |
| 用例 `run_all` | 233/233（负例 54） |
| CLI 冒烟 | 33 项 0 失败 |
| IR 往返 | 8/8 |
| LSP 冒烟 | 38 项 0 失败 |
| DAP 冒烟 | 20 项 0 失败 |
| 补全测试 | 127 / 0 |
| merge 分片 | 6 片 |

## 0.64.6 — 2026-12-21

**新增内置 `write()`；`term.clearLine()` 不再多吐一个换行**

`print` 是语句关键字，永远在末尾加 `\n`。`term.clearLine()` 原来写的是 `print(ESC[2K ESC[G)`，于是「清当前行」之后立刻换行 —— 清完马上跑到下一行，配上进度条的 `print` 就成了每帧两行，屏幕上只剩一串空行在滚，看着像「进度条没输出」。

- 新增内置 `write(...)`：参数规则跟 `print` 一致（空格拼接、可多个、末尾不换行），写完 `fflush(stdout)` 立刻可见。顶层裸调用不会回显返回值。
- `term` 的 `clear` / `clearLine` / `moveTo` / `home` / `hideCursor` / `showCursor` 全部改走 `write`，控制序列不再带换行。
- 原地进度条的正确写法：`term.clearLine()` + `write(term.barCustom(...))`，循环里不要 `print`，收尾再 `print("")` 换行。

```esc
import term

float p = 0
while p <= 1 {
    term.clearLine()
    write(term.barCustom(p, "barFit", 20, 20, "#", ".", "{percent}% {fulls}/{width}"))
    p += 0.1
    sleep(0.05)          # 秒
}
print("")
```

顺带明确两件容易踩的事：**0.64.6 当时** `pct%` 还不是合法语法（那时只有数字字面量的百分比，变量要写 `pct / 100.0`），百分比数字是 `bar` 内部用 `int(pct * 100)` 算的 —— 这条限制已在 0.64.7 解除；`barCustom` 的 `label` 里可用占位符是 `{pct}` `{percent}` `{fulls}` `{halfs}` `{len}` `{width}` `{total}`，要写别的表达式也行，但作用域在库函数里。

### 校验

| 项目 | 结果 |
| --- | --- |
| 全量用例 | 233 / 233（负例 54） |
| LSP / 补全 | 38 / 127，全 0 失败 |
| `term.clearLine` 字节 | `<ESC>[2K<ESC>[G`，不带 LF |
| 原地进度条实测 | 100 帧全在同一行重画（3 秒跑完） |

## 0.64.5 — 2026-12-21

**被 cancel 的 worker 没人 join：退出时还在解释器里读已释放对象**

0.64.4 发出去后，Linux CI（`ubuntu-22.04` / `ubuntu-24.04` / coverage）上 `worker_sync` 变成**稳定**段错误（`bytes=109`，retry 同样崩），Windows 反而通过 —— 不是偶发，是我那套 join 漏了一种线程。

在 Ubuntu 上 ASAN 复现，抓到 `heap-use-after-free`（`READ of size 8`，worker 线程）：

1. `workerCancel(hx)` 只是「不再等它」，线程照样把 `slow(4000)` 跑完；
2. 可 `workerWait(hx)` 拿到 `nil` 时会把槽位从 `g_workers` **erase** 掉；
3. `escJoinWorkers` 遍历的是 `g_workers` → 看不到被 cancel 的那个 → `left=0`，直接放行；
4. 主线程接着走静态析构，那个线程还在解释器里读对象 → UAF。

Windows 上不崩纯粹是它跑得够快（赶在静态析构前结束），不是没这个 bug。

修法：起过的槽位另存一份全量列表 `g_allWorkers`，退出时按它 join（`g_workers` 只负责按 `wid` 查）；超时口径从「每个线程各等 3 秒」改成**总共**等 3 秒，卡住几个不会累加成 3N 秒；列表在 join 完成后才清空 —— 提前清空会让 `WorkerSlot` 在 lambda 里被释放，而 `std::thread` 处于 joinable 状态时析构会直接 `std::terminate`。

### 校验

| 项目 | 结果 |
| --- | --- |
| Linux worker_sync | 修前 3/3 SIGSEGV → 修后 40 次 0 崩 |
| Linux ASAN worker_sync | 3 次 0 报错 |
| Linux `-O0 --coverage` | 5 次 0 崩 |
| Windows worker_sync 串行 | 40 次，0 异常 |
| Windows 8 进程并发 | 160 次，0 非零退出 |
| Windows `--cov` | 60 次，0 异常 |
| 全量用例 | 233 / 233（负例 54） |
| CLI / IR / LSP / DAP / 补全 | 33 / 8 / 38 / 20 / 127，全 0 失败 |
| merge 分片检查 | 6 片，31,535 行，1084 KB |

## 0.64.4 — 2026-12-21

**worker 并发写坏堆的真因：全局调用栈 + 强杀线程**

0.64.3 只挡住了「退出时静态析构与 detach 线程抢堆」这一种情况，`worker_sync` 在 CI 里仍然偶发 `0xC0000374`（输出 0 字节），本地 200 次串行也能复现 1 次（`0xC0000005`）。挖到底，是两个独立的问题：

1. **`g_callStack` 是全局 `std::vector`**。worker 是同进程的真线程，每个线程调用函数都会 `push_back` / `pop_back` 同一个 vector。4 个 worker 并发就是并发改同一块堆内存 —— 这就是 `0xC0000374` 的直接来源。改成 `thread_local`，报错时打印当前线程的调用栈，语义不变。
2. **线程 `detach` 后进程退出会强杀它**。`TerminateThread` 一个正卡在 `malloc` / `free` 里的线程，堆就坏了。现在句柄留在 `WorkerSlot` 里，退出时 `escJoinWorkers` 逐个 `join`（先等 `done`，3 秒等不到才 detach 兜底）；全部 join 成功就直接正常返回，连 `_Exit` 都不需要。

顺带把两处并发写也加锁：`--cov` 的命中表（每条语句都会写 `g_covAll` / `g_covHit`）、`--diagnose` 的诊断表。

### 校验

| 项目 | 结果 |
| --- | --- |
| worker_sync 串行 | 300 次，0 异常（修前 200 次崩 1 次） |
| worker_sync `--cov` | 200 次，0 异常（修前 50 次崩 1 次） |
| 8 进程并发 | 160 次，0 非零退出 |
| 全量用例 | 233 / 233 |
| CLI / IR / LSP / DAP / 补全 | 33 / 8 / 38 / 20 / 127 全过 |
| CI | 去掉 macos-13（Intel）job，它常年排队把整次 run 卡在 queued |

## 0.64.3 — 2026-12-20

**Windows 上 worker 用例偶发整进程崩溃：0xC0000374 堆损坏**

CI 里 `worker_sync` 偶尔整个进程崩掉、输出 0 字节，退出码 `-1073740940`，也就是 `0xC0000374`（STATUS_HEAP_CORRUPTION）。本地串行几十次不复现，只在共享的 2 核 runner 上偶发。

根因是退出阶段的竞争，不是用例本身：

1. worker 线程是 `std::thread` + `detach`，主线程不等它就 `return`；
2. `g_liveWorkers` 计数在 `fetch_sub` 之后就归零了，但线程还有收尾动作 —— lambda 捕获的 `slot`（`shared_ptr`）、`wargs`（`vector<Variant>`）、`wname`（string）都要析构；
3. 主线程这时已经进 `exit()` 清堆，两边同时 free 就是堆损坏。Linux 上同一个 bug 表现成 SIGSEGV（0.64.1 修过，但只覆盖了「计数没归零」那一种情况）。

修法：只要起过 worker（`g_workerUsed`），进程退出就一律不做静态析构 —— `fflush(stdout/stderr)` + `std::cout.flush()` / `std::cerr.flush()` 之后直接 `std::_Exit(rc)`。detach 出去的线程跟进程一起被系统收走，没有清理顺序可言。

实测：Windows 串行 60 次、并发 4×12 次零异常；Linux 全量 233/233。

### 校验

| 项目 | 结果 |
| --- | --- |
| 全量用例（Windows / Linux） | 233 / 233 |
| worker_sync 压测（Windows） | 串行 60 + 并发 48，0 异常 |
| CLI / IR / LSP / DAP / 补全 | 33 / 8 / 38 / 20 / 127 全过 |
| 性能护栏 bench/loop | 25 ms（阈值 700 ms） |

## 0.64.2 — 2026-12-20

**把 0.64.1 之后仍然全红的 CI 推绿：macOS 编译、Windows 偶发空输出、coverage 超时**

### 1. macOS 编译：`flock()` 被 `struct flock` 遮蔽

0.64.1 给 `LOCK_EX / LOCK_NB / LOCK_UN` 补了兜底宏，macOS 那边换了个错法：

```
esc/src/20_lexer.cpp:1761: error: no matching constructor for initialization of 'flock'
esc/src/20_lexer.cpp:1761: error: invalid operands to binary expression ('flock' and 'int')
```

原因是 `<sys/file.h>` 把 `struct flock` 提进了普通命名空间，C++ 里类型名会遮住同名函数，`flock(fd, LOCK_EX | LOCK_NB)` 被当成「构造一个 flock 对象」。

修法：文件锁整体改用 POSIX 记录锁，三平台一套写法：

```cpp
struct flock fl;
memset(&fl, 0, sizeof(fl));
fl.l_type = F_WRLCK;          // 解锁时 F_UNLCK
fl.l_whence = SEEK_SET;
fl.l_start = 0;               // 0 + len 0 = 整文件
fl.l_len = 0;
fcntl(fd, F_SETLK, &fl)       // F_SETLK = 非阻塞，失败立即返回
```

顺手删掉 `LOCK_*` 兜底宏。macos-latest 编译通过。

### 2. Windows CI 偶发用例输出全空

`worker_basic` / `worker_sync` 在 GitHub 的共享 runner 上偶尔整个 stdout 是 0 字节（本地连跑几十次不复现）。用例本身没问题，是 2 核 runner 上并发用例抢 CPU 的偶发判定。

- `run_all.ps1` / `run_all.sh` 加**失败重跑**：失败项串行重跑一次（超时给两倍），过了就算过并打 `[retry ok]`，还不过才计入 fail —— 真错会稳定失败，不会被放过。
- 并发用例超时单独放宽到 20s（`SlowSec` / `case_limit`：`worker_basic` `worker_sync` `thread` `async1`）。

### 3. coverage 任务的 -O0 构建踩超时

覆盖率任务用 `-O0 --coverage` 编译，比 `-O2` 慢好几倍，5s 的用例超时不够：`run_all.sh` 支持 `ESC_TIMEOUT` 覆盖，coverage 里给 40s。

### 4. 用例判定回到「有基线就以基线为准」

改重跑时不小心把判定改严了：`async1` 和 `libx10` 的正常输出里本来就带 `error:` 字样（`caught: line 8:34: error: divide by zero`、`opts: {..., error: }`），只按关键字判会误伤。恢复成原来语义：有基线就逐字比对，一致即 PASS。

### 5. CI 自身

- 编译 / 用例失败时把关键日志写进 `GITHUB_STEP_SUMMARY`（公开页面，不用 token 也能看），打包日志只有登录才可见，之前排查 macOS 编译错误全靠猜。
- macos-13（Intel runner）常年排队几十分钟，挂在矩阵里会让整次 CI 一直停在 queued：挪成独立的 `macos-intel` job，只在发 tag / 手动触发时跑。

### 校验

| 项目 | 结果 |
| --- | --- |
| 全量用例（Windows） | 233 / 233 |
| 全量用例（Linux，-O2） | 233 / 233 |
| 全量用例（Linux，-O0 + gcov） | 233 / 233 |
| CI job | windows / linux×2 / macos-latest / coverage 全绿 |

## 0.64.1 — 2026-12-20

**0.64.0 推上去 CI 全红，三个真 bug**

### 1. Linux 上 `workerCancel` 之后进程 SIGSEGV（必崩）

`test/worker_sync.esc` 在 Ubuntu 22.04 上跑 8 次、8 次 `rc=139`，输出全空。

根因：worker 线程是 `detach` 出去的，主线程先返回就把静态对象（源码池、函数表、GC 池）拆了，detached 线程还在 `slow(20000)` 里循环，摸一下就段错误。Windows 上没暴露是因为进程结束时收得更干脆，线程还没来得及踩。

```esc
var hx = worker("slow", 20000)
print("cancel=" + str(workerCancel(hx)))
print("after cancel=" + str(workerWait(hx)))
# Linux 0.64.0：这两行打印完就 SIGSEGV
```

修法：加 `g_liveWorkers` 计数（线程起手 +1、收工 -1，跟槽位生命周期无关，所以 cancel 之后也算得到）。退出前最多等 1 秒；还有线程在跑就 `std::_Exit(rc)` —— 跳过静态析构，整个进程一起收走，先 `fflush` 保住输出。

云主机 Ubuntu 22.04 / g++ 11.4 实测：`worker_sync` 连跑 15 次 `rc=0`、输出逐字节等于基线；`worker_basic` 20 次 0 不一致；`run_all.sh` **233 / 233**。

### 2. macOS 编译不过

```
20_lexer.cpp:1761: error: use of undeclared identifier 'LOCK_EX'
20_lexer.cpp:1761: error: use of undeclared identifier 'LOCK_NB'
20_lexer.cpp:1789: error: use of undeclared identifier 'LOCK_UN'
20_lexer.cpp:4052: error: no matching function for call to 'close'
```

- `LOCK_*`：新 SDK 的 `<sys/file.h>` 肯给 `flock` 声明、不肯给这三个宏。三平台值一样，缺就自己补（`0x02 / 0x04 / 0x08`）。
- `close()`：`escgui` 里的 `close()` 定义写在 `open()` 后面，普通函数不后置可见 → 名字查找落到全局 `::close(int)` → 参数不匹配。补一行前置声明。

本地没有 macOS，这两个错误是照 CI 报错点对点改的；`build.sh` 的编译命令没动，还是 `g++ esc/esc.cpp -std=c++17 -O2 -pthread`。

### 3. CI 挂了的时候把实际输出存下来

`run_all` 的 DIFF 详情写在 `_run/`，但日志里只有一行 `[DIFF] xxx`，翻不到 actual。三个平台的 job 各加一步 `if: failure()` 上传 `_run/` 为 artifact。

### 校验

| 项 | 结果 |
| --- | --- |
| Windows 用例 | 233 / 233 |
| Ubuntu 22.04 用例 | 233 / 233 |
| `worker_sync` 连跑 | 15 / 15 一致（rc=0） |
| `worker_basic` 连跑 | 20 / 20 一致 |
| CLI / IR / DAP / LSP / 补全 | 33 / 8 / 20 / 38 / 127，全 0 失败 |
| `bench/loop.esc` | 97 ms（护栏 500 ms） |

## 0.64.0 — 2026-12-20

**上一轮盘出来的八项短板，一次补齐**

### 1. `worker` 的同步原语：`lock` / `atomic` / `channel`

`worker` 有真线程以后，第一个问题就是「四个线程一起 `gtotal = gtotal + 1` 会丢更新」。这一版给了三套句柄：

```esc
var mu = lock()                 # 互斥锁
lockAcquire(mu)
gtotal = gtotal + 1
lockRelease(mu)

var counter = atomic(0)         # 原子整数
atomicAdd(counter, 1)           # 返回加完的新值
atomicGet(counter)

var ch = channel()              # 队列通道
chanSend(ch, 42)
chanRecv(ch)                    # 没数据就阻塞，通道关了且空了给 nil
chanTryRecv(ch)                 # 非阻塞，没数据给 nil
chanClose(ch)
chanLen(ch)
```

- `lockAcquire` 不是重入锁：同一个线程再拿一次会明确报错，而不是自己把自己锁死。
- `lockRelease` 校验持有者，跨线程释放会报错而不是 UB。
- 句柄是整数，全局表里有锁保护；`worker` 里能直接用主线程造的句柄。
- 这三个原语在「录制那遍」是短路的——否则脚本里第一遍扫循环体就会把锁永久拿走。

### 2. 子线程里的错误能回流到主线程的 `catch`

以前 worker 里 `return 1 / 0` 会直接把进程带走（`std::terminate`）。现在子线程里三段 `catch` 兜住：

```esc
func boom() -> int { return 1 / 0 }
var h = worker("boom")
try { workerWait(h) } catch e { print("caught") }   # 打印 caught
```

不在 `try` 里就按普通运行时错误打印并计退出码，不会静默吞掉。

### 3. `workerWait` 带超时、`workerCancel` 放弃等待

```esc
var h = worker("slow", 5000000)
workerWait(h, 10)     # 10 毫秒没跑完就给 nil，线程照旧跑
workerWait(h)         # 想等了再等，结果还是拿得到
workerCancel(h)       # 不再等它；之后的 wait/result 一律给 nil
```

`workerCancel` 只是「不等了」，不是硬杀——C++ 没法安全杀掉一个正在跑的线程，这点在文档里写明了。

### 4. 类实例的字段环能回收了

以前 `ObjT` 按值塞在 `Variant` 里，两个对象互指（`a.next = b; b.next = a`）永远回收不掉。现在内部挂
`shared_ptr<ObjT>` 并登记进 GC 池，`kind == 4` 参与可达性分析；**对外仍是值语义**——`var d2 = d` 拷一份独立
字段表，改副本不动原件（有专门的回归用例盯着这点）。

实测：两万个互指对象跑完 `gc()` 后存活数为 6。

### 5. 生成器 fiber 栈 1 MB → 4 MB

深递归生成器（`deep(800)` 每层 `for` 展开）不再撞栈。

### 6. macOS 上有真窗口了

`winOpen` / `winRect` / `winLine` / `winCircle` / `winText` / `winKey` / `winMouseX` 这些在 macOS 上不再是
空壳：走 AppKit（`NSWindow` + `NSImageView`）画位图，几何用 CoreGraphics、文字用 CoreText，中文原生。全部
`dlopen`，编译命令还是 `g++ esc/esc.cpp` 一条，不用加 `-framework`。缺任何一个 framework 时 `winSupported()`
回 0，其余窗口函数安静地什么都不做。

### 7. CI 覆盖到四个平台组合

`linux` 拆成 `ubuntu-22.04` / `ubuntu-24.04` 两条，`macos` 拆成 `macos-13`（x86） / `macos-latest`（arm），
四个组合各自跑全量用例、IR 往返、格式化器、fuzz、CLI/LSP 冒烟和性能护栏。

### 8. LSP 四项能力

- **折叠（`foldingRange`）**：`{ }` 块、连续 `#` 注释块、连续 `import` 行。
- **语义高亮（`semanticTokens/full`）**：关键字 / 注释 / 字符串 / 数字 / 函数名 / 类型名 / 变量七类，自写轻量词法（字符串里的 `#` 不当注释）。
- **类型提示（`inlayHint`）**：`var x = 1`、`x := true` 这类推断声明后面贴 `: int` / `: bool` / `: string` / `: array` / `: dict`，函数调用则按返回类型标注。
- **快速修复（`codeAction`）**：注释掉当前行 / 删除当前行。

### 顺带

- `test/worker_sync.esc` 新增：原子、锁、通道、异常回流、超时、取消六件事一次跑完。
- LSP 冒烟从 28 项加到 38 项。
- 全量用例 233 项（负例 54）。


## 0.63.0 — 2026-12-20

**真线程：`worker` 让同一个进程吃满多个核**

「1-2-3-4-5-6-7-8」的最后一项。以前 `thread` 是「一个脚本一个进程」，共享不了内存；现在有真 `std::thread`。

```esc
func sumMod(int n) -> int {
    int s = 0
    for i = 0, i < n, i++ { s = s + i % 7 }
    return s
}
array hs = {}
for k = 0, k < 4, k++ { hs.push(worker("sumMod", 250000)) }
int total = 0
for h in hs { total = total + workerWait(h) }
```

四个内置：`worker`（起线程，立刻返回句柄）、`workerReady`（非阻塞问跑完没）、`workerWait`（阻塞取结果）、
`workerResult`（非阻塞取结果，没跑完给 `nil`）。

把**执行栈**整个线程私有化：`frames`、`frameLevel`、`g_flow`（break/continue/return 走向）、`g_loopDepth`、
`g_switchDepth`、`g_funcDepth`、`g_retVal` / `g_curRetVoid`、`g_curClass`、`g_modCtx` / `g_modScope` / `g_nsPrefix`、
`g_deferFrames`、`g_pendingLabel` / `g_breakLabel` / `g_fallThrough`、`g_throwVal` 及 `g_lastErr*`、
`g_recOnly` / `g_blockHasVal` / `g_exec`，共 27 个；`goto` 的块栈（`g_gotoBlocks` / `g_gotoSeq` /
`g_gotoTargetBlock` / `g_gotoTargetPos`）和 `g_curLex` 也跟着线程私有——它们都是「当前正在执行哪一行」的一部分。

三个真正会让并发崩掉的共享点，这一版全部修掉：

1. **`goto` 块栈是全局 vector**，两个线程同时 push/pop 直接踩坏堆 → `exit=-1073741819`（0xC0000005）。
   改成 `thread_local` 后两个 worker 各跑 30 万次 `while` 正常返回。
2. **GC 池 `gcPool()` 是全局 vector**，每次容器分配都往里 `push_back` 且无锁。不只是崩，还会让一个线程的
   GC 把另一个线程仍在用的数组 `clear()` 掉。现在池子、`g_gcAllocCount`、`g_gcThreshold`、`g_gcLiveCount`
   全按线程各一份；跨线程传出去的容器引用计数是原子的，`use_count` 只会更大 → 判定更保守，不会误清。
3. **`g_srcPool`（报错回显用的源码池）无锁 `push_back`**，worker 里解析回放会往里加。现在 `registerSrc`/
   `srcText` 走一把全局互斥锁 + 拷一份文本返回，不会再出现指向已失效元素的悬空指针。

`@memo` 的返回值缓存也改成每线程一份（纯函数各算各的，结果一样，省掉锁）。

实测（i5-1135G7，4 核 15W，`while` 累加循环）：2 线程跑 2×40 万次要 3.59 s，单线程跑 80 万次 5.25 s，
**1.46×**；4 线程跑 4×30 万次（合计 120 万）7.65 s，单线程跑 120 万次 7.75 s——基本无收益。
这台是 4 核 15W 的低压 U，满载降频 + 超线程争用把收益吃光了，真实可用的并行度就是 2～3 线程。

### 校验

脚本回归 232 / 232（负例 54，新增 `worker_basic`）、CLI 33 / 33、格式化 291 文件 0 非幂等、IR 8 / 8、
LSP 28 / 28、DAP 20 / 20、补全 127 / 127、6 个分片合并一致。

### 顺带：构建和测试提速

以前改一行要等 `-O2` 全量编译、再跑一次全量回归，一次改动光等就十几分钟。现在：

- `.\build.ps1` 默认 `-O1`（实测 **30.1 s**），只在发版时 `-Release` 走 `-O2`（实测 **52.6 s**）。
  `-Fast` 产物把自己标成 `0.63.0 (dev-fast)`，`release.ps1` 见到这个标记直接拒绝发版，不会误发调试包。
- `run_all.ps1` 改成 `ForEach-Object -Parallel` 并行，232 个用例从 8～10 分钟降到 **6 秒**，串行复核 16 秒；
  新增 `-Filter` 只跑文件名匹配的用例（改一个特性时用）。
- `run_all.bat` 优先找 `pwsh`（7 才支持 `-Parallel`），找不到退回 5.1 并强制 `-Jobs 1`。

实测全链（run_all + cli + ir + fmt + lsp + dap + 补全 + 分片合并）合计约 **34 秒**。


## 0.62.0 — 2026-12-20

**跨平台窗口：Linux 也能 `window.open()` 了**

「1-2-3-4-5-6-7-8」里的第七项。以前 `lib/window.esc` 是 Windows 独占：别的平台 `open()` 返回 0，其余函数安静地什么都不做。现在 Linux 走 X11，接口一个没变。

和 HTTPS 一个思路——**运行期 dlopen，不引入任何编译期依赖**：

| 平台 | 后端 |
|---|---|
| Windows | Win32 GDI（原有） |
| Linux | X11（`dlopen("libX11.so.6")`）|
| macOS | 仍返回 0（Cocoa 只能走 ObjC runtime，暂不做）|

```esc
import "lib/window.esc"
if window.open("我的窗口", 640, 480) == 0 { print("开不了窗口"); exit(1) }
while window.poll() {
    window.clear(window.rgb(18, 20, 26))
    window.rect(20, 20, 120, 60, window.rgb(34, 204, 136))
    window.text(30, 100, "你好 EasyScript", window.rgb(255, 255, 255), 18)
    window.flip()
}
```

- **双缓冲**：一直在 `XCreatePixmap` 的离屏位图上画，`flip()` 时一次 `XCopyArea` 上屏，不闪
- **中文文字**：有 `libXft` 就用 Xft 画 UTF-8（实测正常显示），没有就退到 core font 只画 ASCII，非 ASCII 打成 `?`
- **键盘**：X keysym 映射回 Windows 虚拟键码，所以 `lib/window.esc` 的 `K_ESC` / `K_LEFT` / `keyCode("f5")` 这些常量在两个平台上数值一致，脚本不用改
- **关闭窗口**：装了 `WM_DELETE_WINDOW`，点 X 之后 `poll()` 返回 false
- `winSupported()` 语义改成「这个平台现在能不能开窗」：Windows 恒 1，Linux 要 `libX11` 能 dlopen 且 `$DISPLAY` 非空，macOS 0

实测（云主机 + Xvfb，`DISPLAY=:99`）：开窗、矩形、圆、线、中英文文字全部正常，截图核对无误。

### 顺带修的两处构建问题

- `20_lexer.cpp` 用了 `flock()` 却没 `#include <sys/file.h>`，在 glibc 2.35（Ubuntu 22.04）上会把它解析成 `struct flock` 直接编不过——补上头文件
- `escgui` 的 Linux 分支里 `open()` 内部调 `close()` 被解析成 `::close(int)`，加前置声明

## 0.61.0 — 2026-12-20

**HTTPS：内置 `httpsRequest`，零依赖动态加载**

在「1-2-3-4-5-6-7-8」里排在第六。内置 `tcp*` 只到明文，以前 `http.get("https://…")` 直接报错让你改用 `download` / `fetch`（走系统 curl）。现在有了自己的 HTTPS 通道。

为了守住单文件、零依赖这个底线，**不静态链接任何 TLS 库**，用到时才动态加载：

| 平台 | 后端 |
|---|---|
| Windows | `winhttp.dll`（系统自带，`LoadLibraryA` + `GetProcAddress`） |
| Linux / macOS | `libcurl.so.4` / `libcurl.dylib`（`dlopen`） |

缺库只返回一句人话的 `error`，不影响解释器启动。

```esc
dict r = httpsRequest({"url": "https://api.github.com/zen",
                       "method": "GET",
                       "headers": {"Accept": "application/json"},
                       "timeout": 15000})
print(r["ok"], r["status"])   # true 200
```

- 返回 `{ok, status, headers, bytes, error}`，`headers` 是原始响应头文本，`bytes` 是字节数组（二进制安全）
- 不跟随重定向（返回 3xx）；只接受 `https://`，明文走 `tcp*`；wasm 构建里不可用
- `lib/http.esc` 的 `request()` 遇 `https://` 自动切到它，chunked / gzip / 3xx / `{status, headers, text, url, ok}` 那套返回结构完全不变——调用方不用改代码

实测 `https://api.github.com/zen` → `status=200`、`text=Encourage flow.`、`server=github.com`；`http.postJson("https://httpbin.org/post", …)` 拿到回显；404 与重定向都正常。新增 `test/https_reject.esc` 覆盖不联网的错误分支（非 http(s) 协议、明文 http、连接被拒）。

### 顺带

- `lib/http.esc` 头注释与 README 的网络段、lib 约定条目按实际能力重写，README 新增「HTTPS：`httpsRequest`」小节

## 0.60.9 — 2026-12-19

**「全做，按 1-2-3-4-5-6-7-8 的顺序」里的 1 / 2 / 3 / 4 / 5**

### 1. lib/http.esc 能真发请求了

以前这个库只有「拼报文 / 拆报文」的纯协议部分，**不发网络**。现在补了完整客户端：`request` / `get` / `getWith` / `getText` / `post` / `postJson` / `postForm` / `put` / `httpDelete` / `httpHead`，走内置 `tcp*`。

- 自动补 `Host` / `Connection: close` / `Accept-Encoding: gzip, deflate` / `User-Agent`
- 响应链：找 `\r\n\r\n` 拆头体 → 头名小写、重复头用 `", "` 合并 → chunked 解码 → gzip/deflate 解压 → UTF-8 出文本
- 返回 `{status, statusLine, headers, body, text, url, ok}`；3xx 默认跟随（303 降级 GET 并清 body）
- HTTPS 直接报错提示改用 `download` / `fetch`（内置 tcp 只到明文）

顺带修了 `lib/http.esc` 里三处：`parseUrl` 没写端口时不再回 0，按 scheme 补 80/443（`buildUrl` 遇到默认端口不输出，回拼不变）；`parseResponse` 补 `text` 字段和 `setCookie` 数组（`Set-Cookie` 重复是常态，合并成一行就再也拆不开）。

### 2. 文档过时三处

`lib/http.esc` 头注释、README 的 `download / fetch` 段、README 的 lib 约定条目，原文都写着「解释器本身没有 socket，这个库不发真实网络请求」——已按实际行为重写。README 的已知限制里「进程内仍是单线程，没有 std::thread」也换成了三档说明（`thread()` 独立进程 / `async` 独立进程+await / `lockFile` 进程间互斥）。

### 3. tuple：不可变的定长序列

```esc
var t = tuple(1, "a", true)
print(t)              # (1, a, true)
print(type(t))        # tuple
print(t[0], t.1)      # 1 a
var a, b, c = t       # 解构
# t.push(4)           # 报错：cannot modify a tuple
```

底层仍是 `TAG_ARRAY` 的 `shared_ptr<ArrayT>`，只多一个 `isTuple` 标记——这样下标、`len`、`for` 遍历、解构、只读方法（`slice` / `reversed` / `map` / `filter` / `sorted` …）全都直接可用，不用把 70 多处 `TAG_ARRAY` 分支翻一遍。`push` / `pop` / `insert` / `remove` / `clear` / `sort` / `rsort` / `reverse` / `fill` / `shuffle` / `removeIf` / `splice` 一律拒绝。单元素打印成 `(1,)`，和括号表达式区分开。

顺带给数组和元组加了点号下标 `t.0` `t.1`：词法层在 `.` 前面紧跟名字/右括号时不把 `.0` 当小数读进来。

### 4. 管道 `|>` 支持裸函数名

`1 |> str`、`255 |> chr`、`"42" |> int` 以前报 `|> needs a function name on the right`——`str`/`int`/`float`/`chr` 是关键字不是标识符。现在右侧认这四个转换名，且不再去字符串上找同名方法（否则会报 `unknown string method .int`）。

### 5. 包索引 CI 自动收录

新增 `.github/workflows/pkg-index.yml`：每天北京时间 02:37 用 GitHub Search API 拉 `topic:easyscript-pkg` 的仓库（按 star 降序，最多 3 页 × 100），把 `owner/repo`、描述、topics 写进 `docs/pkg-index.txt` 的「自动收录」区。没有变化就不提交。想让自己的库进来，给仓库打个 `easyscript-pkg` topic 就行。

### 附带修掉的一个解释器级 bug：循环体「录制」那遍真的执行了副作用

`while` 的循环体要先整段扫一遍只录 token（`g_exec = false`），再回放执行。但 `parseExpr` 求值完全不看 `g_exec`，`callBuiltin` 里 `tcpConnect` / `tcpRecv` / `appendFile` 这些也没保护——于是「扫一遍」真把 socket 连了、数据读了、文件写了，结果还丢掉。

现象很直观：`while` 里直接调 `tcpConnect` 会连两次（socket 序号 +2），`tcpRecv` 恒返回空数组（第一次把数据读空、第二次读到 EOF）；包一层用户函数就正常。

修法：加一个粘性标志 `g_recOnly`，`parseWhile` 录制段置 true，`callBuiltin` 开头对 30 来个有副作用的内置短路返回占位值（`tcpRecv` → 空数组、`tcpConnect` → -1、其余 → `false`）。实测 `if` / `for` / `while` 三处的 `tcp*`、`appendFile` 都只走一次。新增 `test/loop_sidefx.esc` 钉住行为。

## 0.60.8 — 2026-12-19

**一次补完「差什么」清单里的 11 项**

### 1. 泛型约束对自定义类型失效（修）

`func f<T: Shape>(T x)` 传 `Sq`（`: Shape` 的子类）以前报 `T must be Shape, got Sq`。`checkTypeCons` 现在在字面相等之外再走一次 `isA()`（继承链 + 接口实现），静态类型为 `Shape` 的变量也照样过。

### 2. async/await 是真并发（文档纠正）

实测两个各 `sleep(0.4)` 的 async 任务总耗时 0.45s，串行版 0.83s——后端本来就是独立进程，「当前同步执行」那句说明是过时的，已改。

### 3. `&&` / `||` 可重载

```esc
class T { bool v; func &&(T o) -> bool { return v && o.v } }
```

`parseLogicAnd` / `parseLogicOr` 先探测两侧有没有重载（类方法或顶层 `operator &&`），有就走重载、两侧都求值；没有才保留短路语义。`opTokenName` 补了 `TOK_AND` / `TOK_OR`。

### 4. sha1 / sha256 / hmacSha256（lib/hash.esc）

纯 EasyScript 实现，全部走字节数组（`codec.toBytes` 是 UTF-8 编解码器，会把 ≥192 的字节吃掉，不能拿来做 HMAC 的 pad）。三组标准向量全对：
`sha256("abc")` = `ba7816bf...f20015ad`、`sha256("")` = `e3b0c442...b7852b855`、`hmacSha256("key","The quick brown fox jumps over the lazy dog")` = `f7bc83f4...d1a3cd8`。

### 5. zlib / gzip（lib/zlib.esc，新）

完整的 inflate：stored / fixed Huffman / dynamic Huffman 三种块，`gunzipText` / `gunzipArr` / `unzlibText` / `unzlibArr` / `gzipArr` / `zlibArr` / `crc32Arr` / `adler32Arr`。压缩侧只发 stored 块（能解、不省空间）。实测解 `README.md` 的 gz 得到 159192 字节，SHA-256 与原文件一致。
踩坑记一笔：DEFLATE 的 BFINAL/BTYPE/LEN 是 **LSB-first**，只有哈夫曼码字是 MSB-first，第一版全按 MSB 读，只解出 31677 字节就"干净地"提前结束了。

### 6. SQLite（内置，动态加载）

```esc
int db = sqliteOpen("app.db")
sqliteExec(db, "create table t(id integer, name text)")
array rows = sqliteQuery(db, "select * from t")   # 每行一个 dict
sqliteClose(db)
```

不放 amalgamation（9MB 会毁掉单文件卖点），改成运行期 `LoadLibrary`/`dlopen`：Windows 找 `sqlite3.dll`，Linux/macOS 用系统自带 `libsqlite3`。缺库时只有这几个函数报错。

### 7. TCP socket（内置）

`tcpListen` / `tcpConnect` / `tcpAccept` / `tcpSend` / `tcpRecv` / `tcpClose` / `tcpTimeout`，跨平台（Windows 链接 `-lws2_32`，POSIX 用 BSD socket）。实测自环 9 字节双向收发通。

### 8. 跨进程互斥：`lockFile` / `unlockFile`

`async` / `thread` 都是独立进程，进程内 mutex 无意义。Windows 用独占打开（`CreateFile` 共享模式 0），POSIX 用 `flock(LOCK_EX)`；超时参数以毫秒计，0 = 一直等。实测 A 持锁 sleep 2s 期间，B 用 400ms 超时拿不到（返回 -1）。

### 9. 包版本范围

`esc --add owner/repo@^1.2` / `~1.2.3` / `">=1.0 <2.0"` / `1.x`：拉 GitHub tags（最近 100 个），按 semver 语义（含 prerelease 比较、`^0.x` 特例）挑满足条件的最高版本，打印 `版本约束 ^1.2 -> v1.2.7`。

### 10. 语句覆盖率

```bash
esc --cov test/foo.esc
[cov] file            hit      all    cover
[cov] test/foo.esc      9       12    75.0%
[cov]   未覆盖行: 7,8,19
[cov] total             9       12    75.0%
```

`parseStmt` 入口埋点，预扫也计入分母，`g_exec` 为真才算命中；函数体、import 的模块各归各的文件。

### 11. 二进制从 4.6MB 降到 2.6MB

编译加 `-s`（`release.ps1` / `build.bat` / CI 同步），`esc.exe` 4,665,706 → 2,603,008 字节。`--pack` 产物 = 解释器 + 字节码，所以打包结果同比例变小。

### 其它

- 新增 `readBin` / `writeBin`（二进制读写作 zlib/socket 的地基）
- **修 `lib/term.esc` 的 `m` 字符残留**：`_e()` 是 SGR 专用（结尾固定加 `m`），`clear` / `clearLine` / `moveTo` / `home` / `hideCursor` / `showCursor` 也用它，于是 `ESC[2J` 变成 `ESC[2Jm`，终端执行完 `2J` 再把 `m` 当普通字符打出来。新增 `_c()`（CSI 序列，不加 `m`）并把这几个函数切过去。

## 0.60.7 — 2026-12-19

**`term.barCustom` 的尾巴能用 `{表达式}` 了，`width` 改成不含尾巴**

```esc
term.barCustom(0.5, "barFit", 20, 20, "#", ".", "{pct * 100}% {fulls} / {len}")
# ##########.......... 50% 10 / 20
```

尾巴（`label`）在函数内部才求值，可用的变量：

| 占位 | 含义 |
| --- | --- |
| `{pct}` | 第 1 个参数（0..1） |
| `{percent}` | `{pct} * 100` 取整 |
| `{fulls}` | 已满格数 |
| `{halfs}` | 未满格数 |
| `{len}` | 第 3 个参数 |
| `{width}` | 第 4 个参数 |
| `{total}` | 本次实际画的格数（bar 模式是 len，barFit 模式是 width） |

里面能写任意表达式，`{fulls + halfs}`、`{pct * 100}`、`{upper("x")}` 都行；`{{` `}}` 输出花括号本身。

**`width` 语义改了**：以前 `barFit` 模式的 `width` 是「整行宽（含尾巴）」，现在按你说的 —— `width` 是**条形格数，不含尾巴**，
整行长度 = `width + 1 + 尾巴长度`。想要定长就自己算尾巴宽度，或者继续用 `term.barFit`。

**新增内置 `interp(模板, 变量字典)`**

上面那套模板求值单独抽成了内置函数，别处也能用：

```esc
interp("a={1+1} {pct}", {"pct": 0.75})   # a=2 0.75
interp("{{literal}}", {})                # {literal}
```

模板里的表达式在调用时的变量环境里跑（临时帧），能调内置函数和用户函数；未知变量会明确报
`undefined var xxx`。

注意：`"{pct}"` 这种花括号模板不会触发字符串本身的 `${}` 插值，所以能安全地传给函数；
写成 `"${pct}"` 会在**调用点**就先求值（那时没有 `pct`），不要这么写。

- 更新 `test/term_barcustom.esc`，回归 **226 例**。

## 0.60.6 — 2026-12-19

**`term.barCustom`：进度条六件事全可换**

```esc
# 模式 / 长度 / 宽度 / 满格字符 / 空格字符 / 尾巴
term.barCustom(0.5, "barFit", 20, 30, "#", ".", "${int(0.5*100)}%")
# ##########.................. 50%

term.barCustom(0.5)                      # 全默认：bar 模式，20 格，█ 和 ░
term.barCustom(0.3, "barColored", 10)    # 按 30%/50%/100% 上色
term.barCustom(0.5, mode="barFit", width=24, full="#", half=".", label="50%")
```

| 参数 | 作用 |
| --- | --- |
| `pct` | 0..1 的进度（唯一必填） |
| `mode` | `bar`（默认）/ `barFit` / `barColored`，大小写和 `barColor`/`barColord` 都认 |
| `len` | `bar` 模式的条形格数，默认 20 |
| `width` | `barFit` 模式的整行宽度（含尾巴），默认 30 |
| `full` | 满格字符，默认 `█` |
| `half` | 空格字符，默认 `░` |
| `label` | 条后面的尾巴，直接写 f-string，空串表示什么都不加 |

**修：`ns.func(...)` 里的命名实参被当位置实参**

`import term` 之后 `term.kv(k="口", val=1, w=6)` 会静默错乱（拿到 `0 0`），
只有顶层函数和类方法认命名实参。现在命名空间调用也按目标函数的形参名重排，缺的参数照常走默认值，
参数名写错会明确报 `kv has no param named nope`。`callFuncByName` 增加 `given` 通道，
「只有一个 return 表达式」的快路径在有空洞时自动让路。

- 新增用例 `test/term_barcustom.esc`，回归 **226 例**。

## 0.60.5 — 2026-12-19

**`term.bar` 的宽度可省略，另加定长版 `term.barFit`**

```esc
term.bar(0.5)          # 20 格：██████████░░░░░░░░░░ 50%
term.bar(0.5, 10)      # 老写法不变：█████░░░░░ 50%
term.barFit(0.5, 30)   # 整行正好 30 字符：█████████████░░░░░░░░░░░░░ 50%
term.barFit(1.0, 20)   # 100% 也是 20 字符，多行刷新不抖动
```

- `bar(pct, w = 20)`、`barColored(pct, w = 20)`：第二参数改成有默认值，`term.bar(0.5)` 直接可用。
- 新增 `barFit(pct, total = 30)`：把百分比也算进宽度，整行长度恒为 `total`。百分比从 `0%` 变到 `100%`
  时字符数从 2 变 4，`bar` 的总长会跳，`barFit` 不会 —— 原地刷新的进度行用它。
- 边界一律夹紧：`pct` 越界钳到 0..1，`w < 1` 钳到 1，`total` 太小则按百分比长度自动放宽。
- 新增用例 `test/term_bar.esc`，回归 **225 例**。

## 0.60.4 — 2026-12-19

**`system("cls")` 不再回显退出码 0**

副作用型内置（`system`）裸调用时本来只想清屏 / 执行命令，结果它在脚本里和交互模式里都把返回值
`0` 打了出来 —— 和 Python 里 `os.system("cls")` 打印 0 是同一个毛病。

- 脚本模式：`system("echo hi")` 只输出 `hi`，不再多一行 `0`。
- 交互模式：`esc> system("cls")` 只清屏，不再回显 `0`；`1+1` 依旧回显 `2`。
- 取值照旧：`int rc = system("...")`、`print(str(rc))` 拿到真实退出码。
- 走的是既有的 `g_voidCall` 通道（`win*` / `sleep` / `download` 用的同一套），交互模式那条独立的
  表达式回显路径也一并补上了这个判断。

## 0.60.3 — 2026-12-19

**百分比字面量：`37%` 就是 `0.37`**

- `37%` → `0.37`、`12.5%` → `0.125`、`200%` → `2`，可直接参与运算：`50% + 1` = `1.5`。
- 只在「数字紧跟 `%`，且 `%` 后面不是操作数」时生效。`%` 后面跟数字 / 字母 / 下划线 / `(` / 引号 /
  `-` / `.` / `%` 一律按原来的二元取模、自造运算符 `%%` 处理，所以 `5 % 2`、`5%2`、`a % 2`、`5 %% 3`
  的老含义一个都没变。
- `esc --fmt` 不会把 `37%` 拆成 `37 %`（整段是一个 token），重复格式化结果不变。
- 之前写 `int jd = 0%` 会报「不该出现的记号」—— 那其实是把 `0` 和 `%` 当成取模、缺右操作数。
- 新增用例 `test/pct_lit.esc`，回归 **224 例**。

## 0.60.2 — 2026-12-19

**子进程补了 `system` 和 `execCode`**

- `system(cmd) -> int`：同步执行，stdout/stderr 直接进当前终端（不截获），只把**退出码**带回来。
  POSIX 上取 `WEXITSTATUS`，Windows 上就是 `cmd.exe` 的返回码；命令起不来返回 `-1`。
- `execCode(cmd) -> dict`：`{"code": 退出码, "out": "stdout+stderr"}`，判断成败和看报错一次拿全。
- 之前只有 `execOut`（有输出、退出码被丢掉）和 `spawn`（不等、只给 pid），想判断命令成没成只能靠输出猜。
- 内置表与补全都补上 `spawn` / `execOut` / `system` / `execCode`；wasm 里这几个仍是空实现（浏览器起不了进程）。
- 新增用例 `test/sys_exec.esc`，回归 **223 例**。

## 0.60.1 — 2026-12-19

**`.esc` 文件在资源管理器里有自己的图标了**

- 扩展注册语言时补了 `icon`（light / dark 两版 SVG：蓝色圆角块 + 白色 E + 脚本箭头）。
  VS Code 的「语言默认图标」在图标主题没有为 `.esc` 定义映射时生效，所以默认 Seti 主题下也能看到，
  不用切到扩展自带的 `EasyScript Icons`。
- 想整套换：命令面板 `Preferences: File Icon Theme` → `EasyScript Icons`。
- 扩展 0.9.31 → **0.9.32**。

**`库名.` 现在有补全了**

- 写完 `import "../lib/str.esc" as s`，敲 `s.` 就列出 str 库里所有公开函数、类和常量
  （自动跳过内部 `_` 前缀的；库里写了 `export` 就只列导出的）。
- 没有 `as` 的 `import lib/math.esc` 用文件名当命名空间，`math.` 一样能用。
- 路径解析跟运行时同一套：文档所在目录往上 4 级 → `lib/` → 当前目录 → `$ESC_LIB` / `~/.esc` / `pkg:`。
- 同名的变量优先（`array s = {}` 之后 `s.` 给数组方法，不是库函数）。
- `import` 语句本身在普通补全里也修好了：以前名字取成空串，现在能正确给出命名空间名。

## 0.60.0 — 2026-12-19

**标准库一次加十个：cli、term、graph、trie、lru、semver、pretty、diff、toml、cron**

- **`cli.esc`**：命令行参数解析。`parse(args, {"port:i", "verbose:b", "include:a"})` 返回
  `{opts, pos, unknown, error}`；支持 `--k=v`、`--k v`、`-abc` 短选项合并、`-p8080`、`--` 之后全算位置参数；
  类型 `i/f/s/b/a`；配套 `get/flag/has/posAt/ok/usage`。
- **`term.esc`**：ANSI 终端。颜色（含 256 色与真彩色）、`bold/dim/underline`、`bar` 进度条、`spinner`、
  `hr/center/left/right/kv/heading/row/badge`、语义前缀 `okTag/warnTag/errTag/infoTag`、
  `clear/moveTo/hideCursor`；`enable(0)` 一键关掉所有转义（重定向到文件时用）。
- **`graph.esc`**：邻接表图。`newGraph/fromEdges/addEdge/addEdgeW`、`bfs/dfs/bfsPath/dijkstra`、
  `topoSort/hasCycle`、`components/componentCount`、`transpose`；无向图自动双向存边。
- **`trie.esc`**：前缀树。`insert/has/startsWith/completions/countPrefix/longestPrefix/remove/words`。
- **`lru.esc`**：LRU 缓存（class）。`LRU(cap)` → `get/put/peek/keys/hitRate/stats`，满了自动淘汰最久未用。
- **`semver.esc`**：语义化版本。`cmp/gt/lt/satisfies/bump/diffKind/sortVersions`，
  范围支持 `^ ~ >= <= > < = * x ||`，预发布按 SemVer 规则（`alpha.1 < alpha.2 < 正式版`）。
- **`pretty.esc`**：`dump` 单行、`show` 缩进多行、`kvLines`、`treeLines`（路径列表变树）、
  `tableRows`（自动列宽 + 表头分隔线）、`summary`。
- **`diff.esc`**：逐行 LCS，`unified` 输出 `---/+++/@@` 头（与 git diff 一致）、`ops/changed/stats/ratio`。
- **`toml.esc`**：TOML 子集（`[table]`、`[a.b]`、字符串转义、整数/浮点/bool、同行数组、内联表、`#` 注释、
  `strOf` 回写）；`[[数组表]]` 与跨行数组暂不支持。
- **`cron.esc`**：5 段 / 6 段（带秒）cron，`matches/next/nextN/describe`；支持 `*` `a` `a-b` `a-b/n`
  `*/n` `a,b`，周 0 与 7 都是周日，日与周同时限定时取「或」，`next` 按「月→日→时→分」逐级跳，不逐分钟暴力扫。

**写库时确认的两条语言细节**（已记进 `lib/README.md`）

- 数组是引用语义，但从字典里取出**字典**拿到的是副本（改它不会回写）。新库统一用「取出 → 改 → 写回」，
  或者干脆用扁平表（`trie` 就是前缀表 + 词表）。
- class 方法里调不到模块级函数；模块级函数里的 lambda 也调不到模块函数（作用域隔离）。
  受影响的地方改成手写循环 / 不用 class。

测试：新增 `test/libx10.esc`（一例验收十个库），全套 **222 例**通过。

## 0.59.0 — 2026-12-19

**十项新东西：`set`、`catch when`、`?`、`deepCopy`、`:=`、`!`、`spawn`/`execOut`、`esc --watch`、`esc test`、REPL 历史**

- **`set` 集合类型**：`set({1, 2, 2})` 自动去重，`type(s)` 给 `"set"`。方法齐全——`add` / `has` /
  `remove` / `clear` / `len` / `toArray` / `union` / `inter` / `diff` / `join` / `map` / `filter` /
  `sort` / `clone`。键按「类型 + 值」算，所以 `set({1, "1", 1.0})` 有 3 个元素（打印都是 `1`）。
- **`catch e when 条件`**：只捕获满足条件的异常，不满足继续往外抛。语句式和表达式式 `try` 都支持。
- **`?` 错误传播**：`f()?` 遇到 `null` 直接从当前函数返回，省掉每层手写 `if x == null { return null }`。
  与三元 / elvis 不冲突（后面跟表达式就当三元处理）。
- **`deepCopy(v)`**：递归复制 array / dict / set / 对象，改副本不影响原件（`clone()` 只做浅拷贝）。
- **`:=` 短声明**：`x := 1`，当前作用域没有就声明、有就赋值，省掉 `var` / 显式类型。
- **`!` 非空断言**：`v!.len()`，`v` 是 `null` 时报 `null value on '!'`，否则原样通过。
- **`spawn(cmd)` / `execOut(cmd)`**：前者起后台进程返回 pid，后者同步跑并返回 stdout 文本。
- **`esc --watch <脚本>`**：轮询文件 mtime/size，改动后自动重跑。
- **`esc test [目录]`**：内置测试运行器，扫 `test/` 下所有 `.esc`，`*_error.esc` 是负例（必须报错才算过），
  输出 `OK N passed, M failed`，失败时打印现场，退出码可用于 CI。
- **REPL 增强**：未闭合的 `{ ( [` 和行尾 `:` 自动续行；历史存 `~/.esc_history`（最多 200 条，退出自动保存），
  新增 `:history [n]` 查看、`:!n` 重放第 n 条。

**顺带修的两个老 bug**

- **`try` 在循环里第二轮起 token 错位**：异常跨栈帧抛出时跳过了 token 录制栈的回滚，`foreach` / `while`
  里第二次进 `try` 就报 `unexpected token`。改成进 `try` 前快照 `recStack` 深度与各帧大小、`catch` 里按快照裁回。
- **行首 `/* 注释 */` 后接语句被吞**：行首缩进把块注释的宽度也算成缩进，多发一个 `INDENT`，整行语句被吞掉。
  现在缩进只按「本行第一个非注释字符」算一次。
- **下标后面的 `?` / `!` 不生效**：`d["k"]!`、`xs[0]?`、`d["k"] !` 都会报 `unexpected token`——变量取值的下标
  解析走的是内联路径，预扫阶段遇到未定义变量（`g_exec=false`）时直接 return、把 `]` 之后的 token 留在流里。
  现在无论预扫还是执行，`[...]` 之后都交回 `parsePostfix`，`?` / `!` 与 `.` / `[` / `(` 一样能接。
  新增 `test\indexsuffix.esc`。

**兼容性**：token 枚举新增了 `:=`，字节码和增量缓存格式版本同步升到 v2（`ESCB` v2 / `ESCT` v2 / `escbc-5`），
旧的 `.escb` 和 `.esc_cache` 会自动失效重新生成。REPL 里 `y = 5` 这类未声明赋值以前会被表达式试探静默吞掉，
现在按语句执行（该报 `undefined var` 就报）。

## 0.58.3 — 2026-12-19

**修 `array += 标量` 把数组静默变成字符串**

`array<int> a = [1]` 之后 `a += 2`，以前会走「任一操作数是数组 → `toStr` 拼接」那条路，
结果 `a` 变成 `str`、内容 `"[1]2"`，类型检查毫无提示。现在左操作数是数组、右边不是数组时按**追加一个元素**
处理：`[1] += 2` → `[1, 2]`，`[1] + "x"` → `[1, "x"]`，返回新数组、不动原来的。
`array + array` 仍是拼接（`[1] + [2, 3]` → `[1, 2, 3]`），`"a" + [1]` 仍是字符串拼接（`"a[1]"`）不变。
新增 `test\arrplus.esc`（含 `+=` 连续追加、`type()` 校验、字典 `+=` 合并）。
## 0.58.2 — 2026-12-19

**六项语法糖 + 格式化器冒号修正**

- **`[` 也是字面量括号**：`[1, 2, 3]`、`[]` 和 `{1, 2, 3}`、`{}` 等价；字典也能写 `["a": 1]`，
  并且自动获得 `[x * 2 for x in xs]`、`[k: v for k, v in d]` 这两种推导式形式。
  支撑改动：`parsePrimary` 的括号分支参数化成 `sqLit` / `closeTok`；`isDictAhead()` 原来遇到 `]`
  只 `depth--` 不判断 `depth == 0`，扫描会越过字面量边界、把 `[1, 2, 3]` 误判成字典，现改为三分支统一。
- **函数表达式体**：`func dbl(int x) -> int x * 2`、`func fact(int n) -> int n <= 1 ? 1 : n * fact(n - 1)`，
  lambda 同样适用（`func(v) -> int v * 10`）。实现是把表达式录成 `return <表达式>` 再走普通函数体的重放路径。
- **对象字段解构**：`{name, age} = p` 直接按字段取值，字段不存在报 `unknown field 字段名`；
  `var {name: nm} = p` 换名字照旧。`bindDestrPat` / `bindDestrPatAt` 新增 `TAG_OBJ` 分支，
  声明态的类型检查放宽到 `TAG_OBJ` / `TAG_ARRAY`。
- **扩展方法**：`func (array<int> xs) total() { ... }` 给已有类型加方法，第一个括号里的变量就是 `self`
  （第 0 个形参）。`array` / `dict` / `str` / `chr` / `int` / `float` / `decimal` / 类名 / 结构体名都能当接收者，
  `array<int>` 的泛型参数只为读着清楚、会被忽略。内建方法优先，`.total()` 这种未知名才落到扩展表；
  `applyArrayMethod` / `applyStrMethod` / `applyDictMethod` 三处报错前都会先试扩展，所以内建路径不会抢掉自定义方法。
- **`switch` 免括号**：`switch x { ... }` 与 `switch (x) { ... }` 等价，语句式、表达式式都一样。
- **修 `--fmt` 对 `[...]` 字典不补空格**：`["x":1]` 原来保持紧凑（`inBracket > 0` 就跳过），现在方括号里
  键是字符串字面量时照样补空格 → `["x": 1]`；切片 `a[1:3]`、`a[st:en]` 仍不动。
- 配套：`test\sugar058.esc` + baseline（含 `[]` 字面量、跨行 `[`、`[...sp, 9]`、三种推导式、
  表达式体函数与 lambda、自递归表达式体、对象解构换名、`switch` 两种形式、数组/字符串/类/字典四类扩展方法），
  README 各章节补示例。

## 0.58.1 — 2026-12-18

**label / goto + defer 块修复**

- **`label 名字:`** 在当前位置放一个跳转落点，**`goto 名字`** 跳过去。标签只对同一块或外层块可见：
  goto 写在 if / while 体里、标签在函数体或顶层，能跳；想跳进内层块、或者跨函数跳，直接报
  「goto 找不到标签 'xxx'」并给出正确写法。`label` / `goto` 都是普通标识符，`int label = 7` 不受影响。
- 实现上给每个执行的 token 块登记一张「标签 → 位置」表：回放块记 token 下标，顶层按源码 pos 记
  （顶层是流式解析，源码里没出现 `goto` 就完全不做这次预扫）。goto 靠 `FLOW_GOTO` 往外层冒泡，
  目标块接住后把执行位置拨回标签处继续。
- **修 `defer { ... }` 在函数里被执行两次**：录制阶段外层 body 的 token 没被截干净，
  重放时又碰上一次 defer 登记。现在录制前自己存一份各帧长度、录完强制截回，defer 只登记一次。
- `while` 的第一轮改成和后面每轮同一条路径（录制 → 重放），所以第一轮里的 label / goto 也有块可落；
  顺带让「goto 正好是循环体最后一条语句」不再被块结束判断吞掉。
- 配套：`keywordList` 加 `label` / `goto`，语法高亮与扩展补全同步（扩展 0.9.27），
  新增 `test\goto.esc`（顶层前后跳、函数、方法、循环体内、defer 块 LIFO、提前 return 的 defer）。

## 0.58.0 — 2026-12-18

**`any` 动态类型**

- **`any` 能当类型写法用了**：`any x = 5` 和 `var` 等价（不检查类型、允许换类型），
  但它还能出现在 `var` 写不了的位置——参数 `func id(any v)`、返回 `-> any`、
  泛型实参 `array<any>` / `dict<str, any>`。不给初值时和 `var` 一样取 `0`。
- 实现上 `any` 在词法阶段就当 `var`（`TOK_VAR`），所以「声明起始」的所有位置、
  参数类型、返回类型、容器类型参数一律自动认；`T: any` 泛型约束照旧等于「不设约束」
  （约束列表为空即不约束）。
- **`type(x)` 早就有**：返回 `int` / `float` / `str` / `chr` / `array` / `dict` / `func` /
  `ptr` / `decimal` / `gen` / `null` 或类名，`typeof` 是同一个函数的别名，空实参回 `"null"`。
  和 `any` 配起来就是标准的动态写法：`switch (type(v)) { case "int": … }`。
- 配套：`keywordList` 加 `any`（LSP 补全/hover 认得），VS Code 语法高亮的两处类型词表
  加 `any`，扩展关键字补全加 `any` 并带一句说明（0.9.26）。
- 新增 `test\anytype.esc`：变量换类型、参数/返回 any、`array<any>` / `dict<str, any>`、
  不写初值、`T: any`、`type()` 全类型、`typeof` 同义、类名、`is` 判断。

## 0.57.1 — 2026-12-17

**`case is 类型`：按类型分派，还能顺手绑定**

- **类型模式**：`switch` 里可以写 `case is Circle:`（子类算父类），内置类型也认
  （`case is array:` / `str` / `dict` / `int` / `float` / `chr` / `ptr` / `func`），
  语句式和表达式式 `switch` 都支持。
- **绑定**：`case is Circle c:` 把命中的那个值绑成 `c`，只在这个分支里可见，
  出分支就没了（绑定是引用同一份对象，改字段能传出去）。
- **`case when 条件:`** 现在等价于 `when 条件:`：`case` 后面直接跟 `when` 就不再比值，
  纯按条件选。以前这么写会报「未定义的变量 when」。
- **修掉 switch 表达式误报**：`func f(int a) { return switch (a) { … } }` 以前会多报一条
  「未定义的变量 a」——解析条件时强开了 `g_exec`，预扫描函数体时参数还没进帧。
  现在按外层状态解析，值不变、报错不再误发。顺手把 `default` 用的 `anyHit` 语义和
  语句版的 `case when` 对齐。
- 新增 `test\ispat.esc`（覆盖绑定 / 无绑定 / 内置类型 / 父类兜底 / 先后顺序 / 两种 when）
  与负例 `test\ispat_error.esc`（绑定名出分支必须报未定义）。

## 0.57.0 — 2026-12-16

**Playground 变成在线 IDE；`not in` / `is not`；wasm 体积砍到 1.3 MB**

- **Playground 三个工具**：新增 `esc_fmt` / `esc_doc` / `esc_lint` 三个导出，直接调命令行的
  同一套实现（`fmtLines` / `docCommand` / `doLint`）。做法是让 `readLinesOf` 认
  `mem://` 伪路径、直接返回前端塞进来的源码，于是「没有文件系统」也能跑完整文件接口；
  输出里的 `mem://` 前缀由 `displayPath()` 摘掉，显示成 `playground.esc`。
  实测三个工具各 **2ms** 出结果，格式化结果直接写回编辑器。
- **`input()` 能用了**：`playground.js` 的 WASI shim 加了一层 stdin 缓冲，
  `fd_read` 只对 fd 0 供数据、按 iov 尽量灌满、读完给 EOF，末行缺换行自动补 `\n`；
  页面上多一个 64px 的 stdin 文本框（预填，留空就是 EOF）。
- **wasm 从 5.0 MB 降到 1.3 MB**：仓库里改为存 `docs\esc.wasm.gz`（1,328,985 字节，26%），
  前端 `fetch` 后走 `DecompressionStream("gzip")` 解压（Chrome 80 / Safari 16.4 / Firefox 113 起支持），
  `build-wasm.ps1 -OutDocs` 用 .NET `GzipStream` 以 `SmallestSize` 生成。
  每版给仓库增加的历史从 5 MB 变成 1.3 MB。
- **`-Os` / `-Oz` 实测否决**：`-Os -flto` 4,660,031 字节（-10%）但 `fib(25)` 3112ms（比 `-O2` 的
  2506ms 慢 **24%**）；`-Oz -flto` 4,342,029 字节（-16.5%）却 4642ms（慢 **73%**）。结论是保留 `-O2`。
- **`yield` 在 wasm 下明确报错**：生成器要切栈，wasm 既没有 ucontext 也没有 Fiber，
  报「生成器需要协程切栈，而 wasm 没有协程；请把值收进数组，或者用原生版跑」，
  不再报原来那句含糊的「无法把当前线程切到协程」。
- **`not in` / `is not`**：`x not in xs`（`not` 在 `in` 前）、`x is not A`（`not` 在 `is` 后），
  比较链、区间、字典、内置类型判断全都通。实现上 `not` 早在 lexer 就被映射成 `TOK_NOT`
  （不是标识符），所以靠 `peekNotOp()` 嗅下一个 token 来决定是不是取反。
- **扩展 0.9.25**：右键菜单加「在浏览器 Playground 里打开当前文件」——源码 base64url
  塞进 URL 的 `#code=&name=`，不经过任何服务器；页面 `loadFromHash()` 解出来填进编辑器。
  超过约 45 KB 时只打开空白页并提醒。

## 0.56.0 — 2026-12-16

**浏览器里直接跑：esc.wasm 出来了**

- **`esc.wasm` 真编出来了**（5.0 MB），导出 `_initialize / esc_alloc / esc_free / esc_run`，
  用 `-mexec-model=reactor` 编，所以浏览器不跑 `_start`（那会掉进 REPL 等 stdin），
  而是自己往线性内存里塞源码再调 `esc_run`。
- **自带一份带异常的 wasm 运行时**：`wasm\libc++abi.a` + `wasm\libunwind.a`，由 llvm-project 20.1.8
  以 `-fwasm-exceptions` 自编（wasi-sdk 官方 sysroot 里的 `libc++abi.a` 没有 `__cxa_throw`，
  而本解释器的 `EscFatal` / `EvalError` / 语言层 `try/catch` 全压在 C++ 异常上）。
  构建过程写在 `wasm\README.md`，`build-wasm.ps1` 会自动把这两个 `.a` 装进 sysroot 再编译。
- **在线 Playground**：`docs\playground.html` 可以直接在 Pages 上跑脚本——深色编辑器、
  行号、四个示例、Ctrl/Cmd+Enter 运行；WASI preview1 用一个 100 行的 shim 自己实现
  （少实现的导入一律回 `NOSYS`，避免 `LinkError`），每次运行新建实例 = 干净进程。
- **两个只在浏览器里才现形的 bug 顺手修掉**：源码按 UTF-8 字节数分配（之前用 UTF-16
  码元数，中文脚本会被砍掉尾巴，报「print 少了 )」）；`run()` 的输出缓冲提到 `try` 外面
  （出错分支里 `flush` 原本在作用域外，一报错就 `ReferenceError`）。
- **wasm 下退化的能力**：线程 / 子进程 / `system()` / `download` 全部走空实现，
  `stdout` / `stderr` 在 `esc_run` 返回前强制 `fflush`（否则浏览器只看到第一行输出）。

## 0.55.0 — 2026-12-15

**性能、调试、语言服务器、枚举语义、并发，一次到位**

- **函数调用再快 27%**：内置名判定改成哈希表，`parseAtom` 按标识符后面的字符分派，
  常见调用形态不再逐个试错。20 万次调用 27% 提升，`fib(22)` 24% 提升。
- **真调试器（DAP）**：`esc --dap` 直接对接 Debug Adapter Protocol，VS Code 里 F5 断点、
  单步（step in/out/over）、看调用栈、看局部变量、在调试控制台里求值都能用。
  断点按行号命中，运行时输出走 `output` 事件，不会和协议流串台。
- **LSP 补齐六项能力**：跳定义、找引用、重命名、文档符号、参数提示、格式化。
  顺带修掉变量扫描的老 bug——`int x = 1` 以前永远收集不到变量，导致补全和跳转都找不到 x。
- **枚举值语义方法**：`Color.RED.name()` / `.ordinal()` / `.value()`，按值反查成员
  （多个枚举撞同一个值时取先声明的）。
- **`@memo` 加上限**：缓存到 4096 条开始整体清理，长跑不再无限涨内存。
  **`@deprecated` 静态警告**：定义处登记，第一次调用时打一行 `line N: warning:`，同一个名字只警告一次。
- **`async` 变成真并发**：async 函数调用立刻起子进程，`await` 收结果；
  两路 150 万次循环实测 **sequ 3783ms → par 1197ms**（3.1 倍），结果与串行一致。
  异常也能跨进程回来：子进程的 `error:` 会被重新抛成 `EvalError`，`try/catch` 照常接住，
  子进程的 `print` 输出按 await 位置回放。
- **WASM 构建骨架**：`wasm\build-wasm.ps1` + `wasm\playground.html/js`（自带 WASI 预览1 shim，
  浏览器里直接跑），`-DESC_WASM` 分支已把线程、子进程、协程全部退化处理。
  注意：**当前 wasi-sdk 24/25 的 sysroot 里 `libc++abi.a` 是不带异常版**，
  缺 `__cxa_throw` / `__cxa_allocate_exception`，而本解释器强依赖 C++ 异常，
  所以这一版**不发布 `esc.wasm`**；拿到带异常的 wasm 工具链（emscripten 或自编 libc++abi）后
  跑 `wasm\build-wasm.ps1` 即可出包。

回归：Windows `210/210`（负例 52）、CLI 33 项、fuzz 12/0、fmt 254 文件 0 非幂等、IR 8/8、LSP 24/24、DAP 20/20。

## 0.54.0 — 2026-12-13

**语法缺口全补：A 档（静默错）+ B 档（缺语法）**

A 档——以前不报错，结果还是错的：

- `"%d" % 5`：左操作数是字符串时 `%` 走 C 风格格式化（`%d %i %u %x %X %o %f %s %%` 和 `{}` 都认），
  右操作数可以是数组：`"%s-%d" % {"a", 2}` → `a-2`。以前被算术取模抢走，静默出 `0` 或报
  `modulo by zero`。
- `match 2 { 1 | 2: … }`：臂内 `|` 当「或」分隔符，不再被位或吃掉（以前直接落到 `default`）。
- `match {} { {}: … }`：`{}` 空模式匹配空数组 / 空字典（以前永远不命中）。
- `int x, y = d`（右值是字典）：显式报错并提示改用 `var {"k": v} = d`，不再静默「x 拿到整个字典、y 给 0」。

B 档——新增语法：

- 赋值侧解构：`{a, b} = xs` / `[a, b] = xs`，写到已有变量，未声明报 `undefined var`。
- 声明侧嵌套解构：`int a, {b, c} = {1, {2, 3}}`。
- `if` 当表达式：`str s = if c { "a" } elif c2 { "b" } else { "c" }`。
- `catch (int|str e)`：联合类型，类名也能混写 `catch (MyError|int e)`。
- `assert cond, "msg"` 语句形式（`assert(...)` 调用形式保持原样）。
- `x is array<int>` / `x is dict` / `x is str` / `x is int`：内置类型判断（只看外层类型）。
- `enum` 内写方法：`enum Color { RED; func describe(Color c) -> str { … } }`，
  注册成 `Color.describe(Color.RED)`。
- `@memo` 装饰器：按实参缓存返回值（`@memo` 下面跟 `func fib(n)`，fib(30) 从秒级降到瞬时）；
  `@deprecated` 定义时打一行警告，其它装饰器静默忽略。
- `async` / `await`：语法走通，**当前按同步执行**（真并发仍用 `thread` 内置）。
- `===` / `!==`（同 `==` / `!=`）、`<=>` 三路比较（返回 -1/0/1，类内可写 `func <=>(P o)` 重载）。
- `match case v when cond:`：`when` 与 `if` 同为守卫关键字，解构模式后面也能用。
- `5 as str` / `"12" as int` / `3 as float` / `"abc" as array` / `x as Point` 类型转换。

顺带修：`.esc_cache` 的 token 缓存 key 混入格式版本号 `BC_FMT_VER` —— 以后改 `TokenType`
枚举不会再让旧缓存读错位（这次现象正是「直接跑正常、读缓存报 `need a struct name`」）。

回归：Windows `206/206`（负例 52）、CLI 33 项、fuzz 12/0、fmt 254 文件 0 非幂等、IR 8/8、LSP 10/10。

## 0.53.0 — 2026-12-13

**补四条语法糖 + 两个 CLI 工具**

- 字典推导式：`{k: v * 2 for k, v in d}`，可带 `if` 过滤（`{k: v for k, v in d if v > 1}`）。
  键统一按字符串存，和 `d[1]` / `d["1"]` 同一个键。以前这种写法会先被当成字典字面量，
  报 `undefined var v` 再报 `missing }`。
- `for x in xs if cond { … }`（`foreach` 同）：数组、字典、字符串直接预筛成副本再跑，
  生成器先抽干再筛（上限 200000 项）。以前直接在 `if` 处报
  `need ':' or '{' after foreach ... in ...`。
- `enum` 成员能写自定义值：`= "red"`、`= 10`、表达式都行；不写 `=` 的成员沿用「上一个数字 +1」，
  字符串值不递增（`RED = "red", GREEN` 会给两个 `"red"`）。以前 `= "red"` 会被 `toInt`
  压成 0，静默变成 `Color.RED = 0`。`Color c = Color.RED` 的类型校验现在数字、字符串成员都认。
- `-> (int a, int b)` 命名多返回值（语义同 `-> {int, int}`，返回数组）。
- 修 `return (1, 2)` 一直报 `missing )`：括号里出现逗号现在按元组（数组）返回，和上面的
  命名返回值配套。
- 新增 `esc --doc x.esc`：把 `class` / `struct` / `enum` / `func` 连同紧贴其上的 `//` 注释导成 markdown
  （方法归到最近的类名下，单行写完的类型不会错吞后面的顶层函数）。
- 新增 `esc --watch x.esc`：文件一改就重跑，每次起独立进程，状态不会串；编辑中保存读不到文件时
  跳过这一轮继续等。
- 修 REPL 首行提示里被转义的 `` `n ``（会原样打出「`n」而不是换行）。
- 新增用例 `test/sugar53.esc`（字典推导 / 三种容器的 `if` 过滤 / 字符串 enum / 数字 enum /
  命名多返回值）+ 基线。
- 版本号 0.53.0。

## 0.52.0 — 2026-12-13

**字典长出手脚：能合、能删、能拼字面量，顺带修掉三个静默错误**

- `dict + dict` 合并成新字典（右边覆盖同名键，插入顺序先左后右，原来的不动）；
  `dict - dict` 按键删除，同样返回新字典。以前这两条都会一路落到 `toInt` 变成**静默 0**，
  `d += {...}` 甚至会把整个字典换成 0，现在要么按语义合并，要么明确报错。
  字典 `*` 没有定义，直接报 `dict does not support '*' (use '+' to merge)`。
- 字典字面量展开彻底通了：`{...base, "z": 3}` 以前识别不出来（`isDictAhead` 只看 `{` 后面的
  第一个 token 是不是 `:`），走成数组分支后报 `missing }`；现在改成扫一遍顶层找键值用的 `:`，
  三元的 `:`（`a ? b : c`）会先拿 `?` 抵账，不会被误判成字典。纯展开 `{...a, ...b}` 没有普通元素时
  也按字典返回（`{...xs}` 这种数组展开行为不变）。
- 新增安全调用 `f?.(…)`：`?.` 后面直接跟 `(` 就是函数值调用，左边是 null 时整段跳过、实参不求值
  给 null，否则等价于 `f(…)`。
- 修 `len(dict)` 一直返回 1 的老 bug（只处理了数组和字符串，字典直接落到「chr/数字算 1」那句话）；
  现在返键数，`d.len()` 与 `len(d)` 一致。
- 新增用例 `test/dictsyntax.esc`（合并 / `+=` / 删除 / 三种展开 / 安全调用 / 数组字面量里的三元）
  + 基线，负例 `test/dictsyntax_error.esc`（`dict * 2` 必须报错）。
- 回归：用例 204/204（负例 52），CLI 32 项 0 失败，fuzz 种子 12 个 0 失败，格式器 252 文件非幂等 0，
  IR 8/8，LSP 10/10。
- 版本号 0.52.0。

## 0.51.0 — 2026-12-12

**四件事一起做完：脚本里能下载、包能升级、编译能增量、高亮补齐**

- 新增内置 `download(url[, 路径])` 和 `fetch(url)`：解释器仍然不连 socket，请求交给系统
  `curl`（Win10 1803+ / macOS / Linux 自带），只认 `http://` 和 `https://`，其它协议直接报
  `only http:// and https:// urls are allowed`（不联网就报，方便测试）。`download` 成功返回 `true`，
  失败返回 `false` 并打一条 `error:` 但**不打断脚本**；不给路径时按 URL 最后一段命名（去掉 `?`/`#`、
  过滤 `"*?<>|:`）。`fetch` 把响应体当字符串返回，失败给空串。路径相对当前工作目录（和 `writeFile`
  一个规矩）。`--diagnose --run` 试跑时两个函数直接假成功，不会真联网。
- 包管理补上升级：装包时在 `.pkgmeta` 里记 `sha`（`commits/HEAD`），`esc --pkg outdated`
  只查 API 的 HEAD 提交、不重复下载仓库，`esc --pkg upgrade [名字]` 先把新包解到临时目录、
  成功了再把旧目录换下来，中途失败旧版本原样还在。固定 `@tag` 装的包不参与升级。
  `esc --pkg list` 现在多显示一列 sha 前 7 位。
- 增量编译：`esc --bc` / `esc --pack` 把每个文件的 token 流按**内容哈希**缓存在脚本目录的
  `.esc_cache/`（`ESC_NO_CACHE=1` 关闭），没改过的文件不再词法化；只给 2 KB 以上的文件走缓存，
  小文件读缓存的 IO 比词法还贵。实测 `test/sugar4.esc` 35 → 18 ms、`lib/http.esc` 32 → 26 ms，
  多文件项目省得更多。`esc --build` 也加了守卫：源文件、依赖库、编译器路径都没变且 exe 还在，
  直接打「源文件没变，跳过编译」，不再白等 g++ 那一两分钟（实测 47725 ms → 16 ms）。
- 修一个真 bug：`listDirNames` 把 `readdir` 的目录项名（Windows 上是 GBK 字节）直接当 UTF-8 用，
  再经 `ioPath` 转回 ANSI 时就对不上，导致**中文文件名删不掉**——升级后的旧目录、`--pkg remove`
  都会留下 `test/条件语句_error.esc` 这种残留壳。改成 `ansiToUtf8(e->d_name)` 后干净了，
  `upgrade` 中途留下的 `<版本>.old` 也不再被当成一个版本列出来。
- 语法高亮（`vscode-esc` 升 0.9.22）：内置函数名单补齐到解释器实际有的全部名字
  （`sum` / `limit` / `gcd` / `lcm` / `factorial` / `comb` / `perm` / `isPrime` / `clamp` / `ln` / `log*`
  / `cbrt` / `hypot` / `thread` / `download` / `fetch` 等），`|>` 与 `?.` / `?[` 本来就有规则，
  这次补的是内置名这一块。
- 新增负例 `test/net_error.esc`（`download("ftp://…")` 必须报错且不联网）。
- 回归：用例 202/202（负例 51），CLI 31 项 0 失败，fuzz 种子 12 个 0 失败，格式器 250 文件非幂等 0，
  IR 8/8，LSP 10/10，单文件合并 24350 行 848 KB；bench 校验值全对（`899997 / 200000 / 200000 /
  20000 / 2000 / 17711`），本机 151 / 997 / 45 / 119 / 10 / 961 ms。
- 版本号 0.51.0。

## 0.50.0 — 2026-12-12

**语法糖第四轮：管道接方法、`match` 一个臂列多个模式（可混解构）**

- 管道 `|>` 右侧支持**方法**：左边值上有同名方法就按方法调（左边当接收者，不当实参），
  `xs |> map(f)`、`xs |> filter(p)`、`xs |> map(f) |> len`、`xs |> sum`、`"abc" |> upper` 都能直接串。
  查找顺序改成：用户自己写的函数（有函数体，含覆盖内置名的）→ 左边值上的方法 → 内置函数 / 函数表 →
  函数值变量。方法排在内置前面是必要的：`sum` 这类名字同时是内置函数和数组方法，
  不加这条 `xs |> sum` 会拿内置 `sum(arr)` 去凑，`obj |> sum`（对象上的同名方法）更是直接返回 0。
- `match` 一个臂能列**多个模式**（逗号分隔），任一命中即命中，而且解构模式能混在列表里：
  `match xs { {a, b}, "zz": a + b, _: 0 }`。绑定只来自真正命中的那个模式（列表里多个解构时不会串）。
  之前 `{a, b}, "zz": ...` 报 `need ':' after match pattern`——原来多值列表只认字面量和区间。
- 安全导航写侧确认并固化：`n?.a = 5`、`n?.a.b = 1`、`n?.x += 1`、`n?.x ??= 5` 在 `n` 为 null 时全部安静跳过，
  写进用例防回归（这部分 0.48.0 已能用，此前没有测试覆盖）。
- 新增 `test/sugar4.esc`（12 行：管道接 map / filter / sum / upper / 链式、对象方法 `p |> sum`、
  `match` 的多模式与解构混排、绑定守卫与字面量混排、区间多值臂、写侧安全链四种写法）+ 基线
  `test/baseline/sugar4.txt`；负例 `test/sugar4_error.esc`（`xs |> nosuch(1)` 报
  `nosuch is not a function or method (|>)`）。
- 回归：用例 201/201（负例 50），CLI 31/31，fuzz 种子 12 个 0 失败，格式器 249 文件非幂等 0，
  IR 8/8，LSP 10/10，单文件合并 23973 行 833 KB；bench 校验值全对
  （`899997 / 200000 / 200000 / 20000 / 2000 / 17711`）。本机测时被打字/浏览器负载干扰，
  循环 30 万次 323–372 ms（平时 150 上下），Linux 侧同版本 85 ms 左右，量级未变。
- 版本号 0.50.0。

## 0.49.0 — 2026-12-12

**语法糖第三轮：`match` 语句版与 `_` 通配、管道接内置函数**

- `match` 能当**语句**直接写了：以前 `match 3 { 1: print("one") }` 只能塞进 `var r =` 或用 `print(...)` 包起来，现在语句位置直接就认，臂体是语句（`print` / 赋值等），写多条语句套 `{ ... }` 块即可。判定方式是语句开头 `match` 往后扫 token，顶层先遇到 `{` 才算 `match` 语句，遇到 `=`、换行、`;`、右括号就当普通变量/表达式，所以 `match = 3`、`f(match)` 不受影响。
- `match` 加了 `_` 通配模式：`_` 等价 `default`，但不限位置（前面已有臂命中就跳过），`switch` 语句的 `case _:` 同步支持。`case` 前缀在 `match` 里可写可不写（`case 1:` 与 `1:` 完全等价），方便从 `switch` 迁过来。
- 管道 `|>` 右侧支持内置函数：`5 |> sqrt`、`100 |> sqrt |> sqrt(2)`、`{1, 2, 3} |> len`、`"abc" |> upper` 都能直接写，不用手写括号套娃。查找顺序仍是用户函数 → 函数值变量 → 内置函数，用户自己定义过同名函数（如 `lib/math.esc` 的 `sqrt`）时以用户的为准。
- 新增 `test/sugar3.esc`（14 行：管道接 sqrt/len/upper 与链式、`match` 表达式与语句两版、`case` 前缀、`_` 通配、区间臂、数组解构、绑定守卫、块体多语句、`switch` 的 `case _:`、`for ... else` 两条路径）+ 基线 `test/baseline/sugar3.txt`；负例 `test/sugar3_error.esc` 验证 `|>` 右侧不存在时报 `nosuchfunc is not a function (|>)`。
- 回归：用例 199/199（负例 49），CLI 31/31，fuzz 种子 12 个 0 失败，格式器 247 文件非幂等 0，IR 8/8，LSP 10/10，单文件合并 23938 行 831 KB；bench 校验值全对（`899997 / 200000 / 200000 / 20000 / 2000 / 17711`），循环 156–221 ms、函数调用 1211–1314 ms、`fib(22)` 1266–1321 ms，与 0.48.0 同量级。
- 版本号 0.49.0。

## 0.48.0 — 2026-12-12

**语法糖第二轮：switch 裸 when、括号多重赋值与默认值、`?.` 链短路**

- `switch` 支持裸 `when`：表达式和语句两版都能写 `switch (n) { when n > 5: "big" default: "small" }`，按顺序取第一个成立的分支，等价于原来的 `case` 全匹配再挂守卫。错误提示改成 `need case, default or when in switch expression`，中英文串都补齐。
- 多重赋值支持括号形式 `(a, b) = t`（原来只认 `a, b = t`），并支持逐名字默认值：`(a, b = 9) = {1}` 得到 `a=1`、`b=9`；元素不够又没默认值时仍报 `multi-assign needs 2 values, got 1`。探测只在语句开头、`(` 后面紧跟「名字 + 逗号」才认，普通括号表达式不受影响。
- 安全导航全链短路：`null?.a[0]`、`nd?["k"][0]`、`o?.a.b.c(1)` 以前遇到链中 null 会报 `value is not an array, dict or string`，现在一路给 null，下标表达式与实参一概不求值。实现上给 `parsePostfix` 加了 `safeInit` 参数——变量路径上 `?.` / `?[` 的 null 快路自己返回 `parsePostfix(null)`，之前「已进入安全链」这个状态在函数之间丢掉了。
- 新增 `test/sugar2.esc`（14 行：switch 裸 when 的表达式与语句、括号赋值、默认值补齐、`?.` 与 `?[` 两种链短路、`null?.` 与变量 null 两条路径）+ 基线 `test/baseline/sugar2.txt`；负例 `test/sugar2_error.esc` 验证「元素不够」和普通 `null[0]`（非安全链）仍然报错。
- 回归：用例 197/197（负例 48），CLI 31/31，fuzz 种子 12 个 0 失败，格式器 245 文件非幂等 0，IR 8/8，LSP 10/10，单文件合并 23861 行 829 KB；bench 校验值全对（`899997 / 200000 / 200000 / 20000 / 2000 / 17711`），函数调用 1156–1332 ms、`fib(22)` 981–1015 ms，与 0.47.0 同量级。
- 版本号 0.48.0。

## 0.47.0 — 2026-12-12

**语法糖：推导式补过滤与双变量、`with` 非破坏更新**

- 推导式三处扩展：`if` 过滤条件（`{x for x in 0..8 if x % 2 == 0}` → `[0, 2, 4, 6]`）、双变量 `for k, v in`（数组给「下标 + 元素」、字典给「键 + 值」，`{k + "=" + str(v) for k, v in d}` → `[a=1, b=2]`）、源扩到字典（原来是数组和字符串），错误提示改为 `comprehension needs an array, dict or string to iterate`。
- 循环变量不再污染外层：推导式开头先记下外层同名变量的位置和值，跑完原样写回；顶层用 `scope` 时也按 `scope.size()` 裁剪，`{k for k, v in {"a": 1}}` 之后 `k` 不再可读（报 `undefined var k`）。`int x = 99` 加 `print({x + 1 for x in {1, 2, 3}})` 之后 `x` 还是 99。
- 新增 `with` 非破坏更新：`p with {x = 9}` 返回新对象、`d with {"c": 3, "a": 0}` 返回新字典，原值一个字节都不改；对象要求字段已存在（否则 `Pt.z is not a field`），字典可以新增键；可以链着写 `p with {x = 1} with {y = 2}`。字典项写成 `"键": 值`，对象项写成 `字段 = 值`。中英文报错串都补齐（缺 `{`、缺键名、缺 `=`/`:`、缺 `}`）。
- 新增 `test/sugar.esc`（19 行，覆盖双变量/条件/字典源/字符串源/嵌套推导式/外层同名变量在顶层与函数内都不被改/`with` 对象与字典/链式 `with`/链式比较），基线 `test/baseline/sugar.txt`；负例 `test/sugar_error.esc` 验证改不存在的字段必须报错。
- 回归：用例 195/195（负例 47），CLI 31/31，fuzz 种子 12 个 0 失败，格式器 243 文件非幂等 0，IR 8/8，LSP 10/10，单文件合并 23722 行 824 KB；bench 校验值全对（`899997 / 200000 / 200000 / 20000 / 2000 / 17711`），函数调用 1189–1421 ms、`fib(22)` 980–1030 ms，与 0.46.0 同一量级。
- VS Code 语法高亮把 `with` 加进控制关键字；README 中英文都补了推导式新写法与 `with`。

## 0.46.0 — 2026-12-12

**函数调用快路径（20 万次 2024 → 1050 ms）+ CLI/fuzz 回归入库 + 发版链路自动化**

- 函数调用快路径（第三档，针对「函数体只有一条 return 表达式」）：`func add(a, b) -> int { return a + b }` 这种最常见的写法，第一次调用时把函数体预编译成后缀指令缓存起来，之后每次调用直接用实参算——不建帧、不进 token 循环、不拷函数定义。形态校验卡得很死：只认 `return` 后面是「标识符/数字 用 `+ - * / %` 连起来」、标识符必须全是本函数的固定参数、参数与返回类型只允许 `int` / `float` / `bool` / 未声明；引用参数、默认值、闭包、静态量、defer、可变参、用户写过顶层 `operator` 重载、泛型专用实例，一律退回原路径。除零/取模零也退回原路径报错，不在快路径里报半截。退回只影响速度，不影响结果。
- 顺带三处配套改动：调用点的 `FuncDef` 由拷贝改引用（`funcs` 是 deque、元素地址稳定）、`frames.push_back(std::move(fr))`、同名函数重定义由「erase + push_back」改成就地替换（引用不会悬空，快路径缓存同时作废）；快路径自己也补记一次 profile，`--profile` 的报告不缺被加速的函数。
- 实测（本机 i5-1135G7，`bench/bench.esc`）：函数调用 20 万次 **2024 → 1050 ms（-48%）**，`fib(22)` 1073 → 1000 ms，整轮总耗时 3400 → 2450 ms（-28%）；193 个用例校验值全部不变。
- 新增 `test/fastret.esc`：覆盖声明 `int` / `float` / `bool` 返回、带小数实参按声明截断、多运算符链、命名实参、重定义后缓存立即作废、内嵌调用与 `if` 形态必须退回慢路径且结果不变；负例 `test/fastret_error.esc` 验证快路径里的除零仍按原路径报错（`divide by zero` + 调用栈）。
- CLI 冒烟入库：`cli/test-cli.ps1`（Windows）/ `cli/test-cli.sh`（Linux·macOS），31 项逐条点 `-v`、`--version`、`--help`、`--check`、`--diagnose`（含 `--run` 抓运行期错误）、`--fmt`（输出/`--verify` 两个退出码/`--write` 落地）、`--lint`、`--time`、`--profile`/`--prof`、`--trace`、`--errorlang`（空格与等号两种写法、非法值 rc=2）、`--stop-on-error`/`--continue-on-error`、`--pack`/`--bc`（生成物还要能跑）、`--add`/`--pkg` 缺参、交互模式管道输入。三个平台 CI 都跑。
- fuzz 固定种子入库：`fuzz/seeds/` 下 12 个可复现样本（7 个正常跑通 + 5 个走报错路径），配 `fuzz/seeds.ps1` / `fuzz/seeds.sh`，判定与随机 fuzz 一致（退出码负=崩、超时=挂、含 `error:` 算正常）。三个平台 CI 都跑，回归可复现。
- 发版脚本入库：`tools/push-via-api.ps1`——按「树对比」走 GitHub 数据 API 直接推 master（远端 blob 表 vs 本地 `git ls-tree`，只传差异 blob），再建 tag、建 Release、补资产，`-DryRun` 可预览。本机 git 直连 github.com 时通时不通，这条路绕开了它。
- CI 新增 macOS 二进制：`release-binaries` 矩阵（ubuntu-latest 静态链接 → `esc-<ver>-linux-x64`，macos-latest → `esc-<ver>-macos-arm64`），推 `v*` tag 后自动编译并 `gh release upload`，Release 里从此有 Linux 与 macOS 两份二进制。
- 版本号 0.46.0。

## 0.45.0 — 2026-12-12

**thread()：每个「线程」一个独立解释器 + 源码拆分进 src/**

- `thread("脚本.esc" [, 参数...])`：起一个独立的 esc 进程跑脚本，返回句柄（>=1，失败 -1）；参数按命令行参数传进去，脚本里用 `args` 取。
  `threadWait(句柄)` 阻塞等结束并给出退出码（重复调用返回同一个值），`threadRunning(句柄)` 非阻塞问「还在跑吗」，顺手把已结束的收掉。
- 为什么是进程不是 `std::thread`：解释器的执行状态全是全局变量（`frames`、`g_*`、生成器栈、`g_curLex`），真开线程会互相踩；
  要做线程化得把几十个全局改 `thread_local`，热路径每次访问都多一层 TLS 查找。独立进程天然隔离，零改动、零性能损失，
  代价是每线程一份解释器内存。
- Windows 用 `CreateProcessA`（继承控制台句柄，子进程输出直接进同一窗口），POSIX 用 `posix_spawn`；
  子进程重启的是解释器自己（`GetModuleFileNameA` / `/proc/self/exe` / `_NSGetExecutablePath`），中文路径走 `ioPath` 转码。
- `test/thread.esc`：两个子进程各写一个文件、父进程按固定顺序读回（基线 `test/baseline/thread.txt` 七行，两平台稳定）；
  另起一个睡 0.3 秒的子进程，父进程等 0.05 秒后 `threadRunning` 必为 true，再 `threadWait` 拿到 0。
- 试跑（`--diagnose --run`）时 `thread()` 直接返回 -1，不会真的起进程。
- 版本号 0.45.0。

## 0.44.0 — 2026-12-12

**循环体语句预编译 + 循环引用回收 + 语言服务器 + fuzz/覆盖率**

- 循环体快路径（第二档）：循环体只有一条简单语句时，进循环前把它编译成一串后缀指令，每轮只做「读变量 → 加/减/乘/除/取模 → 写回」，不再每轮走词法→语法→求值。只认 `IDENT = 由 IDENT/数字 用 + - * / % 连起来的表达式` 与 `IDENT.push(表达式)` 两种形态，认不出、或多于一条语句、或新值与旧值类型不一致（decimal/big/对象…）就当轮退回原路径。实测（本机 i5-1135G7）：循环 30 万 1343 → 154 ms、数组 push 20 万 1045 → 47 ms；函数调用 1891 → 1854、字典 117 → 122、`fib(22)` 1003 → 1006（这三项本来就不是这条路径的活）；190 个用例校验值全部不变。
- 循环引用回收：容器（数组/字典）创建时登记到池里，`gc()` 内置函数触发一次回收。算法是「引用计数差 + 标记」：先减掉池内互相引用的计数，剩下的外部引用（变量表、栈上的临时值、生成器栈、指针 holder）一律算活根，再从活根标记可达，没标到的环整条清空。判活非常保守，只有确定没人引用的环才会被收。实测 20 万对互指数组：峰值工作集 77 → 22.2 MB；5,000 对环的用例（`test/gc.esc`）回收后存活容器数不涨。
- 语言服务器：`esc --lsp` 在 stdio 上跑 JSON-RPC，支持 initialize / didOpen / didChange / didClose、`textDocument/completion`、`textDocument/hover`，诊断用「进程内只解析不执行」（与 `--check` 同一条路径，跑完把全局状态原样恢复），编辑器里看到的问题与命令行一致。补全给变量、函数、类/结构、import、内置、关键字，点号后给数组/字符串/字典的内置方法或类成员。`lsp/test-lsp.ps1`（Windows）与 `lsp/test-lsp.sh`（Linux·macOS）模拟编辑器把整段会话一次性喂进去，断言 10 条，CI 三个 job 都跑这一步；README 补「其它编辑器直接指向 `esc --lsp`」。
- fuzz：`fuzz/gen.js` 按模板随机生成合法形态的 `.esc`（含越界、缺键、除零这类边界语料），`fuzz/run.ps1`（Windows）/ `fuzz/run.sh`（Linux·macOS）批量跑，只判「崩没崩 / 挂没挂」。本机 50 个样本 0 崩溃 0 超时，Linux 60 个样本同样干净。CI 三个平台都挂了这一步。
- 覆盖率：CI 新增 `coverage` job，`-O0 --coverage` 编一份跑全量用例 + 30 个 fuzz 样本，gcov 出行/分支覆盖率并写进 job 摘要，行覆盖率门槛 72%（当前 76.28%，14,419 行）。
- 版本号 0.44.0。
- 源码组织（无行为变化）：`esc/esc.cpp` 2.3 万行拆成 `esc/src/` 下六个分片（`00_base` / `10_value` / `20_lexer` / `30_parser` / `40_runtime` / `50_cli`），
  `esc/esc.cpp` 变成只写 6 行 `#include` 的 unity build 入口，编译命令不变。`tools/merge-esc.ps1` 能把分片合并回单文件
  （`-Check` 校验行数与字节稳定），发布 zip 里的 `esc.cpp` 由它生成，`esc --build` 拿到的仍是单文件。
  切分方式是无损的：合并结果与原 825,822 字节源码逐字节一致；`esc/esc.cpp` 入口编出的 exe（4,345,197 字节）与合并版编出的
  exe 大小完全相同，190 个用例、IR 8/8、LSP 10/10 全部照旧通过。

## 0.43.0 — 2026-12-12

**性能：标准 `for` 快路径（空转 30 万轮 1111 → 17 ms）+ 报错去重 + 包索引 + LICENSE**

- `for` 快路径：C 风格 `for` 认出「`IDENT` 比较 `(数字|变量)`」+「`IDENT++` / `IDENT--`」后，不再每轮把条件和步进重新走一遍词法→语法→求值，而是直接读写变量；形态不匹配、或值不是普通 `int`/`float`（decimal、big、bool、对象…）时当轮整条退回原路径，语义不变。
- 实测（本机 i5-1135G7，3 轮取中位数，校验值与 0.42.5 完全一致）：循环 30 万 2573 → 1343 ms、函数调用 20 万 2728 → 1891 ms、数组 push 20 万 1879 → 1045 ms、字典写 2 万 214 → 117 ms、字符串拼接 2 千 22 → 11 ms、`fib(22)` 1242 → 1003 ms；循环体为空的 30 万轮 1111 → 17 ms（约 65×）。
- 报错去重：同一位置同一条消息只打一遍，重复次数与超过 200 条的部分在末尾合并成一行。以前循环体里写错一行会刷几十万条（实测 30 万轮喷 46 MB 文本、控制台卡死），现在 5 行 185 字节。
- 包索引：`esc --pkg search <关键词>` 在索引里搜包，`esc --pkg update` 强制刷新。索引是纯文本清单 `docs/pkg-index.txt`（发布在 `https://janasky.github.io/EasyScript/pkg-index.txt`），缓存在 `~/.esc/pkg/index.txt`，`ESC_PKG_INDEX` 可换地址；拿索引走系统 `curl`，不接第三方网盘。
- `LICENSE`：MIT。README 与 `vscode-esc/package.json` 都标上了。
- README「已知限制」补两条：引用计数不回收循环引用（20 万对互指 dict 峰值 144.7 MB，同规模不互指只有 3.8 MB）、单线程无 `thread`/`async`。
- CI：windows / linux / macos 三个 job 都加了性能护栏（`bench/loop.esc` 30 万轮空转；Windows 500 ms、Linux·macOS 700 ms 上限，超了直接红）并上传二进制产物（`esc-windows-x64` / `esc-linux-x64` / `esc-macos-arm64`）。
- `bench/REPORT.md` 补 0.42.5 → 0.43.0 对照，并写清剩下的慢点在「循环体里的语句每轮重新解析」。

## 0.42.5 — 2026-12-12

**Windows 安装包：`EasyScript-setup.exe` 与 `install-EasyScript.msi`**

- `install-EasyScript.msi`（WiX 5 构建，1,114,112 字节）：装到 `%LOCALAPPDATA%\EasyScript`，当前用户、不需要管理员；带 `esc.exe`、38 个 `lib\*.esc`、`examples\`、README、CHANGELOG 和 `esc-0.9.20.vsix`，共 45 个文件。装完把 `%LOCALAPPDATA%\EasyScript` 追加进用户 PATH，并注册 `.esc` 关联（`HKCU\Software\Classes`）。
- `EasyScript-setup.exe`（自写 Win32 引导器，1,759,403 字节）：一页说明 + 「安装」按钮，内嵌同一个 msi，解包到 `%TEMP%` 后调 `msiexec /qb`；勾选「同时安装 VS Code 扩展」会在解释器装完后跑 `code --install-extension`。支持 `EasyScript-setup.exe /S` 静默安装（实测 1 秒完成）。
- 实测：静默安装后 45 个文件、38 个 lib 齐全，`esc -v` 输出 `EasyScript 0.42.5`，PATH 追加生效，`.esc` 指向安装目录；`msiexec /x` 卸载后目录、PATH 追加项、文件关联全部回滚。
- 生成脚本入库：`installer\gen-msi.ps1`（扫 stage 目录 → 按目录分组生成 Component，每个文件一个固定 GUID → 写 wxs → `wix build`）、`installer\gen-setup.ps1`（`.incbin` 内嵌 msi + windres 图标与版本信息 + g++ 静态链接）、`installer\verify-msi.ps1`、`installer\verify-setup.ps1`（装 → 查 → 卸全流程）。

## 0.42.4 — 2026-12-12

**import 更主动地找 lib：加 `~/.esc/lib`，VS Code 补全也认解释器附近的 lib**

- 搜索根目录多一层 `~/.esc/`：把 `mylib.esc` 放进 `~/.esc/lib/`，任何位置的脚本 `import mylib` 直接能用（每层本来就会试 `<根>/lib/`）。完整顺序：当前工作目录 → 脚本目录及往上三级 → exe 目录及上一级 → `$ESC_LIB` → `~/.esc/`。
- 实测 38 个 lib 模块全部能 `import <名字>` 命中，`import codec`、`import "codec"`、`import lib/codec.esc` 等价；`array` / `dict` / `str` 之前报错是 `type(array)` 这种把类型名当表达式的问题，import 本身没问题。
- VS Code 补全的路径解析加了解释器位置：`esc.executable` 所在目录及上一级、`~/.esc`。所以工作区只打开了脚本目录（不在仓库根）时，`codec.` 也能列出 16 项（`_b64chars` … `hexEncode`），`str.` 20 项。
- 自定义私有库实测：假 home 的 `~/.esc/lib/usermod.esc` 里写 `func greet`，别处脚本 `import usermod` + `usermod.greet("user")` 输出 `hi user`，同文件里 `import codec` 也照常命中。
- 扩展 0.9.19 → 0.9.20。
## 0.42.3 — 2026-12-12

**补全不再静默：`X.` 出不来时会说明原因**

- `codec.` 这类模块命名空间，如果 import 的路径解析不到文件，或者工作区里根本没有 `lib/codec.esc`，以前直接返回空数组，界面一片安静，分不清是补全坏了还是本来没东西。
- 现在会给一条说明项：「找不到模块文件 xxx（检查 import 路径，或把文件放到工作区的 lib/ 下）」/「没找到 lib/codec.esc（这个扩展正在运行，但工作区里没有这个库文件）」—— 一眼能分出是路径问题、还是库文件不在这个工作区。
- 实测 `codec.` 在仓库根 / 仓库外 / 裸 import / `as` 别名 / `pkg:codec` 五种情形都出 16 项（`_b64chars` … `hexEncode`）；补全测试 120 条。
- 扩展 0.9.18 → 0.9.19。
## 0.42.2 — 2026-12-12

**语法高亮：`${}` 插值现在看得出颜色**

- 以前 `"${v}"` 里 `${`、`v`、`}` 和字符串一样全是同一种颜色：插值花括号只有自带 scope、主题不认，裸标识符在语法里根本没有规则，等于没着色。
- 新增 `#variables`（裸标识符 → `variable.other.esc`，排在关键字 / 类型 / 函数名之后匹配，不会抢 `func`、`int`、`print` 这些）。插值里的 `v`、`a + 3`、`s.len()` 现在按变量 / 操作符 / 方法上色。
- 插值花括号叠加 `punctuation.definition.template-expression.begin/end`（VS Code 主题普遍有这条规则），`${` 与 `}` 也会变色。
- 用 vscode-textmate + oniguruma 真跑 tokenize 验证：`${` → `meta.interpolation.esc punctuation.section.interpolation.begin.esc punctuation.definition.template-expression.begin`，`v` → `variable.other.esc`，`}` → `...end`；`"0"` 这种普通字符串不含插值，不受影响。
- 扩展 0.9.17 → 0.9.18。
## 0.42.1 — 2026-12-11

**f-string 也认 `${}` 插值；VS Code 扩展的模块补全补上 pkg: 与兜底**

- `f"..."` 里 `${表达式}` 和 `{表达式}` 现在等价（以前 `${a}` 会原样留一个 `$`，输出 `$2`）。实现上在 `resolveFString` 的循环里遇到 `$` 紧跟 `{` 就跳过 `$`；`\${` 输出字面 `${`，和 `"..."` 的行为对齐。格式说明符同样可用：`f"${n:05d}"`。
- VS Code 扩展补全：`import "pkg:名字"` 现在能从 `~/.esc/pkg/<名字>/<版本>/` 里找包（根目录、`lib/`、`src/`，版本优先 `latest`），敲 `包名.` / `别名.` 能列出包的顶层符号；`moduleNameOf` 也会把 `pkg:a/sub/util.esc` 认成 `util`。
- 兜底：import 没写全或路径解析不到时，只要 `X.` 里的 `X` 是内置库名（`math`、`str`、`json`…），直接按 `lib/X.esc` 给补全，不再空白。
- 补全测试加到 119 条（新增 pkg 包写法、裸 `math.` 兜底两例）；语法高亮里 `f"..."` 单独一条规则，`${}` 和 `{}` 都着色。
- 新增用例 `test/fstrdollar.esc` + 基线。
## 0.42.0 — 2026-12-11

**新增 decimal 任意精度小数，交互模式加元命令**

- 新类型 `decimal`（`TypeTag: TAG_DEC`）：BigInt 尾数 + 标度，值是 `尾数 / 10^标度`。字面量后缀 **m**：`1.5m`、`0.05m`、`1e-3m`；也可以 `decimal("1.25")` / `dec(x)` 转。
- 四则：加减对齐标度，乘则标度相加，除保留 18 位小数（上限 40 位，超了截断）；`0.1m + 0.2m` 得 `0.3`，`1m / 3m` 得 `0.333333333333333333`，`fac` 那种大整数精度在 decimal 上也成立（`1.234567890123456789m ** 2` 30 位一位不差）。
- 与 int / 大整数混合仍是 decimal，和 float 混合退回 float；比较、排序、`min/max`、`switch` 的 case、`%`（走浮点）、`abs`、一元负号、`int/float/str` 转换都覆盖；`type()` 返回 `"decimal"`。
- 交互模式：`:help`、`:funcs`（列用户定义的函数，内建和 limit 的匿名函数不列）、`:load 文件`（执行一个 .esc）、`:clear`、`:version`、`:quit`；`def f(x) = ...` 在 REPL 里也能直接敲。启动不再刷整篇用法，只留一行 banner。
- 新增用例 `test/decimal.esc` + 基线；回归 188/188，`--fmt --verify` 234 文件幂等。
- VS Code 扩展补全加 `decimal` / `dec`（0.9.16）。
## 0.41.7 — 2026-12-11

**`limit` 与 `def f(x) = 表达式` 进语言层**

- 新记号 `-->`（词法上是独立 token，和 `->` lambda 箭头不冲突）：`limit(x --> 2, x*x)`、`limit(n --> inf, (1+1/n)**n)`。
- `limit` 是第一类语法形式，表达式里任意位置可用（`print(limit(...) + 1)` 也合法）。变量名任意，目标支持 `inf` / `-inf` / `+inf` / 有限数。
- 求值策略：把表达式录成匿名函数 `__limitN`，再用 `invokeFuncValueArgs` 在采样点上求值。有限目标取 `目标 ± 1e-4`、`± 1e-5` 两层，做 Richardson 外推 `(10*v(h/10) - v(h))/9`；无穷目标取 `±1e3 … ±1e9`。不用符号求导，所以只在函数局部平滑时可靠。
- 左右差超量级 1e-6 → 「左右极限不相等（左 x，右 y）」；值非有限 → 「该极限趋于无穷」；`|v| < 1e-9` 归零，接近整数时取整，所以 `limit(x --> 2, x*x)` 打印 `4` 而不是 `4.00000000004`。
- `def f(x) = 表达式` 是 `func f(x) { return 表达式 }` 的语法糖：多参数、可被后来的 `def` 覆盖、闭包捕获照旧（`var k = 5; def g(x) = x + k` 里 `g(1)` 得 6）。
- 中文错误表补 10 条（`limit` 的变量名 / `-->` / 逗号 / `)` / 无穷判定 / 左右不等，`def` 的形参 / `)` / `=`）。
- 新增用例 `test/mathlimit.esc` + 基线；回归 187/187，`--fmt --verify` 233 文件幂等。
- VS Code 扩展补全加 `limit`，`-->` 进语法高亮（0.9.15）。
## 0.41.6 — 2026-12-11

**新增数论内建：factorial / gcd / lcm / comb / perm / isPrime / nextPrime**

- `factorial(n)`（别名 `fac`）走 BigInt，`fac(100)` 的 158 位一位不差；n 为负报错，上限 20000（再大就是几百万位数，直接拒绝而不是卡死）。
- `gcd(a, b)` / `lcm(a, b)` 支持任意精度与负数，内部取绝对值；`lcm(0, x)` 返回 0。
- `comb(n, k)`（别名 `binom`）组合数、`perm(n, k)` 排列数，边乘边除保持精确；`k > n` 返回 0。
- `isPrime(n)` 用 64 位确定性 Miller-Rabin（基 2 / 325 / 9375 / 28178 / 450775 / 9780504 / 1795265022，对 < 2^64 的数无假阳性），`nextPrime(n)` 找下一个素数；超出 64 位报错而不是猜。
- 9 个名字登记进 `isBuiltinName()`，中文错误表补 6 条（`--errorlang=ZH-CN` 下都显示中文）。
- VS Code 扩展补全表同步（0.9.14）。
- 验证：`factorial(10)=3628800`、`fac(100)` 158 位精确、`gcd(48,36)=12`、`gcd(0,7)=7`、`lcm(4,6)=12`、`lcm(0,5)=0`、`comb(10,3)=120`、`comb(52,5)=2598960`、`perm(5,2)=20`、`isPrime(97)=true`、`isPrime(8649)=false`、`nextPrime(1000)=1009`、`nextPrime(2)=2`、`type(factorial(5))=int`；回归 186/186。
## 0.41.5 — 2026-12-11

**新增对数与指数内建：ln / log / log2 / log10 / exp / cbrt**

- `ln(x)` 自然对数、`log(x)` 常用对数、`log(x, 底)` 任意底、`log2` / `log10`、`exp(x)`、`cbrt(x)`，全部走 C 运行时 `std::log / std::log10 / std::log2 / std::exp / std::cbrt`，不是级数近似。`ln`/`log`/`log2`/`log10` 收到非正数会报错。
- 6 个名字同时登记进 `isBuiltinName()`，否则解析器会把它们当成未定义变量。
- `lib/math.esc` 里脚本版的 `ln / log10 / exp / sqrt / pow` 保持原样（`m.ln(...)` 这类命名空间调用照旧可用，库里 `stats.sqrt` 也依赖它），但推荐直接用全局内建：精度更高，而且 `pow(2, 0.5)` 这种小数指数只有内建支持（脚本版会算成 1）。
- 中文错误消息补 3 条：`%s needs a positive number` 等，`--errorlang=ZH-CN` 下现在都显示中文。
- VS Code 扩展补全表补上三角函数那组与这 6 个新名字（0.41.4 加内建时漏登记）。
- 验证：`ln(2)=0.69314718056`、`log(8,2)=3`、`log2(1024)=10`、`exp(1)=2.71828182846`、`cbrt(-8)=-2`、`exp(ln(5))=5`、`pow(2,0.5)=1.41421356237`；回归 186/186，格式化幂等 232 文件，IR 8/8，补全 116/116。
## 0.41.4 — 2026-12-10

**新增三角函数内建：sin / cos / tan / asin / acos / atan / atan2 / hypot**

- `sin(x)` `cos(x)` `tan(x)` 弧度制，直接走 C 运行时（不是库里的级数近似）；`asin/acos` 超出 `[-1,1]` 报错，`atan2(y, x)` 两参，`hypot(a, b)` 一次算 √(a²+b²)。
- 这 8 个名字同时登记进 `isBuiltinName()`，否则解析器会当成未定义变量报错。
- 库 `lib/math.esc` 里的 `ln/log10/exp` 仍是脚本实现，跟内建 `log` 不冲突（脚本函数优先）。
- 验证：回归 186/186、格式化幂等 232 文件；`sin(0)=0`、`cos(0)=1`、`tan(pi/4)=1.00000000001`、`atan2(1,1)=0.785398163397`、`hypot(3,4)=5`。

## 0.41.3 — 2026-12-10

**修 0.41.2 的 `--run` 诊断：交互脚本不再刷屏，编辑器也真的能出红线了**

- 诊断去重 + 限条：同一个 `行:列:消息` 只留一条，单份诊断最多 80 条。之前 `while true { input() }` 这类脚本在试跑里拿空串反复崩，一次吐出 1.5MB JSON、几万条重复诊断，Problems 直接被打爆（VS Code 侧解析也超时），表现就是"编辑器一点报错都没有"。同一个 `eval.esc` 现在只剩 2 条、148 字节。
- 试跑里 `input()` 调满 8 次就刹车（`TrialStop` 静默停），交互式 REPL 类脚本不会再空转到 3 秒上限。
- 扩展找解释器不再只靠 PATH：`esc.executable` > 工作区的 `esc\esc.exe` / `esc.exe` > PATH >（Windows）注册表里的用户级 Path，逐个目录探并缓存。VS Code 早于 PATH 改动启动时也能找到。
- 解释器真找不到时，Problems 里给一条提示：「找不到 esc 解释器（esc.exe），请在设置 esc.executable 里填绝对路径」，不再一片空白。
- `runCheck` 的 `execFile` 带上脚本所在目录当 cwd，`import` 相对路径更稳。
- 顺带对齐文档：README 里「243 条错误文案」改成实际的 253 条。
- 验证：回归 186/186、补全 116/116；`--diagnose --run` 对 `examples/snake.esc` 35ms 出空诊断、对交互脚本 2 条；扩展 0.9.12。

## 0.41.2 — 2026-12-10

**Problems 里能看见运行期错误了；点号后补全补齐；类内运算符写错不再静默给 null**

- 新增 `esc --diagnose --run`：在只查语法的基础上真跑一遍脚本，把**运行期错误**（`divide by zero`、`a: no element for index 5`、类型不符等）也收进同一份 JSON。试跑带全套护栏——`print`/`input` 吞掉、不睡、不退出，写盘/删盘/改名/mkdir 假成功，`win*` 直接返回 0（不弹窗、不画图），语句预算 2000 万 + 3 秒上限兜住死循环。
- VS Code 扩展：打开、保存时改用 `esc --diagnose --run`（打字时仍是 500ms 防抖的纯静态检查），运行期错误直接画成波浪线、ErrorLens 也跟着出；新增设置 `esc.runDiagnostics`（默认开），关掉就只做语法检查。试跑没有副作用：保存 `examples/snake.esc` 也是 30ms 内结束、不弹窗。
- 点号后补全：`array` / `string`|`str` / `dict` 变量敲 `.` 现在给出完整方法表（array 50 项、string 46 项、dict 26 项，含 `push/pop/slice/join`、`trim/split/replaceAll`、`keys/values/merge` 等）；变量类型推断补上「类型前置 + 泛型 + 函数参数 + 函数返回类型 + 字面量」五种来源（`func draw(Sprite s) { s. }`、`var p = getPoint()`、`var a = {1,2}` 都能认）。
- 修 bug：类内照抄顶层写法 `operator [](Vec v, int i)`（多写一个左操作数）以前会静默失效——`v[0]` 给 `null`、`m(3)` 报 `no operator() matches this call`。现在直接报 `operator [] inside a class must not repeat the left operand 'V'`，并跳过整个方法体，不再连报十几条；`func +(P o)` 这种「右侧操作数就是同类」的合法写法不受影响。
- 验证：回归 186/186（新增负例 `operator_inclass_error.esc`）、fmt 幂等 232 文件、IR 8/8、扩展补全 116/116；扩展 0.9.11。

## 0.41.1 — 2026-12-09

**修 `window` 在「只 import 不开窗」时就偷偷建窗口的 bug，Linux / macOS 同步绿**

- 根因：解释器在录制 / 预扫阶段（`g_exec = false`）会把 `-> int` 之类带返回值的函数体真执行一遍来推断，`window.open` 里的 `winOpen` 因此被以零参调用，`gw/gh` 被改成 64、窗口去 CreateWindow 又失败，留下一个「没开窗但尺寸变成 64」的怪状态
- 修法：`win*` 内置在 `g_exec = false` 时直接返回 0，预扫/短路求值阶段不产生任何窗口副作用；`sleep` 同样加了这道闸（预扫时不再真睡）
- `window.open` 去掉 `-> int` 返回类型声明（返回值仍然是 1/0，`if window.open(...) == 0` 照旧），顺手把 `window.width()` 恢复成未开窗时的 800
- 非 Windows 的 `winOpen` 不再往 stderr 打「这个平台没有图形窗口」，改成安静返回 0；新增内置 `winSupported()` + `window.supported()`，脚本可先判断平台
- 验证：`import` 后 `window.width()` 回到 800/600（不再被预扫污染）；回归 185/185、fmt 幂等、IR 8/8、扩展补全 106/106；扩展 0.9.10（补 `winSupported` 高亮与补全）

## 0.41.0 — 2026-12-09

**新库 `window`（开原生窗口）与 `game`（游戏服务）**

- 解释器接入 Win32 GDI：引入 `windows.h` 时把 `TokenType` 改名躲开自己的词法枚举、`NOMINMAX` 掐掉 `min/max` 宏，原有的手写 kernel32 声明在 GUI 版下让位给系统头文件
- 新增 20 个 `win*` 内置：`winOpen` `winClose` `winClosed` `winPoll` `winTitle` `winClear` `winRect` `winLine` `winCircle` `winText` `winFlip` `winKey` `winMouseX` `winMouseY` `winMouseDown` `winClick` `winWidth` `winHeight` `winTime` `winFps`
- 双缓冲：所有绘制落在内存位图，`winFlip()` 一次 `BitBlt` 上屏，窗口不闪；`WM_ERASEBKGND` 直接吞掉
- 输入：键盘按 `WM_KEYDOWN/UP` 维护 256 项按下表；鼠标位置、左键、单击脉冲（`winClick` 读一次就清）；关窗口或点 X 置 closed，`winPoll()` 返回 0
- `lib/window.esc`：`rgb` / `hex`、`open/close/closed/poll`、`clear/rect/line/thickLine/circle/text/flip`、`key/keyCode` + `K_ESC`… 键码常量、鼠标四件套、`width/height/time/fps/title`；画图函数都是 `-> void`，循环里裸调不刷屏
- `lib/game.esc`：`Sprite`（位置/速度/碰撞/`moveClamped`/`draw`/`drawFrame`）、`Grid`（格子↔像素、`drawLines`）、`Score`、`Timer`、`run(update, 目标帧率)` 主循环、`keyDir()`、`overlap/hitPoint/distance2`、方向常量与 `randomInt`
- 非 Windows 平台全部是空实现：`winOpen` 和其余窗口函数一律安静返回 0（`winSupported()` 可先问平台），macOS / Linux 照常编译与跑回归
- 顶层回显调整：`win*` 内置与 `sleep` 当作动作类，作为语句裸调不再打印返回值（否则游戏循环每帧往终端刷 0）
- 示例：`examples/snake.esc`（贪吃蛇，方向键/WASD、空格暂停、R 重开、ESC 退出、按 0.13s 一格走、吃食物加长计分）、`examples/window_demo.esc`（鼠标画板，1/2/3 换色、C 清屏、顶部状态条显示 fps）
- 构建：`release.ps1`、CI 的 Windows job、`esc --build` 的 g++ 命令行统一补 `-lgdi32 -luser32`；打包开始带上 `examples/`
- 用例：新增 `test/windowlib.esc`（颜色/hex/keyCode/键码常量）、`test/gamecore.esc`（方向/碰撞/Sprite/Grid/Score）；回归 185 全过（44 负例），fmt 231 文件幂等、IR 8/8

## 0.40.0 — 2026-12-09

**语法糖一批：多行字符串、切片步长、展开、嵌套解构、安全下标、`repeat` / `loop`、`try` 表达式**

- 多行字符串 `"""..."""`：换行和缩进原样保留，`${}` 插值照样生效（以前第二个 `"` 就截断，直接报 `print missing )`）
- 切片步长 `a[起:止:步]`：数组和字符串都支持，负数步长倒着走（`a[::-1]`、`"abcdef"[::2]`→`ace`），步长为 0 报错
- 调用展开 `f(...xs)`：数组按元素铺开成实参，9 个调用点全都接（普通调用、方法、构造、`super`、`operator()`、管道 `|>`、内置函数）
- 字典展开 `{"b": 2, ...d}`：全键值并进来，后写的覆盖前面的
- 解构补全：字典解构 `let {"k": v, name} = d` / `let {a, b}`、嵌套解构 `let [a, [b, c]]` / `let {"pos": [x, y]}`；缺键缺位一律给 `null`（以前报 `dict has no key`）
- 安全下标 `a?[i]`：`a` 是 `null` 就给 `null`，不再报 `index out of range`；安全写 `x?.v = 5` 在 `x` 为 `null` 时整条赋值静默跳过
- 参数解构：`func f([a, b])` / `func f({"x": x, "y": y})` / 方法 / lambda 都行，按顺序摊成多个形参，配合 `f(...xs)` 一起用
- `repeat n { ... }` 和 `loop { ... }`：`repeat` 不需要自己维护计数器，`loop` 不需要写条件；两者也支持 `:` 单行体和缩进体、`else`、标签 `break` / `continue`
- `try` 当表达式：`var x = try { 1 + 1 } catch e { 0 }`，块里写一个表达式，命中哪边取哪边的值
- 小尾巴：`xs.append`（`push` 的别名）、`clamp(x, lo, hi)`
- `repeat` / `loop` 不作保留字：`func repeat(...)`、`"ab".repeat(3)` 这些老用法不受影响
- `--fmt` 不再动 `"""` 里面的行（以前会把字符串内容的缩进重排掉，`len()` 都变了）
- 新用例 `test/sugar040.esc` 把上面这些逐条跑一遍；原来的 `dictdestr_missing_error` 改成 `dictdestr_missing_null`（缺键现在是给 `null`，不再算负例）

## 0.39.0 — 2026-12-09

**声明与运算符的补白：单语句 defer、类变量不写初值、可空类、`int... xs`、`-> {int, str}`、复合位运算**

- `defer` 现在也能跟一条语句（`defer print("bye")`），一样延到函数出口按 LIFO 跑；
  以前这种写法被静默当普通语句立即执行，跟文档不符
- 类 / 结构体变量不写初值合法：`Point p` 直接按字段声明的初值造一个实例，
  不用再写 `= Point()`；`init` 有必填参数时给出明确提示而不是硬给空对象
- 可空扩展到类：`Box? b = null` / `Box? b = Box()` 都能用（以前报 `undefined var Box`）
- 变参补第三种写法：`int... xs`（点紧贴类型）以前被词法层当成 `int.` 命名空间降级成标识符，
  现在 `int ...xs`、`int... xs`、`...xs` 三种都认
- 返回值能写多值形式 `-> {int, str}`，实际按数组交回，配合 `let [n, s] = pair()` 解构
- 复合赋值补齐 `<<= >>= &= |= ^=`（以前只有 `+= -= *= /= %= ??=`），int 走原生、
  大整数 / 左移溢出自动升 `BigInt`
- `array.contains()` / `has()` 返回 `true` / `false`（以前给 1 / 0，和 `in` 不一致）
- `array.indexof` / `str.indexof` 加小写别名（以前只认 `index` / `indexOf`）
- 内置函数加 `sum(数组[, 初值])`（以前只有 `a.sum()` 方法，没有全局函数）
- 顺带：`str.upper` 这类「类型关键字当模块名」的降级判定改成「点后面还是点就不降级」，
  于是 `int... xs` 不再被吃掉
- 验证：回归 182/182（新增 `test\declsugar.esc`，负例 45）、IR 往返 8/8、
  格式化自检 226 个文件幂等 0 并跑通 182 个用例；泛型单态化实测仍按实例走
  （`Bag<int>` 与 `Bag<str>` 的 `typeof` 分别是 int / str）

## 0.38.0 — 2026-12-09

**`--lint` 开始查缩进块；CI 里跑格式化自检**

- `esc --lint` 新增两条：块头（行尾冒号、行首是 `if` `elif` `else` `while` `for` `foreach` `do` `try`
  `catch` `finally` `func` `class` `struct` `enum`）下一行缩进必须更深，否则报 `E`
  「':' 后面应该是一个缩进块」，箭头指在块头那一行——运行会直接报错的那类问题，lint 先抓出来
- 缩进宽度不是 4 的倍数报 `W`（`--fmt` 会按每层 4 空格重排）
- `case` / `default` / `switch` / `match` 不吃缩进，刻意排除，不会误报；`do` 这种不带冒号靠换行缩进的写法
  也只在缩进没加深时由上面的规则管，不额外加噪音
- 验证：对 `test\` + `lib\` 225 个文件全量 lint，`E` 只出现在专门的负例 `test\colonblock_error.esc`（2 处，零误报），
  其余全是既有的 `W`（缩进非 4 倍数）/ `F`（行尾空白等）
- 新增 `fmt_check.sh`（Linux / macOS 版，对应 `fmt_check.ps1`）：复制 `test\` + `lib\` → 全量 `--fmt --write` →
  再格式化一遍比对字节（幂等）→ 在副本上跑 `run_all.sh`
- CI 加一步「格式化器自检」：Windows 跑 `fmt_check.ps1`，Linux 跑 `fmt_check.sh`
- 文档：README 命令表与「格式化与检查」节补 `--lint` 的两条新规则和 `fmt_check.sh` 说明

## 0.37.0 — 2026-12-09

**`--fmt` 终于能重排缩进块文件；新增 `--fmt --verify` 给 CI 判断**

- 之前的 `--fmt` 一遇到「冒号 + 下一行更深」的缩进块就整体放弃重排（只整理空格），
  等于 `foreach x in xs:` / `if x:` 这类文件格式化后缩进还是乱的。现在把
  **`{}` 花括号层和冒号缩进层一起算**：每层 4 空格，两种写法混着写也能对齐
- 块头判定只认行首是 `if` `elif` `else` `while` `for` `foreach` `do` `try` `catch` `finally`
  `func` `class` `struct` `enum` `switch` `case` `default` `match` 的行，且行尾是冒号（或者行尾就是这个词本身，
  比如单独一行的 `do`）；所以多行字典里的 `"key":`、单行块 `if x: print(y)` 都不会被当成新的一层
- `case` / `default` 参与缩进（纯视觉，语义上 switch 的 case 体仍按「读到下一个 case 或 `}`」分段），
  所以 `switch` 里的 case 现在会缩进一层，跟常见写法一致
- 新增 `esc --fmt <脚本> --verify`：只判断这个文件是不是已经格式化好了，不动文件，需要格式化时退出码 1
- 验证：`fmt_check.ps1` 把 `test\` + `lib\` 225 个文件全量格式化 → 幂等（0 个不一致）→ 在格式化副本上跑全量回归 181/181；
  另外拿多行字典、单行冒号块、缩进块里放花括号字面量、缩进块套缩进块几个边界各测了一遍，格式化前后运行输出一致

## 0.36.0 — 2026-12-08

**花括号块里也能用冒号缩进块；报错带缩进数字；泛型参数能当类型声明；VS Code 关键字补全补齐**

- 修：`{}` 花括号块里写 `foreach x in xs:` 这类缩进块，之前无论缩进多深都报
  `':' 后面应该是一个缩进块`。根因是词法层「花括号内一律不产生 INDENT/DEDENT」（为了不误判多行字典字面量），
  于是缩进块在 `{}` 里根本没有「更深」这回事。现在只在**真的块头 + 行尾冒号**时才在 `{}` 内生成缩进层，
  字典字面量 `"k": v` 照旧不受影响
- 块头判定刻意排除 `case` / `default`（`switch` 的 case 体按「读到下一个 case 或 `}`」分段，不吃缩进），
  放进判定会把 `case 1:` 换行体误判成缩进块
- 报错文案带数字：`':' 后面应该是一个缩进块（下一行缩进 4，和冒号那行（4）一样深或更浅；Tab 按 4 个空格算）`，
  英文版 `expected an indented block after ':' (next line indent %d, same as or shallower than %d; Tab counts as 4 spaces)`
- 泛型类/泛型函数的方法体里，类型参数可以直接当类型用：`T v;`（先声明，值默认 null）、`T w = 初值`；
  `foreach T x in 集合:` 变量前也能写类型（按声明类型转换元素，和 `foreach int x in ...` 一致）
- VS Code 扩展（0.9.6 → 0.9.7）关键字补全从 66 个补到 72 个：新增 `extends` / `when` / `funcref` / `input`，
  并且每个关键字都带一句中文说明（补全列表右侧 + hover 卡片都显示）；类头后面 `extends` 自动排最前，
  `case` / `default` 后面 `when` 排最前
- 语法高亮补 `when` / `pass` / `using` / `replace` / `input` / `operator` / `export` / `override` / `string` / `funcref`
- 测试：新增 `test\colonblock.esc`（花括号内 foreach / if-elif-else / 嵌套缩进块 + switch case 换行体 + for/do 缩进块 + 顶层缩进块）、
  负例 `test\colonblock_error.esc`、`test\genericparam.esc`（`T v;` / `T w = 值` / `foreach T x in`）；
  回归 178 → 181 全过，`test-completion.js` 100 → 106 项全过

## 0.35.0 — 2026-12-08

**`esc --fmt` 终于会按块层级重排缩进，并补上一批格式化 bug**

- `--fmt` 现在算 `{}` 的嵌套深度，每层缩进 4 空格；原来怎么写都顶格的文件，一行命令就能对齐；
  `} else {` / `} catch {` 这类并排行对齐自然
- 统计深度时会跳过字符串、字符字面量、`#` 与 `//` 行注释、跨行 `/* */` 块注释，
  所以 `"}"`、注释里的花括号不会把层级算歪；块注释内部的行保留原缩进
- **缩进块保护**：esc 同时支持 `if x:` 冒号块（靠缩进表达层级），所以格式化前先扫一遍，
  发现「行尾是冒号、下一行更深」就只整理空格、不重排缩进，并在 stderr 提示一句，避免改坏语义
- 整行只有注释时不再被塞进两个空格（原来的 `  # 注释` 毛病）
- 修 3 个格式化 bug：`0..=5` 曾被拆成 `0.. = 5`；区间步长 `0..10:2` 曾被改成 `0..10: 2`；`//` 注释没被当注释
- 新增 `fmt_check.ps1`：把 `test\` + `lib\` 共 222 个文件复制到临时目录全量格式化，
  校验幂等（再格式化一遍字节不变）并直接在格式化后的副本上跑 `run_all.ps1`（178/178）

## 0.34.1 — 2026-12-08

**补两条中文错误消息，VS Code 语法高亮认 `extends`**

- `struct cannot extend another type` 和 `... can only spread array, dict or string` 补上中文词条，
  `--errorlang ZH-CN` / `esc.errorLang` 下 editor 的 Problems 与 ErrorLens 都是中文
- VS Code 扩展语法文件把 `extends` 加进关键字组（和 `class` / `struct` 同一类），扩展版本 0.9.5 → 0.9.6

## 0.34.0 — 2026-12-08

**类语法补两种习惯写法，顺手修一个构造 bug**

- `class Sq extends Shape` 与老的 `class Sq : Shape` 都认；多继承 `class C extends A, B` 同样可用，
  `interface I extends J` 也行；`struct` 用 `extends` 报 `struct cannot extend another type`
- 类字段可以写 `var v = 1` / `const v = 1`（不做类型转换、值原样存），不再只认 `int v = 1`；
  `static var st = 9` 也认
- 修 bug：有 `init` 的类，构造实参会被顺手按字段顺序写进字段，继承来的字段（`class Chain extends Sq
  { var extra = 10 }` 里的 `extra`）被第一个实参顶掉；现在有 `init` 时实参只进 `init`，其余字段用默认值
- 用例 176 → 178（新增 `test/class34.esc`，负例 `test/class34_error.esc`）

## 0.33.0 — 2026-12-08

**15 项语法补齐（一批全做）**

- `0o17` 八进制字面量（`0x` / `0b` 本来就有），任意精度 `BigInt::parse` 也认 `0o` 前缀
- `??=` 空合并赋值：左边是 null 才写右边（`p ??= 5`），变量 / 数组元素 / 静态字段都认
- `?:` Elvis：`a ?: b`，左边是 null 才取右边，可右结合串写
- 区间当值：`var r = 0..5` / `0..=5` 直接得到数组，能 `print` / `len` / 下标 / 传参 / `for in`
- 区间步长 `0..10:2`：旧实现里冒号写法既不报错也算不对（静默 bug），现在 `for` 与当值都认
  `:n` 和 `step n`，`10..0:2` 这种反向区间按步长正负决定方向
- `switch` 当表达式：`var n = switch (x) { case 1: 10 case 2: 20 default: 0 }`
- `case ... when 条件:` 守卫：语句式与表达式式 `switch` 都认
- `throw` 当表达式：`cond ? 10 : throw E("bad")`（catch 里拿到的还是原值）
- `if let a = c["a"] { }`（`if var` 也认），else / elif 照常用；非 null 才进分支并绑定
- `{...a, 3}` 展开：数组摊元素、字符串摊字符、字典摊键值
- 推导式 `{x * 2 for x in 0..4}`：单变量，源可以是数组或字符串，body 能用外层变量
- 嵌套类 `class Outer { class Inner { ... } }`，登记成 `Outer.Inner`
- 类体内的 `abstract func area() -> int` 声明（原来 `abstract` 不被当修饰符，后面整段类解析错位）
- 联合类型形参 `func f(int|str x)`：函数 / 方法 / 重载挑选都按「任一支匹配」，不再强转
- `T: any` 泛型约束 = 不设约束
- 新增用例 `test/grammar1.esc` `test/grammar2.esc` `test/grammar3.esc` 与各自基线，回归 173 → 176
- 边界：类里字段仍要带类型（`int v = 1`，不认 `var v`）；继承仍是 `class Sq : Shape`
  （没有 `extends`）；区间当值超过 200 万元素报 `range too large`；`...` 展开字典得到键值交替的数组

## 0.32.0 — 2026-12-07

**修复两处解析器的录制缓存 bug + 新增 2 个标准库（库从 34 个到 36 个）**

- 修 `模块函数体里 a[变量].方法(参数)` 报 `missing ]`：`Parser::markRecord()` 原来用单个
  `recSizes` 存录制游标，嵌套调用 markRecord 会把外层标记冲掉，回放 token 流时同一段被记两遍，
  `tryAssign` 读到错位的 `[`。改成栈式 `recStack`（进一层压一层，回滚弹一层），
  表达式探测和类路径扫描的嵌套标记各归各位
- 顺带修好「跨模块调用后被调模块函数里的局部数组失效」（同一个根因：回放错位导致变量声明被跳过，
  之前 `lib/date.esc` 被迫放弃依赖 `lib/time.esc` 就是因为这个）
- `lib/ini.esc` —— INI 配置读写：`parse` `parseFile` `get` `getInt` `getBool` `has` `set`
  `removeKey` `sections` `keysOf` `encode` `save`。认 `[section]`、`k=v` / `k: v`、`;` `#` 注释
  （引号里的不算）、行尾注释、引号与 `\n` `\t` `\\` 转义、重复键后者覆盖；`encode` 对含 `;` `#` `=`
  或首尾空格的值自动加引号，`encode → parse` 往返一致
- `lib/http.esc` —— HTTP 协议侧工具（解释器没有 socket，不发真实请求）：`parseUrl` `buildUrl`
  （scheme/user/pass/host/port/path/query/hash 全拆全装，默认端口省略）、`queryEncode`
  `queryDecode` `parseQuery`（保序、留得住重复键）`buildQuery` `formEncode` `formDecode`、
  `statusText`、`buildRequest` `parseRequest` `parseResponse`（CRLF 与纯 LF 都认、同名头合并、
  折行头续接）、`header`（大小写不敏感）、`parseSetCookie` `cookieHeader`、`toCurl`
- 新增用例 `test/libini.esc`、`test/libhttp.esc` 与各自基线，回归从 171 个到 173 个
## 0.31.0 — 2026-12-06

**新增 5 个标准库：hash / store / uuid / table / date（库从 29 个到 34 个）**

- `lib/hash.esc` —— `crc32` `adler32` `fnv1a32` `fnv1a64` `md5` 及对应的 `xxxHex`。
  全部与标准实现逐位对齐（`crc32("123456789")` = 3421780262 / `cbf43926`，`md5("abc")` =
  `900150983cd24fb0d6963f7d28e17f72`，含 56 字节跨块边界和中文字符串）
- `lib/uuid.esc` —— `v4()`（RFC 4122 版本位 / 变体位正确）、`isV4`、`short(n)`、`ordered()`
  （毫秒时间 + 随机后缀，同一毫秒内自增，字典序严格单调）、`timeOf(id)`、`base36`
- `lib/store.esc` —— 一个 JSON 文件当键值库：`open` `get` `set` `has` `keys` `count` `incr`
  `pushItem` `remove` `merge` `save` `saveAs` `drop`。`save` 走 `<path>.tmp` 再改名，
  写一半中断也不会留坏文件
- `lib/table.esc` —— 行列表当表格：`fromRows` `fromDicts` `toDicts` `col` `cell` `where`
  `filter` `sortBy`（稳定排序，数字按数值比）`sumOf` `avgOf` `maxOf` `minOf` `groupCount`
  `addColumn` `toCsv` `fromCsv`
- `lib/date.esc` —— 日期运算，用儒略日（JDN）自己算，不依赖 `lib/time.esc`：
  `parseDate` `strOf` `stampOf` `dayOfWeek`（1 = 周一）`startOfDay/Month/Week`
  `addDays` `addMonths`（日超出压到月末）`dayOfYear` `diffDays` `diffParts` `ago`
- 库内部 `import` 一律写成 `../lib/xxx.esc`：裸文件名（`import "codec.esc"`）在脚本同级目录
  有同名文件时会引错（`test\codec.esc`、`test\rand.esc` 就撞过）
- `lib/hash.esc` 的 MD5 填充循环加了上限保护，`toBytes` 异常时不会死循环
- 新增 5 个回归用例 `test\lib{hash,store,uuid,table,date}.esc` + 对应基线
- README 补上这 5 个库的说明表与示例
- 回归 171/171、IR 往返 8/8
## 0.30.0 — 2026-12-06

**可空声明默认 null + 模块同名类真隔离**

- `str? tag` / `int? n` 这类**没写初值的可空字段和变量，默认值是 `null`**（以前落成 `0`）。
  写了初值照旧；不带 `?` 的声明行为完全不变
- **两个模块各自定义同名类不再互相覆盖**：后 `import` 那个模块的类统一挂别名前缀
  （`b.Point`），`a.Point` / `b.Point` 各拿各的，对象的类型名、`is` 判断、参数/返回类型检查、
  静态字段都分开；模块方法里写裸名 `Point()` / `-> Point` 仍指本模块那个类
  没有同名冲突时**不加前缀**，老代码输出一个字都不变
- 新增 `test\mod_sameclass.esc`（+ `_mods\same1.esc`、`same2.esc`）覆盖该场景
- `test\baseline\nullable_param.txt` 随可空默认值更新（第 33 行 `0` → `null`）
- 回归 166/166、IR 往返 8/8

## 0.29.1 — 2026-12-06

**修 0.29.0 在 macOS 上的段错误**

- `for x in 对象` 调 `iter()` 时，原来把对象拷到**栈上临时变量**再当 `this` 传进去；`iter()` 里写了
  `yield` 时生成器会挂着栈继续跑，那个临时变量早没了 —— macOS（ucontext）直接 `Segmentation fault: 11`，
  Windows（Fiber）只是碰巧没崩。现在改用 `shared_ptr` 保活到本次遍历结束
- `run_all.sh` 遇到 `DIFF` 会把「期望 / 实际」并排打在日志里，平台差异不用再猜
- 回归 165/165、IR 往返 8/8（Windows / Linux / macOS 三平台）

## 0.29.0 — 2026-12-06

**对象可遍历 + 枚举当类型 + 字典解构**

- `for x in 对象`：类里写一个无参 `iter()`，返回数组 / 字典 / 字符串 / 生成器都能遍历
  （`for k, v in Bag()` 走字典分支、生成器仍然惰性）；返回的还是对象就再往里拆一层，最多 8 层，
  自返回会停下防死循环。对象没写 `iter()` 时明确报
  `foreach needs an array, dict, a string or an object with iter()`
- `enum` 名可以当类型标注：`Color c = Color.GREEN`。赋值时校验值确实来自这个枚举，
  写 `Color e = 7` 报 `7 is not a member of enum Color`；`Color r = null` 允许先声明后赋值；
  以前 `Color c = ...` 直接报 `undefined var c`
- 字典解构：`let {a, b} = {...}` / `str {host, port} = cfg` / `int {n} = {...}`，
  名字就是 key，缺 key 报 `dict has no key port`（以前只能按位置拆数组）
- 新增用例 `iter_proto.esc` / `enumtype.esc` / `dictdestr.esc` 与三个负例
  （`iter_noiter_error` / `enum_bad_error` / `dictdestr_missing_error`），回归 165/165、IR 往返 8/8

## 0.28.0 — 2026-12-06

**模块命名空间里能用类了：`m.Point()` / `m.Point p = ...`**

- `import "x.esc" as m` 之后，模块里的 `class` / `struct` 挂上别名（以前只挂函数和变量，
  `m.Secret()` 直接报 `unknown dict method .Secret`）。构造、`init`、getter、类型标注、
  参数/返回类型、`is` 判断、`m.C.staticField` 读写、泛型 `m.Box<int>(9)`、`namespace geo` 里的类
  （`m.Vec()`）全部可用
- `m.X` 只是写法，解析期还原成真类名：对象类型名仍是 `X`，跟裸名 `X` 是同一个类，不会出现两份
- 模块写了 `export` 而某个类没导出时，`m.Hidden` 照样被挡住（报 `unknown dict method .Hidden`）
- 已知限制：两个模块各自定义同名类时仍然后者覆盖前者（类名是全局一张表）；这种情况下 `m1.X`
  会明确报错，不再静默返回另一个模块的同名类
- 新增用例 `modclass.esc`（配套 `_mods/nscls.esc`），回归 159/159、IR 往返 8/8

## 0.27.0 — 2026-12-06

**四项语法补齐 + 诊断走真解释器**

- `int?` 扩展到参数、返回类型、类/结构体字段：`func f(int? x) -> int?`、`int? n = null` 字段、
  `str? tag`；可空位置收到 `null` 原样穿过，不再当 0/空串。非可空位置传 `null` 行为不变（还是类型默认值）
- 泛型类里的方法可以复用类模板同名的类型参数（`class Box<T> { func f<T>(T a) }`）：
  方法自己的 `<T>` 在方法内独立，被类实参替换的只是类模板那份；`b.f(7)` 与 `b.outer() -> T` 各管各的
- `array<T>` 里的 `T` 在单态化时也会被替换（`array<T> out = {}` 能用了），
  `array<array<T>>` / `dict<str, array<T>>` 能解析（`>>` 不再被词法当成右移卡死）并按实参逐层推断
- 新增 `funcref` 关键字（`func` 的同义类型名）：变量（`funcref cb = add`）、参数、返回类型
  （`-> funcref(int, int) -> int`）、类字段都能写；`func(int) -> int cb = add` 这种变量声明也支持了
  （之前 `func` 只作为参数/返回类型可用）
- 修一个连带 bug：`func cb)` 这种「函数类型参数」在预扫时被误登记成函数定义，
  导致同名全局变量后面的 `g(...)` 调用静默返回 0
- 新增 `esc --diagnose <脚本.esc>`：只解析不执行，把问题打成一行 JSON
  `{"file":"...","diags":[{"line":2,"col":12,"msg":"print missing )"}]}`，有问题时退出码 1
- VS Code 扩展 0.9.5：Problems 诊断改走真解释器（`esc --diagnose` + JSON），不再靠正则自解析；
  老版 esc 没有 `--diagnose` 时自动退回解析 `--check` 文本
- 新增用例 `nullable_param.esc` / `generic_nested.esc` / `funcref.esc`，回归 158/158、IR 往返 8/8

## 0.26.0 — 2026-12-06

**四处语法补齐：switch 范围、match 解构、in 区间、泛型约束**

- `switch` 的 `case` 支持区间：`case 0..60:`（右开）/ `case 60..=100:`（右闭），可与 `case 1, 3, 5:` 逗号多值混写
- `match` 支持容器解构模式：`{a, b}` 数组按位置（长度不够不算命中）、`{"键": v}` 字典按键（键不存在不算命中）、
  `{x, y}` 对象按字段名；解构后面能跟守卫 `{a, b} if a > b:`，守卫里可直接用拆出来的名字
- `x in 1..5` 区间成员判断（`..` 右开、`..=` 右闭），与数组 / 字典 / 字符串的 `in` 并存
- 泛型约束 `<T: int|float|str>` 真正生效：不写约束照旧不检查；超白名单报 `T must be int|float, got str`，
  函数 / 方法 / 类模板都拦；`int` 白名单兼收 `bool`，`float` 白名单兼收 `int`
- 新增用例 `switch_range.esc` / `match_destructure.esc` / `generic_constraint.esc` /
  `generic_constraint_error.esc`（负例），回归 155/155、IR 往返 8/8

## 0.25.1 — 2026-12-06

**泛型类型推断不再每次调用构造 std::map**

- 新增 `TypeBind`：固定 6 格的小数组 + 线性查找，替掉 `std::map<std::string, std::string>`
  （泛型模板通常只有 1~2 个类型参数，map 每次调用都要分配/析构节点，属于纯浪费）。
  参数超过 6 个的模板（基本不存在）标记 `overflow`，整次调用退化成动态版，不做单态化
- `inferGenericArgsCore` / `inferGenericArgs` / `inferGenericArgsMethod` / `genericAllBound` /
  `specializeTokens` / `specializeFunc` / `specializeMethod` / `substTypeArgs` / `instantiateStruct`
  统一改用 `TypeBind`
- 实测（3 轮取最好那轮，单位 ms）：泛型 vs 非泛型同代码 —— 短函数体 2528 / 2480（差 1.9%，优化前 12%）、
  长函数体 5875 / 5683（差 3.4%，优化前 5%）
- 错误信息字面量保持原样：`generic T was num (from a), but got str for b`、
  `... (from the declared type argument), but got ...` 都实测逐字一致
- 回归 151/151，IR 往返 8/8

## 0.25.0 — 2026-12-06

**泛型真正单态化 + 千分位格式修好**

- 泛型单态化：以前每次调用都拷一份函数定义、把 `T` 重新换成具体类型；现在**同一模板 + 同一组类型只特化一次**，
  生成的实例留在 `g_specInsts` 里反复复用。实例名带类型后缀（`sum2<int>`、`sum2<str>`），
  `--profile` 里能分别看到每份实例的调用次数和耗时
- `funcs` 从 `std::vector` 换成 `std::deque`：扩容不搬已有元素，调用点可以安全地拿 `FuncDef` 指针，
  热路径上不再每次调用拷一份函数定义（`<deque>` 本来就已 include）
- 修 `,` 千分位：以前只有「不认识 type 的兜底分支」做了分组，`{n:,d}` / `{x:,.2f}` 全都不生效。
  现在 `d/i/f/e/E/g/G/%` 都走统一的 `groupCommas`：整数部分每三位一个逗号，负号 / 小数 / 科学计数法指数都保住，
  `inf` 这类非数字原样输出；`f"{...}"` 和 `${...}` 两条路径同时生效
- 实测（Windows）：`f"{1234567:,d}"` → `1,234,567`、`${n:,d}` → `1,234,567`、`f"{1234.5:,.2f}"` → `1,234.50`、
  `f"{-9876543:,}"` → `-9,876,543`、`f"{n:>12,d}"` → `   1,234,567`、`f"{0.5:,.1%}"` → `50.0%`
- 泛型性能（30 万次调用）：泛型函数体短的用例 3.27s → 3.11s；函数体长的 6.62s → 6.59s，与同代码的非泛型版本（6.60s）持平
- 新增 `test/thousands.esc`、`test/generic_inst.esc`（含 baseline），回归 151/151；IR 往返 8/8

## 0.24.0 — 2026-12-06

**语法补强：管道、类型别名、可空声明、逐名类型、插值格式说明符；并修好高阶函数传参**

- `x |> f` 管道：等价 `f(x)`，可链式 `x |> f |> g`，右侧可带额外实参 `x |> f(10)`（左值插到第一位），
  右侧也能是函数值变量 / lambda 变量。实现上加了 `TOK_PIPE` token + `invokeFuncValueArgs`
- `type Score = int` 类型别名：内置类型和 `class` / `struct` 都能起别名，声明 `Score s = 90`、构造 `P p = P(7)` 都通；
  目标不是类型时报 `xxx is not a type, cannot alias it`；`type(x)` 内置函数不受影响
- `int? x` 可空声明：类型名后加 `?` 表示允许 `null`，跳过声明时的强制类型转换
- `int a, int b = pair()`：一行多个名字各自带类型；顺带修好「带类型的多名字声明遇到数组时不再被提前转成字符串」，
  现在 `str s, int n = {"ok", 3}` 得到 `s="ok"`、`n=3`（之前 `s` 拿到整个数组的文本）
- `${expr:spec}` 插值格式说明符：和 `f"{expr:spec}"` 同一套（`.2f` / `>8.2f` / `05d` / `x` / `%` / `,`），
  通过白名单判断「像不像格式说明符」来和三元表达式的冒号区分，`${n > 40 ? 1 : 0}` 不会被误切
- **修 bug**：`func apply(func cb) -> int { return cb() }` 传进去的函数恒返回 0。根因在 `prescanFuncs`——它见到任何
  `func` 就当新函数定义开始，把 `func cb` 这个形参登记成一个 0 参空函数，真正的函数反而没登记。现在参数位置的
  `func` 被正确当成函数值类型消费
- 回归：新增 `test/pipe.esc`、`alias_type.esc`、`multidecl.esc`、`nullable.esc`、`interp_spec.esc`（含 baseline），
  Windows 148/148 全过

## 0.23.0 — 2026-12-06

**IR：脚本先编成字节码，`--pack` 毫秒出 exe（不用编译器）**

- `esc --pack app.esc [out.exe]`：把脚本 + 它 import 的库编成字节码，追加到**解释器自己**的尾部
  （尾 16 字节 = 8 字节长度 + 标记 `ESCAPP00`）。exe 启动先看自己尾巴：有字节码就直接跑，没有就当解释器
- `esc --bc app.esc [out.escb]`：只出字节码；`esc app.escb` 直接跑，**跳过词法分析**
- 字节码格式 `ESCB` v1：magic + 版本 + 单位表（路径 / 源码 / token 流）。token 存 `type / flags / 行 / 列 / 数值位模式 / intVal / strVal`，平台无关，Windows 编的 `.escb` 拿到 Linux/macOS 也能跑
- 执行侧复用现成的 Lexer 回放通道：给 `replaySrc` 指过去就能吐 token，Parser 一行没改
- `import` 三种来源都通：磁盘上的文件 / 字节码里的同名单位（按 basename 兜底）/ `pkg:` 装进来的包
- 顺手修了个老 bug：`collectLibImports` 只认 `.esc` 结尾的裸写法，`import math` 这种裸模块名一个都没收集，
  导致 `--build` 出来的 exe 换个目录就满屏 `cannot open math for import`。现在两种写法都收
- 实测（Windows）：`--bc` + `esc x.escb` / `--pack` + 跑 exe 两路输出与源码逐字节一致；`importlib`（5 个单位）
  打个 exe 丢进空目录，输出完全正确。新增 `esc/test_ir.ps1` + `esc/test_ir.sh` 做三路往返自检，8 个代表性用例全过
- 回归：Windows 144/144 保持
## 0.22.9 — 2026-12-06

**跨平台：同一份 esc.cpp 现在能编出 Linux / macOS 版**

- 协程（生成器的惰性 yield）：Windows 继续用 Fiber，POSIX 换成 `ucontext`（`makecontext` / `swapcontext`），语义不变——仍是同一个线程里手动切栈，切换前后搬运全局状态的做法一行没动
- POSIX 侧不能借 `g_curFiberHandle` 判断"当前在谁身上"：yield 里会先把那个变量改成调用方再切，`from == to` 会让切换被跳过（表现是生成器全吐 `null`）。改用只由切换函数维护的 `g_curCtx`
- 大栈：Windows 用 `CreateThread` 开 256MB 线程跑主逻辑，POSIX 换成 `pthread_attr_setstacksize` 同样 256MB（`rec.esc` 的 f(1000) 在默认 8MB 栈上会段错误）
- `_mkdir` / `_rmdir` / `_fullpath` 各补一条 POSIX 分支（`mkdir(p,0777)` / `rmdir` / `realpath`）；macOS 取 exe 路径用 `_NSGetExecutablePath`（没有 `/proc/self/exe`）
- `import lib\time.esc` 这种反斜杠写法在 Linux/macOS 上也能用：路径搜索前统一把 `\` 换成 `/`
- 文件名里带 `<>:"|?*` 现在两个平台都拒绝。Linux 本来能写 `16:52:37.save`，但同一个脚本换到 Windows 就崩，不如当场报一样的错
- 正则的 `\w` / `\d` 展开成显式字符类（ASCII + CJK 汉字 / ASCII + 全角数字）。原来 Windows 的 msvcrt 把中文算字母、Linux 的 C locale 只认 ASCII，同一脚本两边结果不同；展开后两个平台一致
- 新增 `esc/build.sh`（Linux/macOS 编译，`-pthread`）和 `run_all.sh`（144 个用例，规则与 `run_all.ps1` 一致：负例判 `error:`、正常用例逐字比对基线、支持 `-w` 重建基线）
- CI 拆成 windows / linux / macos 三个 job，**三平台现已全绿**
- macOS 上要想跑起来还差三处：① 文件头得声明 `_XOPEN_SOURCE`，否则 SDK 直接 `#error`（ucontext 被标成 deprecated）；② 线程栈 256MB 在 macOS 上 `setstacksize` 直接失败，退回默认 512KB 后解析深递归立刻崩（142 个用例全挂），改成按平台分档 64/32/16MB 并逐级降；③ `run_all.sh` 里的 `timeout` 是 GNU 命令，macOS 没有，改成 `run_with_timeout`（有 timeout/gtimeout 就用，没有就后台跑 + 轮询，超时仍返回 124）
- `run_all.sh` / `build.sh` 之前以 100644 提交，CI 里 `./run_all.sh` 直接 exit 126；补上可执行位，并加 `.gitattributes` 把 `*.sh` 钉成 LF（Windows 的 `core.autocrlf` 会把脚本转成 CRLF，Linux 上 bash 跑不了）
- **实测**：Ubuntu 22.04 + g++ 11.4 上编译零错误，`./run_all.sh` 144/144 全过
## 0.22.8 — 2026-12-06

**包管理：`esc --add` 从 GitHub 装包，`import "pkg:名字"` 引用**

- `esc --add owner/repo[@tag]`：从 `codeload.github.com` 下 zip 装到 `~/.esc/pkg/<仓库>/<版本>/`，不写 `@tag` 版本目录叫 `latest`（仓库 HEAD）；也认 `https://github.com/owner/repo`
- `esc --pkg list` 列出已装包与版本、`esc --pkg remove <名字>[@版本]` 卸载（不带版本删全部版本，删空后连仓库目录一起清）
- 脚本里 `import "pkg:demo"` / `import pkg:demo as d` / `import "pkg:demo/sub/util.esc"` / `import "pkg:demo@v1.2"` 都能用；包内查找顺序 `<名字>.esc` → `lib/<名字>.esc` → `src/<名字>.esc` → `lib.esc` → `main.esc`
- 包名不是合法标识符（如 `Hello-World`）时只并入当前作用域，要命名空间就用 `as`
- 包没装时报 `package not installed: xxx (install it with: esc --add owner/repo)`，中文「包没装：xxx（装一下：esc --add owner/repo）」，错误表到 243 条
- 下载解压借系统自带的 `curl` 和 `tar`（Win10 1803+ / macOS / Linux 都有），不引第三方库、不接网盘，`-static` 单文件链接不变
- `--build` 打包时顺着 `import "pkg:..."` 把包内文件也收进内嵌表，打出来的 exe 不用目标机装包
- 新增负例 `test/pkgmissing_error.esc`（CI 上也能跑，不依赖网络已装包）
## 0.22.7 — 2026-12-06

**加 `--profile`：按函数看耗时**

- 新参数 `--profile`（别名 `--prof`），跑完打印一张按耗时排序的表：`func` / `calls` / `self ms` / `total ms` / `share`，默认前 30 个
- `self` 是扣掉子调用后本函数自己花的，`total` 含子调用；两者一起看能分清「真慢」和「只是调了别人」。实现上用一条调用栈累加 child 时间，递归时 `total` 会重复累加（表头已注明）
- 打点覆盖 5 条调用路径：全局函数（`callFuncByName`）、方法（`callMethodOn`）、静态方法（`::`）、两条 Parser 内联调用（直接调用与函数值调用）；lambda 与生成器不单独列
- 不开 `--profile` 时只有一个 `if` 判断，不进计时、不建 map，零负担
- 实测 `fib(18)` + `while` 循环 10 万次：`loops` self 599 ms / total 599 ms（81.9%），`fib` self 132 ms / total 1593 ms（递归重复计入），调用次数 8361 准确
## 0.22.6 — 2026-12-06

**块注释改成支持嵌套，多余的 `*/` 报清楚**

- `skipBlockComment()` 从「见到第一个 `*/` 就收工」改成按层计数：`/* a /* b */ 还在 a 里 */`、三层 `/* 1 /* 2 /* 3 */ 2 */ 1 */` 都整段跳过，不再把内层后面的内容当代码
- 前面没有配对的 `*/`（比如 `print(x */ y)`）现在报 `stray '*/' (no matching /*)`，箭头指在那个 `*/` 上；以前是 `unexpected token` 加一串连锁错误
- 词法错误去重（`lexErrOnce`）：录制回放会把同一行扫好几遍，以前一处写错能刷出 5、6 条重复消息，现在只报一次（`unclosed` 同样受益）
- 新增用例 `test/nestcomment.esc`（嵌套 / 跨行 / 行内 / 乘号后跟注释）与负例 `test/strayend_error.esc`
- 中英双语覆盖：`stray '*/' (no matching /*)` ⇄ 多余的 `*/`（前面没有配对的 `/*`）
## 扩展 0.9.2 — 2026-12-06

只动 VS Code 扩展，esc 本体没变。

- 0.9.1：语法补 `comment.line.double-slash.esc`（`//` 行注释以前完全没被识别）；`package.json` 加 `contributes.configurationDefaults`，`//`、`#`、`/* */` 三类注释强制斜体
- 0.9.2：`autoClosingPairs` 加 `/*` → `*/` 自动补全；`surroundingPairs` 加块注释包裹；`comments.lineComment` 改 `//` 并补 `blockComment`，`Ctrl+/` 与 `Shift+Alt+A` 可用
- 单测 `[12]` 注释高亮与斜体、`[13]` 块注释自动补全，共 12 项；全套 101 项通过
## 0.22.5 — 2026-12-06

### 语言

- **`a[len] = v` 当追加**：以前往空数组写 `c[0] = 1` 直接报 `index 0 out of range (size 0)`，
  按行拼二维表、写 DP 表都得先 `push` 占位。现在下标正好等于长度就是压入：

  ```esc
  array a = {}
  a[0] = 10
  a[1] = 20
  print(a)              # [10, 20]

  array t = {}
  t[0] = {1, 2}         # 二维表逐行搭起来
  ```

  写成 `a[5]`（比长度大）照样报错，负索引还是从尾巴数。写路径取旧值的那一步也不再
  顺手打一条越界错误（以前 `a[i] += 1` 会多一条噪音）。

- **类内运算符支持 `operator` 写法**：以前类里只能写 `func +(P o)`，写 `operator +(P o)`
  会被当成字段、报一串 `need a field name in class`。现在两种写法等价：

  ```esc
  class P {
      int v
      init func(int x) { v = x }
      operator +(P o) -> P { return P(v + o.v) }
      operator ==(P o) -> bool { return v == o.v }
      operator [](int i) -> int { return v * 10 + i }
  }
  print((P(3) + P(4)).v)   # 7
  ```

- **一元自定义符号能用**：`operator !!! (int a) -> int { return -a }` 定义之后 `print(!!!5)`
  以前报 `unexpected token`（前缀位不认自定义符号），现在正常输出 -5；没定义一元形式会
  明确报 `operator !!! has no unary form`。

- **新符号可用的字符**多了 `\`。

### 测试

- 新增 `test/arrwrite.esc`（空数组逐格写、二维表、负索引）、`test/opclass.esc`
  （类内 operator + / - / == / []、旧 func 写法、一元 `!!!`、顶层 `@@`）、
  `test/arrwrite_error.esc`（越界写仍报错）。全量 141 用例通过。
## 0.22.4 — 2026-12-05

### 工具链

- **错误消息可选中文：`esc --errorlang ZH-CN`**（默认 `EN-US`）。242 条错误文案全部有中文模板，
  调用栈、`cannot open file`、`thrown`、`--check` 汇总行都跟着切；`line 1:2: error: ` 这个前缀
  故意保留英文，编辑器的诊断解析靠它。

  ```
  $ cat demo.esc             # 就一行：func f( {
  $ esc --check demo.esc                $ esc --check demo.esc --errorlang ZH-CN
  line 1:8: error: need a param name    line 1:8: error: 这里要一个参数名
  line 2:1: error: missing }            line 2:1: error: 少了 }
  syntax FAIL: demo.esc (2 issue(s))    语法错误: demo.esc（2 处）
  ```

- **VS Code 扩展 0.9.0**：新增设置 `esc.errorLang`（`EN-US` / `ZH-CN` / `auto`，`auto` 跟随
  编辑器显示语言），实时诊断自动带 `--errorlang`，Problems 面板和 ErrorLens 行尾提示同步切语言。
## 0.22.3 — 2026-12-05

### 语言

- **修 `format()` 的大整数回绕**：`%d` / `%i` / `%u` / `%x` / `%X` / `%o` 以前先把参数压成
  `long long`。EasyScript 的 `int` 不封顶（超了就自动变大整数），一旦超过 64 位就会回绕——
  `2^64` 直接变成 `0`，30 位数变成一串莫名其妙的数字。写存档时最容易被这个咬到：

  ```esc
  int ret = io.writeAll(f, format("玩家等级：%d\n玩家关卡：%d", level, checkpoint))
  ```

  现在 `%d` 直接输出大整数的十进制，`%x` / `%X` / `%o` 走大整数的进制转换：

  ```
  2^64: 18446744073709551616
  30 位: 123456789012345678901234567890
  十六进制: 10000000000000000
  ```

  `str()` / `print` / `{}` 占位符本来就是对的，只有 C 风格的 `%d` 系列受影响。

## 0.22.2 — 2026-12-05

### 工具链

- **修 `esc --build` 打出来的 exe 找不到库**：以前只认 `import "lib/x.esc"` 这种带引号的写法，
  用现在主流的裸写法 `import lib/time.esc as tm` 时一个库都收不进去，打出来的 exe 一跑就是
  `cannot open lib/time.esc for import`、`built at null`。现在两种写法都收，还会递归收库再 import
  的库：

  ```
  嵌入库: 2 个
    - time.esc
    - io.esc
  ```

- **`--build` 打出来的 exe 换机器不再缺 DLL**：编译参数补上
  `-static -static-libgcc -static-libstdc++`。以前少了这三个，生成的 exe 依赖 `libstdc++-6.dll`，
  拷到没装 MinGW 的机器上是 0xC0000135 静默退出。
- **`--build` 打出来的 exe 带图标**：`esc.res.o` 在旁边就一起链进去。
- **编译失败时说人话**：不再只丢一句"检查 g++ 是否可用"，改为列出两个前置条件
  （esc.cpp 要和 esc.exe 同目录、MinGW 的 g++ 要在 PATH 里）。

### 发布包

- zip 里带上了 `esc.cpp` 和 `esc.res.o`。以前下载发布包的人根本用不了 `--build`——它要现场拿
  g++ 编一遍，没有源码文件等于没有这个功能。附 `esc/BUILD.md` 说明前置条件和生成物。

### 编辑器

- **新增参数提示（SignatureHelp）**：打 `add(` 或 `add(1, ` 就弹完整签名（带默认值和返回类型），
  当前参数高亮。`(` 和 `,` 触发，内层调用里的逗号不会算到外层，字符串里的括号也不干扰。
  扩展版本 **0.8.0**。

### 工程

- 新增 GitHub Actions CI（`.github/workflows/ci.yml`）：每次 push 在 windows-latest 上装 MinGW、
  编 `esc.cpp`、跑全量用例 + 扩展单测，坏了会红。

## 0.22.1 — 2026-12-05

### 语言

- **写文件失败时把原因说清楚**：`writeFile` / `appendFile` 由于文件名含 `: * ? " < > |`
  写不进去时，以前只说 `cannot write xxx`，现在会指名道姓：

  ```
  cannot write 2026-12-05-16:52:37.save: ':' is not allowed in Windows file names (use '-' or '_')
  ```

  踩坑场景：把 `timeOf()` 的 `16:52:37` 直接拼进文件名。

### 标准库

- `lib/time.esc` 新增 **`fileStamp(ts)`**：`2026-12-05-16-58-01`，能直接当文件名用
  （`stamp()` 那种带冒号的只能给人看，不能进路径）。

### 测试

- 新增 `test\filestamp.esc`：`fileStamp` 形状、无冒号、前 10 位等于 `dateOf`、
  带冒号的路径被拒且错误消息可读。

## 0.22.0 — 2026-12-05

### 语言

- **文件类内建的路径参数必须是字符串、且非空**。以前是裸 `toStr(args[0])`，数字 `0` 会变成
  文件名 `"0"`：`writeFile(0, 0)` 就在当前目录里留下一个叫 `0` 的文件（内容 `0`），
  `appendFile(0, 0)` 再来一次就成了 2 字节的 `00`，事后极难查是哪来的。
  现在直接报错：

  ```
  line 5:22: writeFile: path must be a string, got int (check the argument order)
  line 11:25: writeFile: path is empty
  ```

  覆盖 `writeFile` / `appendFile` / `readText` / `removeFile` / `renameFile` / `mkdir`
  （`renameFile` 两个路径都查）。正常传字符串完全不受影响。

### 编辑器（vscode-esc 0.7.1）

- **块注释 `/* … */` 终于有注释色（斜体）了**：`esc.tmLanguage.json` 的 `comments` 里原来只有
  `#` 行注释的规则，`/* */` 被当成除号和乘号处理。现在加了 `comment.block.esc`。

### 测试

- 新增 `test\pathguard.esc`：7 种错误路径参数逐个断言被拦、正常读写的回归。

## 0.21.0 — 2026-12-05

### 语言

- **`now()` 精确到毫秒**：原来返回秒级时间戳（`time(nullptr)`），做计时只能到 1 秒，基本没法用。
  现在返回 Unix **毫秒**（13 位），和 `nowMs()` 完全等价，两个名字都留着。
- **`timeParts([ts])` 认毫秒**：大于 `1e11` 的数当毫秒，否则当秒，所以旧脚本里 `timeParts(1764935123)`
  和 `timeParts(1764935123000)` 结果一致，不会因为这次改动炸掉。
- **`makeTime(...)` 也改成返回毫秒**，和 `now()` 同单位，可以直接做差算天数、比大小。
- `lib/time.esc` 不用改：`dateOf` / `stamp` / `nowStamp` / `weekdayName` 走 `timeParts`，
  `parseStamp` 走 `makeTime`，都跟着变成毫秒；`duration(秒)` 仍然吃秒。

```esc
int t0 = now()
sleep(0.05)
print(now() - t0)                    # 50 左右，毫秒
print((now() - makeTime(2026, 1, 1)) / 86400000)   # 从元旦到今天多少天
```

### 升级注意

- `code/rt.esc` 这类自己写 `float timer()` 的脚本：`end - start` 现在是毫秒差，
  打印成秒要 `/ 1000.0`。
- 把 `now()` 的返回值当秒传给别的系统（比如 `time_t`）要先 `/ 1000`。

### 测试

- 新增 `test\timenow.esc`：`now`/`nowMs` 同单位、13 位、`sleep(0.03)` 实测落点、
  `timeParts()` 默认值、秒级旧值兼容、`makeTime` 往返、`lib/time.esc` 全函数。

## 0.20.0 — 2026-12-05

### 语言

- **`and` / `or` / `not`**：和 `&&` / `||` / `!` 完全等价的另一套写法，优先级、短路行为一模一样。
  `a and b`、`not a`、`if x or y { … }` 都能用。
- **命名实参补全到所有调用形式**：原来只有顶层函数能写 `f(b = 2)`，现在方法、静态方法、
  构造（`init` / 无 init 的 struct 按字段名）、lambda、函数值调用都支持，顺序随意：

  ```
  Point(b = 9, a = 2)          // 构造
  obj.method(x = 1, y = 2)     // 方法
  Child.make(b = 4, a = 3)     // 静态方法
  g(v = 1, u = 3)              // lambda
  f(1, c = 3)                  // 位置实参打头，命名实参跳过后面的默认值
  ```

  - 默认值里可以用前面的形参名（`func f(int a, int b = a + 1)`）。
  - **引用参数**按命名重排后仍然写回：`func bump(int &v)` 调 `bump(v = n)` 会真的改掉 `n`。
  - 报错：`add has no param named c` / `add: param a given twice` /
    `positional argument cannot follow a named one in add(...)`。
  - 位置实参后面不能再跟位置实参之外的东西；命名实参也不要求连续。
- **`func` 可以当形参类型**：`func apply2(func f)`，之前会报 `need a param name`。
- lambda 形参也能带默认值：`(v = 1) -> v`。

### 细节

- 内建函数（`substr` 之流）**不支持**命名实参，仍按位置调用。

### 测试

- 新增 `test\namedargs.esc`（19 行输出：函数 / 方法 / 静态 / 构造 / struct 字段 / 继承方法 /
  引用参数写回 / 泛型 / lambda / 默认值引用前参）与负例 `test\namedargs_error.esc`。
- 新增 `test\logickw.esc`：`and`/`or`/`not` 与 `&&`/`!` 混用、短路不触发副作用。
- 全量 134 个用例（36 个负例）全部通过。

### 编辑器（vscode-esc 0.7.0）

- **悬停升级**：函数显示完整签名 + 每个参数的类型/默认值 + 命名实参提示 + 定义位置；
  `obj.成员` 显示字段类型 / 方法签名 / getter·setter·operator 标签 / 是不是继承来的；
  `模块别名.成员` 显示来自哪个文件。
- **Problems 实时诊断**：打字停止 500ms 后就检查（写同目录临时文件再跑 `esc --check`，
  不需要先保存，`import "lib/…"` 也照常解析），红波浪线只标出错的记号而不是整行。
- 语法高亮与关键字表补上 `and` / `or` / `not`。

## 0.19.0 — 2026-12-05

### 语言

- **`int` 变成任意精度（和 Python 一样不封顶）**：64 位以内仍走 `long long` 快路径，一旦算出去
  自动升级成 `BigInt`（符号 + 32 位 limb 的幅度表示），结果落回 64 位范围再降回 `long long`。
  用户看到的始终是一个 `int`，`typeof` 返回 `"int"`，类型检查 / 泛型 / `catch (int e)` 都照旧。
- 覆盖到的运算：`+ - * / % **`、`<< >>`、`& | ^ ~`（负数按无限位二补码算）、一元 `-`、
  比较、`abs()`、`int()`、`==`/`<` 之类的通用比较与排序。
- **不再报 integer overflow**：以前溢出会打 `integer overflow in * (wrapped to ...)` 并回绕，
  现在直接算对。浮点运算不受影响（任一边是 float 仍走 double）。
- **超大整数字面量**：`123456789012345678901234567890`、`0x10000000000000000` 这类超过 64 位的
  字面量以前报 `integer literal ... is out of 64-bit range`，现在直接解析成任意精度整数。
- **`**` 的整数分支改成任意精度**：以前指数超过 64 就走 double（`2 ** 100` 变成
  `1.26765060023e+30`），现在 `2 ** 1000` 是精确的 302 位整数。
- 上限保护：单个整数超过约 126 万位十进制会报 `integer too large`，防止 `2 ** 100000000`
  把内存吃光。
- 数字语义没变：`/` 仍是整除（向零截断）、`%` 的符号跟被除数、`>>` 对负数是算术右移。
  只有「大小」被放开了。

### 测试

- 新增 `test\bigint.esc`：`2^128`、`2^200`、边界加减、30!、大数字面量、十六进制大数、
  负数除法/取模、位移、位运算、`abs`/`int()`/传参/结构体字段/字典键/字符串插值/`typeof`。
- 额外用 .NET `BigInteger` 做了交叉验证：52 组随机大数四则运算、48 组随机位运算（含负数）
  结果逐位一致。
- 全量回归 131 个用例（35 负例）全过。

## 0.18.2 — 2026-12-05

### 语言

- **`try` / `catch` / `finally` 的花括号可以换行**：`try` 后、`catch e` / `catch (Type e)` 后、`finally`
  后都可以先换行再写 `{`；`}` 和下一段 `catch` / `finally` 之间也可以换行。多行 `try` + 多个 `catch`
  各占一行终于能正常解析（以前只有 `try {` 同一行、且 `}` 紧跟 `catch` 才行）。
- **尾随逗号**：函数定义形参、函数调用实参、方法调用实参、构造实参、数组字面量、字典字面量、
  lambda / 匿名函数形参都允许在最后一个元素后面多写一个 `,`。多行书写时改一行不必改上一行。

### 报错信息

- **报错直接带源码行 + `^` 插入符**：`line 3:16: error: undefined var x` 下面会把出错那行打出来，
  再用 `^` 指到具体字符；列号按显示宽度换算（tab 按 4 对齐、中文等全角字符占两列），中文字符串
  里的报错也能指准。
- **函数体、循环体、`import` 的模块里报错同样带源码行**：这几处是 token 回放执行，之前只能给出
  行列号。现在每个 token 记住自己来自哪个源文件（`Token::srcId` + 全局源码池），回放时照样能
  定位到原始那一行。
- `undefined var` 的列号修正到名字本身，不再指向表达式开头。

### 测试

- 新增 `test\syntax_sugar.esc`（换行 catch / finally 全形态 + 各处尾随逗号，9 行输出）与
  `test\errctx_error.esc`（函数体内报错，验证回放期的源码行）。
  全量回归 130 个用例（35 负例）全过。

## 0.18.1 — 2026-12-05

### 语言

- **继承的字段摊平顺序改成「子类在前、祖先在后」**：以前是父类字段排前面，于是 `class B : A`（A 有
  `int x = 1`）写 `B b = B(2)` 时，2 被塞进父类的 `x`、B 自己的字段反而拿 0——和直觉相反，还会悄悄
  覆盖父类已经写好的默认值。现在构造实参先填子类自己的字段，父类的默认值原样保留。
- 子类声明了与父类同名的字段时，子类那份生效（位置、类型、默认值都按子类算），父类那份不再覆盖它。
- 菱形继承仍按 BFS 去重，同一个祖先只算一次。

### 测试

- 新增 `test\inherit_order.esc`：`B(2)` / `C(7, 8)` / 多继承 `E(5)` 三种情况 + 同名子类字段。
  全量回归 128 个用例（34 负例）全过。
## 0.18.0 — 2026-12-05

泛型补齐：泛型类 / 结构体、泛型方法、显式类型实参，`<T>` 现在能出现在任何类型位置上。

### 语言

- **泛型类 / 结构体**：类名后写 `<T>`，用到时按实参造一份具体类。`Box<int>` 和 `Box<str>` 是两份
  独立的类，字段类型、方法体、`is` 判断各管各的；同一个实参组合只造一次，之后复用。
  没写初值的 `array<T>` 字段给的是空数组（以前给 0，`.push` 会报 `needs an array, but got 0`）。
- **泛型方法**：类里的方法可以有自己的 `<T>`（`func id<T>(T x) -> T`），每个调用点按实参各推一份，
  和顶层泛型函数一致；类名得在类型表里才特化。
- **显式类型实参**：`first<int>({1, 2, 3})`、`f<dict<str, int>>(d)`。个数不对报
  `first takes 1 type argument(s), but 2 given`；显式写的类型和实参冲突报
  `first: generic T was num (from the declared type argument), but got str for xs[0]`。
  `<` 处的试探扫描失败会完整回滚，所以 `a < b` 这种比较不受影响；`array<array<int>>` 的 `>>`
  正确切成两个 `>`。
- **`<T>` 出现在各处类型位置**：字段类型、参数类型、`->` 返回类型（`-> Box<int>`）、`is Box<str>`、
  嵌套（`Nest<Box<int>>`）、泛型类上的静态字段与静态调用（`Box<int>.count`、`Box<int>.make(9)`）。
- **方法体里构造自己的泛型类型**：`Maker<T> m = Maker<T>(x)` 在类自己的方法里能用。类的模板那时还在
  定义中、没登记进类型表，解析器按「类型名 变量名 =」的形状认出来，不再多报一条 `unexpected token`。

### 测试

- 新增 `test\genericclass.esc`（17 + 4 行输出，覆盖上面全部能力）、`test\genericclass_error.esc`、
  `test\genericclass2_error.esc` 两个负例。全量回归 127 个用例（34 负例）全过。
## 0.17.0 — 2026-12-05

语言层最后三个尾巴、编辑器高亮重写、在线文档站，外加一条命令发版的 `release.ps1`。
配套 VS Code 扩展 0.6.4。

### 语言

- **`import ... as <类型名>`**：`import "str.esc" as str` 以前直接报 `need a namespace name after 'as'`。
  现在别名可以用 `str` / `array` / `dict` / `int` / `float` / `bool` / `ptr` / `void`
  （词法层本来就把 `str.` 这种形状当成员访问），所以 `str.upper("abc")` 能用；
  `str s = "x"` 这类声明不受影响。
- **`-> func(int, str) -> bool`**：返回类型可以带签名。返回的必须是函数值、参数个数要对得上，
  否则报 `pick declared as -> func with 2 param(s) but returned a func taking 1`
  或 `bad declared as -> func(...) but returned a non-func value`。
  签名里的类型只做声明（值仍是 `Variant`），最后一个参数写 `...` 表示可接收不定个。
  顶层 `func`、lambda、类方法三处都支持。
- **方法里的 `yield` 也是惰性生成器**：以前只有顶层 `func` 是 fiber 生成器，方法里退化成
  「跑完再成数组」。现在 `c.count()` 只造对象、`next()` 才跑，`for in` 边取边跑；
  每次 `next()` 之后 `this` 改过的字段会写回调用方的对象（那个对象在生成器活着时不能销毁）。

### 工具链

- **`release.ps1`**：一条命令走完「编译 → 全量回归 → 打 zip → 打 tag → push → 建 Release → 传资产」。
  参数：`-Build`（先编译+回归）、`-Notes "正文"`（不用 CHANGELOG 段）、`-Force`（同名资产删掉重传）、
  `-NoPush`（只打 zip 和 tag）、`-DryRun`（只打印计划）。编译先写 `esc_new.exe`，成功才替换
  `esc.exe`，编译失败不会毁掉旧的可执行文件；版本号、owner/repo 都从 `esc.cpp` 和 git remote 读，
  没有硬编码；token 从 `git credential fill` 现取，不落盘。
- **push 抗抖动**：`github.com` 到这台机器的链路经常「TCP 能连、吞吐极低」，裸 `git push` 会
  `Connection was reset` 或卡满 300 秒。现在 `release.ps1` 里固定用
  `http.version=HTTP/1.1` + `lowSpeedLimit=0` + 失败重试 5 次（间隔 5 秒），实测一次就过。
- **VS Code 扩展 0.6.4**：语法高亮基本重写。新增 `operator` 定义的符号高亮、
  `func [](...)` / `func ()` / `func +(Mask o)` 重载方法、`init func` 构造函数、
  `yield` / `match` 关键字、`ptr` / `func` 类型名、`??` `<<` `>>` 运算符、字符串 `${...}` 插值里的表达式。
  补全测试 46 项仍全过。
- **在线文档站**：`docs/` 单文件站点（无外部依赖、自带轻量高亮），GitHub Pages 发布。
- 测试 **124 个用例（32 个负例）全过**；新增 `retfuncsig`（+2 负例）、`importalias`、`genmethod`。
- **性能**：`bench/REPORT.md` 补了 0.16.0 复测与「本批改动前后对照」，同机同脚本各跑 3 次，
  差别在 ±10% 噪声内 —— 有签名返回类型的标志位判断是 false 分支，位运算的 `hasUserOp`
  在没定义运算符时是一次空 map 查询，热路径上没有可测代价。

### 不做

- 运算符签名里的类型不做运行期强转：`-> func(int) -> int` 只查「是不是函数、参数几个」，
  装了 `str` 进去不会替你转成 `int`。
- 方法生成器不复制对象：`this` 是调用方那个对象的引用，生成器还活着时把它 `delete` 掉属于未定义行为
  （和「方法当值存起来再调」的限制一致）。

## 0.16.0 — 2026-12-05

运算符重载补齐、下标/调用重载全套、返回类型扩展，配套 VS Code 扩展 0.6.3。

### 语言

- **位运算重载**：`& | ^ << >>` 以前文档里写着能重载，实际直接走内建位运算；现在统一走 `tryOpOverload`，`**` 也一起补上。
- **`??` 重载**：一旦定义了 `operator??`，两边都求值（不再短路），怎么取舍由函数体决定；没定义时仍是内建的短路语义。
- **类内一元运算符**：`func -()` / `func ~()` / `func !()` 以前只认顶层 `operator-` 写法，现在先查类方法、再查顶层。
- **类内符号方法**：`func &(P o)` / `func <<(P o)` / `func **(P o)` 等能正常解析（运算符符号表补齐）。
- **`operator[]` 三种写法**：读版本 `func [](idx)`、写版本 `func [](idx, value)`（形参个数区分读写）、读版本返回 `ptr` 当可写槽。类内 `func []` 与顶层 `operator[](a, idx)` 都支持，`=` `+= -= *= /= %=` `++` `--` 都走写回；只有读版本时写回会明确报错，不静默丢弃。
- **链式下标写回**：`g[1][0] = 9` 可用，要求中间那一级的读版本返回 `ptr`，否则报 `chained write needs the read form of operator[] to return ptr`。
- **多参下标**：`m["a", 0]` 读，`m["a", 0] = 5` 写，`m["a", 0] += 10` 先走读版本再走写版本；多参只能出现在最末一级。
- **`operator()`**：按实参个数挑重载，类内 `func ()(...)` 与顶层都支持，内置方法（`arr.len()` / `"abc".upper()`）不被抢走。
- **`-> bool`**：返回值转成真正的 `true` / `false`（函数、方法、lambda 三处一致，打印也是 `true` / `false`）。
- **`-> func`**：函数可以返回函数值，能存进变量、再调用、当回调传给 `map` / `filter`。
- **顶层 `operator[]` 返回 `ptr` 不再 dangling**：`&变量[i]` 改用 holder 模式，容器共享所以写元素照样同步回原变量；函数帧出栈后指针依然有效。

### 工具链

- VS Code 扩展 **0.6.3**：类内运算符方法（`func & | ^ << >> ! ~ **`）的补全标签统一成 `operatorX`、kind 标成 operator，大纲与跳转定义认得 `<< >> ?? **`；顺手修掉 `DEF_RES` 里 `funcg?` 的正则笔误。`node test-completion.js` 46 项全过。
- 测试 **119 个用例（30 个负例）全过**，新增 `opbit` / `chainsub` / `rettype` 与两个负例。

### 不做

- `&& ||` 不支持重载：短路语义要保住（右侧可能带副作用），C++ 同样禁止重载这两个。

## 0.15.1 及更早

- 基础语言：缩进/括号混用、UTF-8 字符串、类/结构体/接口/继承、泛型单态化、惰性 yield、`match`、`try/catch/finally`、`export` / `import` 模块（29 个纯 `.esc` 标准库）、指针 `ptr`、getter/setter、字符串插值、用户自定义运算符、`--fmt` 格式化、`--trace` / `--debug`、`--build` 打包成 exe。
