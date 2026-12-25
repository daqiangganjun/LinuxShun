"""在隔离会话中测同步插件的完整进程。夹具仅替换钱包，TCP 只绑定回环。"""
import json
import os
from pathlib import Path
import subprocess
import sys
import time

assert os.environ["LINUXSHUN_NESTED"] == "1"
data = Path(os.environ["WORK"]) / "sync.data"
data.mkdir()
identity = data / "identity.json"

def measure(pid):
    runtime = switches = 0
    for task in Path("/proc", str(pid), "task").iterdir():
        runtime += int((task / "schedstat").read_text().split()[0])
        for line in (task / "status").read_text().splitlines():
            if line.startswith("voluntary_ctxt_switches:"):
                switches += int(line.split()[1])
    return time.monotonic_ns(), runtime, switches

def idle(pid, label):
    time.sleep(.35)
    start, cpu, count = measure(pid)
    time.sleep(3)
    end, used, total = measure(pid)
    print(f"Sync {label} idle={(end-start)/1e9:.3f}s voluntary switches={total-count} CPU={(used-cpu)*100/(end-start):.5f}%")
    assert total-count < 18, "Unexpected idle activity in sync process"

with subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
    def call(index, method, **params):
        request = dict(jsonrpc="2.0", method=method, params=params)
        if index:
            request["id"] = index
        proc.stdin.write(json.dumps(request)+"\n")
        proc.stdin.flush()
        if index:
            for line in proc.stdout:
                message = json.loads(line)
                if message.get("id") == index and "method" not in message:
                    assert "result" in message
                    return message["result"]
            raise RuntimeError("Sync fixture exited without a reply")

    try:
        call(1, "initialize", locale="zh", dataDir=str(data), settings={"paused":True})
        call(2, "query", command="sync", text="")
        assert identity.is_file()
        idle(proc.pid, "paused")
        call(0, "settingsChanged", settings={"paused":False})
        call(3, "query", command="sync", text="")
        idle(proc.pid, "no peers")
        original = data / "old.json"
        identity.rename(original)
        identity.mkdir()
        item = dict(data=dict(device="2445a745-2775-4de2-9ad0-cecd8424d15f"))
        def remove(index):
            return call(index,"action",command="sync",action="remove",item=item)["effects"]
        remove(4)
        response = remove(5)
        assert response[0]["type"]=="notify"
        assert "未保存" in response[0]["text"] and "已移除" not in response[0]["text"]
        identity.rmdir()
        original.rename(identity)
        remove(6)
        assert "已移除" in remove(7)[0]["text"]
        call(8, "shutdown")
        assert proc.wait(timeout=4)==0
    finally:
        if proc.poll() is None:
            proc.stdin.close()
            try:
                proc.wait(timeout=4)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
