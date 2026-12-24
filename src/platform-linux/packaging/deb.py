#!/usr/bin/env python3
"""从已编译的 Release 目标构建 Debian 二进制包。"""
from datetime import datetime, timezone
from email.utils import format_datetime
import base
import gzip
import signal
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
MAINTAINER = 'LinuxShun Maintainers <daqiangganjun@users.noreply.github.com>'
HOMEPAGE = 'https://github.com/daqiangganjun/LinuxShun'
PROGRAMS = ('WinShun', 'WinShunCapture', 'WinShunExtract', 'WinShunClipboard')
# QML 插件、平台插件和按需启动的系统程序不会出现在 ELF NEEDED 里。
RUNTIME = '''qml6-module-qtqml qml6-module-qtqml-models qml6-module-qtqml-workerscript
qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-templates qml6-module-qtquick-window
qml6-module-qtquick-layouts qml6-module-qtquick-effects qml6-module-qtquick-shapes
libqt6sql6-sqlite qt6-svg-plugins qt6-wayland qt6-qpa-plugins ca-certificates pkexec openssl
python3 at-spi2-core apt hicolor-icon-theme'''.split()


def output(*args, **kw):
    return subprocess.check_output(args, text=True, **kw).strip()


def dependencies(work, files):
    (work/'debian/control').write_text('Source: linuxshun\nSection: utils\nPriority: optional\nMaintainer: '
                                      + MAINTAINER + '\n\nPackage: linuxshun\nArchitecture: amd64\nDescription: Desktop search\n')
    deps = output('dpkg-shlibdeps', '-O', '-ldebian/linuxshun/usr/lib/linuxshun',
                  *[f'-e{f.relative_to(work)}' for f in files], cwd=work)
    if not deps.startswith('shlibs:Depends='):
        raise ValueError('Cannot determine shared library dependencies')
    direct = deps.split('=', 1)[1].split(', ')
    extra = set(RUNTIME) | {item for item in direct if re.fullmatch('[a-z0-9.+-]+', item)}
    direct = [item for item in direct if item not in extra]
    runtime = [f'{pkg} (>= {version})' for pkg, version in base.versions(extra).items()]
    for lib in ['libqt6core6t64', 'libqt6qml6']:
        provides = output('dpkg-query', '-W', '-f=${Provides}', lib)
        abi = re.search(r'qt6-(?:base|declarative)-private-abi \(= [^)]*\)', provides)
        if not abi:
            raise ValueError(f'Missing Qt private ABI: {lib}')
        runtime.append(abi[0])
    return ', '.join(sorted(set(direct + runtime)))


def documentation(prefix, version):
    doc = prefix/'share/doc/linuxshun'
    doc.mkdir(parents=True)
    shutil.copyfile(HERE/"README.Debian", doc/"README.Debian")
    licenses = prefix/'share/licenses/linuxshun'
    notices = []
    for name in sorted(licenses.rglob('*')):
        if name.is_file():
            try:
                notice = name.read_text(encoding='utf-8-sig')
            except UnicodeDecodeError:
                notice = name.read_text(encoding='latin-1')
            notices.append(f'\n----- {name.relative_to(licenses)} -----\n\n' + notice)
    (doc/'copyright').write_text(f'LinuxShun\nSource: {HOMEPAGE}\n\n' + (licenses/'LICENSE').read_text() +
        '\nComplete third-party copyright notices and terms for PDFium, the Alibaba font,\n'
        'Phosphor, OpenCC, microtex, miniz, ZXing and zstd are included in\n'
        '/usr/share/doc/linuxshun/third-party-notices.gz. Standard license texts are\n'
        'also available under /usr/share/common-licenses/Apache-2.0 and GPL-2.\n')
    (doc/'third-party-notices.gz').write_bytes(gzip.compress('\n'.join(notices).encode(), mtime=0))
    for name in sorted(licenses.rglob('*'), reverse=True):
        if name.is_dir(): name.rmdir()
        else: name.unlink()
    licenses.rmdir()
    licenses.parent.rmdir()
    date = datetime.fromtimestamp(int(os.environ.get('SOURCE_DATE_EPOCH', datetime.now().timestamp())), timezone.utc)
    change = (f'linuxshun ({version}) resolute; urgency=medium\n\n'
              '  * Native desktop search, clipboard and capture for Plasma Wayland.\n\n'
              f' -- {MAINTAINER}  {format_datetime(date)}\n')
    (doc/'changelog.gz').write_bytes(gzip.compress(change.encode(), mtime=0))
    man = prefix/'share/man/man1'
    man.mkdir(parents=True)
    for name, summary in zip((*PROGRAMS, "linuxshun-before-uninstall"), ('search files and launch applications', 'capture the screen', 'extract document text', 'keep copied data available', 'close a session and restore shortcuts before uninstalling')):
        page = (f'.TH {name.upper()} 1 "{date:%Y-%m-%d}" "LinuxShun {version}"\n.SH NAME\n'
                f'{name} \\- {summary}\n.SH SYNOPSIS\n.B {name}\n.SH DESCRIPTION\n'
                + ('Use the tray menu to configure search and keyboard shortcuts.\n.SH OPTIONS\n'
                   '.TP\n.B \\-\\-background\nStart without opening the panel.\n.TP\n.B \\-\\-quit\nQuit the running instance.\n'
                   if name == 'WinShun' else 'Pass the optional profile to WinShun and request a clean shutdown.\n' if name == 'linuxshun-before-uninstall' else 'Helper used by WinShun. Start it from the application.\n'))
        (man/f'{name}.1.gz').write_bytes(gzip.compress(page.encode(), mtime=0))


def validate(prefix):
    for f in prefix.rglob('*'):
        if f.is_symlink():
            raise ValueError(f'Unexpected link: {f}')
        if not f.is_file():
            continue
        if f.name.endswith(('.debug', '.pdb', '.o', '.a', '.pyc')) or f.name.startswith('tst_'):
            raise ValueError(f'Unexpected development file: {f.name}')
        data = f.read_bytes()
        for codec in ('utf-8', 'utf-16le', 'utf-16be'):
            if str(ROOT).encode(codec) in data or str(Path.home()).encode(codec) in data:
                raise ValueError(f'Build path in {f.name}')
    for desktop in (prefix/'share/applications').glob('*.desktop'):
        entry = desktop.read_text()
        executable = 'WinShunCapture' if desktop.name.endswith('.capture.desktop') else 'WinShun'
        if f'Exec="/usr/bin/{executable}"' not in entry:
            raise ValueError(f'Wrong Exec: {desktop.name}')
        if executable == 'WinShunCapture' and 'X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2' not in entry:
            raise ValueError('Missing KWin permissions')


def build(out, dest):
    version = (out/'package-version').read_text().strip()
    if not re.fullmatch(r'\d+\.\d+\.\d+\.\d+', version):
        raise ValueError('Invalid version')
    name = f'linuxshun_{version}_amd64.deb'
    tmp = (ROOT/'build/pkg').resolve()
    if tmp != ROOT/'build/pkg':
        raise ValueError('Unexpected staging directory')
    work = Path(tempfile.mkdtemp(dir=tmp, prefix='deb-'))
    try:
        stage_package(work, out, dest, name, version)
    finally:
        if work.resolve() != work or work.parent != tmp or work.is_mount():
            raise ValueError('Unsafe staging directory')
        for item in sorted(work.rglob('*'), reverse=True):
            if item.is_symlink() or item.is_file():
                item.unlink()
            else:
                item.rmdir()
        work.rmdir()


def stage_package(work, out, dest, name, version):
    print('Staging in', work, flush=True)
    stage = work/'debian/linuxshun'
    prefix = stage/'usr'
    cmake = ROOT/'build/deps/tools/usr/bin/cmake'
    subprocess.run([cmake, '--install', out, '--prefix', '/usr'], check=True,
                   env=dict(os.environ, DESTDIR=str(stage), LD_LIBRARY_PATH=str(cmake.parents[1]/'lib/x86_64-linux-gnu')))
    libs = prefix/'lib/linuxshun'
    files = [prefix/'bin'/prog for prog in PROGRAMS] + [libs/'access-worker', libs/'libpdfium.so']
    control = stage/'DEBIAN'
    control.mkdir()
    if hashlib.sha256(files[-1].read_bytes()).hexdigest() != 'e995a89f11d48605a79a0e44f101ca3a621e5c3ef9ee311a1405e03b44dc5b19':
        raise ValueError('Review PDFium dependencies before changing the bundled library')
    overrides = prefix/'share/lintian/overrides'
    overrides.mkdir(parents=True)
    shutil.copyfile(HERE/'lintian-overrides', overrides/'linuxshun')
    for target in files:
        subprocess.run(['strip', '--strip-unneeded', '--remove-section=.gnu_debuglink', target], check=True)
        if '.debug_' in output('readelf', '-WS', target):
            raise ValueError(f'Debug data in {target}')
    for prog in ('package-session', 'login', 'install-update'):
        shutil.copyfile(HERE/prog, libs/prog)
        (libs/prog).chmod(0o755)
    shutil.copyfile(HERE/'login.desktop', prefix/'share/linuxshun/login.desktop')
    for script in ('postinst', 'prerm', 'postrm'):
        shutil.copyfile(HERE/script, control/script)
        (control/script).chmod(0o755)
    documentation(prefix, version)
    validate(prefix)
    prefix.chmod(0o755)
    sums = []
    for item in sorted(prefix.rglob('*')):
        if item.is_dir():
            item.chmod(0o755)
            continue
        item.chmod(0o755 if item.parent.name == 'bin' or item.name in ('package-session','login','install-update','access-worker') else 0o644)
        sums.append(hashlib.md5(item.read_bytes(), usedforsecurity=False).hexdigest() + '  ' + str(item.relative_to(stage)))
    (control/'md5sums').write_text('\n'.join(sums) + '\n')
    depends = dependencies(work, files)
    base.verify(depends)
    size = output('du', '-sk', prefix).split()[0]
    (control/'control').write_text(f'''Package: linuxshun
Version: {version}
Section: utils
Priority: optional
Architecture: amd64
Maintainer: {MAINTAINER}
Homepage: {HOMEPAGE}
Installed-Size: {size}
Depends: {depends}
Recommends: kdialog, plasma-workspace
Description: Desktop search and screen capture for Plasma Wayland
 LinuxShun indexes file names and document contents, launches applications
 and provides a clipboard history and a native screen capture tool.
''')
    package = work/name
    subprocess.run(['dpkg-deb', '--root-owner-group', '--threads-max=2', '-Zxz', '-z3', '--build', stage, package], check=True)
    subprocess.run(['lintian', '--tag-display-limit', '0', '--fail-on', 'error', package], cwd=work, check=True)
    dest.mkdir(parents=True, exist_ok=True)
    os.replace(package, dest/name)
    print('Built', dest/name)


if __name__ == '__main__':
    os.umask(0o022)
    for sig in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, signal.default_int_handler)
    build(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
