"""暂存与隔离安装使用同一份插件、ELF 和桌面入口检查。"""
import json
from pathlib import Path
import re
import shlex
import shutil
import stat
import struct
import subprocess
import sys

SHARE = Path('share/linuxshun/plugins')
PRIVATE = Path('lib/linuxshun/plugins')
MOUSE = Path('lib/linuxshun/LinuxShunMouse')
APPLICATIONS = Path('share/applications')
MIME = Path('share/mime/packages')
# 随安装包提供的插件，按编号去掉前缀写；其余的打成 .wsplugin 从插件库安装（library.py）。
BUNDLED = frozenset({'go', 'kill', 'tools', 'capture', 'translate', 'gestures'})
PROGRAMS = ('linuxshun', 'LinuxShunExtract', 'LinuxShunSmb', 'LinuxShunClipboard', 'ws', 'LinuxShunMcp')
SCREEN = 'org.kde.KWin.ScreenShot2'
WINDOWS = 'org_kde_plasma_window_management'
# 还在用的 KDE 库。去掉一个就从这里删掉一个，只减不增；做法见各自的替代接口。
KDE_LIBRARIES = {
    'libKF6GlobalAccel.so.6',
    'libKF6StatusNotifierItem.so.6',
    'libKF6WindowSystem.so.6',  # 窗口阴影（KWindowShadow），只在 decor 里用
    'libKWaylandClient.so.6',
    'libLayerShellQtInterface.so.6',
}
KDE_FAMILY = re.compile(r'lib(KF[56]|KWayland|LayerShellQt|Plasma|KPipeWire|kwin|kscreen|kworkspace|taskmanager|Kirigami)', re.I)


def check(condition, message):
    if not condition:
        raise ValueError(message)


def is_elf(file):
    with file.open('rb') as stream:
        return stream.read(4) == b'\x7fELF'


def binaries(prefix):
    return sorted(p for p in prefix.rglob('*') if p.is_file() and not p.is_symlink() and is_elf(p))


def needed(file, wanted=1):
    """直接读动态段，隔离环境里没有 readelf。wanted：1 是依赖库，29 是 RUNPATH。"""
    data = file.read_bytes()
    check(data[4:6] == b'\2\1', f'Unexpected ELF class: {file}')
    start, = struct.unpack_from('<Q', data, 32)
    size, count = struct.unpack_from('<HH', data, 54)
    segments = [struct.unpack_from('<IIQQQQ', data, start + i*size) for i in range(count)]
    dynamic = [(offset, length) for kind, _, offset, _, _, length in segments if kind == 2]
    if not dynamic:
        return []
    entries = list(struct.iter_unpack('<QQ', data[dynamic[0][0]:sum(dynamic[0])]))
    end = next(i for i, (tag, _) in enumerate(entries) if tag == 0)
    table = dict(entries[:end])[5]
    names = next(offset + table - address for kind, _, offset, address, _, length in segments
                 if kind == 1 and address <= table < address + length)
    return [data[names+value:data.index(b'\0', names+value)].decode() for tag, value in entries[:end] if tag == wanted]


def libraries(files):
    used = set()
    for file in files:
        kde = {name for name in needed(file) if KDE_FAMILY.match(name)}
        check('libKF6Wallet.so.6' not in kde, f'Use the Secret Service instead of KWallet: {file}')
        check(kde <= KDE_LIBRARIES, f'New KDE dependency in {file}: {sorted(kde - KDE_LIBRARIES)}')
        used |= kde
    return used


def bundled(plugin):
    return plugin.split('.', 1)[1] in BUNDLED


def desktop_exec(entry):
    line = next((l for l in entry.read_text(encoding='utf-8').splitlines() if l.startswith('Exec=')), 'Exec=')
    return shlex.split(line[5:])[:1]


def integrations(prefix, plugin):
    """插件自己的桌面条目，以及只被这些条目认领的 MIME 定义。"""
    home = f'/usr/{PRIVATE.as_posix()}/{plugin}/'
    entries = [e for e in sorted((prefix/APPLICATIONS).glob('*.desktop'))
               if any(a.startswith(home) for a in desktop_exec(e))]
    claimed = set()
    for entry in entries:
        for line in entry.read_text(encoding='utf-8').splitlines():
            if line.startswith('MimeType='):
                claimed.update(filter(None, line[9:].split(';')))
    mime = [m for m in sorted((prefix/MIME).glob('*.xml'))
            if claimed & set(re.findall(r'<mime-type type="([^"]+)"', m.read_text(encoding='utf-8')))]
    return entries, mime


def prune(prefix):
    """删掉暂存目录里不随安装包发的插件。"""
    removed = []
    for folder in sorted((prefix/SHARE).iterdir()):
        if bundled(folder.name):
            continue
        entries, mime = integrations(prefix, folder.name)
        for file in entries + mime:
            file.unlink()
        for root in (folder, prefix/PRIVATE/folder.name):
            if root.exists():
                shutil.rmtree(root)
        removed.append(folder.name)
    for directory in (prefix/MIME, prefix/'share/mime'):
        if directory.is_dir() and not any(directory.iterdir()):
            directory.rmdir()
    return removed


def plugins(prefix, installed=False):
    catalog = {}
    for item in sorted((prefix/SHARE).glob('*/plugin.json')):
        name = item.parent.name
        meta = json.loads(item.read_text(encoding='utf-8'))
        check(re.fullmatch(r'linuxshun\.[\w.-]+',name) and meta.get('id') == name, f'Invalid plugin ID: {item}')
        if 'runtime' not in meta:
            check(meta.get('commands') or meta.get('webSearch'), f'Empty declarative plugin: {name}')
            catalog[name] = None
            continue
        exe = meta['runtime'].get('program')
        check(isinstance(exe, str) and re.fullmatch(r'[\w][\w.+-]*',exe) and not exe.lower().endswith('.exe'),
              f'Invalid runtime.program: {item}')
        catalog[name] = PRIVATE/name/exe
    # 装好的系统里可能是还带着全部插件的旧版本（verify-deb.sh 先装旧包）。
    names = {name.split('.', 1)[1] for name in catalog}
    check(BUNDLED <= names if installed else names == BUNDLED, f'Unexpected bundled plugin set: {sorted(names)}')
    check(not (prefix/'bin/LinuxShunCapture').exists(), 'Duplicate capture entry')
    check(not (prefix/'share/applications/org.linuxshun.capture.plugin.desktop').exists(), 'Stale capture grant')
    return catalog


def desktop_entries(prefix, programs):
    entries = prefix/'share/applications'
    main = entries/'org.linuxshun.LinuxShun.desktop'
    check(main.is_file(), 'Missing application entry')
    for entry in entries.glob('org.linuxshun.*.desktop'):
        fields = dict(line.split('=',1) for line in entry.read_text().splitlines() if '=' in line)
        args = shlex.split(fields.get('Exec',''))
        check(args and args[0].startswith('/usr/'), f'Invalid desktop Exec: {entry}')
        program = Path(args[0]).relative_to('/usr')
        check(program in programs and program!=MOUSE, f'Unexpected desktop executable: {entry}: {program}')
        if entry==main:
            check(program==Path('bin/linuxshun'), 'Wrong LinuxShun desktop Exec')
        screen = fields.get('X-KDE-DBUS-Restricted-Interfaces','')
        needs_screen = program.name in ('linuxshun','LinuxShunCapture')
        check(screen==(SCREEN if needs_screen else ''), f'Incorrect ScreenShot2 grant: {entry}')
        allowed = {WINDOWS}
        if program.name=='LinuxShunCapture':
            allowed.add('zkde_screencast_unstable_v1')
        interfaces = set(filter(None,fields.get('X-KDE-Wayland-Interfaces','').split(',')))
        check(interfaces <= allowed, f'Unexpected Wayland grant: {entry}')
        if needs_screen:
            check(WINDOWS in interfaces, f'Missing window management grant: {entry}')


def validate(prefix, installed=False):
    catalog=plugins(prefix, installed)
    programs={Path('bin')/name for name in PROGRAMS} | {Path('lib/linuxshun/access-worker')}
    programs.update(p for p in catalog.values() if p)
    if (prefix/MOUSE).exists():
        programs.add(MOUSE)
    if 'linuxshun.gestures' in catalog:
        check((prefix/MOUSE).is_file(), 'Missing root-owned mouse helper')
    for folder in (prefix/PRIVATE).iterdir():
        check(folder.is_dir() and catalog.get(folder.name), f'Unmatched plugin directory: {folder}')
        programs.update(file.relative_to(prefix) for file in folder.rglob('*')
                        if file.is_file() and file.stat().st_mode & 0o111)
    for program in sorted(programs):
        exe=prefix/program
        check(exe.is_file() and not exe.is_symlink() and is_elf(exe), f'Missing native executable: {program}')
        info = exe.stat()
        check(stat.S_IMODE(info.st_mode)==0o755, f'Invalid mode: {program}')
        if installed:
            check(info.st_uid==info.st_gid==0, f'Not owned by root: {program}')
    desktop_entries(prefix,programs)
    # 安装后的 /usr 里还有系统自己的程序，只看本软件包的。
    used = libraries([prefix/p for p in sorted(programs)] + binaries(prefix/'lib/linuxshun') if installed else binaries(prefix))
    check(installed or used==KDE_LIBRARIES, f'No longer used, remove from KDE_LIBRARIES: {sorted(KDE_LIBRARIES - used)}')
    print(f'KDE libraries: {", ".join(sorted(used))}')
    print(f'Checked {len(catalog)} manifests, {sum(bool(p) for p in catalog.values())} plugin programs and {len(programs)} native executables')
    return programs


if __name__=='__main__':
    prefix=Path('/usr')
    paths=validate(prefix,installed=True)
    for name, path in plugins(prefix, installed=True).items():
        print(name, path or 'declarative')
    for path in sorted(paths):
        result=subprocess.run(['ldd','-r',str(prefix/path)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
        check(result.returncode==0 and not re.search('not found|undefined symbol|/build/',result.stdout),
              f'Unresolved dependencies in {path}: {result.stdout}')
    print('Runtime linking verified')
