// 本地验证 esc.wasm：调 esc_run 跑一段 EasyScript 源码
// 用法：node wasm\run-wasm.mjs [源码文件] [默认: 内置示例]
// 说明：wasm 按 reactor 模式编译（-mexec-model=reactor），入口是 wasi.initialize
import { readFile } from 'node:fs/promises';
import { WASI } from 'node:wasi';

const wasmPath = 'wasm/esc.wasm';
const src = process.argv[2]
  ? await readFile(process.argv[2], 'utf8')
  : 'func fib(n) { if n < 2 { return n } return fib(n-1) + fib(n-2) }\nprint("fib(15) =", fib(15))\nprint("hello from wasm")';

const wasi = new WASI({ version: 'preview1', args: ['esc'], env: {}, stdout: 1, stderr: 2 });
const mod = await WebAssembly.compile(await readFile(wasmPath));
const inst = await WebAssembly.instantiate(mod, { wasi_snapshot_preview1: wasi.wasiImport });
if (inst.exports._initialize) wasi.initialize(inst);

const mem = inst.exports.memory;
const alloc = inst.exports.esc_alloc;
const run = inst.exports.esc_run;
if (!alloc || !run) throw new Error('缺导出 esc_alloc / esc_run');

const enc = new TextEncoder();
const srcPtr = alloc(src.length + 1);
new Uint8Array(mem.buffer, srcPtr, src.length).set(enc.encode(src));
const langPtr = alloc(5);
new Uint8Array(mem.buffer, langPtr, 5).set(enc.encode('ZH-CN'));

const t0 = performance.now();
const rc = run(srcPtr, langPtr);
const ms = performance.now() - t0;
console.error(`[wasm] esc_run rc=${rc} 用时 ${ms.toFixed(0)}ms`);
