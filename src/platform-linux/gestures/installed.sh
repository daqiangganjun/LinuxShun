#!/usr/bin/env bash
set -euo pipefail
out=$(realpath "$1")
port=$(cd "$(dirname "$0")/.." && pwd -P)
repo=$(realpath "$port/../..")
work=$(mktemp -d "$repo/build/gi.XXXXXX")
source "$repo/src/platform-linux/test-session.sh"
own_test_session "$work"
echo "Installed gesture session $work"
prefix=$work/prefix
install_test_prefix "$out" "$prefix" >"$work/install.log"
apps=$work/home/.local/share/applications
mkdir -p "$apps" "$work/home/.config/menus" "$work/screens" "$work/profile/linuxshun" "$work/owned"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
for id in gestures translate capture; do
    [[ -s "$prefix/share/linuxshun/plugins/linuxshun.$id/plugin.json" ]]
done
for id in gestures capture; do
    grep -Fq "Exec=\"$prefix/lib/linuxshun/plugins/linuxshun.$id/" "$prefix/share/applications/org.linuxshun.$id.desktop"
done
! grep -r fake_input "$prefix/share/applications" || exit 1
cp "$out/bin/gesture_device" "$prefix/lib/linuxshun/plugins/linuxshun.gestures/"
printf '[Desktop Entry]\nType=Application\nName=Private gesture test\nExec="%s/bin/gesture_live"\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\n' "$out" >"$apps/org.linuxshun.gesturetest.desktop"
# 截图流程保留 KWin 默认的窗口动画，轨迹会不会入镜与它有关。
if [[ $2 != capture ]]; then printf '[KDE]\nAnimationDurationFactor=0\n' >"$work/home/.config/kdeglobals"; fi
dest=$repo/build/final1-screens/${LANG:-C}
mkdir -p "$dest"
status=0
NESTED_DATA_DIRS="$prefix/share:/usr/share" NESTED_KWIN_ARGS="--width 1280 --height 900" bash "$port/nested-session.sh" "$work" bash -euc '
    export LANG="$4" LC_ALL="$4" QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic
    export LINUXSHUN_NO_LAN=1 LINUXSHUN_UPDATE_FEED=http://127.0.0.1:1/latest
    export https_proxy=http://127.0.0.1:1 http_proxy=http://127.0.0.1:1 NO_PROXY=localhost,127.0.0.1
    /usr/bin/python3 -B "$3/tests/linux-host/Service.py" >"$WORK/http.log" 2>&1 &
    server=$!
    trap "kill $server 2>/dev/null || true; wait $server 2>/dev/null || true" EXIT
    for i in {1..150}; do [[ -s "$WORK/port" ]] && break; sleep .02; done
    export LINUXSHUN_TEST_SERVICE="http://127.0.0.1:$(cat "$WORK/port")"
    cd "$WORK"
    unset LD_LIBRARY_PATH LD_PRELOAD
    timeout 25 "$1/bin/gesture_live" "installed-$2"
' chain "$out" "$2" "$repo" "${LANG:-C.UTF-8}" >"$work/log" 2>&1 || status=$?
if compgen -G "$work/screens/*.png" >/dev/null; then cp "$work/screens/"*.png "$dest/"; fi
tail -12 "$work/log"
if ((status)); then
    tail -20 "$work/profile/plugins.log" || true
    tail -6 "$work/kwin.log"
    exit "$status"
fi
