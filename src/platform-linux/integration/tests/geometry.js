// 只在虚拟 KWin 中记录合成器实际摆放的矩形。Wayland 客户端不知道自己的全局坐标。
function rect(r) {
    return [r.x, r.y, r.width, r.height]
}
function observe(w) {
    const name = String(w.resourceName)
    // 截图一类的浮层是 dock 类型（2），桌面不给它播缩放动画。
    if (!/^linuxshun/i.test(name) || ![0, 2].includes(w.windowType))
        return
    const id = String(w.internalId)
    function record() {
        if (!w.output || w.hidden || w.layer === 0)
            return
        const area = workspace.clientArea(KWin.MaximizeArea, w)
        const min = w.minSize
        print("LSFRAME", JSON.stringify({id, name, layer: w.layer, screen: w.output.name,
            frame: rect(w.frameGeometry), area: rect(area), min: min ? [min.width, min.height] : [1, 1]}))
    }
    record()
    w.frameGeometryChanged.connect(record)
}
// 别的程序的对话框单独记，供核对搜索条贴着谁。
function observeDialog(w) {
    // 门户没有父窗口时的对话框算普通窗口。
    if (/^linuxshun/i.test(String(w.resourceName)) || (w.windowType !== 0 && !w.dialog))
        return
    function record() {
        if (w.output)
            print("DLGFRAME", JSON.stringify({name: String(w.resourceName), screen: w.output.name, frame: rect(w.frameGeometry)}))
    }
    record()
    w.frameGeometryChanged.connect(record)
}
workspace.windowAdded.connect(observeDialog)
workspace.windowAdded.connect(observe)
workspace.windowRemoved.connect(w => print("LSCLOSED", String(w.internalId)))
workspace.windowActivated.connect(w => print("LSACTIVE", w ? w.pid + (w.transient ? " transient" : "") : "none"))
workspace.windowList().forEach(observe)
workspace.windowList().forEach(observeDialog)
print("LSWATCH ready")
