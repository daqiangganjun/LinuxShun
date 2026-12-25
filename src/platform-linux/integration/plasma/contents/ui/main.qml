import QtQuick
import QtQuick.Layouts
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.kirigami as Kirigami
import org.kde.plasma.workspace.dbus as DBus
import org.kde.plasma.private.kicker as Kicker

PlasmoidItem {
    id: root
    SystemPalette { id: colors }
    readonly property bool vertical: Plasmoid.formFactor === PlasmaCore.Types.Vertical
    readonly property bool dark: Kirigami.ColorUtils.brightnessForColor(colors.window) === Kirigami.ColorUtils.Dark
    property var programs: []
    property string style: "box"
    property string problem: ""
    property string launcher: ""
    property string logo: ""
    readonly property int length: style === "icon" ? 44 : style === "label" ? 168 : 240
    preferredRepresentation: fullRepresentation
    Layout.minimumWidth: 32
    Layout.minimumHeight: 32
    Layout.preferredWidth: vertical ? 40 : length
    Layout.preferredHeight: vertical ? 44 : 40
    toolTipMainText: "LinuxShun"
    toolTipSubText: problem || "搜索文件和应用"
    Plasmoid.icon: "org.linuxshun.LinuxShun"

    function call(method, args, success) {
        DBus.SessionBus.asyncCall({service:"org.linuxshun.Search", path:"/Search",
            iface:"org.linuxshun.Search", member:method, arguments:args},
            reply => { root.problem = ""; if (success) success(reply.value) },
            () => root.problem = "无法连接 LinuxShun，请检查安装和会话服务。")
    }
    function refresh() {
        if (!owner.registered) { programs = []; return }
        call("PanelData", [], data => {
            const state = JSON.parse(data)
            programs = state.apps
            style = state.style
            launcher = state.launcher
            logo = state.logo || ""
        })
    }
    DBus.DBusServiceWatcher {
        id: owner
        busType: DBus.BusType.Session
        watchedService: "org.linuxshun.Search"
        onRegisteredChanged: root.refresh()
    }
    Kicker.ContainmentInterface { id: containment }
    Plasmoid.contextualActions: [
        PlasmaCore.Action {
            text: "把 LinuxShun 固定到任务栏"
            icon.name: "window-pin"
            enabled: root.launcher.length > 0
            onTriggered: containment.addLauncher(root, Kicker.ContainmentInterface.TaskManager, root.launcher)
        }
    ]
    Component.onCompleted: refresh()
    Plasmoid.onActivated: call("Open", [""])
    fullRepresentation: Rectangle {
        id: box
        readonly property int side: Math.max(18, Math.min(36, (root.vertical ? width : height) - 12))
        readonly property bool compact: root.vertical || root.style === "icon" || width < 104
        readonly property int count: compact ? 0 : Math.max(0, Math.min(root.programs.length, Math.floor((Math.min(root.length, width) - 108) / 28)))
        color: "transparent"
        activeFocusOnTab: true
        focus: true
        Keys.onPressed: event => {
            if (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier)) return
            if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.text.length > 0) {
                root.call("Open", [event.key === Qt.Key_Return || event.key === Qt.Key_Enter ? "" : event.text])
                event.accepted = true
            }
        }
        HoverHandler { id: hover; onHoveredChanged: if (hovered) root.refresh() }
        Rectangle {
            anchors.centerIn: parent
            width: box.compact ? box.side : Math.min(parent.width - 4, root.length)
            height: box.side
            radius: box.compact ? 4 : height / 2
            color: box.compact && !hover.hovered ? "transparent" : root.dark ? Qt.rgba(1,1,1,hover.hovered ? 0.11 : 0.06) : Qt.rgba(1,1,1,hover.hovered ? 0.82 : 0.6)
            border.color: box.compact ? "transparent" : root.dark ? Qt.rgba(1,1,1,0.09) : Qt.rgba(0,0,0,0.08)
            MouseArea {
                anchors.fill: parent
                onClicked: { box.forceActiveFocus(); root.call("Open", [""]) }
            }
            Kirigami.Icon {
                id: search
                source: root.logo || "org.linuxshun.LinuxShun"
                width: box.compact ? Math.min(24,box.side - 4) : 16; height: width
                x: box.compact ? (parent.width-width)/2 : 12
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                visible: !box.compact
                text: root.problem ? "重试" : "搜索"
                font.pixelSize: Math.min(14, box.side - 6)
                color: colors.windowText
                opacity: root.dark ? 0.66 : 0.60
                anchors.left: search.right
                anchors.leftMargin: 10
                anchors.verticalCenter: parent.verticalCenter
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                Repeater {
                    model: box.count
                    delegate: MouseArea {
                        required property int index
                        width: 28; height: box.side
                        hoverEnabled: true
                        onClicked: root.call("Launch", [root.programs[index].id])
                        Kirigami.Icon {
                            anchors.centerIn: parent
                            source: root.programs[index].icon
                            width: Math.min(20, box.side - 2); height: width
                            active: parent.containsMouse
                        }
                        PlasmaCore.ToolTipArea {
                            anchors.fill: parent
                            mainText: root.programs[parent.index].name
                        }
                    }
                }
            }
        }
    }
}
