#!/usr/bin/env python3
"""内部标识改名的唯一规则和允许清单。

mirror：把上游的 src、plugins、tests、skills 生成一份改过名的构建镜像，原件一个字节不动。
check ：扫描安装前缀，仍带旧名且不在允许清单里的就失败。
"""

import argparse
import os
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import sources

ROOT = Path(__file__).resolve().parents[3]
MIRRORED = ('src', 'plugins', 'tests', 'skills')
# 镜像里原样指回源码树的目录：没有要改的内容，但上游 CMake 按相对位置找它们。
LINKED = ('cmake', 'third_party', 'resources', 'tools', 'docs')
CODE = {'.c', '.cc', '.cpp', '.h', '.hpp', '.inc', '.qml', '.js', '.mjs'}
TEXT = {'.json', '.md', '.ts', '.txt', '.py', '.ps1', '.toml', '.ini', '.xml', '.qrc', '.in', '.rc', '.manifest', '.svg'}

# 允许保留旧名的地方：(正则, 理由)。改了会断兼容，或说的就是原项目。
KEEP = [
    # 第三方插件 SDK：文件名、模块成员和函数名是插件代码里直接写的。
    (r'\bwinshun\.(?:h|py)\b|\bWinShun\.psm1\b', 'plugin SDK file names'),
    # 代码字符串里的 SDK 用法，前面可能紧挨着转义出来的换行。
    (r'(?:\b|(?<=\\n))winshun\.(?:item|reply|query|serve|settings|notify|hide|debug|log|wide)\b', 'Python/C++ SDK members'),
    (r'(?:\b|(?<=\\n))(?:winshun::|(?:from|import) (?:\w+, *)*winshun\b)', 'SDK namespace and module'),
    (r'\b[A-Z][a-z]+-WinShun[A-Za-z]*', 'PowerShell SDK cmdlets'),
    # 插件协议。
    (r'(?<![\w./\\-])winshun/(?:tool|hotkeys|log|notify|progress|refresh|status|settings|recycle-bin)\b', 'protocol method and place names'),
    (r'(?<![\w.-])winshun:(?!//)', 'permission names and links plugins may return'),
    (r'\bminWinShun\b|\bmin_winshun\b', 'manifest and index field'),
    (r'\{u"winshun"_s, m_options\.version\}', 'host version field of initialize'),
    # 原项目的链接、署名和它发布的文件。
    (r'https?://[^\s"\'<>()`\]]*(?:LingCore|lcstp)[^\s"\'<>()`\]]*', 'links to the original project'),
    (r'(?i:\blingcore[./]winshun(?:-plugins)?)', 'original repository'),
    (r'\bWinShun-ocr-ppocr[\w.-]*', 'release asset of the original project'),
    (r'\{u"winshun"_s, u"WinShun"_s, (?=u"https://github\.com/LingCore/)', 'web shortcut to the original project'),
    (r'"WINSHUN github"', 'test search for the original project link'),
    (r'原项目 WinShun|fork 自 WinShun|fork of WinShun|forked from WinShun|Original project: WinShun|форк WinShun|Оригинальный проект: WinShun|\[WinShun\](?=\(https://github\.com/LingCore)', 'attribution'),
]

# 程序名、设置目录、缓存和套接字用全小写；其余按原来的大小写换。顺序执行。
LOWER = [
    (r'(set(?:Organization|Application)Name\((?:u|QStringLiteral\()?)"WinShun"', r'\1"linuxshun"'),
    (r'(UserScope,\s*(?:u|QStringLiteral\()?)"WinShun"((?:_s|\))?,\s*(?:u|QStringLiteral\()?)"WinShun"', r'\1"linuxshun"\2"linuxshun"'),
    (r'(sibling\((?:u)?)"WinShun"', r'\1"linuxshun"'),
    (r'\bbin/WinShun(?![\w*])', 'bin/linuxshun'),
    (r'\bWinShun\.ini\b', 'linuxshun.ini'),
    (r'(GenericDataLocation\)\s*\+\s*(?:u|QStringLiteral\()?)"/WinShun(?=[/"])', r'\1"/linuxshun'),
    (r'(?<![\w-])WinShun(?=/linuxshun\.ini)', 'linuxshun'),
]
GENERIC = [('WINSHUN', 'LINUXSHUN'), ('WinShun', 'LinuxShun'), ('Winshun', 'Linuxshun'), ('winshun', 'linuxshun')]

# 名字长了两个字符后要跟着改的常数，只在测试里：{镜像前的路径: [(原文, 改为)]}。原文不见了就停下。
LENGTHS = {
    'tests/tst_cli.cpp': [('u"me.hello       0.1.0', 'u"me.hello         0.1.0')],
    'tests/tst_cloudbackup.cpp': [('path.mid(13)', 'path.mid(15)'), ('rest.mid(18)', 'rest.mid(20)')],
    'tests/tst_clothesline.cpp': [('fileName().left(8)', 'fileName().left(10)')],
}

# 测试的期望值：tr() 原文没经过翻译器、样例文件里的用户文字，都还是原样。最后套用。
EXPECTED = {
    'tests/tst_annotate.cpp': [('LinuxShun 存的，升级后才能编辑', 'Win顺 存的，升级后才能编辑'),
                               ('这不是 LinuxShun 的标注文件', '这不是 Win顺 的标注文件'), ('你好\\nLinuxShun', '你好\\nWin顺')],
    'tests/tst_switches.cpp': [('logind 权限和 Plasma 电源管理', 'logind 权限和桌面电源管理')],
    'tests/tst_core.cpp': [('score(u"w"_s, hotkey)', 'score(u"l"_s, hotkey)'),
                           ('score(u"s"_s, hotkey), -1', 'score(u"q"_s, hotkey), -1')],
}

_KEEP = re.compile('|'.join(f'(?:{pattern})' for pattern, _ in KEEP))
_TOKEN = re.compile(r'R"(?P<mark>\w*)\((?s:.*?)\)(?P=mark)"|' + sources.TOKEN.pattern, re.S)
_IMPORT = re.compile(r'^(\s*import )WinShun\b', re.M)


def protect(text):
    kept = []
    def hide(found):
        kept.append(found[0])
        return f'\x00{len(kept) - 1}\x00'
    return _KEEP.sub(hide, text), kept


def restore(text, kept):
    return re.sub('\x00(\\d+)\x00', lambda m: kept[int(m[1])], text)


# 上游界面里到处直接写着图标的资源名。本移植的图标是位图，界面里的跟随深浅色主题；
# Qt 只替 SVG 按缩放取高分辨率，位图要自己乘上。
_LOGO = re.compile(r'"qrc:/branding/logo\.svg"(\n *)sourceSize\.width: width\n *sourceSize\.height: height\n')


def logos(text, name):
    if name == 'Theme.qml':
        text = text.replace('"qrc:/branding/logo.svg"', '(dark ? "qrc:/branding/logo-dark.png" : "qrc:/branding/logo.png")')
    elif name.endswith('.qml'):
        text = _LOGO.sub(lambda m: '(Theme.dark ? "qrc:/branding/logo-dark.png" : "qrc:/branding/logo.png")'
                         + m[1]+'sourceSize.width: Math.round(width * Screen.devicePixelRatio)'
                         + m[1]+'sourceSize.height: Math.round(height * Screen.devicePixelRatio)\n', text)
        if '"qrc:/branding/logo.svg"' in text:
            raise SystemExit(f'Review the logo in {name}')
    if name == 'TitleBar.qml':
        for before, after in (
                ('bar.iconSource : bar.frame.icon)',
                 'bar.iconSource : Theme.dark ? bar.frame.icon.replace("/logo.png", "/logo-dark.png") : bar.frame.icon)'),
                ('sourceSize.width: pixels / dpr', 'sourceSize.width: String(source).endsWith(".png") ? pixels : pixels / dpr'),
                ('sourceSize.height: pixels / dpr', 'sourceSize.height: String(source).endsWith(".png") ? pixels : pixels / dpr')):
            if before not in text:
                raise SystemExit('Review the title bar icon')
            text = text.replace(before, after)
    if name == 'PreviewClipboard.cpp':
        text = text.replace('== QUrl(u"qrc:/branding/logo.svg"_s)', '.fileName().startsWith(u"logo"_s)')
    return text.replace('/branding/logo.svg', '/branding/logo.png')


def plain(text):
    for old, new in GENERIC:
        text = text.replace(old, new)
    return text


def rename(text, suffix):
    """按文件类型改名。代码只改字符串字面量，类名、宏和命名空间不动。"""
    if not re.search('winshun', text, re.I):
        return text
    text, kept = protect(text)
    for pattern, replacement in LOWER:
        text = re.sub(pattern, replacement, text, flags=re.M)
    if suffix in CODE:
        # QML 和 JS 原样打进程序，注释也要换；C++ 只换字面量。
        marks = ('"', "'", 'R"') + (('//', '/*') if suffix in ('.qml', '.js', '.mjs') else ())
        text = _TOKEN.sub(lambda m: plain(m[0]) if m[0].startswith(marks) else m[0], text)
        text = _IMPORT.sub(r'\1LinuxShun', text)
    else:
        text = plain(text)
    return restore(text, kept)


def rename_path(relative):
    text, kept = protect(relative)
    return restore(plain(text), kept)


def converted(path):
    """镜像里一个文件应有的内容。SDK 是给第三方插件用的协议，原样保留。"""
    data = path.read_bytes()
    suffix = path.suffix.lower()
    if suffix not in CODE | TEXT or (path.parent.name == 'plugins-sdk' and suffix != '.md'):
        return data
    try:
        text = data.decode('utf-8')
    except UnicodeDecodeError:
        return data
    result = logos(rename(text, suffix), path.name)
    for before, after in LENGTHS.get(path.relative_to(ROOT).as_posix(), ()):
        if before not in result:
            raise SystemExit(f'Review LENGTHS for {path.name}: {before}')
        result = result.replace(before, after)
    # 不经过翻译器的字面量里的 Win顺；tr() 的原文是译文目录的键，保持原样。
    if suffix in CODE and 'Win顺' in result:
        result = sources.rewrite(result, sources.NAME)
    for before, after in EXPECTED.get(path.relative_to(ROOT).as_posix(), ()):
        if before not in result:
            raise SystemExit(f'Review EXPECTED for {path.name}: {before}')
        result = result.replace(before, after)
    return result.encode('utf-8') if result != text else data


def originals():
    for top in MIRRORED:
        for folder, names, files in os.walk(ROOT / top):
            names[:] = sorted(n for n in names if n != '__pycache__' and Path(folder, n) != ROOT / 'src/platform-linux')
            for name in sorted(files):
                yield Path(folder, name)


def mirror(output):
    output.mkdir(parents=True, exist_ok=True)
    wanted, table = set(), []
    for path in originals():
        relative = path.relative_to(ROOT).as_posix()
        target = output / rename_path(relative)
        data = converted(path)
        wanted.add(target)
        table.append(f'{target.relative_to(output).as_posix()}\t{relative}\n')
        if not target.is_file() or target.read_bytes() != data:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        mode = path.stat().st_mode & 0o777
        if target.stat().st_mode & 0o777 != mode:
            target.chmod(mode)  # 测试脚本和替身命令要保持可执行
    for top in MIRRORED:
        for stale in (output / top).rglob('*'):
            if stale.is_file() and stale not in wanted and not {'__pycache__', 'platform-linux'} & set(stale.parts):
                stale.unlink()
    for name in LINKED:
        link = output / name
        if not link.is_symlink():
            link.symlink_to(ROOT / name)
    # 上游文件里的 "../platform-linux/..." 照样指到本移植的源码。
    port = output / 'src/platform-linux'
    if not port.is_symlink():
        port.symlink_to(ROOT / 'src/platform-linux')
    (output / 'files.tsv').write_text(''.join(table), encoding='utf-8')


def sections(data):
    """只取 ELF 的数据段：符号表和调试信息里的 C++ 名字用户看不到。"""
    offset, = struct.unpack_from('<Q', data, 40)
    size, count, names = struct.unpack_from('<HHH', data, 58)
    headers = [struct.unpack_from('<IIQQQQ', data, offset + i * size) for i in range(count)]
    table = headers[names][4]
    for name, _, _, _, start, length in headers:
        label = data[table + name:data.index(b'\0', table + name)]
        if label.startswith((b'.rodata', b'.data', b'qtmetadata', b'.qtmetadata', b'.qtversion')):
            yield data[start:start + length]


def strings(blob):
    # 按 UTF-8 整段取，免得“原项目 WinShun”在中文处断开、认不出是署名。
    yield from (m.decode('utf-8', 'replace') for m in re.findall(rb'[^\x00-\x08\x0a-\x1f\x7f]{4,}', blob))
    # UTF-16 也要连着中文一起取，QString 字面量总是两字节对齐。
    yield from re.findall('[^\x00-\x1f\ufffd]{4,}', blob[:len(blob) & ~1].decode('utf-16-le', 'replace'))


def allowed_lines():
    """原样打包进程序的 SDK，其中带旧名的行整行放行。"""
    lines = set()
    for path in (ROOT / 'src/plugins-sdk').iterdir():
        if path.suffix in ('.py', '.h', '.psm1'):
            lines.update(line.strip() for line in path.read_text(encoding='utf-8-sig').splitlines())
    return lines


# 二进制里额外放行：typeinfo 里带长度前缀的 C++ 命名空间（SDK 的 winshun、上游的 winshunuri）。
BINARY = re.compile(r'(?<=[A-Z_])\d+winshun(?:uri)?')
OLD = re.compile('winshun', re.I)


def leftovers(prefix):
    sdk = allowed_lines()
    for path in sorted(prefix.rglob('*')):
        relative = path.relative_to(prefix).as_posix()
        if OLD.search(_KEEP.sub('', relative)):
            yield f'{relative}: file name'
        if path.is_symlink():
            if OLD.search(_KEEP.sub('', os.readlink(path))):
                yield f'{relative}: link target {os.readlink(path)}'
            continue
        if not path.is_file():
            continue
        data = path.read_bytes()
        if data.startswith(b'\x7fELF'):
            found = (text for blob in sections(data) for text in strings(blob))
        elif path.suffix.lower() in CODE | TEXT | {'.desktop', '.sh', ''}:
            found = data.decode('utf-8', 'replace').splitlines()
        else:
            continue
        for text in found:
            if OLD.search(text) and text.strip() not in sdk and OLD.search(BINARY.sub('', _KEEP.sub('', text))):
                yield f'{relative}: {text.strip()[:160]!r}'


def main():
    parser = argparse.ArgumentParser(description='Rename internal identifiers in a build mirror, or check an install prefix.')
    parser.add_argument('command', choices=('mirror', 'check'))
    parser.add_argument('directory', type=Path)
    arguments = parser.parse_args()
    if arguments.command == 'mirror':
        mirror(arguments.directory.resolve())
        return 0
    prefix = arguments.directory.resolve()
    if not (prefix / 'bin/linuxshun').is_file():
        parser.error(f'Not an install prefix: {prefix}')
    found = sorted(set(leftovers(prefix)))
    print('\n'.join(found) or 'No old identifier left in the install prefix')
    return bool(found)


if __name__ == '__main__':
    sys.exit(main())
