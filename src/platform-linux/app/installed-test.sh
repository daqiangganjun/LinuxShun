#!/usr/bin/env bash
set -euo pipefail
out=$1
port=$2
mode=${3:-installed}
work=$(mktemp -d "$(realpath "$port/../../build")/ie.XXXXXX")
source "$port/test-session.sh"
own_test_session "$work"
echo "Installed test: $work"
prefix=$work/prefix
install_test_prefix "$out" "$prefix" >"$work/install.log"
unset LD_LIBRARY_PATH CMAKE_PREFIX_PATH LD_PRELOAD
export PATH=/usr/bin:/bin
cd "$work"
python3 - "$prefix" "$(realpath "$port/../..")" <<'PY'
from pathlib import Path
import sys

prefix, repo = sys.argv[1:]
for file in Path(prefix).rglob('*'):
    if not file.is_file() or file.suffix == '.desktop':
        continue
    data = file.read_bytes()
    if any(repo.encode(codec) in data for codec in ('utf-8','utf-16-le','utf-16-be')):
        sys.exit(f"Build path found in {file.name}")
PY
export LINUXSHUN_NO_LAN=1
for tool in linuxshun LinuxShunExtract LinuxShunSmb LinuxShunCapture LinuxShunClipboard ws LinuxShunMcp; do
    exe=$prefix/bin/$tool
    if [[ $tool == LinuxShunCapture ]]; then exe=$prefix/lib/linuxshun/plugins/linuxshun.capture/$tool; fi
    ldd -r "$exe" >"$tool.ldd"
    if grep -E 'not found|undefined symbol|/build/deps/|/native-port/bin/' "$tool.ldd"; then exit 1; fi
done
grep -F "$prefix/bin/../lib/linuxshun/libpdfium.so" LinuxShunExtract.ldd
for entry in org.linuxshun.LinuxShun org.linuxshun.Screenshot; do
    grep -q '^X-KDE-Wayland-Interfaces=org_kde_plasma_window_management$' "$prefix/share/applications/$entry.desktop"
done
! grep -r 'fake_input' "$prefix/share/applications" || exit 1
mkdir -p tools profile/linuxshun profile/plugins/linuxshun.capture.data owned/extra added screens
cp "$out/app/nested_input" "$out/app/clipboard_fixture" tools/
apps=$work/home/.local/share/applications
mkdir -p "$apps" home/.config/menus
cp /etc/xdg/menus/plasma-applications.menu home/.config/menus/applications.menu
printf '[Desktop Entry]\nType=Application\nName=Clipboard source\nExec=%s/tools/clipboard_fixture\n' "$work" >"$apps/org.linuxshun.source.desktop"
if [[ $mode == installed-readers || $mode == installed-commands || $mode == installed-pack-* ]]; then
    mkdir -m 700 profile/components
    cp -a "$out/capture/components/ppocr-v6-ort1.30.0-linux-x64" profile/components/
fi
printf '[Desktop Entry]\nType=Application\nName=Private input tool\nExec=%s/tools/nested_input\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n' "$work" >"$apps/nested_input.desktop"
printf '[Desktop Entry]\nType=Application\nName=LinuxShunFixture\nName[zh_CN]=紫色飞船\nExec=/usr/bin/touch "%s/app-started"\nIcon=system-search\n' "$work" >"$apps/fixture.desktop"
printf '[Desktop Entry]\nType=Application\nName=Fixture opener\nNoDisplay=true\nExec="%s/tools/open" %%f\nMimeType=text/plain;\n' "$work" >"$apps/opener.desktop"
printf '[Default Applications]\ntext/plain=opener.desktop;\n' > home/.config/mimeapps.list
for tool in systemsettings open; do
    printf '#!/bin/bash\nprintf "%%s" "$1" >"$WORK/%s.result"\n' "$tool" >"tools/$tool"
    chmod +x "tools/$tool"
done
cat >>tools/open <<'SH'
exec kdialog --title "LinuxShun test document" --textbox "$1" 540 300
SH
cat >profile/linuxshun/linuxshun.ini <<INI
[Launcher]
ExplorerMenu=false
UriProtocol=false
[Appearance]
Language=${LINUXSHUN_LANGUAGE:-zh}
[Index]
Scope=folders
Folders=$work/owned
[Content]
Enabled=true
Index=true
IndexWhenIdle=false
[Clipboard]
Hotkey=Ctrl+Shift+F8
Enabled=true
Screenshots=all
[Update]
Automatic=false
UsageReport=false
INI
printf '[Capture]\nHotkey=Ctrl+Alt+A\nOcrHotkey=Ctrl+Alt+J\nPinKeep=false\nHistoryCount=0\n' >profile/plugins/linuxshun.capture.data/capture.ini
if [[ $mode == installed-commands ]]; then
    printf 'Line=true\n' >>profile/plugins/linuxshun.capture.data/capture.ini
fi
if [[ $mode == installed-library || $mode == installed-consent ]]; then
    python3 "$port/../../tests/linux-plugins/library.py" "$port/../plugins-sdk/winshun.py" library
fi
if [[ $mode == installed-community ]]; then
    # 真实的社区插件要联网，不进 CTest。LINUXSHUN_COMMUNITY 指向 tests/linux-plugins/community.py 备好的文件夹。
    cp -a "$LINUXSHUN_COMMUNITY" library
    mkdir -p owned/vault/.obsidian owned/shots
    for i in 1 2; do cp "$out/../thirdparty-screens/0$i"-*.png "owned/shots/shot$i.png"; done
    printf '# Orbit\n- [ ] old task\n' >owned/vault/Tasks.md
    PATH=$PATH:${LINUXSHUN_NODE:-/usr/bin}
fi
if [[ $mode == installed-scroll ]]; then
    # 长截图走 PipeWire 连续取帧，会话里要有 PipeWire。
    mkdir -p "$work/home/.config/wireplumber/wireplumber.conf.d"
    printf 'wireplumber.profiles = { main = { hardware.audio = disabled, hardware.bluetooth = disabled, hardware.video-capture = disabled } }\n' \
        >"$work/home/.config/wireplumber/wireplumber.conf.d/capture.conf"
fi
status=0
NESTED_DATA_DIRS="$prefix/share:/usr/share" NESTED_KWIN_ARGS="--width 1440 --height 900" "$port/nested-session.sh" "$work" bash -euc '
    export LANG="$1" LC_ALL="$1" QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic LP_NUM_THREADS=2
    export LINUXSHUN_NO_LAN=1
    export PATH="$WORK/tools:$PATH" INPUT_TOOL="$WORK/tools/nested_input" LINUXSHUN_APP_TEST="$2"
    export LINUXSHUN_UPDATE_FEED="http://127.0.0.1:1/latest"
    if [[ $2 == installed-library || $2 == installed-consent || $2 == installed-community ]]; then export LINUXSHUN_PLUGIN_INDEX="$WORK/library/index.json"; fi
    if [[ $2 == installed-pack-* ]]; then
        exec bash "$3/tests/linux-host/Session.sh" "$3" "$2"
    fi
    if [[ $2 == installed-audit* ]]; then
        printf "#!/bin/sh\nexit 0\n" > "$WORK/tools/konsole"
        chmod +x "$WORK/tools/konsole"
        export https_proxy=http://127.0.0.1:1 http_proxy=http://127.0.0.1:1
        sed -i "/^\[Default Applications\]/a inode/directory=opener.desktop;" "$HOME/.config/mimeapps.list"
        sed -i "s@^MimeType=.*@MimeType=text/plain;inode/directory;@" "$XDG_DATA_HOME/applications/opener.desktop"
        sed -i "/^exec kdialog/d" "$WORK/tools/open"
    fi
    if [[ $2 == installed-scroll ]]; then
        export PIPEWIRE_RUNTIME_DIR="$XDG_RUNTIME_DIR"
        pipewire >"$WORK/pipewire.log" 2>&1 &
        pw=$!
        for i in {1..100}; do [[ -S "$XDG_RUNTIME_DIR/pipewire-0" ]] && break; sleep .05; done
        wireplumber >"$WORK/wireplumber.log" 2>&1 &
        wp=$!
    fi
    if [[ $2 != installed ]]; then
        "$WORK/tools/clipboard_fixture" >"$WORK/fixture.log" 2>&1 &
        peer=$!
        trap "kill $peer ${wp:-} ${pw:-} 2>/dev/null || true; wait $peer ${wp:-} ${pw:-} 2>/dev/null || true" EXIT
        for i in {1..100}; do [[ ! -f "$WORK/ready" ]] || break; sleep .05; done
        [[ -f "$WORK/ready" ]]
        if [[ $2 == installed-commands ]]; then
            "$WORK/tools/nested_input" snapshot
            "$WORK/prefix/bin/linuxshun" --profile "$WORK/profile" --pin "$WORK/desktop.png"
        else
            "$WORK/prefix/bin/linuxshun" --profile "$WORK/profile" --background
        fi
        if [[ $2 == installed-clip ]]; then
            [[ ! -e "$WORK/profile/meta-v.json" ]]
            busctl --user call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel shortcutKeys as 4 plasmashell show-on-mouse-pos Plasma Clipboard | grep -q 268435542
        fi
        exit
    fi
    "$WORK/prefix/bin/linuxshun" --profile "$WORK/profile" --background &
    parent=$!
    for i in $(seq 900); do
        kill -0 "$parent" 2>/dev/null || break
        if [[ -s "$WORK/restart" ]]; then
            child=$(cat "$WORK/restart")
            [[ "$child" =~ ^[0-9]+$ && $(readlink "/proc/$child/exe") == "$WORK/prefix/lib/linuxshun/plugins/linuxshun.capture/LinuxShunCapture" ]]
            grep -Eq "^PPid:[[:space:]]+$parent$" "/proc/$child/status"
            kill -KILL "$child"
            break
        fi
        sleep 0.05
    done
    wait "$parent"
    [[ -e "$WORK/tray-quit" && -s "$WORK/profile/index/index.bin" ]]
    [[ $(stat -c %a "$WORK/profile/index") == 700 ]]
    sleep 0.15
    "$INPUT_TOOL" snapshot
    mv desktop.png screens/13-exited.png
' run "${LANG:-C.UTF-8}" "$mode" "$(realpath "$port/../..")" >runtime.log 2>&1 || status=$?
cat runtime.log
if [[ $mode == installed-pack-* ]]; then
    target="$port/../../build/host3-screens"
    if [[ ${LANG:-C} == C* ]]; then target="$target/en"; fi
    mkdir -p "$target"
    if compgen -G "screens/*.png" >/dev/null; then cp screens/*.png "$target/"; fi
fi
if [[ $mode == installed-library || $mode == installed-consent || $mode == installed-community ]]; then
    target=$port/../../build/thirdparty-screens
    if [[ $mode == installed-community ]]; then target+=/community; elif [[ ${LANG:-C} == C* ]]; then target+=/c-locale; fi
    mkdir -p "$target"
    if compgen -G "screens/*.png" >/dev/null; then mv screens/*.png "$target/"; fi
    if [[ -f community.jsonl ]]; then cp community.jsonl "$target/"; fi
fi
if [[ -f profile/plugins.log ]]; then tail -24 profile/plugins.log; fi
if [[ $mode == installed-commands ]]; then
    mkdir -p "$out/screens-host2"
    if compgen -G "screens/*.png" >/dev/null; then cp screens/*.png "$out/screens-host2/"; fi
fi
mkdir -p "$out/screens-e2e"
if compgen -G "screens/*.png" >/dev/null; then cp screens/*.png "$out/screens-e2e/"; fi
((status==0)) || exit "$status"
if grep -Eq 'qrc:.*(\.qml:|QML )|QQml.*failed' runtime.log; then exit 1; fi
