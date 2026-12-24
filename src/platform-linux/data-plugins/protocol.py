"""用构建出的清单和可执行文件模拟宿主。只在隔离的 KWin 和 PipeWire 会话中运行。"""
import json
import os
from pathlib import Path
import queue
import socket
import subprocess
import sys
import threading
import time

assert os.environ["WINSHUN_NESTED"]=="1" and os.environ["PIPEWIRE_RUNTIME_DIR"]==os.environ["XDG_RUNTIME_DIR"]
root=Path.cwd()
out=Path(sys.argv[1])
work=Path(os.environ["WORK"])
screens=root/"build/local-screens"
screens.mkdir(exist_ok=True)
os.environ.update(LINUXSHUN_NO_LAN="1",WS_COMPONENTS_DIR=str(out/"capture/components"),https_proxy="http://127.0.0.1:1")
testfile=str(root/"src/modelview-plugin/tests/data/cube.fbx")

def screen(name):
    time.sleep(.45)
    file=screens/(name+".png")
    subprocess.run([out/"bin/WinShunCapture","--fullscreen",file],check=True,timeout=5,
                   env=dict(os.environ,WS_DATA_DIR=str(work/"capture")))
    assert file.stat().st_size>5000

def run(name,action):
    ident="winshun."+name
    manifest=json.loads((out/"share/linuxshun/plugins"/ident/"plugin.json").read_text())
    assert manifest["id"]==ident and ".exe" not in manifest["runtime"]["program"]
    program=out/"lib/linuxshun/plugins"/ident/manifest["runtime"]["program"]
    data=work/(ident+".data")
    data.mkdir()
    p=subprocess.Popen([program],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
    messages=queue.Queue()
    def read():
        for line in p.stdout:
            messages.put(json.loads(line))
        messages.put(None)
    threading.Thread(target=read,daemon=True).start()
    def send(**msg):
        p.stdin.write(json.dumps(dict(jsonrpc="2.0",**msg))+"\n")
        p.stdin.flush()
    def call(i,method,**params):
        send(id=i,method=method,params=params)
        while True:
            msg=messages.get(timeout=5)
            assert msg is not None,(ident,p.poll())
            if "method" in msg:
                if "id" in msg:
                    send(id=msg["id"],result={"errors":{}})
            elif msg.get("id")==i:
                assert "result" in msg,(ident,msg)
                return msg["result"]
    try:
        settings={}
        if name=="localmodel":
            with socket.socket() as sock:
                sock.bind(("127.0.0.1",0))
                settings={"port":sock.getsockname()[1]}
        if name=="translate": settings={"provider":"local","autoOnline":True}
        if name=="mic-feedback": settings={"displayMode":"always","showLabel":True}
        command=manifest["commands"][0]["id"]
        ready=call(1,"initialize",dataDir=str(data),locale="zh",settings=settings,
                   capabilities={"statusCards":True,"settingsLinks":True,"hostHotkeys":True})
        expected=program.name if name in ("localsend","sync") else ident
        assert ready["name"]==expected and str(ready["protocolVersion"])=="1",ready
        send(method="settingsChanged",params={"settings":settings})
        send(method="appearance",params={"locale":"zh","themeSetting":"light"})
        if name=="translate": command="dictol"
        if name=="mic-feedback":
            call(10,"query",command="mic",queryId=10,text="")
            time.sleep(1.2)
            (work/"graph.json").write_bytes(subprocess.check_output(["pw-dump"]))
        rows=call(2,"query",command=command,queryId=12,text=testfile if name=="models" else ("window" if name=="translate" else ""))["items"]
        assert rows,(ident,rows)
        item=rows[0]
        if name=="models": assert item["id"]=="path",rows
        if name=="ocr-search": item={"id":"manage"}
        if name=="translate": assert item["id"]=="offline",rows
        if name=="sync": assert "KWallet" in str(rows) or "钱包" in str(rows)
        if name=="mic-feedback":
            print("Mic status",rows[0]["id"],rows[0]["title"],rows[0].get("subtitle"),flush=True)
            graph=json.loads((work/"graph.json").read_bytes())
            names={o["id"]:o["info"]["props"].get("node.name") for o in graph if o["type"].endswith(":Node")}
            routes=[(names.get(o["info"]["output-node-id"]),names.get(o["info"]["input-node-id"])) for o in graph if o["type"].endswith(":Link")]
            assert ("TestMic","linuxshun.mic.feedback") in routes,(routes,names)
            assert "输入正常" in rows[0]["title"],rows
            item=next(r for r in rows if r["id"]=="preview")
        result=call(3,"action",command=command,trigger="status" if name in ("localmodel","semantic","cloudbackup","translate","mic-feedback") else "item",
                    action=action,item=item)
        assert result.get("effects"),(ident,result)
        if name in ("models","ocr-search"):
            call(4,"showSettings")
            screen(name)
        if name=="mic-feedback":
            screen(name)
            call(6,"action",command="mic",trigger="status",action="pause")
            time.sleep(.35)
            paused=json.loads(subprocess.check_output(["pw-dump"]))
            assert all(o.get("info",{}).get("props",{}).get("node.name")!="linuxshun.mic.feedback" for o in paused)
        call(5,"shutdown")
        assert p.wait(timeout=3)==0
        print("Protocol passed",ident,flush=True)
    finally:
        if p.poll() is None:
            p.stdin.close()
            try: p.wait(timeout=3)
            except subprocess.TimeoutExpired: p.kill();p.wait()

for name,action in [("localmodel","copy"),("translate","localmodel"),("semantic","localmodel"),
                    ("localsend","settings"),("sync","settings"),("cloudbackup","list"),
                    ("models","open"),("ocr-search","open"),("mic-feedback","preview")]:
    run(name,action)
