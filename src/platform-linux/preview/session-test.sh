#!/usr/bin/env bash
set -euo pipefail
bin=$1
root=$2
work=$(mktemp -d "$root/session-check.XXXXXXXX")
source "$(dirname "$0")/../test-session.sh"
own_test_session "$work"
export HOME=$work TMPDIR=$work XDG_RUNTIME_DIR=$work QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
unset DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS
mkdir "$work/owned" "$work/owned/linuxshun" "$work/owned/history" "$work/owned/history/dragged"
echo sentinel > "$work/owned/history/dragged/keep"
echo sentinel > "$work/owned/linuxshun/linuxshun.ini"
touch "$work/owned/.preview"
ln -s owned "$work/link"
reject() {
    if HOME="$1" "$bin" "--preview-$2" "$work" --profile "$1" >"$work/rejection.log" 2>&1; then
        echo "Reused profile was accepted" >&2
        exit 1
    fi
    grep -q 'Refusing preview profile' "$work/rejection.log"
    grep -qx sentinel "$work/owned/linuxshun/linuxshun.ini"
    grep -qx sentinel "$work/owned/history/dragged/keep"
}
reject "$work/owned" settings
reject "$work/owned" clipboard
reject "$work/link" search
reject "$work/link/new" clipboard
[[ ! -e $work/owned/new ]]
HOME="$work/fresh" "$bin" --preview-search "$work" --profile "$work/fresh"
reject "$work/fresh" search
