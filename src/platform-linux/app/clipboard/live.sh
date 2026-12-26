#!/usr/bin/env bash
set -euo pipefail
bin=$1
port=$3
work=$(mktemp -d "$(realpath "$port/../../build")/clip.XXXXXX")
source "$port/test-session.sh"
own_test_session "$work"
echo "Private clipboard test: $work"
# KWin 逐次核验 /proc/PID/exe，使用本轮独立副本，避免并行链接让正在截图的文件失去名称。
fixture=$work/clipboard_fixture
cp "$2" "$fixture"
apps=$work/home/.local/share/applications
mkdir -p "$apps" "$work/home/.config/menus" "$work/profile/linuxshun" "$work/screens"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
printf '[Desktop Entry]\nType=Application\nName=Clipboard source\nName[zh_CN]=剪贴板来源\nIcon=edit-copy\nExec=%s\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n' "$fixture" >"$apps/org.linuxshun.source.desktop"
cp "$(dirname "$bin")/../share/applications/org.linuxshun.LinuxShun.desktop" "$apps/"
if [[ ${4:-} == hotkeys ]]; then
    # 保留系统监视器的冲突组合键，限制其在冷启动测试中的作用。
    # KWin 从 kglobalaccel 目录读取这类快捷键，放在 applications 里不会生效，会打开真正的系统监视器。
    mkdir -p "$work/home/.local/share/kglobalaccel"
    printf '[Desktop Entry]\nType=Application\nName=System Monitor\nExec=/usr/bin/touch "%s/monitor-called"\nX-KDE-Shortcuts=Meta+Esc\n' "$work" >"$work/home/.local/share/kglobalaccel/org.kde.plasma-systemmonitor.desktop"
fi
if [[ ${4:-} == host2 ]]; then
    prefix=$work/prefix
    plugins=$prefix/share/linuxshun/plugins
    helpers=$prefix/lib/linuxshun/plugins
    mkdir -p "$prefix/bin" "$prefix/app" "$plugins"/{linuxshun.translate,linuxshun.gestures,linuxshun.web,linuxshun.other,broken,escaped} \
        "$helpers/linuxshun.translate" "$work/profile/plugins/linuxshun.user"
    cp "$bin" "$prefix/bin/linuxshun"
    cp "$(dirname "$bin")/LinuxShunClipboard" "$prefix/bin/"
    cp "$fixture" "$prefix/bin/LinuxShunSample"
    cp "$fixture" "$helpers/linuxshun.translate/LinuxShunTranslate"
    cp "$(dirname "$bin")/../app/nested_input" "$prefix/app/"
    bin=$prefix/bin/linuxshun
    sed -i "s@^Exec=.*@Exec=$bin@" "$apps/org.linuxshun.LinuxShun.desktop"
    sed 's/"LinuxShunTranslate.exe"/"LinuxShunTranslate", "args":["--test-plugin"], "start":"eager"/;s/"idleExitSec": 900/"idleExitSec": 0/' \
        "$(dirname "$2")/../mirror/src/translate-plugin/package/plugin.json" >"$plugins/linuxshun.translate/plugin.json"
    cp "$(dirname "$2")/../mirror/src/web-plugin/package/plugin.json" "$plugins/linuxshun.web/plugin.json"
    for id in linuxshun.gestures linuxshun.other escaped; do
        printf '{"manifest":1,"id":"%s","version":"1.0.0","name":"Example","description":"Local sample","runtime":{"program":"LinuxShunSample","mode":"resident","args":["--test-plugin"],"start":"eager","idleExitSec":0},"commands":[{"id":"test","keyword":["sample"],"title":"Sample"}]}\n' "$id" >"$plugins/$id/plugin.json"
    done
    printf '{' >"$plugins/broken/plugin.json"
    mv "$plugins/escaped/plugin.json" "$work/escaped.json"
    ln -s "$work/escaped.json" "$plugins/escaped/plugin.json"
    sed 's/linuxshun.other/linuxshun.user/' "$plugins/linuxshun.other/plugin.json" >"$work/profile/plugins/linuxshun.user/plugin.json"
fi
printf '[Desktop Entry]\nType=Application\nName=Private input test\nExec=%s\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\n' "$(realpath "$(dirname "$bin")/../app/nested_input")" >"$apps/nested_input.desktop"
printf '[Launcher]\nExplorerMenu=false\nUriProtocol=false\n[Appearance]\nLanguage=zh\n[Clipboard]\nEnabled=true\nMaxItems=0\nMaxDays=0\n[Update]\nAutoCheck=false\nAutomatic=false\n[Plugin.linuxshun.capture]\nEnabled=false\n' >"$work/profile/linuxshun/linuxshun.ini"
if [[ ${4:-} == host2 ]]; then
    printf '[Plugin.linuxshun.translate]\nEnabled=true\nHotkey.tr=Ctrl+Alt+F5\nHotkey.dict=Ctrl+Alt+F6\nHotkey.aidict=Ctrl+Alt+F7\nHotkey.dictol=Ctrl+Alt+F8\n' >>"$work/profile/linuxshun/linuxshun.ini"
fi
NESTED_KWIN_ARGS="--width 1440 --height 1000" bash "$port/nested-session.sh" "$work" bash -euc '
    export QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic LP_NUM_THREADS=2
    export MESA_SHADER_CACHE_DIR="$(dirname "$1")/../test-cache/mesa"
    export QML_DISK_CACHE_PATH="$(dirname "$1")/../test-cache/qml"
    mkdir -p "$MESA_SHADER_CACHE_DIR" "$QML_DISK_CACHE_PATH"
    export LANG="$3" LC_ALL="$3"
    if [[ $4 == service || $4 == quit || $4 == term ]]; then
        exec bash "$5/app/clipboard/Lifecycle.sh" "$1" "$2" "$4"
    fi
    "$2" >"$WORK/peer.log" 2>&1 &
    peer=$!
    trap "kill $peer 2>/dev/null || true" EXIT
    for i in $(seq 100); do [[ ! -f $WORK/ready ]] || break; sleep 0.05; done
    [[ -f $WORK/ready ]]
    run_clip() {
        LINUXSHUN_APP_TEST="clipboard-$1" timeout 18 "$bin" --profile "$WORK/profile" --background
    }
    bin=$1
    case $4 in
        recovery)
            status=0
            run_clip crash || status=$?
            [[ $status == 37 ]]
            run_clip after
            [[ ! -e $WORK/profile/meta-v.json ]]
            sed -i "/^\\[Clipboard\\]$/,/^\\[/s/^WinV=true$/WinV=false/" "$WORK/profile/linuxshun/linuxshun.ini"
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
if [[ ${4:-} == desktop2 || ${4:-} == host2 || ${4:-} == triage ]]; then
    target="$port/../../build/native-port/screens-host2"
    mkdir -p "$target"
    cp "$work/screens/"*.png "$target/"
fi
echo "Clipboard tests passed. Set KEEP_TEST_SESSION=1 to keep the session and its screenshots."
