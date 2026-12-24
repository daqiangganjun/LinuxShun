#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/env.sh"
cd "$root"
bash src/platform-linux/bootstrap.sh 2>&1 | tee "$out/toolchain.log"
cmake -S src/platform-linux -B "$out" -G Ninja 2>&1 | tee "$out/config.log"
cmake --build "$out" --parallel "${JOBS:-5}" --target wscore 2>&1 | tee "$out/core.log"
cmake --build "$out" --parallel "${JOBS:-5}" 2>&1 | tee "$out/app.log"
ldd -r "$out/bin/WinShun" > "$out/ldd.log" 2>&1
if grep -E 'not found|undefined symbol' "$out/ldd.log"; then
    exit 1
fi
ctest --test-dir "$out" -V 2>&1 | tee "$out/ctest.log"
