#!/usr/bin/env bash
# 只有测试用的按键进程和截图进程声明受限接口。
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
port=$(realpath "$here/../..")
root=$(realpath "$port/../..")
case "$1" in
    --inside) ;;
    *)
        out=$(realpath "$1")
        base=$(getent passwd "$(id -u)" | cut -d: -f6)/my_tmp/help-me-codex
        [[ -d $base ]] || base=$root/build
        work=$(mktemp -d "$base/i.XXXXXX")
        echo "Integration test: $work ($2)"
        share=$work/prefix/share
        apps=$work/home/.local/share/applications
        mkdir -p "$work/home/.config/menus" "$apps" "$work/profile/WinShun" "$work/prefix/bin" "$work/prefix/lib/linuxshun" \
            "$share/icons/hicolor/scalable/apps" "$share/plasma/plasmoids" "$root/build/integration-screens"
        cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
        cp "$root/resources/logo.svg" "$share/icons/hicolor/scalable/apps/org.linuxshun.WinShun.svg"
        cp -r "$here/../plasma" "$share/plasma/plasmoids/org.linuxshun.search"
        # 在隔离副本中记录工作进程的实际启动次数。
        cp "$out/lib/linuxshun/access-worker" "$work/prefix/lib/linuxshun/native-access"
        cat >"$work/prefix/lib/linuxshun/access-worker" <<'WORKER'
#!/bin/sh
echo "$$" >>"$WORK/starts"
exec "$WORK/prefix/lib/linuxshun/native-access"
WORKER
        chmod +x "$work/prefix/lib/linuxshun/access-worker"
        cp "$out/bin/WinShun" "$work/prefix/bin/frontend"
        cp "$out/bin/WinShunClipboard" "$out/app/clipboard_fixture" "$out/app/nested_input" "$work/prefix/bin/"
        sed "s|@executable@|$work/prefix/bin/frontend|g" "$port/org.linuxshun.WinShun.desktop.in" >"$apps/org.linuxshun.WinShun.desktop"
        printf '[Desktop Entry]\nType=Application\nName=Test picture\nExec=%s/prefix/bin/nested_input\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n' "$work" >"$apps/nested_input.desktop"
        printf '[Desktop Entry]\nType=Application\nName=Test source\nExec=%s/prefix/bin/clipboard_fixture\nX-KDE-Wayland-Interfaces=org_kde_plasma_window_management\n' "$work" >"$apps/org.linuxshun.source.desktop"
        printf '#!/bin/sh\nprintf "%%s\\n" "$@" >>"$WORK/received"\n' >"$work/prefix/bin/WinShun"
        chmod +x "$work/prefix/bin/WinShun"
        LD_LIBRARY_PATH="$root/build/deps/tools/usr/lib/x86_64-linux-gnu" "$root/build/deps/tools/usr/bin/cmake" \
            -DCMAKE_INSTALL_PREFIX="$work/prefix" -P "$here/../Install.cmake"
        if [[ $2 == window_find ]]; then
            lib="$work/prefix/lib/linuxshun/plugins/winshun.window-find"
            mkdir -p "$lib" "$share/linuxshun/plugins/winshun.window-find"
            cp "$out/lib/linuxshun/plugins/winshun.window-find/WinShunWindowFind" "$lib/"
            cp "$out/share/linuxshun/plugins/winshun.window-find/plugin.json" "$share/linuxshun/plugins/winshun.window-find/"
            sed "s|^Exec=.*|Exec=\"$lib/WinShunWindowFind\"|" "$out/share/applications/org.linuxshun.window-find.desktop" >"$apps/org.linuxshun.window-find.desktop"
        fi
        unset LD_LIBRARY_PATH LD_PRELOAD
        export PATH=/usr/bin:/bin NESTED_DATA_DIRS="$share:/usr/share"
        if [[ $2 == panel-* ]]; then
            # 只隐藏查看器覆盖在面板上的工具栏，保留真实的 org.kde.panel。
            cp -r "$root/build/deps/plasma-sdk/usr/share/plasma/shells" "$share/plasma/"
            sed -i '/^    SdkButtons {/a\        visible: false' "$share/plasma/shells/org.kde.plasma.plasmoidviewershell/contents/views/Desktop.qml"
            sed -i 's/color: "black"/color: Kirigami.Theme.backgroundColor/' "$share/plasma/shells/org.kde.plasma.plasmoidviewershell/contents/views/Desktop.qml"
            if [[ $2 == panel-dark ]]; then cp /usr/share/color-schemes/BreezeDark.colors "$work/home/.config/kdeglobals"; fi
        fi
        bash "$port/nested-session.sh" "$work" bash "$here/live.sh" --inside "$2" "${LANG:-C.UTF-8}"
        [[ $(realpath "$work") == "$base"/i.?????? && ! -L $work/prefix && ! -L $work/prefix/bin ]]
        rm -f -- "$work/prefix/lib/linuxshun/native-access"
        rm -f -- "$work/prefix/bin/"{frontend,clipboard_fixture,WinShunClipboard,nested_input}
        exit
        ;;
esac
[[ $WINSHUN_NESTED == 1 && $HOME == "$WORK/home" && $WAYLAND_DISPLAY == wayland-nested && $XDG_RUNTIME_DIR == "$WORK/run" &&
   $DBUS_SESSION_BUS_ADDRESS == unix:path="$WORK/run/bus"* && -x $WORK/prefix/bin/frontend ]]
cd "$WORK"
export LANG="$3" LC_ALL="$3" GTK_USE_PORTAL=0 GDK_BACKEND=wayland NO_AT_BRIDGE=0
export QT_QPA_PLATFORMTHEME=kde QT_QUICK_BACKEND=software LINUXSHUN_ROUTE_TEST=1
export MESA_SHADER_CACHE_DIR="$root/build/cc/test-cache/mesa" QML_DISK_CACHE_PATH="$root/build/cc/test-cache/qml"
mkdir -p "$MESA_SHADER_CACHE_DIR" "$QML_DISK_CACHE_PATH"
mode=$2
bin=$WORK/prefix/bin
ini=$WORK/profile/WinShun/WinShun.ini
screens=$root/build/integration-screens
key() { "$bin/nested_input" "integration:$*"; }
photo() { "$bin/nested_input" snapshot; cp desktop.png "$screens/$1.png"; }
component=linuxshun_$(printf '%s' "$ini" | sha256sum | cut -c1-16)
export INTEGRATION_COMPONENT=$component
shortcut() { busctl --user call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel shortcutKeys as 4 "$component" open"$1" "" ""; }
bound() { [[ $(shortcut "$1") != 'a(ai) 0' && $(shortcut "$1") == *" $2 "* ]]; }
wait_for() {
    for _ in {1..65}; do if "$@"; then return; fi; sleep .055; done
    echo "Timed out waiting for $*" >&2
    tail -14 app.log >&2 || true
    exit 1
}
test_action() { busctl --user call org.linuxshun.Test /test org.linuxshun.Test action s "$1"; }
cleanup() {
    set +e
    if [[ -f profile/instance.lock ]]; then "$bin/frontend" --profile "$WORK/profile" --quit >>app.log 2>&1; fi
    if [[ -n ${launcher:-} && -e /proc/$launcher ]]; then wait "$launcher"; fi
    for pid in $(jobs -pr); do kill "$pid" 2>/dev/null; done
    wait
}
trap cleanup EXIT
mkdir -p "$HOME/资料/child" "$HOME/目标/known" "$WORK/files"
touch keys.log received
mkdir -p "$HOME/常用" "$HOME/最近"
printf '{"format":"winshun-favorites","version":1,"favorites":[{"kind":"folder","name":"常用","path":"%s/常用"}]}\n' "$HOME" >profile/favorites.json
printf 'shell:AppsFolder\\fixture.desktop\t9\t%s\t8\n' "$(date +%s%3N)" >profile/history.txt
printf '%s/最近\t2\t%s\t1\n' "$HOME" "$(date +%s%3N)" >>profile/history.txt
printf '[Desktop Entry]\nType=Application\nName=Fixture\nIcon=system-search\nExec=/usr/bin/touch "%s/app-started"\n' "$WORK" >"$XDG_DATA_HOME/applications/fixture.desktop"
/usr/libexec/dconf-service >dconf.log 2>&1 &
/usr/libexec/at-spi-bus-launcher --launch-immediately >access.log 2>&1 &
status=(org.a11y.Bus /org/a11y/bus org.a11y.Status IsEnabled)
granted() { [[ $(busctl --user call org.linuxshun.Search /Search org.linuxshun.Search AccessibilityEnabled) == "b $1" ]]; }
access_is() { [[ $(busctl --user get-property "${status[@]}" 2>/dev/null) == "b $1" ]]; }
wait_for access_is false
mkdir -p "$XDG_CONFIG_HOME/WinShun"
case $mode in
    reader) busctl --user set-property "${status[@]}" b true; wait_for access_is true ;;
    settings|consent|restart|images|plasma|window_find|panel-*) ;;
    *) printf '[General]\naccessibility=true\n' >"$XDG_CONFIG_HOME/WinShun/integration.ini" ;;
esac
"$bin/clipboard_fixture" >fixture.log 2>&1 &
wait_for test -f ready
printf 'synthetic-0' >profile/paste.restore
cat >"$ini" <<INI
[Launcher]
ExplorerMenu=true
UriProtocol=true
SpacePreview=true
DialogJump=true
[Appearance]
Language=zh
[Clipboard]
Enabled=true
[Taskbar]
WinS=true
[Update]
Automatic=false
UsageReport=false
[Index]
Scope=folders
Folders=$WORK/files
[Plugin.winshun.capture]
Enabled=false
INI
start_app() {
    QT_QPA_PLATFORMTHEME=generic "$bin/frontend" --profile "$WORK/profile" --background >>app.log 2>&1 &
    launcher=$!
    wait_for bound 81 268435539
}
start_app
authorized() { test_action restore | grep -q '"ok"'; }
wait_for authorized
settings_page() {
    "$bin/frontend" --profile "$WORK/profile" --settings --settings-at "integration,$1"
    sleep .55
    for _ in {1..15}; do
        "$bin/nested_input" snapshot
        [[ $(stat -c %s desktop.png) -lt 30000 ]] || break
        sleep .16
    done
    [[ $(stat -c %s desktop.png) -ge 30000 ]]
}
if [[ $mode == window_find ]]; then
    python3 -B "$here/window-permission.py"
    exit
fi
if [[ $mode == settings || $mode == reader || $mode == consent || $mode == restart ]]; then
    if [[ $mode != reader ]]; then access_is false; fi
    granted false
    [[ ! -s starts ]]
    settings_page 1
    if [[ $mode == settings ]]; then photo settings-disabled; fi
    key 904,260 272
    wait_for access_is true
    wait_for granted true
    wait_for grep -q '^accessibility=true' "$XDG_CONFIG_HOME/WinShun/integration.ini"
    if [[ $mode == restart ]]; then
        "$bin/frontend" --profile "$WORK/profile" --quit
        wait "$launcher"
        wait_for access_is false
        start_app
        wait_for access_is true
    fi
    if [[ $mode == settings ]]; then
        photo settings-1
        settings_page 0
        photo settings-0
    fi
    if [[ $mode != consent ]]; then
        settings_page 3
        if [[ $mode == settings ]]; then photo settings-3; fi
        key 904,260 272
        wait_for grep -q '^accessibility=false' "$XDG_CONFIG_HOME/WinShun/integration.ini"
        granted false
        if [[ $mode == reader ]]; then access_is true; else wait_for access_is false; fi
        if [[ $mode == settings ]]; then photo settings-dialog-disabled; fi
        ! grep -E 'SettingsWindow.qml:|failed to load component|ReferenceError:|TypeError:' app.log || exit 1
        exit
    fi
    key 1
fi
if [[ $mode == panel-* ]]; then
    viewer=$root/build/deps/plasma-sdk/usr/bin/plasmoidviewer
    case $mode in
        panel-dark) args=(-f horizontal -l bottomedge -s 280x56 -t breeze-dark);;
        panel-light) args=(-f horizontal -l topedge -s 260x36 -t breeze-light);;
        panel-left) args=(-f vertical -l leftedge -s 48x220);;
    esac
    "$viewer" -c org.kde.panel -a org.linuxshun.search "${args[@]}" >viewer.log 2>&1 &
    viewer_pid=$!
    sleep 1.7
    kill -0 "$viewer_pid"
    photo "$mode"
    ! grep -E 'error when loading|ReferenceError|TypeError|is not ready' viewer.log || exit 1
    exit
fi
if [[ $mode == plasma ]]; then
    plasmawindowed org.linuxshun.search >plasma.log 2>&1 &
    sleep 1.3
    photo plasma
    ! grep -E 'error when loading|ReferenceError|TypeError|is not ready' plasma.log || exit 1
    busctl --user call org.linuxshun.Search /Search org.linuxshun.Search PanelData | grep fixture.desktop
    key 611,397 272
    wait_for test -f app-started
    key 44
    sleep .65
    photo plasma-typing
    key 1
    sleep .2
    key 506,397 272
    sleep .45
    photo plasma-launcher
    key 1
    sleep .25
    key 125+31
    sleep .3
    photo meta-s
    exit
fi
if [[ $mode == guard ]]; then
    kdialog --inputbox "Ordinary text box" "unchanged" >result 2>err &
    sleep 1
    ! bound 82 67108935 || exit 1
    key 29+34 28
    wait_for grep -qx unchanged result
    [[ ! -s keys.log && ! -s starts ]]
    exit
fi
if [[ $mode == ordinary ]]; then
    wait_for access_is true
    test_action switch
    for _ in {1..145}; do [[ ! -s switches ]] || break; sleep .085; done
    [[ $(cat switches) == 50 && ! -s starts ]]
    echo 'Five normal windows, 50 focus changes, zero accessibility workers'
    exit
fi
folder=$HOME/目标
if [[ $mode == images ]]; then
    folder=$HOME/图片
    mkdir -p "$folder"
    cp "$root/resources/logo.svg" "$folder/a & b.svg"
fi
if [[ $mode != cold ]]; then
    dolphin --new-window "$folder" >dolphin.log 2>&1 &
    dolphin=$!
    if [[ $mode == images ]]; then
        # 关闭读取权限时，等待 Dolphin 自己报告窗口已激活。
        dolphin_ready() {
            [[ $(busctl --user call "org.kde.dolphin-$dolphin" /dolphin/Dolphin_1 org.kde.dolphin.MainWindow isActiveWindow 2>/dev/null) == "b true" ]]
        }
        wait_for dolphin_ready
        access_is false
        [[ ! -s starts ]]
    else
        wait_for bound 83 201326624
    fi
fi
# 单独验证实际的一分钟闲置期，不占用常规 CTest 的 30 秒限额。
if [[ $mode == idle ]]; then
    pid=$(head -1 starts)
    start=$SECONDS
    sleep 57
    [[ -d /proc/$pid ]]
    wait_for test ! -d "/proc/$pid"
    echo "Idle worker exited after $((SECONDS-start)) seconds"
    key 102 29+56+57
    wait_for grep -q -e --show-preview received
    [[ $(wc -l <starts) == 2 ]]
    exit
fi
if [[ $mode == images ]]; then
    image_menu() {
        key 1 102 127
        "$bin/nested_input" snapshot
        python3 "$here/logos.py" 4 >rows 2>/dev/null
    }
    for _ in {1..5}; do if image_menu; then break; fi; done
    python3 "$here/logos.py" 4 >rows
    cp desktop.png "$screens/dolphin-images.png"
    while read -r coordinates; do
        key "$coordinates" 272
        sleep .3
        key 102 127
    done <rows
    for op in --hang --pin --read-text --show-preview; do grep -Fx -- "$op" received; done
    [[ $(grep -Fxc "$folder/a & b.svg" received) == 4 ]]
    echo 'Verified four image actions'
    exit
fi
if [[ $mode == dolphin ]]; then
    key 102 127
    photo dolphin-folder
    coords=$(python3 "$here/logos.py" 1)
    key "$coords" 272
    wait_for test -s received
    diff -u <(printf '%s\n' --search-in "$HOME/目标/known") received
    key 623,460 273
    photo dolphin-blank
    coords=$(python3 "$here/logos.py" 1)
    key "$coords" 272
    wait_for grep -Fxq "$HOME/目标" received
    sed -i 's/^ExplorerMenu=true/ExplorerMenu=false/;s/^UriProtocol=true/UriProtocol=false/' "$ini"
    wait_for test -f "$XDG_DATA_HOME/kio/servicemenus/linuxshun-search-in.desktop"
    wait_for test -f "$XDG_DATA_HOME/applications/org.linuxshun.URL.desktop"
    key 102 127
    photo dolphin-disabled
    python3 "$here/logos.py" 0
    key 1 102
    test_action original-text
    test_action owns-clipboard | grep -q yes
    sleep .15
    key 29+56+57 29+56+57 140,150
    wait_for grep -q -e --show-preview received
    [[ $(grep -Fxc "$HOME/目标/known" received) -ge 2 ]]
    test_action owns-clipboard | grep -q yes
    test_action read | grep -q original-text
    echo 'Dolphin preview preserved clipboard content and ownership'
    sed -i 's/^ExplorerMenu=false/ExplorerMenu=true/;s/^UriProtocol=false/UriProtocol=true/' "$ini"
    wait_for test ! -e "$XDG_DATA_HOME/kio/servicemenus/linuxshun-search-in.desktop"
    wait_for test ! -e "$XDG_DATA_HOME/applications/org.linuxshun.URL.desktop"
    update-desktop-database "$WORK/prefix/share/applications"
    gio open 'winshun://search/test'
    wait_for grep -Fxq 'winshun://search/test' received
    exit
fi
if [[ $mode == consent ]]; then
    key 102 29+56+57
    wait_for grep -q -e --show-preview received
fi
test_action measure
case "$mode" in
    kde|cold|consent|save) "$bin/clipboard_fixture" "chooser-$mode" >result 2>err & ;;
    portal*) python3 "$here/portal.py" "$mode" >result 2>err & ;;
    gtk4*) (cd "$HOME/资料"; exec python3 "$here/gtk4.py" "$mode") >result 2>err & ;;
    gtk*) python3 "$here/dialog.py" "$mode" >result 2>err & ;;
esac
dialog=$!
wait_for bound 82 67108935
wait_for test -s latency
echo "Ctrl+G registration: $(cat latency) ms ($mode)"
[[ $(cat latency) -le 300 ]]
! bound 83 201326624 || exit 1
if [[ $mode == cold ]]; then
    [[ $(wc -l <starts) == 1 ]]
    exit
fi
sleep .18
key 29+34 110,120
menu_ready() { python3 "$here/check-dialog.py" 常用 2>/dev/null; }
wait_for menu_ready
sleep .15
photo "$mode-list"
key 108 28
wait_for grep -q '^28$' keys.log
sleep .9
photo "$mode"
cat keys.log
[[ $(cat keys.log) == $'29+38\n28' ]]
if [[ $mode == gtk* ]]; then
    grep -Fx "$HOME/目标" result
    if [[ $mode == gtks || $mode == gtk4s ]]; then python3 "$here/check-dialog.py" save-this.txt; fi
else
    python3 "$here/check-dialog.py" "$HOME/目标/"
fi
if [[ $mode == gtk4* ]]; then kill "$dialog"; fi
key 1
sleep .45
! bound 82 67108935 || exit 1
[[ $(wc -l <starts) == 1 ]]
if [[ $mode == consent ]]; then
    settings_page 3
    key 904,260 272
    wait_for access_is false
    granted false
    key 1
    sleep .2
    ! bound 82 67108935 || exit 1
    ! bound 83 201326624 || exit 1
    [[ ! -d /proc/$(head -1 starts) ]]
    "$bin/clipboard_fixture" chooser-open >disabled-result 2>disabled-err &
    sleep .75
    ! bound 82 67108935 || exit 1
    [[ $(wc -l <starts) == 1 ]]
fi
echo "Verified navigation and released Ctrl+G for $mode"
