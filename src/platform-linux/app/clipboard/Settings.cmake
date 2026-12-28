adapt([=[title: qsTr("粘贴到以管理员身份运行的程序")]=] [=[title: qsTr("粘贴回原窗口")
                    readonly property var keyboard: typeof linuxPaste === "undefined" ? null : linuxPaste
                    id: linuxKeyboardRow]=])
adapt([=[description: qsTr("由索引服务代按粘贴键；关闭后只复制，要自己按 Ctrl+V")]=] [=[description: keyboard && keyboard.problem ? keyboard.problem : qsTr("允许自动粘贴使用模拟键鼠授权。关闭后只复制，要自己按 Ctrl+V。")
                    body: Flow {
                        width: parent.width
                        spacing: 8
                        Text {
                            objectName: "pasteInputState"
                            text: typeof linuxInput === "undefined" ? "" : linuxInput.reason
                            width: Math.min(implicitWidth, parent.width)
                            wrapMode: Text.Wrap
                            color: Theme.subtext
                            font.pixelSize: Theme.fontCaption
                        }
                        FlatButton {
                            dpr: window.dpr
                            text: qsTr("软件适配状况")
                            onClicked: window.showPage(window.healthPage, 1)
                        }
                    }]=])
string(REGEX REPLACE "tip: qsTr\\(\"Win顺 以普通权限运行，Windows 不让它向管理员程序发按键。[^\"]+\"\\)" "tip: qsTr(\"系统可记住授权。只有原窗口回到前台，才会发送粘贴键。\")" body "${body}")
adapt("checked: window.editor.clipboardPasteElevated" [=[objectName: "pasteKeyboard"
                        enabled: !!linuxKeyboardRow.keyboard && !linuxKeyboardRow.keyboard.busy
                        checked: !!linuxKeyboardRow.keyboard && linuxKeyboardRow.keyboard.allowed]=])
adapt("onToggled: (on) => window.editor.clipboardPasteElevated = on" "onToggled: (on) => linuxKeyboardRow.keyboard.enable(on)")
adapt("                    id: clipboardShiftInsertRow" [=[                    title: qsTr("粘贴后恢复原剪贴板")
                    description: qsTr("仅恢复已读取的常用格式。粘贴期间有新复制时保留新内容。")
                    ToggleSwitch {
                        dpr: window.dpr
                        enabled: typeof linuxClips !== "undefined" && linuxClips.recording
                        checked: enabled && linuxClips.restoreAfterPaste
                        onToggled: (on) => linuxClips.setRestoresAfterPaste(on)
                    }
                }
                SettingRow {
                    id: clipboardShiftInsertRow]=])
