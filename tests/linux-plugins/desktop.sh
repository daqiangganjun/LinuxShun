#!/usr/bin/env bash
set -euo pipefail
out=$(realpath "$1")
fixtures=$(dirname "$(realpath "$0")")
work=$(mktemp -d "$(dirname "$out")/pw.XXXXXX")
source "$(dirname "$(realpath "$0")")/../../src/platform-linux/test-session.sh"
own_test_session "$work"
echo "Nested session $work"
apps=$work/home/.local/share/applications
mkdir -p "$apps" "$work/home/.config/menus" "$(dirname "$out")/plugins-screens"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
cp "$out"/share/applications/org.linuxshun.{topmost,break,kill}.desktop "$apps/"
printf '[Desktop Entry]\nType=Application\nName=Input\nExec=%s\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n' "$out/app/nested_input" >"$apps/nested_input.desktop"
printf '[Desktop Entry]\nType=Application\nName=Window test\nExec=%s\nX-KDE-Wayland-Interfaces=org_kde_plasma_window_management,org_kde_kwin_fake_input\n' "$out/plugins/plugin_fixture" >"$apps/org.linuxshun.PluginFixture.desktop"
export NESTED_KWIN_ARGS="--width 1280 --height 840"
bash "$fixtures/../../src/platform-linux/nested-session.sh" "$work" bash -euc '
    cd "$WORK"
    export LANG="$4" LC_ALL="$4" QT_QPA_PLATFORMTHEME=generic QT_QUICK_BACKEND=software QT_QUICK_CONTROLS_STYLE=Basic
    sleep .45
    exec /usr/bin/python3 -B "$1/desktop.py" "$2" "$3"
' nested "$fixtures" "$out" "$2" "${LC_ALL:-${LANG:-C.UTF-8}}"
