#!/usr/bin/env bash
# 从安装前缀启动主程序，在隔离的 KWin 会话里走一遍网络共享。
# Usage: share-session.sh BUILD_DIR SAMBA_PREFIX add|away|restart|missing
# add：添加、登录、扫描、打开。away：离线与恢复。restart：重启后免登录、没有处理程序时下载。missing：没有 libsmbclient。
# 截图留在 BUILD_DIR/screens-shares。
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd -P)
out=$(realpath "$1") samba=$(realpath "$2") port=$(realpath "$here/..") part=$3
work=$(mktemp -d "$(realpath "$here/../../../build")/sh.XXXXXX")
prefix=$work/prefix apps=$work/home/.local/share/applications
echo "Share session: $work"
cmake --install "$out" --prefix "$prefix" > "$work/install.log"
unset LD_LIBRARY_PATH CMAKE_PREFIX_PATH LD_PRELOAD
export PATH=/usr/bin:/bin
mkdir -p "$apps" "$work"/{owned,nosmb,tools,screens,control,profile/linuxshun,dav/照片,smb/docs/项目} "$work/home/.config/menus"
cp /etc/xdg/menus/plasma-applications.menu "$work/home/.config/menus/applications.menu"
printf '第一条 甲方应当按时付款\n第二条 乙方应当按期交付\n' > "$work/smb/docs/项目/季度合同.txt"
printf 'notes\n' > "$work/smb/docs/会议 记录.md"
for i in $(seq 120); do mkdir "$work/dav/照片/相册 $i"; for j in 1 2 3 4 5; do : > "$work/dav/照片/相册 $i/图 $j.jpg"; done; done
printf '#!/bin/bash\nprintf "%%s" "$1" > "$WORK/opened"\n' > "$work/tools/open"; chmod +x "$work/tools/open"
printf '[Desktop Entry]\nType=Application\nName=Share opener\nNoDisplay=true\nExec="%s/tools/open" %%u\nMimeType=x-scheme-handler/smb;\n' "$work" > "$apps/share-opener.desktop"
printf '[Desktop Entry]\nType=Application\nName=Text opener\nNoDisplay=true\nExec="%s/tools/open" %%u\nMimeType=text/plain;\n' "$work" > "$apps/text-opener.desktop"
printf '[Default Applications]\nx-scheme-handler/smb=share-opener.desktop\n' > "$work/home/.config/mimeapps.list"
printf '[Wallet]\nFirst Use=false\nEnabled=true\nDefault Wallet=kdewallet\nPrompt on Open=false\n[org.freedesktop.secrets]\napiEnabled=true\n' > "$work/home/.config/kwalletrc"
printf '[Desktop Entry]\nType=Application\nName=Private input tool\nExec=%s\nX-KDE-Wayland-Interfaces=org_kde_kwin_fake_input\nX-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n' "$out/app/nested_input" > "$apps/nested_input.desktop"
cat > "$work/profile/linuxshun/linuxshun.ini" <<INI
[Launcher]
ExplorerMenu=false
UriProtocol=false
[Appearance]
Language=zh
[Index]
Scope=folders
Folders=$work/owned
[Content]
Enabled=true
Index=true
IndexWhenIdle=false
[Clipboard]
Enabled=false
[Update]
Automatic=false
UsageReport=false
[Plugin.linuxshun.capture]
Enabled=false
INI
cat > "$work/run.sh" <<'SH'
set -uo pipefail
here=$1 samba=$2 out=$3 part=$4
export LANG=zh_CN.UTF-8 LC_ALL=zh_CN.UTF-8 QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic LINUXSHUN_NO_LAN=1
export INPUT_TOOL="$out/app/nested_input" LINUXSHUN_UPDATE_FEED=http://127.0.0.1:1/latest LINUXSHUN_USER=away
export SHARE_USER=$(id -un) SHARE_PASSWORD='Pa55 word 密码'
free_port() { python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])'; }
export SHARE_SMB=$(free_port)
start() { setsid bash "$here/samba.sh" "$samba" "$WORK/smb" "$SHARE_SMB" "$SHARE_PASSWORD" & smb=$!
    for _ in $(seq 200); do (exec 3<>"/dev/tcp/127.0.0.1/$SHARE_SMB") 2>/dev/null && break; sleep 0.05; done; }
stop() { local all p; all=$(for p in $(pgrep -f -- "-s $WORK/smb/smb.conf"); do pgrep -s "$p" || echo "$p"; done)
    kill -TERM "$smb" 2>/dev/null; [[ -z $all ]] || kill -KILL $all 2>/dev/null; wait "$smb" 2>/dev/null; }
delay=0; [[ $part == add ]] && delay=60
python3 "$here/dav.py" "$WORK/dav" "$WORK/dav-ctl" --delay "$delay" & dav=$!
/usr/bin/ksecretd > "$WORK/ksecretd.log" 2>&1 & keys=$!
trap 'stop; kill "$dav" "$keys" 2>/dev/null; wait 2>/dev/null' EXIT
start
for _ in $(seq 200); do [[ -s $WORK/dav-ctl/port ]] && break; sleep 0.05; done
export SHARE_DAV=$(<"$WORK/dav-ctl/port")
# 开一个隔离的钱包，等同于登录时由 PAM 打开。
for _ in $(seq 100); do gdbus call --session -d org.kde.secretservicecompat -o /ksecretd -m org.kde.KWallet.pamOpen kdewallet "[byte 0x41$(printf ', 0x41%.0s' $(seq 55))]" 0 >/dev/null 2>&1 && break; sleep 0.1; done
scenarios=(shares)
if [[ $part != add ]]; then
    shares=1
    case $part in
    away) shares=2; scenarios=(shares-away) ;;
    restart) scenarios=(shares-keep shares-again) ;;
    missing) scenarios=(shares-missing) ;;
    esac
    printf '[Shares]\nsize=%s\n1\\Path=%s\n1\\Content=true\n2\\Path=%s\n' "$shares" \
        "\\\\\\\\127.0.0.1:$SHARE_SMB\\\\docs" "\\\\\\\\127.0.0.1@$SHARE_DAV\\\\DavWWWRoot" >> "$WORK/profile/linuxshun/linuxshun.ini"
fi
for scenario in "${scenarios[@]}"; do
    libraries=""
    if [[ $scenario == shares-again ]]; then # 没有程序处理 smb 地址
        rm "$XDG_DATA_HOME/applications/share-opener.desktop"
        others=$(grep -lE '^MimeType=.*x-scheme-handler/smb;' /usr/share/applications/*.desktop | xargs -rn1 basename | tr '\n' ';')
        printf '[Default Applications]\ntext/plain=text-opener.desktop\n[Removed Associations]\nx-scheme-handler/smb=%s\n' "$others" > "$XDG_CONFIG_HOME/mimeapps.list"
    elif [[ $scenario == shares-missing ]]; then # 加载失败，等同于没有安装
        : > "$WORK/nosmb/libsmbclient.so.0"; libraries=$WORK/nosmb
    fi
    LD_LIBRARY_PATH=$libraries LINUXSHUN_APP_TEST=$scenario "$WORK/prefix/bin/linuxshun" --profile "$WORK/profile" --background & program=$!
    while kill -0 "$program" 2>/dev/null; do
        for action in "$WORK"/control/smb-*; do
            [[ -e $action ]] || continue
            case ${action##*/} in smb-stop) stop ;; smb-start) start ;; esac
            rm -f "$action"
        done
        sleep 0.05
    done
    wait "$program" || exit $?
done
SH
status=0
NESTED_DATA_DIRS="$prefix/share:/usr/share" NESTED_KWIN_ARGS="--width 1600 --height 1100" \
    timeout -k 10 200 "$port/nested-session.sh" "$work" bash "$work/run.sh" "$here" "$samba" "$out" "$part" > "$work/runtime.log" 2>&1 || status=$?
mkdir -p "$out/screens-shares"; cp -p "$work"/screens/*.png "$out/screens-shares/" 2>/dev/null || true
grep -vE "^(QML|kf\.|qt\.)" "$work/runtime.log" | tail -40
# 密码不出现在设置、日志、诊断包和下载目录里。只有服务器自己和密钥服务知道它。
mkdir "$work/unpacked"; find "$work/profile" -name '*.zip' -exec python3 -I -m zipfile -e {} "$work/unpacked" \;
[[ -n $(ls "$work/unpacked") || $status != 0 ]] || { echo "No diagnostics archive" >&2; status=1; }
if grep -rlF 'Pa55 word' "$work/profile" "$work/unpacked" "$work/runtime.log" "$work/session.log" "$work/home/.config" "$work/home/.cache"; then
    echo "The password was written to one of these files" >&2
    status=1
fi
if ((status == 0)) && [[ $work == */build/sh.* ]]; then rm -rf --one-file-system -- "$work"; else echo "Kept $work" >&2; fi
exit "$status"
