// EasyScript (esc) 语言支持：
//   · 诊断 —— 打开/保存/打字（防抖 500ms，写临时文件）跑 `esc --check`，把 line L:C: error: ... 变成波浪线
//   · 补全 —— 关键字 / 内建函数 / 本文件符号 / lib 模块名
//             + `alias.` 与裸 import 模块名 → 模块导出
//             + `obj.` → 按声明类型列出类的字段、方法、getter/setter（含继承来的）
//             + `this.` / `super.` → 当前类（或父类）成员
//   · 格式化 —— Shift+Alt+F 调 `esc --fmt`
//   · 跳转定义 / 悬停 —— 在本文档和同 workspace 的 .esc 里按名字找定义
//   · 文档大纲 —— func / class / struct / enum / namespace / 变量
//   · 调试 —— 在终端里用当前行当断点起 `esc --debug`
const vscode = require('vscode');
const cp = require('child_process');
const path = require('path');
const fs = require('fs');
const os = require('os');

const KEYWORDS = [
  'func', 'return', 'if', 'elif', 'else', 'while', 'until', 'do', 'for', 'foreach', 'in', 'step',
  'break', 'continue', 'switch', 'case', 'default', 'fallthrough', 'match', 'when', 'yield', 'pass',
  'try', 'catch', 'finally', 'throw', 'defer', 'label', 'goto',
  'let', 'var', 'any', 'int', 'float', 'bool', 'str', 'string', 'chr', 'array', 'dict', 'ptr', 'void', 'const', 'funcref',
  'class', 'struct', 'enum', 'interface', 'abstract', 'private', 'protected', 'public', 'static',
  'override', 'super', 'this', 'init', 'get', 'set', 'extends',
  'namespace', 'import', 'as', 'using', 'replace', 'global', 'export', 'operator', 'input',
  'async', 'await',
  'null', 'true', 'false', 'and', 'or', 'not', 'is'
];

// 0.54.0 的装饰器：写在 func 前面，@ 开头
const DECORATORS = ['@memo', '@deprecated'];

// 关键字的一句话说明：补全列表里显示在右侧，hover 时显示卡片
const KEYWORD_DOCS = {
  'func': '定义函数：func add(int a, int b) -> int { ... }',
  'return': '从函数返回值：return x',
  'if': '条件：if 条件: / if 条件 { ... }',
  'elif': 'else if 的写法：elif 条件:',
  'else': 'else 分支，跟在 if / while / for 后面',
  'while': '当型循环：while 条件:',
  'until': '反向循环：until 条件: （条件为假就一直转，等价 while !条件）',
  'do': '直到型循环：do { ... } while 条件',
  'for': '计数循环：for i = 0 .. 10 或 for i = 0 .. 10:2',
  'foreach': '遍历：foreach x in 集合: （集合里的每个元素依次给 x）',
  'in': 'foreach 里连接变量与集合；也可用在成员判断',
  'step': 'for 的步长写法：for i = 0 .. 10:2',
  'break': '跳出当前循环',
  'continue': '跳过本轮，进下一轮',
  'switch': '多分支：switch 值 { case ... }',
  'case': 'switch 的一个分支：case 值:',
  'default': 'switch 的兜底分支：default:',
  'fallthrough': '在 switch 里继续执行下一个 case',
  'match': '匹配表达式：match x { ... }',
  'when': 'switch / match 的附加条件守卫：case 1 when x > 0:',
  'yield': '从函数（生成器）产出值',
  'async': '异步函数前缀：async func load() { ... }（当前与同步执行等价，真并发用 thread）',
  'await': '等待异步函数结果：await load()（当前同步求值）',
  'pass': '空语句占位，什么都不做',
  'try': '异常处理：try { ... } catch e { ... }',
  'catch': '捕获异常，可选接收异常对象',
  'finally': '无论是否出错都执行的收尾块',
  'throw': '抛出异常：throw Error("消息")',
  'defer': '延迟到当前块结束时执行（defer print(1) 或 defer { ... }）',
  'label': '标签：label 名字: 定义一个跳转落点，配合 goto 用',
  'goto': '跳到同一块或外层块里的标签：goto 名字',
  'let': '声明变量，类型由右值推断',
  'var': '声明变量，类型由右值推断',
  'any': '动态类型：any x = 5 之后能换成别的类型；参数/返回写 any 表示不检查类型',
  'int': '整数类型',
  'float': '浮点数类型',
  'bool': '布尔类型（true / false）',
  'str': '字符串类型',
  'string': 'str 的类型别名，两者完全等价',
  'chr': '单个字符类型',
  'array': '动态数组：array<int> a',
  'dict': '字典：dict<string, int> d',
  'ptr': '指针类型',
  'void': '无返回值：func f() -> void',
  'const': '常量声明：const PI = 3.14',
  'funcref': '函数值类型：funcref cb = f',
  'class': '类，可以有方法、继承：class A extends B { ... }',
  'struct': '结构体，纯数据，不能被继承',
  'enum': '枚举：enum Color { RED, GREEN }',
  'interface': '接口，只声明方法签名',
  'abstract': '抽象类 / 抽象方法，需要子类实现',
  'private': '只在本类内可见',
  'protected': '本类与子类可见',
  'public': '对外可见（默认）',
  'static': '属于类本身，不属于实例',
  'override': '标记这是重写父类的方法',
  'super': '访问父类成员或方法：super.f(...)',
  'this': '当前实例',
  'init': '构造函数：init(参数列表) { ... }',
  'get': '属性读取器：get name() -> str',
  'set': '属性写入器：set name(str v)',
  'extends': '继承父类：class A extends B { ... }',
  'namespace': '命名空间：namespace io { ... }',
  'import': '导入模块：import lib/str.esc',
  'as': '起别名：import lib/str.esc as s',
  'using': '局部引入：using namespace xxx',
  'replace': 'using 的替换写法',
  'global': '声明全局变量',
  'export': '控制导出：export func / export const',
  'operator': '运算符重载：operator+(P a, P b) -> P',
  'input': '读一行输入：input()',
  'null': '空值',
  'true': '真',
  'false': '假',
  'and': '逻辑与，等价于 &&',
  'or': '逻辑或，等价于 ||',
  'not': '逻辑非，等价于 !',
  'is': '类型判断：x is Point'
};

const BUILTINS = [
  'abs', 'appendFile', 'assert', 'ceil', 'chr', 'cwd', 'enumerate', 'errorInfo', 'exists', 'exit',
  'false', 'fileSize', 'find', 'float', 'floor', 'format', 'get', 'getenv', 'import', 'int', 'isDir',
  'isFile', 'join', 'lastError', 'len', 'lower', 'makeTime', 'max', 'min', 'mkdir', 'now', 'nowMs',
  'ord', 'panic', 'pow', 'print', 'rand', 'randInt', 'range', 'readDir', 'readText', 'reFind',
  'reFindAll', 'reFullMatch', 'reGroups', 'reMatch', 'removeFile', 'renameFile', 'replace',
  'reReplace', 'reReplaceFirst', 'reSplit', 'round', 'set', 'sleep', 'sorted', 'split', 'sqrt',
  'sin', 'cos', 'tan', 'asin', 'acos', 'atan', 'atan2', 'hypot',
  'ln', 'log', 'log2', 'log10', 'exp', 'cbrt',
  'factorial', 'fac', 'gcd', 'decimal', 'dec', 'limit', 'lcm', 'comb', 'binom', 'perm', 'isPrime', 'nextPrime',
  'stackTrace', 'str', 'substr', 'timeParts', 'trim', 'type', 'typeof', 'upper', 'writeFile', 'zip',
  'winSupported', 'winOpen', 'winClose', 'winClosed', 'winPoll', 'winTitle', 'winClear', 'winRect', 'winLine',
  'winCircle', 'winText', 'winFlip', 'winKey', 'winMouseX', 'winMouseY', 'winMouseDown', 'winClick',
  'winWidth', 'winHeight', 'winTime', 'winFps'
];

const LIB_MODULES = [
  'algo', 'array', 'bitset', 'cli', 'codec', 'cron', 'csv', 'data', 'date', 'deque', 'diff', 'dict',
  'fmt', 'game', 'graph', 'hash', 'heap', 'ini', 'io', 'json', 'list', 'log', 'lru', 'mat', 'math',
  'num', 'path', 'pretty', 'queue', 'rand', 'regex', 'semver', 'set', 'stack', 'stats', 'store',
  'str', 'sys', 'table', 'term', 'test', 'text', 'time', 'toml', 'trie', 'uuid', 'window'
];

// 内建容器的方法签名：array / string / dict 变量敲 . 之后直接给这些
// （以前这几个全是空的，因为 varTypes 只认自己声明的类）
const BUILTIN_METHOD_SIGS = {
  array: [
    'push(v) -> int', 'pop()', 'insert(i, v)', 'remove(i)', 'sort(cmp?)', 'rsort()', 'reverse()',
    'clear()', 'len() -> int', 'size() -> int', 'count(v?) -> int', 'contains(v) -> bool',
    'index(v) -> int', 'indexOf(v) -> int', 'slice(st, en?) -> array', 'concat(x) -> array',
    'join(sep) -> string', 'sum()', 'min()', 'max()', 'first()', 'last()', 'clone() -> array',
    'unique() -> array', 'find(v|fn)', 'findIndex(v|fn) -> int', 'every(fn) -> bool',
    'some(fn) -> bool', 'sorted(cmp?) -> array', 'rsorted(cmp?) -> array', 'reversed() -> array',
    'map(fn) -> array', 'filter(fn) -> array', 'each(fn)', 'forEach(fn)',
    'reduce(fn, init?)', 'avg()', 'maxBy(fn)', 'minBy(fn)', 'flat(d?) -> array',
    'flatMap(fn) -> array', 'chunk(n) -> array', 'fill(v)', 'shuffle()', 'removeIf(fn) -> int',
    'splice(i, n) -> array', 'findLast(fn)', 'findLastIndex(fn) -> int', 'groupBy(fn) -> dict',
    'length'
  ],
  string: [
    'len() -> int', 'size() -> int', 'upper() -> string', 'lower() -> string',
    'toUpper() -> string', 'toLower() -> string', 'trim() -> string', 'ltrim() -> string',
    'rtrim() -> string', 'trimLeft() -> string', 'trimRight() -> string',
    'contains(x) -> bool', 'has(x) -> bool', 'find(x) -> int', 'index(x) -> int',
    'indexOf(x) -> int', 'reverse() -> string', 'startsWith(x) -> bool', 'endsWith(x) -> bool',
    'replace(a, b) -> string', 'replaceAll(a, b) -> string', 'repeat(n) -> string',
    'substr(st, n?) -> string', 'slice(st, en?) -> string', 'substring(st, en?) -> string',
    'at(i) -> string', 'charAt(i) -> string', 'char(i) -> string', 'split(sep) -> array',
    'chars() -> array', 'lines() -> array', 'splitLines() -> array', 'count(x?) -> int',
    'toInt() -> int', 'toFloat() -> float', 'padLeft(n, s) -> string', 'padStart(n, s) -> string',
    'padRight(n, s) -> string', 'padEnd(n, s) -> string', 'capitalize() -> string',
    'title() -> string', 'byteLen() -> int', 'charCodeAt(i) -> int',
    'codePointAt(i) -> int', 'ord(i) -> int', 'length'
  ],
  dict: [
    'len() -> int', 'size() -> int', 'count() -> int', 'keys() -> array', 'values() -> array',
    'items() -> array', 'has(k) -> bool', 'contains(k) -> bool', 'get(k, def?)',
    'set(k, v)', 'remove(k)', 'delete(k)', 'clear()', 'merge(d) -> int', 'map(fn) -> array',
    'filter(fn) -> dict', 'forEach(fn)', 'each(fn)', 'invert() -> dict', 'pick(keys) -> dict',
    'omit(keys) -> dict', 'clone() -> dict', 'name(v)', 'keyOf(v)', 'value(k)', 'length'
  ]
};

// 类型名归一：str → string，array<T> → array …
function normalizeTypeName(t) {
  const base = String(t || '').replace(/<.*$/, '').trim();
  if (base === 'str' || base === 'string') return 'string';
  if (base === 'array' || base === 'dict') return base;
  return base;
}

// 内建类型的方法项（不是内建类型就空数组）
function builtinMembersOf(type) {
  const sigs = BUILTIN_METHOD_SIGS[normalizeTypeName(type)];
  if (!sigs) return [];
  const out = [];
  for (const s of sigs) {
    const par = s.indexOf('(');
    out.push({
      name: par < 0 ? s : s.slice(0, par),
      kind: par < 0 ? 'field' : 'method',
      detail: par < 0 ? 'field' : 'func ' + s,
      from: normalizeTypeName(type)
    });
  }
  return out;
}

let diagCol;

// ---------------- 文本小工具 ----------------
// 去掉 # 注释（# 在字符串里不算）
function stripComment(line) {
  let inStr = false, q = 0;
  for (let i = 0; i < line.length; i++) {
    const c = line[i];
    if (inStr) {
      if (c === '\\') { i++; continue; }
      if (c === q) inStr = false;
      continue;
    }
    if (c === '"' || c === "'") { inStr = true; q = c; continue; }
    if (c === '#') return line.slice(0, i);
  }
  return line;
}

// 去掉注释、把字符串内容清空：只用来数括号 / 判断结构
function stripCode(line) {
  let out = '', i = 0;
  const s = stripComment(line);
  while (i < s.length) {
    const c = s[i];
    if (c === '"' || c === "'") {
      const q = c; i++;
      while (i < s.length) {
        if (s[i] === '\\') { i += 2; continue; }
        if (s[i] === q) { i++; break; }
        i++;
      }
      out += '""';
      continue;
    }
    out += c;
    i++;
  }
  return out;
}

// ---------------- import 别名 → 模块导出 ----------------
// import "lib/json.esc" as j  →  打 j. 时补全 json.esc 里导出的符号
// import lib/json.esc        →  模块名 json 也能当命名空间用（和 esc 的解释器一致）
const exportCache = new Map();

function parseImportLine(text) {
  const m = text.match(/^\s*import\s+(?:"([^"]+)"|'([^']+)'|([^\s#;]+))(?:\s+as\s+([A-Za-z_]\w*))?/);
  if (!m) return null;
  return { raw: (m[1] || m[2] || m[3] || '').trim(), alias: m[4] || '' };
}

// ~/.esc/pkg（esc --add 装的包）
function pkgRootDir() {
  const home = os.homedir ? os.homedir() : (process.env.USERPROFILE || process.env.HOME || '');
  return home ? path.join(home, '.esc', 'pkg') : '';
}

// import "pkg:名字[/子路径][@版本]" → ~/.esc/pkg/<名字>/<版本>/ 里的文件（和 esc 的 resolvePkgImport 一致）
function resolvePkgFile(raw) {
  const rest = raw.replace(/\\/g, '/').slice(4).replace(/^\/+/, '');
  const segs = rest.split('/');
  let name = (segs[0] || '').split('@')[0];
  if (!name) return null;
  const sub = segs.slice(1).join('/').split('@')[0];
  const base = path.join(pkgRootDir(), name);
  let vers = [];
  try {
    vers = fs.readdirSync(base).filter(v => { try { return fs.statSync(path.join(base, v)).isDirectory(); } catch (e) { return false; } });
  } catch (e) { return null; }
  vers.sort((a, b) => (a === 'latest' ? -1 : b === 'latest' ? 1 : a < b ? 1 : -1));
  const rel = sub || (name + '.esc');
  for (const v of vers) {
    for (const c of [rel, rel + '.esc', path.join('lib', rel), path.join('lib', rel + '.esc'), path.join('src', rel), path.join('src', rel + '.esc')]) {
      const f = path.join(base, v, c);
      try { if (fs.existsSync(f) && fs.statSync(f).isFile()) return f; } catch (e) { }
    }
  }
  return null;
}

// 路径规则跟 esc 一致：绝对路径直接认；pkg: 走 ~/.esc/pkg；否则依次试 workspace 根、当前文件目录
// 及其往上几级、解释器附近、~/.esc 与 ~/.esc/lib，以及各自的 lib/
function resolveImportFile(doc, raw) {
  if (!raw) return null;
  const norm = raw.replace(/\\/g, '/');
  if (/^pkg:/i.test(norm.trim())) return resolvePkgFile(norm.trim());
  const roots = [];
  for (const f of vscode.workspace.workspaceFolders || []) roots.push(f.uri.fsPath);
  // 当前文件目录 + 往上 5 级：脚本在 test/、examples/ 这类子目录里也能找到仓库根的 lib/
  let d = path.dirname(doc.uri.fsPath);
  for (let up = 0; up < 6 && d; up++) {
    roots.push(d);
    const parent = path.dirname(d);
    if (!parent || parent === d) break;
    d = parent;
  }
  // 解释器附近和用户级库目录：工作区不在仓库根时（比如只打开了脚本目录），靠这两处找到 lib/
  const exe = escExe();
  if (exe && path.isAbsolute(exe)) {
    const d2 = path.dirname(exe);
    roots.push(d2);
    roots.push(path.dirname(d2));
  }
  const home = os.homedir ? os.homedir() : (process.env.USERPROFILE || process.env.HOME || '');
  if (home) {
    roots.push(path.join(home, '.esc'));
    roots.push(path.join(home, '.esc', 'lib'));
  }
  const cands = [];
  if (path.isAbsolute(norm)) cands.push(norm);
  else for (const r of roots) { cands.push(path.join(r, norm)); cands.push(path.join(r, 'lib', norm)); }
  for (const c of cands) {
    for (const f of [c, c + '.esc']) {
      try { if (fs.existsSync(f) && fs.statSync(f).isFile()) return f; } catch (e) { }
    }
  }
  return null;
}

// 一个模块文件对应的命名空间名（文件名去掉 .esc；pkg: 取包名/子路径末段）
function moduleNameOf(raw) {
  if (!raw) return '';
  const s = raw.replace(/\\/g, '/').trim();
  if (/^pkg:/i.test(s)) {
    const tail = s.slice(4).split('/').filter(Boolean).pop() || '';
    return tail.split('@')[0].replace(/\.esc$/i, '');
  }
  return path.basename(s).replace(/\.esc$/i, '');
}

// 一个 .esc 文件里「顶层」的定义（缩进为 0 的才算）
function scanTopLevel(lines) {
  const out = [];
  for (let i = 0; i < lines.length; i++) {
    const line = lines[i];
    if (!line.trim() || /^\s*#/.test(line)) continue;
    if (/^[\s]/.test(line)) continue;
    const code = line.replace(/#.*$/, '').trim();
    const exported = /^export\s/.test(code);
    let m;
    if ((m = code.match(/^(?:export\s+)?(?:static\s+|private\s+|abstract\s+|override\s+)*func\s+([A-Za-z_]\w*)/))) { out.push({ name: m[1], kind: 'func', detail: code, exported }); continue; }
    if ((m = code.match(/^(?:export\s+)?(?:abstract\s+)?(?:class|struct|interface)\s+([A-Za-z_]\w*)/))) { out.push({ name: m[1], kind: 'class', detail: code, exported }); continue; }
    if ((m = code.match(/^(?:export\s+)?enum\s+([A-Za-z_]\w*)/))) { out.push({ name: m[1], kind: 'enum', detail: code, exported }); continue; }
    if ((m = code.match(/^namespace\s+([A-Za-z_][\w.]*)/))) { out.push({ name: m[1], kind: 'namespace', detail: code, exported }); continue; }
    // 顶层运算符重载：operator+ / operator%% / operator[] / operator()
    if ((m = code.match(/^operator\s*(\[\s*\]|\(\s*\))\s*\(/))) { out.push({ name: 'operator' + m[1].replace(/\s+/g, ''), kind: 'operator', detail: code, exported }); continue; }
    if ((m = code.match(/^operator\s*([-+*/%<>=!&|^~?@$]{1,4})\s*\(/))) { out.push({ name: 'operator' + m[1], kind: 'operator', detail: code, exported }); continue; }
    if ((m = code.match(/^(?:export\s+)?const\s+(?:[A-Za-z_]\w*\s+)?([A-Za-z_]\w*)\s*=/))) { out.push({ name: m[1], kind: 'const', detail: code, exported }); continue; }
    if ((m = code.match(/^(?:export\s+)?(?:global\s+)?(?:var|let|int|float|bool|str|string|chr|array|dict|ptr)\s+([A-Za-z_]\w*)/))) { out.push({ name: m[1], kind: 'var', detail: code, exported }); continue; }
  }
  return out;
}

function moduleExports(file) {
  let st;
  try { st = fs.statSync(file); } catch (e) { return []; }
  const hit = exportCache.get(file);
  if (hit && hit.mtime === st.mtimeMs) return hit.list;
  let text = '';
  try { text = fs.readFileSync(file, 'utf8'); } catch (e) { return []; }
  const all = scanTopLevel(text.split(/\r?\n/));
  // 模块写了 export 就只公开 export 的那部分（和 esc 的 moduleHasExports 一致）；
  // 没写 export 时按约定跳过 `_` 开头的内部名字，免得补全里全是 _helper
  const list = all.some(s => s.exported) ? all.filter(s => s.exported) : all.filter(s => s.name[0] !== '_');
  exportCache.set(file, { mtime: st.mtimeMs, list });
  return list;
}

// ---------------- 类 / 结构体：字段、方法、getter/setter、继承 ----------------
const classCache = new Map();   // file -> { mtime, classes }

// 把一段源码里的 class / struct / interface 解析成 { name, bases, fields, methods, start, end }
function parseClasses(lines) {
  const map = new Map();
  for (let i = 0; i < lines.length; i++) {
    const m = lines[i].match(/^\s*(?:export\s+)?(?:(?:abstract|private|public|protected|static|override|final)\s+)*(class|struct|interface)\s+([A-Za-z_]\w*)\s*(?::\s*([^{\n]+?))?\s*\{/);
    if (!m) continue;
    const cls = { name: m[2], kind: m[1], bases: [], fields: [], methods: [], start: i, end: i };
    if (m[3]) cls.bases = m[3].split(',').map(s => s.trim()).filter(Boolean);
    let depth = 0, started = false;
    for (let j = i; j < lines.length; j++) {
      const code = stripCode(lines[j]);
      const depthBefore = depth;
      for (let k = 0; k < code.length; k++) {
        if (code[k] === '{') depth++;
        else if (code[k] === '}') depth--;
      }
      if (!started) {
        if (depth > 0) { started = true; cls.end = j; }
        continue;
      }
      if (depthBefore === 1) addMember(cls, lines[j]);
      cls.end = j;
      if (depth <= 0) break;
    }
    map.set(cls.name, cls);
  }
  return map;
}

function addMember(cls, raw) {
  const line = stripComment(raw).trim();
  if (!line || line.startsWith('#')) return;
  let m;
  if (/^init\s+func\s*\(/.test(line)) {
    cls.methods.push({ name: 'init', kind: 'init', detail: line, isStatic: false });
    return;
  }
  // func get x / func set x（属性）
  if ((m = line.match(/^(?:private\s+|public\s+|protected\s+|static\s+|override\s+)*func\s+(get|set)\s+([A-Za-z_]\w*)\s*\(/))) {
    cls.methods.push({ name: m[2], kind: m[1] === 'get' ? 'getter' : 'setter', detail: line, isStatic: /\bstatic\b/.test(line) });
    return;
  }
  // func [](int i) / func ()(int x)：下标 / 调用运算符（左操作数是 this）
  if ((m = line.match(/^(?:private\s+|public\s+|protected\s+|static\s+|abstract\s+|override\s+)*func\s*\[\s*\]\s*\(/))) {
    cls.methods.push({ name: '[]', kind: 'operator', detail: line, isStatic: /\bstatic\b/.test(line) });
    return;
  }
  if ((m = line.match(/^(?:private\s+|public\s+|protected\s+|static\s+|abstract\s+|override\s+)*func\s*\(\s*\)\s*\(/))) {
    cls.methods.push({ name: '()', kind: 'operator', detail: line, isStatic: /\bstatic\b/.test(line) });
    return;
  }
  // func name(...) / func +(P o)（运算符方法：+ - * / % ** & | ^ << >> ~ ! == != < > <= >= ??）
  if ((m = line.match(/^(?:private\s+|public\s+|protected\s+|static\s+|abstract\s+|override\s+)*func\s+([A-Za-z_]\w*|[-+*/%<>=!&|^~?@$]{1,4})\s*\(/))) {
    const nm = m[1];
    const isOp = !/^[A-Za-z_]\w*$/.test(nm);
    cls.methods.push({ name: nm, kind: isOp ? 'operator' : 'method', detail: line, isStatic: /\bstatic\b/.test(line) });
    return;
  }
  // 字段：类型 名字 [= 默认值]
  if ((m = line.match(/^(?:private\s+|public\s+|protected\s+|static\s+|const\s+)*([A-Za-z_]\w*)\s+([A-Za-z_]\w*)\s*(?:=|$)/))) {
    cls.fields.push({ name: m[2], type: m[1], detail: line, isStatic: /\bstatic\b/.test(line) });
  }
}

function classesOfFile(file) {
  let st;
  try { st = fs.statSync(file); } catch (e) { return new Map(); }
  const hit = classCache.get(file);
  if (hit && hit.mtime === st.mtimeMs) return hit.classes;
  let text = '';
  try { text = fs.readFileSync(file, 'utf8'); } catch (e) { return new Map(); }
  const classes = parseClasses(text.split(/\r?\n/));
  classCache.set(file, { mtime: st.mtimeMs, classes });
  return classes;
}

// 本文档 + 它 import 的那些文件里的类，合成一张表
function collectClasses(doc) {
  const all = new Map();
  const own = parseClasses(lineTexts(doc));
  for (const [k, v] of own) all.set(k, v);
  for (let i = 0; i < doc.lineCount; i++) {
    const imp = parseImportLine(doc.lineAt(i).text);
    if (!imp) continue;
    const file = resolveImportFile(doc, imp.raw);
    if (!file) continue;
    for (const [k, v] of classesOfFile(file)) if (!all.has(k)) all.set(k, v);
  }
  return all;
}

function lineTexts(doc) {
  const out = [];
  for (let i = 0; i < doc.lineCount; i++) out.push(doc.lineAt(i).text);
  return out;
}

// 类的全部成员（沿着 bases 递归，自己在前）；array / string / dict 走内建方法表
function membersOf(name, classes, seen) {
  const builtin = builtinMembersOf(name);
  if (builtin.length) return builtin;
  seen = seen || new Set();
  if (seen.has(name)) return [];
  seen.add(name);
  const cls = classes.get(name);
  if (!cls) return [];
  const out = [];
  for (const b of cls.bases) for (const m of membersOf(b, classes, seen)) out.push(Object.assign({}, m, { from: b }));
  for (const f of cls.fields) out.push(Object.assign({ kind: 'field' }, f, { from: name }));
  for (const m of cls.methods) out.push(Object.assign({}, m, { from: name }));
  return out;
}

// 光标落在哪个类里（this. / super. 用）
function enclosingClass(classes, line) {
  for (const cls of classes.values()) if (line >= cls.start && line <= cls.end) return cls;
  return null;
}

// 变量 / 参数名 → 类型名（只看声明，够补全用了）
// 认三种：自己声明的 class/struct、内建容器（array/dict/string）、基础类型（int/float/bool）
function varTypes(doc, classes) {
  const map = new Map();
  // 先收一遍函数的返回类型：var p = getPoint() 靠这个推出来是 Point
  const fnRet = new Map();
  for (let i = 0; i < doc.lineCount; i++) {
    const line = stripComment(doc.lineAt(i).text);
    const m = line.match(/^\s*(?:export\s+)?(?:static\s+|private\s+|abstract\s+|override\s+)*func\s+([A-Za-z_]\w*)\s*\([^)]*\)\s*->\s*([A-Za-z_]\w*)/);
    if (m) fnRet.set(m[1], m[2]);
  }
  const put = (v, t) => {
    if (!v || map.has(v)) return;
    const n = normalizeTypeName(t);
    if (BUILTIN_METHOD_SIGS[n] || classes.has(n)) map.set(v, n);
  };
  for (let i = 0; i < doc.lineCount; i++) {
    const line = stripComment(doc.lineAt(i).text);
    let m;
    // var / let 推断：var a = A() / var a = {...} / var s = "..."（先判，免得 var 被当成类型名）
    if ((m = line.match(/^\s*(?:var|let)\s+([A-Za-z_]\w*)\s*=\s*(.*)$/))) {
      const v = m[1], rhs = m[2];
      let c = rhs.match(/^([A-Za-z_]\w*)\s*\(/);
      if (c && classes.has(c[1])) { put(v, c[1]); continue; }
      if (c && fnRet.has(c[1])) { put(v, fnRet.get(c[1])); continue; }
      if (/^\{/.test(rhs)) {
        // {"a": 1} 是字典，{1, 2} 是数组
        put(v, /^\{[^}]*"[^"]*"\s*:/.test(rhs) || /^\{[^}]*\w+\s*:\s*[-\d]/.test(rhs) ? 'dict' : 'array');
        continue;
      }
      if (/^["']/.test(rhs)) { put(v, 'string'); continue; }
      if (/^-?\d+\.\d/.test(rhs)) { put(v, 'float'); continue; }
      if (/^-?\d+$/.test(rhs)) { put(v, 'int'); continue; }
      continue;
    }
    // 类型前置声明：A a = ... / array q = ... / dict<K, V> d = ... / Box<int> b = ...
    if ((m = line.match(/^\s*(?:const\s+)?([A-Za-z_]\w*)\s*(?:<[^>]*>)?\s+([A-Za-z_]\w*)\s*=(?!=)/))) {
      const t = m[1], v = m[2];
      const init = line.slice(line.indexOf('=') + 1);
      // 右边的构造名更准：A a = B() 里 a 其实是 B
      const ctor = init.match(/^\s*([A-Za-z_]\w*)\s*\(/);
      if (ctor && classes.has(ctor[1])) put(v, ctor[1]);
      else put(v, t);
      continue;
    }
    // 只有类型没有初值：A a / array q
    if ((m = line.match(/^\s*(?:const\s+)?([A-Za-z_]\w*)\s*(?:<[^>]*>)?\s+([A-Za-z_]\w*)\s*$/))) {
      put(m[2], m[1]);
      continue;
    }
    // 函数参数：func f(A a, array b, int c) —— 参数名也带类型
    if ((m = line.match(/^\s*(?:export\s+)?(?:static\s+|private\s+|abstract\s+|override\s+)*func\s+[A-Za-z_]\w*\s*\(([^)]*)\)/))) {
      for (const seg of m[1].split(',')) {
        const pm = seg.match(/^\s*([A-Za-z_]\w*)\s*(?:<[^>]*>)?\s+([A-Za-z_]\w*)\s*(?:=|$)/);
        if (pm) put(pm[2], pm[1]);
      }
    }
  }
  return map;
}

// 本文档里 `namespace X {` 块内的直接成员
function namespaceMembers(doc, name) {
  const lines = lineTexts(doc);
  const out = [];
  for (let i = 0; i < lines.length; i++) {
    const m = lines[i].match(/^\s*namespace\s+([A-Za-z_][\w.]*)\s*\{/);
    if (!m || m[1] !== name) continue;
    let depth = 0, started = false;
    for (let j = i; j < lines.length; j++) {
      const code = stripComment(lines[j]);
      if (!started) {
        if (code.indexOf('{') < 0) continue;
        started = true;
      } else if (depth === 1 && code.trim()) {
        const one = scanTopLevel([code.trim()]);   // 去掉缩进，当顶层解析
        for (const s of one) out.push({ name: s.name, kind: s.kind, detail: code.trim() });
      }
      for (const ch of code) {
        if (ch === '{') depth++;
        else if (ch === '}') depth--;
      }
      if (started && depth <= 0) break;
    }
  }
  return out;
}

function kindOf(kind) {
  switch (kind) {
    case 'func': case 'method': case 'operator': return vscode.CompletionItemKind.Function;
    case 'class': return vscode.CompletionItemKind.Class;
    case 'struct': return vscode.CompletionItemKind.Struct;
    case 'interface': return vscode.CompletionItemKind.Interface;
    case 'enum': return vscode.CompletionItemKind.Enum;
    case 'namespace': return vscode.CompletionItemKind.Module;
    case 'const': return vscode.CompletionItemKind.Constant;
    case 'field': return vscode.CompletionItemKind.Field;
    case 'getter': case 'setter': return vscode.CompletionItemKind.Property;
    case 'init': return vscode.CompletionItemKind.Constructor;
    default: return vscode.CompletionItemKind.Variable;
  }
}

// ---------------- esc 可执行文件 ----------------
// 找 esc 解释器：设置里手填 > 工作区的 esc\esc.exe > PATH
// PATH 常常失灵（VS Code 比 PATH 改动更早启动，扩展宿主沿用的是旧环境变量），
// 所以 Windows 上再补一趟注册表里的用户级 Path，逐个目录探 esc.exe
let escExeCache = null;
let debugFactory = null;   // 断点调试的 DebugAdapterDescriptorFactory
function escExe() {
  const cfg = vscode.workspace.getConfiguration('esc');
  const manual = cfg.get('executable');
  if (manual && manual.trim()) return manual.trim();
  if (escExeCache) return escExeCache;
  const name = process.platform === 'win32' ? 'esc.exe' : 'esc';
  for (const f of vscode.workspace.workspaceFolders || []) {
    const ok = [path.join(f.uri.fsPath, 'esc', name), path.join(f.uri.fsPath, name)];
    for (const p of ok) if (fs.existsSync(p)) return (escExeCache = p);
  }
  if (process.platform === 'win32') {
    const dirs = [];
    for (const d of (process.env.PATH || process.env.Path || '').split(';')) if (d.trim()) dirs.push(d.trim());
    try {
      const out = cp.execSync('reg query "HKCU\\Environment" /v Path', { encoding: 'utf8', windowsHide: true, timeout: 4000 });
      const m = out.match(/Path\s+REG_(?:EXPAND_)?SZ\s+(.*)/i);
      if (m) for (const d of m[1].split(';')) if (d.trim()) dirs.push(d.trim());
    } catch (e) { }
    for (const d of dirs) {
      const p = path.join(d, name);
      try { if (fs.existsSync(p)) return (escExeCache = p); } catch (e) { }
    }
  }
  return (escExeCache = name);   // 交给 PATH
}

// ---------------- 函数签名 ----------------
// 解析 func 定义：名字 / 参数（类型、名字、默认值、引用）/ 返回类型 / 行号
// 只为悬停和签名提示服务，认不出来就跳过，不追求完整语法。
function parseParams(raw) {
  const parts = [];
  let depth = 0, cur = '';
  for (const ch of raw) {
    if (ch === '(' || ch === '<' || ch === '[' || ch === '{') depth++;
    else if (ch === ')' || ch === '>' || ch === ']' || ch === '}') depth--;
    if (ch === ',' && depth === 0) { parts.push(cur); cur = ''; continue; }
    cur += ch;
  }
  if (cur.trim()) parts.push(cur);
  const out = [];
  for (let s of parts) {
    s = s.trim();
    if (!s || s === '...') continue;
    let def = '';
    const eq = s.indexOf('=');
    if (eq >= 0) { def = s.slice(eq + 1).trim(); s = s.slice(0, eq).trim(); }
    const byRef = /&/.test(s);
    s = s.replace(/&/g, ' ').replace(/\.\.\./g, ' ').trim();
    const toks = s.split(/\s+/).filter(Boolean);
    if (!toks.length) continue;
    if (toks.length === 1) out.push({ type: '', name: toks[0], def, byRef });
    else out.push({ type: toks.slice(0, -1).join(' '), name: toks[toks.length - 1], def, byRef });
  }
  return out;
}

function parseFuncSigs(lines) {
  const map = new Map();
  for (let i = 0; i < lines.length; i++) {
    const line = stripComment(lines[i]);
    const m = line.match(/^\s*(?:export\s+)?(?:(?:static|private|public|protected|abstract|override|final)\s+)*(func)\s+([A-Za-z_]\w*)\s*(?:<[^>]*>)?\s*\(/);
    if (!m) continue;
    // 从 '(' 开始配对找到 ')'
    let start = line.indexOf('(', line.indexOf(m[2]) + m[2].length);
    if (start < 0) continue;
    let depth = 0, end = -1;
    for (let k = start; k < line.length; k++) {
      if (line[k] === '(') depth++;
      else if (line[k] === ')') { depth--; if (depth === 0) { end = k; break; } }
    }
    if (end < 0) continue;
    const rawParams = line.slice(start + 1, end);
    const rest = line.slice(end + 1);
    const rm = rest.match(/->\s*([^{\n]+)/);
    const ret = rm ? rm[1].trim() : '';
    const name = m[2];
    const sig = {
      name, params: parseParams(rawParams), ret,
      line: i, col: line.indexOf(name),
      text: line.trim()
    };
    if (!map.has(name)) map.set(name, []);
    map.get(name).push(sig);
  }
  return map;
}

const sigCache = new Map();   // file -> { mtime, sigs }

function sigsOfFile(file) {
  let st;
  try { st = fs.statSync(file); } catch (e) { return new Map(); }
  const hit = sigCache.get(file);
  if (hit && hit.mtime === st.mtimeMs) return hit.sigs;
  let text = '';
  try { text = fs.readFileSync(file, 'utf8'); } catch (e) { return new Map(); }
  const sigs = parseFuncSigs(text.split(/\r?\n/));
  sigCache.set(file, { mtime: st.mtimeMs, sigs });
  return sigs;
}

function paramLabel(p) {
  let s = (p.type ? p.type + ' ' : '') + (p.byRef ? '&' : '') + p.name;
  if (p.def) s += ' = ' + p.def;
  return s;
}

function sigText(sig) {
  const ps = sig.params.map(paramLabel).join(', ');
  return 'func ' + sig.name + '(' + ps + ')' + (sig.ret ? ' -> ' + sig.ret : '');
}

// 光标所在的调用：找最外层没闭合的 '('，取出被调名字和参数序号
// 只扫单行（esc 的调用基本都在一行里，跨行的情况退化成不弹，不会弹错）
function enclosingCall(text) {
  let depth = 0, i = text.length - 1, open = -1, inStr = null;
  while (i >= 0) {
    const c = text[i];
    if (inStr) { if (c === inStr) inStr = null; }
    else if (c === '"' || c === "'") inStr = c;
    else if (c === ')') depth++;
    else if (c === '(') {
      if (depth === 0) { open = i; break; }
      depth--;
    }
    i--;
  }
  if (open < 0) return null;

  let j = open - 1;
  while (j >= 0 && /\s/.test(text[j])) j--;
  const end = j + 1;
  while (j >= 0 && /[\w.]/.test(text[j])) j--;
  const callee = text.slice(j + 1, end);
  if (!/^[A-Za-z_]\w*(\.[A-Za-z_]\w*)*$/.test(callee)) return null;

  let d = 0, idx = 0, s2 = null;
  for (let k = open + 1; k < text.length; k++) {
    const c = text[k];
    if (s2) { if (c === s2) s2 = null; continue; }
    if (c === '"' || c === "'") s2 = c;
    else if (c === '(' || c === '[' || c === '{') d++;
    else if (c === ')' || c === ']' || c === '}') d--;
    else if (c === ',' && d === 0) idx++;
  }
  return { callee, idx };
}

function sigCandidates(doc, callee) {
  const name = callee.split('.').pop();
  const out = [];
  const local = parseFuncSigs(lineTexts(doc));
  for (const s of (local.get(name) || [])) out.push({ sig: s, from: path.basename(doc.uri.fsPath) });
  if (out.length) return out;

  // 本文件没有：按 import 的模块找同名函数
  for (let i = 0; i < doc.lineCount; i++) {
    const imp = parseImportLine(doc.lineAt(i).text);
    if (!imp) continue;
    const file = resolveImportFile(doc, imp.raw);
    if (!file) continue;
    for (const s of (sigsOfFile(file).get(name) || [])) out.push({ sig: s, from: path.basename(file) });
  }
  return out;
}

function hoverForSig(sig, where) {
  const md = new vscode.MarkdownString('');
  md.appendCodeblock(sigText(sig), 'esc');
  const named = sig.params.filter(p => p.name && !p.byRef);
  if (named.length) {
    md.appendMarkdown('参数：' + sig.params.map(p => {
      let s = '`' + p.name + '`';
      if (p.type) s += ': ' + p.type;
      if (p.def) s += ' = ' + p.def;
      return s;
    }).join(' · '));
    md.appendMarkdown('\n\n可以用命名实参调用，例如 `' + sig.name + '(' + named[named.length - 1].name + ' = …)`，顺序随意。');
  }
  if (where) md.appendMarkdown('\n\n定义在 `' + where + '`');
  return new vscode.Hover(md);
}

// ---------------- 悬停：成员 ----------------
function memberHover(doc, pos, owner, member) {
  const classes = collectClasses(doc);
  let type = '';
  if (owner === 'this' || owner === 'super') {
    const here = enclosingClass(classes, pos.line);
    if (here) type = owner === 'this' ? here.name : (here.bases[0] || '');
  } else {
    const vt = varTypes(doc, classes);
    if (vt.has(owner)) type = vt.get(owner);
    else if (classes.has(owner)) type = owner;      // 类名.: 静态成员
  }
  if (!type) return null;
  const ms = membersOf(type, classes);
  const hit = ms.filter(m => m.name === member);
  if (!hit.length) return null;
  const md = new vscode.MarkdownString('');
  for (const m of hit) {
    const tag = m.kind === 'getter' ? 'getter' : m.kind === 'setter' ? 'setter'
      : m.kind === 'init' ? 'constructor' : m.kind === 'operator' ? 'operator'
        : m.kind === 'field' ? 'field' : 'method';
    md.appendMarkdown('**' + tag + '** `' + m.name + '`' + (m.from ? ' · 来自 `' + m.from + '`' : '') + '\n\n');
    if (m.detail) md.appendCodeblock(m.detail, 'esc');
  }
  return new vscode.Hover(md);
}

// ---------------- 诊断 ----------------
// esc.errorLang → 追加给 `esc --check` 的参数（EN-US 不加参数，省一次判断）
function errorLangArgs() {
  const cfg = vscode.workspace.getConfiguration('esc');
  let v = String(cfg.get('errorLang') || 'EN-US').toLowerCase();
  if (v === 'auto') {
    const lang = String((vscode.env && vscode.env.language) || '').toLowerCase();
    v = lang.indexOf('zh') === 0 ? 'zh-cn' : 'en-us';
  }
  return v === 'zh-cn' ? ['--errorlang', 'ZH-CN'] : [];
}

// 一条诊断：把 esc 报的行列（1 基）落到编辑器的一个 Range 上
// esc 报的是 token 起始位置，前面可能还有空白，所以往后挪到真记号上；只标这个记号，不够就标到行尾
function makeDiagnostic(doc, line1, col1, msg) {
  const ln = Math.max(0, Math.min(line1 - 1, doc.lineCount - 1));
  const text = doc.lineAt(ln).text;
  let start = Math.min(Math.max(0, col1 - 1), text.length);
  while (start < text.length && /\s/.test(text[start])) start++;
  const rest = text.slice(start);
  const wm = rest.match(/^[A-Za-z_\u0080-\uffff][\w\u0080-\uffff]*|^\d+|^\S+/);
  const end = wm ? start + wm[0].length : text.length;
  return new vscode.Diagnostic(
    new vscode.Range(ln, start, ln, Math.max(end, start + 1)),
    msg,
    vscode.DiagnosticSeverity.Error
  );
}

// 保存 / 打开（useDisk）时附带 --run：真跑一遍，运行期错误也进 Problems
// 打字时（临时文件）不跑，省掉每次敲键都执行一遍脚本；esc.runDiagnostics 可整体关掉
function runExecArgs(useDisk) {
  const cfg = vscode.workspace.getConfiguration('esc');
  const on = cfg.get('runDiagnostics');
  return (useDisk === true && on !== false) ? ['--run'] : [];
}

// useDisk = true：直接查磁盘文件（打开 / 保存 / 手动检查）
// useDisk = false：把编辑器里还没保存的内容写到临时文件再查（打字时的实时检查）
function runCheck(doc, useDisk) {
  if (!diagCol || doc.languageId !== 'esc' || doc.isUntitled) return;
  const exe = escExe();
  let target = doc.uri.fsPath;
  let tmp = null;
  if (useDisk === false) {
    // 临时文件必须放在文档同一目录：import "lib/xxx.esc" 是相对源文件解析的，
    // 放到系统临时目录会让所有 import 都报"找不到模块"。
    tmp = path.join(path.dirname(doc.uri.fsPath), '.esc-live-' + process.pid + '.esc');
    try {
      fs.writeFileSync(tmp, doc.getText(), 'utf8');
      target = tmp;
    } catch (e) {
      tmp = null;
      target = doc.uri.fsPath;
    }
  }
  // 走真解释器：esc --diagnose 输出 {"file":...,"diags":[{line,col,msg}]}
  const exeArgs = ['--diagnose'].concat(errorLangArgs()).concat(runExecArgs(useDisk)).concat([target]);
  cp.execFile(exe, exeArgs, { timeout: 10000, windowsHide: true, cwd: path.dirname(target) }, (err, stdout, stderr) => {
    if (tmp) { try { fs.unlinkSync(tmp); } catch (e) { } }
    if (!diagCol) return;
    if (err && err.code === 'ENOENT') {
      // 解释器都找不到就别让 Problems 一片空白，明说怎么修
      diagCol.set(doc.uri, [new vscode.Diagnostic(
        new vscode.Range(0, 0, 0, Math.max(1, doc.lineAt(0).text.length)),
        '找不到 esc 解释器（' + exe + '）。请在设置 esc.executable 里填绝对路径，例如 ' +
        (process.platform === 'win32' ? 'E:\\code\\lang\\EasyScript\\esc\\esc.exe' : '/usr/local/bin/esc'),
        vscode.DiagnosticSeverity.Warning
      )]);
      return;
    }
    const out = (stdout || '') + (stderr || '');
    const list = [];

    // ① 新协议：JSON
    let parsed = null;
    const js = out.indexOf('{');
    const je = out.lastIndexOf('}');
    if (js >= 0 && je > js) {
      try { parsed = JSON.parse(out.slice(js, je + 1)); } catch (e) { parsed = null; }
    }
    if (parsed && Array.isArray(parsed.diags)) {
      for (const d of parsed.diags) {
        const line1 = parseInt(d.line, 10) || 1;
        const col1 = parseInt(d.col, 10) || 1;
        list.push(makeDiagnostic(doc, line1, col1, String(d.msg || '').trim()));
      }
      diagCol.set(doc.uri, list);
      return;
    }

    // ② 老版 exe 不认 --diagnose：退回解析 --check 的文本
    const re = /^line (\d+):(\d+):\s*error:\s*(.*)$/gm;
    let m;
    while ((m = re.exec(out)) !== null) {
      list.push(makeDiagnostic(doc, parseInt(m[1], 10), parseInt(m[2], 10), m[3].trim()));
    }
    if (list.length === 0 && /\berror:/.test(out) && doc.lineCount > 0) {
      const first = out.split(/\r?\n/).find(l => /error:/.test(l)) || '';
      list.push(new vscode.Diagnostic(
        new vscode.Range(0, 0, 0, doc.lineAt(0).text.length),
        first.replace(/^.*error:\s*/, '').trim(),
        vscode.DiagnosticSeverity.Error
      ));
    }
    diagCol.set(doc.uri, list);
  });
}

// 打字时实时检查：500ms 防抖，避免每敲一个字都起一个进程
let liveTimer = null;
function scheduleLiveCheck(doc) {
  if (!doc || doc.languageId !== 'esc' || doc.isUntitled) return;
  if (liveTimer) clearTimeout(liveTimer);
  liveTimer = setTimeout(() => {
    liveTimer = null;
    runCheck(doc, false);
  }, 500);
}

// ---------------- 文档内符号 ----------------
const DEF_RES = [
  { re: /^\s*(?:export\s+)?(?:static\s+|private\s+|abstract\s+|override\s+)*func\s+([A-Za-z_]\w*)/, kind: 'func' },
  { re: /^\s*(?:export\s+)?(?:abstract\s+)?(?:class|struct|interface)\s+([A-Za-z_]\w*)/, kind: 'class' },
  { re: /^\s*enum\s+([A-Za-z_]\w*)/, kind: 'enum' },
  { re: /^\s*namespace\s+([A-Za-z_]\w*)/, kind: 'namespace' },
  { re: /^\s*(?:export\s+)?(operator\s*(?:\[\s*\]|\(\s*\)))\s*\(/, kind: 'operator' },
  { re: /^\s*operator\s*([-+*/%<>=!&|^~?@$]{1,4})/, kind: 'operator' },
  { re: /^\s*(?:export\s+)?(?:global\s+)?(?:var|let|int|float|bool|str|string|chr|array|dict|ptr)\s+([A-Za-z_]\w*)/, kind: 'var' }
];

function docSymbols(doc) {
  const out = [];
  for (let i = 0; i < doc.lineCount; i++) {
    const text = doc.lineAt(i).text;
    if (!text.trim() || /^\s*#/.test(text)) continue;
    for (const d of DEF_RES) {
      const m = text.match(d.re);
      if (m) {
        const sym = d.kind === 'operator' ? m[1].replace(/\s+/g, '') : m[1];
        out.push({ name: sym, line: i, col: text.indexOf(m[1]), kind: d.kind, text: text.trim() });
        // 一行声明多个变量：int a, b, c / int a = 1, b = 2 —— 后面的名字也算符号
        if (d.kind === 'var') {
          const rest = text.slice(text.indexOf(m[1]) + m[1].length);
          for (const seg of rest.split(',')) {
            const mm = seg.match(/^\s*([A-Za-z_]\w*)\s*(?:=|$)/);
            if (mm && mm[1] !== m[1]) {
              out.push({ name: mm[1], line: i, col: text.indexOf(seg) + seg.indexOf(mm[1]), kind: 'var', text: text.trim() });
            }
          }
        }
        break;
      }
    }
  }
  return out;
}

function wordAt(doc, pos) {
  const r = doc.getWordRangeAtPosition(pos);
  if (!r) return null;
  return { word: doc.getText(r), range: r };
}

// 在本文档 + workspace 里其它 .esc 文件里找定义，返回第一个命中的位置
async function locate(doc, word) {
  for (const s of docSymbols(doc)) {
    if (s.name === word) return new vscode.Location(doc.uri, new vscode.Position(s.line, s.col));
  }
  let files = [];
  try {
    files = await vscode.workspace.findFiles('**/*.esc', '**/node_modules/**', 80);
  } catch (e) {
    files = [];
  }
  for (const f of files) {
    if (f.fsPath === doc.uri.fsPath) continue;
    let text;
    try {
      text = fs.readFileSync(f.fsPath, 'utf8');
    } catch (e) {
      continue;
    }
    const lines = text.split(/\r?\n/);
    for (let i = 0; i < lines.length; i++) {
      for (const d of DEF_RES) {
        const m = lines[i].match(d.re);
        if (m && m[1] === word) {
          return new vscode.Location(f, new vscode.Position(i, lines[i].indexOf(word)));
        }
      }
    }
  }
  return null;
}

// ---------------- 补全项构造 ----------------
function memberItem(m, labelPrefix) {
  // func [] / func () / func & 这类运算符方法在 p. 后面补全没意义（本来就要写 p[0] / p(1) / a & b），
  // 标签仍给个可读的 operator& / operator[] 形式，kind 用 Function
  const isSubOp = (m.name === '[]' || m.name === '()');
  const isOp = isSubOp || m.kind === 'operator';
  const it = new vscode.CompletionItem(isOp ? 'operator' + m.name : m.name, kindOf(m.kind));
  const tag = m.kind === 'getter' ? 'getter' : m.kind === 'setter' ? 'setter'
    : m.kind === 'field' ? 'field' : m.kind === 'init' ? 'constructor' : m.kind === 'operator' ? 'operator' : 'method';
  it.detail = (m.isStatic ? 'static ' : '') + tag + (m.from ? '  ·  ' + m.from : '') + '  ·  ' + (m.detail || '');
  it.documentation = new vscode.MarkdownString('```esc\n' + (m.detail || m.name) + '\n```');
  if (m.kind === 'field' && m.type) it.insertText = m.name;
  it.sortText = (m.name.charAt(0) === '_' ? '1' : '0') + m.name;
  return it;
}

function plainItem(s, fromLabel) {
  const it = new vscode.CompletionItem(s.name, kindOf(s.kind));
  it.detail = fromLabel ? (s.detail ? s.detail + '  ·  ' + fromLabel : fromLabel) : s.detail;
  it.documentation = new vscode.MarkdownString('```esc\n' + (s.detail || s.name) + '\n```');
  it.sortText = (s.name.charAt(0) === '_' ? '1' : '0') + s.name;
  return it;
}

// X. 后面一条都出不来时，给一条说明，免得用户只看到「没有建议」猜原因
function noteItem(text) {
  const it = new vscode.CompletionItem(text, vscode.CompletionItemKind.Text);
  it.detail = 'EasyScript 补全';
  it.documentation = new vscode.MarkdownString(text);
  it.sortText = '\uffff';
  return it;
}

// ---------------- 激活 ----------------
function activate(context) {
  diagCol = vscode.languages.createDiagnosticCollection('esc');
  context.subscriptions.push(diagCol);

  const sel = { language: 'esc' };

  // 诊断：打开 / 保存 / 打字（打字走 500ms 防抖 + 临时文件，不要求先保存）
  context.subscriptions.push(
    vscode.workspace.onDidOpenTextDocument(d => { if (d.languageId === 'esc') runCheck(d, true); })
  );
  context.subscriptions.push(
    vscode.workspace.onDidSaveTextDocument(d => { if (d.languageId === 'esc') runCheck(d, true); })
  );
  if (vscode.workspace.onDidChangeTextDocument) {
    context.subscriptions.push(
      vscode.workspace.onDidChangeTextDocument(e => scheduleLiveCheck(e.document))
    );
  }
  context.subscriptions.push(
    vscode.workspace.onDidCloseTextDocument(d => diagCol.delete(d.uri))
  );
  // 已经开着的文档也查一遍
  for (const d of vscode.workspace.textDocuments) if (d.languageId === 'esc') runCheck(d, true);

  // 命令：手动检查当前文件
  context.subscriptions.push(
    vscode.commands.registerCommand('esc.checkFile', () => {
      const ed = vscode.window.activeTextEditor;
      if (ed) runCheck(ed.document, true);
    })
  );

  // 补全
  context.subscriptions.push(
    vscode.languages.registerCompletionItemProvider(sel, {
      provideCompletionItems(doc, pos) {
        // ---- 成员补全：xxx. ----
        const before = doc.lineAt(pos.line).text.slice(0, pos.character);
        const dot = before.match(/([A-Za-z_]\w*)\s*\.\s*$/);
        if (dot) {
          const owner = dot[1];
          const classes = collectClasses(doc);
          let members = [];
          let ownerLabel = '';

          if (owner === 'this' || owner === 'super') {
            const cur = enclosingClass(classes, pos.line);
            if (cur) {
              if (owner === 'super') {
                const base = cur.bases[0];
                if (base) { members = membersOf(base, classes); ownerLabel = base; }
              } else {
                members = membersOf(cur.name, classes);
                ownerLabel = cur.name;
              }
            }
          } else if (varTypes(doc, classes).has(owner)) {
            const type = varTypes(doc, classes).get(owner);
            members = membersOf(type, classes);
            ownerLabel = type;
          } else if (classes.has(owner)) {
            // 类名.：只有 static 成员
            members = membersOf(owner, classes).filter(m => m.isStatic);
            ownerLabel = owner;
          } else {
            // 模块命名空间：import ... as 别名，或者裸 import 时按文件名当命名空间
            const mods = [];
            const tried = [];   // 名字对得上、但文件没解析到的 import，最后用来给提示
            for (let i = 0; i < doc.lineCount; i++) {
              const imp = parseImportLine(doc.lineAt(i).text);
              if (!imp) continue;
              const nm = imp.alias || moduleNameOf(imp.raw);
              if (nm !== owner) continue;
              const file = resolveImportFile(doc, imp.raw);
              if (!file) { tried.push(imp.raw); continue; }
              mods.push({ file, list: moduleExports(file) });
            }
            for (const s of namespaceMembers(doc, owner)) mods.push({ file: '', list: [Object.assign({}, s, { detail: s.detail, extra: 'namespace ' + owner })] });
            // 兜底：import 没写全/路径没解析到时，名字能对上某个库文件就直接补那个库
            if (!mods.length) {
              const f = resolveImportFile(doc, 'lib/' + owner + '.esc') || resolveImportFile(doc, owner + '.esc') || resolveImportFile(doc, owner);
              if (f) mods.push({ file: f, list: moduleExports(f) });
            }

            const items = [];
            const seen = new Set();
            for (const m of mods) {
              for (const s of m.list) {
                if (seen.has(s.name)) continue;
                seen.add(s.name);
                items.push(plainItem(s, m.file ? path.basename(m.file) : (s.extra || '')));
              }
            }
            // 一条都没有时别静默：说明是哪种原因
            if (!items.length) {
              if (tried.length) items.push(noteItem('找不到模块文件 ' + tried.slice(0, 3).join('、') + '（检查 import 路径，或把文件放到工作区的 lib/ 下）'));
              else if (LIB_MODULES.indexOf(owner) >= 0) items.push(noteItem('没找到 lib/' + owner + '.esc（工作区里没有这个库文件，补全只靠文件名猜不到内容）'));
            }
            return items;
          }

          const items = [];
          const seen = new Set();
          for (const m of members) {
            if (seen.has(m.name)) continue;
            seen.add(m.name);
            items.push(memberItem(m, ownerLabel));
          }
          return items;   // 认不出 owner：不弹关键字，免得干扰
        }

        // ---- 装饰器补全：@ 打头（0.54.0） ----
        const at = before.match(/@[A-Za-z_]*$/);
        if (at) {
          const items = [];
          const seen = new Set();
          const add = (label, doc) => {
            if (seen.has(label)) return;
            seen.add(label);
            const it = new vscode.CompletionItem(label, vscode.CompletionItemKind.Snippet);
            it.detail = 'decorator';
            if (doc) it.documentation = new vscode.MarkdownString(doc);
            items.push(it);
          };
          add('@memo', '按实参缓存返回值，递归函数提速：`@memo` 写在 `func` 上一行');
          add('@deprecated', '标记函数过时，调用时打一行警告');
          return items;
        }

        const items = [];
        const seen = new Set();
        const add = (label, kind, detail, doc, sortText) => {
          if (seen.has(label)) return;
          seen.add(label);
          const it = new vscode.CompletionItem(label, kind);
          if (detail) it.detail = detail;
          if (doc) it.documentation = new vscode.MarkdownString(doc);
          if (sortText) it.sortText = sortText;
          items.push(it);
        };
        for (const s of docSymbols(doc)) {
          add(s.name === 'operator' ? 'operator' : s.name, kindOf(s.kind), s.text);
        }
        // 关键字按上下文排序：类头后面先给 extends，case / default 后面先给 when
        let kwBoost = '';
        if (/^\s*(class|interface|struct|enum)\s+[A-Za-z_]\w*\s*$/.test(before)) kwBoost = 'extends';
        else if (/^\s*(case|default)\b.*\s$/.test(before)) kwBoost = 'when';
        for (const k of KEYWORDS) {
          add(k, vscode.CompletionItemKind.Keyword, 'keyword', KEYWORD_DOCS[k],
              (k === kwBoost ? '0' : '2') + k);
        }
        for (const b of BUILTINS) add(b, vscode.CompletionItemKind.Function, 'builtin');
        for (const m of LIB_MODULES) add(m, vscode.CompletionItemKind.Module, 'import ' + m);
        return items;
      }
    }, '.', '@')
  );

  // 格式化：Shift+Alt+F → esc --fmt（写临时文件，取回 stdout）
  context.subscriptions.push(
    vscode.languages.registerDocumentFormattingEditProvider(sel, {
      provideDocumentFormattingEdits(doc) {
        if (doc.languageId !== 'esc') return [];
        const tmp = path.join(os.tmpdir(), 'esc-fmt-' + process.pid + '-' + Date.now() + '.esc');
        try {
          fs.writeFileSync(tmp, doc.getText(), 'utf8');
          const out = cp.execFileSync(escExe(), ['--fmt', tmp], { encoding: 'utf8', timeout: 10000, windowsHide: true });
          const full = new vscode.Range(doc.positionAt(0), doc.positionAt(doc.getText().length));
          return [vscode.TextEdit.replace(full, out)];
        } catch (e) {
          vscode.window.showWarningMessage('esc --fmt 失败：' + (e && e.message ? e.message : e));
          return [];
        } finally {
          try { fs.unlinkSync(tmp); } catch (e) { }
        }
      }
    })
  );

  // 调试：把当前行当断点，在终端里起 esc --debug
  context.subscriptions.push(
    vscode.commands.registerCommand('esc.debugFile', async () => {
      const ed = vscode.window.activeTextEditor;
      if (!ed || ed.document.languageId !== 'esc') {
        vscode.window.showInformationMessage('先打开一个 .esc 文件再调试');
        return;
      }
      await ed.document.save();          // 调试跑的是磁盘上的文件
      // 优先走 DAP：F9 的断点、单步、变量面板、悬停求值都能用
      if (vscode.debug && vscode.debug.startDebugging && debugFactory) {
        const started = await vscode.debug.startDebugging(undefined, {
          type: 'esc',
          request: 'launch',
          name: '调试当前 EasyScript 文件',
          program: ed.document.uri.fsPath
        });
        if (started) return;
      }
      // 回退：终端里跑 esc --debug，光标行当断点
      const line = ed.selection.active.line + 1;
      const term = vscode.window.createTerminal({ name: 'esc debug', cwd: path.dirname(ed.document.uri.fsPath) });
      term.show();
      term.sendText(`& "${escExe()}" --debug "${ed.document.uri.fsPath}" --break ${line}`);
    })
  );

  // 在浏览器 Playground 里打开当前文件：源码走 URL hash（#code=base64url），
  // 不经过任何服务器，页面自己解出来填进编辑器，点一下就能跑
  context.subscriptions.push(
    vscode.commands.registerCommand('esc.openInPlayground', async () => {
      const ed = vscode.window.activeTextEditor;
      if (!ed || ed.document.languageId !== 'esc') {
        vscode.window.showInformationMessage('先打开一个 .esc 文件');
        return;
      }
      const text = ed.document.getText();
      const b64 = Buffer.from(text, 'utf8').toString('base64')
        .replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, '');
      // 浏览器地址栏和 openExternal 都有长度上限，超过就只带空页面并提醒
      if (b64.length > 60000) {
        vscode.window.showWarningMessage('源码太长，Playground 只能吞下约 45 KB；已打开空白页面');
        await vscode.env.openExternal(vscode.Uri.parse('https://janasky.github.io/EasyScript/playground.html'));
        return;
      }
      const name = path.basename(ed.document.fileName);
      const url = 'https://janasky.github.io/EasyScript/playground.html' +
        '#code=' + b64 + '&name=' + encodeURIComponent(name);
      await vscode.env.openExternal(vscode.Uri.parse(url));
    })
  );

  // 跳转定义
  context.subscriptions.push(
    vscode.languages.registerDefinitionProvider(sel, {
      async provideDefinition(doc, pos) {
        const w = wordAt(doc, pos);
        if (!w) return null;
        return await locate(doc, w.word);
      }
    })
  );

  // 悬停：成员 → 函数签名（带参数名/默认值）→ 类/字段 → 模块导出 → 内建
  context.subscriptions.push(
    vscode.languages.registerHoverProvider(sel, {
      provideHover(doc, pos) {
        const w = wordAt(doc, pos);
        if (!w) return null;

        // 1) xxx.成员
        const before = doc.lineAt(pos.line).text.slice(0, pos.character);
        const dot = before.match(/([A-Za-z_]\w*)\s*\.\s*$/);
        if (dot) {
          const mh = memberHover(doc, pos, dot[1], w.word);
          if (mh) return mh;
          // 模块别名：显示是从哪个文件导出的
          for (let i = 0; i < doc.lineCount; i++) {
            const imp = parseImportLine(doc.lineAt(i).text);
            if (!imp) continue;
            const nm = imp.alias || moduleNameOf(imp.raw);
            if (nm !== dot[1]) continue;
            const file = resolveImportFile(doc, imp.raw);
            if (!file) continue;
            for (const s of moduleExports(file)) {
              if (s.name !== w.word) continue;
              const md = new vscode.MarkdownString('');
              md.appendMarkdown('`' + s.kind + '` **' + s.name + '** · 来自 `' + path.basename(file) + '`\n\n');
              md.appendCodeblock(s.detail || s.name, 'esc');
              return new vscode.Hover(md);
            }
          }
          return null;
        }

        // 2) 本文件里的函数：完整签名 + 参数名提示（可以写命名实参）
        const sigs = parseFuncSigs(lineTexts(doc));
        if (sigs.has(w.word)) {
          const first = sigs.get(w.word)[0];
          return hoverForSig(first, path.basename(doc.uri.fsPath) + ':' + (first.line + 1));
        }

        // 3) 其它符号（类 / 变量 / 枚举 / 命名空间 / 运算符）
        for (const s of docSymbols(doc)) {
          if (s.name === w.word) {
            const md = new vscode.MarkdownString('');
            md.appendMarkdown('`' + s.kind + '` **' + s.name + '**\n\n');
            md.appendCodeblock(s.text, 'esc');
            return new vscode.Hover(md);
          }
        }

        // 4) 内建
        if (BUILTINS.indexOf(w.word) >= 0) {
          return new vscode.Hover(new vscode.MarkdownString('**' + w.word + '** — 内建函数（`esc --help` 里有完整说明）'));
        }
        // 5) 关键字
        if (KEYWORDS.indexOf(w.word) >= 0) {
          const doc = KEYWORD_DOCS[w.word];
          const body = doc ? '`' + w.word + '` — ' + doc : '`' + w.word + '` — EasyScript 关键字';
          return new vscode.Hover(new vscode.MarkdownString(body));
        }
        return null;
      }
    })
  );

  // 参数提示：打 add( 或 add(1, 就弹签名，当前参数高亮
  if (vscode.languages.registerSignatureHelpProvider) {
    context.subscriptions.push(
      vscode.languages.registerSignatureHelpProvider(sel, {
        provideSignatureHelp(doc, pos) {
          if (doc.languageId !== 'esc') return null;
          const text = doc.lineAt(pos.line).text.slice(0, pos.character);
          const call = enclosingCall(text);
          if (!call) return null;
          const cands = sigCandidates(doc, call.callee);
          if (!cands.length) return null;
          const signatures = cands.map(c => {
            const label = sigText(c.sig);
            let si;
            if (vscode.SignatureInformation) {
              si = new vscode.SignatureInformation(label, new vscode.MarkdownString(c.from + ':' + (c.sig.line + 1)));
              si.parameters = c.sig.params.map(p => {
                const t = paramLabel(p);
                return vscode.ParameterInformation ? new vscode.ParameterInformation(t) : { label: t };
              });
            } else si = { label, parameters: c.sig.params.map(p => ({ label: paramLabel(p) })) };
            return si;
          });
          let help;
          if (vscode.SignatureHelp) {
            help = new vscode.SignatureHelp();
            help.signatures = signatures;
            help.activeSignature = 0;
            help.activeParameter = call.idx;
          } else help = { signatures, activeSignature: 0, activeParameter: call.idx };
          return help;
        }
      }, '(', ',')
    );
  }

  // 文档大纲
  context.subscriptions.push(
    vscode.languages.registerDocumentSymbolProvider(sel, {
      provideDocumentSymbols(doc) {
        const out = [];
        for (const s of docSymbols(doc)) {
          const kind = s.kind === 'func' ? vscode.SymbolKind.Function
            : s.kind === 'class' ? vscode.SymbolKind.Class
              : s.kind === 'enum' ? vscode.SymbolKind.Enum
                : s.kind === 'namespace' ? vscode.SymbolKind.Namespace
                  : s.kind === 'operator' ? vscode.SymbolKind.Operator
                    : vscode.SymbolKind.Variable;
          const r = new vscode.Range(s.line, s.col, s.line, s.col + s.name.length);
          out.push(new vscode.DocumentSymbol(s.name, s.kind, kind, r, r));
        }
        return out;
      }
    })
  );

  // 断点调试：把 esc --dap 当成 Debug Adapter 直接喂给 VS Code
  if (vscode.debug && vscode.debug.registerDebugAdapterDescriptorFactory && vscode.DebugAdapterExecutable) {
    const factory = {
      createDebugAdapterDescriptor(session) {
        const exe = escExe();
        if (!exe) {
          vscode.window.showErrorMessage('找不到 esc 解释器，无法调试。请在设置里填 esc.executable。');
          return undefined;
        }
        return new vscode.DebugAdapterExecutable(exe, ['--dap']);
      }
    };
    debugFactory = factory;
    context.subscriptions.push(vscode.debug.registerDebugAdapterDescriptorFactory('esc', factory));
  }
}

function deactivate() {
  if (diagCol) {
    diagCol.dispose();
    diagCol = null;
  }
  if (debugFactory) debugFactory = null;   // 注册句柄已在 subscriptions 里，由 VS Code 统一释放
}

module.exports = {
  activate, deactivate,
  // 单元测试用的钩子（VS Code 不会用到）
  __internals: {
    parseImportLine, resolveImportFile, moduleExports, namespaceMembers, scanTopLevel,
    parseClasses, membersOf, varTypes, moduleNameOf,
    parseFuncSigs, parseParams, sigText
  }
};
