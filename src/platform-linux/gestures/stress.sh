#!/usr/bin/env bash
# 在四个独立的虚拟 KWin 会话下复验手势时序。
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd -P)
out=$root/build/cc
logs=$(mktemp -d "$root/build/stress.XXXXXX")
echo "Stress logs: $logs"
workers=()
cleanup() {
    for pid in "${workers[@]}"; do
        kill "$pid" 2>/dev/null || true
        wait "$pid" || true
    done
}
trap cleanup EXIT
for i in 1 2; do
    yes >/dev/null &
    workers+=("$!")
done
for round in $(seq 1 20); do
    echo "Round $round, load $(cat /proc/loadavg)"
    log=$logs/round-$round.log
    LANG=zh_CN.UTF-8 LC_ALL=zh_CN.UTF-8 ctest --test-dir "$out" -j4 -V \
        -R '^gesture_(power|selection|live|actions)$' >"$log" 2>&1 || {
        grep -E 'Gesture test:|Gesture test failed|Test #|Timeout' "$log"
        exit 1
    }
    grep -q '100% tests passed, 0 tests failed out of 4' "$log"
done
echo "20 rounds passed"
