# 遮罩的出现和消失：先原样显示冻结画面，压暗层淡入；关闭时只留压暗层淡出。
set(overlay "${plugin}/qml/CaptureOverlay.qml")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${overlay}")
file(READ "${overlay}" faded)
function(refade before after)
    string(REPLACE "${before}" "${after}" result "${faded}")
    if(result STREQUAL faded)
        message(FATAL_ERROR "Review overlay fade: ${before}")
    endif()
    set(faded "${result}" PARENT_SCOPE)
endfunction()
set(rest "    Item { anchors.fill: parent; opacity: overlay.held ? 0 : 1\n")
# 底色常为透明：冻结画面盖满整个窗口。中途由不透明改透明时合成器仍按不透明处理，淡出会越叠越黑。
refade([=[    color: "black"
    title: qsTr("截图")
]=] [=[    color: "transparent"
    title: qsTr("截图")

    property var held: null // 关闭时定格的压暗层
    property real dim: 1
    function prepareShow(animate: bool) { dimAway.stop(); dimIn.stop(); held = null; dim = animate ? 0 : 1 }
    function fadeOut() {
        dimIn.stop()
        held = { shown: shown, clear: shade.clearHere, radius: shade.cornerRadius, dimmed: shade.visible }
        dimAway.start()
    }
    onFrameSwapped: if (dim === 0 && !held && !dimIn.running) dimIn.start()
    NumberAnimation { id: dimIn; target: overlay; property: "dim"; to: 1; duration: 130 }
    NumberAnimation { id: dimAway; target: overlay; property: "dim"; to: 0; duration: 100 }
]=])
refade("    readonly property rect shown: selectedHere ? selection : hover\n"
    "    readonly property rect shown: held ? held.shown : selectedHere ? selection : hover\n")
refade("    CaptureImage { // 1:1" "${rest}    CaptureImage { // 1:1")
refade("    Item { // outside the hover or selection" "    }\n\n    Item { // outside the hover or selection")
refade("readonly property bool clearHere: " "readonly property bool clearHere: overlay.held ? overlay.held.clear : ")
refade("readonly property real cornerRadius: " "readonly property real cornerRadius: overlay.held ? overlay.held.radius : ")
refade("        visible: overlay.screenModel.dimmed\n"
    "        visible: overlay.held ? overlay.held.dimmed : overlay.screenModel.dimmed\n        opacity: overlay.dim\n")
refade("    Item { // the window or control a click picks" "${rest}    Item { // the window or control a click picks")
string(APPEND faded "}\n") # 上一行打开的容器
string(REGEX REPLACE "\n}\n}\n$" "\n    }\n}\n" faded "${faded}")
set(copy "${CMAKE_CURRENT_BINARY_DIR}/qt610/CaptureOverlay.qml")
file(CONFIGURE OUTPUT "${copy}" CONTENT "${faded}" @ONLY)
list(REMOVE_ITEM sources "${overlay}")
list(APPEND sources "${copy}")
