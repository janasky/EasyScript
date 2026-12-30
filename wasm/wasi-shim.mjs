// 极简 WASI(shim)：给 node 跑 esc.wasm 用，不依赖 node:wasi。
//
// 为什么不用 node 自带的 node:wasi：
//   node 22.x 的 WASI 实现（ExperimentalWarning 那个）在调用 fd_write 时有概率直接
//   段错误（SIGSEGV / 0xC0000005），同一个 wasm、同一份输入连跑 10 次能崩 3~7 次，
//   换成这里的实现后 40/40 全过。崩的不是 esc 的 C++，也不是 wasm 本身。
//
// 用法：
//   const { imports, setMemory } = createWasiImports({ args: ['esc'] })
//   const inst = await WebAssembly.instantiate(mod, { wasi_snapshot_preview1: imports })
//   setMemory(inst.exports.memory)    // 必须在 _initialize 之前
//   inst.exports._initialize()
//
// 只实现 esc 用到的那几个调用：fd_write / fd_read / fd_close / fd_fdstat_get /
// fd_seek / fd_prestat_* / path_open / readlink / environ_* / args_* /
// clock_time_get / random_get / sched_yield / proc_exit。其余一律返回 ENOSYS(52)。

import { writeSync, readSync } from 'node:fs';

const E = {
  SUCCESS: 0,
  BADF: 8,
  INVAL: 28,
  NOSYS: 52,
  NOENT: 44,
  NOTCAPABLE: 76,
  SPIPE: 70,
};

// WASI clock id -> 用哪个时间源；esc 只用到 realtime(0) / monotonic(1)
function nowNs(id) {
  if (id === 1) return BigInt(Math.round(performance.now() * 1e6)) * 1000n;
  const ms = Date.now();
  return BigInt(ms) * 1000000n;
}

export function createWasiImports(opts = {}) {
  const argv = opts.args && opts.args.length ? opts.args : ['esc'];
  let memory = null;

  const dv = () => new DataView(memory.buffer);
  const u8 = () => new Uint8Array(memory.buffer);

  function writeToFd(fd, chunks) {
    if (!chunks.length) return;
    const buf = Buffer.concat(chunks);
    if (!buf.length) return;
    try {
      writeSync(fd === 2 ? 2 : 1, buf);
    } catch {
      // 输出端关了就当写成功，别让脚本因为 EPIPE 挂掉
    }
  }

  const impl = {
    // ---- 输出 ----
    fd_write(fd, iovs, iovsLen, nwrittenPtr) {
      const v = dv();
      const chunks = [];
      let total = 0;
      for (let i = 0; i < iovsLen; i++) {
        const ptr = v.getUint32(iovs + i * 8, true);
        const len = v.getUint32(iovs + i * 8 + 4, true);
        if (!len) continue;
        chunks.push(Buffer.from(new Uint8Array(memory.buffer, ptr, len)));
        total += len;
      }
      writeToFd(fd, chunks);
      if (nwrittenPtr) v.setUint32(nwrittenPtr, total, true);
      return E.SUCCESS;
    },

    // ---- 输入（stdin）----
    fd_read(fd, iovs, iovsLen, nreadPtr) {
      const v = dv();
      let total = 0;
      for (let i = 0; i < iovsLen; i++) {
        const ptr = v.getUint32(iovs + i * 8, true);
        const len = v.getUint32(iovs + i * 8 + 4, true);
        if (!len) continue;
        const buf = Buffer.alloc(len);
        let got = 0;
        if (fd === 0) {
          try {
            got = readSync(0, buf, 0, len, null);
          } catch {
            got = 0; // EOF / 不是终端
          }
        }
        if (got > 0) new Uint8Array(memory.buffer, ptr, got).set(buf.subarray(0, got));
        total += got;
        if (got < len) break; // 读不满就返回，调用方会再要
      }
      if (nreadPtr) v.setUint32(nreadPtr, total, true);
      return E.SUCCESS;
    },

    // ---- 文件系统：esc 在 wasm 里走内存伪文件，真 FS 全部拒绝 ----
    fd_close() {
      return E.SUCCESS;
    },
    fd_seek() {
      return E.SPIPE;
    },
    fd_fdstat_get(fd, ptr) {
      const v = dv();
      v.setUint8(ptr, 2); // filetype = character_device
      v.setUint16(ptr + 2, 0, true); // flags
      v.setBigUint64(ptr + 8, 0n, true);
      v.setBigUint64(ptr + 16, 0n, true);
      return E.SUCCESS;
    },
    fd_fdstat_set_flags() {
      return E.SUCCESS;
    },
    fd_prestat_get() {
      return E.BADF; // 没有 preopen，wasilibc 的 populate_preopens 到此收工
    },
    fd_prestat_dir_name() {
      return E.BADF;
    },
    path_open() {
      return E.NOTCAPABLE;
    },
    path_readlink(pathPtr, bufPtr, bufLen, usedPtr) {
      if (usedPtr) dv().setUint32(usedPtr, 0, true);
      return E.INVAL;
    },
    readlink(pathPtr, bufPtr, bufLen, usedPtr) {
      if (usedPtr) dv().setUint32(usedPtr, 0, true);
      return E.INVAL;
    },

    // ---- 环境 ----
    environ_sizes_get(countPtr, sizePtr) {
      const v = dv();
      v.setUint32(countPtr, 0, true);
      v.setUint32(sizePtr, 0, true);
      return E.SUCCESS;
    },
    environ_get() {
      return E.SUCCESS;
    },
    args_sizes_get(countPtr, sizePtr) {
      const v = dv();
      const bytes = argv.reduce((n, s) => n + Buffer.byteLength(s) + 1, 0);
      v.setUint32(countPtr, argv.length, true);
      v.setUint32(sizePtr, bytes, true);
      return E.SUCCESS;
    },
    args_get(argvPtrPtr, bufPtr) {
      const v = dv();
      let p = bufPtr;
      const bytes = u8();
      for (let i = 0; i < argv.length; i++) {
        v.setUint32(argvPtrPtr + i * 4, p, true);
        const enc = Buffer.from(argv[i] + '\0', 'utf8');
        bytes.set(enc, p);
        p += enc.length;
      }
      return E.SUCCESS;
    },

    // ---- 杂项 ----
    clock_time_get(id, precision, outPtr) {
      dv().setBigUint64(outPtr, nowNs(id), true);
      return E.SUCCESS;
    },
    clock_res_get(id, outPtr) {
      dv().setBigUint64(outPtr, 1000n, true);
      return E.SUCCESS;
    },
    random_get(ptr, len) {
      const b = new Uint8Array(memory.buffer, ptr, len);
      for (let i = 0; i < len; i++) b[i] = (Math.random() * 256) | 0;
      return E.SUCCESS;
    },
    sched_yield() {
      return E.SUCCESS;
    },
    proc_exit(code) {
      const err = new Error('proc_exit(' + code + ')');
      err.procExitCode = code;
      throw err;
    },
  };

  // 没实现的调用一律回 ENOSYS，别让 instantiate 因为缺 import 就失败
  const imports = new Proxy(impl, {
    get(target, name) {
      if (typeof name === 'string' && name in target) return target[name];
      if (typeof name !== 'string') return undefined;
      return () => E.NOSYS;
    },
  });

  return {
    imports,
    setMemory(m) {
      memory = m;
    },
  };
}
