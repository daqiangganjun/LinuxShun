# 由 live.sh 调用。快捷键服务由另一个虚拟 KWin 提供，可以单独停顿，窗口仍由主会话管理。
open_dialog() {
    python3 "$here/dialog.py" gtks >result 2>err &
    dialog=$!
}
active_dialog() { grep -a LSACTIVE kwin.log | tail -1 | grep -q " $dialog transient$"; }
inactive() { grep -a LSACTIVE kwin.log | tail -1 | grep -qv " $dialog"; }
stay_released() {
    for _ in {1..8}; do released || { echo "Ctrl+G is held after $1" >&2; exit 1; }; sleep .05; done
    echo "Released after $1"
}
responsive() { timeout 1 busctl --user call org.linuxshun.Search /Search org.linuxshun.Search AccessibilityEnabled >/dev/null; }

open_dialog
wait_for bound 82 67108935
key 1
wait_for inactive
wait_for released
stay_released 'an ordinary close'

# 服务停顿期间打开又关掉对话框。注册在途，注销不能丢，主线程也不能等它。
dbus-monitor --session "interface='org.kde.KGlobalAccel'" >calls.log 2>&1 &
sleep .2
kill -STOP "$shortcuts"
open_dialog
wait_for active_dialog
sleep .8
key 1
wait_for inactive
closed=$(wc -l <calls.log)
responsive || { echo 'The main thread waits for the shortcut service' >&2; kill -CONT "$shortcuts"; exit 1; }
sleep .2
kill -CONT "$shortcuts"
stay_released 'a registration that arrived late'
if tail -n +"$((closed+1))" calls.log | grep -A8 'member=setShortcutKeys' | grep -q '"open82"'; then
    echo 'Ctrl+G was registered after its dialog closed' >&2
    exit 1
fi

# 服务停顿期间在两个对话框之间切换，最后一个应当拿到按键。
kill -STOP "$shortcuts"
open_dialog
wait_for active_dialog
sleep .5
kill -9 "$dialog"
wait "$dialog" 2>/dev/null || true
wait_for inactive
open_dialog
wait_for active_dialog
sleep .5
kill -CONT "$shortcuts"
wait_for bound 82 67108935
kill -9 "$dialog"
wait "$dialog" 2>/dev/null || true
wait_for released
stay_released 'the dialog process was killed'

# 辅助进程没有答复时关闭。
helper=$(tail -1 starts)
kill -STOP "$helper"
open_dialog
wait_for active_dialog
sleep .3
key 1
wait_for inactive
kill -CONT "$helper"
stay_released 'a late helper reply'

# 对话框卡顿一阵，恢复后仍应登记。
open_dialog
wait_for active_dialog
kill -STOP "$dialog"
sleep 1.8
kill -CONT "$dialog"
wait_for bound 82 67108935
echo 'Registered once the dialog responded'
key 1
wait_for inactive
wait_for released

# 程序的辅助功能状态比 KWin 晚更新，父窗口还显示为活动窗口。
printf 'pid {"unrelated":true}\n' >fake
open_dialog
wait_for bound 82 67108935
[[ ! -s fake ]]
echo 'Registered after the parent window stopped being active'
key 1
wait_for inactive
wait_for released

# 文件夹列表占着键盘时，对话框消失。
open_dialog
wait_for bound 82 67108935
busctl --user emit /component/x org.kde.kglobalaccel.Component globalShortcutPressed ssx "$component" open82 0 || true
sleep .3
kill -9 "$dialog"
wait "$dialog" 2>/dev/null || true
wait_for released
stay_released 'the dialog vanished under the folder list'
key 1

# 窗口变化的通知全部丢失，靠每秒一次的核对归还。
open_dialog
wait_for bound 82 67108935
touch deaf
kill -9 "$dialog"
wait "$dialog" 2>/dev/null || true
wait_for released
rm deaf
stay_released 'its window notifications were lost'

# 主程序崩溃，守护进程替它归还。
open_dialog
wait_for bound 82 67108935
kill -9 "$launcher"
wait "$launcher" 2>/dev/null || true
launcher=
wait_for released
stay_released 'the application crashed'
key 1
