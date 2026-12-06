#!/usr/bin/env bash
# IR 往返自检：同一份脚本，源码 / .escb 字节码 / --pack 出来的 exe 三路输出必须一致
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ESC="$ROOT/esc/esc"
TMP="${TMPDIR:-/tmp}/esc_ir_$$"
mkdir -p "$TMP"

if [ ! -x "$ESC" ]; then
  echo "[x] 没有 esc/esc，先编：bash esc/build.sh"
  exit 1
fi

cases="hello fmt importlib gen class strinterp regexlib errbase"
pass=0
failed=""
cd "$ROOT/test"
for c in $cases; do
  # 列表里写错名字 / 用例被删时不能静默跳过，否则总数悄悄变少也没人发现
  if [ ! -f "$c.esc" ]; then
    failed="$failed $c(MISS)"
    continue
  fi
  direct="$("$ESC" "$c.esc" 2>&1)"
  if ! "$ESC" --bc "$c.esc" "$TMP/$c.escb" >/dev/null 2>&1; then
    failed="$failed $c(BC)"
    continue
  fi
  viaBc="$("$ESC" "$TMP/$c.escb" 2>&1)"
  if ! "$ESC" --pack "$c.esc" "$TMP/$c.exe" >/dev/null 2>&1; then
    failed="$failed $c(PACK)"
    continue
  fi
  viaExe="$("$TMP/$c.exe" 2>&1)"
  if [ "$direct" = "$viaBc" ] && [ "$direct" = "$viaExe" ]; then
    pass=$((pass + 1))
  else
    failed="$failed $c(DIFF)"
  fi
done
cd "$ROOT"
rm -rf "$TMP"

nfail=$(echo $failed | wc -w | tr -d ' ')
echo ""
echo "IR 往返: pass $pass / fail $nfail"
if [ "$nfail" != "0" ]; then
  echo "failed:$failed"
  exit 1
fi
exit 0
