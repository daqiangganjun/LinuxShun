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
        source "$port/test-session.sh"
        own_test_session "$work"
        echo "Integration test: $work ($2)"
        share=$work/prefix/share
        apps=$work/home/.local/share/applications
        mkdir -p "$work/home/.config/menus" "$apps" "$work/profile/linuxshun" "$work/prefix/bin" "$work/prefix/lib/linuxshun" \
            "$share/icons/hicolor/scalable/apps" "$share/plasma/plasmoids" "$root/build/integration-screens"
        cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
        LD_LIBRARY_PATH="$root/build/deps/tools/usr/lib/x86_64-linux-gnu" \
            install_test_prefix "$out" "$work/prefix" "$root/build/deps/tools/usr/bin/cmake" >"$work/install.log"
        ! grep -r fake_input "$share/applications" || exit 1
        mv "$work/prefix/lib/linuxshun/access-worker" "$work/prefix/lib/linuxshun/native-access"
        cat >"$work/prefix/lib/linuxshun/access-worker" <<'WORKER'
#!/bin/sh
echo "$$" >>"$WORK/starts"
exec "$WORK/prefix/lib/linuxshun/native-access"
WORKER
        if [[ $2 == release || $2 == save ]]; then
            sed -i "s@^exec @exec python3 -B '$here/access-filter.py' @" "$work/prefix/lib/linuxshun/access-worker"
        fi
        chmod +x "$work/prefix/lib/linuxshun/access-worker"
        cp "$out/app/clipboard_fixture" "$out/app/nested_input" "$work/prefix/bin/"
        if [[ $2 == images_ocr || $2 == ocr_menu ]]; then
            components=$work/home/.local/share/linuxshun/components
            mkdir -p "$components"
            cp -a "$out/capture/components/ppocr-v6-ort1.30.0-linux-x64" "$components/"
        fi
        printf '[Desktop Entry]\nType=Application\nName=Test picture\nExec=%s/prefix/bin/nested_input\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n' "$work" >"$apps/nested_input.desktop"
        printf '[Desktop Entry]\nType=Application\nName=Test source\nExec=%s/prefix/bin/clipboard_fixture\nX-KDE-Wayland-Interfaces=org_kde_plasma_window_management\n' "$work" >"$apps/org.linuxshun.source.desktop"
        unset LD_LIBRARY_PATH LD_PRELOAD
        export PATH=/usr/bin:/bin NESTED_DATA_DIRS="$share:/usr/share"
        if [[ $2 == panel-* ]]; then
            # 只隐藏查看器覆盖在面板上的工具栏，保留真实的 org.kde.panel。
            cp -r "$root/build/deps/plasma-sdk/usr/share/plasma/shells" "$share/plasma/"
            sed -i '/^    SdkButtons {/a\        visible: false' "$share/plasma/shells/org.kde.plasma.plasmoidviewershell/contents/views/Desktop.qml"
            sed -i 's/color: "black"/color: Kirigami.Theme.backgroundColor/' "$share/plasma/shells/org.kde.plasma.plasmoidviewershell/contents/views/Desktop.qml"
            if [[ $2 == panel-dark ]]; then cp /usr/share/color-schemes/BreezeDark.colors "$work/home/.config/kdeglobals"; fi
        fi
        case $2 in
            geometry_mixed) export NESTED_KWIN_ARGS="--output-count 2 --width 1536 --height 960" ;;
            geometry_small) export NESTED_KWIN_ARGS="--width 640 --height 340" ;;
            bar_mixed) export NESTED_KWIN_ARGS="--output-count 2 --width 2560 --height 1440" ;;
            geometry_reserved) export NESTED_KWIN_ARGS="--width 1440 --height 1100" ;;
            geometry_state|geometry_full|geometry_resize) export NESTED_KWIN_ARGS="--width 1440 --height 900" ;;
        esac
        bash "$port/nested-session.sh" "$work" bash "$here/live.sh" --inside "$2" "${LANG:-C.UTF-8}"
        [[ $(realpath "$work") == "$base"/i.?????? && ! -L $work/prefix && ! -L $work/prefix/bin ]]
        exit
        ;;
esac
[[ $LINUXSHUN_NESTED == 1 && $HOME == "$WORK/home" && $WAYLAND_DISPLAY == wayland-nested && $XDG_RUNTIME_DIR == "$WORK/run" &&
   $DBUS_SESSION_BUS_ADDRESS == unix:path="$WORK/run/bus"* && -x $WORK/prefix/bin/linuxshun ]]
cd "$WORK"
if [[ $2 == release && ! -e keys.conf ]]; then
    sed "s@/run/bus@/run/bus-keys@g" dbus.conf >keys.conf
    exec dbus-run-session --config-file=keys.conf -- bash "$0" "$@"
fi
export LINUXSHUN_UPDATE_FEED=http://127.0.0.1:1/latest LINUXSHUN_NO_LAN=1
export http_proxy=http://127.0.0.1:1 https_proxy=http://127.0.0.1:1 NO_PROXY=127.0.0.1,localhost
export LANG="$3" LC_ALL="$3" GTK_USE_PORTAL=0 GDK_BACKEND=wayland NO_AT_BRIDGE=0
export QT_QPA_PLATFORMTHEME=kde QT_QUICK_BACKEND=software LINUXSHUN_ROUTE_TEST=1
export MESA_SHADER_CACHE_DIR="$root/build/cc/test-cache/mesa" QML_DISK_CACHE_PATH="$root/build/cc/test-cache/qml"
mkdir -p "$MESA_SHADER_CACHE_DIR" "$QML_DISK_CACHE_PATH"
mode=$2
# 几何审计：除面板用例外，都可能出现对话框旁的搜索条。
[[ $mode == geometry_* ]] || touch "$WORK/dialog-search-bar"
plugin_menu=false
case $mode in
    archive_menu|ocr_menu|model_menu|json_menu|send_menu|plugin_menus|md5_menu|sha1_menu) plugin_menu=true ;;
esac
bin=$WORK/prefix/bin
ini=$XDG_CONFIG_HOME/linuxshun/linuxshun.ini
data=$XDG_DATA_HOME/linuxshun
screens=$root/build/final2-screens/$LANG
mkdir -p "$data" "$screens"
key() { "$bin/nested_input" "integration:$*"; }
geometry() { python3 -B "$here/geometry.py" "$WORK/kwin.log" "$@"; }
photo() {
    "$bin/nested_input" snapshot
    cp desktop.png "$screens/$1.png"
    case $1 in
        folder-search|blank-search|archive_menu-result) geometry panel Virtual-0 first ;;
        images_ocr) geometry ocr ;;
        plasma-typing|plasma-launcher|meta-s|uri-search|send_menu-result) geometry box ;;
    esac
}
component=linuxshun_$(printf '%s' "$ini" | sha256sum | cut -c1-16)
export INTEGRATION_COMPONENT=$component
shortcut() { busctl --user call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel shortcutKeys as 4 "$component" open"$1" "" ""; }
bound() { [[ $(shortcut "$1") != 'a(ai) 0' && $(shortcut "$1") == *" $2 "* ]]; }
released() { ! bound 82 67108935; }
wait_for() {
    for _ in {1..65}; do if "$@"; then return; fi; sleep .055; done
    echo "Timed out waiting for $*" >&2
    tail -14 app.log >&2 || true
    exit 1
}
test_action() { busctl --user call org.linuxshun.Test /test org.linuxshun.Test action s "$1"; }
cleanup() {
    set +e
    if [[ -f "$data/instance.lock" ]]; then "$bin/linuxshun" --quit >>app.log 2>&1; fi
    if [[ -n ${launcher:-} && -e /proc/$launcher ]]; then wait "$launcher"; fi
    for pid in $(jobs -pr); do kill "$pid" 2>/dev/null; done
    wait
}
trap cleanup EXIT
mkdir -p "$HOME/资料/child" "$HOME/目标/known" "$WORK/files"
touch keys.log
mkdir -p "$HOME/常用" "$HOME/最近"
printf '{"format":"linuxshun-favorites","version":1,"favorites":[{"kind":"folder","name":"常用","path":"%s/常用"}]}\n' "$HOME" >"$data"/favorites.json
printf 'shell:AppsFolder\\fixture.desktop\t9\t%s\t8\n' "$(date +%s%3N)" >"$data"/history.txt
printf '%s/最近\t2\t%s\t1\n' "$HOME" "$(date +%s%3N)" >>"$data"/history.txt
printf '[Desktop Entry]\nType=Application\nName=Fixture\nIcon=system-search\nExec=/usr/bin/touch "%s/app-started"\n' "$WORK" >"$XDG_DATA_HOME/applications/fixture.desktop"
/usr/libexec/dconf-service >dconf.log 2>&1 &
/usr/libexec/at-spi-bus-launcher --launch-immediately >access.log 2>&1 &
status=(org.a11y.Bus /org/a11y/bus org.a11y.Status IsEnabled)
granted() { [[ $(busctl --user call org.linuxshun.Search /Search org.linuxshun.Search AccessibilityEnabled) == "b $1" ]]; }
access_is() { [[ $(busctl --user get-property "${status[@]}" 2>/dev/null) == "b $1" ]]; }
wait_for access_is false
mkdir -p "$XDG_CONFIG_HOME/linuxshun"
if ! $plugin_menu; then
    case $mode in
        reader) busctl --user set-property "${status[@]}" b true; wait_for access_is true ;;
        settings|consent|restart|images*|plasma|window_find|panel-*|search_menu|geometry_*|bar_off) ;;
        *) printf '[General]\naccessibility=true\n' >"$XDG_CONFIG_HOME/linuxshun/integration.ini" ;;
    esac
fi
if [[ $mode != geometry_* ]]; then
    "$bin/clipboard_fixture" >fixture.log 2>&1 &
    wait_for test -f ready
fi
printf 'synthetic-0' >"$data"/input-token
chmod 600 "$data/input-token"
printf '[General]\nPasteAllowed=true\n' >"$data"/input.ini
capture=false; pin=false; hang=false; preview=true; ocr=false
case $mode in
    images|images_pin) pin=true ;;
    images_hang) hang=true ;;
esac
if [[ $mode == images || $mode == images_hang ]]; then hang=true; fi
if [[ $mode == images || $mode == images_ocr ]]; then ocr=true; fi
if [[ $mode == images* ]]; then capture=true; fi
case $mode in images_pin|images_hang|images_ocr) preview=false ;; esac
explorer=true
if $plugin_menu; then preview=false; explorer=false; fi
printf 'ocr=%s\npreviewMenu=%s\n' "$ocr" "$preview" >>"$XDG_CONFIG_HOME/linuxshun/integration.ini"
if [[ $capture == true ]]; then
    mkdir -p "$data/plugins/linuxshun.capture.data"
    printf '[Capture]\nLine=true\nPinKeep=false\nHistoryCount=0\n' >"$data/plugins/linuxshun.capture.data/capture.ini"
fi
language=zh
if [[ $LANG == C* ]] && { $plugin_menu || [[ $mode == images* || $mode == dolphin || $mode == plasma || $mode == search_menu || $mode == geometry_* ]]; }; then
    language=en
fi
cat >"$ini" <<INI
[Launcher]
ExplorerMenu=$explorer
ExplorerPinPicture=$pin
ExplorerHangPicture=$hang
SpacePreviewFolders=true
UriProtocol=true
SpacePreview=true
DialogJump=true
DialogAutoJump=$([[ $mode == bar_auto ]] && echo true || echo false)
DialogAutoJumpAsked=true
[Appearance]
Language=$language
TaskbarIcon=color
[Clipboard]
Enabled=true
[Taskbar]
WinS=true
[Update]
Automatic=false
UsageReport=false
[Index]
Scope=folders
Folders=$HOME/目标
[Mcp]
Enabled=true
[Plugin.linuxshun.capture]
Enabled=$capture
[Plugin.linuxshun.gestures]
Enabled=false
[Plugin.linuxshun.translate]
Enabled=false
INI
if [[ $mode == md5_menu || $mode == sha1_menu ]]; then
    printf '[Plugin.linuxshun.tools]\nEnabled=false\nSetting.menuSha256=false\nSetting.menuMd5=%s\nSetting.menuSha1=%s\n' \
        "$([[ $mode == md5_menu ]] && echo true || echo false)" "$([[ $mode == sha1_menu ]] && echo true || echo false)" >>"$ini"
fi
start_app() {
    LINUXSHUN_APP_TEST=integration QT_QPA_PLATFORMTHEME=generic "$bin/linuxshun" --background "$@" >>app.log 2>&1 &
    launcher=$!
    wait_for bound 81 268435539
}
view() { [[ -s view.json ]] && python3 "$here/check-view.py" "$@"; }
if [[ $mode == geometry_* ]]; then
    source "$here/panel.sh"
    exit
fi
if [[ $mode == bar_* ]]; then
    touch "$HOME/目标/zebra.txt"
fi
if [[ $mode == release ]]; then
    kwin_wayland --virtual --socket private-keys --no-lockscreen >keys.log.kwin 2>&1 &
    shortcuts=$!
    for _ in {1..120}; do busctl --user status org.kde.kglobalaccel >/dev/null 2>&1 && break; sleep .05; done
fi
start_app
wait_for test -s view.json
authorized() { test_action restore | grep -q '"ok"'; }
wait_for authorized
settings_page() {
    "$bin/linuxshun" --settings --settings-at "integration,$1"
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
    wait_for grep -q '^accessibility=true' "$XDG_CONFIG_HOME/linuxshun/integration.ini"
    if [[ $mode == restart ]]; then
        "$bin/linuxshun" --quit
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
        wait_for grep -q '^accessibility=false' "$XDG_CONFIG_HOME/linuxshun/integration.ini"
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
    wait_for view query z
    photo plasma-typing
    key 1
    sleep .2
    key 506,397 272
    sleep .45
    wait_for view launcher
    photo plasma-launcher
    key 1
    sleep .25
    key 125+31
    sleep .3
    wait_for view launcher
    photo meta-s
    key 1
    sed -i 's/^TaskbarIcon=color/TaskbarIcon=mono/' "$ini"
    mono() { busctl --user call org.linuxshun.Search /Search org.linuxshun.Search PanelData | grep -q 'data:image/png;base64,'; }
    wait_for mono
    key 10,10 506,397
    sleep .3
    photo plasma-mono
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
if [[ $mode == release ]]; then
    source "$here/release.sh"
    exit
fi
if [[ $mode == bar_* ]]; then
    source "$here/bar.sh"
    exit
fi
folder=$HOME/目标
case $mode in
    images*)
        folder=$HOME/图片
        mkdir -p "$folder"
        file="$folder/图片 a & b.png"
        python3 "$here/check-view.py" draw "$file"
        ;;
esac
if $plugin_menu; then
    source "$here/plugin-menu.sh"
    prepare_plugin
fi
if [[ $mode != cold ]]; then
    dolphin --new-window "$folder" >dolphin.log 2>&1 &
    dolphin=$!
    if [[ $mode == images* || $mode == *_menu || $mode == plugin_menus ]]; then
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
    wait_for view preview "$HOME/目标/known"
    [[ $(wc -l <starts) == 2 ]]
    exit
fi
open_menu() {
    local count=$1
    # 文件加载完才有文件菜单，否则右键落在文件夹空白处。
    if [[ $mode == images* ]]; then
        for _ in {1..40}; do
            "$bin/nested_input" snapshot
            if python3 "$here/check-view.py" loaded 2>/dev/null; then break; fi
            sleep .1
        done
        python3 "$here/check-view.py" loaded
    fi
    for _ in {1..5}; do
        key 1 102 127
        "$bin/nested_input" snapshot
        if python3 "$here/logos.py" "$count" >rows 2>/dev/null; then break; fi
    done
    python3 "$here/logos.py" "$count" >rows
    cp desktop.png "$screens/dolphin-$mode.png"
}
if [[ $mode == images ]]; then
    open_menu 4
    exit
fi
if [[ $mode == images_* ]]; then
    open_menu 1
    key "$(head -1 rows)" 272
    case $mode in
        images_preview) wait_for view preview "$file" ;;
        images_ocr)
            wait_for grep -F 'text read in' "$data/plugins.log"
            grep -F 480x240 "$data/plugins.log"
            font=$WORK/prefix/share/linuxshun/fonts/AlibabaPuHuiTi-3-55-Regular.ttf
            grep -Fq "$font" "/proc/$launcher/maps"
            capture_pid=
            for pid in $(cat "/proc/$launcher"/task/*/children 2>/dev/null); do
                if [[ $(readlink "/proc/$pid/exe") == "$WORK/prefix/lib/linuxshun/plugins/linuxshun.capture/LinuxShunCapture" ]]; then
                    capture_pid=$pid; break
                fi
            done
            [[ -n $capture_pid ]] || { echo 'Missing installed capture process' >&2; exit 1; }
            grep -Fq "$font" "/proc/$capture_pid/maps" || { echo 'Missing capture UI font' >&2; exit 1; }
            echo 'Installed host and capture plugin mapped the shared UI font'
            ;;
        *) sleep .6 ;;
    esac
    sleep .35
    photo "$mode"
    python3 "$here/check-view.py" "$mode"
    exit
fi
if $plugin_menu; then
    run_plugin
    exit
fi
if [[ $mode == dolphin ]]; then
    open_menu 1
    key "$(head -1 rows)" 272
    wait_for view folder "$HOME/目标/known"
    photo folder-search
    key 1 1 1
    wait_for bound 83 201326624
    sed -i 's/^ExplorerMenu=true/ExplorerMenu=false/;s/^UriProtocol=true/UriProtocol=false/' "$ini"
    wait_for test -f "$XDG_DATA_HOME/kio/servicemenus/linuxshun-search-in.desktop"
    wait_for test -f "$XDG_DATA_HOME/applications/org.linuxshun.URL.desktop"
    open_menu 0
    key 1 102
    test_action original-text
    test_action owns-clipboard | grep -q yes
    sleep .15
    key 29+56+57 29+56+57 140,150
    wait_for view preview "$HOME/目标/known"
    photo dolphin-preview
    test_action owns-clipboard | grep -q yes
    test_action read | grep -q original-text
    echo 'Dolphin preview preserved clipboard content and ownership'
    exit
fi
if [[ $mode == search_menu ]]; then
    key 623,460 273
    # 负载高时菜单出现得慢，等到图标画出来。
    for _ in {1..20}; do
        sleep .15
        photo dolphin-blank
        if coords=$(python3 "$here/logos.py" 1 2>/dev/null); then break; fi
    done
    coords=$(python3 "$here/logos.py" 1)
    key "$coords" 272
    wait_for view folder "$HOME/目标"
    photo blank-search
    key 1 1
    wait_for dolphin_ready
    settings_page 1
    key 904,445 272
    wait_for test -f "$XDG_DATA_HOME/kio/servicemenus/linuxshun-search-in.desktop"
    grep '^ExplorerMenu=false' "$ini"
    key 904,445 272
    wait_for test ! -e "$XDG_DATA_HOME/kio/servicemenus/linuxshun-search-in.desktop"
    grep '^ExplorerMenu=true' "$ini"
    "$bin/nested_input" wheel
    # 等滚动停稳，再按第一个打开着的开关所在的行去点。
    for _ in {1..20}; do
        cp desktop.png before.png
        sleep .15
        photo uri-settings
        if cmp -s before.png desktop.png; then break; fi
    done
    uri=$(python3 "$here/switches.py")
    key "904,$uri" 272
    wait_for test -f "$XDG_DATA_HOME/applications/org.linuxshun.URL.desktop"
    grep '^UriProtocol=false' "$ini"
    key "904,$uri" 272
    wait_for test ! -e "$XDG_DATA_HOME/applications/org.linuxshun.URL.desktop"
    grep '^UriProtocol=true' "$ini"
    key 1
    update-desktop-database "$WORK/prefix/share/applications"
    gio open 'linuxshun://search/test'
    wait_for view query test
    photo uri-search
    exit
fi
if [[ $mode == consent ]]; then
    key 102 29+56+57
    wait_for view preview "$HOME/目标/known"
    key 1
fi
# 单次登记耗时受机器负载影响，取几次打开中最快的一次。登记普遍变慢时仍会失败。
for attempt in {1..6}; do
    rm -f latency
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
    [[ $(cat latency) -gt 300 ]] || break
    [[ $attempt -lt 6 ]] || { echo 'Ctrl+G registration is slow every time' >&2; exit 1; }
    kill "$dialog"
    wait "$dialog" 2>/dev/null || true
    wait_for released
done
! bound 83 201326624 || exit 1
if [[ $mode == cold ]]; then
    [[ $(wc -l <starts) == 1 ]]
    exit
fi
sleep .18
# 目标程序繁忙时，只读查询会超时返回空，应当重试而不是中断。
if [[ $mode == save ]]; then printf 'folders {}\ndirectory {}\n' >fake; fi
key 29+34 110,120
menu_ready() { python3 "$here/check-dialog.py" 常用 2>/dev/null; }
wait_for menu_ready
sleep .15
photo "$mode-list"
key 108 28
if [[ $mode == gtk || $mode == gtk4 ]]; then
    wait_for grep -q '^29+38$' keys.log
else
    wait_for grep -q '^28$' keys.log
fi
sleep .9
photo "$mode"
cat keys.log
if [[ $mode == gtk || $mode == gtk4 ]]; then
    # 这两种可能是选文件夹窗口，程序只填路径，回车留给用户。
    [[ $(cat keys.log) == '29+38' ]]
    ! grep -Fx "$HOME/目标" result
    key 28
    sleep .9
else
    [[ $(cat keys.log) == $'29+38\n28' ]]
fi
if [[ $mode == gtk* ]]; then
    grep -Fx "$HOME/目标" result
    if [[ $mode == gtks || $mode == gtk4s ]]; then python3 "$here/check-dialog.py" save-this.txt; fi
else
    python3 "$here/check-dialog.py" "$HOME/目标/"
fi
if [[ $mode == gtk4* ]]; then kill "$dialog"; fi
key 1
# KWin 高负载时会晚几百毫秒才报告窗口关闭，按结果等待。停顿、乱序和崩溃由 release 用例检查。
wait_for released
[[ $(wc -l <starts) == 1 ]]
if [[ $mode == consent ]]; then
    settings_page 3
    key 904,260 272
    wait_for access_is false
    granted false
    key 1
    wait_for released
    ! bound 83 201326624 || exit 1
    [[ ! -d /proc/$(head -1 starts) ]]
    "$bin/clipboard_fixture" chooser-open >disabled-result 2>disabled-err &
    sleep .75
    ! bound 82 67108935 || exit 1
    [[ $(wc -l <starts) == 1 ]]
fi
echo "Verified navigation and released Ctrl+G for $mode"
