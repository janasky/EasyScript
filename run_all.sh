#!/usr/bin/env bash
# EasyScript 全量用例跑测（Linux / macOS）：跑 test/*.esc，结果写 _run/，按 error / 超时 / 基线 判定
#   - 文件名以 _error.esc 结尾 = 负例：必须报错（输出含 error:），不建基线
#   - 其余 = 正常用例：必须零 error:，有 baseline 则逐字比对
#   - -w / --write-baseline：把正常用例的当前输出写入 test/baseline/
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ESC="$ROOT/esc/esc"
TESTDIR="$ROOT/test"
OUTDIR="$ROOT/_run"
BASEDIR="$TESTDIR/baseline"
TIMEOUT_SEC=${ESC_TIMEOUT:-5}   # -O0 --coverage 构建慢很多，覆盖率任务用 ESC_TIMEOUT=30 放宽
WRITE_BASE=0

for a in "$@"; do
  case "$a" in
    -w|--write-baseline) WRITE_BASE=1 ;;
  esac
done

if [ ! -x "$ESC" ]; then
  echo "[x] 没有 esc/esc，先编：cd esc && g++ esc.cpp -o esc -std=c++17 -O2 -lpthread"
  exit 1
fi

rm -rf "$OUTDIR"; mkdir -p "$OUTDIR"
[ "$WRITE_BASE" = 1 ] && mkdir -p "$BASEDIR"

# macOS 没有 GNU timeout：有 timeout/gtimeout 就直接用，没有就后台跑 + 轮询兜底（超时同样返回 124）
run_with_timeout() {
  limit="$1"; shift
  if command -v timeout >/dev/null 2>&1; then
    timeout "$limit" "$@"
  elif command -v gtimeout >/dev/null 2>&1; then
    gtimeout "$limit" "$@"
  else
    "$@" & p=$!
    n=0; max=$((limit*10))
    while kill -0 "$p" 2>/dev/null; do
      if [ "$n" -ge "$max" ]; then
        kill -9 "$p" 2>/dev/null
        wait "$p" 2>/dev/null
        return 124
      fi
      sleep 0.1; n=$((n+1))
    done
    wait "$p"
    return $?
  fi
}

total=0; pass=0; negs=0; failed=""

case_limit() {
  local base="$1" limit=$TIMEOUT_SEC
  [ "$base" = "perf" ] && limit=60
  # 并发用例起线程，-O0 / 共享 runner 上会擦着 5s 线，和 run_all.ps1 的 SlowSec 对齐
  case "$base" in
    worker_basic|worker_sync|thread|async1) limit=20 ;;
  esac
  echo "$limit"
}

# 跑一个用例并判定，结果放进 CASE_STATUS（PASS / FAIL / DIFF / TIMEOUT）
CASE_STATUS=""
eval_case() {
  local f="$1" base="$2" out="$3" limit="$4"
  ( cd "$TESTDIR" && run_with_timeout "$limit" "$ESC" "$f" < /dev/null > "$out" 2> "$out.err" )
  local rc=$?
  local text; text="$(cat "$out" "$out.err")"
  rm -f "$out.err"
  local status=""

  if [ $rc -eq 124 ]; then
    status="TIMEOUT"
  else
    case "$base" in
      *_error)
        case "$text" in *"error:"*) status="PASS" ;; *) status="FAIL" ;; esac
        ;;
      *)
        case "$text" in *"error:"*) status="FAIL" ;; *) status="PASS" ;; esac
        case "$base" in
          libmodules|sysbuiltin) ;;                 # 输出不稳定，不比对
          *)
            if [ "$WRITE_BASE" = 1 ] && [ "$status" = "PASS" ]; then
              printf '%s' "$text" > "$BASEDIR/$base.txt"
            elif [ -f "$BASEDIR/$base.txt" ]; then
              if [ "$(cat "$BASEDIR/$base.txt")" = "$text" ]; then status="PASS"; else
                status="DIFF"
                # 平台差异排查用：把期望 / 实际并排打出来（CI 日志里直接能看到）
                echo "---- DIFF $base ----"
                echo "--- expect ---"; printf '%s\n' "$(cat "$BASEDIR/$base.txt")"
                echo "--- actual ---"; printf '%s\n' "$text"
                echo "---- DIFF $base end ----"
              fi
            fi
            ;;
        esac
        ;;
    esac
  fi

  CASE_STATUS="$status"
}

for f in $(ls "$TESTDIR"/*.esc | sort); do
  base="$(basename "$f" .esc)"
  total=$((total+1))
  out="$OUTDIR/$base.txt"
  limit=$(case_limit "$base")
  case "$base" in *_error) negs=$((negs+1)) ;; esac

  eval_case "$f" "$base" "$out" "$limit"
  status="$CASE_STATUS"

  # 并发用例在 CI 的共享 runner 上会抢 CPU，偶发变 TIMEOUT / 空输出 DIFF：
  # 串行重跑一次（超时给两倍），过了就算过并标 [retry ok]，还不过才是真错
  if [ "$status" != "PASS" ]; then
    eval_case "$f" "$base" "$out" $((limit*2))
    [ "$CASE_STATUS" != "PASS" ] && echo "[retry fail] $base status=$CASE_STATUS bytes=$(wc -c < "$out" | tr -d ' ')"
    if [ "$CASE_STATUS" = "PASS" ]; then
      echo "[retry ok] $base"
      status="PASS"
    fi
  fi

  if [ "$status" = "PASS" ]; then pass=$((pass+1)); else failed="$failed $base($status)"; fi
done

echo ""
echo "total $total (negative $negs) / pass $pass / fail $((total-pass))"
[ -n "$failed" ] && echo "failed:$failed"
echo "details in _run/"
[ $((total-pass)) -eq 0 ]
