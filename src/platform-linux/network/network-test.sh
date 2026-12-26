#!/usr/bin/env bash
# 在回环地址上启动私有的 Samba 和 WebDAV，再运行测试程序。
# Usage: network-test.sh TEST_PROGRAM SAMBA_PREFIX [test arguments...]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
test=$(realpath "$1") samba=$(realpath "$2"); shift 2
work=$(mktemp -d "$(realpath "$here/../../../build")/nt.XXXXXX")
export NET_WORK=$work NET_PASSWORD='Pa55 word 密码'
export HOME=$work/home XDG_CONFIG_HOME=$work/home/.config XDG_DATA_HOME=$work/home/.local/share XDG_RUNTIME_DIR=$work/run
export DBUS_SESSION_BUS_ADDRESS=unix:path=$work/run/none DBUS_SYSTEM_BUS_ADDRESS=unix:path=$work/run/none
mkdir -p "$HOME" "$work"/{dav,control}
mkdir -m 700 "$work/run"
free_port() { python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])'; }
export NET_SMB=$(free_port)
pids=()
smb_start() {
    # 自己的进程组，停止和暂停时连同每个连接的子进程。
    setsid bash "$here/samba.sh" "$samba" "$work/smb" "$NET_SMB" "$NET_PASSWORD" & smb=$!
    for _ in $(seq 200); do (exec 3<>"/dev/tcp/127.0.0.1/$NET_SMB") 2>/dev/null && return; sleep 0.05; done
    echo "Samba did not start" >&2
    return 1
}
# smbd 会改写自己的进程名，按会话找它的子进程。
smb_pids() { local p; for p in $(pgrep -f -- "-s $work/smb/smb.conf"); do pgrep -s "$p" || echo "$p"; done; }
smb_signal() { local list; list=$(smb_pids | sort -u); [[ -z $list ]] || kill "-$1" $list 2>/dev/null || true; }
smb_stop() { kill -TERM "$smb" 2>/dev/null || true; smb_signal TERM; wait "$smb" 2>/dev/null || true; smb_signal KILL; }
source "$here/../test-session.sh"
finish() {
    set +e
    smb_signal CONT; smb_stop
    ((${#pids[@]} == 0)) || kill "${pids[@]}" 2>/dev/null
    wait 2>/dev/null
}
trap finish EXIT
python3 "$here/dav.py" "$work/dav" "$work/dav-ctl" & pids+=($!)
python3 "$here/dav.py" "$work/dav" "$work/auth-ctl" --user "$(id -un)" --password "$NET_PASSWORD" & pids+=($!)
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=127.0.0.1 -addext subjectAltName=IP:127.0.0.1 \
    -keyout "$work/key.pem" -out "$work/cert.pem" 2>/dev/null
cat "$work/key.pem" >> "$work/cert.pem"
python3 "$here/dav.py" "$work/dav" "$work/tls-ctl" --cert "$work/cert.pem" & pids+=($!)
smb_start
for _ in $(seq 200); do [[ -s $work/dav-ctl/port && -s $work/auth-ctl/port && -s $work/tls-ctl/port ]] && break; sleep 0.05; done
export NET_DAV=$(<"$work/dav-ctl/port") NET_DAV_AUTH=$(<"$work/auth-ctl/port") NET_DAV_TLS=$(<"$work/tls-ctl/port")
"$test" "$@" > "$work/test.log" 2>&1 & program=$!
while kill -0 "$program" 2>/dev/null; do
    for action in "$work"/control/smb-*; do
        [[ -e $action ]] || continue
        case ${action##*/} in
        smb-stop) smb_stop ;;
        smb-start) smb_start ;;
        smb-pause) smb_signal STOP ;;
        smb-resume) smb_signal CONT ;;
        esac
        rm -f "$action"
    done
    sleep 0.05
done
status=0; wait "$program" || status=$?
cat "$work/test.log"
# 密码不进日志。
if grep -rIlF "$NET_PASSWORD" "$work/test.log" "$HOME"; then echo "Password leaked" >&2; status=1; fi
if ((status == 0)); then
    finish; trap - EXIT
    finish_test_session 0 "$work"
else
    finish_test_session "$status" "$work"
fi
exit "$status"
