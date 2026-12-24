#!/usr/bin/env bash
# 每个 QtTest 方法只交给一个进程。语言包和随机标注用例逐数据行拆分。
set -euo pipefail
bin=$1
index=$2
parts=$3
if [[ ${bin##*/} == tst_ocrpackage || ${bin##*/} == tst_annotate ]]; then
    list=$("$bin" -datatags | awk '{sub(/^[^ ]+ /,""); sub(/ /,":"); print $0 "()"}')
else
    list=$("$bin" -functions)
fi
cases=()
i=0
while read -r name; do
    [[ $name == *'()' ]] || { echo 'Unexpected QtTest method' >&2; exit 1; }
    if ((i % parts == index)); then cases+=("${name%()}"); fi
    ((++i))
done <<< "$list"
((${#cases[@]} > 0))
exec "$bin" "${cases[@]}"
