#!/usr/bin/env bash
# 在私有挂载命名空间里准备小容量磁盘、只读磁盘和嵌套挂载，不需要管理员权限。
set -euo pipefail
test=$(realpath "$1")
work=$(mktemp -d "$(cd "$(dirname "$0")/../../../build" && pwd -P)/tr.XXXXXX")
source "$(dirname "$0")/../test-session.sh"
finish() {
    local status=$?
    chmod -R u+rwX "$work"
    finish_test_session "$status" "$work"
}
trap finish EXIT
mkdir -p "$work/disk" "$work/readonly" "$work/holder/mounted" "$work/home/run"
echo outside >"$work/holder/file"
chmod 700 "$work/home/run"
# KIO 的本地套接字要短路径，把命名空间里的用户运行目录换成自己的。
bwrap --die-with-parent --dev-bind / / --size $((16 << 20)) --tmpfs "$work/disk" --ro-bind "$work/readonly" "$work/readonly" \
    --tmpfs "$work/holder/mounted" --chdir "$work" \
    --setenv HOME "$work/home" --bind "$work/home/run" "/run/user/$UID" --setenv XDG_RUNTIME_DIR "/run/user/$UID" --setenv DBUS_SESSION_BUS_ADDRESS "unix:path=$work/no-bus" \
    --setenv TRANSFER_ROOT "$work" --unsetenv WAYLAND_DISPLAY --unsetenv DISPLAY --setenv QT_QPA_PLATFORM offscreen \
    --unsetenv XDG_CONFIG_HOME --unsetenv XDG_DATA_HOME --unsetenv XDG_CACHE_HOME \
    bash -c 'echo precious >holder/mounted/precious; exec "$@"' transfer "$test" "${@:2}"
