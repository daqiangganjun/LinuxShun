#!/usr/bin/env bash
set -euo pipefail
bin=$1
mode=$2
[[ $LINUXSHUN_NESTED == 1 && $WAYLAND_DISPLAY == wayland-nested && $XDG_RUNTIME_DIR == "$WORK/run" &&
    $HOME == "$WORK/home" && $DBUS_SESSION_BUS_ADDRESS == unix:path="$WORK"/run/* ]] || exit 2
wait_marker() {
    for _ in $(seq 240); do [[ ! -e $WORK/$1 ]] || return 0; sleep .05; done
    echo "Missing test marker $1" >&2
    return 1
}
case $mode in
    service)
        sed "s@/run/bus@/run/service-bus@g;/<standard_session_servicedirs/d" "$WORK/dbus.conf" >"$WORK/service.conf"
        dbus-run-session --config-file="$WORK/service.conf" -- bash "$0" "$bin" daemon
        ;;
    daemon)
        # 热键服务在 KWin 进程中。用私有总线上的第二个虚拟 KWin，只重启动作服务端。
        start_accelerator() {
            kwin_wayland --virtual --socket service-keys --no-lockscreen >>"$WORK/service.log" 2>&1 &
            svc=$!
            for _ in $(seq 120); do
                if busctl --user status org.kde.kglobalaccel 2>/dev/null | grep -q "^PID=$svc$"; then return; fi
                sleep .05
            done
            echo "No private shortcut daemon" >&2
            exit 3
        }
        stop_accelerator() {
            kill "$svc" 2>/dev/null || true
            wait "$svc" || true
        }
        start_accelerator
        trap stop_accelerator EXIT
        LINUXSHUN_APP_TEST=service timeout 28 "$bin" --profile "$WORK/profile" --background &
        pid=$!
        wait_marker bound
        stop_accelerator
        sleep .35
        start_accelerator
        touch "$WORK/daemon-ready"
        wait "$pid"
        ;;
    crash)
        LINUXSHUN_APP_TEST=crash "$bin" --profile "$WORK/profile" --background &
        pid=$!
        wait_marker bound
        [[ $(readlink "/proc/$pid/exe") == "$bin" ]]
        grep -Fzxq "$WORK/profile" "/proc/$pid/cmdline"
        kill -KILL "$pid"
        wait "$pid" || [[ $? == 137 ]]
        sed -i 's/^Hotkey=Ctrl+Alt+F9$/Hotkey=/' "$WORK/profile/linuxshun/linuxshun.ini"
        LINUXSHUN_APP_TEST=afterkill timeout 22 "$bin" --profile "$WORK/profile" --background
        ;;
    conflict)
        mkdir -p "$WORK/legacy/linuxshun"
        cp "$WORK/profile/linuxshun/linuxshun.ini" "$WORK/legacy/linuxshun/linuxshun.ini"
        LINUXSHUN_APP_TEST=legacy timeout 35 "$bin" --profile "$WORK/legacy" --background &
        pid=$!
        wait_marker legacy-ready
        LINUXSHUN_APP_TEST=conflict timeout 25 "$bin" --profile "$WORK/profile" --background
        wait "$pid"
        ;;
esac
