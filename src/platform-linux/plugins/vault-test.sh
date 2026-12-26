#!/usr/bin/env bash
# 用真实的 ksecretd 核对：登录时打开的钱包能静默接通，后台读写绝不弹窗，点了解锁才有窗口。
set -euo pipefail
if [[ ${1:-} != --inside ]]; then
    command -v ksecretd >/dev/null || { echo "ksecretd is not installed"; exit 77; }
    probe=$(realpath "$1") input=$(realpath "$2")
    port=$(cd "$(dirname "$0")/.." && pwd -P)
    work=$(mktemp -d "$(realpath "$port/../../build")/va.XXXXXX")
    echo "Private wallet: $work"
    apps=$work/home/.local/share/applications
    mkdir -p "$apps" "$work/tools" "$work/home/.config/menus"
    cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
    cp "$probe" "$work/tools/vault"
    cp "$input" "$work/tools/nested_input"
    cp "$0" "$work/tools/vault-test.sh"
    printf '[Desktop Entry]\nType=Application\nName=Private input tool\nExec=%s/tools/nested_input\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n' "$work" >"$apps/nested_input.desktop"
    if NESTED_KWIN_ARGS="--width 1100 --height 760" bash "$port/nested-session.sh" "$work" bash "$work/tools/vault-test.sh" --inside; then
        source "$port/test-session.sh"
        finish_test_session 0 "$work"
        exit 0
    fi
    exit 1
fi
[[ $LINUXSHUN_NESTED == 1 && $HOME == "$WORK/home" && $DBUS_SESSION_BUS_ADDRESS == unix:path="$WORK"/run/bus* ]]
cd "$WORK"
vault=$WORK/tools/vault
# WAYLAND_DEBUG 逐条记下协议请求，建立普通窗口必经 get_toplevel。
cat >tools/ksecretd <<'SH'
#!/bin/bash
export WAYLAND_DEBUG=client
exec /usr/bin/ksecretd 2>>"$WORK/wallet.log"
SH
chmod +x tools/ksecretd
touch wallet.log
windows() { grep -c 'get_toplevel' wallet.log || true; }
wallet() { busctl --user call org.kde.ksecretd /ksecretd org.kde.KWallet "$@"; }
is() { # is <说明> <期望的结果码|内容> <操作...>
    local before got label=$1 want=$2
    shift 2
    before=$(windows)
    got=$("$vault" "$@")
    [[ $got == "$want" ]] || { echo "$label: expected $want, got $got" >&2; exit 1; }
    sleep .15
    [[ $(windows) == "$before" ]] || { echo "$label: a window appeared" >&2; exit 1; }
    echo "$label: $got, no window"
}
started() {
    for _ in {1..80}; do
        busctl --user status org.freedesktop.secrets >/dev/null 2>&1 && return
        sleep .05
    done
    echo "ksecretd did not start" >&2
    exit 1
}
stop() {
    kill "$(busctl --user status org.kde.ksecretd | sed -n 's/^PID=//p')"
    for _ in {1..60}; do busctl --user status org.freedesktop.secrets >/dev/null 2>&1 || return 0; sleep .05; done
    exit 1
}
# 登录时 PAM 把密码的 PBKDF2 结果交给 ksecretd，随后打开钱包。
login() {
    local name=${1:-kdewallet}
    wallet pamOpen sayi "$name" 56 $(python3 -I - "$HOME/.local/share/kwalletd/$name.salt" <<'PY'
import hashlib, os, sys
from pathlib import Path
salt = Path(sys.argv[1])
if not salt.exists():
    salt.parent.mkdir(parents=True, exist_ok=True)
    salt.write_bytes(os.urandom(56))
print(*hashlib.pbkdf2_hmac('sha512', b'zebra', salt.read_bytes(), 50000, 56))
PY
    ) 0
    # 这个方法没有返回值。
    [[ $(wallet isOpen s "$name") == 'b true' ]] || { echo "Wallet did not open: $name" >&2; exit 1; }
}

is 'No service' 'no-service|' read plugin/demo/key
is 'No service, write' 'no-service|' write plugin/demo/key secret

mkdir services
printf '[D-BUS Service]\nName=org.kde.secretservicecompat\nExec=%s/tools/ksecretd\n' "$WORK" >services/org.kde.secretservicecompat.service
sed -i "s@</busconfig>@<servicedir>$WORK/services</servicedir></busconfig>@" dbus.conf
busctl --user call org.freedesktop.DBus /org/freedesktop/DBus org.freedesktop.DBus ReloadConfig
dbus-update-activation-environment WAYLAND_DISPLAY QT_QPA_PLATFORM
is 'Not running, nothing saved' 'not-found|' read plugin/demo/key
is 'Not running, write' 'locked|' write plugin/demo/key secret
[[ ! -s wallet.log ]] || { echo "Background use started ksecretd" >&2; exit 1; }
tools/ksecretd &
started
is 'Running, no wallet yet' 'no-collection|' read plugin/demo/key

login
is 'Opened at login, plain client' 'locked|' raw plugin/demo/key
is 'Opened at login' 'not-found|' read plugin/demo/key
is 'Save' 'ok|' write plugin/demo/key 'sëcret 1'
is 'Read back' 'ok|sëcret 1' read plugin/demo/key
is 'List' 'ok|plugin/demo/key' keys plugin/

wallet close sb kdewallet true >/dev/null
is 'Locked' 'locked|' read plugin/demo/key
is 'Locked, other key' 'not-found|' read sync/key
is 'Locked, write' 'locked|' write plugin/demo/key other
is 'Locked, list' 'locked|plugin/demo/key' keys plugin/
is 'Locked, list of nothing' 'not-found|' keys backup/

stop
is 'Not running, saved before' 'locked|' read plugin/demo/key
tools/ksecretd &
started
is 'Next session, still locked' 'locked|' read plugin/demo/key
login
is 'Next session, opened at login' 'ok|sëcret 1' read plugin/demo/key

stop
printf '[Wallet]\nPrompt on Open=true\n' >>"$XDG_CONFIG_HOME/kwalletrc"
tools/ksecretd &
started
login
is 'Asks for every program' 'locked|' read plugin/demo/key
stop
sed -i 's/Prompt on Open=true/Default Wallet=second/' "$XDG_CONFIG_HOME/kwalletrc"
tools/ksecretd &
started
login second
is 'Saved in another, locked wallet' 'locked|' read plugin/demo/key
stop
sed -i '/Default Wallet=second/d' "$XDG_CONFIG_HOME/kwalletrc"

# 服务没有运行，由用户点击的解锁启动它。
before=$(windows)
"$vault" unlock >unlocked &
asking=$!
for _ in {1..100}; do [[ $(windows) == "$before" ]] || break; sleep .05; done
[[ $(windows) -gt $before ]] || { echo "Unlock did not ask the user" >&2; exit 1; }
sleep 1
tools/nested_input snapshot
mv desktop.png password.png
tools/nested_input zebra
tools/nested_input enter
wait "$asking"
[[ $(<unlocked) == 'ok|' ]] || { cat unlocked >&2; exit 1; }
echo 'Asked by the user: password window shown and accepted'
is 'After unlocking' 'ok|sëcret 1' read plugin/demo/key
wallet close sb kdewallet true >/dev/null
before=$(windows)
"$vault" unlock >unlocked &
asking=$!
for _ in {1..100}; do [[ $(windows) == "$before" ]] || break; sleep .05; done
sleep .6
tools/nested_input esc
wait "$asking"
[[ $(<unlocked) == 'dismissed|' ]] || { cat unlocked >&2; exit 1; }
is 'Dismissed' 'locked|' read plugin/demo/key
! grep -rlaF 'sëcret 1' "$HOME" || { echo "Secret stored in plain text" >&2; exit 1; }
stop
