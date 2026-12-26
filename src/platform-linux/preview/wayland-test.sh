#!/usr/bin/env bash
set -euo pipefail
port=$1
out=$2
work=$(mktemp -d "$port/../../build/wl.XXXXXXXX")
source "$port/test-session.sh"
own_test_session "$work"
mkdir -p "$out/wayland"
"$port/nested-session.sh" "$work" env QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic \
    QT_FONT_DPI=96 LIBGL_ALWAYS_SOFTWARE=1 "$out/bin/linuxshun" --preview-settings "$out/wayland" --profile "$(realpath "$work")/profile"
