#!/usr/bin/env bash
set -euo pipefail
bin=$1
port=$2
base=$(realpath "$port/../../build")
work=$(mktemp -d "$base/live.XXXXXX")
source "$port/test-session.sh"
own_test_session "$work"
echo "Private KWin: $work"
apps=$work/home/.local/share/applications
mkdir -p "$apps" "$work/profile/linuxshun" "$work/tools"
printf '[Launcher]\nExplorerMenu=false\nUriProtocol=false\n[Appearance]\nLanguage=zh\n[Clipboard]\nEnabled=true\nMaxItems=0\nMaxDays=0\n[Update]\nUsageReport=true\nAutomatic=false\n' >"$work/profile/linuxshun/linuxshun.ini"
mkdir -p "$work/owned"
printf '[Index]\nScope=folders\nFolders=%s/owned\n[Plugin.linuxshun.capture]\nEnabled=false\n' "$work" >>"$work/profile/linuxshun/linuxshun.ini"
for x in 1 2; do
    printf '[Desktop Entry]\nType=Application\nName=LinuxShunFixture%s\nName[zh_CN]=紫色飞船%s\nExec=/usr/bin/touch "%s/started%s"\nIcon=system-search\n' "$x" "$x" "$work" "$x" >"$apps/fixture$x.desktop"
done
if [[ ${4:-desktop} =~ ^(focus|stress)$ ]]; then
    sed -i '/^\[Launcher\]/a Hotkey=Ctrl+Shift+F9' "$work/profile/linuxshun/linuxshun.ini"
    sed -i '/^\[Clipboard\]/a Hotkey=Ctrl+Shift+F8' "$work/profile/linuxshun/linuxshun.ini"
fi
if [[ ${4:-desktop} == preview2 ]]; then
    cat >"$work/tools/自选程序 A" <<'SH'
#!/bin/bash
printf '%s' "$1" >"$WORK/custom-opened"
SH
    chmod +x "$work/tools/自选程序 A"
    cp "$port/../../tests/data/clipboard-oriented.jpg" "$work/owned/picture.jpg"
    cp "$port/../../resources/sounds/copy.wav" "$work/owned/audio.wav"
    ffmpeg -loglevel error -f lavfi -i testsrc2=size=320x200:rate=10 -t 3 -an -threads 1 -codec:v mpeg4 "$work/owned/movie.mp4"
fi
if [[ ${4:-desktop} == config ]]; then
    mkdir -p "$work/dotfiles/linuxshun"
    ln -s "$work/dotfiles" "$work/home/.config"
    cp "$work/profile/linuxshun/linuxshun.ini" "$work/dotfiles/linuxshun/"
    printf '\n[Results]\nTerminal=kitty\n' >>"$work/dotfiles/linuxshun/linuxshun.ini"
fi
mkdir -p "$work/home/.config/menus"
cat > "$work/tools/kitty" <<'SH'
#!/usr/bin/env bash
if [[ "$*" == "-- pkexec --keep-cwd /bin/bash -i" ]]; then touch "$WORK/admin-terminal"; fi
printf '%s|%s' "$PWD" "$#" > "$WORK/terminal"
SH
chmod +x "$work/tools/kitty"
cat >"$work/tools/desktop-program" <<'SH'
#!/bin/bash
[[ $PWD == "$WORK/owned" && $1 == "argument with spaces" && $2 == "%" && -z ${QT_QUICK_CONTROLS_STYLE:-} ]] || exit 1
touch "$WORK/program-started"
SH
chmod +x "$work/tools/desktop-program"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
cat >"$work/tools/open-fixture" <<'SH'
#!/bin/bash
printf '%s' "$1" >"$WORK/opened"
SH
chmod +x "$work/tools/open-fixture"
printf '[Desktop Entry]\nType=Application\nName=Fixture opener\nNoDisplay=true\nExec="%s/tools/open-fixture" %%f\nMimeType=text/plain;\n' "$work" >"$apps/opener.desktop"
printf '[Default Applications]\ntext/plain=opener.desktop;\n' >"$work/home/.config/mimeapps.list"
printf '[Desktop Entry]\nType=Application\nNoDisplay=true\nName=LinuxShun\nExec=%s\nX-KDE-Wayland-Interfaces=org_kde_plasma_window_management\n' "$bin" >"$apps/org.linuxshun.LinuxShun.desktop"
input=$(realpath "$(dirname "$bin")/../app/nested_input")
printf '[Desktop Entry]\nType=Application\nName=Private input test\nExec=%s\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\n' "$input" >"$apps/nested_input.desktop"
if [[ ${4:-desktop} == indexing ]]; then
    perl -e 'chdir $ARGV[0] or die; for my $i (1..500) {mkdir "$i" or die; open my $empty,">","$i/seed" or die; close $empty; for my $j (1..1000) {link "$i/seed","$i/$j" or die}}' "$work/owned"
fi
if [[ ${4:-desktop} == measure || ${4:-desktop} == quota ]]; then
    sed -i '/^Scope=folders$/d; /^Folders=/d' "$work/profile/linuxshun/linuxshun.ini"
    printf '[Content]\nEnabled=false\n' >>"$work/profile/linuxshun/linuxshun.ini"
    total=500
    if [[ ${4:-desktop} == quota ]]; then total=1; fi
    perl -e 'chdir $ARGV[0] or die; for my $i (1..$ARGV[1]) {mkdir "batch$i" or die; for my $j (1..1000) {open my $f,">","batch$i/report-$j.txt" or die; close $f}}' "$work/home" "$total"
fi
if [[ ${4:-desktop} == review ]]; then
    printf '10 0 8:1 / / rw - ext4 /dev/example rw\n' >"$work/mountinfo"
    for item in code kate flatpak snap konsole gnome-terminal xdg-terminal-exec xterm x-terminal-emulator; do
        printf '#!/bin/bash\nprintf "%%s\\n" "$@" >"$WORK/%s.args"\n' "$item" >"$work/tools/$item"
        chmod +x "$work/tools/$item"
    done
    printf '[Desktop Entry]\nName=Test Kate\nType=Application\nNoDisplay=true\nExec=kate %%f\nMimeType=text/x-csrc;\n' >"$apps/kate.desktop"
    printf '[Desktop Entry]\nName=Test Code\nType=Application\nNoDisplay=true\nExec=code %%f\nMimeType=text/x-python;\n' >"$apps/code.desktop"
    printf 'text/x-csrc=kate.desktop;\ntext/x-python=code.desktop;\n' >>"$work/home/.config/mimeapps.list"
    cat >"$work/tools/sample.AppImage" <<'SH'
#!/bin/bash
for i in $(seq 500); do
    [[ ! -f "$WORK/closed" ]] || { touch "$WORK/survived"; exit 0; }
    sleep .05
done
SH
    chmod +x "$work/tools/sample.AppImage"
fi
if [[ ${4:-desktop} == search ]]; then
    sed -i '/^\[Launcher\]/a ClearOnOpen=true' "$work/profile/linuxshun/linuxshun.ini"
    mkdir -p "$work/owned/sub"
    echo x >"$work/owned/sub/hello-nested.txt"
fi
status=0
outputs="--width 1800 --height 1200"
if [[ ${4:-desktop} == mixed ]]; then
    outputs="--output-count 2 --width 1600 --height 1050"
    export NESTED_DATA_DIRS="$(realpath "$(dirname "$bin")/../share"):/usr/share"
    sed -i '/^\[Plugin.linuxshun.capture\]/,$d' "$work/profile/linuxshun/linuxshun.ini"
    sed -i '/^\[Clipboard\]/a Screenshots=all' "$work/profile/linuxshun/linuxshun.ini"
fi
if [[ ${4:-desktop} =~ ^(latency|service|crash)$ ]]; then sed -i '/^\[Launcher\]/a Hotkey=Ctrl+Alt+F9' "$work/profile/linuxshun/linuxshun.ini"; fi
NESTED_KWIN_ARGS="$outputs" "$port/nested-session.sh" "$work" bash -euc '
    export QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic LP_NUM_THREADS=2
    export PATH="$WORK/tools:$PATH"
    # 普通交互测试复用同一构建的着色器和 QML 缓存。冷启动和软件回退保留全新环境。
    if [[ ! $3 =~ ^(instant|indexing|latency|fallback|software|measure)$ ]]; then
        export MESA_SHADER_CACHE_DIR="$(dirname "$1")/../test-cache/mesa"
        export QML_DISK_CACHE_PATH="$(dirname "$1")/../test-cache/qml"
        mkdir -p "$MESA_SHADER_CACHE_DIR" "$QML_DISK_CACHE_PATH"
    fi
    export EXPECTED_SCALE="$2" LANG="$5" LC_ALL="$5"
    if [[ $3 == pages && -x "$4/../../../build/deps/office/root/usr/lib/libreoffice/program/soffice.bin" ]]; then export LINUXSHUN_TEST_OFFICE=$(realpath "$4/../../../build/deps/office/root"); fi
    kscreen-doctor output.1.scale."$2"
    if [[ $3 == software ]]; then export QT_QUICK_BACKEND=software; fi
    if [[ $3 == fallback ]]; then export __EGL_VENDOR_LIBRARY_FILENAMES="$WORK/no-egl-driver.json"; fi
    args=()
    if [[ $3 == config ]]; then
        LINUXSHUN_APP_TEST=config timeout 25 "$1" --background
        exit $?
    fi
    if [[ $3 == mixed ]]; then
        kscreen-doctor output.1.position.0,0 output.2.scale.1.5 output.2.position.1600,0
    fi
    if [[ $3 == quota ]]; then export LINUXSHUN_WATCH_LIMIT=1; fi
    if [[ $3 =~ ^(focus|stress|latency|mixed|indexing|instant|measure|quota|search)$ ]]; then args+=(--background); fi
    if [[ $3 == service || $3 == crash || $3 == conflict ]]; then
        exec bash "$4/lifecycle-test.sh" "$1" "$3"
    fi
    if [[ $3 == stress ]]; then
        load=()
        for ((i=0;i<$(nproc);i++)); do nice -n 19 yes >/dev/null & load+=("$!"); done
        cleanup_load() { kill "${load[@]}" 2>/dev/null || true; wait || true; }
        trap cleanup_load EXIT
        LINUXSHUN_APP_TEST=stress timeout 360 "$1" --profile "$WORK/profile" --background
        exit
    fi
    LINUXSHUN_APP_TEST="$3" timeout 55 "$1" --profile "$WORK/profile" "${args[@]}"
    if [[ $3 == review ]]; then
        touch "$WORK/closed"
        for i in $(seq 50); do [[ ! -f "$WORK/survived" ]] || break; sleep .04; done
        [[ -f $WORK/survived ]]
    fi
    if [[ $3 == desktop ]]; then
        LINUXSHUN_APP_TEST=restart timeout 25 "$1" --profile "$WORK/profile" --background &
        pid=$!
        for i in $(seq 180); do [[ ! -f $WORK/ready ]] || break; sleep 0.05; done
        [[ -f $WORK/ready ]]
        timeout 7 "$1" --profile "$WORK/profile"
        for i in $(seq 180); do [[ ! -f $WORK/awake ]] || break; sleep 0.05; done
        [[ -f $WORK/awake ]]
        timeout 7 "$1" --profile "$WORK/profile" --quit
        wait "$pid"
        mv "$WORK/profile/clipboard" "$WORK/intact"
        sed -i "/^\\[Clipboard\\]$/,/^\\[/s/^Enabled=true$/Enabled=false/" "$WORK/profile/linuxshun/linuxshun.ini"
        LINUXSHUN_APP_TEST=disabled timeout 15 "$1" --profile "$WORK/profile"
        [[ ! -e $WORK/profile/clipboard/clipboard.db ]]
        mkdir -p "$WORK/profile/clipboard/clipboard.db"
        sed -i "/^\\[Clipboard\\]$/,/^\\[/s/^Enabled=false$/Enabled=true/" "$WORK/profile/linuxshun/linuxshun.ini"
        LINUXSHUN_APP_TEST=degraded timeout 15 "$1" --profile "$WORK/profile"
    fi
' run "$bin" "${3:-1}" "${4:-desktop}" "$port/app" "${LANG:-C.UTF-8}" >"$work/runtime.log" 2>&1 || status=$?
cat "$work/runtime.log"
if [[ ${4:-} =~ ^(pages|preview2|host2)$ ]]; then
    if [[ $4 == pages ]]; then screens="$port/../../build/host3-screens"
    else screens=$(dirname "$bin")/../screens-host2; fi
    mkdir -p "$screens"
    for f in "$work"/*.png; do [[ ! -f $f ]] || cp "$f" "$screens/"; done
fi
if [[ ${4:-desktop} == fallback ]]; then grep -q "OpenGL context unavailable" "$work/runtime.log" || exit 1; fi
((status == 0)) || exit "$status"
if grep -Eq 'qrc:.*(\.qml:|QML )|QQml.*failed' "$work/runtime.log"; then exit 1; fi
