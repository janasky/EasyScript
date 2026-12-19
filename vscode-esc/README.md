# EasyScript · VSCode 扩展

给 `.esc` 文件提供：

- 语法高亮（关键字 / 类型 / 内置函数 / 运算符 / 数字 / 字符串 / `//`、`#`、`/* */` 三种注释，注释强制斜体）
- 高亮细节：`=>`（箭头函数）、`defer`、`static` 局部、`get`/`set` 访问器、`abstract`/`interface`、`reXxx` 正则内置、`?.`、`...`、`..` 区间、`=~`/`!~`、`using`、`namespace`、`match`、`yield`、`step`
- 括号自动配对与缩进
- 40 个代码片段：`if` `ife` `elif` `while` `for` `foreach` `func` `struct` `class` `import` `arrow` `defer` `getter` `setter` `staticvar` `namedarg` `abstract` `interface` `opover` `multassign` `multiret` `regex` `namespace` `match` `generic` …
- 语言服务（`extension.js`，不依赖 npm 包）：诊断、补全、格式化、断点调试入口、跳转定义、悬停、文档大纲
- 文件图标主题 `EasyScript Icons`：`.esc` 蓝底白 E，另配代码 / 文本 / 配置 / 网页 / 图片 / 脚本与文件夹图标

## 0.9.2 新增（注释）

- **`//` 终于有高亮了**：语法文件之前只认 `#` 和 `/* */`，`// xxx` 根本没被当注释，所以既不变灰也不斜体。
- **注释强制斜体**：`contributes.configurationDefaults` 里给 `[esc]` 定死 `fontStyle: italic`，不再看主题脸色（Dark+ 默认注释不是斜体）。
- **`/*` 自动补 `*/`**：`autoClosingPairs` 加 `{"open": "/*", "close": "*/"}`，打完 `/*` 光标直接落在中间。
- **整块注释**：选中若干行按 `Shift+Alt+A` 包成 `/* … */`，选中再打 `/*` 也能包裹；`Ctrl+/` 现在打 `//`（原来是 `#`）。
## 0.6.0 新增

**补全补强**（`.` 上真的知道你要什么）

| 你打的 | 补出来的 |
| --- | --- |
| `p.`（`P p = P()` 或 `P p`） | `P` 自己的字段、方法、getter/setter，**加上父类继承来的** |
| `this.` | 当前光标所在类的全部成员 |
| `super.` | 只列父类成员 |
| `P.`（类名） | 只列 `static` 字段 / `static func` |
| `str.`（`import lib/str.esc`，不带 as） | 模块顶层函数（裸 import 时文件名就是命名空间） |
| `j.`（`import lib/json.esc as j`） | 该模块导出；模块里写了 `export` 就只列 `export` 的那部分，不漏私有函数 |
| 别的位置 | 关键字（含 `export` / `operator` / `init` / `get` / `set` / `string`）、内置函数、29 个 lib 模块名、本文件顶层符号 |

`operator+` / `operator%%` 这类运算符重载、`init func(...)` 构造函数、`get x`/`set x` 属性、`export class` 都会被识别进补全和大纲。认不出的 `xxx.` 返回空，不乱弹关键字。

**格式化**：`Shift+Alt+F` 或右键「格式化文档」→ 调 `esc --fmt`（中间写临时文件，不污染磁盘）。做的是逗号后空格、`== != <= >= += -= *= /= %= &= |= ^= && || ?? -> =` 两侧空格、`{` 前空格、`:` 后空格（`[]` 内切片除外）；**刻意不动** `+ - * / % < >` 和缩进重排 —— 前者会和负号/指针/泛型 `f<T>` 打架，后者会破坏冒号块与花括号块混用。重复格式化结果不变（幂等）。

**调试**：编辑器右键「EasyScript: 用当前行当断点调试」，或命令面板同条目 → 在终端里起 `esc --debug <file> --break <当前行>`。提示符下用 `n` 单步、`c` 继续、`v` 看变量、`p <表达式>` 求值、`b N`/`db N`/`bl` 管断点、`l` 看源码、`bt` 调用栈、`q` 退出。

**其它**：`pack.ps1` 改用 UTF-8 明确读 `package.json`（原来在 Windows PowerShell 5.1 下中文描述乱码会让 JSON 解析直接失败）。

0.6.1 起，一行声明多个变量（`int a, b, c` / `int a = 1, b = 2` / `array p = {1}, q = {2, 3}`）里的每个名字都会进补全和大纲，不再只认第一个。

## 0.7.0 新增

**悬停（鼠标停上去就有东西看）**

| 停在 | 显示 |
| --- | --- |
| 函数名 | 完整签名 `func add(int a, int b = 2) -> int` + 每个参数的类型/默认值 + 一行「可以用命名实参 `add(b = 3)`」+ 定义在哪个文件第几行 |
| `obj.成员` | 字段类型、方法签名、getter/setter/operator 标签，以及是不是从父类继承来的 |
| `模块别名.成员` | 从哪个 `.esc` 文件导出的 |
| 类/变量/枚举 | 定义那一行原文 |
| `print` 这类内建 / `if` `while` 这类关键字 | 一句说明 |

**Problems 面板：打字即查**

原来只在打开、保存时跑 `esc --check`，现在编辑时也会检查：停止输入 500ms 后把**编辑器里的内容**写到临时文件再跑一次（不需要先保存），报错行列直接映射回当前文本。小于千行的文件基本是瞬时出红波浪线。手动触发仍是「EasyScript: 检查当前文件」。

红波浪线也收窄了：以前从错误列一直标到行尾，现在只标出错的那个记号（标识符 / 数字 / 单个符号）。

## 0.8.0 新增

**参数提示（SignatureHelp）**

打 `(` 或 `,` 就弹签名，当前参数加粗：

| 你打的 | 弹出 |
| --- | --- |
| `add(` | `func add(int a, int b = 2) -> int`，光标停在第 1 个参数 |
| `add(1,` | 同一个签名，光标跳到第 2 个参数 |
| `add(add(1, 2),` | 内层 `add(1, 2)` 的逗号不算外层，仍然停在外层第 2 个参数 |
| `f("(",` | 字符串里的 `(` 和 `,` 不干扰识别 |

函数来源：先找本文件（含类方法），没有再按 `import` 去模块文件里找同名函数，命中后签名块右上角标 `文件名:行号`。找不到函数、括号已闭合都不弹，不乱占屏幕。

## 0.9.0 新增

**诊断消息语言可选（`esc.errorLang`）**

设置里搜 `esc.errorLang`，三档：

| 值 | 效果 |
| --- | --- |
| `EN-US`（默认） | 波浪线和 ErrorLens 行尾都显示英文，和 `esc` 命令行默认一致 |
| `ZH-CN` | 中文，如 `函数参数少了 )`、`这里要一个参数名` |
| `auto` | 跟着编辑器显示语言走：中文界面用中文，其余用英文 |

```json
{ "esc.errorLang": "ZH-CN" }
```

原理：扩展调 `esc --check` 时追加 `--errorlang ZH-CN`，esc 输出的消息正文变成中文，扩展照旧解析 `line L:C: error:` 前缀（这个前缀永远是英文），所以 Problems 面板、波浪线、ErrorLens 行尾提示一起变。装了 ErrorLens 也不用另配——它显示的就是扩展给的诊断消息。

## 安装

```
code --install-extension esc-0.9.0.vsix
```

或在 VSCode 扩展面板 → `...` → 从 VSIX 安装，选择 `esc-0.9.0.vsix`。

## 文件图标

`.esc` 自带语言图标（`icons/esc-light.svg` / `esc-dark.svg`，蓝底白 E + 脚本箭头），
写在 `package.json` 的 `contributes.languages[].icon` 里。VS Code 的「语言默认图标」
会在图标主题**没有**给 `.esc` 定映射时自动顶上，所以用默认的 `Seti` 也能看到，不用切主题。

## 启用整套文件图标主题（可选）

想让整个资源管理器都换成配套配色，再手动选一次主题：

- 命令面板（`Ctrl+Shift+P`）→ `文件图标主题` → `EasyScript Icons`
- 或在 `settings.json` 里写 `"workbench.iconTheme": "esc-icons"`

想换回原来的：同一入口选回 `Seti` 或 `Minimal` 即可。

注意文件图标主题是整套覆盖的，选了它之后没映射到的扩展名会退成通用白纸图标。`icons/esc-icon-theme.json` 里已经补了 js/ts/py/cpp/md/json/yaml/html/css/png/bat/ps1 等常见扩展名，觉得不够就往 `fileExtensions` 里加一行。

## 语言服务配置

解释器路径默认先找 `<工作区>/esc/esc.exe`，再退回 PATH 里的 `esc`；也可以在设置里填 `esc.executable`。

诊断在打开 / 保存 / 打字（防抖 500ms）时都会跑 `esc --check`；想手动跑一次用命令面板的「EasyScript: 检查当前文件」。

## 自测

`extension.js` 里的解析逻辑（类成员、继承、变量类型、模块导出）不依赖 VS Code 运行，可以直接拿 node 测：

```powershell
node test-completion.js
```

它用假的 `vscode` 模块跑 `activate()`，然后喂假文档问 `p.` / `this.` / `super.` / `str.` / `j.` 各补出什么，最后真的调一次 `esc --fmt` 验格式化与幂等。

## 重新打包

```powershell
cd vscode-esc
powershell -ExecutionPolicy Bypass -File .\pack.ps1
```

版本号取自 `package.json`，产物是 `esc-<版本>.vsix`。`pack.ps1` 会一起复制 `icons\` 目录，并在 `[Content_Types].xml` 里声明 `.svg`。

## 目录

```
vscode-esc/
  package.json                  # 扩展清单（版本/语言/语法/片段/图标主题/命令/配置）
  extension.js                  # 语言服务：诊断、补全、格式化、调试、跳转、悬停、大纲
  test-completion.js            # 跑 node 就能验的自测（32+ 项）
  language-configuration.json    # 注释/括号/缩进规则
  syntaxes/esc.tmLanguage.json   # 语法高亮
  snippets/esc.json              # 代码片段
  icons/                         # 文件图标（10 个 svg + 主题清单）
    esc-icon-theme.json
  pack.ps1                       # 打包成 vsix
```

## 提醒外部编辑器用对编码

`.esc` 源文件是 UTF-8（无 BOM），换行 LF。Windows 下建议在 `settings.json` 里加：

```json
{ "files.encoding": "utf8", "files.eol": "\n" }
```
