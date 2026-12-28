set(PROJECT_SOURCE_DIR "${renamed}")
file(GLOB own CONFIGURE_DEPENDS "${editor}/qml/*.qml")
list(APPEND own "${src}/capture-plugin/qml/SettingsSearch.qml" "${CMAKE_CURRENT_SOURCE_DIR}/VolumeStepRow.qml"
    "${CMAKE_CURRENT_SOURCE_DIR}/RememberRow.qml")
# 只在生成副本中补平台选项。
foreach(name GeneralPage ActionPicker ProgramPicker)
    set(original "${editor}/qml/${name}.qml")
    set(copy "${CMAKE_CURRENT_BINARY_DIR}/qml/${name}.qml")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
    file(READ "${original}" body)
    if(name STREQUAL "GeneralPage")
        set(anchor [=[        SettingRow {
            title: qsTr("触发手势的鼠标按键")]=])
        set(step [=[        SettingRow {
            title: qsTr("暂停鼠标手势")]=])
        string(FIND "${body}" "${step}" found)
        if(found LESS 0)
            message(FATAL_ERROR "Review the volume step row anchor")
        endif()
        string(REPLACE "${step}" "        VolumeStepRow { editor: page.editor }\n${step}" body "${body}")
        string(REPLACE "${anchor}" [=[        SettingRow {
            id: mouseRow
            readonly property bool idle: ["emergency", "offline", "grant", "failed", "session", "paused"].indexOf(page.editor.mouseState) >= 0
            readonly property string status: {
                switch (page.editor.mouseState) {
                case "taking": return qsTr("正在接管")
                case "authorizing": return qsTr("等待授权：请在系统弹出的窗口里输入密码")
                case "connecting": return qsTr("正在连接")
                case "paused": return qsTr("未接管：手势已暂停")
                case "emergency": return qsTr("未接管：已紧急停用，点“重新连接”恢复")
                case "offline": return qsTr("未接管：鼠标不在线，插回后再点“重新连接”或等自动接管")
                case "grant": return qsTr("未接管：需要管理员授权，点“重新连接”")
                case "session": return qsTr("未接管：会话已锁定或不在前台")
                case "failed": return qsTr("未接管：连接失败，点“重新连接”重试")
                }
                return ""
            }
            title: qsTr("手势鼠标")
            description: qsTr("只接管选中的纯鼠标。登录后首次使用需要管理员授权。要恢复普通鼠标，按 Ctrl+Alt+Shift+F12。")
            body: Column {
                width: parent.width
                spacing: 6
                Text {
                    objectName: "mouseState"
                    visible: text !== ""
                    width: parent.width
                    text: mouseRow.status
                    wrapMode: Text.Wrap
                    color: mouseRow.idle ? Theme.text : Theme.subtext
                    font.pixelSize: Theme.fontCaption
                }
            Flow {
                width: parent.width
                spacing: 8
                Repeater {
                    model: page.editor.devices
                    delegate: FlatButton {
                        required property var modelData
                        dpr: page.dpr
                        text: modelData.name
                        highlighted: page.editor.mouse === modelData.id
                        onClicked: page.editor.chooseMouse(modelData.id)
                    }
                }
                FlatButton {
                    dpr: page.dpr
                    text: qsTr("不接管")
                    highlighted: !page.editor.mouse
                    onClicked: page.editor.chooseMouse("")
                }
                FlatButton {
                    dpr: page.dpr
                    text: qsTr("刷新设备")
                    onClicked: page.editor.refreshDevices()
                }
                FlatButton {
                    dpr: page.dpr
                    text: qsTr("重新连接")
                    enabled: !!page.editor.mouse
                    highlighted: mouseRow.idle && mouseRow.status !== ""
                    onClicked: page.editor.retryMouse()
                }
            }
            }
        }
        RememberRow { editor: page.editor }
        SettingRow {
            title: qsTr("允许手势按键")
            description: qsTr("按键类动作使用 Win顺 统一的模拟键鼠授权。关闭后这些动作不执行。")
            ToggleSwitch {
                dpr: page.dpr
                checked: page.editor.keyboard
                onToggled: (on) => page.editor.enableKeyboard(on)
            }
        }
        SettingRow {
            title: qsTr("允许鼠标动作")
            description: qsTr("在起笔处单击和滚动，使用同一份授权。关闭后这些动作不执行。")
            body: Flow {
                width: parent.width
                spacing: 8
                Text {
                    objectName: "inputState"
                    visible: text !== ""
                    width: Math.min(implicitWidth, parent.width)
                    text: page.editor.inputState
                    wrapMode: Text.Wrap
                    color: Theme.subtext
                    font.pixelSize: Theme.fontCaption
                }
                FlatButton {
                    dpr: page.dpr
                    text: qsTr("软件适配状况")
                    onClicked: page.editor.openInputSettings()
                }
            }
            ToggleSwitch {
                dpr: page.dpr
                checked: page.editor.pointer
                onToggled: (on) => page.editor.enablePointer(on)
            }
        }
        SettingRow {
            title: qsTr("触发手势的鼠标按键")]=] body "${body}")
    elseif(name STREQUAL "ActionPicker")
        string(REPLACE "例如 notepad.exe" "例如 org.kde.konsole" body "${body}")
        string(REPLACE "例如 ipconfig /all" "例如 konsole --workdir /" body "${body}")
        string(REPLACE "和在“运行”框（Win+R）里输入一样：程序、脚本或一条命令，可以带参数" "以当前用户启动程序。用双引号包住含空格的路径，{query} 须独占一个参数。" body "${body}")
        string(REPLACE "不显示窗口" "命令不弹终端，窗口由程序控制" body "${body}")
        string(REPLACE "runHidden = current.kind === \"run\" && flags.includes(\"hidden\")" "runHidden = false" body "${body}")
        string(REPLACE "以管理员身份运行" "不支持提权，仅以普通用户运行" body "${body}")
        string(REPLACE "id: option\n" "id: option\n                enabled: false\n                opacity: 0.55\n" body "${body}")
        string(REPLACE "runAdmin = current.kind === \"run\" && flags.includes(\"admin\")" "runAdmin = false" body "${body}")
    else()
        string(REPLACE "photoshop.exe" "org.kde.konsole" body "${body}")
        string(REPLACE "nameInput.text = \"\"" "nameInput.text = \"\"\n        unresolved = false" body "${body}")
        string(REPLACE "property var running:" "property bool unresolved: false\n    property var running:" body "${body}")
        string(REPLACE "if (name.length === 0)" "unresolved = !name.length\n        if (unresolved)" body "${body}")
        string(REPLACE "text: picker.running.length" "text: picker.unresolved ? qsTr(\"无法识别程序，请打开窗口后从列表选取\") : picker.running.length" body "${body}")
        string(REPLACE "picker.editor.normalizeProgram(nameInput.text).length" "nameInput.text.trim().length" body "${body}")
    endif()
    file(CONFIGURE OUTPUT "${copy}" CONTENT "${body}" @ONLY)
    list(REMOVE_ITEM own "${original}")
    list(APPEND own "${copy}")
endforeach()
winshun_window_qml(qml images OWN ${own}
    SHARED ToggleSwitch ToggleGlow InputBox CenteredNumber KeyCap HotkeyRecorder SettingsSection SettingsSectionLead SettingRow
           SettingRowMarks SettingRowTip PageTabs ScopeTabs ScopeTabSub ScopeTabPluginSub Chip SettingTextArea)
scale_qml(qml)
qt_add_executable(LinuxShunGesturesEditor ${editor}/EditorMain.cpp ${editor}/EditorLink.cpp ${editor}/EditorLink.h ${edit_sources}
    "${renamed}/src/app/HotkeyRule.h")
qt_add_qml_module(LinuxShunGesturesEditor URI LinuxShun VERSION 1.0 NO_IMPORT_SCAN NO_GENERATE_EXTRA_QMLDIRS
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/LinuxShun" QML_FILES ${qml} RESOURCES ${images})
target_link_libraries(LinuxShunGesturesEditor PRIVATE gesture_rules wscapture plugin_desktop gesture_grant -l:libudev.so.1)
winshun_phosphor(LinuxShunGesturesEditor)
winshun_recorder_keys(LinuxShunGesturesEditor)
brand_logo(LinuxShunGesturesEditor gestureBrand)
foreach(lang IN ITEMS en ru)
    set(ts "${editor}/i18n/gestures_${lang}.ts")
    set(qm "${generated}/gestures_${lang}.qm")
    add_custom_command(OUTPUT "${qm}" COMMAND "${repo}/build/deps/tools/usr/lib/qt6/bin/lrelease"
        "${ts}" -qm "${qm}" DEPENDS "${ts}" VERBATIM)
    list(APPEND translations "${qm}")
endforeach()
qt_add_resources(LinuxShunGesturesEditor gestureTranslations PREFIX /i18n BASE "${generated}" FILES ${translations})

# 同一套编辑器源码和界面，换一个入口做加载与录键检查。
qt_add_executable(gesture_editor_check EditorCheck.cpp ${edit_sources} "${renamed}/src/app/HotkeyRule.h")
# 同一目录里只有一个目标能生成预编译规则。
qt_add_qml_module(gesture_editor_check URI LinuxShun VERSION 1.0 NO_IMPORT_SCAN NO_CACHEGEN NO_GENERATE_EXTRA_QMLDIRS
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/check/LinuxShun" QML_FILES ${qml} RESOURCES ${images})
target_link_libraries(gesture_editor_check PRIVATE gesture_rules wscapture plugin_desktop gesture_grant Qt6::Test -l:libudev.so.1)
winshun_phosphor(gesture_editor_check)
add_test(NAME gesture_editor_load COMMAND gesture_editor_check)
set_tests_properties(gesture_editor_load PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
