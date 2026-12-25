#!/usr/bin/env bash
set -euo pipefail
jobs=${JOBS:-2}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo "JOBS must be a positive integer" >&2; exit 2; }
export PATH=/usr/bin:/bin
unset LD_LIBRARY_PATH LD_PRELOAD DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS
root=$(cd "$(dirname "$0")/../.." && pwd -P)
out=$root/build/native-port
mkdir -p "$out/tmp"
export TMPDIR=$out/tmp
bash "$root/src/platform-linux/bootstrap.sh" 2>&1 | tee "$out/toolchain.log"
bash "$root/src/platform-linux/app/dependencies.sh"
source "$root/src/platform-linux/env.sh"
cd "$root"
{ "$CXX" --version; cmake --version; ninja --version; "$prefix/lib/qt6/libexec/moc" -v; } 2>&1 | tee -a "$out/toolchain.log"
cmake -S src/platform-linux -B "$out" -G Ninja -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Release}" 2>&1 | tee "$out/config.log"
cmake --build "$out" --parallel "$jobs" 2>&1 | tee "$out/app.log"
ldd -r "$out/bin/linuxshun" > "$out/ldd.log" 2>&1
if grep -E 'not found|undefined symbol' "$out/ldd.log"; then
    exit 1
fi
ctest --test-dir "$out" --parallel "${TEST_JOBS:-4}" -V 2>&1 | tee "$out/ctest.log"
