#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/env.sh"
ulimit -c 0
if [[ ${1:-} == --build-dir ]]; then
    build_dir=$(realpath -e "$2")
    [[ $build_dir == "$root/build/"* ]] || { echo "Invalid build directory" >&2; exit 1; }
    out=$build_dir
    shift 2
fi
cd "$out"
[[ ! -L screens && ! -L profiles ]] || exit 1
mkdir -p -m 700 screens profiles
views=("$@")
if (($# == 0)); then views=(settings clipboard search); fi
status=0
for view in "${views[@]}"; do
    case "$view" in
        settings|clipboard|search|actions|adaptation) ;;
        *) echo "Usage: run-preview.sh [settings|clipboard|search|actions]..." >&2; exit 1 ;;
    esac
    session=$(mktemp -d "$out/profiles/$view.XXXXXXXX")
    echo "Running $view with $session"
    "$out/bin/linuxshun" "--preview-$view" "$out/screens" --profile "$session/profile" 2>&1 | tee "$out/$view.log" || status=$?
done
exit "$status"
