## 0.64.8

三项顺手语法补齐，老代码一行不用改。

### `until 条件 { ... }`

条件为假就一直转，等价 `while !条件`。真关键字（不是糖函数），所以 `break` / `continue` / `loop else` / `:` 缩进块全部照常；条件每轮重新求值，不是求一次取反。

```esc
int i = 0
until i >= 3 {
    print(i)
    i++
}
```

### `for (i, v) in a`

括号可选：`for v in a` / `for (v) in a` / `for (i, v) in a` / `for (int i, int v) in a` 四种写法完全等价，`if` 过滤子句照用。C 风格 `for (init; cond; step)` 一点没动。

```esc
array a = {10, 20, 30}
for (i, v) in a if v > 15 { print(f"{i}:{v}") }
```

### `a[..]` 全切片

`..` 现在也能当切片分隔符，所以 `a[..]` / `a[..2]` / `a[2..]` / `a[1..3]` 和 `a[:]` / `a[:2]` / `a[2:]` / `a[1:3]` 一一对应，数组和字符串都支持，可链式 `a[..][1..3]`。

**顺手修掉一个真 bug**：`a[1..3]` 以前返回 `1`——`1..3` 被当成区间对象做了下标。现在正确返回 `[2, 3]`。根因是切片起点用 `parseExpr()` 时把 `..` 吃成了区间运算符，起点改用 `parseExpr(false)` 关掉区间层。

### 注意：缓存格式版本已升

`TokenType` 枚举插入了 `TOK_UNTIL`，所以：

- `BC_FMT_VER`：`escbc-5` → `escbc-6`
- `.escb` 序列化版本：2 → 3
- `ESCT` token 缓存版本：2 → 3

升级后第一次跑请删掉旧的 `test/.esc_cache/` 或任意旧 `.escb`，否则会拿旧编号去解释新枚举。

### VS Code 扩展 0.9.34

`until` 进了语法高亮、缩进规则、补全关键字表和 hover 说明。

### 校验

| 项 | 结果 |
| --- | --- |
| 用例 `run_all` | 236/236（负例 54，新增 until / forparen / slicedotdot） |
| CLI 冒烟 | 33 项 0 失败 |
| IR 往返 | 8/8 |
| LSP 冒烟 | 38 项 0 失败 |
| DAP 冒烟 | 20 项 0 失败 |
| 补全测试 | 127 / 0 |
| merge 分片 | 6 片 31,626 行 |

**下载**

- `esc-0.64.8-win64.zip` — 解压即用，含 `esc.exe`、`lib/`、`examples/`、README、CHANGELOG、VS Code 扩展
- `EasyScript-setup.exe` / `install-EasyScript.msi` — Windows 安装包
- `esc-0.9.34.vsix` — VS Code 扩展单独装
- `esc-0.64.8-linux-x64` / `esc-0.64.8-macos-arm64` — CI 构建后补上
