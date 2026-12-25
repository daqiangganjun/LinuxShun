# 由 live.sh 在私有 KWin 中调用，保持安装前缀和真实配置读写路径。
capture_layout() {
    local label=$1 kind=$2 screen=$3
    wait_for test -s view.json
    wait_for view layout "$kind" "$screen"
    "$bin/nested_input" "snapshot:$screen"
    cp desktop.png "$screens/$label.png"
    case $label in
        panel-resized|panel-fill|panel-restore|panel-full-restore|panel-unplug-restored|panel-expanded|panel-150-full|panel-reserved-full) geometry "${@:2}" ;;
        *) geometry "${@:2}" first ;;
    esac
}
dismiss() {
    key 1 1 1
    wait_for view hidden
}
stop_app() {
    "$bin/linuxshun" --quit
    wait "$launcher"
    launcher=
}
active_screen() {
    busctl --user call org.kde.KWin /KWin org.kde.KWin activeOutputName | tee -a active-outputs | grep -F "$1"
}
case $mode in
    geometry_direct)
        start_app --search-in "$HOME/目标"
        wait_for view folder "$HOME/目标"
        capture_layout panel-cold panel Virtual-0
        dismiss
        "$bin/linuxshun" --search-in "$HOME/目标/known"
        wait_for view folder "$HOME/目标/known"
        capture_layout panel-warm panel Virtual-0
        key 87
        capture_layout panel-fill full Virtual-0
        stop_app
        start_app --search-in "$HOME/目标"
        wait_for view folder "$HOME/目标"
        capture_layout panel-restart full Virtual-0
        key 87
        capture_layout panel-restore panel Virtual-0
        dismiss
        "$bin/linuxshun" --query compact
        wait_for view query compact
        capture_layout panel-box box Virtual-0
        key 29+18
        capture_layout panel-expanded panel Virtual-0
        key 29+18
        capture_layout panel-collapsed box Virtual-0
        ;;
    geometry_reserved)
        "$bin/nested_input" reserve >shelf.log 2>&1 &
        wait_for test -f shelf
        start_app --search-in "$HOME/目标"
        capture_layout panel-reserved panel Virtual-0
        # 菜单和预览按搜索窗口定位，顶部有面板时不能错开。
        key 450,265 273
        sleep .3
        photo panel-reserved-menu
        geometry at 450 265
        key 1
        key 87
        capture_layout panel-reserved-full full Virtual-0
        key 87
        dismiss
        "$bin/linuxshun" --query known
        wait_for view rows known
        capture_layout panel-reserved-box box Virtual-0
        key 56+25
        sleep .4
        photo panel-reserved-preview
        geometry at 340 498
        ;;
    geometry_resize)
        start_app --search-in "$HOME/目标"
        capture_layout panel-unresized panel Virtual-0
        key 1267,787 press 1187,747 release
        capture_layout panel-resized panel Virtual-0 1020 660 0.47222222 .10
        stop_app
        start_app --search-in "$HOME/目标/known"
        wait_for view folder "$HOME/目标/known"
        capture_layout panel-resize-restart panel Virtual-0 1020 660 0.47222222 .10
        ;;
    geometry_state)
        printf '[Panel]\nWidth=864\nHeight=522\nCenterX=0.61\nTop=0.16\n' >"$data/state.ini"
        sed -i '/^\[Launcher\]/a OpenMode=panel\nPanelHotkey=Ctrl+Shift+F9' "$ini"
        printf '[Plugin.linuxshun.archive]\nEnabled=true\nHotkey.find=Ctrl+Alt+U\n' >>"$ini"
        start_app linuxshun://search/state
        wait_for view query state
        capture_layout panel-uri panel Virtual-0 864 522 .61 .16
        dismiss
        key 29+42+67
        capture_layout panel-shortcut panel Virtual-0 864 522 .61 .16
        dismiss
        key 29+56+22
        wait_for view query 'zip '
        capture_layout panel-command panel Virtual-0 864 522 .61 .16
        ;;
    geometry_full)
        sed -i '/^\[Launcher\]/a OpenMode=fullscreen' "$ini"
        start_app --query fullscreen
        capture_layout panel-fullscreen full Virtual-0
        key 87
        capture_layout panel-full-restore panel Virtual-0
        dismiss
        "$bin/linuxshun" linuxshun://search/full
        wait_for view query full
        capture_layout panel-full-uri full Virtual-0
        ;;
    geometry_mixed)
        kscreen-doctor output.Virtual-0.position.0,0 output.Virtual-1.scale.1.5 output.Virtual-1.position.1536,0
        printf '[Panel]\nWidth=1176\nHeight=740\n' >"$data/state.ini"
        "$bin/nested_input" right
        wait_for active_screen Virtual-1
        start_app --search-in "$HOME/目标"
        capture_layout panel-150 panel Virtual-1 1176 740
        key 410,350 272
        wait_for active_screen Virtual-0
        "$bin/linuxshun" --search-in "$HOME/目标/known"
        wait_for view folder "$HOME/目标/known"
        capture_layout panel-100 panel Virtual-0 1176 740
        dismiss
        key 1780,320 272
        wait_for active_screen Virtual-1
        "$bin/linuxshun" --search-in "$HOME/目标"
        capture_layout panel-return panel Virtual-1 1176 740
        key 87
        capture_layout panel-150-full full Virtual-1
        # Qt 的软件渲染会复用像素尺寸相同、缩放不同的旧缓冲，拔屏后的截图文字可能偏大，这里只核对位置。
        kscreen-doctor output.Virtual-1.disable
        capture_layout panel-unplug full Virtual-0
        key 87
        capture_layout panel-unplug-restored panel Virtual-0 1176 740
        dismiss
        # 接回的屏幕是新的输出对象，可用区域要重新取得。
        kscreen-doctor output.Virtual-1.enable output.Virtual-1.position.1536,0
        "$bin/nested_input" right
        wait_for active_screen Virtual-1
        "$bin/linuxshun" --search-in "$HOME/目标/known"
        wait_for view folder "$HOME/目标/known"
        capture_layout panel-replug panel Virtual-1 1176 740
        ;;
    geometry_small)
        start_app --search-in "$HOME/目标"
        capture_layout panel-small panel Virtual-0
        ;;
esac
