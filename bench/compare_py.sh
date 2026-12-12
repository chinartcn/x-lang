#!/bin/sh
# 与 CPython 的对照基准：xen(JIT) / xen(解释器) / python3 三方交替运行，取最小墙钟。
#
#   bench/compare_py.sh              全部 11 个基准
#   ROUNDS=3 bench/compare_py.sh     调整交替轮数（默认 5）
#   PY=python3.12 bench/compare_py.sh
#
# 交替运行是为了抵消机器漂移（同一二进制连续测量波动可达 25%）。
# 计时用 date +%s%N 相减，不依赖 /usr/bin/time 的格式差异。
# 同时给出扣除启动开销后的净值：CPython 启动约 40ms，对短基准影响明显。
set -e
BIN=${XEN:-build/native/xen}
PY=${PY:-python3}
DIR=$(dirname "$0")
ROUNDS=${ROUNDS:-5}

printf '' > /tmp/_empty.x
startup() {           # $1... = 命令
    b=999999
    for _ in 1 2 3; do
        s=$(date +%s%N); "$@" >/dev/null 2>&1 || true; e=$(date +%s%N)
        ms=$(( (e - s) / 1000000 )); [ "$ms" -lt "$b" ] && b=$ms
    done
    echo "$b"
}
SL=$(startup "$BIN" run /tmp/_empty.x)
SP=$(startup "$PY" /tmp/_empty.x)

echo "xen: $("$BIN" version 2>/dev/null | head -1)  |  python: $($PY -V 2>&1)"
echo "startup: xen ${SL}ms, python ${SP}ms"
echo
printf '%-8s %9s %9s %9s | %9s %9s %9s | %8s %8s\n' \
    bench xen-jit xen-nojit python 'jit-net' 'nojit-net' 'py-net' 'jit/py' 'nojit/py'
for b in arith attr call dict method str fib foriter strcat closure exc; do
    f="$DIR/$b.x"
    [ -f "$f" ] || continue
    bj=999999; bn=999999; bp=999999
    i=0
    while [ "$i" -lt "$ROUNDS" ]; do
        s=$(date +%s%N); "$BIN" run "$f" >/dev/null 2>&1; e=$(date +%s%N)
        ms=$(( (e - s) / 1000000 )); [ "$ms" -lt "$bj" ] && bj=$ms
        s=$(date +%s%N); "$BIN" run --no-jit "$f" >/dev/null 2>&1; e=$(date +%s%N)
        ms=$(( (e - s) / 1000000 )); [ "$ms" -lt "$bn" ] && bn=$ms
        s=$(date +%s%N); "$PY" "$f" >/dev/null 2>&1; e=$(date +%s%N)
        ms=$(( (e - s) / 1000000 )); [ "$ms" -lt "$bp" ] && bp=$ms
        i=$(( i + 1 ))
    done
    nj=$(( bj - SL )); [ "$nj" -lt 0 ] && nj=0
    nn=$(( bn - SL )); [ "$nn" -lt 0 ] && nn=0
    np=$(( bp - SP )); [ "$np" -lt 0 ] && np=0
    r1=$(awk "BEGIN{ if ($nj>0) printf \"%.2fx\", $np/$nj; else print \"-\" }")
    r2=$(awk "BEGIN{ if ($nn>0) printf \"%.2fx\", $np/$nn; else print \"-\" }")
    printf '%-8s %8sms %8sms %8sms | %8sms %8sms %8sms | %8s %8s\n' \
        "$b" "$bj" "$bn" "$bp" "$nj" "$nn" "$np" "$r1" "$r2"
done
