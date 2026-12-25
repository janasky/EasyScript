## 0.64.5 — 被 cancel 的 worker 没人 join

0.64.4 发出去之后，Linux CI（`ubuntu-22.04`、`ubuntu-24.04`、coverage 三个 job）上 `worker_sync` 变成**稳定**段错误，不是偶发：retry 也崩，Windows 反而绿。在 Ubuntu 上用 ASAN 复现，抓到 `heap-use-after-free`（`READ of size 8`，出问题的线程正是被 cancel 的那个 worker）。

### 根因

1. `workerCancel(hx)` 只是「不再等它」，线程照样把 `slow(4000)` 跑完；
2. 但 `workerWait(hx)` 拿到 `nil` 时会把槽位从 `g_workers` 里 **erase** 掉；
3. `escJoinWorkers` 遍历的是 `g_workers` → 看不到它 → `left=0`，直接放行；
4. 主线程继续走静态析构，那个线程还在解释器里读对象 → UAF。

Windows 上不崩纯粹是它跑得够快，赶在静态析构之前就结束了，不是没这个 bug。

### 修法

- 起过的槽位另存一份全量列表 `g_allWorkers`，退出时按它 join；`g_workers` 只负责按 `wid` 查。
- 超时口径从「每个线程各等 3 秒」改成**总共**等 3 秒，卡住几个不会累加成 3N 秒。
- 列表在 join 完成后才清空 —— 提前清空会让 `WorkerSlot` 在 lambda 里被释放，而 `std::thread` 处于 joinable 状态时析构会直接 `std::terminate`。

### 校验

| 项目 | 结果 |
| --- | --- |
| Linux worker_sync | 修前 3/3 SIGSEGV → 修后 40 次 0 崩 |
| Linux ASAN worker_sync | 3 次 0 报错 |
| Linux `-O0 --coverage` | 5 次 0 崩 |
| Windows worker_sync 串行 | 40 次，0 异常 |
| Windows 8 进程并发 | 160 次，0 非零退出 |
| Windows `--cov` | 60 次，0 异常 |
| 全量用例 | 233 / 233（负例 54） |
| CLI / IR / LSP / DAP / 补全 | 33 / 8 / 38 / 20 / 127，全 0 失败 |
| merge 分片检查 | 6 片，31,535 行，1084 KB |

### 资产

- `esc-0.64.5-win64.zip` — 解压即用，内含单文件解释器与源码
- `install-EasyScript.msi` — MSI 安装包
- `EasyScript-setup.exe` — 带界面的安装程序（内嵌 MSI，可选装 VS Code 扩展）
- `esc-0.9.33.vsix` — VS Code 扩展
