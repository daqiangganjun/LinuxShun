#!/usr/bin/env bash
# 同一个 QtTest 数据行只交给一组，多组随机种子和不同字体按行分配。
set -euo pipefail
bin=$1
index=$2
parts=$3
case ${bin##*/} in
    tst_ocrpackage|tst_ocr|tst_annotate)
        list=$("$bin" -datatags | awk '{sub(/^[^ ]+ /,""); sub(/ /,":"); print $0 "()"}')
        ;;
    *) list=$("$bin" -functions) ;;
esac
cases=()
i=0
while IFS= read -r name; do
    [[ $name == *'()' ]] || { echo 'Unexpected QtTest method' >&2; exit 1; }
    if ((i % parts == index)); then cases+=("${name%()}"); fi
    ((++i))
done <<< "$list"
((${#cases[@]} > 0))
exec "$bin" "${cases[@]}"
