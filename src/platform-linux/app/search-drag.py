import json
import os
import subprocess
import time

work = os.environ["WORK"]
app = os.environ["APP"]
device = subprocess.Popen([os.environ["NESTED_INPUT"], "script"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

# 只有合成器知道全局坐标，让它记录每次摆放和当时的指针位置。
with open(work + "/probe.js", "w") as script:
    script.write("""
function watch(w) {
    if (!/^linuxshun/i.test(String(w.resourceName))) return
    const id = String(w.internalId)
    const record = why => {
        const c = workspace.cursorPos, g = w.frameGeometry
        print("PROBE", JSON.stringify({why, id, out: w.output ? w.output.name : "",
            frame: [g.x, g.y, g.width, g.height], cursor: [c.x, c.y]}))
    }
    record("add")
    w.frameGeometryChanged.connect(() => record("geometry"))
    w.closed.connect(() => record("closed"))
}
workspace.windowAdded.connect(watch)
workspace.windowList().forEach(watch)
""")


def busctl(*args):
    return subprocess.run(["busctl", "--user", "call", "org.kde.KWin", *args], check=True,
                          capture_output=True, text=True).stdout


loaded = busctl("/Scripting", "org.kde.kwin.Scripting", "loadScript", "ss", work + "/probe.js", "search-drag")
busctl("/Scripting/Script" + loaded.split()[1], "org.kde.kwin.Script", "run")


def send(line):
    device.stdin.write(line + "\n")
    device.stdin.flush()
    assert device.stdout.readline().strip() == "ok", line


def windows():
    state = {}
    for line in open(work + "/kwin.log", errors="replace"):
        at = line.find("PROBE ")
        if at < 0:
            continue
        event = json.loads(line[at + 6:])
        if event["why"] == "closed":
            state.pop(event["id"], None)
        else:
            state[event["id"]] = event
    return [e for e in state.values() if e["frame"][2] > 300]


def launcher():
    deadline = time.time() + 8
    while time.time() < deadline:
        found = windows()
        if found:
            return max(found, key=lambda e: e["frame"][2])
        time.sleep(.1)
    raise AssertionError("launcher window not mapped")


def show():
    subprocess.run([app, "--profile", work + "/profile"], timeout=20, check=True, capture_output=True)
    time.sleep(1)
    return launcher()


def drag(steps, dx, dy, grab):
    """从 grab（窗口内偏移）按下并匀速移动，返回每一步的 (指针, 窗口) 和松手后的窗口。"""
    frame = launcher()["frame"]
    x, y = frame[0] + grab[0], frame[1] + grab[1]
    send(f"m {x} {y}")
    time.sleep(.2)
    send("d left")
    time.sleep(.1)
    samples = []
    for _ in range(steps):
        send(f"r {dx} {dy}")
        x, y = x + dx, y + dy
        time.sleep(.04)
        samples.append(((x, y), launcher()))
    time.sleep(.3)
    held = launcher()["frame"]
    send("u left")
    time.sleep(1.2)
    return samples, held, launcher()


def follows(samples, grab, tolerance, what):
    for (x, y), window in samples:
        off = (x - window["frame"][0] - grab[0], y - window["frame"][1] - grab[1])
        assert abs(off[0]) <= tolerance and abs(off[1]) <= tolerance, f"{what}: offset {off} at {(x, y)}"
    xs = [w["frame"][0] for _, w in samples]
    assert all(b >= a for a, b in zip(xs, xs[1:])), f"{what}: window moved backwards {xs}"


time.sleep(3)
first = show()
home = first["out"]
width = first["frame"][2]

# 悬停提示比收起的搜索框高时单开一个窗口，它不能拿走键盘。
send(f"m {first['frame'][0] + 30} {first['frame'][1] + 27}")
send("r 1 0")
time.sleep(1.2)
send("kd 1")
send("ku 1")
time.sleep(1)
assert not windows(), ("Escape lost while a tooltip was up", windows())
print("tooltip leaves the keyboard alone")
send("m 100 900")
first = show()

# 抓住顶部横条。起点离屏幕中线超过 12，避开居中吸附。
grab = (width / 2, 6)
samples, held, after = drag(1, -60, 0, grab)
start = after["frame"]
samples, held, after = drag(24, -7, 3, grab)
for (x, y), window in samples:
    assert abs(x - window["frame"][0] - grab[0]) <= 3 and abs(y - window["frame"][1] - grab[1]) <= 3, (x, y, window)
xs = [w["frame"][0] for _, w in samples]
assert all(b <= a for a, b in zip(xs, xs[1:])), f"moved backwards {xs}"
assert after["out"] == home and abs(after["frame"][0] - held[0]) <= 3, (held, after)
print("same screen drag follows the pointer")

# 跨到右屏。
samples, held, after = drag(45, 40, 6, grab)
# 经过本屏中线时有 12 像素的居中吸附。
follows(samples, grab, 13, "cross screen")
assert after["out"] != home, ("window stayed on the first screen", after)
assert abs(after["frame"][0] - held[0]) <= 3 and abs(after["frame"][1] - held[1]) <= 3, (held, after)
print("cross screen drag follows the pointer and stays where dropped")

# 抓 Logo 拖动：松手也要保存位置。
logo = (30, 30)
samples, held, after = drag(10, -9, 8, logo)
follows_back = [w["frame"][0] for _, w in samples]
assert all(b <= a for a, b in zip(follows_back, follows_back[1:])), follows_back
dropped = after["frame"]
send("kd 1")
send("ku 1")
time.sleep(1)
assert not [w for w in windows() if w["frame"][2] > 600], "Escape did not hide the launcher"
time.sleep(.5)
assert not windows(), ("a popup of the launcher stayed", windows())
again = show()
assert abs(again["frame"][0] - dropped[0]) <= 3 and abs(again["frame"][1] - dropped[1]) <= 3, (dropped, again)
assert again["out"] == after["out"], (after, again)
print("position is remembered")
device.stdin.close()
assert device.wait(5) == 0
