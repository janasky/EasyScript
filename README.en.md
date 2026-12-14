# EasyScript

A small scripting language written in C++17. The whole interpreter is **one file** (`esc/esc.cpp`),
about 21k lines, with no build system, no external dependencies, and no separate compiler stage —
it parses and executes as it goes. Strings are UTF-8 native (length and indexing count characters,
not bytes), braces and indentation are interchangeable, and 38 standard-library modules ship as
plain `.esc` files.

Current version `0.54.0` (`esc -v`). Change log: [CHANGELOG.md](CHANGELOG.md).
中文说明：[README.md](README.md).

## Quick start

```bat
esc\build.bat                      :: build esc\esc.exe, then run the regression suite
esc\esc.exe test\hello.esc         :: run a script
esc\esc.exe --check test\if.esc    :: syntax check only
esc\esc.exe                        :: no argument -> REPL (one statement per line, `exit` to leave)
```

On Linux / macOS:

```bash
g++ esc/esc.cpp -o esc/esc -std=c++17 -O2 -pthread
./esc/esc test/hello.esc
```

## Install

Prebuilt Windows packages are on [GitHub Releases](https://github.com/janasky/EasyScript/releases/latest):

| File | What it is |
|---|---|
| `EasyScript-setup.exe` | one-page GUI installer, embeds the MSI, optional `code --install-extension`; `/S` for silent install |
| `install-EasyScript.msi` | per-user MSI (`%LOCALAPPDATA%\EasyScript`), no admin needed, appends PATH and registers the `.esc` association |
| `esc-<version>-win64.zip` | portable: unzip and run, nothing installed |

Linux and macOS binaries are built by CI on every push — grab the `esc-linux-x64` /
`esc-macos-arm64` artifacts from the Actions run, or compile from source with the two lines above.

## Command line

```
esc --check <file>            syntax check only
esc --time <file>             print total milliseconds
esc --profile <file>          per-function self / total time table
esc --fmt <file>              format in place (--fmt-check to verify idempotence)
esc --doc <file>              export class / struct / enum / func with their `//` comments as markdown
esc --watch <file>            re-run whenever the file changes (fresh process each run)
esc --diagnose <file>         emit JSON diagnostics (what the VS Code extension uses)
esc --bc <in.esc> <out.escb>  compile to bytecode; `esc out.escb` runs it (incremental: per-file token cache in `.esc_cache/`, only changed files are re-lexed)
esc --build <in.esc> <exe>    bundle the script (plus imported libs/packages) into a standalone exe (skipped when nothing changed)
esc --add <owner/repo[@tag]>  install a package from GitHub
esc --pkg list | search <kw> | outdated | upgrade [name] | update | remove <name>[@ver]
esc --errorlang ZH-CN         localize error messages (default EN-US)
esc --stop-on-error           abort at the first error (default: collect and keep going)
esc -v | -h
```

Exit codes: `0` ok · `1` errors were collected · `2` bad arguments / missing file · `n` from `exit(n)`.

## Syntax at a glance

```esc
# variables are declared with a type or with var/let
int a = 0
var s = "hi"
float avg = 3.5

# string interpolation; expressions inside {} are evaluated
print(f"{a} squared is {a * a}")

# functions, with an optional return type
func add(a, b) -> int { return a + b }

# C-style loop, or foreach over arrays / dicts / strings / ranges
for i = 0, i < 10, i++ { print(i) }
foreach x in {1, 2, 3} { print(x) }
for x in 0..=5 { print(x) }

# classes, generics, closures, generators (yield), operator overloading, getter/setter
class Box<T> {
    T value
    Box(T v) { this.value = v }
    T get() { return this.value }
}

# modules: `import` searches cwd, script dir (3 levels up), exe dir, $ESC_LIB, ~/.esc/lib
import "math.esc" as m
import codec
print(m.sqrt(16.0))

# comprehensions: optional `if` filter, two variables give index/key + value,
# the source may be an array, a dict or a string (loop vars never leak outside)
dict d = {"a": 1, "b": 2}
print({k + "=" + str(v) for k, v in d})      # [a=1, b=2]
print({x for x in 0..8 if x % 2 == 0})       # [0, 2, 4, 6]
# dict comprehension keeps keys as text, same key as d[1] / d["1"]
print({k: v * 2 for k, v in d})              # {a: 2, b: 4}
print({k: v for k, v in d if v > 1})         # {b: 2}

# `for ... if ...` filters the source (array / dict / string; generators drain first, 200k cap)
for x in {1, 2, 3, 4} if x > 2 { print(x) }   # 3 4
for k, v in d if v >= 2 { print(k, v) }       # b 2

# non-destructive update: `with` returns a copy and leaves the original alone
dict d2 = d with {"c": 3}
class Pt { int x = 1 }
Pt p = Pt()
Pt q = p with {x = 9}                        # q.x is 9, p.x stays 1

# safe navigation walks the whole chain: once a link is null, later .x / [i] / calls are skipped
print(null?.a[0].b)                          # null
funcref cb = null
print(cb?.(1))                               # null (args not evaluated); non-null means a plain cb(1)

# dict merge / delete / literal spread (all return a new dict, originals untouched)
dict base = {"x": 1, "y": 2}
print(base + {"y": 9})                       # {x: 1, y: 9}
print(base - {"x": 1})                       # {y: 2}
print({...base, ...{"z": 3}})                # {x: 1, y: 2, z: 3}

# switch takes bare `when` arms, and multi-assign also accepts a parenthesised form
print(switch (p.x) { when p.x > 5: "big" default: "small" })
int u = 0
int v = 0
(u, v = 9) = {1}                             # u gets 1, v falls back to the default 9

# pipelines take user functions, function values, or a builtin on the right
print(5 |> sqrt)                             # 2.2360679775
print(100 |> sqrt |> sqrt(2))                # chained
print({1, 2, 3} |> len)                      # 3
# if the left value has a method of that name, it is called as a method
print({1, 2, 3} |> map(func(x) { return x * x }))   # [1, 4, 9]
print({1, 2, 3} |> sum)                      # 6

# enum members may carry any value: text, numbers, expressions.
# A member without `=` continues the previous number (+1); text values do not step.
enum Color { RED = "red", GREEN = "green", BLUE = "blue" }
print(Color.RED)                             # red
Color c = Color.BLUE                         # type check accepts text members too
enum Code { OK = 200, NOTFOUND = 404 }
print(Code.NOTFOUND)                         # 404

# `-> (int a, int b)` is a named multi-value return (same as `-> {int, int}`: it yields an array)
func two() -> (int a, int b) { return (1, 2) }
int x, y = two()
print(x, y)                                  # 1 2

# `match` also works as a statement; `_` is the wildcard pattern, `case` is optional
match 42 {
    1: print("one")
    0..=99: print("in range")
    _: print("other")
}
print(match 3 { 1: "one"  3: "three"  _: "other" })
# one arm may list several patterns, destructuring can be mixed in
print(match {1, 2} { {a, b}, "zz": a + b, _: 0 })       # 3
print(match 5 { 1, 2, 3..=5: "small", _: "big" })       # small
```

Exceptions use `Error` subclasses with `try` / `catch` / `finally`; `throw`, `defer`,
named arguments, `int?` nullables, three-way comparators and method references are all in the
Chinese README with runnable examples.

### Patterns, types and decorators (0.54.0)

```esc
print("%d" % 5)                    # 5 — string on the left means printf-style formatting
print("%s-%d" % {"a", 2})          # a-2
print(match 3 { 1 | 2: "small"; 3 | 4: "mid"; default: "other" })
print(match {} { {}: "empty"; default: "nonempty" })
print(match 7 { n when n > 5: "gt5"; default: "le5" })   # `when` is a guard like `if`

int a = 0
int b = 0
{a, b} = {7, 8}                    # destructuring assignment into existing vars
int p, {q, r} = {5, {6, 7}}        # nested patterns in a declaration

str s = if 10 > 3 { "big" } elif 2 > 1 { "mid" } else { "small" }   # if as an expression
print({1, 2} is array)             # builtin type test
print("12" as int)                 # cast: str/int/float/chr/array/dict/class
try { throw 42 } catch (int|str e) { print("got", e) }
assert 2 > 1, "sanity"             # statement form, assert(...) still works
print(2 <=> 5)                     # -1 (three-way compare); === / !== also accepted

enum Color { RED, GREEN; func describe(Color c) -> str { return "color=" + str(c) } }
print(Color.describe(Color.GREEN))

@memo
func fib(int n) -> int { if n < 2 { return n } return fib(n-1) + fib(n-2) }
async func twice(int x) -> int { return x * 2 }
print(await twice(21))             # async/await parse and run synchronously; use thread for real concurrency
```

## Standard library

38 plain `.esc` modules in `lib/`: `algo` `array` `bitset` `codec` `csv` `data` `date` `deque`
`dict` `fmt` `game` `hash` `heap` `http` `ini` `io` `json` `list` `log` `mat` `math` `num` `path`
`queue` `rand` `regex` `set` `stack` `stats` `store` `str` `sys` `table` `test` `text` `time`
`uuid` `window`.

## Packages

A package is just a GitHub repository containing `.esc` files (usually under `lib/`). It installs
into `~/.esc/pkg/<repo>/<version>/` and is imported as `import "pkg:<name>"`.

```bash
esc --add janasky/EasyScript-lib@v1.2   # pin a tag; omit @tag for latest
esc --pkg search json                   # search the package index
esc --pkg list                          # what is installed (version, files, local HEAD sha)
esc --pkg outdated                      # which latest packages have new commits upstream
esc --pkg upgrade [name]                # reinstall latest packages (pinned tags untouched)
```

Install writes `~/.esc/pkg/<repo>/<version>/.pkgmeta` (`owner` / `repo` / `ver` / `sha` / `url`);
`outdated` compares that sha with the remote `commits/HEAD`, `upgrade` swaps directories only
after the new copy unpacked successfully.

## Network in scripts

`download(url[, path])` and `fetch(url)` are builtins; they shell out to the system `curl` and
accept only `http://` / `https://`. `download` returns `true` / `false`, `fetch` returns the body
as a string (empty on failure). Relative paths are resolved against the current working directory.

```esc
download("https://example.com/data.csv", "data.csv")
str txt = fetch("https://janasky.github.io/EasyScript/pkg-index.txt")
```

The index is a plain-text manifest (`docs/pkg-index.txt`, published at
`https://janasky.github.io/EasyScript/pkg-index.txt`), cached in `~/.esc/pkg/index.txt`;
`ESC_PKG_INDEX` overrides the URL. Downloads use the system `curl`/`tar` — no third-party
storage or mirrors.

## Performance

`bench/bench.esc`, same machine (i5-1135G7, Windows), median of 3 runs:

| Benchmark | 0.42.5 | 0.43.0 | 0.44.0 | 0.46.0 |
|---|---|---|---|---|
| 300k loop iterations with `i % 7` | 2573 ms | 1343 ms | 154 ms | 150 ms |
| 200k function calls | 2728 ms | 1891 ms | 1953 ms | 1105 ms |
| 200k array pushes | 1879 ms | 1045 ms | 58 ms | 53 ms |
| 20k dict writes | 214 ms | 117 ms | 125 ms | 122 ms |
| 2k string concatenations | 22 ms | 11 ms | 10 ms | 10 ms |
| recursive `fib(22)` | 1242 ms | 1003 ms | 1020 ms | 1070 ms |
| 300k **empty** loop iterations | 1111 ms | 17 ms | 15 ms | 15 ms |

0.43.0 added a fast path for the standard counting loop: once `for` recognizes
`IDENT (< <= > >= == !=) (number|variable)` plus `IDENT++` / `IDENT--`, it reads and writes the
variable directly instead of re-lexing and re-parsing the condition and step every iteration.

0.44.0 finished the other half: a loop body that is just `IDENT = IDENT/number` chained with
`+ - * / %`, or `IDENT.push(expr)`, is pre-compiled into a small postfix program, so the body
stops going through lexer → parser → evaluator too. Anything else (or a value that is not a
plain int/float) falls back to the original path for that iteration, so semantics are unchanged —
the full 190-case suite passes on Windows and Linux.

0.46.0 added a third fast path, this one for function bodies: if a function body is nothing but
`return <expr>` where the expression is identifiers/numbers joined by `+ - * / %`, and every
identifier is a fixed parameter of that function, the body is compiled once into a postfix program
and later calls just compute it from the arguments — no frame, no token replay, no copy of the
function definition. Anything outside that shape (reference parameters, defaults, closures, statics,
`defer`, varargs, user-defined top-level `operator` overloads, generic instances, division by zero)
falls back to the original path, so semantics are unchanged; `test/fastret.esc` plus a
`test/fastret_error.esc` negative case pin this down.

What is still slow: recursion (`fib(22)` ≈ 1 s) — each level still builds a frame and replays tokens
because its body contains an `if` and a recursive call.

## Editor support

VS Code extension in `vscode-esc/` (0.9.20): syntax highlighting, bracket matching, live
diagnostics through the real interpreter, hover with signatures, completion (class members,
getters, module aliases, operators), formatting, breakpoint debugging, go-to-definition, outline.
Not published to the Marketplace — build the `.vsix` with `pack.ps1` and install it with
`code --install-extension`.

Since 0.44.0 the interpreter also speaks LSP itself: `esc --lsp` runs a stdio JSON-RPC server
with initialize, document sync, completion, hover and diagnostics (diagnostics reuse the
parse-only path). Any LSP-capable editor (Neovim, Emacs, Sublime…) can point at it directly.

Since 0.45.0 there is `thread`: `int h = thread("worker.esc", "arg")` spawns **another esc process**
(state isolated by construction), `threadWait(h)` blocks for the exit code, `threadRunning(h)` polls.
It is a process, not `std::thread`: the interpreter's execution state lives in globals, so real threads
would need dozens of `thread_local` conversions and still fight over shared state. Costs one interpreter
per thread (tens of MB); gains zero risk and zero overhead.

## Known limitations

- Memory is reference-counted, plus a **cycle collector**: arrays and dicts are registered at
  creation, and `gc()` walks them with a "refcount minus internal references" trial deletion,
  clearing only cycles nothing outside points to (very conservative about keeping things alive).
  Measured: 200k pairs of mutually referencing arrays peak at 22.2 MB working set (77 MB without
  collection). Cycles inside object fields (class instances are stored by value) are not collected —
  break those manually (`a = null`).
- Still single-threaded **inside one process**: no `std::thread`, no `async`, no locks. Parallelism
  comes from `thread(...)` spawning separate processes; shared state goes through files or stdout.
- Generics are inferred and monomorphized at runtime per call site, not a compile-time type system.
- `yield` uses a Win32 fiber with a 1 MB stack, so deep recursion inside a generator dies sooner
  than in a normal function.

More (in Chinese, and more detailed): [README.md](README.md).

## License

MIT — see [LICENSE](LICENSE).
