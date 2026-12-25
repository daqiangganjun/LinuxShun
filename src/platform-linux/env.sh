#!/usr/bin/env bash
# 在子 shell 里 source，工具链、缓存和预览配置均限定到本工作树。
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)
out=$root/build/native-port
deps=$root/build/deps
prefix=$deps/tools/usr
arch=x86_64-linux-gnu
profile=$out/profile
export XDG_DATA_DIRS=/usr/share
export TMPDIR=$out/tmp HOME=$profile XDG_CONFIG_HOME=$profile/config XDG_DATA_HOME=$profile/data
export XDG_CACHE_HOME=$profile/cache XDG_RUNTIME_DIR=$profile/run XDG_STATE_HOME=$profile/state
mkdir -p "$TMPDIR" "$profile/linuxshun" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
export APPDATA=$profile LOCALAPPDATA=$profile QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
export QT_FONT_DPI=96 QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic
unset DISPLAY WAYLAND_DISPLAY SESSION_MANAGER DBUS_SESSION_BUS_ADDRESS
[[ -f $deps/tools/.ubuntu-amd64-qt6102-v1 ]] || { echo "Run bootstrap.sh first" >&2; return 1; }
export PATH=$prefix/bin:$PATH LD_LIBRARY_PATH=$prefix/lib/$arch
export CMAKE_PREFIX_PATH=$prefix CC=$arch-gcc-15 CXX=$arch-g++-15
