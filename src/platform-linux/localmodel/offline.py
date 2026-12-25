"""在 test.sh 的专用虚拟会话内复现已缓存的下载与离线翻译。"""
import http.client
import json
import os
from pathlib import Path
import queue
import shutil
import subprocess
import sys
import threading
import time

assert os.environ["LINUXSHUN_NESTED"] == "1"
out = Path(sys.argv[1])
work = Path(os.environ["WORK"])
data = out / "offline"
model = "hy-mt1.5-1.8b"
assert (data / "llama-b12359.tar.gz").is_file()
assert next((data / "models").glob("HY-MT*.gguf")).stat().st_size == 1133080512
os.environ.update(http_proxy="http://127.0.0.1:1", https_proxy="http://127.0.0.1:1", NO_PROXY="127.0.0.1")
processes = []

class Plugin:
    def __init__(self, ident, name):
        self.inbox = queue.Queue()
        self.serial = 0
        self.p = subprocess.Popen([out / "lib/linuxshun/plugins" / ident / name],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        processes.append(self.p)
        def read():
            for line in self.p.stdout:
                msg = json.loads(line)
                if "id" in msg:
                    self.inbox.put(msg)
                elif msg.get("method") == "winshun/status":
                    print(msg["params"].get("text", "")[:200], flush=True)
        threading.Thread(target=read, daemon=True).start()

    def call(self, method, **params):
        self.serial += 1
        self.p.stdin.write(json.dumps(dict(id=self.serial, method=method, params=params)) + "\n")
        self.p.stdin.flush()
        if method=="settingsChanged": return
        while True:
            msg = self.inbox.get(timeout=25)
            if msg["id"] == self.serial:
                assert "error" not in msg, msg
                return msg.get("result", {})

def children():
    return [int(s) for p in Path("/proc", str(lm.p.pid), "task").glob("*/children") if p.exists()
            for s in p.read_text().split() if Path("/proc",s,"comm").read_text().strip()=="llama-server"]

def request(path, payload=None):
    conn = http.client.HTTPConnection("127.0.0.1",39281,timeout=25)
    conn.request("POST" if payload else "GET","/v1/"+path,json.dumps(payload) if payload else None,
                 {"Content-Type":"application/json","Connection":"close"})
    return conn.getresponse()

try:
    lm = Plugin("linuxshun.localmodel","LinuxShunLocalModel")
    settings = dict(model=model,idleMinutes=1,gpu="off" if "cpu" in sys.argv else "auto")
    lm.call("initialize",locale="zh",settings=settings,dataDir=str(data),capabilities=dict(statusCards=True))
    if not (data / "llama-b12359/llama-server").exists():
        lm.call("action",trigger="status",action="download")
    for _ in range(120):
        time.sleep(.15)
        if lm.p.poll() is not None:
            raise RuntimeError("Engine exited")
        try:
            models = request("models").read().decode()
            if model in models:
                break
        except OSError:
            pass
    else:
        raise RuntimeError("Model unavailable")
    print("Models",models,flush=True)
    start = time.monotonic()
    response = request("chat/completions",dict(model=model,stream=True,max_tokens=80,
        messages=[dict(role="user",content="Translate the following text into English, without additional explanation.\n\n今天上午我们一起去公园散步。")]))
    if response.status != 200:
        raise RuntimeError(response.read())
    result = ""
    count = 0
    for line in response:
        if not line.startswith(b"data: {"):
            continue
        item=json.loads(line[6:])
        if item.get("timings"):
            print("Timings",item["timings"])
        for choice in item.get("choices",[]):
            token=choice["delta"].get("content")
            if token:
                if not result:
                    first=time.monotonic()
                result+=token
                count+=1
    assert "park" in result.lower(),result
    child,=children()
    rss = Path(f"/proc/{child}/status").read_text().split("VmRSS:")[1].splitlines()[0]
    if settings["gpu"]=="off":
        assert "vulkan" not in Path(f"/proc/{child}/maps").read_text().lower()
        print("CPU backend verified")
    print("Cold first %.3fs, %d chunks, %.2f chunks/s, RSS %s"%(first-start,count,(count-1)/(time.monotonic()-first),rss),result,flush=True)
    tr=Plugin("linuxshun.translate","LinuxShunTranslate")
    tr.call("initialize",locale="zh",settings=dict(provider="zhipu"),dataDir=str(work/"translate"))
    for i,(source,expected) in enumerate([("Please open the window.","窗"),("我们明天去北京。","beijing")]):
        if i:
            tr.call("settingsChanged",settings=dict(provider="local"))
        now=time.monotonic()
        items=tr.call("query",source="command",command="tr",queryId=i+1,text=source)["items"]
        print("Translated %.3fs"%(time.monotonic()-now),items[0],flush=True)
        assert items[0]["id"]=="t" and expected in str(items[0]).lower()
    tr.call("shutdown")
    os.kill(child,9)
    time.sleep(1)
    env=dict(os.environ,CAPTURE_TEST="recognition",LINUXSHUN_OFFLINE="1")
    screens=out/"capture/screens"
    screens.mkdir(parents=True,exist_ok=True)
    subprocess.run([out/"bin/capture_flow",screens],check=True,env=env,timeout=30)
    assert children() and child not in children()
    print("Restarted after exit",flush=True)
    for image in screens.glob("28-translation-Virtual-*.png"):
        destination=out.parent/"local-screens"/image.name.replace("28-translation","28-offline-translation")
        destination.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(image,destination)
    active=children()
    lm.call("shutdown")
    assert lm.p.wait(timeout=5)==0
    assert all(not Path("/proc",str(pid)).exists() for pid in active)
    print("Children reaped",flush=True)
finally:
    for p in reversed(processes):
        p.stdin.close()
        try:
            p.wait(timeout=6)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
