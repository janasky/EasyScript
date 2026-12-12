#!/usr/bin/env bash
# 随机程序 fuzz（Linux 版）：生成 COUNT 个 .esc 逐个跑，只看崩不崩 / 挂不挂
#   timeout 124 = 挂死；退出码 >= 128 = 信号（段错误 139 等）
set -u
ROOT="$(cd "$(dirname "$0")" && pwd)"
REPO="$(dirname "$ROOT")"
ESC="${ESC:-$REPO/esc/esc}"
COUNT="${COUNT:-60}"
TMO="${TMO:-3}"
mkdir -p "$ROOT/cases" "$ROOT/fail"

ok=0; err=0; to=0; crash=0
for i in $(seq 1 "$COUNT"); do
    seed=$(( (RANDOM * 32768 + RANDOM) % 1000000 ))
    f="$ROOT/cases/case_$i.esc"
    node "$ROOT/gen.js" "$seed" > "$f"
    out=$(timeout "$TMO" "$ESC" "$f" 2>&1)
    rc=$?
    if [ $rc -eq 124 ]; then
        to=$((to + 1)); cp "$f" "$ROOT/fail/" 2>/dev/null
        echo "[timeout] case_$i"
    elif [ $rc -ge 128 ]; then
        crash=$((crash + 1)); cp "$f" "$ROOT/fail/" 2>/dev/null
        echo "[CRASH] case_$i rc=$rc"
    elif printf '%s' "$out" | grep -q 'error:'; then
        err=$((err + 1))
    else
        ok=$((ok + 1))
    fi
done
echo "fuzz $COUNT 个：正常 $ok / 含报错 $err / 超时 $to / 崩溃 $crash"
[ $to -eq 0 ] && [ $crash -eq 0 ]
