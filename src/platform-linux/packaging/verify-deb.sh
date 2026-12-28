#!/usr/bin/env bash
# 两次封装之间只传路径。所有 dpkg 写入都在命名空间的临时文件系统。
set -euo pipefail
if [[ ${1:-} == --setup ]]; then export PATH=/system/bin:/system/sbin; fi
here=$(cd "$(dirname "$0")" && pwd -P)
if [[ ${1:-} != --inside && ${1:-} != --setup ]]; then
    [[ $# == 2 ]] || { echo 'Usage: verify-deb.sh OLD.deb NEW.deb' >&2; exit 2; }
    root=$(cd "$here/../../.." && pwd -P)
    mkdir -p "$root/build/pkg"
    work=$(mktemp -d "$root/build/pkg/d.XXXXXX")
    source "$root/src/platform-linux/test-session.sh"
    own_test_session "$work"
    echo "Isolated test: $work"
    mkdir "$work/pdf"
    for dep in libqt6pdfquick6 qt6-image-formats-plugin-pdf qml6-module-qtquick-pdf; do
        if [[ $(dpkg-query -W -f='${db:Status-Status}' "$dep" 2>/dev/null || :) != installed ]]; then
            cp "$root/build/deps/kde-debs/${dep}_"*.deb "$work/pdf/"
        fi
    done
    cp "$root/build/cc/app/clipboard_fixture" "$work/clipboard_fixture"
    mkdir -p "$work/home/.config/menus" "$work/home/.local/share/applications"
    cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
    printf '[Desktop Entry]\nType=Application\nName=Clipboard fixture\nExec=%s/clipboard_fixture\n' "$work" >"$work/home/.local/share/applications/org.linuxshun.source.desktop"
    for name in SHA256SUMS SHA256SUMS.sig release.pem; do
        cp "$(dirname "$2")/$name" "$work/$name"
    done
    cat >"$work/apt-test" <<'EOF'
#!/bin/sh
set -e
[ "$1 $2 $3 $4" = '-y --no-remove --only-upgrade install' ]
cmp "$5" /input/new.deb
touch /run/verified-by-apt-test
EOF
    chmod +x "$work/apt-test"
    export PATH=/usr/bin:/bin
    unset LD_LIBRARY_PATH LD_PRELOAD WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS
    bwrap --clearenv --setenv PATH /system/bin --setenv WORK "$work" --die-with-parent --unshare-all --uid 0 --gid 0 \
        --ro-bind /usr /system --ro-bind "$work/apt-test" /system/bin/apt-get \
        --ro-bind /etc /etc --tmpfs /etc/xdg --tmpfs /etc/polkit-1 --tmpfs /usr --cap-add CAP_SYS_CHROOT \
        --ro-bind /var/lib/dpkg /system-dpkg --tmpfs /var/lib/dpkg --dir /var/log --dir /var/cache --dir /run \
        --dir /usr/bin --dir /usr/share --dir /usr/lib --overlay-src /usr/lib/x86_64-linux-gnu --tmp-overlay /usr/lib/x86_64-linux-gnu \
        --tmpfs /usr/lib/x86_64-linux-gnu/qt6/qml/QtQuick --tmpfs /usr/lib/x86_64-linux-gnu/qt6/plugins/imageformats \
        --ro-bind /usr/lib64 /usr/lib64 --ro-bind /usr/sbin /usr/sbin \
        --symlink usr/bin /bin --symlink usr/sbin /sbin --symlink usr/lib /lib --symlink usr/lib64 /lib64 \
        --proc /proc --dev /dev --dir /sys --ro-bind "$here/../nested-session.sh" /session --ro-bind "$here" /probe \
        --ro-bind "$(realpath -e "$1")" /input/old.deb --ro-bind "$(realpath -e "$2")" /input/new.deb \
        --bind "$work" "$work" --chdir "$work" -- /system/bin/bash /probe/verify-deb.sh --setup
    exit
fi
[[ $EUID == 0 && $here == /probe && -f /input/new.deb && $PWD == "$WORK" ]]
for dir in /usr /etc/xdg /etc/polkit-1 /var/lib/dpkg; do
    [[ $(findmnt --noheadings -o FSTYPE --mountpoint "$dir") == tmpfs ]]
done
if [[ $1 == --setup ]]; then
    tools=()
    for tool in /system/bin/*; do
        case ${tool##*/} in ws|linuxshun|LinuxShun*|linuxshun-before-uninstall) continue;; esac
        tools+=("$tool")
    done
    ln -s "${tools[@]}" /usr/bin/
    ln -s /system/libexec /usr/libexec
    mkdir -p /usr/share/dbus-1
    cp /system/share/dbus-1/session.conf /usr/share/dbus-1/
    export XDG_DATA_DIRS=/usr/share:/system/share
    for dir in /system/share/* /system/lib/*; do
        case ${dir##*/} in doc|man|applications|mime|icons|kio|plasma|dbus-1|lintian|linuxshun|x86_64-linux-gnu) continue;; esac
        ln -s "$dir" "/usr/${dir#/system/}"
    done
    export PATH=/usr/bin:/usr/sbin:/bin:/sbin
    mkdir -p /var/lib/dpkg/{info,updates,triggers} /etc/xdg/autostart
    # 本机可能正装着 LinuxShun，隔离环境里当作没有。
    awk 'BEGIN { RS = ""; ORS = "\n\n" } !/^Package: linuxshun\n/' /system-dpkg/status >/var/lib/dpkg/status
    cp -R /system/share/mime /usr/share/mime
    grep -E '^/usr/share/(applications|mime/packages) ' /system-dpkg/triggers/File >/var/lib/dpkg/triggers/File
    for dep in desktop-file-utils shared-mime-info; do
        cp "/system-dpkg/info/$dep.postinst" "/system-dpkg/info/$dep.triggers" /var/lib/dpkg/info/
    done
    for list in /system-dpkg/info/*.list; do
        [[ ${list##*/} == linuxshun.list ]] || ln -s "$list" /var/lib/dpkg/info/
    done
    for qt in qml/QtQuick plugins/imageformats; do
        dest=/usr/lib/x86_64-linux-gnu/qt6/$qt
        [[ $(findmnt -no FSTYPE -M "$dest") == tmpfs ]]
        cp -R "/system/lib/x86_64-linux-gnu/qt6/$qt/." "$dest/"
    done
    if compgen -G "$WORK/pdf/*.deb" >/dev/null; then
        [[ $(findmnt -no FSTYPE -M /usr/lib/x86_64-linux-gnu) == overlay ]]
        dpkg --no-triggers -i "$WORK/pdf/"*.deb
    fi
    exec bash /session "$WORK" bash /probe/verify-deb.sh --inside
fi
[[ $EUID == 0 && $here == /probe && -f /input/new.deb && $PWD == "$WORK" &&
   $HOME == "$WORK/home" && $XDG_RUNTIME_DIR == "$WORK/run" && $LINUXSHUN_NESTED == 1 &&
   $WAYLAND_DISPLAY == wayland-nested && $DBUS_SESSION_BUS_ADDRESS == unix:path="$WORK"/run/* ]]
[[ ! -e /usr/bin/linuxshun ]]
export QT_QUICK_BACKEND=software LINUXSHUN_NO_LAN=1 LINUXSHUN_UPDATE_FEED=http://127.0.0.1:1/latest
version() { dpkg-query -W -f='${Version}' linuxshun; }
install_deb() { dpkg --no-triggers -i "$1"; }
refresh() {
    local dep
    for dep in desktop-file-utils shared-mime-info; do
        if [[ -n $(dpkg-query -W -f='${Triggers-Pending}' "$dep") ]]; then
            dpkg --triggers-only "$dep"
        fi
    done
}
old=$(dpkg-deb -f /input/old.deb Version)
new=$(dpkg-deb -f /input/new.deb Version)
dpkg --compare-versions "$new" gt "$old"
entry=/etc/xdg/autostart/org.linuxshun.LinuxShun.desktop
pid() { sed -n 's/.* @linuxshun\.package\.\([0-9]*\)@*$/\1/p' /proc/net/unix |head -1; }
wait_new() {
    for _ in {1..180}; do
        current=$(pid)
        if [[ -n $current && $current != "${1:-}" ]]; then
            [[ $(readlink "/proc/$current/exe") == /usr/bin/linuxshun ]]
            return
        fi
        sleep .05
    done
    tail -35 app.log >&2
    echo "Missing session endpoint" >&2
    exit 1
}
check_install() {
    python3 -I /probe/layout.py
    [[ ! -e /usr/bin/LinuxShunCapture && ! -e /usr/share/applications/org.linuxshun.capture.plugin.desktop ]]
    local reported
    reported=$(/usr/bin/ws --version)
    [[ $reported == "ws ${1%.*}" || $reported == "ws $1" ]]
    echo "Installed CLI: $reported"
    for desktop in /usr/share/applications/org.linuxshun.*.desktop; do desktop-file-validate "$desktop"; done
    grep -Fx 'Exec="/usr/bin/linuxshun"' /usr/share/applications/org.linuxshun.LinuxShun.desktop
    grep -Fx 'X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2' /usr/share/applications/org.linuxshun.LinuxShun.desktop
    grep -Fx 'Exec="/usr/lib/linuxshun/plugins/linuxshun.capture/LinuxShunCapture" --capture' /usr/share/applications/org.linuxshun.capture.desktop
    grep -Fx 'x-scheme-handler/linuxshun=org.linuxshun.URL.desktop;' /usr/share/applications/mimeinfo.cache
    if [[ -e /usr/share/mime/packages/linuxshun-models.xml ]]; then
        grep -F ':model/fbx:*.fbx' /usr/share/mime/globs2
        grep -F 'model/fbx=org.linuxshun.models.desktop;' /usr/share/applications/mimeinfo.cache
        grep -F 'model/obj=org.linuxshun.models.desktop;' /usr/share/applications/mimeinfo.cache
    else
        if grep -Fq org.linuxshun.models.desktop /usr/share/applications/mimeinfo.cache; then exit 1; fi
    fi
    if [[ -e /usr/lib/linuxshun/LinuxShunMouse ]]; then
        [[ $(stat -c '%u:%g:%a' /usr/lib/linuxshun/LinuxShunMouse) == 0:0:755 ]]
        echo 'Mouse helper: root:root 0755, no setuid'
    fi
    # 保存包拥有的文件名，卸载后逐个复核。
    while IFS= read -r path; do
        if [[ -f $path || -L $path ]]; then echo "$path"; fi
    done </var/lib/dpkg/info/linuxshun.list >>installed.paths
}
start_plugin() {
    local label=$1
    mkfifo "$WORK/$label.fifo"
    exec 8<>"$WORK/$label.fifo"
    /usr/lib/linuxshun/plugins/linuxshun.tools/LinuxShunTools <&8 8>&- >"$label.reply" 2>"$label.err" &
    resident=$!
    printf '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"locale":"en","dataDir":"%s","settings":{}}}\n' "$WORK/profile" >&8
    for _ in {1..100}; do grep -Fq linuxshun.tools "$label.reply" && break; sleep .05; done
    grep -Fq linuxshun.tools "$label.reply"
    [[ $(readlink /proc/$resident/exe) == /usr/lib/linuxshun/plugins/linuxshun.tools/LinuxShunTools ]]
    python3 -I /probe/verify-workers.py "$label" >"$label.workers" 2>&1 &
    workers=$!
    for _ in {1..150}; do
        if [[ -s $label/pids ]]; then break; fi
        if ! kill -0 "$workers" 2>/dev/null; then break; fi
        sleep .05
    done
    cat "$label.workers"
    [[ -s $label/pids ]]
}
plugin_gone() {
    [[ ! -e /proc/$resident ]]
    wait "$resident" || true
    exec 8>&-
    wait "$workers" || { cat "$2.workers" >&2; exit 1; }
    python3 -I - "$2/pids" <<'CHECK'
import sys,json
from pathlib import Path
pids=json.loads(Path(sys.argv[1]).read_text())
left=[name for name,pid in pids.items() if Path(f'/proc/{pid}/exe').exists()]
assert not left,left
print('No plugin or helper survived:',len(pids),'tracked PIDs plus resident tools')
CHECK
    echo "Resident plugin exited during $1"
}
# 模拟“记住授权”留下的规则和状态。对不上记录的在升级时撤销，卸载全部删除，别人的规则不动。
rules=/etc/polkit-1/rules.d
grants=/var/lib/linuxshun/mouse-grant
mkdir -p "$rules" "$grants"
touch "$rules/49-linuxshun-mouse-1000.rules" "$rules/49-other.rules" "$grants/1000"
install_deb /input/old.deb
refresh
[[ $(version) == "$old" && -L $entry && -z $(pid) ]]
[[ $(linuxshun --version) == "linuxshun $old" ]]
check_install "$old"
# 只在容器里给旧版提供临时公钥，直接检查授权端，apt-get 在进入命名空间时已替换。
cp release.pem /usr/share/linuxshun/release.pem
digest=$(cut -c1-64 SHA256SUMS)
signature=$(od -An -tx1 -v SHA256SUMS.sig | tr -d ' \n')
helper=/usr/lib/linuxshun/install-update
if "$helper" "$new" "$digest" "$signature" </input/old.deb; then exit 1; fi
if "$helper" "$new" "$digest" "$(printf '%0128d' 0)" </input/new.deb; then exit 1; fi
[[ ! -e /run/verified-by-apt-test ]]
"$helper" "$new" "$digest" "$signature" </input/new.deb
[[ -e /run/verified-by-apt-test ]]
echo 'Authorization helper rechecked the signature, payload, architecture and version'
[[ -f /usr/share/kio/servicemenus/linuxshun-search-in.desktop && -f /usr/share/plasma/plasmoids/org.linuxshun.search/metadata.json ]]
grep -F 'x-scheme-handler/linuxshun' /usr/share/applications/org.linuxshun.URL.desktop
umask 077
mkdir -p profile/linuxshun search
printf '[Launcher]\nHotkey=Alt+Space\n[Clipboard]\nEnabled=true\nWinV=true\n[Update]\nAutomatic=false\n[Index]\nScope=folders\nFolders=%s/search\n' "$WORK" >profile/linuxshun/linuxshun.ini
printf 'must survive\n' >profile/user-data
echo 'sample' >search/doc.txt
component=linuxshun_$(printf '%s' "$WORK/profile/linuxshun/linuxshun.ini" | sha256sum | cut -c1-16)
shortcut() { busctl --user call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel shortcutKeys as 4 "$component" open6 "" ""; }
original() { busctl --user call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel shortcutKeys as 4 plasmashell show-on-mouse-pos Plasma Clipboard; }
/usr/libexec/dconf-service >dconf.log 2>&1 &
dconf=$!
/usr/libexec/at-spi-bus-launcher --launch-immediately >access.log 2>&1 &
access=$!
access_is() {
    for _ in {1..80}; do
        [[ $(busctl --user get-property org.a11y.Bus /org/a11y/bus org.a11y.Status IsEnabled 2>/dev/null) == "b $1" ]] && return
        sleep .05
    done
    echo "Unexpected accessibility state" >&2
    return 1
}
access_is false
mkdir -p "$XDG_CONFIG_HOME/linuxshun"
printf '[General]\naccessibility=true\n' >"$XDG_CONFIG_HOME/linuxshun/integration.ini"
"$WORK/clipboard_fixture" >fixture.log 2>&1 &
peer=$!
trap 'kill "$peer" "$dconf" "$access" 2>/dev/null || true; wait "$peer" "$dconf" "$access" || true' EXIT
for _ in {1..100}; do [[ ! -f ready ]] || break; sleep .05; done
[[ -f ready ]]
owner=$(original)
echo "Original Meta+V and Meta+F8: $owner"
[[ $owner == *" 268435542 "* && $owner == *" 285212727 "* ]]
before=$(shortcut)
echo "Shortcut before start: $before"
/usr/bin/linuxshun --profile "$WORK/profile" --background >app.log 2>&1 &
first=$!
wait_new
[[ $first == "$current" ]]
access_is true
for _ in {1..140}; do [[ ! -s profile/index/index.bin ]] || break; sleep .05; done
for _ in {1..120}; do [[ $(shortcut) != *" 268435542 "* ]] || break; sleep .05; done
bound=$(shortcut)
echo "Shortcut while running: $bound"
[[ $bound != "$before" && $bound == *" 268435542 "* ]]
released=$(original)
[[ -f profile/meta-v.json && $released != *" 268435542 "* && $released == *" 285212727 "* ]]
refuse_upgrade() {
    if install_deb /input/new.deb >refused.log 2>&1; then echo 'Unsafe upgrade accepted' >&2; exit 1; fi
    grep -F "PID $first, UID 0" refused.log | grep -F "$1" | grep -F 'Quit LinuxShun first and retry'
    [[ $(pid) == "$first" && $(version) == "$old" && $(shortcut) == "$bound" && $(original) == "$released" ]]
}
start_plugin before_upgrade
ini=profile/linuxshun/linuxshun.ini
for _ in {1..100}; do mkdir "$ini.lock" 2>/dev/null && break; sleep .05; done # 程序可能正在写，等它放开
[[ -d $ini.lock ]]
refuse_upgrade 'settings write failed'
rmdir "$ini.lock"
mv profile/index/scope.json scope.saved
mkdir profile/index/scope.json
refuse_upgrade 'index snapshot write failed'
rmdir profile/index/scope.json
mv scope.saved profile/index/scope.json
echo 'Rejected upgrades kept the original process, version and Meta+V binding'
[[ -e /proc/$resident && -e /proc/$workers ]]
install_deb /input/new.deb
plugin_gone upgrade before_upgrade
refresh
check_install "$new"
wait_new "$first"
second=$current
access_is true
[[ $(version) == "$new" && ! -e /proc/$first && -s profile/index/index.bin ]]
[[ $(linuxshun --version) == "linuxshun $new" ]]
for _ in {1..100}; do [[ $(shortcut) != "$bound" ]] || break; sleep .05; done
[[ $(shortcut) == "$bound" && $(original) == "$released" && -f profile/meta-v.json ]]
grep -Fzxq "$WORK/profile" "/proc/$second/cmdline"
echo 'Upgrade restored the running profile and saved its snapshot'
[[ ! -e $rules/49-linuxshun-mouse-1000.rules && ! -e $grants/1000 && -f $rules/49-other.rules ]]
mkdir -p "$grants"
touch "$rules/49-linuxshun-mouse-1000.rules" "$grants/1000"
umask 022
mkdir -p broken/DEBIAN
printf 'Package: linuxshun\nVersion: %s.1\nArchitecture: amd64\nMaintainer: Test <test@example.org>\nDescription: failing preinst\n' "$new" >broken/DEBIAN/control
printf '#!/bin/sh\nexit 42\n' >broken/DEBIAN/preinst
chmod 755 broken/DEBIAN/preinst
dpkg-deb --build broken bad.deb
sha256sum /usr/bin/linuxshun >installed.sha
if install_deb "$WORK/bad.deb" >failure.log 2>&1; then exit 1; fi
grep -F 'exit status 42' failure.log
sha256sum -c installed.sha
[[ $(version) == "$new" ]]
wait_new "$second"
echo 'Failed upgrade left the previous version running'
access_is true
for _ in {1..100}; do [[ $(shortcut) != "$bound" ]] || break; sleep .05; done
[[ $(shortcut) == "$bound" && $(original) == "$released" ]]
start_plugin before_remove
# 回滚后重新启动的实例可能尚在核对快照。只接受这一种安全拒绝。
for attempt in {1..10}; do
    if dpkg --no-triggers --remove linuxshun >removal.log 2>&1; then cat removal.log; break; fi
    cat removal.log >&2
    grep -Fq "PID $current, UID 0, save confirmation: index refresh in progress" removal.log
    [[ $attempt != 10 && $(pid) == "$current" && $(shortcut) == "$bound" ]]
    access_is true
    sleep .25
done
plugin_gone removal before_remove
refresh
if grep -Fq 'org.linuxshun.' /usr/share/applications/mimeinfo.cache; then echo "Stale MIME handler" >&2; exit 1; fi
access_is false
echo 'Removal restored the original KDE accessibility setting'
echo "Shortcut after removal: $(shortcut)"
[[ $(shortcut) == "$before" && $(original) == "$owner" && ! -f profile/meta-v.json ]]
echo "Restored Meta+V and Meta+F8: $(original)"
[[ -z $(pid) && ! -e /usr/bin/linuxshun && ! -L $entry && ! -e /run/linuxshun.pending ]]
grep -Fqx 'must survive' profile/user-data
dpkg --no-triggers --purge linuxshun
grep -Fqx 'must survive' profile/user-data
[[ -s profile/index/index.bin && ! -e /usr/lib/linuxshun/package-session ]]
echo 'Removal and purge preserved the profile'

while IFS= read -r file; do
    [[ ! -e $file && ! -L $file ]] || { echo "Leftover package file: $file" >&2; exit 1; }
done <installed.paths
[[ ! -e /usr/lib/linuxshun && ! -e /usr/share/linuxshun ]]
[[ ! -e $rules/49-linuxshun-mouse-1000.rules && -f $rules/49-other.rules && ! -e /var/lib/linuxshun ]]
echo 'Removal deleted the remembered mouse authorization'
python3 -I - <<'PYTHON'
from pathlib import Path
import os
files=set(Path('installed.paths').read_text().splitlines())
for link in Path('/proc').glob('[0-9]*/exe'):
    try:
        program=os.readlink(link).removesuffix(' (deleted)')
    except FileNotFoundError:
        continue
    if program in files or program.endswith('/llama-server'):
        raise SystemExit('Process survived removal: '+program)
print('No package files or processes remain')
PYTHON
