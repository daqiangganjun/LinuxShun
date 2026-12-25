// 只在虚拟 KWin 中记录合成器实际摆放的矩形。Wayland 客户端不知道自己的全局坐标。
function rect(r) {
    return [r.x, r.y, r.width, r.height]
}
function observe(w) {
    const name = String(w.resourceName)
    if (!/^WinShun/.test(name) || w.windowType !== 0)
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
workspace.windowAdded.connect(observe)
workspace.windowRemoved.connect(w => print("LSCLOSED", String(w.internalId)))
workspace.windowActivated.connect(w => print("LSACTIVE", w ? w.pid + (w.transient ? " transient" : "") : "none"))
workspace.windowList().forEach(observe)
print("LSWATCH ready")
