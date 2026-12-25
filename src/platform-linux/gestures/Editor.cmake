set(PROJECT_SOURCE_DIR "${repo}")
file(GLOB own CONFIGURE_DEPENDS "${editor}/qml/*.qml")
list(APPEND own "${src}/capture-plugin/qml/SettingsSearch.qml" "${CMAKE_CURRENT_SOURCE_DIR}/VolumeStepRow.qml")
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
            title: qsTr("手势鼠标")
            description: qsTr("只接管选中的纯鼠标。登录后首次使用需要管理员授权。要恢复普通鼠标，按 Ctrl+Alt+Shift+F12。")
            body: Flow {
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
                    onClicked: page.editor.retryMouse()
                }
            }
        }
        SettingRow {
            title: qsTr("允许手势按键")
            description: qsTr("用远程桌面门户授权键盘。未授权时，按键类动作会提示原因。")
            ToggleSwitch {
                dpr: page.dpr
                checked: page.editor.keyboard
                onToggled: (on) => page.editor.enableKeyboard(on)
            }
        }
        SettingRow {
            title: qsTr("允许鼠标动作")
            description: qsTr("单独授权远程桌面门户，允许在起笔位置模拟单击与滚轮，然后还原指针。")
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
qt_add_executable(WinShunGesturesEditor ${editor}/EditorMain.cpp ${editor}/EditorLink.cpp ${editor}/EditorLink.h ${edit_sources}
    "${repo}/src/app/HotkeyRule.h")
qt_add_qml_module(WinShunGesturesEditor URI WinShun VERSION 1.0 NO_IMPORT_SCAN NO_CACHEGEN NO_GENERATE_EXTRA_QMLDIRS
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/WinShun" QML_FILES ${qml} RESOURCES ${images})
target_link_libraries(WinShunGesturesEditor PRIVATE gesture_rules wscapture plugin_desktop -l:libudev.so.1)
winshun_phosphor(WinShunGesturesEditor)
winshun_recorder_keys(WinShunGesturesEditor)
qt_add_resources(WinShunGesturesEditor gestureBrand PREFIX /branding BASE "${repo}/resources" FILES "${repo}/resources/logo.svg")
foreach(lang IN ITEMS en ru)
    set(ts "${editor}/i18n/gestures_${lang}.ts")
    set(qm "${generated}/gestures_${lang}.qm")
    add_custom_command(OUTPUT "${qm}" COMMAND "${repo}/build/deps/tools/usr/lib/qt6/bin/lrelease"
        "${ts}" -qm "${qm}" DEPENDS "${ts}" VERBATIM)
    list(APPEND translations "${qm}")
endforeach()
qt_add_resources(WinShunGesturesEditor gestureTranslations PREFIX /i18n BASE "${generated}" FILES ${translations})

# 同一套编辑器源码和界面，换一个入口做加载与录键检查。
qt_add_executable(gesture_editor_check EditorCheck.cpp ${edit_sources} "${repo}/src/app/HotkeyRule.h")
qt_add_qml_module(gesture_editor_check URI WinShun VERSION 1.0 NO_IMPORT_SCAN NO_CACHEGEN NO_GENERATE_EXTRA_QMLDIRS
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/check/WinShun" QML_FILES ${qml} RESOURCES ${images})
target_link_libraries(gesture_editor_check PRIVATE gesture_rules wscapture plugin_desktop Qt6::Test -l:libudev.so.1)
winshun_phosphor(gesture_editor_check)
add_test(NAME gesture_editor_load COMMAND gesture_editor_check)
set_tests_properties(gesture_editor_load PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
