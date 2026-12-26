#!/usr/bin/env bash
# 在嵌套合成器（NESTED_COMPOSITOR，默认 kwin）里跑一个契约测试。
# Usage: contract-test.sh <test-binary> <platform-linux-dir>
set -euo pipefail
test=$1
port=$2
base=$(realpath "$port/../../build")
work=$(mktemp -d "$base/contract.XXXXXX")
status=0
"$port/nested-session.sh" "$work" "$test" || status=$?
((status == 0)) || cat "$work/session.log" >&2
exit "$status"
