#!/usr/bin/env bash
# 用法：windowlook-test.sh <tst_windowlook>
set -euo pipefail
bin=$(realpath "$1")
port=$(cd "$(dirname "$0")/.." && pwd -P)
work=$(mktemp -d "$port/../../build/look.XXXXXX")
source "$port/test-session.sh"
own_test_session "$work"
status=0
NESTED_KWIN_ARGS="--output-count 2 --width 1600 --height 1000" "$port/nested-session.sh" "$work" bash -euc '
    kscreen-doctor output.1.scale.1.75 output.2.scale.1.25 output.1.position.0,0 output.2.position.915,0 >/dev/null
    sleep 1
    timeout 20 "$1"
    # 真机用 KDE 平台主题（plasma-integration）。
    QT_QPA_PLATFORMTHEME=kde timeout 20 "$1" themeSettingWins
    QT_QUICK_BACKEND=software timeout 20 "$1"
' run "$bin" >"$work/runtime.log" 2>&1 || status=$?
cat "$work/runtime.log"
exit "$status"
