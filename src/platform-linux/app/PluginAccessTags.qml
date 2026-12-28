pragma ComponentBehavior: Bound
import QtQuick
import LinuxShun

// 插件请求的接口，短名称标签；高危、敏感的醒目。official 有值时前面多一个官方或非官方。
Flow {
    id: tags

    property var rows: []
    property var official: undefined
    property real dpr: Screen.devicePixelRatio
    readonly property var named: (rows ?? []).filter(row => !!row.title)

    spacing: 6
    visible: named.length > 0 || official !== undefined

    Tag {
        anchors.verticalCenter: undefined
        visible: tags.official !== undefined
        dpr: tags.dpr
        tone: tags.official === true ? "success" : "caution"
        text: tags.official === true ? qsTr("官方") : qsTr("非官方")
    }
    Repeater {
        model: tags.named

        delegate: Tag {
            required property var modelData
            anchors.verticalCenter: undefined
            objectName: "accessTag-" + (modelData.name ?? "")
            dpr: tags.dpr
            tone: modelData.level === "dangerous" ? "danger" : "quiet"
            text: modelData.title
        }
    }
}
