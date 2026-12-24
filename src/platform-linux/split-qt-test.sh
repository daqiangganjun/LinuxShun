#!/usr/bin/env bash
set -euo pipefail
part=$1
count=$2
test=$3
shift 3
listing=$("$test" -functions)
mapfile -t cases <<<"$listing"
selected=()
for ((i=part;i<${#cases[@]};i+=count)); do
    [[ ${cases[i]} =~ ^[a-zA-Z_][a-zA-Z0-9_]*\(\)$ ]] || { echo "Unexpected QtTest function: ${cases[i]}" >&2; exit 2; }
    selected+=("${cases[i]%()}")
done
((${#selected[@]} > 0))
echo "QtTest partition $part of $count, ${#selected[@]} of ${#cases[@]} methods"
exec "$test" "${selected[@]}" "$@"
