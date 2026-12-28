pragma ComponentBehavior: Bound
import QtQuick
import LinuxShun
import LinuxShun.Desktop 1.0

// 软件适配状况 › 插件与接口：正在运行的插件和经主程序统一键鼠代理（linuxInput）的使用者。
SettingsSection {
    id: section
    tab: 1
    title: qsTr("插件与接口")
    glyph: "ph:shield-check"
    note: qsTr("正在运行的插件请求了哪些接口。键盘和鼠标经 LinuxShun 代办，关掉开关后它的请求会被拒绝。")

    readonly property var broker: typeof linuxInput !== "undefined" ? linuxInput : null

    // 插件和键鼠使用者按编号合成一行。
    readonly property var entries: {
        const clients = broker ? broker.clients : []
        const rows = Adaptation.plugins.map(plugin => Object.assign({ client: clients.find(c => c.id === plugin.id) ?? null }, plugin))
        for (const client of clients) {
            if (rows.some(row => row.id === client.id))
                continue
            const access = []
            if (client.keyboard)
                access.push({ name: "input:keyboard", title: qsTr("模拟按键"), level: "dangerous" })
            if (client.pointer)
                access.push({ name: "input:pointer", title: qsTr("模拟鼠标"), level: "dangerous" })
            rows.push({ id: client.id, name: client.name, official: client.official, pid: client.pid, access: access, client: client })
        }
        return rows
    }

    function when(value: var): string {
        const at = new Date(value)
        const today = at.toDateString() === new Date().toDateString()
        return Qt.formatDateTime(at, today ? "HH:mm" : "yyyy-MM-dd HH:mm")
    }
    function used(row: var): string {
        if (row.client && row.client.active)
            return qsTr("正在模拟键鼠")
        const input = row.client && row.client.lastUsed ? new Date(row.client.lastUsed).getTime() : 0
        const tool = row.lastUsed ? new Date(row.lastUsed).getTime() : 0
        if (!input && !tool)
            return qsTr("还没用过接口")
        return tool > input ? qsTr("最近使用：%1（%2）").arg(row.lastTitle).arg(when(tool))
                            : qsTr("最近模拟键鼠：%1").arg(when(input))
    }

    SettingRow {
        objectName: "adaptGrant"
        title: qsTr("键鼠授权")
        description: !section.broker ? qsTr("未连接：这里还没有统一的键鼠授权。") : section.broker.reason
        keywords: qsTr("模拟键鼠;模拟键盘;远程控制;授权;结束授权;插件;接口").split(";")

        Text {
            anchors.verticalCenter: parent.verticalCenter
            objectName: "adaptGrantState"
            readonly property string state: section.broker ? section.broker.state : ""
            text: state === "connected" ? qsTr("已授权") : state === "asking" ? qsTr("等待系统确认")
                : state === "lost" ? qsTr("授权已结束") : state === "locked" ? qsTr("锁屏中，暂停使用")
                : state === "unsupported" ? qsTr("不支持") : state === "off" ? qsTr("未授权") : qsTr("未连接")
            color: state === "connected" ? Theme.success : state === "lost" ? Theme.danger
                 : state === "off" || state === "asking" ? Theme.caution : Theme.subtext
            font.pixelSize: Theme.fontCaption
        }
        FlatButton {
            objectName: "adaptGrantButton"
            anchors.verticalCenter: parent.verticalCenter
            readonly property string state: section.broker ? section.broker.state : ""
            readonly property bool granted: state === "connected" || state === "locked"
            visible: granted || state === "off" || state === "lost"
            dpr: section.dpr
            text: granted ? qsTr("结束授权") : qsTr("授权")
            onClicked: granted ? section.broker.disconnectInput() : section.broker.connectInput()
        }
    }

    SettingRow {
        objectName: "adaptNoClients"
        shown: section.entries.length === 0
        title: qsTr("没有程序在使用")
    }

    Repeater {
        model: section.entries

        delegate: SettingRow {
            id: row

            required property var modelData

            objectName: "adaptClient-" + modelData.id
            title: modelData.name
            description: [modelData.pid > 0 ? qsTr("进程 %1").arg(modelData.pid) : "", section.used(modelData)]
                             .filter(text => text.length > 0).join(" · ")
            inner: modelData.access.map(access => access.title ?? "")

            body: PluginAccessTags {
                width: parent ? parent.width : 0
                dpr: section.dpr
                rows: row.modelData.access
                official: row.modelData.official
            }

            ToggleSwitch {
                objectName: "adaptAllow-" + row.modelData.id
                visible: row.modelData.client !== null
                dpr: section.dpr
                checked: row.modelData.client?.allowed ?? false
                Accessible.name: qsTr("允许 %1 模拟键鼠").arg(row.modelData.name)
                onToggled: (on) => section.broker.setAllowed(row.modelData.id, on)
            }
        }
    }
}
