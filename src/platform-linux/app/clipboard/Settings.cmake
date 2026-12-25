adapt("用 Win+V 打开，代替 Windows 自带的剪贴板" "用 Win+V 打开，代替 Plasma 自带的剪贴板")
adapt("Windows 的表情面板改用 Win+. 打开" "将 Meta+V 从 Plasma 剪贴板转给 Win顺，关闭或退出时恢复原绑定")
adapt("没能修改 Windows 的设置，Win+V 仍是 Windows 自带的剪贴板" "无法接管 Meta+V，请检查 KDE 快捷键冲突和数据目录权限")
adapt("没能修改 Windows 的设置，Win+V 仍被禁用" "无法恢复 Meta+V，请检查 KDE 快捷键是否已被修改或占用")
adapt("给密码管理器、外部截图工具等再加一层保险" "按复制时的前台应用标识过滤。后台写入和转发可能无法识别来源。")
adapt("输入程序文件名，例如 KeePass.exe" "输入应用标识，例如 org.keepassxc.KeePassXC")
adapt("输入程序文件名，例如 Xshell.exe" "输入应用标识，例如 org.kde.konsole")
adapt("已内置支持 Xshell、MobaXterm / MoTTY、PuTTY、mintty 等终端；其他在粘贴时出现乱码的终端可添在这里" "Konsole 等终端默认用 Ctrl+Shift+V，列出的程序改用 Shift+Insert")
adapt([=[title: qsTr("粘贴到以管理员身份运行的程序")]=] [=[title: qsTr("粘贴回原窗口")
                    readonly property var keyboard: typeof linuxPaste === "undefined" ? null : linuxPaste
                    id: linuxKeyboardRow]=])
adapt([=[description: qsTr("由索引服务代按粘贴键；关闭后只复制，要自己按 Ctrl+V")]=] [=[description: keyboard && keyboard.problem ? keyboard.problem : qsTr("Wayland 不让程序直接按键，要系统授权。KDE 的授权窗口叫“远程控制”，这里只在本机按 Ctrl+V，别人连不进来。不授权时只复制，自己按 Ctrl+V。")]=])
string(REGEX REPLACE "tip: qsTr\\(\"Win顺 以普通权限运行，Windows 不让它向管理员程序发按键。[^\"]+\"\\)" "tip: qsTr(\"系统可记住授权。只有原窗口回到前台，才会发送粘贴键。\")" body "${body}")
adapt("checked: window.editor.clipboardPasteElevated" [=[objectName: "pasteKeyboard"
                        enabled: !!linuxKeyboardRow.keyboard && !linuxKeyboardRow.keyboard.busy
                        checked: !!linuxKeyboardRow.keyboard && linuxKeyboardRow.keyboard.available]=])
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
adapt("还给 Windows" "归还快捷键")
adapt("任务栏会闪一下，打开的文件夹窗口会关闭" "请在 KDE 快捷键设置中检查原绑定")
