#!/usr/bin/env bash
set -euo pipefail
bin=$1
port=$3
work=$(mktemp -d "$(realpath "$port/../../build")/clip.XXXXXX")
echo "Private clipboard test: $work"
# KWin 逐次核验 /proc/PID/exe，使用本轮独立副本，避免并行链接让正在截图的文件失去名称。
fixture=$work/clipboard_fixture
cp "$2" "$fixture"
apps=$work/home/.local/share/applications
mkdir -p "$apps" "$work/home/.config/menus" "$work/profile/WinShun" "$work/screens"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
printf '[Desktop Entry]\nType=Application\nName=Clipboard source\nName[zh_CN]=剪贴板来源\nIcon=edit-copy\nExec=%s\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n' "$fixture" >"$apps/org.linuxshun.source.desktop"
cp "$(dirname "$bin")/../share/applications/org.linuxshun.WinShun.desktop" "$apps/"
printf '[Desktop Entry]\nType=Application\nName=Private input test\nExec=%s\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\n' "$(realpath "$(dirname "$bin")/../app/nested_input")" >"$apps/nested_input.desktop"
printf '[Launcher]\nExplorerMenu=false\nUriProtocol=false\n[Appearance]\nLanguage=zh\n[Clipboard]\nEnabled=true\nMaxItems=0\nMaxDays=0\n[Update]\nAutoCheck=false\nAutomatic=false\n[Plugin.winshun.capture]\nEnabled=false\n' >"$work/profile/WinShun/WinShun.ini"
NESTED_KWIN_ARGS="--width 1440 --height 1000" bash "$port/nested-session.sh" "$work" bash -euc '
    export QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic LP_NUM_THREADS=2
    export MESA_SHADER_CACHE_DIR="$(dirname "$1")/../test-cache/mesa"
    export QML_DISK_CACHE_PATH="$(dirname "$1")/../test-cache/qml"
    mkdir -p "$MESA_SHADER_CACHE_DIR" "$QML_DISK_CACHE_PATH"
    export LANG="$3" LC_ALL="$3"
    if [[ $4 == service || $4 == quit ]]; then
        exec bash "$5/app/clipboard/Lifecycle.sh" "$1" "$2" "$4"
    fi
    "$2" >"$WORK/peer.log" 2>&1 &
    peer=$!
    trap "kill $peer 2>/dev/null || true" EXIT
    for i in $(seq 100); do [[ ! -f $WORK/ready ]] || break; sleep 0.05; done
    [[ -f $WORK/ready ]]
    run_clip() {
        WINSHUN_APP_TEST="clipboard-$1" timeout 18 "$bin" --profile "$WORK/profile" --background
    }
    bin=$1
    case $4 in
        recovery)
            status=0
            run_clip crash || status=$?
            [[ $status == 37 ]]
            run_clip after
            [[ ! -e $WORK/profile/meta-v.json ]]
            sed -i "/^\\[Clipboard\\]$/,/^\\[/s/^WinV=true$/WinV=false/" "$WORK/profile/WinShun/WinShun.ini"
            run_clip recovery
            ;;
        holder)
            run_clip holder
            busctl --user call org.linuxshun.Test /test org.linuxshun.Test action s read | grep -q handoff
            busctl --user call org.linuxshun.Test /test org.linuxshun.Test action s exported | grep -q temporary
            busctl --user call org.linuxshun.Test /test org.linuxshun.Test action s sentinel | grep -q ok
            for i in $(seq 40); do
                compgen -G "$WORK/profile/clipboard/dragged/session-*" >/dev/null || break
                sleep .05
            done
            if compgen -G "$WORK/profile/clipboard/dragged/session-*" >/dev/null; then
                echo "Clipboard owner left temporary files behind" >&2
                exit 1
            fi
            ;;
        faults)
            mkdir -p "$WORK/profile/clipboard/dragged/drag 1"
            printf stale >"$WORK/profile/clipboard/dragged/drag 1/entry.txt"
            run_clip faults
            ;;
        *) run_clip "$4";;
    esac
' clip "$bin" "$fixture" "$LANG" "${4:-main}" "$port" >"$work/app.log" 2>&1 || {
    tail -40 "$work/app.log"
    tail -15 "$work/peer.log"
    exit 1
}
echo "Clipboard tests passed. Screenshots: $work/screens"
