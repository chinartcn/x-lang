#!/bin/sh
# 性能基准驱动：6 个热路径循环，每个跑 3 次取最小墙钟（毫秒）。
#
#   bench/run.sh            对比 JIT 与解释器
#   bench/run.sh --no-jit   只测解释器
#
# 需要先 make（产物 build/native/xen）。计时用 date +%s%N（纳秒）相减，
# 避免依赖 /usr/bin/time 的格式差异。
set -e
BIN=${XEN:-build/native/xen}
DIR=$(dirname "$0")
ONLY_NOJIT=0
[ "$1" = "--no-jit" ] && ONLY_NOJIT=1

run_one() {           # $1 = 文件, $2... = 额外参数
    f=$1
    shift
    best=999999
    for _ in 1 2 3; do
        s=$(date +%s%N)
        "$BIN" run "$@" "$f" >/dev/null
        e=$(date +%s%N)
        ms=$(( (e - s) / 1000000 ))
        [ "$ms" -lt "$best" ] && best=$ms
    done
    echo "$best"
}

printf '%-7s %10s %10s %8s\n' bench no-jit jit speedup
for b in arith attr call dict method str; do
    f="$DIR/$b.x"
    nj=$(run_one "$f" --no-jit)
    if [ "$ONLY_NOJIT" = "1" ]; then
        printf '%-7s %8sms\n' "$b" "$nj"
        continue
    fi
    j=$(run_one "$f")
    if [ "$j" -gt 0 ]; then
        sp=$(awk "BEGIN{printf \"%.1fx\", $nj/$j}")
    else
        sp="-"
    fi
    printf '%-7s %8sms %8sms %8s\n' "$b" "$nj" "$j" "$sp"
done
