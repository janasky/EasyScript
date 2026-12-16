// 本地验证 esc.wasm：调导出跑源码 / 工具
// 用法：
//   node wasm\run-wasm.mjs [源码文件]              跑脚本（默认内置示例）
//   node wasm\run-wasm.mjs [源码文件] [wasm路径]   指定别的 wasm（比体积/性能用）
//   node wasm\run-wasm.mjs --tool fmt|doc|lint [源码文件]   走工具导出
// 说明：wasm 按 reactor 模式编译（-mexec-model=reactor），入口是 wasi.initialize
import { readFile } from 'node:fs/promises';
import { WASI } from 'node:wasi';

const argv = process.argv.slice(2);
let tool = '';
if (argv[0] && argv[0].startsWith('--tool')) { tool = argv[1] || 'fmt'; argv.splice(0, 2); }

const srcFile = argv[0];
const wasmPath = argv[1] || 'wasm/esc.wasm';
const src = srcFile
  ? await readFile(srcFile, 'utf8')
  : 'func fib(n) { if n < 2 { return n } return fib(n-1) + fib(n-2) }\nprint("fib(15) =", fib(15))\nprint("hello from wasm")';

const wasi = new WASI({ version: 'preview1', args: ['esc'], env: {}, stdout: 1, stderr: 2 });
const mod = await WebAssembly.compile(await readFile(wasmPath));
const inst = await WebAssembly.instantiate(mod, { wasi_snapshot_preview1: wasi.wasiImport });
if (inst.exports._initialize) wasi.initialize(inst);

const ex = inst.exports;
const alloc = ex.esc_alloc, free = ex.esc_free;
if (!alloc || !free) throw new Error('缺导出 esc_alloc / esc_free');

const enc = new TextEncoder();
const srcBytes = enc.encode(src);           // 按 UTF-8 字节数，不是 UTF-16 码元数
const srcPtr = alloc(srcBytes.length + 1);
new Uint8Array(ex.memory.buffer, srcPtr, srcBytes.length).set(srcBytes);
new Uint8Array(ex.memory.buffer)[srcPtr + srcBytes.length] = 0;

const TOOLS = { fmt: 'esc_fmt', doc: 'esc_doc', lint: 'esc_lint' };
const t0 = performance.now();
let rc;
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
const ms = performance.now() - t0;
free(srcPtr);
console.error(`[wasm] ${tool ? tool + ' ' : ''}rc=${rc} 用时 ${ms.toFixed(0)}ms`);
