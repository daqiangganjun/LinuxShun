"""所有实例均应在同一截止时间内收到通知，失败包含进程、用户和原因。"""
from pathlib import Path
import os
import runpy
import shutil
import socket
import subprocess
import tempfile
import time

session = runpy.run_path(str(Path(__file__).with_name("package-session")))
transact = session["transact"]
Workers = session["Workers"]
peers = []
clients = []
for n in range(4):
    local, remote = socket.socketpair()
    remote.settimeout(.15)
    clients.append((200+n, 500+n, local, os.pidfd_open(os.getpid())))
    peers.append(remote)
peers[2].sendall(b'SETTINGS')
peers[3].sendall(b'INDEX')
start = time.monotonic()
try:
    transact(clients, 'upgrade', .4)
    raise AssertionError("Timeout not detected")
except RuntimeError as error:
    assert .3 < time.monotonic()-start < .75
    assert 'index snapshot' in str(error) and 'settings write' in str(error)
    for n, peer in enumerate(peers):
        assert f'PID {200+n}, UID {500+n}' in str(error)
        assert peer.recv(128) == b'upgrade\n'
        peer.close()

# 只生成本用例的普通用户进程，验证插件退出后仍能等到其下载的子进程。
with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[3]/'build',prefix='package-workers-') as folder:
    directory=Path(folder)
    server=directory/'llama-server'
    helper=directory/'LinuxShunMouse'
    model=directory/'fixture'
    shutil.copy('/usr/bin/python3', server)
    shutil.copy('/usr/bin/python3', helper)
    shutil.copy('/usr/bin/dash', model)
    delay=['-I','-B','-c','import time; time.sleep(20)']
    with subprocess.Popen([server,*delay]) as unrelated, subprocess.Popen([helper,*delay]) as mouse, \
         subprocess.Popen([model,'-c','trap "wait; exit 0" TERM; "$@" & echo $!; wait','test',server,*delay],stdout=subprocess.PIPE) as plugin:
        workers=Workers({str(model):True,str(helper):False})
        try:
            child=int(plugin.stdout.readline())
            for _ in range(60):
                workers.collect()
                if child in workers.tracked:
                    break
                time.sleep(.02)
            assert set(workers.tracked)=={plugin.pid,child,mouse.pid}
            workers.finish()
            assert not workers.tracked
            assert unrelated.poll() is None
            print('Stopped test plugin, inference child and helper; unrelated server survived')
        finally:
            workers.close()
            for job in (unrelated,mouse,plugin):
                if job.poll() is None:
                    job.terminate()
