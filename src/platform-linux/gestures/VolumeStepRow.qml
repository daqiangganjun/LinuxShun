import QtQuick

// 紧挨“亮度调节步长”，控件与它相同。0 为跟随系统：发送系统音量键，与不设置时一致。
SettingRow {
    id: row

    required property var editor
    readonly property int step: editor.volumeStep
    // 从“跟随系统”开始微调时，以 KDE 默认的 5% 起步。
    function nudge(delta) {
        editor.volumeStep = Math.max(1, Math.min(25, (step || 5) + delta))
    }

    title: qsTr("音量调节步长")
    description: qsTr("每次“音量加”或“音量减”调整的百分比（1%–25%），滚轮也可微调。默认跟随系统")

    Row {
        spacing: 6

        FlatButton {
            objectName: "volumeStepSystem"
            dpr: row.dpr
            implicitHeight: 28
            fontSize: Theme.fontCaption
            highlighted: row.step === 0
            text: qsTr("跟随系统")
            onClicked: row.editor.volumeStep = 0
        }
        Repeater {
            model: [2, 5, 10]
            delegate: FlatButton {
                required property int modelData
                objectName: "volumePreset_" + modelData
                dpr: row.dpr
                implicitHeight: 28
                fontSize: Theme.fontCaption
                highlighted: row.step === modelData
                text: modelData + "%"
                onClicked: row.editor.volumeStep = modelData
            }
        }
        Row {
            spacing: 2
            FlatButton {
                objectName: "volumeStepMinus"
                dpr: row.dpr
                implicitWidth: 28
                implicitHeight: 28
                glyph: "ph:minus"
                glyphSize: 13
                enabled: row.step !== 1
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("减小音量步长")
                onClicked: row.nudge(-1)
            }
            Item {
                width: 44
                height: 28
                Text {
                    anchors.centerIn: parent
                    text: row.step ? row.step + "%" : "—"
                    color: Theme.text
                    font.pixelSize: Theme.fontCaption
                    font.weight: Theme.fontStrong
                }
                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.NoButton
                    onWheel: (wheel) => {
                        const delta = wheel.angleDelta.y > 0 ? 1 : wheel.angleDelta.y < 0 ? -1 : 0
                        if (delta !== 0)
                            row.nudge(delta)
                        wheel.accepted = true
                    }
                }
            }
            FlatButton {
                objectName: "volumeStepPlus"
                dpr: row.dpr
                implicitWidth: 28
                implicitHeight: 28
                glyph: "ph:plus"
                glyphSize: 13
                enabled: row.step < 25
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("增大音量步长")
                onClicked: row.nudge(1)
            }
        }
    }
}
