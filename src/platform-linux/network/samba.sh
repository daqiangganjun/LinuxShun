#!/usr/bin/env bash
# 普通用户身份的私有 Samba，只监听 127.0.0.1。前台运行，收到 TERM 后退出。
# Usage: samba.sh SERVER_PREFIX WORK PORT PASSWORD
# WORK/docs 可读写（需登录），WORK/readonly 只读（需登录），WORK/public 允许来宾。用户名为当前用户。
set -euo pipefail
umask 022
server=$(realpath "$1"); mkdir -p "$2"; work=$(realpath "$2"); port=$3; password=$4
mkdir -p "$work"/{docs,readonly,public} "$work"/state/{private,lock,cache,pid,rpc,log}
chmod 700 "$work/state/private"; chmod 755 "$work/state/rpc"
user=$(id -un)
cat > "$work/smb.conf" <<EOF
[global]
    server role = standalone server
    interfaces = 127.0.0.1/8
    bind interfaces only = yes
    smb ports = $port
    disable netbios = yes
    private dir = $work/state/private
    lock directory = $work/state/lock
    state directory = $work/state
    cache directory = $work/state/cache
    pid directory = $work/state/pid
    ncalrpc dir = $work/state/rpc
    log file = $work/state/log/%m.log
    passdb backend = tdbsam:$work/state/private/passdb.tdb
    guest account = $user
    map to guest = Bad User
    load printers = no
    printing = bsd
    printcap name = /dev/null
    rpc start on demand helpers = no
    unix extensions = no
    server multi channel support = no
[docs]
    path = $work/docs
    read only = no
[readonly]
    path = $work/readonly
    read only = yes
[public]
    path = $work/public
    guest ok = yes
[hidden\$]
    path = $work/public
EOF
printf '%s\n%s\n' "$password" "$password" | "$server/usr/bin/pdbedit" -s "$work/smb.conf" -a -t -u "$user" > "$work/state/log/passwd.log" 2>&1
sbin=$server/usr/sbin
rpc=$(command -v /usr/libexec/samba/samba-dcerpcd || find "$server" -type f -name samba-dcerpcd | head -1)
setsid "$rpc" -F --no-process-group -s "$work/smb.conf" "$(dirname "$rpc")"/rpcd_{classic,winreg} > "$work/state/log/rpc.out" 2>&1 & rpcd=$!
setsid "$sbin/smbd" -F --no-process-group -s "$work/smb.conf" > "$work/state/log/smbd.out" 2>&1 & smbd=$!
# 这里不能再 wait：bash 5.3 在被信号打断的 wait 里再次等待，偶尔会空转不退出。
stop() { kill "$smbd" "$rpcd" 2>/dev/null || true; exit 0; }
trap stop TERM INT
wait "$smbd" || true
stop
