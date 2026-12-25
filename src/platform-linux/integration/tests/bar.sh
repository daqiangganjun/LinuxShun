# 对话框旁的搜索框：由 live.sh 引入。
# 虚拟合成器记下的矩形：bar 是搜索框（最后一次，收起后为空），dialog 是对话框。
frame() {
    python3 - "$WORK/kwin.log" "$1" <<'PY'
import json, sys
bars, dialog = {}, None
for line in open(sys.argv[1], errors='replace'):
    if 'LSFRAME ' in line:
        item = json.loads(line.split('LSFRAME ', 1)[1])
        if item['name'] == 'linuxshun' and item['layer'] != 9:
            bars[item['id']] = item['frame'], item['screen']
    elif 'LSCLOSED ' in line:
        bars.pop(line.split('LSCLOSED ', 1)[1].strip(), None)
    elif 'DLGFRAME ' in line:
        item = json.loads(line.split('DLGFRAME ', 1)[1])
        if not item['name'].lower().startswith('linuxshun'):
            dialog = item['frame'], item['screen']
found = list(bars.values())[-1:] if sys.argv[2] == 'bar' else [dialog] if dialog else []
if not found:
    sys.exit(1)
print(*(round(v) for v in found[0][0]), found[0][1])
PY
}
shown() { frame bar >/dev/null; }
# KDE 把回车过的地址记进历史后，路径框里可能是 file:// 形式。
at_folder() { python3 "$here/check-dialog.py" "$1" 2>/dev/null || python3 "$here/check-dialog.py" "file://$1"; }
gone() { ! frame bar >/dev/null; }
if [[ $mode == bar_mixed ]]; then
    # 真机布局：左边缩放 1.75，右边缩放 1.25 且下移。
    kscreen-doctor output.Virtual-0.scale.1.75 output.Virtual-0.position.0,0 \
        output.Virtual-1.scale.1.25 output.Virtual-1.position.1463,130 >screens.log 2>&1
    sleep 1
fi
if [[ $mode == bar_auto ]]; then
    # Dolphin 开着某个文件夹：对话框一出现就转过去，仍不替用户确认。
    dolphin --new-window "$HOME/目标/known" >dolphin.log 2>&1 &
    wait_for bound 83 201326624
    python3 "$here/portal.py" bar_folder >result 2>err &
    wait_for shown
    sleep 2
    photo "$mode"
    at_folder "$HOME/目标/known"
    [[ ! -s result ]]
    echo "Verified automatic jump to the file manager folder"
    exit
fi
case $mode in
    bar_gtkfolder) python3 "$here/dialog.py" "$mode" >result 2>err & ;;
    bar_gtk4folder) python3 "$here/gtk4.py" "$mode" >result 2>err & ;;
    bar_off|bar_mixed) python3 "$here/portal.py" bar_folder >result 2>err & ;;
    *) python3 "$here/portal.py" "$mode" >result 2>err & ;;
esac
dialog=$!
if [[ $mode == bar_off ]]; then
    # 辅助功能关着时说一次原因；开启后已经打开着的对话框和门户都不用重启。
    wait_for grep -q '^accessHint=true' "$XDG_CONFIG_HOME/linuxshun/integration.ini"
    gone
    [[ ! -s starts ]]
    settings_page 3
    sleep 2
    photo "$mode-settings"
    key 904,260 272
    wait_for access_is true
    key 948,48 272
    sleep .5
    read -r dx dy dw dh _ <<<"$(frame dialog)"
    key "$((dx+dw/2)),$((dy+14))" 272
    sleep 2
    photo "$mode"
    wait_for bound 82 67108935
    wait_for shown
    echo "Verified the accessibility hint and late enabling"
    exit
fi
wait_for bound 82 67108935
wait_for shown
sleep .5
read -r bx by bw bh _ <<<"$(frame bar)"
read -r dx dy dw dh _ <<<"$(frame dialog)"
echo "Bar $bx,$by ${bw}x$bh by dialog $dx,$dy ${dw}x$dh"
photo "$mode"
if [[ $mode == bar_save ]]; then
    # 鼠标点进搜索框，Esc 回到对话框：之后打的字进对话框的文件名框。
    key "$((bx+200)),$((by+bh/2))" 272
    sleep .6
    key 45
    sleep .5
    key 1
    sleep .3
    key 1
    sleep .6
    key 21
    sleep .4
    python3 "$here/check-dialog.py" y
    key 14
    sleep .3
    wait_for bound 82 67108935
fi
# 搜索框贴着对话框：同一块屏，左右对齐，在它下缘（放不下时略压住按钮行以内）。
beside() {
    local bx by bw bh bs dx dy dw dh ds
    read -r bx by bw bh bs <<<"$(frame bar)" && read -r dx dy dw dh ds <<<"$(frame dialog)" || return 1
    [[ $bs == "$1" && $ds == "$1" ]] && (( bx >= dx-1 && bx <= dx+1 && bw >= dw-2 && bw <= dw+2
        && by >= dy+dh-bh && by <= dy+dh+6 ))
}
if [[ $mode == bar_mixed ]]; then
    # 父窗口和对话框换屏后搜索框跟过去。
    wait_for beside Virtual-0
    frame bar; frame dialog
    photo bar_mixed-175
    key 125+42+106
    sleep 1
    wait_for beside Virtual-1
    frame bar; frame dialog
    photo bar_mixed-125
    mode=bar_folder
fi
# 双击 Ctrl 进搜索框，输入名字，回车。
key 29 29
sleep .5
case $mode in
    *folder) key 37 49 24 17 49 ;;
    *) key 44 18 48 19 30 ;;
esac
sleep .9
photo "$mode-typed"
key 28
sleep 1.6
photo "$mode-after"
if [[ $mode == bar_gtk* ]]; then
    # GTK 在选文件夹窗口里回车就是确定：程序只填路径，确认留给用户。
    ! grep -q '^response' result || exit 1
    key 28
    wait_for grep -q '^response -3' result
    [[ $mode != bar_gtkfolder ]] || grep -q '^response -3 .*/目标/known$' result
    wait_for gone
    wait_for released
    echo "Verified the dialog search box for $mode"
    exit
fi
case $mode in
    bar_open)
        # 打开窗口里回车直接打开这个文件。
        wait_for grep -q 'zebra.txt' result
        ;;
    bar_save)
        [[ ! -s result ]]
        python3 "$here/check-dialog.py" zebra.txt
        key 1
        ;;
    bar_folder)
        # 只转到文件夹，绝不替用户按确定。
        [[ ! -s result ]]
        at_folder "$HOME/目标/known"
        shown
        key 56+24
        wait_for grep -q '%E7%9B%AE%E6%A0%87/known\|目标/known' result
        ;;
esac
wait_for gone
wait_for released
! grep -E 'DialogBar.*qml:|failed to load component|ReferenceError:|TypeError:' app.log || exit 1
echo "Verified the dialog search box for $mode"
