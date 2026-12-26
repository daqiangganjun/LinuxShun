#!/usr/bin/env bash
# 同一读者从加载到卸载一直存活。保留真实的 30 秒空闲期，分两次观察，中间可并行运行其他测试。
set -euo pipefail
out=$1
phase=$2
dir=$(dirname "$0")
state="$out/capture/memory-${LANG:-C}.state"
if [[ $phase == load ]]; then
    run=$(mktemp -d "$out/capture/mem.XXXXXX")
    echo "$run" > "$state"
    setsid bash -c '
        bash "$1/test.sh" "$2" memory > "$3/log" 2>&1
        echo "$?" > "$3/status.part"
        mv "$3/status.part" "$3/status"
    ' monitor "$dir" "$out" "$run" </dev/null >"$run/session" 2>&1 &
    for _ in {1..260}; do
        [[ ! -e $run/status ]] || break
        if grep -qs 'Reader loaded' "$run/log"; then
            grep 'Reader loaded' "$run/log"
            sleep 10
            exit 0
        fi
        sleep .05
    done
else
    read -r run < "$state"
    [[ $run == "$out/capture/mem."* ]]
    for _ in {1..480}; do
        [[ ! -e $run/status ]] || break
        sleep .05
    done
fi
cat "$run/log"
[[ -f $run/status && $(cat "$run/status") == 0 ]]
# 读者跨两次调用存活，只在第二次查完后清理。
if [[ $phase != load ]]; then
    source "$dir/../test-session.sh"
    finish_test_session 0 "$run"
fi
