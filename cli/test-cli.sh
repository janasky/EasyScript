#!/usr/bin/env bash
# CLI 冒烟（Linux / macOS）：把 esc 的命令行入口逐条点一遍，断言输出与退出码。
# 和 cli/test-cli.ps1 一一对应，CI 两个平台都跑。
# 用法：bash cli/test-cli.sh            ESC=/path/to/esc bash cli/test-cli.sh
set -u
ROOT="$(cd "$(dirname "$0")" && pwd)"
REPO="$(dirname "$ROOT")"
ESC="${ESC:-$REPO/esc/esc}"
[ -x "$ESC" ] || { echo "[x] $ESC 不存在或不可执行，先编译"; exit 1; }
ESC="$(cd "$(dirname "$ESC")" && pwd)/$(basename "$ESC")"

WORK="$(mktemp -d)"
cd "$WORK" || exit 1

cat > good.esc <<'EOF'
func add(a, b) {
    return a + b
}

print(add(1, 2))
EOF
printf 'func f( {\n' > bad.esc
printf 'print(1 / 0)\n' > div.esc
printf '\tprint(1)\n' > tab.esc
printf 'x=1+2\nprint(x)\n' > up.esc
printf 'x = 1 + 2\nprint(x)\n' > fmt.esc
printf 'print(1 / 0)\nprint(y)\nprint(2 / 0)\n' > multi.esc

ok=0; bad=0
OUT=''; RC=0
pass() { ok=$((ok+1)); echo "  ok   $1"; }
failr() { bad=$((bad+1)); echo "  FAIL $1  |  ${2:-}"; }
run() { OUT=$("$ESC" "$@" 2>&1); RC=$?; }
has() { printf '%s' "$OUT" | grep -q -e "$1"; }   # -e：模式以 - 开头时别被 grep 当选项

# ---------- 基础 ----------
run -v;          has 'EasyScript [0-9]' && pass '-v 打版本' || failr '-v 打版本' "$OUT"
run --version;   has 'EasyScript [0-9]' && pass '--version 同上' || failr '--version 同上' "$OUT"
run --help;      { has '--fmt' && has '--pack'; } && pass '--help 有用法' || failr '--help 有用法' "$OUT"
run -h;          has '--lint' && pass '-h 同上' || failr '-h 同上' "$OUT"

# ---------- --check ----------
run --check good.esc; [ $RC -eq 0 ] && pass '--check 合法脚本 rc=0' || failr '--check 合法脚本 rc=0' "rc=$RC"
run --check bad.esc;  { [ $RC -ne 0 ] && has 'error'; } && pass '--check 语法错 rc!=0' || failr '--check 语法错 rc!=0' "rc=$RC $OUT"

# ---------- --diagnose ----------
run --diagnose bad.esc;   has '"diags"' && pass '--diagnose 出 JSON' || failr '--diagnose 出 JSON' "$OUT"
run --diagnose good.esc;  printf '%s' "$OUT" | grep -q '"diags"\s*:\s*\[\s*\]' && pass '--diagnose 干净脚本无 diag' || failr '--diagnose 干净脚本无 diag' "$OUT"
run --diagnose --run div.esc; has 'divide by zero' && pass '--diagnose --run 抓到运行期错误' || failr '--diagnose --run 抓到运行期错误' "$OUT"

# ---------- --fmt ----------
run --fmt up.esc; has 'x = 1+2' && pass '--fmt 打出格式化结果' || failr '--fmt 打出格式化结果' "$OUT"
run --fmt fmt.esc --verify; [ $RC -eq 0 ] && pass '--fmt --verify 已格式化 rc=0' || failr '--fmt --verify 已格式化 rc=0' "rc=$RC $OUT"
run --fmt up.esc --verify;  { [ $RC -eq 1 ] && has '需要格式化'; } && pass '--fmt --verify 未格式化 rc=1' || failr '--fmt --verify 未格式化 rc=1' "rc=$RC $OUT"
run --fmt up.esc --write;   grep -q 'x = 1+2' up.esc && pass '--fmt --write 落地' || failr '--fmt --write 落地' "$OUT"

# ---------- --lint ----------
run --lint tab.esc; has 'lint' && pass '--lint 抓 TAB' || failr '--lint 抓 TAB' "$OUT"
run --lint fmt.esc; has 'lint OK' && pass '--lint 干净文件 OK' || failr '--lint 干净文件 OK' "$OUT"

# ---------- --time / --profile / --trace ----------
run --time good.esc;    has '\[time\]' && pass '--time 打耗时' || failr '--time 打耗时' "$OUT"
run --profile good.esc; has '\[profile\]' && pass '--profile 打报告' || failr '--profile 打报告' "$OUT"
run --prof good.esc;    has '\[profile\]' && pass '--prof 同义' || failr '--prof 同义' "$OUT"
run --trace good.esc;   has '\[trace\]' && pass '--trace 打执行位置' || failr '--trace 打执行位置' "$OUT"

# ---------- 错误语言 ----------
run --errorlang EN-US bad.esc; has 'error' && pass '--errorlang EN-US 英文报错' || failr '--errorlang EN-US 英文报错' "$OUT"
run --errorlang=EN-US bad.esc; has 'error' && pass '--errorlang=EN-US 等号形式' || failr '--errorlang=EN-US 等号形式' "$OUT"
run --errorlang XX bad.esc; { [ $RC -eq 2 ] && has 'ZH-CN'; } && pass '--errorlang 非法值 rc=2' || failr '--errorlang 非法值 rc=2' "rc=$RC $OUT"

# ---------- 错误策略 ----------
run --stop-on-error multi.esc;     [ $RC -ne 0 ] && pass '--stop-on-error 首个错就停' || failr '--stop-on-error 首个错就停' "rc=$RC"
run --continue-on-error multi.esc; [ $RC -ne 0 ] && pass '--continue-on-error 攒到底' || failr '--continue-on-error 攒到底' "rc=$RC"

# ---------- --pack / --bc ----------
run --pack good.esc packed
[ -f packed ] && pass '--pack 生成可执行文件' || failr '--pack 生成可执行文件' "$OUT"
if [ -f packed ]; then
    chmod +x packed 2>/dev/null
    o=$(./packed 2>&1)
    printf '%s' "$o" | grep -q '3' && pass '--pack 出的文件能跑' || failr '--pack 出的文件能跑' "$o"
fi
run --bc good.esc good.escb
[ -f good.escb ] && pass '--bc 生成字节码' || failr '--bc 生成字节码' "$OUT"
o=$("$ESC" good.escb 2>&1)
printf '%s' "$o" | grep -q '3' && pass '--bc 出的字节码能跑' || failr '--bc 出的字节码能跑' "$o"

# ---------- 包管理参数校验 ----------
run --add; { [ $RC -eq 2 ] && has '用法'; } && pass '--add 缺参数给用法 rc=2' || failr '--add 缺参数给用法 rc=2' "rc=$RC $OUT"
run --pkg; { [ $RC -eq 2 ] && has '用法'; } && pass '--pkg 缺参数给用法 rc=2' || failr '--pkg 缺参数给用法 rc=2' "rc=$RC $OUT"

# ---------- 交互模式 ----------
o=$(printf 'print(1 + 1)\nexit\n' | "$ESC" 2>&1)
printf '%s' "$o" | grep -q '2' && pass '交互模式 piped 输入' || failr '交互模式 piped 输入' "$o"

cd "$REPO" || true
rm -rf "$WORK"
echo "CLI 冒烟：失败 $bad 项"
[ "$bad" -eq 0 ]
