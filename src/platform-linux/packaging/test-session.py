"""所有实例均应在同一截止时间内收到通知，失败包含进程、用户和原因。"""
from pathlib import Path
import os
import runpy
import socket
import time

transact = runpy.run_path(str(Path(__file__).with_name("package-session")))["transact"]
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
