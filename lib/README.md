# EasyScript 标准库

全部是纯 `.esc` 脚本。

```esc
import "../lib/xxx.esc" as 别名     # 相对当前脚本
import "xxx.esc" as 别名            # 只给文件名：会自动搜 脚本目录/lib、exe目录/lib、../lib、$ESC_LIB
```

| 文件 | 说明 | 主要函数 |
|---|---|---|
| math.esc | 数学 | abs/min/max/clamp/sign/floor/ceil/round/sqrt/pow/gcd/lcm/fact/isPrime/hypot/dist/deg2rad/rad2deg/ln/log10/exp，常量 PI/E |
| array.esc | 数组 | range/range2/rangeStep/fill/avg/zip/uniq/first/last/take/drop/flatten/chunk/countIn/sumOf/minOf/maxOf |
| str.esc | 字符串 | repeat/join/upper/lower/trim/padLeft/padRight/splitLines/joinLines/capitalize/reverseStr/occurrences/isDigits/startsWith/endsWith/contains/toInt/toFloat/replaceAll/lineCount |
| io.esc | 文件 | readLines/writeLines/appendLine/countLines/exists/readAll/writeAll/appendAll |
| fmt.esc | 格式化 | fixed/comma/percent/humanSize/alignRight/alignLeft |
| rand.esc | 随机数（xorshift32） | seed/nextRaw/nextInt/nextIdx/nextBool/nextFloat/nextFloatRange/chance/nextGauss/pick/shuffle/sample/weighted/roll（状态用 ptr 传入）；另有免指针的 autoSeed/randInt/randBool/randFloat/randChance/randPick/randShuffle/randSample/randGauss |
| num.esc | 数论/进制 | isEven/isOdd/sumDigits/digits/toBase/fromBase/fib/fibList/primesUpTo/factors/isPerfect |
| algo.esc | 排序/查找 | bubbleSort/insertionSort/selectionSort/quickSort/mergeSort/binarySearch/lowerBound/indexOf |
| set.esc | 集合（数组实现） | toSet/setHas/setAdd/setRemove/setUnion/setIntersect/setDiff/isSubset/setEqual |
| dict.esc | 字典工具 | keySorted/getOr/pick/omit/invert/toPairs/fromPairs/mergeAll/countValues/hasAll |
| path.esc | 路径字符串 | basename/dirname/ext/stripExt/isAbs/joinPath/withExt |
| json.esc | JSON | encode/decode（支持对象、数组、字符串、数字、true/false/null 与转义） |
| csv.esc | CSV | parseLine/toLine/readCsv/writeCsv/toDicts |
| mat.esc | 矩阵 | shape/zeros/identity/transpose/matMul/matVec/trace/sumAll/scale/add/mul |
| time.esc | 时间日期 | pad2/dateOf/timeOf/stamp/weekdayName/today/nowStamp/duration/durationMs/yearOf/monthOf/dayOf/parseStamp |
| sys.esc | 环境与目录 | envOr/homeDir/tempDir/cwdPath/pathExists/listDir/listByExt/ensureDir/info/groupByExt |
| text.esc | 文本处理 | tpl/wordCount/countChar/wrap/truncate/slug/escapeHtml/unescapeHtml/center/table |
| stats.esc | 统计 | mean/sumOf/variance/stddev/median/mode/percentile/rangeOf/cov/corr/summarize |
| data.esc | 数据结构（函数式） | 栈(push/dropTop/top)、队列(enqueue/dropFront/front)、最小堆(heapPush/heapTop/heapDrop/heapSort)、并查集(ufNew/ufFind/ufUnion/countComponents) |
| stack.esc | 栈（class 版，可原地改） | newStack() → push/pop/peek/len/isEmpty/clear/toArray/toString |
| queue.esc | 队列（class 版） | newQueue() → push/pop/front/back/len/isEmpty/clear/toArray/toString |
| deque.esc | 双端队列 | newDeque() → pushFront/pushBack/popFront/popBack/front/back/get/len/isEmpty/clear/toArray/toString |
| heap.esc | 二叉堆 | newMinHeap()/newMaxHeap()/heapify(数组, 是否小顶) → push/pop/peek/len/isEmpty/clear/toArray/toString |
| bitset.esc | 位集合 | newBitSet(n) → set/clearBit/flip/get/reset/count/len/isEmpty/toArray/toString |
| list.esc | 动态列表 | newList()/listOf(数组) → push/pushAll/get/set/insertAt/removeAt/indexOf/has/first/last/len/isEmpty/clear/reverse/sort/join/slice/map/filter/toArray/toString |
| codec.esc | 编解码 | toBytes/fromBytes/base64Encode/base64Decode/hexEncode/hexDecode/hash32/hashHex/urlEncode/urlDecode/rleEncode/rleDecode |
| log.esc | 日志 | setLevel/setTag/debug/info/warn/error/infoKV/count/lines/clearLog |
| test.esc | 单元测试 | eq/ne/ok/notOK/near/contains/throws/total/failed/summary/reset |
| regex.esc | 正则 | test/fullMatch/find/findAll/replace/replaceFirst/split/groups/describe，常量 EMAIL/URL/IPV4/PHONE/DATE（底层是内置 reXxx，按字符匹配，中文算一个字符） |
| hash.esc | 校验和 / 摘要 | crc32/crc32Hex/adler32/adler32Hex/fnv1a32/fnv1a32Hex/fnv1a64/fnv1a64Hex/md5/sha1/sha256/hmacSha256（后三个走字节数组，三组标准向量都对）/toHex/rol32 |
| uuid.esc | 唯一 ID | v4()/isV4/short(n)/ordered()/timeOf(id)/base36(v,w)/hexOf（v4 版本位与变体位合规，ordered 同毫秒内单调） |
| store.esc | 一个 JSON 文件当键值库 | open(path) → pathOf/get(st,k,默认值)/set/has/keys/count/incr/pushItem/remove/merge/save/saveAs/drop（save 先写 .tmp 再改名） |
| table.esc | 表格（行列表） | fromRows/fromDicts/toDicts/headers/rows/count/colIndex/col/cell/copyOf/where/filter/sortBy(稳定，数字按数值比)/sumOf/avgOf/maxOf/minOf/groupCount/addColumn/toCsv/fromCsv |
| date.esc | 日期运算（儒略日实现，不依赖 time.esc） | isLeap/daysInMonth/jdnOf/fromJdn/partsOf/nowTs/todayTs/parseDate/strOf/stampOf/yearOf/monthOf/dayOf/hourOf/dayOfWeek(1=周一)/startOfDay/startOfMonth/endOfMonth/startOfWeek/addDays/addMonths(压月末)/dayOfYear/diffDays/diffParts/ago |
| ini.esc | INI 配置读写 | parse/parseFile/get/getInt/getBool/has/set/removeKey/sections/keysOf/encode/save（顶层键在 `""` 下；值含 `;` `#` `=` 或首尾空格时自动加引号，引号内支持 `\n` `\t` `\\`） |
| http.esc | HTTP 协议侧（解释器无 socket，不发真实请求） | parseUrl/buildUrl/queryEncode/queryDecode/parseQuery/buildQuery/formEncode/formDecode/statusText/buildRequest/parseRequest/parseResponse/header/parseSetCookie/cookieHeader/toCurl |
| zlib.esc | gzip / zlib 解压（纯净版 inflate） | gunzipText/gunzipArr/unzlibText/unzlibArr/gzipText/gzipArr/zlibText/zlibArr/crc32Arr/adler32Arr，支持 stored + fixed Huffman + dynamic Huffman 三种块 |
| window.esc | 原生窗口 + 2D 绘图（**只有 Windows 有真窗口**） | rgb/hex/open/close/closed/poll/clear/rect/line/thickLine/circle/text/flip/key/keyCode/mouseX/mouseY/mouseDown/click/width/height/time/fps，键码常量 K_ESC、K_A……；底层是内置 winXxx |
| game.esc | 游戏服务：精灵、碰撞、网格、计分、帧循环（依赖 window） | Sprite/Grid/Score/Timer（class 版）+ run(update,fps)/overlap/hitPoint/distance2/keyDir/dirDx/dirDy/oppositeDir/randomInt，方向常量 DIR_UP/DIR_RIGHT/DIR_DOWN/DIR_LEFT |
| cli.esc | 命令行参数解析 | parse(argv,spec)/scan/get/flag/has/posAt/ok/usage；spec 写 "port:i"（i/f/s/b/a 五种类型），支持 --k=v、--k v、-abc、-p8080、-- |
| term.esc | ANSI 终端样式 | red/green/yellow/blue/cyan/gray/bold/dim/underline/fg/bg/rgb/paint/wrap、bar/barFit/barColored/barCustom/spinner、hr/center/left/right/kv/heading/row/badge、okTag/warnTag/errTag/infoTag、clear/clearLine/moveTo/hideCursor/showCursor（控制序列走 `write`，不换行）、enable |
| graph.esc | 图算法（邻接表） | newGraph/fromEdges/addEdge/addEdgeW/vertexCount/edgeCount/degreeOf/neighborsOf、bfs/bfsPath/dfs/hasPath/dijkstra、topoSort/hasCycle、componentIds/components/componentCount、transpose/toString；图是 dict{"n","directed","adj","w"} |
| trie.esc | 前缀树 | newTrie/trieOf/insert/has/startsWith/completions/countPrefix/longestPrefix/remove/words/count/clear/toString（内部是「前缀表 + 词表」，语义同字典树） |
| lru.esc | LRU 缓存（class） | LRU(cap) → get/put/peek/has/remove/keys/oldest/newest/len/isEmpty/isFull/hitRate/stats/clear/toString |
| utf8.esc | UTF-8 与显示宽度 | chars/codes/fromCodes/charCount/charWidth/width/padRight/padLeft/center/truncWidth/wrapWidth/charAt/sliceChars/isAscii |
| net.esc | IPv4 地址运算 | toInt/fromInt/isValid/maskBits/mask/networkOf/network/broadcastOf/broadcast/hostCount/inCidr/isPrivate/isLoopback/isMulticast/isLinkLocal/isPublic/splitHostPort/isValidPort/portStr |
| xml.esc | 极简 XML | escape/unescape/parse/attr/textOf/find/findAll/tags/stringify；节点是 dict{tag,attrs,children,text} |
| iter.esc | 惰性迭代链（class） | Iter.of/range/range2/chars/keys/repeat → map/filter/take/drop/flatten/uniq/enumerate/zip → toArray/count/isEmpty/first/last/sum/join/each/some/every/reduce/min/max/groupBy/toDict |
| template.esc | 文本模板 | render(支持 {{a.b}}、{{x|upper/lower/trim/len/html/json}}、{% if %}…{% else %}…{% endif %}/{% if! %})、renderAll、lookup、truthy、htmlEscape |
| cache.esc | 带 TTL 的缓存（class） | Cache(ttl秒) → set/get/has/ttl/touch/remove/prune/size/keys/clear/getOr/stats/resetStats |
| semver.esc | 语义化版本 | parse/valid/strOf/cmp/gt/gte/lt/lte/eq、satisfies(支持 ^ ~ >= <= > < = * x||)、bump(major/minor/patch)、diffKind、sortVersions |
| pretty.esc | 结构化输出美化 | dump(单行)/show(缩进多行)/kvLines/treeLines(路径树)/tableRows(自动对齐)/summary |
| diff.esc | 文本差异（逐行 LCS） | ops/changed/unified/stats/ratio/same/commonEnds；unified 输出 @@ 头，和 git diff 格式一致 |
| toml.esc | TOML 解析（常用子集） | parse/parseFile/parseValue/strOf；支持 # 注释、[table]、[a.b]、字符串（含转义）、整数/浮点/bool、同行数组、内联表；不支持 [[数组表]] 和跨行数组 |
| cron.esc | cron 表达式 | parse/valid/matches/next/nextN/describe；5 段（分 时 日 月 周）或 6 段（带秒），支持 * a a-b a-b/n */n a,b，周 0/7 都是周日，日与周同时限定时取「或」 |

## 用法示例

```esc
import "../lib/math.esc" as m
import "../lib/fmt.esc" as f
import "../lib/json.esc" as json
import "../lib/rand.esc" as rnd
import "stats.esc" as stats

print(m.sqrt(16.0), f.fixed(3.14159, 2))
print(stats.mean({1, 2, 3}), stats.stddev({1, 2, 3}))

int st = 1
rnd.seed(&st, 42)
print(rnd.nextInt(&st, 1, 100))

dict d = json.decode("{\"a\": [1, 2], \"b\": \"x\"}")
print(d, json.encode(d))
```

## 0.60.0 新增的十个库

```esc
# 命令行参数：spec 里 i=整数 f=浮点 s=字符串 b=开关 a=可重复
import "cli.esc" as cli
dict p = cli.parse(args, {"port:i", "verbose:b", "include:a"})
int port = cli.get(p, "port", 8080)
array rest = p["pos"]
if cli.ok(p) == 0 { print(p["error"]) }

# 终端样式（输出被重定向时先 term.enable(0)）
import "term.esc" as term
print(term.bold("构建"), term.green("成功"), term.bar(0.75, 20))

# 图
import "graph.esc" as graph
dict g = graph.fromEdges(4, {{0, 1, 5}, {0, 2, 1}, {2, 1, 1}, {1, 3, 2}}, 1)
print(graph.dijkstra(g, 0), graph.topoSort(g), graph.hasCycle(g))

# 前缀树（自动补全）
import "trie.esc" as trie
dict t = trie.trieOf({"cat", "car", "card", "dog"})
print(trie.completions(t, "ca", 10))    # [car, card, cat]

# LRU 缓存
import "lru.esc" as lru
let cache = LRU(2)
cache.put("a", 1)
cache.put("b", 2)
cache.get("a")
cache.put("c", 3)
print(cache.keys())                     # [a, c]，b 被淘汰
print(cache.stats())

# 版本号
import "semver.esc" as semver
print(semver.satisfies("1.4.2", "^1.2.0"), semver.bump("1.2.3", "minor"))

# 结构化输出
import "pretty.esc" as pretty
print(pretty.show({"name": "esc", "tags": {1, 2}}, 0))
print(pretty.tableRows({{"名", "值"}, {"a", "1"}}))

# 文本 diff
import "diff.esc" as diff
print(diff.unified("a\nb", "a\nB", "old.txt", "new.txt", 3))

# TOML
import "toml.esc" as toml
dict cfg = toml.parse("title = \"demo\"\n[db]\nport = 5432")

# cron
import "cron.esc" as cron
print(timeParts(cron.next("0 9 * * 1-5", now())))
```

## 两套容器的区别

`data.esc` 是**函数式**的：容器用数组表示，每个操作都返回新数组，要接回来写
`s = data.push(s, x)`；适合纯函数流程、传参不改调用方。

`stack.esc` / `queue.esc` / `deque.esc` / `heap.esc` / `bitset.esc` / `list.esc`
是**对象式**的：`newXxx()` 造对象，方法原地改自己的字段，直接 `s.push(x)` 即可。

```esc
import "stack.esc" as stack
import "heap.esc" as heap
import "bitset.esc" as bs

let s = stack.newStack()
s.push(1)
s.push(2)
print(s.pop(), s.len(), s.isEmpty())

let h = heap.newMinHeap()          # 小顶堆；newMaxHeap() 是大顶堆
h.push(5)
h.push(1)
print(h.peek(), h.pop())           # 1 1

let b = bs.newBitSet(64)
b.set(3)
b.set(9)
print(b.count(), b.get(3), b.toArray())
```

空容器上 `pop()/peek()/front()/back()` 返回 `null`，不报错；越界的
`get/set/insertAt/removeAt` 静默忽略或返回 `null`。

## 窗口与游戏（仅 Windows）

`window.esc` / `game.esc` 是这套库里唯一碰硬件的两个：底层内置 `win*` 走 Win32 + GDI，开一个真窗口。

```esc
import "window.esc" as window
import "game.esc" as game

if window.open("demo", 480, 480) == 0 { exit(1) }
Sprite s = Sprite(50, 50, 32, 32, window.rgb(0, 200, 120))
s.setSpeed(3, 2)
game.run(func() {
    window.clear(0x0C0E14)
    s.moveClamped(window.width(), window.height())
    s.draw()
}, 60)
```

**非 Windows 平台**上 `open()` 返回 0，其余窗口函数是空实现，不会报错；CI 的 macOS / Linux job 因此照常能编译和跑回归。

画图都是先画后台缓冲、`flip()` 才上屏；`poll()` 要每帧调一次，否则窗口不响应（拖动、关闭都会卡）。
`clear/rect/line/text/flip` 这些是 `-> void`，在循环里裸调不会往终端刷返回值。

## 写库时要注意的几条

1. **数组/字典是值语义**：函数里改参数只是改副本。要么返回新容器（`s = data.push(s, x)`），
   要么用 `ptr` 取地址。`data`、`set`、`dict` 这几个库都是「操作返回新值」风格。
2. **模块级变量和常量现在对模块内的函数可见了**，函数里能直接读 `BASE`、写计数器
   （`T_TOTAL = T_TOTAL + 1` 会落到模块变量上）。
3. **前向引用已支持**：函数体里调用本文件后面定义的函数没问题，互相递归也可以。
4. **跨模块同名函数互不干扰**：模块里的函数按「模块路径#名字」注册，
   `sys.info` 和 `log.info` 可以共存。
5. `bool` 不是合法类型名，要写 `int`；`Variant` 也不能当类型名，用 `var`。
6. 声明语句会强制建局部变量（`float m = ...` 不会覆盖模块级的 `m`）。

参考用例：`test/lib.esc`、`test/lib2.esc`、`test/libmodules.esc`（time/sys/text/stats/data/codec/log/test 一次验收）、`test/containers.esc`（六个容器）。
