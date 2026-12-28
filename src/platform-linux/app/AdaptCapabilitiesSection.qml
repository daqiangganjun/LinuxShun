pragma ComponentBehavior: Bound
import QtQuick
import LinuxShun
import LinuxShun.Desktop 1.0

// 软件适配状况 › 系统连接状态：一项桌面能力一行。
SettingsSection {
    id: section
    tab: 1
    title: qsTr("系统连接状态")
    glyph: "ph:plugs-connected"
    note: qsTr("LinuxShun 的各项功能经这些接口和桌面打交道。")

    // 统一键鼠代理；没有时模拟键鼠一行只看后端。
    readonly property var broker: typeof linuxInput !== "undefined" ? linuxInput : null

    Repeater {
        model: Adaptation.capabilities

        delegate: SettingRow {
            id: row

            required property var modelData
            // 模拟键鼠以代理的授权状态为准。
            readonly property bool brokered: modelData.id === "input" && section.broker !== null
                                             && (modelData.state === "ready" || modelData.state === "needs-consent")
            readonly property string state: !brokered ? modelData.state
                : section.broker.state === "connected" || section.broker.state === "locked" ? "ready"
                : section.broker.state === "unsupported" ? "unsupported"
                : section.broker.state === "lost" ? "failed" : "needs-consent"
            readonly property string stateText: !brokered ? modelData.stateText
                : state === "ready" ? qsTr("已连接") : state === "unsupported" ? qsTr("不支持")
                : state === "failed" ? qsTr("出错") : qsTr("需要授权")
            readonly property string reason: brokered && section.broker.reason.length > 0 ? section.broker.reason : modelData.reason
            // 能做什么：授权，或去对应的设置页。
            readonly property var action: {
                const id = modelData.id
                if (brokered && (section.broker.state === "off" || section.broker.state === "lost"))
                    return { text: qsTr("授权"), page: "" }
                if (modelData.state === "unsupported" && id !== "hotkeys")
                    return null
                return id === "hotkeys" ? { text: qsTr("快捷键设置"), page: "keys" }
                     : id === "clipboard" ? { text: qsTr("剪贴板设置"), page: "clipboard" }
                     : id === "files" ? { text: qsTr("系统整合"), page: "integration" }
                     : null
            }

            objectName: "adaptCapability-" + modelData.id
            title: modelData.name
            description: [reason, modelData.backend.length > 0 ? qsTr("后端：%1").arg(modelData.backend) : ""]
                             .filter(text => text.length > 0).join("\n")
            keywords: qsTr("连接状态;能力;授权;权限;后端").split(";")

            Text {
                anchors.verticalCenter: parent.verticalCenter
                objectName: "adaptState-" + row.modelData.id
                text: row.stateText
                color: row.state === "ready" ? Theme.success : row.state === "needs-consent" ? Theme.caution
                     : row.state === "failed" ? Theme.danger : Theme.subtext
                font.pixelSize: Theme.fontCaption
            }
            FlatButton {
                objectName: "adaptAction-" + row.modelData.id
                anchors.verticalCenter: parent.verticalCenter
                visible: row.action !== null
                dpr: section.dpr
                text: row.action ? row.action.text : ""
                onClicked: {
                    if (row.action.page.length === 0)
                        section.broker.connectInput()
                    else
                        section.column.openPage(row.action.page, row.action.page === "integration" ? 1 : undefined)
                }
            }
        }
    }
}
