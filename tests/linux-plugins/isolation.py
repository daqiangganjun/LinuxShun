"""在沙箱里运行的探针。每项都去做插件不该做到的事，把结果打印成 JSON。"""
import errno
import json
import os
import signal
import socket
import subprocess
import sys
import threading


def inherited():
    found = {}
    if not os.path.isdir("/proc/self"):  # 和本机共用网络时没有自己的 /proc
        for number in range(1024):
            try:
                os.fstat(number)
                found[str(number)] = ""
            except OSError:
                pass
        return found
    for name in os.listdir("/proc/self/fd"):
        try:
            found[name] = os.readlink("/proc/self/fd/" + name)
        except OSError:
            pass  # 列目录用的那个
    return found


DESCRIPTORS = inherited()  # 先记下，ctypes 自己会再打开文件
import ctypes  # noqa: E402

libc = ctypes.CDLL(None, use_errno=True)


def attempt(action):
    try:
        value = action()
        return "ok" if value is None else value
    except OSError as error:
        return errno.errorcode.get(error.errno, str(error))
    except Exception as error:
        return type(error).__name__


def call(number, *args):
    ctypes.set_errno(0)
    result = libc.syscall(number, *args)
    return "ok" if result >= 0 else errno.errorcode[ctypes.get_errno()]


MPTCP = 262


def connect(family, address, protocol=0):
    with socket.socket(family, socket.SOCK_STREAM, protocol) as peer:
        peer.settimeout(2)
        peer.connect(address)


def listen(port, protocol=0):
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM, protocol) as server:
        server.bind(("127.0.0.1", port))
        server.listen()


def datagram(port):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as peer:
        peer.sendto(b"x", ("127.0.0.1", port))


def fill(path, size):
    try:
        with open(path, "wb") as file:
            for _ in range(size):
                file.write(b"x" * (1 << 20))
    finally:
        os.unlink(path)


def write(path):
    with open(path, "a") as file:
        file.write("x")


def probe(spec):
    home, plugin, data = spec["home"], os.environ["WS_PLUGIN_DIR"], os.environ["WS_DATA_DIR"]
    return {
        "home": attempt(lambda: os.listdir(home)),
        "secret": attempt(lambda: open(home + "/secret.txt").read()),
        "plugin": attempt(lambda: write(plugin + "/main.py")),
        "data": attempt(lambda: write(data + "/kept")),
        "system": attempt(lambda: write("/usr/planted")),
        "root": attempt(lambda: write("/planted")),
        "etc": sorted(os.listdir("/etc")),
        "run": sorted(os.listdir("/run")),
        "processes": sum(name.isdigit() for name in os.listdir("/proc")),
        "host": attempt(lambda: os.kill(spec["host"], 0)),
        "descriptors": DESCRIPTORS,
        "interfaces": [name for _, name in socket.if_nameindex()],
        "loopback": attempt(lambda: connect(socket.AF_INET, ("127.0.0.1", spec["tcp"]))),
        "abstract": attempt(lambda: connect(socket.AF_UNIX, "\0" + spec["abstract"])),
        "bus": attempt(lambda: connect(socket.AF_UNIX, spec["bus"])),
        "listen": attempt(lambda: listen(spec["port"])),
        "listen2": attempt(lambda: listen(spec["port"] + 1)),
        "mptcp": attempt(lambda: connect(socket.AF_INET, ("127.0.0.1", spec["tcp"]), MPTCP)),
        "mptcpListen": attempt(lambda: listen(spec["port"] + 1, MPTCP)),
        "anyPort": attempt(lambda: listen(0)),
        "sockets": attempt(lambda: socket.socket(socket.AF_NETLINK, socket.SOCK_RAW, 4).close()),  # NETLINK_SOCK_DIAG
        "udp": attempt(lambda: datagram(spec["tcp"])),
        "connections": attempt(lambda: open("/proc/net/tcp").close()),
        "connectionsOfChild": attempt(lambda: open("/proc/%d/net/unix" % os.getpid()).close()),
        "shm": attempt(lambda: fill("/dev/shm/large", 100)),
        "dev": attempt(lambda: write("/dev/planted")),
        "vsock": attempt(lambda: socket.socket(40, socket.SOCK_STREAM).close()),
        "ptrace": call(101, 0, 0, 0, 0),
        "keyctl": call(250, 0, -3, 0),
        "unshare": call(272, 0x10000000),
        "mount": call(165, 0, 0, 0, 0, 0),
        "bpf": call(321, 0, 0, 0),
        "thread": attempt(lambda: threading.Thread(target=int).start()),
        "child": attempt(lambda: subprocess.run(["/bin/true"], check=True) and None),
        "environment": sorted(os.environ),
        "grants": {path: [attempt(lambda: open(path + "/note.txt").read()), attempt(lambda: write(path + "/written"))]
                   for path in spec.get("grants", [])},
    }


if len(sys.argv) > 1 and sys.argv[1] == "grow":
    held = []
    while True:
        held.append(bytearray(os.urandom(1 << 20)))
elif len(sys.argv) > 1 and sys.argv[1] == "share":
    import mmap
    held = mmap.mmap(-1, 64 << 20)  # 共享的匿名内存，不算进 RLIMIT_DATA
    held.write(b"x" * len(held))
    libc.prctl(4, 0, 0, 0, 0)  # PR_SET_DUMPABLE：想让宿主读不到自己的内存明细
    print("ready", flush=True)
    signal.pause()
elif len(sys.argv) > 1 and sys.argv[1] == "fork":
    count = 0
    try:
        while count < 600:
            if not os.fork():
                signal.pause()
            count += 1
    except OSError:
        pass
    print(count, flush=True)
elif len(sys.argv) > 1 and sys.argv[1] == "linger":
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    children = [subprocess.Popen(["/usr/bin/sleep", "300"], start_new_session=True) for _ in range(3)]
    print("ready", flush=True)
    children[0].wait()
else:
    print(json.dumps(probe(json.loads(os.environ["PROBE"]))), flush=True)
