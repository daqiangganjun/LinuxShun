import QtQuick
import LinuxShun

// 清单点名要读的个人文件夹。只开放勾选的，默认都不勾。
Rectangle {
    id: choices

    required property var folders // [{key, title, path, chosen, isNew, problem}]
    property var chosen: []
    property bool marksNew: false
    signal picked(var keys)

    function toggle(key) {
        picked(chosen.indexOf(key) >= 0 ? chosen.filter(k => k !== key) : chosen.concat(key))
    }

    height: list.implicitHeight + 20
    radius: Theme.cardRadius
    color: "transparent"
    border.width: 1
    border.color: Theme.caution

    Column {
        id: list
        x: 12
        y: 10
        width: parent.width - 24
        spacing: 6

        Text {
            width: parent.width
            text: qsTr("它想读取下面的个人文件夹。只开放勾选的，只能读，不能改。不勾也能打开插件，以后可以在插件卡片上更改。")
            color: Theme.text
            font.pixelSize: Theme.fontCaption
            font.weight: Theme.fontStrong
            wrapMode: Text.Wrap
            lineHeight: 1.15
        }

        Repeater {
            model: choices.folders

            delegate: Item {
                id: row

                required property var modelData
                readonly property bool on: choices.chosen.indexOf(modelData.key) >= 0

                objectName: "pluginFolder-" + modelData.key
                width: parent.width
                height: words.implicitHeight + 8
                enabled: modelData.problem.length === 0
                opacity: enabled ? 1 : 0.5
                activeFocusOnTab: true
                Accessible.role: Accessible.CheckBox
                Accessible.name: words.text
                Accessible.checkable: true
                Accessible.checked: on
                Accessible.onPressAction: choices.toggle(modelData.key)
                Keys.onSpacePressed: choices.toggle(modelData.key)

                Rectangle {
                    x: 2
                    y: 5
                    width: 18
                    height: 18
                    radius: Theme.smallControlRadius
                    color: row.on ? Theme.accentFill : "transparent"
                    border.width: row.activeFocus ? 2 : 1
                    border.color: row.on || row.activeFocus ? Theme.accentFill : Theme.controlBorder

                    Glyph {
                        anchors.centerIn: parent
                        visible: row.on
                        iconName: "check"
                        size: 14
                        color: Theme.accentText
                    }
                }
                Text {
                    id: words
                    x: 32
                    y: 4
                    width: parent.width - x
                    text: qsTr("读取%1").arg(row.modelData.title) + (row.modelData.isNew && choices.marksNew ? qsTr("（新增）") : "") + "  " + row.modelData.path
                          + (row.modelData.problem.length > 0 ? qsTr("（不能开放：%1）").arg(row.modelData.problem) : "")
                    textFormat: Text.PlainText
                    color: row.modelData.isNew && choices.marksNew ? Theme.accent : Theme.text
                    font.pixelSize: Theme.fontCaption
                    wrapMode: Text.Wrap
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: choices.toggle(row.modelData.key)
                }
            }
        }
    }
}
