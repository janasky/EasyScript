## 0.64.6 — write() 与真正的原地进度条

`print` 永远在末尾加 `\n`，而 `term.clearLine()` 原来写的是 `print(ESC[2K ESC[G)` —— 清完当前行立刻换行，光标跑到下一行。配上进度条的 `print`，每帧就是两行：屏幕上只剩一串空行在滚，看着像「进度条没输出」。

### 这一版

- **新增内置 `write(...)`**：参数规则跟 `print` 一致（空格拼接、可多个），但不换行、写完 `fflush(stdout)` 立刻可见。顶层裸调用不回显返回值。
- **`term` 的控制序列改走 `write`**：`clear` / `clearLine` / `moveTo` / `home` / `hideCursor` / `showCursor` 都不再带多余换行。
- 原地进度条的正确写法：`term.clearLine()` + `write(term.barCustom(...))`，循环里不要 `print`，收尾再 `print("")`。

```esc
import term

float p = 0
while p <= 1 {
    term.clearLine()
    write(term.barCustom(p, "barFit", 20, 20, "#", ".", "{percent}% {fulls}/{width}"))
    p += 0.1
    sleep(0.05)          # 秒
}
print("")
```

### 两个容易踩的点

- `pct%` **不是**合法语法：EasyScript 没有百分号字面量，`%` 只用于取模 `a % b`。百分比是 `bar` 内部 `int(pct * 100)` 算出来的，传的是 0..1 的小数。
- `barCustom` 的 `label` 可用占位符：`{pct}` `{percent}` `{fulls}` `{halfs}` `{len}` `{width}` `{total}`。

### 校验

| 项目 | 结果 |
| --- | --- |
| 全量用例 | 233 / 233（负例 54） |
| CLI / IR | 33 / 8，全 0 失败 |
| LSP / DAP / 补全 | 38 / 20 / 127，全 0 失败 |
| `term.clearLine` 字节 | `<ESC>[2K<ESC>[G`，不带 LF |
| 原地进度条实测 | 100 帧全在同一行重画（3 秒跑完） |
| merge 分片 | 6 片，31,551 行，1085 KB |

### 资产

- `esc-0.64.6-win64.zip` — 解压即用，内含单文件解释器与源码
- `install-EasyScript.msi` — MSI 安装包
- `EasyScript-setup.exe` — 带界面的安装程序（内嵌 MSI）
- `esc-0.9.33.vsix` — VS Code 扩展
