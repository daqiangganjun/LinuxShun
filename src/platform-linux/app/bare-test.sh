#!/usr/bin/env bash
# 全部桌面后端换成 none 时的底线用例。NESTED_COMPOSITOR 选合成器。
# Usage: bare-test.sh <linuxshun> <platform-linux-dir>
set -euo pipefail
bin=$1
port=$2
base=$(realpath "$port/../../build")
work=$(mktemp -d "$base/bare.XXXXXX")
source "$port/test-session.sh"
own_test_session "$work"
echo "Private session: $work"
mkdir -p "$work/profile/linuxshun" "$work/owned" "$work/home/.local/share/applications"
echo x >"$work/owned/bare-target.txt"
printf '[Launcher]\nExplorerMenu=false\nUriProtocol=false\n[Appearance]\nLanguage=zh\n[Update]\nAutomatic=false\n[Index]\nScope=folders\nFolders=%s/owned\n[Plugin.linuxshun.capture]\nEnabled=false\n' "$work" >"$work/profile/linuxshun/linuxshun.ini"
status=0
LINUXSHUN_DESKTOP=none "$port/nested-session.sh" "$work" bash -euc '
    export QT_QPA_PLATFORMTHEME=generic QT_QUICK_CONTROLS_STYLE=Basic LANG="$2" LC_ALL="$2"
    "$1" --desktop-report >"$WORK/report.txt"
    LINUXSHUN_APP_TEST=bare timeout 45 "$1" --profile "$WORK/profile" --background
' run "$bin" "${LANG:-C.UTF-8}" >"$work/runtime.log" 2>&1 || status=$?
cat "$work/runtime.log" "$work/report.txt"
((status == 0)) || exit "$status"
if grep -Eq 'qrc:.*(\.qml:|QML )|QQml.*failed|shortcut.*taken|已被占用' "$work/runtime.log"; then exit 1; fi
