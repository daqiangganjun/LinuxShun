#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd -P)
cd "$root"
work=$(mktemp -d "$root/build/d.XXXXXX")
export NESTED_KWIN_ARGS="--width 1440 --height 950"
exec bash src/platform-linux/nested-session.sh "$work" bash -ec '
    export QT_QPA_PLATFORMTHEME=generic LANG="$1"
    shift
    exec "$@"
' nested "${LANG:-C.UTF-8}" "$@"
