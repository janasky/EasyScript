// 随机生成 EasyScript 程序，喂给 esc 跑，只关心「崩不崩 / 挂不挂」。
// 语料刻意只用确定合法的模板，保证深度执行而不是一上来就语法报错。
//   node fuzz/gen.js <种子>   -> stdout 输出程序
const seedArg = process.argv[2] ? parseInt(process.argv[2], 10) : Date.now();
let s = seedArg >>> 0 || 1;
function rnd(n) {
  s = (s * 1103515245 + 12345) & 0x7fffffff;
  return s % n;
}
function pick(a) {
  return a[rnd(a.length)];
}

const NUM = () => String(rnd(20) + 1);
const expr = () => pick([
  "a", "b", "a + b", "a * 2 + 1", "a - b", "b % " + NUM(), "a / " + NUM(),
  "(a + b) * 2", "min(a, b)", "max(a, b)", "abs(a - b)", "pow(a, 2)",
  "sqrt(abs(a))", "int(a / " + NUM() + ")", "b * b",
]);

const cond = () => pick([
  "a < b", "a > b", "a == b", "a != b", "a <= " + NUM(), "b >= " + NUM(),
  "a > 0 && b > 0", "a < 5 || b < 5", "!a",
]);

const block = (depth, n) => {
  let out = "";
  for (let k = 0; k < n; k++) out += stmt(depth) + "\n";
  return out;
};

function stmt(depth) {
  const base = [
    "a = " + expr(),
    "b = " + expr(),
    "a = a + " + NUM(),
    "b = b - " + NUM(),
    "arr.push(" + expr() + ")",
    'd["k' + rnd(100) + '"] = ' + expr(),
    "s = s + \"y\"",
    "print(" + expr() + ")",
    "int t" + rnd(1000) + " = " + expr(),
    "arr.pop()",
    "arr.sort()",
    "d.keys()",
    "arr.len()",
    "s.upper()",
    "s.repeat(2)",
    "f" + rnd(3) + "(" + expr() + ")",
  ];
  // 边界语料：越界、缺键、除零 —— 该报错就报错，但不许崩
  const edge = ["arr[" + rnd(10) + "]", 'd["missing' + rnd(5) + '"]', "a / 0"];
  const simple = (rnd(5) == 0) ? pick(edge) : pick(base);
  if (depth <= 0) return simple;
  // 循环变量必须自始至终同一个名字，否则生成出来的就是死循环
  const iv = "i" + rnd(100);
  const wv = "w" + rnd(100);
  return pick([
    "if " + cond() + " {\n" + block(depth - 1, 2) + "} else {\n" + block(depth - 1, 2) + "}",
    "for " + iv + " = 0, " + iv + " < " + (rnd(8) + 1) + ", " + iv + "++ {\n" +
      block(depth - 1, 2) + "}",
    "int " + wv + " = 0\nwhile " + wv + " < " + (rnd(6) + 1) + " {\n" +
      wv + " = " + wv + " + 1\n" + block(depth - 1, 1) + "}",
    simple,
  ]);
}

let prog = [
  "int a = " + rnd(10),
  "int b = " + rnd(10) + " + 1",
  "array arr = {1, 2, 3}",
  "dict d = {}",
  'string s = "x"',
  "func f0(x) -> int { return x + 1 }",
  "func f1(x) -> int { return x * 2 }",
  "func f2(x) -> int { return x - 1 }",
].join("\n") + "\n";

const n = rnd(8) + 6;
for (let i = 0; i < n; i++) prog += stmt(rnd(3)) + "\n";
prog += "print(a, b, arr.len(), d.len(), s.len())\n";
process.stdout.write(prog);
