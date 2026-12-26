#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../../.." && pwd -P)
cd "$root"
out=$1
test=$2
work=$(mktemp -d "$root/build/m.XXXXXX")
source "$root/src/platform-linux/test-session.sh"
own_test_session "$work"
apps="$work/home/.local/share/applications"
mkdir -p "$apps" "$work/home/.config/wireplumber/wireplumber.conf.d" "$work/home/.config/pipewire/pipewire.conf.d" "$out/capture/screens"
mkdir -p "$work/home/.config/menus"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
# 虚拟会话使用私有测试门户。禁止自动激活桌面门户和文档挂载。
services="$work/home/.local/share/dbus-1/services"
mkdir -p "$services"
printf '[D-BUS Service]\nName=org.freedesktop.portal.Desktop\nExec=/usr/bin/false\n' >"$services/org.freedesktop.portal.Desktop.service"
entry=org.linuxshun.capture.desktop
cp "$out/share/applications/$entry" "$apps"
sed '/^X-KDE-Wayland-Interfaces=/s/$/,org_kde_kwin_fake_input/;s@/LinuxShunCapture"@/capture_flow"@' "$out/share/applications/$entry" > "$apps/org.linuxshun.capture.flow.desktop"
cat >"$work/home/.config/wireplumber/wireplumber.conf.d/capture.conf" <<'CONFIG'
wireplumber.profiles = {
  main = {
    hardware.audio = disabled
    hardware.bluetooth = disabled
    hardware.video-capture = disabled
  }
}
CONFIG
cat >"$work/home/.config/pipewire/pipewire.conf.d/capture.conf" <<'CONFIG'
context.objects = [
    { factory = adapter args = {
        factory.name = support.null-audio-sink
        node.name = VirtualSpeakers
        media.class = Audio/Sink
        audio.position = [ FL FR ]
    } }
]
context.modules = [
    { name = libpipewire-module-loopback args = {
        audio.position = [ FL FR ]
        capture.props = { node.name = TestMicFeed media.class = Audio/Sink }
        playback.props = { node.name = TestMic media.class = Audio/Source }
    } }
]
CONFIG
echo "Isolated media test in $work"
export NESTED_RESTART=1
export NESTED_KWIN_ARGS="--width 1920 --height 1080"
[[ $test != realPixels && $test != scrollStream ]] || export NESTED_KWIN_ARGS="--output-count 2 --width 3840 --height 2160"
bash src/platform-linux/nested-session.sh "$work" bash -euc '
    umask 077
    export LANG="$3" QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic
    export MEDIA_FLOW=1 CAPTURE_TEST="$2" PIPEWIRE_RUNTIME_DIR="$XDG_RUNTIME_DIR"
    pipewire >"$WORK/pipewire.log" 2>&1 &
    pw=$!
    trap "kill $pw 2>/dev/null || true; wait $pw 2>/dev/null || true" EXIT
    for _ in {1..50}; do
        [[ -S "$XDG_RUNTIME_DIR/pipewire-0" ]] && pw-cli info 0 >"$WORK/core" 2>&1 && break
        sleep .05
    done
    test -s "$WORK/core"
    wireplumber >"$WORK/wireplumber.log" 2>&1 &
    wp=$!
    finish() {
        kill "$wp" "$pw" 2>/dev/null || true
        wait "$wp" "$pw" 2>/dev/null || true
    }
    trap finish EXIT
    for _ in {1..50}; do
        wpctl status -n > "$WORK/status" 2>/dev/null && grep -q VirtualSpeakers "$WORK/status" && break
        sleep .1
    done
    grep -q VirtualSpeakers "$WORK/status"
    id=$(sed -nE "s/.* ([0-9]+)\\. VirtualSpeakers.*/\\1/p" "$WORK/status" | head -1)
    for _ in {1..35}; do
        wpctl set-default "$id" 2>>"$WORK/wpctl.log" && break
        sleep .1
    done
    for _ in {1..45}; do
        wpctl status -n > "$WORK/status" 2>>"$WORK/wpctl.log"
        grep -qE "[*].*VirtualSpeakers" "$WORK/status" && break
        sleep .1
    done
    grep -qE "[*].*VirtualSpeakers" "$WORK/status"
    sourceId=$(sed -nE "s/.* ([0-9]+)\\. TestMic .*/\\1/p" "$WORK/status" | head -1)
    wpctl set-default "$sourceId" 2>>"$WORK/wpctl.log"
    kill -USR1 "$NESTED_CONTROLLER"
    for _ in {1..100}; do [[ ! -e $WORK/compositor-ready ]] || break; sleep .05; done
    sleep .5
    if [[ "$2" == realPixels || "$2" == scrollStream ]]; then
        kscreen-doctor output.Virtual-1.addCustomMode.1920.1200.60000.full >/dev/null
        sleep .3
        kscreen-doctor output.Virtual-1.mode.1920x1200@60 >/dev/null
        kscreen-doctor output.Virtual-0.scale.1.75 output.Virtual-1.scale.1.25 output.Virtual-0.position.0,0 output.Virtual-1.position.2195,130 >/dev/null
        sleep .5
    fi
    if [[ "$2" == protocol ]]; then python3 src/platform-linux/data-plugins/protocol.py "$1"; exit; fi
    if [[ "$2" == data ]]; then exec_test="$1/capture/tst_micfeedback"; "$exec_test"; exit; fi
    status=0
    "$1/bin/capture_flow" "$1/capture/screens" || status=$?
    exit "$status"
' media "$out" "$test" "${LANG:-C.UTF-8}"
