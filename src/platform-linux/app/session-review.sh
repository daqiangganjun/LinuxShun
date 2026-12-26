#!/usr/bin/env bash
set -euo pipefail
bin=$1
port=$2
mode=${3:-session}
work=$(mktemp -d "$(realpath "$port/../../build")/session.XXXXXX")
source "$port/test-session.sh"
own_test_session "$work"
echo "Private session $work"
prefix=$(dirname "$(dirname "$bin")")
mkdir -p "$work/home/.local/share/applications" "$work/home/.config/menus" "$work/home/test"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
input="${4:-$prefix/app/nested_input}"
printf '[Desktop Entry]\nType=Application\nName=Private input\nExec=%s\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n' "$input" >"$work/home/.local/share/applications/nested_input.desktop"
status=0
NESTED_RESTART=1 NESTED_DATA_DIRS="$prefix/share:/usr/share" NESTED_KWIN_ARGS="--width 1360 --height 900" "$port/nested-session.sh" "$work" bash -euc '
    export LINUXSHUN_UPDATE_FEED=http://127.0.0.1:1/latest QT_QPA_PLATFORMTHEME=generic LP_NUM_THREADS=2
    cd "$WORK"
    bin=$1
    tool=$2
    data=$XDG_DATA_HOME/linuxshun
    "$bin" --background >app.log 2>&1 &
    main=$!
    for i in $(seq 220); do [[ ! -s "$data/plugins.log" ]] || break; sleep .03; done
    if compgen -G "$XDG_CONFIG_HOME/autostart/*.desktop" >/dev/null; then echo "Review 12 PASS"; else echo "Review 12 FAIL"; fi
    sleep 2
    "$tool" move
    sleep .3
    "$tool" snapshot && mv desktop.png start.png
    "$tool" esc
    sleep .25
    if timeout 6 "$bin" --capture && grep -Fq "bin/linuxshun\" --capture" "$3/share/applications/org.linuxshun.Screenshot.desktop"; then
        for i in $(seq 140); do grep -Fq "Capture latency" "$data/plugins.log" && break; sleep .05; done
    fi
    if grep -Fq "Capture latency" "$data/plugins.log"; then echo "Review 16 PASS"; "$tool" esc; else echo "Review 16 FAIL"; fi
    if [[ $4 == restart ]]; then
        [[ "$NESTED_CONTROLLER" == "$PPID" && "$XDG_RUNTIME_DIR" == "$WORK/run" ]]
        kill -USR1 "$NESTED_CONTROLLER"
        for i in $(seq 230); do [[ ! -e compositor-ready ]] || break; sleep .05; done
        [[ -e compositor-ready ]]
        for i in $(seq 180); do [[ $(grep -c "Session watcher connected" app.log) -ge 2 ]] && break; sleep .05; done
        sleep 2
        "$tool" move
        sleep .4
        "$tool" snapshot && mv desktop.png after.png
        dbus-send --session --type=signal /org/freedesktop/login1 org.freedesktop.login1.Manager.PrepareForShutdown boolean:true
        old=0
        wait "$main" || old=$?
        echo "Previous Wayland client exited with status $old"
        grep -Fq "Restoring application" app.log
        [[ $(grep -c "KWin idle monitor ready" app.log) -ge 2 ]]
        for i in $(seq 140); do [[ ! -e "$data/instance.lock" ]] && break; sleep .05; done
        [[ ! -e "$data/instance.lock" ]]
    else
        [[ $(readlink "/proc/$main/exe") == "$bin" ]]
        kill -TERM "$main"
        if wait "$main" && [[ -s "$data/index/index.bin" ]]; then echo "Review 15 PASS"; else echo "Review 15 FAIL"; fi
        shared="$data/plugins/linuxshun.capture.data"
        [[ -f "$shared/capture.ini" && ! -e "$shared/.capture.lock" ]]
        timeout 6 "$bin" --capture >"$WORK/standalone.log" 2>&1
        for i in $(seq 100); do grep -Fq "Capture latency" "$WORK/standalone.log" && break; sleep .05; done
        [[ -e "$shared/.capture.lock" ]]
        grep -Fq "Capture latency" "$WORK/standalone.log"
        "$tool" esc
        for i in $(seq 120); do [[ ! -e "$shared/.capture.lock" ]] && break; sleep .05; done
        [[ ! -e "$shared/.capture.lock" ]] && echo "Shared standalone profile PASS"
    fi
' test "$bin" "$input" "$prefix" "$mode" >"$work/check.log" 2>&1 || status=$?
cat "$work/check.log"
tail -6 "$work/app.log"
((status == 0)) || exit "$status"
! grep -F " FAIL" "$work/check.log" || exit 1
if [[ $mode == restart ]]; then
    python3 -c 'from PIL import Image
import sys
for path in sys.argv[1:]:
    if sum(Image.open(path).convert("L").histogram()[100:]) < 20000:
        raise SystemExit("Launcher did not return after compositor restart")' "$work/start.png" "$work/after.png"
fi
