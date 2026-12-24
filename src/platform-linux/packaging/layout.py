"""暂存与隔离安装使用同一份插件、ELF 和桌面入口检查。"""
import json
from pathlib import Path
import re
import shlex
import stat
import subprocess
import sys

SHARE = Path('share/linuxshun/plugins')
PRIVATE = Path('lib/linuxshun/plugins')
MOUSE = Path('lib/linuxshun/WinShunMouse')
PROGRAMS = ('WinShun', 'WinShunCapture', 'WinShunExtract', 'WinShunClipboard', 'ws', 'WinShunMcp')
SCREEN = 'org.kde.KWin.ScreenShot2'
WINDOWS = 'org_kde_plasma_window_management'


def check(condition, message):
    if not condition:
        raise ValueError(message)


def is_elf(file):
    with file.open('rb') as stream:
        return stream.read(4) == b'\x7fELF'


def binaries(prefix):
    return sorted(p for p in prefix.rglob('*') if p.is_file() and not p.is_symlink() and is_elf(p))


def plugins(prefix):
    catalog = {}
    for item in sorted((prefix/SHARE).glob('*/plugin.json')):
        name = item.parent.name
        meta = json.loads(item.read_text(encoding='utf-8'))
        check(re.fullmatch(r'winshun\.[\w.-]+',name) and meta.get('id') == name, f'Invalid plugin ID: {item}')
        if 'runtime' not in meta:
            check(meta.get('commands') or meta.get('webSearch'), f'Empty declarative plugin: {name}')
            catalog[name] = None
            continue
        exe = meta['runtime'].get('program')
        check(isinstance(exe, str) and re.fullmatch(r'[\w][\w.+-]*',exe) and not exe.lower().endswith('.exe'),
              f'Invalid runtime.program: {item}')
        catalog[name] = PRIVATE/name/exe
    check(catalog, 'No bundled plugin manifests')
    return catalog


def normalize(prefix):
    # 兼容尚只按 bin 规范路径验证截图进程的宿主，链接在 strip 之后创建。
    for name, path in plugins(prefix).items():
        if not path or (prefix/path).exists():
            continue
        old = prefix/'bin'/path.name
        check(old.is_file() and not old.is_symlink(), f'Missing plugin executable: {path}')
        target = prefix/path
        target.parent.mkdir(parents=True, exist_ok=True)
        if path.name == 'WinShunCapture':
            target.hardlink_to(old)
            desktop = prefix/'share/applications/org.linuxshun.capture.desktop'
            content = desktop.read_text().replace('"/usr/bin/WinShunCapture"', f'"/usr/{path}"')
            (desktop.parent/'org.linuxshun.capture.plugin.desktop').write_text(content)
        else:
            old.rename(target)
            for desktop in (prefix/'share/applications').glob('org.linuxshun.*.desktop'):
                content = desktop.read_text()
                if f'"/usr/bin/{old.name}"' in content:
                    desktop.write_text(content.replace(f'"/usr/bin/{old.name}"',f'"/usr/{path}"'))
    mouse = prefix/'bin/WinShunMouse'
    if mouse.exists():
        check(not (prefix/MOUSE).exists(), 'Duplicate mouse helper')
        mouse.rename(prefix/MOUSE)


def desktop_entries(prefix, programs):
    entries = prefix/'share/applications'
    main = entries/'org.linuxshun.WinShun.desktop'
    check(main.is_file(), 'Missing application entry')
    for entry in entries.glob('org.linuxshun.*.desktop'):
        fields = dict(line.split('=',1) for line in entry.read_text().splitlines() if '=' in line)
        args = shlex.split(fields.get('Exec',''))
        check(args and args[0].startswith('/usr/'), f'Invalid desktop Exec: {entry}')
        program = Path(args[0]).relative_to('/usr')
        check(program in programs and program!=MOUSE, f'Unexpected desktop executable: {entry}: {program}')
        if entry==main:
            check(program==Path('bin/WinShun'), 'Wrong WinShun desktop Exec')
        screen = fields.get('X-KDE-DBUS-Restricted-Interfaces','')
        needs_screen = entry==main or program.name=='WinShunCapture'
        check(screen==(SCREEN if needs_screen else ''), f'Incorrect ScreenShot2 grant: {entry}')
        allowed = {WINDOWS}
        if program.name=='WinShunCapture':
            allowed.add('zkde_screencast_unstable_v1')
        interfaces = set(filter(None,fields.get('X-KDE-Wayland-Interfaces','').split(',')))
        check(interfaces <= allowed, f'Unexpected Wayland grant: {entry}')
        if needs_screen:
            check(WINDOWS in interfaces, f'Missing window management grant: {entry}')


def validate(prefix, installed=False):
    catalog=plugins(prefix)
    programs={Path('bin')/name for name in PROGRAMS} | {Path('lib/linuxshun/access-worker')}
    programs.update(p for p in catalog.values() if p)
    if (prefix/MOUSE).exists():
        programs.add(MOUSE)
    if 'winshun.gestures' in catalog:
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
    print(f'Checked {len(catalog)} manifests, {sum(bool(p) for p in catalog.values())} plugin programs and {len(programs)} native executables')
    return programs


if __name__=='__main__':
    prefix=Path('/usr')
    paths=validate(prefix,installed=True)
    for name, path in plugins(prefix).items():
        print(name, path or 'declarative')
    for path in sorted(paths):
        result=subprocess.run(['ldd','-r',str(prefix/path)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
        check(result.returncode==0 and not re.search('not found|undefined symbol|/build/',result.stdout),
              f'Unresolved dependencies in {path}: {result.stdout}')
    print('Runtime linking verified')
