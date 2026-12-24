#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/env.sh"
ulimit -c 0
if [[ ${1:-} == --build-dir ]]; then
    build_dir=$(realpath -e "$2")
    [[ $build_dir == "$out" || $build_dir == "$out/"* ]] || { echo "Invalid build directory" >&2; exit 1; }
    out=$build_dir
    shift 2
fi
cd "$out"
mkdir -p screens profiles
views=("$@")
if (($# == 0)); then views=(settings clipboard search); fi
status=0
for view in "${views[@]}"; do
    case "$view" in
        settings|clipboard|search) ;;
        *) echo "Usage: run-preview.sh [settings|clipboard|search]..." >&2; exit 1 ;;
    esac
    session=$(mktemp -d "$out/profiles/$view.XXXXXXXX")
    export HOME=$session APPDATA=$session LOCALAPPDATA=$session XDG_RUNTIME_DIR=$session/run
    export XDG_CONFIG_HOME=$session/config XDG_DATA_HOME=$session/data XDG_CACHE_HOME=$session/cache XDG_STATE_HOME=$session/state
    mkdir -m 700 "$session/WinShun" "$XDG_RUNTIME_DIR"
    touch "$session/.preview"
    printf '[Launcher]\nExplorerMenu=false\nUriProtocol=false\n' > "$session/WinShun/WinShun.ini"
    echo "Running $view with $session"
    "$out/bin/WinShun" "--preview-$view" "$out/screens" --profile "$session" 2>&1 | tee "$out/$view.log" || status=$?
done
exit "$status"
