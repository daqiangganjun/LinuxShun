#!/usr/bin/env python3
"""测试用的只读 FUSE 文件系统，把一个本机目录当作远端，可以卡住、变空、断开。

Usage: slowfs.py SOURCE MOUNTPOINT CONTROL_DIR
挂载类型显示为 fuse.sshfs。CONTROL_DIR/hang 存在时不应答，CONTROL_DIR/empty 存在时根目录为空，
收到 TERM 后卸载退出。直接使用内核协议，不依赖 libfuse。
"""
import array
import errno
import os
from pathlib import Path
import signal
import socket
import struct
import subprocess
import sys
import time

source, point, control = (Path(p).resolve() for p in sys.argv[1:4])
ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)
mount = subprocess.Popen(['fusermount3', '-o', 'ro,nosuid,nodev,subtype=sshfs,fsname=tester@127.0.0.1:/', '--', str(point)],
                         env={**os.environ, '_FUSE_COMMFD': str(theirs.fileno())}, pass_fds=[theirs.fileno()])
_, ancillary, _, _ = ours.recvmsg(1, socket.CMSG_SPACE(4))
if mount.wait() or not ancillary:
    sys.exit('Cannot mount the test filesystem')
fuse = array.array('i', ancillary[0][2])[0]


def unmount(*_):
    subprocess.run(['fusermount3', '-u', '-z', '--', str(point)], check=False)
    sys.exit(0)


signal.signal(signal.SIGTERM, unmount)
paths = {1: source}
nodes = {source: 1}


def attributes(node):
    info = os.lstat(paths[node])
    return struct.pack('<6Q10I', node, info.st_size, info.st_blocks, int(info.st_atime), int(info.st_mtime), int(info.st_ctime),
                       0, info.st_mtime_ns % 10**9, 0, info.st_mode, info.st_nlink, info.st_uid, info.st_gid, 0, 4096, 0)


def lookup(node, name):
    path = paths[node] / name
    os.lstat(path)
    child = nodes.setdefault(path, len(nodes) + 1)
    paths[child] = path
    return struct.pack('<4Q2I', child, 0, 0, 0, 0, 0) + attributes(child)


def listing(node, offset, size):
    names = [] if node == 1 and (control / 'empty').exists() else sorted(os.listdir(paths[node]))
    out = b''
    for at, name in enumerate(names[offset:], offset + 1):
        raw = os.fsencode(name)
        kind = 4 if (paths[node] / name).is_dir() else 8
        entry = struct.pack('<2Q2I', at + 1, at, len(raw), kind) + raw
        entry += b'\0' * (-len(entry) % 8)
        if len(out) + len(entry) > size:
            break
        out += entry
    return out


def answer(opcode, node, body):
    if opcode == 26:  # INIT
        return struct.pack('<4I2H2I2HI7I', 7, 31, 131072, 0, 12, 9, 131072, 1, 32, 0, 0, *[0] * 7)
    if opcode == 3:  # GETATTR
        return struct.pack('<Q2I', 0, 0, 0) + attributes(node)
    if opcode == 1:  # LOOKUP
        return lookup(node, os.fsdecode(body.rstrip(b'\0')))
    if opcode in (14, 27):  # OPEN, OPENDIR
        return struct.pack('<Q2I', 0, 1 if opcode == 14 else 0, 0)
    if opcode == 28:  # READDIR
        _, offset, size = struct.unpack_from('<2QI', body)
        return listing(node, offset, size)
    if opcode == 15:  # READ
        _, offset, size = struct.unpack_from('<2QI', body)
        with open(paths[node], 'rb') as file:
            file.seek(offset)
            return file.read(size)
    if opcode in (18, 25, 29):  # RELEASE, FLUSH, RELEASEDIR
        return b''
    if opcode == 17:  # STATFS
        return struct.pack('<5Q4I6I', 1000, 500, 500, 1000, 500, 4096, 255, 4096, 0, *[0] * 6)
    raise OSError(errno.ENOSYS, '')


(control / 'mounted').touch()
while True:
    try:
        request = os.read(fuse, 1 << 20)
    except OSError as error:
        if error.errno in (errno.ENODEV, errno.EBADF):
            break  # 已卸载
        if error.errno in (errno.ENOENT, errno.EINTR, errno.EAGAIN):
            continue
        raise
    _, opcode, unique, node = struct.unpack_from('<2I2Q', request)
    if opcode in (2, 36, 42):  # FORGET, INTERRUPT, BATCH_FORGET
        continue
    while opcode != 26 and (control / 'hang').exists():
        time.sleep(0.02)
    try:
        data, status = answer(opcode, node, request[40:]), 0
    except OSError as error:
        data, status = b'', -error.errno
    try:
        os.write(fuse, struct.pack('<IiQ', 16 + len(data), status, unique) + data)
    except OSError:
        pass  # 请求已被中断
