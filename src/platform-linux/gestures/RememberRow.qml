import QtQuick

// 紧挨“手势鼠标”。状态来自系统里的授权记录，不存进插件设置。
SettingRow {
    id: row

    required property var editor
    readonly property string note: editor.rememberNote !== "" ? editor.rememberNote
        : editor.rememberStale ? qsTr("记录里还有一份授权，但它不适用于当前鼠标或助手版本。") : ""

    title: qsTr("记住授权")
    description: qsTr("开启后，以后登录直接接管鼠标，不再输密码。只对当前用户、当前选中的这只鼠标、这个鼠标助手生效；本机其他以你身份运行的程序也因此能启动这个助手，读取和拦截这只鼠标的操作。开启时要管理员授权一次；关闭立即失效，不需要密码。换鼠标或换 USB 口后要重新开启；软件包升级沿用。")
    bodyShown: note !== ""
    body: Flow {
        width: parent.width
        spacing: 8
        visible: row.note !== ""
        Text {
            width: Math.min(implicitWidth, parent.width)
            text: row.note
            wrapMode: Text.Wrap
            color: Theme.subtext
            font.pixelSize: Theme.fontCaption
        }
        FlatButton {
            objectName: "rememberClear"
            dpr: row.dpr
            visible: row.editor.rememberStale
            enabled: !row.editor.rememberBusy
            text: qsTr("清除旧授权")
            onClicked: row.editor.setRemember(false)
        }
    }

    ToggleSwitch {
        objectName: "rememberToggle"
        dpr: row.dpr
        checked: row.editor.remembered
        busy: row.editor.rememberBusy
        enabled: !row.editor.rememberBusy && (checked || row.editor.canRemember)
        Accessible.role: Accessible.CheckBox
        Accessible.name: row.title
        onToggled: (on) => row.editor.setRemember(on)
    }
}
