#!/usr/bin/env bash
set -euo pipefail
build=$(realpath "$1")
fixtures=$(dirname "$(realpath "$0")")
work=$(mktemp -d "$(dirname "$build")/ps.XXXXXX")
source "$(dirname "$(realpath "$0")")/../../src/platform-linux/test-session.sh"
own_test_session "$work"
export HOME=$work XDG_RUNTIME_DIR=$work XDG_DATA_HOME=$work/data XDG_CONFIG_HOME=$work/config TMPDIR=$work
unset DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS
mkdir -p "$work/config" "$work/bin"
sed "s@unix:tmpdir=/tmp@unix:path=$work/bus@;/<standard_session_servicedirs/d" /usr/share/dbus-1/session.conf > "$work/dbus.conf"
for command in pactl plasma-apply-colorscheme; do
    ln -s "$fixtures/fake-command.py" "$work/bin/$command"
done
export PATH="$work/bin:/usr/bin:/bin" PULSE_SERVER="unix:$work/no-pulse" PIPEWIRE_REMOTE=disabled
exec dbus-run-session --config-file="$work/dbus.conf" -- bash -euc '
    export DBUS_SYSTEM_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS"
    [[ "$DBUS_SESSION_BUS_ADDRESS" == "unix:path=$HOME/bus"* ]]
    /usr/bin/python3 -B "$1/mock.py" &
    mock=$!
    trap "kill $mock 2>/dev/null || true; wait $mock 2>/dev/null || true" EXIT
    for i in {1..100}; do [[ -f "$HOME/ready" ]] && break; sleep .02; done
    [[ -f "$HOME/ready" ]]
    if [[ $3 == switches ]]; then
        /usr/bin/python3 -B "$1/protocol.py" "$2" switches
    else
        "$3"
    fi
' nested "$fixtures" "$build" "$2"
