#!/usr/bin/env bash
# 私有总线加密码保管服务替身，不需要显示服务器。
set -euo pipefail
test=$(realpath "$1")
root=$(cd "$(dirname "$0")/../../.." && pwd -P)
export WORK
WORK=$(mktemp -d "$root/build/sv.XXXXXX")
source "$root/src/platform-linux/test-session.sh"
own_test_session "$WORK"
mkdir -p -m 700 "$WORK/run" "$WORK/home"
sed "s@unix:tmpdir=/tmp@unix:path=$WORK/run/bus@;/<standard_session_servicedirs/d" /usr/share/dbus-1/session.conf >"$WORK/dbus.conf"
unset DISPLAY WAYLAND_DISPLAY QT_QPA_PLATFORM XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME LD_LIBRARY_PATH
export HOME=$WORK/home XDG_RUNTIME_DIR=$WORK/run TMPDIR=$WORK LINUXSHUN_NESTED=1 DATA_SECRETS=1
dbus-run-session --config-file="$WORK/dbus.conf" -- bash -euc '
    /usr/bin/python3 -B "$1/tests/linux-host/Secrets.py" >"$WORK/service.log" 2>&1 &
    service=$!
    trap "kill $service 2>/dev/null || true; wait $service 2>/dev/null || true" EXIT
    for _ in {1..100}; do [[ ! -e $WORK/secrets-ready ]] || break; sleep .03; done
    [[ -e $WORK/secrets-ready ]] || { cat "$WORK/service.log" >&2; exit 1; }
    "$2" "${@:3}"
    ! grep -rlaE "s3cret-|backup-pass" "$HOME" "$WORK"/*Test* 2>/dev/null || { echo "Password found on disk" >&2; exit 1; }
' secrets "$root" "$test" "${@:2}"
