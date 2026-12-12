#!/usr/bin/env bash
# LSP 冒烟测试（Linux/macOS）：一次性把所有消息按 LSP 格式喂进去，再逐个解析输出。
set -u

ESC="${ESC:-./esc/esc}"
if [ ! -x "$ESC" ]; then
  echo "[x] 没有可执行的 $ESC"
  exit 1
fi

DOC=$'func add(int a, int b) -> int { return a + b }\nint x = 1\nclass P { int v = 0 }\nprint(x)\n'
ARR=$'array arr = {}\narr.\n'
BAD=$'int y = = 1\n'

m1='{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"processId":null,"capabilities":{}}}'
m2='{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///t.esc","languageId":"esc","version":1,"text":"'"${DOC//$'\n'/\\n}"'"}}}'
m3='{"jsonrpc":"2.0","id":2,"method":"textDocument/completion","params":{"textDocument":{"uri":"file:///t.esc"},"position":{"line":3,"character":0}}}'
m4='{"jsonrpc":"2.0","id":3,"method":"textDocument/hover","params":{"textDocument":{"uri":"file:///t.esc"},"position":{"line":0,"character":7}}}'
m5='{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///a.esc","languageId":"esc","version":1,"text":"'"${ARR//$'\n'/\\n}"'"}}}'
m6='{"jsonrpc":"2.0","id":5,"method":"textDocument/completion","params":{"textDocument":{"uri":"file:///a.esc"},"position":{"line":1,"character":4}}}'
m7='{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///bad.esc","languageId":"esc","version":1,"text":"'"${BAD//$'\n'/\\n}"'"}}}'
m8='{"jsonrpc":"2.0","id":9,"method":"shutdown","params":null}'
m9='{"jsonrpc":"2.0","method":"exit","params":null}'

send() { printf 'Content-Length: %d\r\n\r\n%s' "${#1}" "$1"; }

OUT=$( { send "$m1"; send "$m2"; send "$m3"; send "$m4"; send "$m5"; send "$m6"; send "$m7"; send "$m8"; send "$m9"; } | "$ESC" --lsp 2>&1 )

fail=0
ok() {
  if printf '%s' "$OUT" | grep -q -- "$2"; then
    echo "  ok   $1"
  else
    echo "  FAIL $1"
    fail=$((fail + 1))
  fi
}

n=$(printf '%s\n' "$OUT" | grep -c '"jsonrpc"')
if [ "$n" -ge 8 ]; then echo "  ok   回了 $n 条消息"; else echo "  FAIL 只回了 $n 条消息"; fail=$((fail + 1)); fi

ok 'initialize 回 capabilities' '"completionProvider"'
ok 'didOpen 后发 publishDiagnostics' 'publishDiagnostics'
ok '补全里有 func add' '"label":"add"'
ok '补全里有 builtin abs' '"label":"abs"'
ok '补全里有关键字 func' '"label":"func"'
ok 'arr. 之后给 push' '"label":"push"'
ok 'hover 认出 func add' 'func add'
ok '错误文件报出诊断' '"severity":1'
ok 'shutdown 回 null' '"id":9'

echo "LSP 冒烟：失败 $fail 项"
[ "$fail" -eq 0 ] || exit 1
exit 0
