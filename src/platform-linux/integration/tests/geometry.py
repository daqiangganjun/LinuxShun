"""用虚拟合成器的坐标校验安装前缀下的窗口。"""
import json
import math
from pathlib import Path
import sys


def windows(log, live):
    result = {}
    ready = False
    for line in log.read_text(errors="replace").splitlines():
        if "LSWATCH ready" in line:
            ready = True
        if "LSFRAME " in line:
            item = json.loads(line.split("LSFRAME ", 1)[1])
            old = result.get(item["id"])
            item["first"] = old["first"] if old else item["frame"]
            result[item["id"]] = item
        if live and "LSCLOSED " in line:
            result.pop(line.split("LSCLOSED ", 1)[1], None)
    assert ready, "KWin geometry monitor did not start"
    return list(result.values())


def bounds(item):
    x, y, w, h = item["frame"]
    l, t, width, height = item["area"]
    mw, mh = item["min"]
    assert w >= min(width, max(1, mw)) and h >= min(height, max(1, mh)), item
    assert x >= l and y >= t and x+w <= l+width and y+h <= t+height, item


def check(item, kind, screen=None, width=1100, height=700, center=.5, top=.1):
    bounds(item)
    l, t, aw, ah = item["area"]
    x, y, w, h = item["frame"]
    if screen:
        assert item["screen"] == screen, item
    if kind == "panel":
        width = min(aw, max(640, min(int(width), aw-40)))
        height = min(ah, max(360, min(int(height), ah-40)))
        x0 = min(l+aw-width, max(l, math.floor(l+aw*float(center)-width/2+.5)))
        y0 = min(t+ah-height, max(t, math.floor(t+ah*float(top)+.5)))
        expected = [x0, y0, width, height]
    elif kind == "full":
        expected = item["area"]
    elif kind == "box":
        width = min(aw-16, 760)
        expected = [l+round((aw-width)/2), t+min(ah-h, round(ah*.2)), width, h]
    elif kind == "ocr":
        assert w >= min(400, aw) and h >= min(128, ah), item
        expected = [l+(aw-w)//2, t+(ah-h)//2, w, h]
    else:
        raise ValueError(kind)
    assert all(abs(a-b) <= 1 for a, b in zip(item["frame"], expected)), (kind, expected, item)
    print("KWin placement", kind, item["screen"], item["frame"], "work area", item["area"])


if __name__ == "__main__":
    path, kind, *args = sys.argv[1:]
    items = windows(Path(path), kind != "audit")
    translate = kind == "translate"
    if translate:
        kind = "ocr"
    if kind == "audit":
        # 对话框旁的搜索条和主搜索框同层，大小另有规则。
        bar = (Path(path).parent/"dialog-search-bar").exists()
        for item in items:
            # 还没画出内容就关掉的窗口，合成器只报过 0x0，用户看不见。
            if item["frame"][2:] == [0, 0] and item["first"][2:] == [0, 0]:
                continue
            bounds(item)
            if not bar and item["name"] == "linuxshun" and item["layer"] == 3:
                _, _, w, h = item["frame"]
                _, _, aw, ah = item["area"]
                assert w >= min(640, aw) and h >= min(80, ah), item
                if w == min(760, aw-16):
                    check(item, "box")
                else:
                    assert h >= min(360, ah), item
        print("Checked installed window bounds:", len(items))
    else:
        candidates = [item for item in items if (item["name"], item["layer"]) ==
                      ({"ocr": ("LinuxShunCapture", 9), "at": ("linuxshun", 9)}.get(kind, ("linuxshun", 3)))]
        assert candidates, (kind, items)
        item = candidates[-1]
        if kind == "at":
            bounds(item)
            assert all(abs(a-int(b)) <= 8 for a, b in zip(item["frame"], args)), (args, item)
            print("KWin placement", item["frame"], "expected at", args)
            sys.exit(0)
        if args and args[-1] == "first":
            args.pop()
            check(dict(item, frame=item["first"]), kind, *args)
        check(item, kind, *args)
        if translate:
            x, y = item["frame"][:2]
            print(f"click-{x+132}-{y+25}")
