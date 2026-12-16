/*
 * EasyScript Playground —— 浏览器里直接跑 esc.wasm（wasi 目标）
 *
 * 组成：
 *   1. 一个够用的 WASI preview1 shim（只实现 esc 真正会调的导入）
 *   2. 一个极简编辑器（textarea + 行号）+ 输出面板
 *   3. esc_run(srcPtr, langPtr) 调用，输出靠 fd_write 抓
 *
 * 为什么每次运行都新建实例：解释器的全局状态（函数表、作用域、生成器栈）都在
 * wasm 的线性内存里，重建实例 = 干净的新进程，和命令行 `esc x.esc` 语义一致，
 * 而且比在 C 里加 reset 逻辑可靠得多。模块本身缓存复用，新建实例只要几毫秒。
 */
(function () {
  "use strict";

  const ERRNO_SUCCESS = 0, ERRNO_BADF = 8, ERRNO_INVAL = 28, ERRNO_NOSYS = 52;

  // ---------- WASI preview1 shim ----------
  // esc 只需要 fd_write/fd_read/clock/random/fd_fdstat_get 这一小撮；
  // 其余一律回 NOSYS，让 libc 走「不支持」路径而不是崩掉。
  function makeWasi(host) {
    const dec = new TextDecoder("utf-8");
    const enc = new TextEncoder();
    let mem = null;

    function view() { return new DataView(mem.buffer); }
    function u8() { return new Uint8Array(mem.buffer); }

    function writeFd(fd, iovs, iovsLen, nwritten) {
      const v = view();
      let total = 0;
      let out = [];
      for (let i = 0; i < iovsLen; i++) {
        const ptr = v.getUint32(iovs + i * 8, true);
        const len = v.getUint32(iovs + i * 8 + 4, true);
        const bytes = u8().slice(ptr, ptr + len);
        out.push(bytes);
        total += len;
      }
      // 合并后一次解码：esc 一次 fd_write 通常就是半行，分开解会切坏多字节字符
      let merged = new Uint8Array(total);
      let off = 0;
      for (const b of out) { merged.set(b, off); off += b.length; }
      host.write(fd, dec.decode(merged));
      v.setUint32(nwritten, total, true);
      return ERRNO_SUCCESS;
    }

    const raw = {
      args_get() { return ERRNO_NOSYS; },
      args_sizes_get(argcPtr, argvBufSizePtr) {
        view().setUint32(argcPtr, 0, true);
        view().setUint32(argvBufSizePtr, 0, true);
        return ERRNO_SUCCESS;
      },
      environ_get() { return ERRNO_NOSYS; },
      environ_sizes_get(countPtr, sizePtr) {
        view().setUint32(countPtr, 0, true);
        view().setUint32(sizePtr, 0, true);
        return ERRNO_SUCCESS;
      },
      clock_res_get(id, outPtr) { view().setBigUint64(outPtr, 1000n, true); return ERRNO_SUCCESS; },
      clock_time_get(id, precision, outPtr) {
        // id 0 = REALTIME（Date.now），1/2/3 = MONOTONIC（performance.now）
        const ns = id === 0 ? BigInt(Date.now()) * 1000000n : BigInt(Math.round(performance.now() * 1e6));
        view().setBigUint64(outPtr, ns, true);
        return ERRNO_SUCCESS;
      },
      fd_close() { return ERRNO_SUCCESS; },
      fd_fdstat_get(fd, statPtr) {
        // libc 启动时会问「这是不是终端」，不实现会被当成文件
        const v = view();
        v.setUint8(statPtr + 0, 2);       // fs_filetype = character_device
        v.setUint16(statPtr + 2, 0, true);
        v.setBigUint64(statPtr + 8, 0xffffffffffffffffn, true);
        v.setBigUint64(statPtr + 16, 0xffffffffffffffffn, true);
        return ERRNO_SUCCESS;
      },
      fd_filestat_get() { return ERRNO_NOSYS; },
      fd_prestat_get() { return ERRNO_BADF; },   // 没有 preopen 目录
      fd_prestat_dir_name() { return ERRNO_BADF; },
      fd_read(fd, iovs, iovsLen, nreadPtr) {
        // 浏览器里没有 stdin：立刻给 EOF，input() 拿到空串而不是卡死
        view().setUint32(nreadPtr, 0, true);
        return ERRNO_SUCCESS;
      },
      fd_seek() { return ERRNO_NOSYS; },
      fd_write: writeFd,
      path_open() { return ERRNO_NOSYS; },
      proc_exit(code) { host.exit(code); return ERRNO_SUCCESS; },
      random_get(bufPtr, len) {
        const bytes = u8();
        if (window.crypto && crypto.getRandomValues) {
          const CH = 4096;
          for (let o = 0; o < len; o += CH) {
            const n = Math.min(CH, len - o);
            crypto.getRandomValues(bytes.subarray(bufPtr + o, bufPtr + o + n));
          }
        } else {
          for (let i = 0; i < len; i++) bytes[bufPtr + i] = (Math.random() * 256) | 0;
        }
        return ERRNO_SUCCESS;
      },
      sched_yield() { return ERRNO_SUCCESS; }
    };

    // 兜底：wasm 里 libc 静态引用了 fd_readdir / fd_renumber / path_open /
    // path_filestat_get / path_rename / path_unlink_file 等一堆文件系统导入。
    // 少实现一个，WebAssembly.instantiate 就直接 LinkError 整个跑不起来。
    // 所以用 Proxy 补齐：没写的返回 NOSYS，让 libc 走「不支持」分支。
    const wasi = new Proxy(raw, {
      get(t, k) {
        if (k in t) return t[k];
        if (typeof k !== "string") return undefined;
        return () => ERRNO_NOSYS;
      }
    });

    return {
      imports: { wasi_snapshot_preview1: wasi },
      bind(instance) { mem = instance.exports.memory; }
    };
  }

  // ---------- 页面 ----------
  const ta = document.getElementById("code");
  const out = document.getElementById("out");
  const runBtn = document.getElementById("run");
  const status = document.getElementById("status");
  const samples = document.getElementById("samples");

  const SAMPLES = {
    "hello": `print("你好，EasyScript")
print("1 + 2 * 3 = " + str(1 + 2 * 3))
`,
    "fib": `func fib(n) -> int {
    if n < 2 { return n }
    return fib(n - 1) + fib(n - 2)
}
for i = 0, i < 12, i++ {
    print("fib(" + str(i) + ") = " + str(fib(i)))
}
`,
    "struct": `enum Color { RED, GREEN, BLUE }
struct Point { int x; int y }
var p = Point(3, 4)
print("p.x = " + str(p.x))
print("GREEN.ordinal() = " + str(Color.GREEN.ordinal()))
`,
    "fstring": `var name = "esc"
var n = 6
print("hi \${name}, n*n = \${n * n}")
`
  };

  let wasmBytes = null;
  let module = null;

  async function loadWasm() {
    if (module) return module;
    if (!wasmBytes) {
      const res = await fetch("esc.wasm");
      if (!res.ok) throw new Error("拿不到 esc.wasm（HTTP " + res.status + "）");
      wasmBytes = await res.arrayBuffer();
    }
    module = await WebAssembly.compile(wasmBytes);
    return module;
  }

  function setStatus(t, bad) {
    status.textContent = t;
    status.className = bad ? "status bad" : "status";
  }

  async function run() {
    runBtn.disabled = true;
    out.textContent = "";

    // 输出缓冲：一次 run 的所有 stdout/stderr 都往这里追加。
    // 必须定义在 try 之外 —— catch 里还要把已经吐出来的半行刷掉。
    let buf = "";
    let pending = "";
    function flush() {
      if (!pending) return;
      const s = pending;
      pending = "";
      writeOut(s);          // 模块级 writeOut：追加到 #out 并滚到底
    }
    function collect(s) {
      pending += s;
      // 攒到换行再刷，避免半行抖动；超长也先吐出来
      if (pending.indexOf("\n") >= 0 || pending.length > 8192) flush();
    }

    setStatus("编译中…");
    try {
      const mod = await loadWasm();

      const wasi = makeWasi({
        write(fd, s) {
          buf += s;
          collect(s);
        },
        exit(code) { throw { escExit: code }; }
      });

      const instance = await WebAssembly.instantiate(mod, wasi.imports);
      wasi.bind(instance);
      const ex = instance.exports;
      // reactor 模式编译（-mexec-model=reactor）：入口是 _initialize（跑全局构造），
      // 不是 _start —— 后者会进 REPL 读 stdin，浏览器里没人给它
      if (ex._initialize) ex._initialize();
      if (!ex.esc_run) throw new Error("esc.wasm 里没有 esc_run 导出");

      const src = ta.value;
      const memory = ex.memory;
      // 必须按 UTF-8 字节数分配：src.length 是 UTF-16 码元数，中文/emoji 会大于
      // 字节数，按前者分配再用 encodeInto 写就会把源码尾部截掉（"少了一半括号"的元凶）
      const srcBytes = new TextEncoder().encode(src);
      const srcPtr = ex.esc_alloc(srcBytes.length + 1);
      new Uint8Array(memory.buffer, srcPtr, srcBytes.length).set(srcBytes);
      new Uint8Array(memory.buffer)[srcPtr + srcBytes.length] = 0;

      // 报错语言：中文提示更贴近本仓库的默认风格
      const lang = new TextEncoder().encode("ZH-CN");
      const langPtr = ex.esc_alloc(lang.length + 1);
      new Uint8Array(memory.buffer, langPtr, lang.length).set(lang);
      new Uint8Array(memory.buffer)[langPtr + lang.length] = 0;

      setStatus("运行中…");
      let rc;
      try {
        rc = ex.esc_run(srcPtr, langPtr);
      } catch (e) {
        if (e && typeof e === "object" && "escExit" in e) rc = e.escExit;
        else throw e;
      }
      flush();
      setStatus(rc === 0 ? "完成（退出码 0）" : "结束（退出码 " + rc + "）", rc !== 0);
      if (!buf) writeOut("（没有输出）");
      flush();
      ex.esc_free(srcPtr);
      ex.esc_free(langPtr);
    } catch (e) {
      flush();
      out.textContent += "\n[playground] " + (e && e.message ? e.message : String(e)) + "\n";
      setStatus("出错了", true);
    } finally {
      runBtn.disabled = false;
    }
  }

  function writeOut(s) {
    out.textContent += s;
    out.scrollTop = out.scrollHeight;
  }

  // 行号
  const gutter = document.getElementById("gutter");
  function syncGutter() {
    const n = ta.value.split("\n").length;
    let s = "";
    for (let i = 1; i <= n; i++) s += i + "\n";
    gutter.textContent = s;
  }

  ta.addEventListener("input", syncGutter);
  ta.addEventListener("scroll", () => { gutter.scrollTop = ta.scrollTop; });
  ta.addEventListener("keydown", (ev) => {
    if (ev.key === "Tab") {
      ev.preventDefault();
      const p = ta.selectionStart, q = ta.selectionEnd;
      ta.value = ta.value.slice(0, p) + "    " + ta.value.slice(q);
      ta.selectionStart = ta.selectionEnd = p + 4;
      syncGutter();
    }
    if ((ev.ctrlKey || ev.metaKey) && ev.key === "Enter") { ev.preventDefault(); run(); }
  });

  runBtn.addEventListener("click", run);
  document.getElementById("clear").addEventListener("click", () => {
    ta.value = ""; out.textContent = ""; syncGutter(); setStatus("就绪"); ta.focus();
  });
  samples.addEventListener("change", () => {
    const k = samples.value;
    if (SAMPLES[k]) { ta.value = SAMPLES[k]; syncGutter(); setStatus("已载入示例：" + k); }
  });

  ta.value = SAMPLES["hello"];
  syncGutter();
  setStatus("就绪（Ctrl/Cmd + Enter 运行）");
  loadWasm().then(() => setStatus("就绪（Ctrl/Cmd + Enter 运行）")).catch((e) => setStatus(e.message, true));
})();
