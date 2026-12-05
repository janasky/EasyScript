// 只测 extension.js 里那几个纯函数（不需要真的开 VS Code）：
//   node test-completion.js
// 覆盖：类成员解析 / 继承链 / 变量→类型推断 / 模块命名空间名
const Module = require('module');
const origLoad = Module._load;

const Kind = new Proxy({}, { get: (t, k) => String(k) });
const captured = {};   // provider 存这里，后面直接调
const stub = {
  CompletionItemKind: Kind,
  SymbolKind: Kind,
  DiagnosticSeverity: { Error: 1 },
  Range: class { constructor(a, b, c, d) { this.s = a; this.e = c; } },
  Position: class { constructor(l, c) { this.line = l; this.character = c; } },
  CompletionItem: class { constructor(n, k) { this.label = n; this.kind = k; } },
  MarkdownString: class { constructor(s) { this.value = s; } },
  Location: class { constructor(u, p) { this.uri = u; this.range = p; } },
  Diagnostic: class { constructor(r, m) { this.range = r; this.message = m; } },
  DocumentSymbol: class { constructor(n, d, k) { this.name = n; } },
  languages: {
    createDiagnosticCollection: () => ({ set() { }, delete() { }, dispose() { } }),
    registerCompletionItemProvider: (sel, prov) => { captured.completion = prov; return { dispose() { } }; },
    registerDocumentFormattingEditProvider: (sel, prov) => { captured.format = prov; return { dispose() { } }; },
    registerDefinitionProvider: () => ({ dispose() { } }),
    registerHoverProvider: () => ({ dispose() { } }),
    registerDocumentSymbolProvider: () => ({ dispose() { } })
  },
  workspace: {
    workspaceFolders: [{ uri: { fsPath: 'E:\\code\\lang\\EasyScript' } }],
    getConfiguration: () => ({ get: () => '' }),
    textDocuments: [],
    onDidOpenTextDocument: () => ({}),
    onDidSaveTextDocument: () => ({}),
    onDidCloseTextDocument: () => ({}),
    findFiles: async () => []
  },
  window: { activeTextEditor: null },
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
  'str s = "x"'
];
const doc = {
  lineCount: docSrc.length,
  lineAt: (i) => ({ text: docSrc[i] })
};
const vt = varTypes(doc, classes);
ok(vt.get('d') === 'Dog', 'd → Dog（构造赋值）');
ok(vt.get('a') === 'Animal', 'a → Animal（只声明）');
ok(vt.get('b') === 'Dog', 'b → Dog（var 推断）');
ok(!vt.has('n') && !vt.has('s'), '内置类型不算类');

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
    uri: { fsPath: file || 'E:\\code\\lang\\EasyScript\\test\\fake.esc' },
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

console.log(`\n通过 ${pass}，失败 ${fail}`);
process.exit(fail ? 1 : 0);
