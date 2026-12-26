#!/usr/bin/env bash
# 两块缩放不同的屏上匀速拖动搜索框，按合成器记录核对窗口与指针的相对位置。
# Usage: search-drag-test.sh <LinuxShun> <port-dir> [driver.py]
set -euo pipefail
bin=$1
port=$2
driver=${3:-$port/app/search-drag.py}
base=$(realpath "$port/../../build")
work=$(mktemp -d "$base/sd.XXXXXX")
source "$port/test-session.sh"
own_test_session "$work"
echo "Private KWin: $work"
apps=$work/home/.local/share/applications
mkdir -p "$apps" "$work/profile/linuxshun" "$work/owned"
printf '[Launcher]\nExplorerMenu=false\nUriProtocol=false\nClearOnOpen=true\n[Appearance]\nLanguage=zh\nSeasonalTheme=off\n[Clipboard]\nEnabled=true\n[Update]\nAutomatic=false\n[Index]\nScope=folders\nFolders=%s/owned\n' "$work" >"$work/profile/linuxshun/linuxshun.ini"
echo x >"$work/owned/hello.txt"
input=$(realpath "$(dirname "$bin")/../app/nested_input")
printf '[Desktop Entry]\nType=Application\nNoDisplay=true\nName=LinuxShun\nExec=%s\nX-KDE-Wayland-Interfaces=org_kde_plasma_window_management\n' "$bin" >"$apps/org.linuxshun.LinuxShun.desktop"
printf '[Desktop Entry]\nType=Application\nName=Private input test\nExec=%s\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\n' "$input" >"$apps/nested_input.desktop"
# 没有应用菜单定义时 KWin 读不到上面两个 .desktop 里的接口许可。
mkdir -p "$work/home/.config/menus"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
status=0
NESTED_KWIN_ARGS="--output-count 2 --width 2880 --height 1800" "$port/nested-session.sh" "$work" bash -euc '
    export QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic LANG="$4" LC_ALL="$4"
    export MESA_SHADER_CACHE_DIR="$5/test-cache/mesa" QML_DISK_CACHE_PATH="$5/test-cache/qml"
    mkdir -p "$MESA_SHADER_CACHE_DIR" "$QML_DISK_CACHE_PATH"
    # 与真机一致的布局：左屏 1.75，右屏 1.25 且下移 130。
    kscreen-doctor output.1.scale.1.75 output.2.scale.1.25 output.1.position.0,0 output.2.position.1646,130 >/dev/null
    gdbus wait --session --timeout 3 org.kde.KWin
    "$1" --profile "$WORK/profile" --background >"$WORK/app.log" 2>&1 &
    app=$!
    trap "kill $app 2>/dev/null || true; wait $app 2>/dev/null || true" EXIT
    APP="$1" NESTED_INPUT="$2" timeout 60 python3 -I -u "$3"
' run "$bin" "$input" "$driver" "${LANG:-C.UTF-8}" "$base" >"$work/runtime.log" 2>&1 || status=$?
cat "$work/runtime.log"
[[ $status == 0 ]] || tail -20 "$work/app.log"
exit "$status"
