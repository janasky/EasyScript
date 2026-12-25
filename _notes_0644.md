## worker 偶发崩进程的老问题，这次挖到底了

0.64.3 只挡住了「退出时静态析构与 detach 线程抢堆」这一种情况，CI 里 `worker_sync` 还是偶发 `0xC0000374`、输出 0 字节。本地跑到 200 次也能复现 1 次（`0xC0000005`）。

挖下去是两个独立的问题，都不是用例的错：

1. **`g_callStack` 是全局 `vector`**。worker 是同进程的真线程，每调一个函数就 `push_back` / `pop_back` 同一个 vector。4 个 worker 并发 = 4 个线程同时改一块堆内存 —— 这就是 `0xC0000374` 的来源。改成 `thread_local`，报错时打印当前线程的调用栈，语义不变。
2. **`detach` 出去的线程被进程强杀**。`TerminateThread` 一个正卡在 `malloc` / `free` 里的线程，堆就坏了。现在句柄留在 `WorkerSlot` 里，退出前 `escJoinWorkers` 逐个 `join`（先等 `done`，3 秒等不到才 detach 兜底）。全部 join 成功就直接正常返回，连 `_Exit` 都不必用。

顺带两处并发写也加锁了：`--cov` 的命中表和 `--diagnose` 的诊断表。

### 实测（Windows，-O2）

| 项目 | 修前 | 修后 |
| --- | --- | --- |
| `worker_sync` 串行 | 200 次崩 1 次 | 300 + 150 次，0 次 |
| `worker_sync --cov` | 50 次崩 1 次 | 200 次，0 次 |
| 8 进程并发 | — | 160 次，0 非零退出 |
| 全量用例 | 233 | 233 / 233 |
| CLI / IR / LSP / DAP / 补全 | — | 33 / 8 / 38 / 20 / 127 |

### CI

去掉了 `macos-13`（Intel）job。它不只是平时排队，转成 tag-only 之后发版时照样把整次 run 卡在 queued 半小时以上；`macos-latest` 是 arm64，Intel Mac 走 Rosetta，解释器里也没有架构相关代码，那一步本来就不提供额外信号。

## 下载

- `esc-0.64.4-win64.zip` —— 解压即用，单文件 `esc.exe`，不装运行时
- `EasyScript-setup.exe` / `install-EasyScript.msi` —— 安装版，带 PATH 和文件关联
