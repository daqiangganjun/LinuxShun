#!/usr/bin/env bash
set -euo pipefail
port=$(cd "$(dirname "$0")/.." && pwd -P)
out=$1
work=$(mktemp -d "$port/../../build/g.XXXXXX")
work=$(realpath "$work")
source "$port/test-session.sh"
own_test_session "$work"
echo "Gesture test: $work"
apps=$work/home/.local/share/applications
mkdir -p "$apps" "$work/home/.config/menus" "$work/screens" "$work/profile/linuxshun" "$work/owned"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
cp "$out/share/applications/"org.linuxshun.*.desktop "$apps/"
sed "s|^Exec=.*|Exec=\"$out/bin/gesture_probe\"|" "$apps/org.linuxshun.gestures.desktop" >"$apps/org.linuxshun.gestureprobe.desktop"
if [[ $2 == host ]]; then
    DESTDIR="$work/stage" cmake --install "$out/gestures" --prefix /usr --component OfficialPlugins >"$work/install.log"
    test -x "$work/stage/usr/lib/linuxshun/LinuxShunMouse"
    for id in gestures gestures.editor; do
        program=LinuxShunGestures
        if [[ $id == gestures.editor ]]; then program=LinuxShunGesturesEditor; fi
        path=/usr/lib/linuxshun/plugins/linuxshun.gestures/$program
        entry="$work/stage/usr/share/applications/org.linuxshun.$id.desktop"
        test -x "$work/stage$path"
        grep -Fxq "Exec=\"$path\"" "$entry"
        grep -Fxq "Exec=\"$out${path#/usr}\"" "$apps/org.linuxshun.$id.desktop"
        grep -Fxq 'X-KDE-Wayland-Interfaces=org_kde_plasma_window_management' "$entry"
    done
fi
exe=$out/bin/gesture_live
if [[ $2 == host || $2 == save ]]; then exe=$out/app/nested_input; fi
printf '[Desktop Entry]\nType=Application\nName=Gesture test\nExec="%s"\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\n' "$exe" >"$apps/org.linuxshun.gesturetest.desktop"
printf '[Launcher]\nExplorerMenu=false\nUriProtocol=false\n[Appearance]\nLanguage=zh\n[Index]\nScope=folders\nFolders=%s/owned\n[Update]\nAutomatic=false\n' "$work" >"$work/profile/linuxshun/linuxshun.ini"
if [[ $2 == history ]]; then
    printf '[Clipboard]\nEnabled=true\nMaxItems=0\nMaxDays=0\n[Plugin.linuxshun.capture]\nEnabled=false\n[Plugin.linuxshun.gestures]\nEnabled=false\n' >>"$work/profile/linuxshun/linuxshun.ini"
fi
# 像素断言要测应用绘制的轨迹，关闭本次虚拟桌面的窗口入场缩放。
if [[ $2 == live ]]; then
    printf '[KDE]\nAnimationDurationFactor=0\n' >"$work/home/.config/kdeglobals"
fi
# 与真机相同的两块屏布局。动画放慢四倍，任何入场缩放都会被截到。
if [[ $2 == overlay ]]; then printf '[KDE]\nAnimationDurationFactor=20\n' >"$work/home/.config/kdeglobals"; fi
outputs="--width 1440 --height 1000"
if [[ $2 != host && $2 != save ]]; then outputs="--width 1280 --height 900 --output-count 2"; fi
if [[ $2 == overlay ]]; then outputs="--width 3840 --height 2160 --output-count 2"; fi
NESTED_KWIN_ARGS="$outputs" bash "$port/nested-session.sh" "$work" bash -euc '
    export QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic LANG="$3" LC_ALL="$3" LP_NUM_THREADS=2
    export MESA_SHADER_CACHE_DIR="$1/test-cache/mesa" QML_DISK_CACHE_PATH="$1/test-cache/qml"
    mkdir -p "$MESA_SHADER_CACHE_DIR" "$QML_DISK_CACHE_PATH"
    export LINUXSHUN_UPDATE_FEED="http://127.0.0.1:1/latest"
    if [[ $2 != host && $2 != save ]]; then
        sleep .4
        if [[ $2 == overlay ]]; then
            kscreen-doctor output.Virtual-0.scale.1.75 output.Virtual-0.position.0,0 \
                output.Virtual-1.scale.1.25 output.Virtual-1.position.2195,130
        else
            kscreen-doctor output.Virtual-1.scale.1.5 output.Virtual-1.position.1280,0
        fi
        sleep .2
        timeout 24 "$1/bin/gesture_live" "$2"
    elif [[ $2 == host ]]; then
        LINUXSHUN_APP_TEST=gestures timeout 23 "$1/bin/linuxshun" --profile "$WORK/profile" --background
    else
        mkdir -p "$WORK/profile/plugins"
        ln -s "$WORK/owned" "$WORK/profile/plugins/linuxshun.capture.data"
        for mode in gestures-save gestures-restart; do
            LINUXSHUN_APP_TEST=$mode timeout 7 "$1/bin/linuxshun" --profile "$WORK/profile" --background
        done
        unlink "$WORK/profile/plugins/linuxshun.capture.data"
    fi
' test "$out" "$2" "$LANG" >"$work/log" 2>&1 || {
    tail -40 "$work/log"
    tail -12 "$work/kwin.log"
    if [[ -e "$work/profile/plugins.log" ]]; then tail -20 "$work/profile/plugins.log"; fi
    exit 1
}
tail -12 "$work/log"
