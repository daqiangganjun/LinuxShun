#!/usr/bin/env bash
set -euo pipefail
out=$(realpath "$1")
fixtures=$(dirname "$(realpath "$0")")
work=$(mktemp -d "$(dirname "$out")/a.XXXXX")
echo "Nested session $work"
apps=$work/home/.local/share/applications
mkdir -p "$apps" "$work/home/.config/menus" "$(dirname "$out")/plugins2-screens"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
if [[ "$2" == bridge || "$2" == shortcuts ]]; then
    cmake --install "$out" --prefix "$work/prefix" >"$work/install.log"
    for exe in ws WinShun WinShunMcp; do test -x "$work/prefix/bin/$exe"; done
    export NESTED_DATA_DIRS="$work/prefix/share:/usr/share"
    entries=$work/prefix
else
    entries=$out
fi
for name in window-find explorer-tabs WinShun; do
    if [[ -f "$entries/share/applications/org.linuxshun.$name.desktop" ]]; then cp "$entries/share/applications/org.linuxshun.$name.desktop" "$apps/"; fi
done
printf '[Desktop Entry]\nType=Application\nName=Input\nExec=%s\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n' "$out/app/nested_input" >"$apps/nested_input.desktop"
sed "s|$out/app/nested_input|$out/cli/access_input|;s/org_kde_kwin_fake_input/org_kde_kwin_fake_input,org_kde_plasma_window_management/" "$apps/nested_input.desktop" >"$apps/access_input.desktop"
grep -Fq 'X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2' "$apps/org.linuxshun.WinShun.desktop"
grep -Fq "Exec=\"$entries/bin/WinShun\"" "$apps/org.linuxshun.WinShun.desktop"
export NESTED_KWIN_ARGS="--width 1280 --height 860"
bash "$fixtures/../../src/platform-linux/nested-session.sh" "$work" bash -euc '
    cd "$WORK"
    export LANG="$4" LC_ALL="$4" QT_QPA_PLATFORMTHEME=generic QT_QUICK_BACKEND=software QT_QUICK_CONTROLS_STYLE=Basic
    export AT_SPI_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS" QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1 GTK_A11Y=atspi
    export NO_AT_BRIDGE=0 MOZ_ENABLE_WAYLAND=1 GDK_BACKEND=wayland
    export XDG_STATE_HOME="$HOME/.local/state" XDG_CONFIG_DIRS="$WORK/etc" PYTHONDONTWRITEBYTECODE=1
    export LINUXSHUN_NO_LAN=1
    export http_proxy=http://127.0.0.1:1 https_proxy=http://127.0.0.1:1
    /usr/bin/python3 "$1/targets.py" bus >bus.log 2>&1 &
    broker=$!
    /usr/libexec/at-spi2-registryd >registry.log 2>&1 &
    registry=$!
    trap "kill $registry $broker 2>/dev/null || true; wait $registry $broker 2>/dev/null || true" EXIT
    sleep .5
    /usr/bin/python3 "$1/targets.py" "$3" "$2"
' nested "$fixtures" "$out" "$2" "${LC_ALL:-${LANG:-C.UTF-8}}"
