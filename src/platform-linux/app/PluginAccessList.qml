pragma ComponentBehavior: Bound
import QtQuick
import LinuxShun

// 确认框里的接口清单：短名称、能做什么、能拿到什么、拦不拦得住。高危的排在前面（C++ 排好）并加底色。
Column {
    id: list

    property var rows: []
    property var newNames: []
    property bool more: false
    property real dpr: Screen.devicePixelRatio

    spacing: 2

    Text {
        objectName: "accessNothing"
        visible: !(list.rows ?? []).some(row => !!row.title)
        width: parent.width
        leftPadding: 8
        topPadding: 5
        bottomPadding: 5
        text: qsTr("不请求任何接口")
        color: Theme.text
        font.pixelSize: Theme.fontCaption
        font.weight: Theme.fontStrong
    }

    Repeater {
        model: list.rows ?? []

        delegate: Rectangle {
            id: entry

            required property var modelData
            readonly property bool named: !!modelData.title
            readonly property bool dangerous: modelData.level === "dangerous"
            readonly property bool isNew: list.more && (list.newNames ?? []).indexOf(modelData.name) >= 0

            objectName: "accessRow-" + (modelData.name ?? "")
            width: list.width
            height: Theme.snapUp(column.implicitHeight + 10, list.dpr)
            radius: Theme.smallRadius
            color: dangerous ? Qt.alpha(Theme.danger, Theme.dark ? 0.14 : 0.07) : "transparent"

            Column {
                id: column
                x: 8
                y: 5
                width: parent.width - 16
                spacing: 2

                Flow {
                    width: parent.width
                    spacing: 6

                    Text {
                        width: Math.min(implicitWidth, parent.width)
                        height: Math.max(20, implicitHeight)
                        verticalAlignment: Text.AlignVCenter
                        text: entry.named ? entry.modelData.title : entry.modelData.text
                        textFormat: Text.PlainText
                        color: Theme.text
                        font.pixelSize: Theme.fontCaption
                        font.weight: entry.named ? Theme.fontStrong : Font.Normal
                        wrapMode: Text.Wrap
                    }
                    Tag {
                        anchors.verticalCenter: undefined
                        visible: entry.dangerous || entry.modelData.level === "sensitive"
                        dpr: list.dpr
                        tone: entry.dangerous ? "danger" : "caution"
                        text: entry.dangerous ? qsTr("高危") : qsTr("敏感")
                    }
                    Tag {
                        anchors.verticalCenter: undefined
                        visible: entry.named || !entry.modelData.enforced
                        dpr: list.dpr
                        tone: entry.modelData.enforced ? "success" : "quiet"
                        text: entry.modelData.enforced ? qsTr("能拦住") : entry.modelData.tag || qsTr("仅声明")
                    }
                    Tag {
                        anchors.verticalCenter: undefined
                        visible: entry.isNew
                        dpr: list.dpr
                        text: qsTr("新增")
                    }
                }
                Text {
                    visible: text.length > 0
                    width: parent.width
                    text: entry.named ? qsTr("能做什么：%1").arg(entry.modelData.action) + "\n"
                                        + qsTr("能拿到什么：%1").arg(entry.modelData.data)
                                        + (entry.modelData.note.length > 0 ? "\n" + entry.modelData.note : "")
                                      : entry.modelData.note
                    textFormat: Text.PlainText
                    color: Theme.subtext
                    font.pixelSize: Theme.fontCaption
                    wrapMode: Text.Wrap
                    lineHeight: 1.15
                }
            }
        }
    }
}
