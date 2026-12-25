#!/usr/bin/env bash
set -euo pipefail
[[ $LINUXSHUN_NESTED == 1 && $WAYLAND_DISPLAY == wayland-nested && $HOME == "$WORK/home" && $XDG_RUNTIME_DIR == "$WORK/run" &&
   $DBUS_SESSION_BUS_ADDRESS == unix:path="$WORK"/run/bus* ]] || exit 2
repo=$1
mode=$2
prefix=$WORK/prefix
export LINUXSHUN_NO_LAN=1 PULSE_SERVER="unix:$WORK/run/no-pulse" PIPEWIRE_REMOTE=disabled
export https_proxy=http://127.0.0.1:1 http_proxy=http://127.0.0.1:1 NO_PROXY=localhost,127.0.0.1
export XDG_CACHE_HOME="$WORK/home/.cache" PIPEWIRE_RUNTIME_DIR="$WORK/run"
export LINUXSHUN_APP_TEST="$mode" INPUT_TOOL="$WORK/tools/nested_input"
umask 077
if [[ $LANG == C* ]]; then
    sed -i 's/^Language=zh$/Language=en/' "$WORK/profile/linuxshun/linuxshun.ini"
fi
pids=()
finish() {
    for pid in "${pids[@]}"; do kill "$pid" 2>/dev/null || true; done
    for pid in "${pids[@]}"; do wait "$pid" 2>/dev/null || true; done
}
trap finish EXIT
wait_file() {
    for _ in {1..140}; do [[ -e $1 ]] && return; sleep .025; done
    echo "Fixture not ready: $1" >&2
    exit 3
}
mkdir -p "$HOME/config" "$HOME/bin" "$HOME/.config/google-chrome/Profile 1" "$WORK/profile/plugins"
ln -s "$XDG_RUNTIME_DIR/bus" "$HOME/bus"
export DBUS_SYSTEM_BUS_ADDRESS="unix:path=$HOME/bus"
for name in pactl kscreen-doctor plasma-apply-colorscheme; do
    ln -s "$repo/tests/linux-plugins/fake-command.py" "$HOME/bin/$name"
done
export PATH="$HOME/bin:$WORK/tools:/usr/bin:/bin"
if [[ $mode == installed-pack-network || $mode == installed-pack-secrets ]]; then
    # secrets 一组先锁着，由测试在设置页点解锁。
    if [[ $mode == installed-pack-secrets ]]; then export SECRETS_LOCKED=1; fi
    /usr/bin/python3 -B "$repo/tests/linux-host/Secrets.py" >"$WORK/secrets.log" 2>&1 &
    pids+=("$!")
    wait_file "$WORK/secrets-ready"
fi
if [[ $mode == installed-pack-switches ]]; then
    /usr/bin/python3 -B "$repo/tests/linux-plugins/mock.py" >"$WORK/services.log" 2>&1 &
    pids+=("$!")
    wait_file "$HOME/ready"
fi
if [[ $mode == installed-pack-media ]]; then
    unset PIPEWIRE_REMOTE
    mkdir -p "$HOME/.config/wireplumber/wireplumber.conf.d" "$HOME/.config/pipewire/pipewire.conf.d"
    sed -n '/^wireplumber.profiles =/,/^CONFIG$/{ /^CONFIG$/!p; }' "$repo/src/platform-linux/capture/media-session.sh" >"$HOME/.config/wireplumber/wireplumber.conf.d/virtual.conf"
    sed -n '/^context.objects =/,/^CONFIG$/{ /^CONFIG$/!p; }' "$repo/src/platform-linux/capture/media-session.sh" >"$HOME/.config/pipewire/pipewire.conf.d/virtual.conf"
    pipewire >"$WORK/pipe.log" 2>&1 &
    pids+=("$!")
    wait_file "$XDG_RUNTIME_DIR/pipewire-0"
    wireplumber >"$WORK/wp.log" 2>&1 &
    pids+=("$!")
    for _ in {1..60}; do wpctl status -n >"$WORK/status" 2>/dev/null && grep -q TestMic "$WORK/status" && break; sleep .06; done
    id=$(sed -nE 's/.* ([0-9]+)\. TestMic .*/\1/p' "$WORK/status"|head -1)
    test -n "$id"
    for _ in {1..45}; do
        if wpctl set-default "$id" 2>>"$WORK/default.log"; then touch "$WORK/virtual-ready"; break; fi
        sleep .05
    done
    test -f "$WORK/virtual-ready"
fi
python3 -B "$repo/tests/linux-host/Service.py" >"$WORK/http.log" 2>&1 &
pids+=("$!")
wait_file "$WORK/port"
export LINUXSHUN_TEST_SERVICE="http://127.0.0.1:$(cat "$WORK/port")"
export NO_AT_BRIDGE=1
printf '{"roots":{"other":{"children":[{"type":"url","name":"Orbit bookmark","url":"https://example.invalid/bookmark"}]}}}' >"$HOME/.config/google-chrome/Profile 1/Bookmarks"
cp "$repo/src/modelview-plugin/tests/data/cube.fbx" "$WORK/owned/cube.fbx"
printf 'LinuxShun sample document. Orbit research notes for text lookup.\n' >"$WORK/owned/notes.txt"
cp /usr/bin/perl "$WORK/tools/OwnedTarget"
"$WORK/tools/OwnedTarget" -e 'sleep 60' &
target=$!
pids+=("$target")
export TEST_CHILD=$target
for manifest in "$prefix"/share/linuxshun/plugins/*/plugin.json; do
    plugin=$(basename "$(dirname "$manifest")")
    printf '\n[Plugin.%s]\nEnabled=false\n' "$plugin" >>"$WORK/profile/linuxshun/linuxshun.ini"
done
if [[ $mode == installed-pack-translate ]]; then
    folder=$WORK/profile/plugins/linuxshun.translate.data
    mkdir -p "$folder"
    for f in "$repo"/build/host3/dict/db/*.sqlite; do
        [[ ! -e "$f" ]] || cp --reflink=auto "$f" "$folder/"
    done
fi
cat >"$WORK/tools/kate" <<'KATE'
#!/bin/bash
printf '%s\n' "$@" > "$WORK/kate.received"
KATE
chmod 700 "$WORK/tools/kate"
"$WORK/tools/clipboard_fixture" >"$WORK/fixture.log" 2>&1 &
pids+=("$!")
wait_file "$WORK/ready"
"$prefix/bin/linuxshun" --profile "$WORK/profile" --background
python3 -B - "$prefix" <<'PY'
import os,sys,time
from pathlib import Path
prefix=sys.argv[1]+"/lib/linuxshun/plugins/"
for _ in range(20):
    left=[]
    for exe in Path('/proc').glob('[0-9]*/exe'):
        try:
            if os.readlink(exe).startswith(prefix):
                left.append(exe.parent.name)
        except OSError:
            pass
    if not left:
        break
    time.sleep(.05)
if left:
    sys.exit(f"Installed plugin still running: {left}")
PY
