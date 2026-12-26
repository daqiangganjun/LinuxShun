#!/usr/bin/env bash
# 在嵌套合成器（NESTED_COMPOSITOR，默认 kwin）里跑一个契约测试。CONTRACT_MEDIA=1 时另起 PipeWire。
# Usage: contract-test.sh <test-binary> <platform-linux-dir>
set -euo pipefail
test=$1
port=$2
base=$(realpath "$port/../../build")
work=$(mktemp -d "$base/contract.XXXXXX")
source "$port/test-session.sh"
own_test_session "$work"
# 按可执行文件给测试授权受限接口。
apps="$work/home/.local/share/applications"
mkdir -p "$apps" "$work/home/.config/menus"
[[ ! -f /etc/xdg/menus/plasma-applications.menu ]] ||
    cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=Contract test' 'NoDisplay=true' "Exec=\"$test\"" \
    'X-KDE-Wayland-Interfaces=org_kde_plasma_window_management,zkde_screencast_unstable_v1,org_kde_kwin_fake_input' \
    'X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2' >"$apps/org.linuxshun.contract.desktop"
status=0
if [[ ${CONTRACT_MEDIA:-} == 1 ]]; then
    NESTED_RESTART=1 "$port/nested-session.sh" "$work" bash -euc '
        export PIPEWIRE_RUNTIME_DIR="$XDG_RUNTIME_DIR"
        pipewire >"$WORK/pipewire.log" 2>&1 & pw=$!
        for _ in {1..100}; do [[ -S "$XDG_RUNTIME_DIR/pipewire-0" ]] && break; sleep .05; done
        wireplumber >"$WORK/wireplumber.log" 2>&1 & wp=$!
        trap "kill $wp $pw 2>/dev/null || true; wait $wp $pw 2>/dev/null || true" EXIT
        # 合成器在 PipeWire 就绪后重启，投放接口才连得上。
        kill -USR1 "$NESTED_CONTROLLER"
        for _ in {1..100}; do [[ ! -e $WORK/compositor-ready ]] || break; sleep .05; done
        sleep .3
        "$0"' "$test" || status=$?
else
    "$port/nested-session.sh" "$work" "$test" || status=$?
fi
((status == 0)) || cat "$work/session.log" >&2
exit "$status"
