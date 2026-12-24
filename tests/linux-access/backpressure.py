"""输出端停止读取时，信号处理仍须有界。"""
import fcntl
import os
from pathlib import Path
import signal
import subprocess
import sys
import time

for sig in (signal.SIGTERM,signal.SIGINT):
    r,w=os.pipe()
    size=fcntl.fcntl(w,fcntl.F_SETPIPE_SZ,4096)
    os.write(w,b'x'*size)
    p=subprocess.Popen([sys.argv[1],'skill'],stdout=w,stderr=subprocess.PIPE)
    os.close(w)
    try:
        deadline=time.monotonic()+3
        while 'pipe_write' not in Path(f'/proc/{p.pid}/wchan').read_text():
            assert time.monotonic()<deadline and p.poll() is None
            time.sleep(.01)
        p.send_signal(sig)
        assert p.wait(2.8)==130
    finally:
        os.close(r)
        if p.poll() is None:
            p.kill()
        p.wait()
