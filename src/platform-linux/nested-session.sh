#!/usr/bin/env bash
# 在隔离的嵌套会话里运行命令。
# Usage: nested-session.sh <work-dir> <command> [args...]
# NESTED_COMPOSITOR=kwin（默认）|labwc|sway|none。kwin 之外的合成器需在 PATH 中；none 只给私有总线，Qt 离屏。
# LINUXSHUN_DESKTOP、LINUXSHUN_BACKEND 传进会话。
set -euo pipefail
(($# >= 2)) || { echo "Usage: nested-session.sh <work-dir> <command> [args...]" >&2; exit 2; }
mkdir -p "$1"
work=$(realpath "$1"); shift
mkdir -p -m 700 "$work/run" "$work/tmp"
# 只用本会话主动启动的服务。否则 KWin 建立显示前就会激活系统门户，反复失败并挂载文档目录。
sed "s@unix:tmpdir=/tmp@unix:path=$work/run/bus@;/<standard_session_servicedirs/d" /usr/share/dbus-1/session.conf > "$work/dbus.conf"
mkdir -p "$work/home/.config" "$work/home/.local/share" "$work/home/.cache"
geometry=
compositor=${NESTED_COMPOSITOR:-kwin}
case $compositor in kwin) desktop=KDE ;; labwc|sway|none) desktop=$compositor ;;
    *) echo "Unknown NESTED_COMPOSITOR: $compositor" >&2; exit 2 ;; esac
if [[ $compositor != kwin && $compositor != none ]] && ! command -v "$compositor" >/dev/null; then
    echo "Compositor not found: $compositor" >&2
    exit 1
fi
if [[ $compositor == kwin && -x $work/prefix/bin/linuxshun ]]; then
    geometry=$(cd "$(dirname "$0")/integration/tests" && pwd -P)
fi
exec 3>&2
env -i GEOMETRY="$geometry" SYSTEMD_NSS_DYNAMIC_BYPASS=1 SYSTEMD_BYPASS_USERDB=1 LP_NUM_THREADS=2 TMPDIR="$work/tmp" DBUS_SYSTEM_BUS_ADDRESS="unix:path=$work/run/no-system-bus"  NESTED_KWIN_ARGS="${NESTED_KWIN_ARGS:-}" NESTED_RESTART="${NESTED_RESTART:-0}" LINUXSHUN_CAPTURE_TESTS="${LINUXSHUN_CAPTURE_TESTS:-}" WORK="$work" PATH="$PATH" LANG=C.UTF-8 HOME="$work/home" XDG_RUNTIME_DIR="$work/run" \
    XDG_CONFIG_HOME="$work/home/.config" XDG_DATA_HOME="$work/home/.local/share" \
    XDG_CACHE_HOME="$work/home/.cache" XDG_DATA_DIRS="${NESTED_DATA_DIRS:-/usr/share}" \
    LD_LIBRARY_PATH="${LD_LIBRARY_PATH:-}" XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP="$desktop" NESTED_COMPOSITOR="$compositor" \
    LINUXSHUN_DESKTOP="${LINUXSHUN_DESKTOP:-}" LINUXSHUN_BACKEND="${LINUXSHUN_BACKEND:-}" \
    dbus-run-session --config-file="$work/dbus.conf" -- bash -c '
        export LINUXSHUN_NESTED=1
        if [[ $NESTED_COMPOSITOR == none ]]; then
            export QT_QPA_PLATFORM=offscreen
            "$@" 2>&3
            exit
        fi
        [[ $NESTED_COMPOSITOR != kwin ]] || export KDE_FULL_SESSION=true
        if [[ $NESTED_COMPOSITOR != kwin ]]; then
            # wlroots 合成器自己挑套接字名，测试认固定的名字。
            WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman "$NESTED_COMPOSITOR" >"$WORK/compositor.log" 2>&1 3>&- &
            server=$!
            trap "kill $server 2>/dev/null; wait $server 2>/dev/null" EXIT
            socket=
            for _ in $(seq 100); do
                socket=$(find "$XDG_RUNTIME_DIR" -maxdepth 1 -name "wayland-[0-9]" -type s -print -quit)
                [[ -z $socket ]] || break
                sleep 0.05
            done
            [[ -n $socket ]] || { echo "Nested compositor did not start" >&3; tail -20 "$WORK/compositor.log" >&3; exit 1; }
            ln -s "$socket" "$XDG_RUNTIME_DIR/wayland-nested"
            export WAYLAND_DISPLAY=wayland-nested QT_QPA_PLATFORM=wayland
            "$@" 2>&3
            exit
        fi
        kwin_wayland --virtual --socket wayland-nested --no-lockscreen ${NESTED_KWIN_ARGS:-} >"$WORK/kwin.log" 2>&1 3>&- &
        kwin=$!
        # 退出时再取进程号，重启过的 KWin 才不会留下。
        trap "kill \$kwin 2>/dev/null; wait \$kwin 2>/dev/null" EXIT
        for _ in $(seq 100); do [ -S "$XDG_RUNTIME_DIR/wayland-nested" ] && break; sleep 0.05; done
        [ -S "$XDG_RUNTIME_DIR/wayland-nested" ] || { echo "Nested KWin did not start" >&3; tail -20 "$WORK/kwin.log" >&3; exit 1; }
        export WAYLAND_DISPLAY=wayland-nested QT_QPA_PLATFORM=wayland
        export NESTED_CONTROLLER=$BASHPID
        if [[ -n $GEOMETRY ]]; then
            gdbus wait --session --timeout 3 org.kde.KWin || exit 1
            id=$(busctl --user call org.kde.KWin /Scripting org.kde.kwin.Scripting loadScript ss "$GEOMETRY/geometry.js" linuxshun-geometry) || exit 1
            busctl --user call org.kde.KWin "/Scripting/Script${id#i }" org.kde.kwin.Script run || exit 1
        fi
        restart_virtual_kwin() {
            kill "$kwin" 2>/dev/null || true
            wait "$kwin" || true
            kwin_wayland --virtual --socket wayland-nested --no-lockscreen ${NESTED_KWIN_ARGS:-} >>"$WORK/kwin.log" 2>&1 3>&- &
            kwin=$!
            for _ in $(seq 100); do [ -S "$XDG_RUNTIME_DIR/wayland-nested" ] && break; sleep .05; done
            touch "$WORK/compositor-ready"
        }
        if [[ $NESTED_RESTART == 1 ]]; then
            trap restart_virtual_kwin USR1
            "$@" 2>&3 &
            client=$!
            while true; do wait "$client"; result=$?; [[ $result != 138 ]] && exit "$result"; done
        else
            "$@" 2>&3
        fi' nested "$@" 2>"$work/session.log" && status=0 || status=$?
# 确认门户没有留下 FUSE 挂载。
for _ in $(seq 40); do grep -qF " $work/run/" /proc/self/mountinfo || break; sleep 0.05; done
if grep -F " $work/run/" /proc/self/mountinfo >&2; then
    echo "A mount is still active under $work/run" >&2
    exit 1
fi
if [[ $status == 0 && -n $geometry ]]; then
    python3 -B "$geometry/geometry.py" "$work/kwin.log" audit
fi
exit "$status"
