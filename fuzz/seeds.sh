#!/usr/bin/env bash
# 固定种子的 fuzz 回归（Linux / macOS）：跑 fuzz/seeds/*.esc，只看崩不崩 / 挂不挂
#   timeout 124 = 挂死；退出码 >= 128 = 信号（段错误 139 等）
# 这些程序由 fuzz/gen.js 用固定 seed 生成，内容可复现，相当于随机 fuzz 的「存档」。
# 用法：bash fuzz/seeds.sh            TMO=3 ESC=/path/to/esc bash fuzz/seeds.sh
set -u
ROOT="$(cd "$(dirname "$0")" && pwd)"
REPO="$(dirname "$ROOT")"
ESC="${ESC:-$REPO/esc/esc}"
TMO="${TMO:-3}"

files=$(ls "$ROOT"/seeds/*.esc 2>/dev/null | sort)
if [ -z "$files" ]; then echo '[x] fuzz/seeds 里没有 .esc'; exit 1; fi

ok=0; err=0; bad=0
for f in $files; do
    out=$(timeout "$TMO" "$ESC" "$f" 2>&1)
    rc=$?
    if [ $rc -eq 124 ]; then
        to=$((to + 1)); bad=$((bad + 1))
        echo "[timeout] $(basename "$f")"
    elif [ $rc -ge 128 ]; then
        bad=$((bad + 1))
        echo "[CRASH] $(basename "$f") rc=$rc"
    elif printf '%s' "$out" | grep -q 'error:'; then
        err=$((err + 1))
    else
        ok=$((ok + 1))
    fi
done

echo "fuzz seeds $(echo "$files" | wc -l | tr -d ' ') 个：正常 $ok / 含报错 $err / 失败 $bad"
[ "$bad" -eq 0 ]
