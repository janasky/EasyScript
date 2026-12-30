// 本地验证 esc.wasm：调导出跑源码 / 工具
// 用法：
//   node wasm\run-wasm.mjs [源码文件]                       跑脚本（默认内置示例）
//   node wasm\run-wasm.mjs [源码文件] [wasm路径]            指定别的 wasm（比体积/性能用）
//   node wasm\run-wasm.mjs --tool fmt|doc|lint [源码文件]    走工具导出
//
// wasm 按 reactor 模式编译（wasi-sdk 的 crt1-reactor.o），入口是 _initialize。
// WASI 用同目录 wasi-shim.mjs，不用 node:wasi —— node 22 自带的那份 fd_write
// 有概率段错误（同一 wasm 连跑 10 次崩 3~7 次），见 wasi-shim.mjs 顶部说明。
import { readFile } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import { createWasiImports } from './wasi-shim.mjs';

const argv = process.argv.slice(2);
let tool = '';
if (argv[0] && argv[0].startsWith('--tool')) {
  tool = argv[1] || 'fmt';
  argv.splice(0, 2);
}

const srcFile = argv[0];
const wasmPath = argv[1] || fileURLToPath(new URL('./esc.wasm', import.meta.url));
const src = srcFile
  ? await readFile(srcFile, 'utf8')
  : 'func fib(n) { if n < 2 { return n } return fib(n-1) + fib(n-2) }\nprint("fib(15) =", fib(15))\nprint("hello from wasm")';

const wasi = createWasiImports({ args: ['esc'] });
const mod = await WebAssembly.compile(await readFile(wasmPath));
const inst = await WebAssembly.instantiate(mod, { wasi_snapshot_preview1: wasi.imports });

const ex = inst.exports;
wasi.setMemory(ex.memory); // 必须在 _initialize 之前
if (ex._initialize) ex._initialize();

const alloc = ex.esc_alloc;
const free = ex.esc_free;
if (!alloc || !free) throw new Error('缺导出 esc_alloc / esc_free');

const enc = new TextEncoder();
function putStr(s) {
  const bytes = enc.encode(s);           // 按 UTF-8 字节数，不是 UTF-16 码元数
  const ptr = alloc(bytes.length + 1);
  new Uint8Array(ex.memory.buffer, ptr, bytes.length).set(bytes);
  new Uint8Array(ex.memory.buffer)[ptr + bytes.length] = 0;
  return ptr;
}

const srcPtr = putStr(src);
const TOOLS = { fmt: 'esc_fmt', doc: 'esc_doc', lint: 'esc_lint' };

const t0 = performance.now();
let rc;
try {
  if (tool) {
    const fn = ex[TOOLS[tool]];
    if (typeof fn !== 'function') throw new Error('没有导出 ' + TOOLS[tool] + '（重新编 wasm）');
    rc = fn(srcPtr);
  } else {
    const langPtr = alloc(6);
    new Uint8Array(ex.memory.buffer, langPtr, 6).set(enc.encode('ZH-CN'));
    rc = ex.esc_run(srcPtr, langPtr);
    free(langPtr);
  }
} catch (e) {
  if (e && e.procExitCode !== undefined) {
    console.error(`[wasm] proc_exit(${e.procExitCode})`);
    process.exit(e.procExitCode || 1);
  }
  throw e;
}
const ms = performance.now() - t0;
free(srcPtr);

console.error(`[wasm] ${tool ? tool + ' ' : ''}rc=${rc} 用时 ${ms.toFixed(0)}ms`);
if (rc) process.exitCode = 1;
