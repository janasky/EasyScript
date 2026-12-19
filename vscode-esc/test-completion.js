// 只测 extension.js 里那几个纯函数（不需要真的开 VS Code）：
//   node test-completion.js
// 覆盖：类成员解析 / 继承链 / 变量→类型推断 / 模块命名空间名
const Module = require('module');
const pathMod = require('path');
const ROOT = pathMod.resolve(__dirname, '..');   // 仓库根：CI 上不是 E:\code\...
const origLoad = Module._load;

const Kind = new Proxy({}, { get: (t, k) => String(k) });
const captured = {};   // provider 存这里，后面直接调
const stub = {
  CompletionItemKind: Kind,
  SymbolKind: Kind,
  DiagnosticSeverity: { Error: 1 },
  Range: class { constructor(a, b, c, d) { this.startLine = a; this.startChar = b; this.endLine = c; this.endChar = d; this.s = a; this.e = c; } },
  Position: class { constructor(l, c) { this.line = l; this.character = c; } },
  CompletionItem: class { constructor(n, k) { this.label = n; this.kind = k; } },
  MarkdownString: class { constructor(s) { this.value = s; } appendMarkdown(v) { this.value += v; } appendCodeblock(v, l) { this.value += '```' + (l || '') + '\n' + v + '\n```'; } },
  Hover: class { constructor(c) { this.contents = c; } },
  ParameterInformation: class { constructor(l) { this.label = l; } },
  SignatureInformation: class { constructor(l, d) { this.label = l; this.documentation = d; this.parameters = []; } },
  SignatureHelp: class { constructor() { this.signatures = []; this.activeSignature = 0; this.activeParameter = 0; } },
  Location: class { constructor(u, p) { this.uri = u; this.range = p; } },
  Diagnostic: class { constructor(r, m) { this.range = r; this.message = m; } },
  DocumentSymbol: class { constructor(n, d, k) { this.name = n; } },
  languages: {
    createDiagnosticCollection: () => ({ set(u, l) { captured.diag = l; captured.diagUri = u; }, delete() { }, dispose() { } }),
    registerCompletionItemProvider: (sel, prov) => { captured.completion = prov; return { dispose() { } }; },
    registerDocumentFormattingEditProvider: (sel, prov) => { captured.format = prov; return { dispose() { } }; },
    registerDefinitionProvider: () => ({ dispose() { } }),
    registerHoverProvider: (sel, prov) => { captured.hover = prov; return { dispose() { } }; },
    registerSignatureHelpProvider: (sel, prov, ...ch) => { captured.sig = prov; captured.sigChars = ch; return { dispose() { } }; },
    registerDocumentSymbolProvider: () => ({ dispose() { } })
  },
  workspace: {
    workspaceFolders: [{ uri: { fsPath: ROOT } }],
    getConfiguration: () => ({ get: () => '' }),
    textDocuments: [],
    onDidOpenTextDocument: () => ({}),
    onDidChangeTextDocument: (cb) => { captured.change = cb; return { dispose() { } }; },
    onDidSaveTextDocument: () => ({}),
    onDidCloseTextDocument: () => ({}),
    findFiles: async () => []
  },
  window: {
    activeTextEditor: null,
    showWarningMessage: (m) => { captured.warn = m; },
    showErrorMessage: (m) => { captured.err = m; },
    showInformationMessage: (m) => { captured.info = m; }
  },
  commands: { registerCommand: () => ({}) },
  Uri: {},
  TextEdit: { replace: (r, t) => ({ range: r, text: t }) }
};

Module._load = function (request) {
  if (request === 'vscode') return stub;
  return origLoad.apply(this, arguments);
};

const ext = require('./extension.js');
const { parseClasses, membersOf, varTypes, moduleNameOf, scanTopLevel } = ext.__internals;
let pass = 0, fail = 0;
function ok(cond, what) {
  if (cond) { pass++; console.log('  ok   ' + what); }
  else { fail++; console.log('  FAIL ' + what); }
}
function names(list) { return list.map(x => x.name).sort().join(','); }

// ---------------- 1. 类成员解析 ----------------
const src = [
  'class Animal {',
  '    str name = "x"',
  '    private int age = 0',
  '    static int COUNT = 0',
  '    init func(str n) { name = n }',
  '    func speak() -> str { return "..." }',
  '    func get title() -> str { return name }',
  '    func set title(str v) { name = v }',
  '    static func make() -> Animal { return Animal("a") }',
  '}',
  '',
  'class Dog : Animal {',
  '    func bark() -> str { return "woof" }',
  '    func +(Dog o) -> Dog { return o }',
  '}'
].join('\n').split('\n');

const classes = parseClasses(src);
console.log('[1] 类成员解析');
ok(classes.has('Animal') && classes.has('Dog'), '认出两个类');
ok(names(classes.get('Animal').fields) === 'COUNT,age,name', '字段: ' + names(classes.get('Animal').fields));
ok(names(classes.get('Animal').methods) === 'init,make,speak,title,title', '方法(含 get/set 各一条): ' + names(classes.get('Animal').methods));
ok(classes.get('Dog').bases.join(',') === 'Animal', '继承关系: ' + classes.get('Dog').bases.join(','));
ok(classes.get('Dog').methods.some(m => m.name === '+'), '类内运算符方法 +');
ok(classes.get('Animal').methods.find(m => m.name === 'title' && m.kind === 'getter'), 'getter 标记');
ok(classes.get('Animal').methods.find(m => m.name === 'title' && m.kind === 'setter'), 'setter 标记');
ok(classes.get('Animal').methods.find(m => m.name === 'make').isStatic, 'static 方法标记');
ok(classes.get('Animal').fields.find(m => m.name === 'COUNT').isStatic, 'static 字段标记');

// ---------------- 2. 继承链 ----------------
console.log('[2] 继承链');
const dogMembers = names(membersOf('Dog', classes));
ok(dogMembers.split(',').indexOf('bark') >= 0, '子类有自己的方法');
ok(dogMembers.split(',').indexOf('name') >= 0, '子类能看到父类字段');
ok(dogMembers.split(',').indexOf('speak') >= 0, '子类能看到父类方法');
ok(membersOf('NoSuch', classes).length === 0, '不认识的类返回空');

// ---------------- 3. 变量 → 类型 ----------------
console.log('[3] 变量类型推断');
const docSrc = [
  'Dog d = Dog()',
  'Animal a',
  'var b = Dog()',
  'int n = 0',
  'str s = "x"',
  'array q = {1, 2}',
  'dict<string, int> m = {"a": 1}',
  'func g(Dog pet, array list) {',
  '  var t = {"k": 1}',
  '  var u = {1, 2}'
];
const doc = {
  lineCount: docSrc.length,
  lineAt: (i) => ({ text: docSrc[i] })
};
const vt = varTypes(doc, classes);
ok(vt.get('d') === 'Dog', 'd → Dog（构造赋值）');
ok(vt.get('a') === 'Animal', 'a → Animal（只声明）');
ok(vt.get('b') === 'Dog', 'b → Dog（var 推断）');
ok(!vt.has('n'), 'int 不登记（没有成员可补全）');
ok(vt.get('s') === 'string', 'str s → string（内建方法补全靠它）');
ok(vt.get('q') === 'array', 'array q → array');
ok(vt.get('m') === 'dict', 'dict<K, V> m → dict');
ok(vt.get('pet') === 'Dog', '函数参数 pet → Dog');
ok(vt.get('list') === 'array', '函数参数 list → array');
ok(vt.get('t') === 'dict', 'var t = {"k": 1} → dict');
ok(vt.get('u') === 'array', 'var u = {1, 2} → array');
ok(membersOf('array', classes).some(x => x.name === 'push'), 'array 的成员里有 push');
ok(membersOf('string', classes).some(x => x.name === 'trim'), 'string 的成员里有 trim');
ok(membersOf('dict', classes).some(x => x.name === 'keys'), 'dict 的成员里有 keys');

// ---------------- 4. 杂项 ----------------
console.log('[4] 杂项');
ok(moduleNameOf('lib/str.esc') === 'str', 'moduleNameOf: lib/str.esc → str');
ok(moduleNameOf('"/a/b/time.esc"') === 'time.esc"', 'moduleNameOf 只处理裸文件名（引号由正则去掉）');

const top = scanTopLevel([
  'export func add(int a) -> int {',
  'export class P {',
  'operator%%(int a, int b) -> int {',
  'const VERSION = 3',
  'int g = 1'
]);
ok(names(top) === 'P,VERSION,add,g,operator%%', 'scanTopLevel 认 export / operator / const: ' + names(top));

const top2 = scanTopLevel([
  'operator[](Vec a, int i) -> int {',
  'operator()(Add a, int x) -> int {',
  'operator [ ](Sq a, int i) -> int {'
]);
ok(names(top2).split(',').sort().join(',') === 'operator(),operator[],operator[]', 'scanTopLevel 认 operator[] / operator(): ' + names(top2));

const cls2 = parseClasses([
  'class V {',
  '    array d = {1, 2}',
  '    func [](int i) -> int { return d[i] }',
  '    func ()(int x) -> int { return x }',
  '}'
]);
ok(names(cls2.get('V').methods).split(',').sort().join(',') === '(),[]', '类内 func [] / func () 认得出: ' + names(cls2.get('V').methods));

const cls3 = parseClasses([
  'class Bits {',
  '    int v = 0',
  '    func &(Bits o) -> Bits { return o }',
  '    func |(Bits o) -> Bits { return o }',
  '    func <<(Bits o) -> Bits { return o }',
  '    func !() -> bool { return false }',
  '    func ~() -> int { return v }',
  '    func **(Bits o) -> Bits { return o }',
  '}'
]);
const bitsMethods = cls3.get('Bits').methods;
ok(bitsMethods.every(x => x.kind === 'operator'),
  '类内符号方法 kind 都是 operator: ' + bitsMethods.map(x => x.name + ':' + x.kind).join(','));
ok(names(bitsMethods).split(',').sort().join(',') === '!,&,**,<<,|,~',
  '符号方法名认出 & | << ! ~ **: ' + names(bitsMethods));

const top3 = scanTopLevel([
  'operator<<(Bits a, int n) -> Bits {',
  'operator>>(Bits a, int n) -> Bits {',
  'operator&(Bits a, Bits b) -> Bits {',
  'operator??(Bits a, Bits b) -> Bits {',
  'operator**(num a, num b) -> num {'
]);
ok(names(top3).split(',').sort().join(',') === 'operator&,operator**,operator<<,operator>>,operator??',
  'scanTopLevel 认 << >> & ?? **: ' + names(top3));

// ---------------- 5. 真正跑一遍补全 provider ----------------
// 挂上 activate 里的 provider，喂假的文档，看 `p.` / `this.` / `super.` / `str.` / `j.` 出什么
console.log('[5] 补全 provider');
ext.activate({ subscriptions: [] });
const comp = captured.completion;
ok(!!comp, '补全 provider 注册上了');

function makeDoc(lines, file) {
  return {
    languageId: 'esc',
    uri: { fsPath: file || pathMod.join(ROOT, 'test', 'fake.esc') },
    isUntitled: true,
    lineCount: lines.length,
    lineAt: (i) => ({ text: lines[i] }),
    getText: () => lines.join('\n'),
    positionAt: () => ({ line: 0, character: 0 }),
    getWordRangeAtPosition: () => null
  };
}
function labelsAt(lines, line, ch, file) {
  const r = comp.provideCompletionItems(makeDoc(lines, file), { line, character: ch });
  return (r || []).map(i => i.label);
}

// 5.1 实例成员
{
  const src = [
    'class P {',
    '    int x = 0',
    '    func show() -> int { return x }',
    '    func get v() -> int { return x }',
    '}',
    'P p = P()',
    'p.'
  ];
  const ls = labelsAt(src, 6, 2);
  ok(ls.indexOf('x') >= 0 && ls.indexOf('show') >= 0 && ls.indexOf('v') >= 0,
    'p. → 字段/方法/getter: ' + ls.join(','));
}

// 5.2 this. / super. 继承
{
  const src = [
    'class P {',
    '    int x = 0',
    '    func show() -> int { return x }',
    '}',
    'class Q : P {',
    '    func own() -> int { return 1 }',
    '    func f() -> int {',
    '        this.',
    '    }',
    '    func g() -> int {',
    '        super.',
    '    }',
    '}'
  ];
  const t = labelsAt(src, 7, 13);
  ok(t.indexOf('x') >= 0 && t.indexOf('own') >= 0, 'this. → 自己和父类: ' + t.join(','));
  const s = labelsAt(src, 10, 14);
  ok(s.indexOf('x') >= 0 && s.indexOf('own') < 0, 'super. → 只有父类: ' + s.join(','));
}

// 5.3 类名只给 static
{
  const src = [
    'class S {',
    '    int x = 0',
    '    static int C = 1',
    '    static func make() -> S { return S() }',
    '}',
    'S.'
  ];
  const ls = labelsAt(src, 5, 2);
  ok(ls.indexOf('C') >= 0 && ls.indexOf('make') >= 0 && ls.indexOf('x') < 0, 'S. → 只 static: ' + ls.join(','));
}

// 5.4 裸 import：import lib/str.esc 之后 str. 也要补全
{
  const src = ['import lib/str.esc', 'str.'];
  const ls = labelsAt(src, 1, 4);
  ok(ls.length > 3, '裸 import 的 str. 有 ' + ls.length + ' 项');
  ok(ls.some(n => /upper|repeat|trim/.test(n)), '里面有 str 模块的函数');
}

// 5.5 import as 别名
{
  // json.esc 没写 export → 全部公开，跟解释器一致
  const src = ['import lib/json.esc as j', 'j.'];
  const ls = labelsAt(src, 1, 2);
  ok(ls.length > 0, '别名 j. 有 ' + ls.length + ' 项: ' + ls.slice(0, 6).join(','));
  // 写了 export 的模块：只列 export 的
  const src2 = ['import test/_mods/expcls.esc as ex', 'ex.'];
  const ls2 = labelsAt(src2, 1, 4);
  ok(ls2.indexOf('Pub') >= 0 && ls2.indexOf('hiddenVal') >= 0, 'export 的 Pub/hiddenVal 在: ' + ls2.join(','));
  ok(ls2.indexOf('Hidden') < 0, '模块写了 export 就不漏私有符号');
}

// 5.5b import "pkg:名字" → ~/.esc/pkg 里装的包也要能补全
{
  const fs = require('fs');
  const home = fs.mkdtempSync(pathMod.join(require('os').tmpdir(), 'escpkg-'));
  const dir = pathMod.join(home, '.esc', 'pkg', 'demo', 'latest');
  fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(pathMod.join(dir, 'demo.esc'),
    'func hello() -> int { return 1 }\nclass Box {\n    int w = 0\n}\n');
  const oldU = process.env.USERPROFILE, oldH = process.env.HOME;
  process.env.USERPROFILE = home; process.env.HOME = home;
  try {
    const ls = labelsAt(['import "pkg:demo"', 'demo.'], 1, 5);
    ok(ls.indexOf('hello') >= 0 && ls.indexOf('Box') >= 0, 'pkg:demo → ' + ls.join(','));
    const ls2 = labelsAt(['import pkg:demo as d', 'd.'], 1, 2);
    ok(ls2.length > 0, 'pkg 裸写 + 别名 d. 有 ' + ls2.length + ' 项');
  } finally {
    if (oldU === undefined) delete process.env.USERPROFILE; else process.env.USERPROFILE = oldU;
    if (oldH === undefined) delete process.env.HOME; else process.env.HOME = oldH;
    try { fs.rmSync(home, { recursive: true, force: true }); } catch (e) { }
  }
}

// 5.5c 没写 import / 路径解析不到时，名字等于内置库就兜底补那个库
{
  const ls = labelsAt(['math.'], 0, 5);
  ok(ls.indexOf('abs') >= 0 && ls.indexOf('PI') >= 0, '裸 math. 兜底到 lib/math: ' + ls.slice(0, 6).join(','));
}

// 5.5d 名字对得上但文件解析不到：不静默，给一条说明
{
  const ls = labelsAt(['import "no/such.esc" as nope', 'nope.'], 1, 5);
  ok(ls.length === 1 && /找不到模块文件/.test(ls[0]), '解析失败给说明: ' + ls.join(','));
}

// 5.5e 0.60.0 新增的十个库：import 之后 库名. 要列出库里函数
{
  const cases = [
    ['import lib/cli.esc as c', 'c.', ['parse', 'usage']],
    ['import lib/term.esc', 'term.', ['bold', 'bar']],
    ['import lib/graph.esc as g', 'g.', ['addEdge', 'dijkstra']],
    ['import lib/cron.esc as cr', 'cr.', ['parse', 'next']],
    ['import lib/pretty.esc', 'pretty.', ['dump', 'tableRows']],
    ['import "../lib/trie.esc" as t', 't.', ['insert', 'completions']]
  ];
  for (const [imp, dot, want] of cases) {
    const ls = labelsAt([imp, dot], 1, dot.length);
    const hit = want.every(w => ls.indexOf(w) >= 0);
    ok(hit, imp + ' → ' + dot + ' ' + ls.length + ' 项，含 ' + want.join('/') + (hit ? '' : '：实得 ' + ls.slice(0, 8).join(',')));
  }
}

// 5.5f 脚本在子目录里：import 只写 lib/xxx.esc，靠「往上找」也能定位
{
  const deep = pathMod.join(ROOT, 'test', 'sub', 'deep.esc');
  const ls = labelsAt(['import lib/cli.esc as c', 'c.'], 1, 2, deep);
  ok(ls.indexOf('parse') >= 0, '子目录里也能找到仓库根的 lib/cli.esc: ' + ls.slice(0, 5).join(','));
}

// 5.6 认不出的 owner 不弹关键字（免得打岔）
{
  const ls = labelsAt(['foo.'], 0, 4);
  ok(ls.length === 0, '未知 foo. 返回空');
}

// 5.7 普通位置仍有关键字 + 内建 + 模块名
{
  const ls = labelsAt([''], 0, 0);
  ok(ls.indexOf('operator') >= 0 && ls.indexOf('export') >= 0 && ls.indexOf('print') >= 0, '裸位置有 operator/export/print');
}

// 5.7b 关键字表补齐：extends / when / funcref / input，且每个都带一句说明
{
  const items = comp.provideCompletionItems(makeDoc([''], 'fake.esc'), { line: 0, character: 0 }) || [];
  const ls = items.map(i => i.label);
  const want = ['extends', 'when', 'funcref', 'input', 'override', 'pass'];
  const miss = want.filter(k => ls.indexOf(k) < 0);
  ok(miss.length === 0, '关键字补全含 extends/when/funcref/input: 缺 ' + miss.join(','));
  const noDoc = items.filter(i => i.kind === 13 /* Keyword */ && !i.documentation).map(i => i.label);
  ok(noDoc.length === 0, '每个关键字都有说明文字: 缺 ' + noDoc.slice(0, 6).join(','));
}

// 5.7c 上下文排序：类头后面 extends 排最前，case 后面 when 排最前
{
  const itemsOf = (lines, ch) => comp.provideCompletionItems(makeDoc(lines, 'fake.esc'), { line: 0, character: ch }) || [];
  const st = (its, k) => { const it = its.filter(i => i.label === k)[0]; return it ? (it.sortText || '') : '(none)'; };
  const its1 = itemsOf(['class A '], 8);
  ok(/^0/.test(st(its1, 'extends')) && /^2/.test(st(its1, 'func')),
    '类头后面 extends 排最前: extends=' + st(its1, 'extends') + ' func=' + st(its1, 'func'));
  const its2 = itemsOf(['    case 1 '], 11);
  ok(/^0/.test(st(its2, 'when')) && /^2/.test(st(its2, 'func')),
    'case 后面 when 排最前: when=' + st(its2, 'when'));
}

// 5.8 一行声明多个变量，每个名字都进补全
{
  const ls = labelsAt(['int a, bb = 2, cc', 'float x, yy = 1.5', 'array p = {1}, q = {2, 3}', ''], 3, 0);
  ok(ls.indexOf('a') >= 0 && ls.indexOf('bb') >= 0 && ls.indexOf('cc') >= 0, 'int a, bb, cc 全认出: ' + ls.filter(n => /^(a|bb|cc)$/.test(n)).join(','));
  ok(ls.indexOf('x') >= 0 && ls.indexOf('yy') >= 0, 'float x, yy 全认出');
  ok(ls.indexOf('p') >= 0 && ls.indexOf('q') >= 0, 'array p, q 全认出');
}

// 5.9 类内运算符方法：func & / func ! / func << 补全标签是 operatorX
{
  const src = [
    'class Mask {',
    '    int v = 0',
    '    func &(Mask o) -> Mask { return o }',
    '    func |(Mask o) -> int { return v }',
    '    func <<(Mask o) -> int { return v }',
    '    func !() -> bool { return false }',
    '    func ~() -> int { return v }',
    '}',
    'Mask m = Mask()',
    'm.'
  ];
  const ls = labelsAt(src, 9, 2);
  ok(ls.indexOf('operator&') >= 0 && ls.indexOf('operator!') >= 0 && ls.indexOf('operator<<') >= 0,
    'm. → operator& / operator! / operator<<: ' + ls.join(','));
}

// ---------------- 6. 格式化 provider（真的调 esc --fmt） ----------------
console.log('[6] 格式化 provider');
{
  const fmt = captured.format;
  ok(!!fmt, '格式化 provider 注册上了');
  const ugly = 'func  f( int a,int b )->int{return a+b}\nif(a==1){print("x")}\n';
  const edits = fmt.provideDocumentFormattingEdits(makeDoc(ugly.split('\n')));
  ok(edits.length === 1, '返回 1 个整篇替换');
  const out = edits.length ? edits[0].text : '';
  // 只关心 esc --fmt 真正会做的那些：逗号后空格、==/-> 两側、{ 前空格
  // （刻意不动 + - * / 与括号内侧，见 esc.cpp 里 fmtTidyCode 的注释）
  ok(/func  f\( int a, int b \) -> int \{return a\+b\}/.test(out), '函数签名被理顺: ' + JSON.stringify(out.split('\n')[0]));
  ok(/if\(a == 1\) \{print\("x"\)\}/.test(out), 'if 被理顺: ' + JSON.stringify(out.split('\n')[1] || ''))
  // 幂等：再格式化一遍不变
  const again = fmt.provideDocumentFormattingEdits(makeDoc(out.split('\n')))[0].text;
  ok(again === out, '幂等');
}

// ---------------- 7. 函数签名解析（hover 用） ----------------
console.log('[7] 函数签名解析');
{
  const { parseFuncSigs, parseParams, sigText } = ext.__internals;

  // 7.1 参数：类型 / 名字 / 默认值 / 引用
  const ps = parseParams('int a, str b = "hi", int &c, array xs = {1, 2}');
  ok(ps.length === 4, '切出 4 个参数');
  ok(ps[0].type === 'int' && ps[0].name === 'a' && !ps[0].def, 'int a');
  ok(ps[1].name === 'b' && ps[1].def === '"hi"', '默认值带字符串');
  ok(ps[2].byRef === true && ps[2].name === 'c', '引用参数 &c');
  ok(ps[3].name === 'xs' && ps[3].def === '{1, 2}', '默认值里的逗号不切参数');

  // 7.2 一行函数定义
  const sigs = parseFuncSigs([
    'func add(int a, int b = 2) -> int {',
    '    return a + b',
    '}',
    'static func make(int n) -> Point {',
    'export func plain(str s = "x") {',
    '# func commented(int z)',
    'func map<T>(array<T> xs, func f) -> array<T> {'
  ]);
  ok(sigs.has('add'), 'add 认出');
  ok(sigText(sigs.get('add')[0]) === 'func add(int a, int b = 2) -> int', 'add 签名: ' + sigText(sigs.get('add')[0]));
  ok(sigs.has('make'), 'static func 也能认');
  ok(sigs.has('plain') && sigs.get('plain')[0].ret === '', 'export func + 无返回类型');
  ok(!sigs.has('commented'), '注释里的不认');
  ok(sigs.has('map') && sigs.get('map')[0].params.length === 2, '泛型函数 + func 形参: ' + sigs.get('map')[0].params.map(p => p.name).join(','));

  // 7.3 多行参数（编辑器里常见写法：一行没写完就不猜）
  const multiline = parseFuncSigs(['func longway(', '    int a,', '    int b']).get('longway');
  ok(!multiline, '跨行参数不误报');
}

// ---------------- 8. 悬停 ----------------
console.log('[8] 悬停');
function hoverDoc(lines) {
  return {
    languageId: 'esc',
    uri: { fsPath: pathMod.join(ROOT, 'test', 'fake.esc') },
    isUntitled: true,
    lineCount: lines.length,
    lineAt: i => ({ text: lines[i] }),
    getText: r => (r ? lines[r.line].slice(r.s, r.e) : lines.join('\n')),
    getWordRangeAtPosition: pos => {
      const t = lines[pos.line] || '';
      let s = pos.character, e = pos.character;
      while (s > 0 && /\w/.test(t[s - 1])) s--;
      while (e < t.length && /\w/.test(t[e])) e++;
      if (s === e) return null;
      return { line: pos.line, s, e };
    }
  };
}
function hoverAt(lines, line, ch) {
  const h = captured.hover.provideHover(hoverDoc(lines), { line, character: ch });
  if (!h) return '';
  return typeof h.contents.value === 'string' ? h.contents.value : '';
}
{
  ok(!!captured.hover, 'hover provider 注册上了');

  const src = [
    'class P {',
    '    int x = 0',
    '    str name = "n"',
    '    func add(int a, int b = 2) -> int {',
    '        return x + a + b',
    '    }',
    '}',
    'P p = P()',
    'p.x',
    'func add(int a, int b = 2) -> int {',
    '    return a + b',
    '}',
    'add(1)'
  ];
  const hx = hoverAt(src, 8, 2);        // p.x 的 x
  ok(/field/.test(hx) && /int x/.test(hx), '成员 hover: 字段类型 —— ' + JSON.stringify(hx.slice(0, 40)));
  const hm = hoverAt(src, 8, 0);        // p 本身不算成员
  ok(!/field/.test(hm), '变量本身不误判成成员');
  const hf = hoverAt(src, 12, 1);       // add(1)
  ok(/func add\(int a, int b = 2\) -> int/.test(hf), '函数 hover: 完整签名 —— ' + JSON.stringify(hf.slice(0, 50)));
  ok(/命名实参/.test(hf), '函数 hover: 提示可以写命名实参');
  const hk = hoverAt(['if true {', '}'], 0, 1);
  ok(/条件/.test(hk), '关键字 hover: 带一句说明 —— ' + JSON.stringify(hk.slice(0, 40)));
  const he = hoverAt(['class A extends B {', '}'], 0, 8);
  ok(/extends/.test(he) && /继承/.test(he), '关键字 hover: extends 的说明也有');
  const hb = hoverAt(['print("x")'], 0, 2);
  ok(/内建函数/.test(hb), '内建 hover');
}

// ---------------- 9. 参数提示（SignatureHelp） ----------------
console.log('[9] 参数提示');
{
  ok(!!captured.sig, 'signature help provider 注册上了');
  ok(Array.isArray(captured.sigChars) && captured.sigChars.indexOf(',') >= 0, '触发字符含 ,');

  const lines = [
    'func add(int a, int b = 2) -> int {',
    '    return a + b',
    '}',
    'add(1, '
  ];
  const sigAt = (ls, line, ch) => captured.sig.provideSignatureHelp(makeDoc(ls), { line, character: ch });

  const h1 = sigAt(lines, 3, 7);
  ok(!!h1 && h1.signatures.length > 0, '打出 add(1, 弹出签名');
  const label = h1 ? h1.signatures[0].label : '';
  ok(/func add\(int a, int b = 2\) -> int/.test(label), '签名内容完整: ' + label);
  ok(h1 && h1.activeParameter === 1, '高亮第 2 个参数: ' + (h1 ? h1.activeParameter : '?'));

  const h0 = sigAt(lines, 3, 4);
  ok(h0 && h0.activeParameter === 0, '刚打括号时高亮第 1 个参数');

  const nest = ['func add(int a, int b) -> int {', '    return a', '}', 'add(add(1, 2), '];
  const hn = sigAt(nest, 3, 15);
  ok(hn && hn.activeParameter === 1, '内层逗号不算外层参数: ' + (hn ? hn.activeParameter : '?'));

  const str = ['func f(int a, str b) {', '}', 'f("(", '];
  const hs = sigAt(str, 2, 7);
  ok(hs && hs.activeParameter === 1, '字符串里的括号/逗号不算: ' + (hs ? hs.activeParameter : '?'));

  ok(!sigAt(['nope(1, '], 0, 8), '没有这个函数就不弹');
  ok(!sigAt(['print("a")'], 0, 10), '括号已闭合不弹');
}

// ---------------- 13. 块注释自动补全 ----------------
console.log('[13] 块注释自动补全');
{
  const fs4 = require('fs');
  const lc = JSON.parse(fs4.readFileSync(pathMod.join(ROOT, 'vscode-esc', 'language-configuration.json'), 'utf8'));
  ok(lc.comments && lc.comments.lineComment === '//', 'Ctrl+/ 用 // 注释');
  ok(lc.comments && Array.isArray(lc.comments.blockComment) && lc.comments.blockComment[0] === '/*' && lc.comments.blockComment[1] === '*/', '块注释开关 /* */');
  const acp = lc.autoClosingPairs || [];
  const pair = acp.filter(x => x && x.open === '/*' && x.close === '*/');
  ok(pair.length === 1, '/* 自动补 */');
  ok(pair.length === 1 && Array.isArray(pair[0].notIn) && pair[0].notIn.indexOf('string') >= 0, '字符串里不补 /*');
  const sp = lc.surroundingPairs || [];
  ok(sp.some(x => x[0] === '/*' && x[1] === '*/'), '选中后可包裹成块注释');
  const langs = (JSON.parse(fs4.readFileSync(pathMod.join(ROOT, 'vscode-esc', 'package.json'), 'utf8')).contributes || {}).languages || [{}];
  ok(langs[0].configuration === './language-configuration.json', 'package.json 挂着这个配置文件');
}
// ---------------- 12. 注释高亮与斜体 ----------------
console.log('[12] 注释高亮与斜体');
{
  const fs3 = require('fs');
  const tm = JSON.parse(fs3.readFileSync(pathMod.join(ROOT, 'vscode-esc', 'syntaxes', 'esc.tmLanguage.json'), 'utf8'));
  const rules = (tm.repository && tm.repository.comments && tm.repository.comments.patterns) || [];
  const names = rules.map(r => r.name);
  ok(names.indexOf('comment.line.double-slash.esc') >= 0, '// 行注释有语法规则');
  ok(names.indexOf('comment.block.esc') >= 0, '/* */ 块注释有语法规则');
  ok(names.indexOf('comment.line.number-sign.esc') >= 0, '# 行注释有语法规则');
  const pkg2 = JSON.parse(fs3.readFileSync(pathMod.join(ROOT, 'vscode-esc', 'package.json'), 'utf8'));
  const cd = (pkg2.contributes && pkg2.contributes.configurationDefaults) || {};
  const tcr = (cd['[esc]'] && cd['[esc]']['editor.tokenColorCustomizations']) || {};
  const trs = tcr.textMateRules || [];
  const italic = sc => trs.some(r => (r.scope || []).indexOf(sc) >= 0 && r.settings && r.settings.fontStyle === 'italic');
  ok(italic('comment.line.double-slash.esc'), '// 注释强制斜体');
  ok(italic('comment.block.esc'), '/* */ 块注释强制斜体');
  ok(italic('comment.line.number-sign.esc'), '# 注释强制斜体');
}
// ---------------- 10. 错误语言（esc --check --errorlang） ----------------
console.log('[10] 错误语言（--errorlang）');
{
  const fs2 = require('fs');
  const cp2 = require('child_process');
  const exePath = pathMod.join(ROOT, 'esc', 'esc.exe');
  if (!fs2.existsSync(exePath)) {
    ok(true, '跳过（本机没有 esc.exe）');
  } else {
    const tmpFile = pathMod.join(ROOT, 'test', '.tmp-errlang.esc');
    fs2.writeFileSync(tmpFile, 'func f( 1\n', 'utf8');
    const run = args => {
      try {
        return String(cp2.execFileSync(exePath, args.concat([tmpFile]), { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }));
      } catch (e) { return String(e.stdout || '') + String(e.stderr || ''); }
    };
    const first = s => ((s.match(/error: .*/) || [''])[0]);
    const en = run(['--check']);
    ok(/error: need a param name/.test(en), '默认 EN-US：' + JSON.stringify(first(en)));
    const zh = run(['--check', '--errorlang', 'ZH-CN']);
    ok(/error: 这里要一个参数名/.test(zh), 'ZH-CN 翻译：' + JSON.stringify(first(zh)));
    ok(/^line 1:\d+: error: /m.test(zh), '行号前缀 line L:C: error: 仍为英文（ErrorLens / Problems 靠它定位）');
    ok(!/函数|参数名/.test(en), '英文模式不混进中文消息');
    ok(/语法错误: .*（\d+ 处）/.test(zh), '中文汇总行 语法错误: …（N 处）');
    ok(/syntax FAIL: .*\(\d+ issue\(s\)\)/.test(en), '英文汇总行 syntax FAIL: … (N issue(s))');
    const eq = run(['--check', '--errorlang=zh-cn']);
    ok(/这里要一个参数名/.test(eq), '等号写法 --errorlang=zh-cn 也认');
    const bad = run(['--check', '--errorlang', 'fr']);
    ok(/只认 ZH-CN \/ EN-US/.test(bad), '非法值给出明确提示');
    fs2.unlinkSync(tmpFile);
  }
}

// ---------------- 11. 实时诊断（真的起 esc --check 进程） ----------------
console.log('[11] 实时诊断');
function finish() {
  console.log(`\n通过 ${pass}，失败 ${fail}`);
  process.exit(fail ? 1 : 0);
}
{
  const exePath = pathMod.join(ROOT, 'esc', 'esc.exe');
  if (!require('fs').existsSync(exePath)) {
    ok(true, '跳过（本机没有 esc.exe）');
    finish();
  } else if (typeof captured.change !== 'function') {
    ok(false, 'onDidChangeTextDocument 没被注册');
    finish();
  } else {
    const bad = ['func f( 1', ''];
    const docBad = {
      languageId: 'esc', isUntitled: false,
      uri: { fsPath: pathMod.join(ROOT, 'test', '.tmp-live.esc') },
      lineCount: bad.length,
      lineAt: i => ({ text: bad[i] }),
      getText: () => bad.join('\n') + '\n'
    };
    const good = ['func f(int a) -> int {', '    return a', '}'];
    const docGood = {
      languageId: 'esc', isUntitled: false,
      uri: { fsPath: pathMod.join(ROOT, 'test', '.tmp-live.esc') },
      lineCount: good.length,
      lineAt: i => ({ text: good[i] }),
      getText: () => good.join('\n') + '\n'
    };
    captured.diag = null;
    captured.change({ document: docBad });
    ok(captured.diag === null, '触发后不是立刻同步检查（有防抖）');
    setTimeout(() => {
      const d1 = captured.diag || [];
      ok(d1.length > 0, '语法错误进了 Problems：' + d1.length + ' 条');
      ok(d1.length && /param name/.test(d1[0].message), '消息来自 esc：' + (d1.length ? JSON.stringify(d1[0].message) : ''));
      const r = d1.length ? d1[0].range : null;
      ok(!!r && r.endChar - r.startChar > 0 && r.endChar - r.startChar < 8,
        '范围收窄到记号而不是整行: 列 ' + (r ? r.startChar : '?') + '→' + (r ? r.endChar : '?'));
      ok(!require('fs').existsSync(pathMod.join(ROOT, 'test', '.tmp-live.esc')), '临时文件已清理');
      captured.diag = null;
      captured.change({ document: docGood });
      setTimeout(() => {
        const d2 = captured.diag || [];
        ok(d2.length === 0, '改对之后诊断清空');
        finish();
      }, 1500);
    }, 1500);
  }
}
