#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
root=$(cd "$here/../../.." && pwd -P)
cd "$root"
export TMPDIR="$root/build/pkg/tmp" HOME="$root/build/pkg/home"
export XDG_CACHE_HOME="$root/build/pkg/cache" PATH=/usr/bin:/bin
unset DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS LD_LIBRARY_PATH LD_PRELOAD
mkdir -p "$TMPDIR" "$HOME" "$XDG_CACHE_HOME" dist
[[ $(dpkg --print-architecture) == amd64 ]] || { echo 'Expected Ubuntu amd64' >&2; exit 1; }
dest=$root/dist
if [[ ${LINUXSHUN_TEST_SIGN:-0} == 1 ]]; then dest=$dest/test-signed; fi
if [[ ${LINUXSHUN_RELEASE_LOCKED:-} != 1 ]]; then
    exec 9>"$root/build/pkg/release.lock"
    flock 9
fi
[[ ! -L $root/dist && ! -L $dest ]] || exit 1
for name in SHA256SUMS SHA256SUMS.sig SHA256SUMS.sig.part RELEASE.md release.pem; do
    [[ ! -e $dest/$name && ! -L $dest/$name ]] || mv -T -- "$dest/$name" "$root/build/pkg/previous-$name"
done
jobs=${JOBS:-3}
[[ $jobs =~ ^[123]$ ]] || { echo 'JOBS must be 1, 2 or 3' >&2; exit 1; }
key=${LINUXSHUN_PUBLIC_KEY:-}
if [[ $key ]]; then key=$(realpath -e "$key"); fi
bash "$here/../bootstrap.sh"
bash "$here/../app/dependencies.sh"
(
    source "$here/../env.sh"
    if [[ -n ${LINUXSHUN_CCACHE_ENV:-} ]]; then source "$LINUXSHUN_CCACHE_ENV"; fi
    out=$root/build/cc
    export LINUXSHUN_PACKAGE=1
    cmake -S "$here/.." -B "$out" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON \
        -DLINUXSHUN_REVISION="${LINUXSHUN_REVISION:-2}" -DLINUXSHUN_PUBLIC_KEY="$key"
    cmake --build "$out" -j "$jobs" --target linuxshun_runtime
)
source "$here/tools.sh"
python3 -B "$here/deb.py" "$root/build/cc" "$dest"
