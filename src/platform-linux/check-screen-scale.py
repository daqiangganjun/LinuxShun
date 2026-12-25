#!/usr/bin/env python3
"""分数缩放下屏幕倍率只能从 decor::screenScale / WinScreen 取。合并上游后有新的读法时这里报出来。"""

import argparse
import importlib.util
import json
from pathlib import Path
import re
import sys

PORT = Path(__file__).resolve().parent
ROOT = PORT.parents[1]
QML = re.compile(r'(?<!Win)Screen\.devicePixelRatio')
CPP = re.compile(r'(?:[Ss]creen\w*(?:\(\))?\s*(?:->|\.)|qGuiApp\s*->|qApp\s*->)\s*devicePixelRatio\(\)')
# 平台主题不接受应用指定的配色，只能经 decor::setColorScheme。
SCHEME = re.compile(r'->\s*setColorScheme\(')
# 只用来挑字体度量缓存，不决定任何像素尺寸。
ALLOWED = {('src/app/Elide.cpp', 'qGuiApp->devicePixelRatio()')}


def main():
    parser = argparse.ArgumentParser(description='Reject integer screen scales in the Linux build.')
    parser.add_argument('--build-dir', type=Path, required=True)
    build = parser.parse_args().build_dir.resolve()
    spec = importlib.util.spec_from_file_location('upstream', PORT / 'check-upstream.py')
    upstream = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(upstream)
    problems = []

    for qrc in build.rglob('*.qrc'):
        for name in re.findall(r'<file[^>]*>([^<]+\.qml)</file>', qrc.read_text(encoding='utf-8')):
            path = (qrc.parent / name)
            if not path.is_file():  # 删掉的目标留下的旧清单
                continue
            for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
                if QML.search(line.split('//')[0]):
                    problems.append(f'{path}:{number}: Screen.devicePixelRatio; pass this file through scale_qml')

    units = [Path(e['file']) for e in json.loads((build / 'compile_commands.json').read_text(encoding='utf-8'))]
    names = {u.name for u in units if build in u.parents}
    compiled = {u.resolve() for u in units}
    for path in sorted((ROOT / 'src').rglob('*')):
        if path.suffix not in ('.cpp', '.h', '.inc') or {'probes', 'tests', 'decor'} & set(path.parts):
            continue
        if path.suffix == '.cpp' and path not in compiled and path.name not in names:
            continue
        if re.search(r'Test|Preview(Probe)?\.|Probe', path.name):
            continue
        lines = path.read_bytes().split(b'\n')
        relative = path.relative_to(ROOT).as_posix()
        for number, (line, skipped) in enumerate(zip(lines, upstream.excluded(lines, True)), 1):
            found = None if skipped else CPP.search(line.decode('utf-8', 'replace').split('//')[0])
            if found and (relative, found[0]) not in ALLOWED:
                problems.append(f'{relative}:{number}: {found[0]}; use decor::screenScale for pixel math')
            if not skipped and SCHEME.search(line.decode('utf-8', 'replace').split('//')[0]):
                problems.append(f'{relative}:{number}: QStyleHints::setColorScheme; use decor::setColorScheme')

    for problem in problems:
        print(problem)
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
