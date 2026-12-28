import QtQuick
import LinuxShun
import LinuxShun.Desktop 1.0

// 软件适配状况 › 系统
SettingsSection {
    id: section
    tab: 1
    title: qsTr("系统")
    glyph: "ph:desktop"

    SettingRow {
        objectName: "adaptVerdict"
        title: Adaptation.verdict
        description: Adaptation.summary
        keywords: qsTr("适配;兼容;支持情况;复制信息;compatibility").split(";")

        FlatButton {
            id: copyButton
            objectName: "adaptCopy"
            dpr: section.dpr
            text: copied.running ? qsTr("已复制") : qsTr("复制信息")
            glyph: "ph:copy"
            onClicked: {
                Adaptation.copy()
                copied.restart()
            }
            Timer {
                id: copied
                interval: 1500
            }
        }
    }

    SettingRow {
        objectName: "adaptSystem"
        title: qsTr("系统信息")
        inner: Adaptation.system.map(entry => entry.label + " " + entry.value)

        body: Column {
            width: parent ? parent.width : 0
            spacing: Theme.snap(6, section.dpr)

            Repeater {
                model: Adaptation.system

                delegate: Item {
                    id: line
                    required property var modelData
                    width: parent ? parent.width : 0
                    height: Theme.snapUp(Math.max(name.implicitHeight, value.implicitHeight), section.dpr)

                    Text {
                        id: name
                        width: Theme.snap(Math.min(150, line.width * 0.34), section.dpr)
                        text: line.modelData.label
                        color: Theme.subtext
                        font.pixelSize: Theme.fontCaption
                        wrapMode: Text.Wrap
                    }
                    Text {
                        id: value
                        anchors.left: name.right
                        anchors.leftMargin: 12
                        anchors.right: parent.right
                        text: line.modelData.value
                        textFormat: Text.PlainText
                        color: Theme.text
                        font.pixelSize: Theme.fontCaption
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }
}
