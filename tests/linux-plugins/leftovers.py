#!/usr/bin/env python3
"""沙箱测试都结束后运行：父进程已经不在、却还和本构建有关的 bwrap 就是泄漏。报告后按 PID 结束。
用法：leftovers.py <仓库的 build 目录>"""
import os
from pathlib import Path
import signal
import sys
import time

ROOT = str(Path(sys.argv[1]).resolve()) + '/'


def ours(process):
    if os.readlink(process/'exe') != '/usr/bin/bwrap':
        return False
    parent = int((process/'stat').read_text().rpartition(')')[2].split()[1])
    if parent != 1 and Path(f'/proc/{parent}/comm').read_text().strip() != 'systemd':
        return False
    # 卡在启动途中的命令行里没有路径，但它拿着插件目录的描述符。
    return ROOT.encode() in (process/'cmdline').read_bytes() or any(os.readlink(fd).startswith(ROOT) for fd in (process/'fd').iterdir())


def leftovers():
    found = []
    for process in Path('/proc').glob('[0-9]*'):
        try:
            if ours(process):
                found.append((int(process.name), (process/'cmdline').read_bytes().replace(b'\0', b' ').decode(errors='replace')))
        except OSError:
            pass  # 别人的进程，或者刚结束
    return found


deadline = time.monotonic() + 3
while (found := leftovers()) and time.monotonic() < deadline:
    time.sleep(0.2)
for pid, command in found:
    print(f'Left running: {pid} {command[:150]}')
    os.kill(pid, signal.SIGKILL)
sys.exit(bool(found))
