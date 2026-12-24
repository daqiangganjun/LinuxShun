#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd -P)
cd "$root"
out=${1:-"$root/build/native-port"}
work=$(mktemp -d "$root/build/cw.XXXXXX")
mkdir -p "$work/home/.config/menus" "$work/home/.local/share/applications" "$out/capture/screens"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
entry=org.linuxshun.capture.desktop
cp "$out/share/applications/$entry" "$work/home/.local/share/applications/"
sed '/^X-KDE-Wayland-Interfaces=/s/$/,org_kde_kwin_fake_input/;s@/WinShunCapture"@/capture_flow"@' "$out/share/applications/$entry" > "$work/home/.local/share/applications/org.linuxshun.capture.flow.desktop"
export NESTED_KWIN_ARGS="--width 1280 --height 900 --output-count 2"
bash src/platform-linux/nested-session.sh "$work" bash -euc '
    export LANG="$3" QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic
    if [[ "$2" == software ]]; then export QT_QUICK_BACKEND=software; fi
    sleep 0.4
    kscreen-doctor output.Virtual-1.scale.1.5 output.Virtual-1.position.1280,0
    sleep 0.2
    cp "$1/bin/WinShunCapture" "$WORK/unregistered"
    if "$WORK/unregistered" --fullscreen "$WORK/denied.png" 2>"$WORK/denied.log"; then
        echo "Capture accepted without a desktop entry" >&2
        exit 1
    fi
    grep -q NoAuthorized "$WORK/denied.log" && test ! -e "$WORK/denied.png" || exit 1
    "$1/bin/capture_flow" "$1/capture/screens"
' capture "$out" "${CAPTURE_RENDERER:-default}" "${LANG:-C.UTF-8}"
