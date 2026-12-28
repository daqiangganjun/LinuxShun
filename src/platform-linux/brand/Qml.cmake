# 主程序 QML 的品牌改动。save_qml 落盘前调用 brand_qml()，沿用 LinuxSources.cmake 的 adapt。
# 捐赠和指向原作者服务的入口保留外观、灰显且没有任何动作。
macro(brand_qml)
    get_filename_component(brand_name "${source}" NAME)
    if(brand_name STREQUAL "DonateButton.qml")
        adapt("readonly property bool hovered: area.containsMouse" "readonly property bool hovered: false")
        adapt("readonly property bool lively: area.containsMouse && SystemTheme.animations" "readonly property bool lively: false")
        adapt([=[area.pressed ? "#B8224F" : area.containsMouse ? "#CC285A" : "#DB2E62"]=] [=["#8A8A8A"]=])
        adapt([=[color: "#A3284D"]=] [=[color: "#6E6E6E"]=])
        adapt("        id: body\n" "        id: body\n        opacity: 0.55\n")
        adapt("    Accessible.onPressAction: button.clicked()\n" "")
        adapt("        onClicked: button.clicked()\n" "")
    elseif(brand_name STREQUAL "DonateSideKey.qml")
        adapt("readonly property bool hovered: area.containsMouse" "readonly property bool hovered: false\n    opacity: 0.45")
        adapt("    Accessible.name: tip\n    Accessible.onPressAction: key.clicked()\n" "    Accessible.name: qsTr(\"LinuxShun 不接收捐赠\")\n")
        adapt("        onClicked: key.clicked()\n" "")
        adapt("text: key.tip" "text: qsTr(\"LinuxShun 不接收捐赠\")")
    elseif(brand_name STREQUAL "Gleaning.qml")
        adapt([=[authorName: "LingCore"]=] "authorName: \"${BRAND_AUTHOR}\"")
        adapt([=[authorMotto: qsTr("努力，奋斗")]=] [=[authorMotto: ""]=])
        adapt([=[authorUrl: ""]=] "authorUrl: \"${BRAND_REPOSITORY}\"")
        adapt([=["https://lcstp.com/projects/winshun/feedback"]=] "\"${BRAND_REPOSITORY}/issues\"")
        adapt([=["qrc:/qt/qml/LinuxShun/gleaning/wechat-reward.png"]=] [=[""]=])
        adapt([=["https://afdian.com/a/lingcore"]=] [=["about:blank"]=])
        adapt([=[siteUrl: "https://lcstp.com"]=] [=[siteUrl: ""]=])
        adapt("readonly property var thanks: [" "readonly property var thanks: []\n    readonly property var upstreamThanks: [")
        adapt([=[url: "https://github.com/LingCore/WinShun",
            icon: "qrc:/qt/qml/LinuxShun/gleaning/linuxshun.png"]=] "url: \"${BRAND_REPOSITORY}\",\n            icon: \"qrc:/branding/logo.png\"")
        # 原作者的其他作品不能列在本移植的作者名下。
        string(REGEX REPLACE ",[ \n]*{[ \n]*id: \"macshun\".*macshun[.]png\"[ \n]*}" "" body "${body}")
        adapt("return works.filter(w => w.id !== thisApp && !seen.includes(w.id)).map(w => w.id)" "return []")
    elseif(brand_name STREQUAL "GleaningPage.qml")
        adapt([=[            AuthorAvatar {
                id: avatar
                y: 22 + Math.max(0, (authorInfo.implicitHeight - size) / 2) // the motto is large: keep both centred
                size: 70
            }]=] [=[            Image {
                id: avatar
                readonly property real size: 70
                y: 22 + Math.max(0, (authorInfo.implicitHeight - size) / 2)
                width: size
                height: size
                sourceSize: Qt.size(Math.round(size * Screen.devicePixelRatio), Math.round(size * Screen.devicePixelRatio))
                source: Theme.dark ? "qrc:/branding/256-dark.png" : "qrc:/branding/256.png"
            }]=])
        adapt("                    text: Gleaning.authorMotto\n" "                    text: Gleaning.authorMotto\n                    visible: text.length > 0\n")
        adapt("                    visible: !!Gleaning.qqGroup\n" "                    visible: !!Gleaning.qqGroup\n                    opacity: 0.45\n")
        adapt([=[                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: qqCard.opened ? qqCard.close() : qqCard.open()
                    }]=] [=[                        hoverEnabled: true
                    }
                    HoverTip {
                        target: qqArea.containsMouse ? qqButton : null
                        text: qsTr("这是原作者的 QQ 群，LinuxShun 不提供这个入口")
                        dpr: Screen.devicePixelRatio
                    }]=])
    elseif(brand_name STREQUAL "SettingsWindow.qml")
        adapt("            // </page general>" [=[            SettingsSection {
                page: window.generalPage
                width: parent.width
                title: qsTr("关于")
                glyph: "\uE946"
                note: qsTr("LinuxShun fork 自 WinShun（作者 LingCore，MIT 许可证），感谢原作者。这是非官方移植。")

                SettingRow {
                    objectName: "aboutRow"
                    title: "@BRAND_NAME@"
                    description: qsTr("作者 %1").arg("@BRAND_AUTHOR@")

                    FlatButton {
                        dpr: window.dpr
                        text: qsTr("项目主页与反馈")
                        onClicked: window.editor.openUrl("@BRAND_REPOSITORY@")
                    }
                    FlatButton {
                        dpr: window.dpr
                        text: qsTr("原项目 WinShun")
                        onClicked: window.editor.openUrl("@BRAND_UPSTREAM@")
                    }
                }
            }
            // </page general>]=])
        foreach(key IN ITEMS NAME AUTHOR REPOSITORY UPSTREAM)
            string(REPLACE "@BRAND_${key}@" "${BRAND_${key}}" body "${body}")
        endforeach()
    endif()
endmacro()
