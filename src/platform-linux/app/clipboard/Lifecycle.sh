#!/usr/bin/env bash
# 只在独立总线上重启第二个虚拟 KWin，主会话仍负责显示。
set -euo pipefail
[[ $LINUXSHUN_NESTED == 1 && $WAYLAND_DISPLAY == wayland-nested && $XDG_RUNTIME_DIR == "$WORK/run" &&
   $HOME == "$WORK/home" && $DBUS_SESSION_BUS_ADDRESS == unix:path="$WORK"/run/bus* ]] || exit 2
bin=$1
helper=$2
if [[ $3 == service ]]; then
    sed "s@/run/bus@/run/bus-keys@g;/<standard_session_servicedirs/d" "$WORK/dbus.conf" >"$WORK/keys.conf"
    exec dbus-run-session --config-file="$WORK/keys.conf" -- bash "$0" "$bin" "$helper" keys
fi
wait_flag() {
    for _ in $(seq 150); do [[ ! -e $WORK/$1 ]] || return 0; sleep .05; done
    echo "Missing marker $1" >&2
    return 1
}
start_keys() {
    kwin_wayland --virtual --socket private-keys --no-lockscreen >>"$WORK/keys.log" 2>&1 &
    svc=$!
    for _ in $(seq 120); do
        if busctl --user status org.kde.kglobalaccel 2>/dev/null | grep -q "^PID=$svc$"; then return; fi
        sleep .05
    done
    echo "Cannot start private key service" >&2
    exit 3
}
stop_keys() {
    if [[ -n $svc ]]; then
        kill "$svc" 2>/dev/null || true
        wait "$svc" || true
        svc=
    fi
}
svc=
mode=quit
if [[ $3 == keys ]]; then start_keys; mode=service; fi
"$helper" >"$WORK/peer.log" 2>&1 &
peer=$!
trap 'kill "$peer" 2>/dev/null || true; if [[ -n ${runner:-} ]]; then kill "$runner" 2>/dev/null || true; fi; stop_keys' EXIT
wait_flag ready
timeout_cmd=(timeout 25)
if [[ $3 == term ]]; then timeout_cmd=(); fi
LINUXSHUN_APP_TEST="clipboard-$mode" "${timeout_cmd[@]}" "$bin" --profile "$WORK/profile" --background &
runner=$!
wait_flag bound
if [[ $3 == keys ]]; then
    stop_keys
    if "$bin" --profile "$WORK/profile" --quit; then echo "Quit succeeded without restoring the binding" >&2; exit 4; fi
    [[ -f $WORK/profile/meta-v.json ]]
    start_keys
    touch "$WORK/restart"
    wait_flag rebound
fi
if [[ $3 == term ]]; then
    kill -TERM "$runner"
    wait "$runner"
    runner=
else
    "$bin" --profile "$WORK/profile" --quit
fi
[[ ! -e $WORK/profile/meta-v.json ]]
busctl --user call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel shortcutKeys as 4 plasmashell show-on-mouse-pos Plasma Clipboard | grep -q 268435542
if [[ $3 != term ]]; then wait "$runner"; runner=; fi
