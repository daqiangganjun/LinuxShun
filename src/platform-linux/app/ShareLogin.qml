import QtQuick
import LinuxShun

// 登录网络共享。Windows 上是系统的凭据窗口，Linux 没有通用的，因此画在设置窗口里。
Item {
    id: dialog
    objectName: "shareLogin"

    property string heading
    property string message
    property string problem
    property string warning // 密码会以明文传送
    property string saveProblem // 不能保存的原因，空为可以保存
    property alias user: userBox.text
    property alias password: passwordBox.text
    property bool save: saveProblem.length === 0
    readonly property real dpr: Screen.devicePixelRatio

    property bool done: false // 用户点了“登录”，否则为取消

    signal closed()

    function begin() { (user.length > 0 ? passwordBox : userBox).takeFocus() }
    function submit() {
        if (user.trim().length > 0) {
            done = true
            closed()
        } else
            userBox.takeFocus()
    }

    anchors.fill: parent
    z: 1000
    Keys.onEscapePressed: closed()

    Rectangle {
        anchors.fill: parent
        color: Theme.tok("scrim", Qt.rgba(0, 0, 0, Theme.dark ? 0.5 : 0.3))

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            hoverEnabled: true
            onWheel: wheel => wheel.accepted = true
        }
    }

    Item {
        id: card
        width: Math.min(440, dialog.width - 48)
        height: Theme.snapUp(fields.implicitHeight + 48, dialog.dpr)
        x: Theme.snap((dialog.width - width) / 2, dialog.dpr)
        y: Theme.snap((dialog.height - height) / 2, dialog.dpr)
        Accessible.role: Accessible.Dialog
        Accessible.name: dialog.heading

        Hook { // 与其他浮层同一个样式
            anchors.fill: parent
            part: Theme.menuFrame
            dpr: dialog.dpr
        }
        MouseArea { anchors.fill: parent }

        Column {
            id: fields
            x: 24
            y: 24
            width: parent.width - 48
            spacing: 12

            Text {
                width: parent.width
                text: dialog.heading
                textFormat: Text.PlainText
                color: Theme.text
                font.pixelSize: Theme.fontTitle
                font.weight: Theme.fontStrong
                wrapMode: Text.Wrap
            }
            Text {
                width: parent.width
                text: dialog.message
                textFormat: Text.PlainText
                color: Theme.subtext
                font.pixelSize: Theme.fontCaption
                wrapMode: Text.Wrap
                lineHeight: 1.15
            }
            Text {
                visible: text.length > 0
                width: parent.width
                text: dialog.problem
                textFormat: Text.PlainText
                color: Theme.danger
                font.pixelSize: Theme.fontCaption
                wrapMode: Text.Wrap
            }
            InputBox {
                id: userBox
                objectName: "shareLoginUser"
                dpr: dialog.dpr
                width: parent.width
                placeholder: qsTr("用户名（域账户写成 %1）").arg("DOMAIN\\user")
                Accessible.name: qsTr("用户名")
                onAccepted: passwordBox.takeFocus()
            }
            InputBox {
                id: passwordBox
                objectName: "shareLoginPassword"
                dpr: dialog.dpr
                width: parent.width
                placeholder: qsTr("密码")
                echoMode: TextInput.Password
                Accessible.name: qsTr("密码")
                onAccepted: dialog.submit()
            }
            Text {
                visible: text.length > 0
                width: parent.width
                text: dialog.warning
                textFormat: Text.PlainText
                color: Theme.caution
                font.pixelSize: Theme.fontCaption
                wrapMode: Text.Wrap
            }
            Item {
                width: parent.width
                height: Math.max(saveText.implicitHeight, saveSwitch.implicitHeight)

                Text {
                    id: saveText
                    anchors.left: parent.left
                    anchors.right: saveSwitch.left
                    anchors.rightMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    text: dialog.saveProblem.length > 0 ? dialog.saveProblem + " " + qsTr("只在本次运行期间有效。")
                                                        : qsTr("记住我的凭据，保存到系统密钥环")
                    textFormat: Text.PlainText
                    color: Theme.subtext
                    font.pixelSize: Theme.fontCaption
                    wrapMode: Text.Wrap
                }
                ToggleSwitch {
                    id: saveSwitch
                    objectName: "shareLoginSave"
                    dpr: dialog.dpr
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    enabled: dialog.saveProblem.length === 0
                    checked: dialog.save
                    Accessible.name: saveText.text
                    onToggled: on => dialog.save = on
                }
            }
            Row {
                anchors.right: parent.right
                spacing: 8

                FlatButton {
                    objectName: "shareLoginCancel"
                    dpr: dialog.dpr
                    text: qsTr("取消")
                    onClicked: dialog.closed()
                }
                FlatButton {
                    objectName: "shareLoginAccept"
                    dpr: dialog.dpr
                    highlighted: true
                    enabled: dialog.user.trim().length > 0
                    text: qsTr("登录")
                    onClicked: dialog.submit()
                }
            }
        }
    }
}
