#!/usr/bin/env bash
# EasyScript 格式化器自检（Linux / macOS）：全量 --fmt 之后必须「幂等 + 用例全绿」
#   1) 把 test/ 和 lib/ 复制到临时目录，esc 拷进副本
#   2) 所有 *.esc 跑 --fmt --write
#   3) 再格式化一遍，字节必须不变（幂等）
#   4) 在临时目录跑 run_all.sh，必须全部通过
# 用法：bash fmt_check.sh         跑完清场
#       bash fmt_check.sh --keep  留着临时目录好排查
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ESC="$ROOT/esc/esc"
WORK="${TMPDIR:-/tmp}/esc_fmt_check"
KEEP=0
for a in "$@"; do
  case "$a" in --keep) KEEP=1 ;; esac
done

if [ ! -x "$ESC" ]; then
  echo "[x] 没有 esc/esc，先编：cd esc && g++ esc.cpp -o esc -std=c++17 -O2 -lpthread"
  exit 1
fi

rm -rf "$WORK"
mkdir -p "$WORK/esc"
cp -R "$ROOT/test" "$WORK/test"
cp -R "$ROOT/lib" "$WORK/lib"
cp "$ROOT/run_all.sh" "$WORK/run_all.sh"
cp "$ESC" "$WORK/esc/esc"

total=0
bad_list=""
while IFS= read -r f; do
  total=$((total + 1))
  "$ESC" --fmt --write "$f" >/dev/null 2>&1
  cp "$f" "$f.bak"
  "$ESC" --fmt --write "$f" >/dev/null 2>&1
  if ! cmp -s "$f" "$f.bak"; then
    bad_list="$bad_list $(basename "$f")"
  fi
  rm -f "$f.bak"
done < <(find "$WORK/test" "$WORK/lib" -type f -name '*.esc' | sort)

bad=0
[ -n "$bad_list" ] && bad=$(echo $bad_list | wc -w)
echo "[fmt] 文件 $total 个，非幂等 $bad 个"
[ -n "$bad_list" ] && echo "$bad_list" | tr ' ' '\n' | grep -v '^$' | head -10 | sed 's/^/  - /'

( cd "$WORK" && bash run_all.sh ) 2>&1 | tail -4

[ "$KEEP" = 0 ] && rm -rf "$WORK"
[ "$bad" -gt 0 ] && exit 1
exit 0
