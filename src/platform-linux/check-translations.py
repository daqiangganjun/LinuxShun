#!/usr/bin/env python3
"""列出 Linux 版里缺英文或俄语的界面文案、占位符不一致和已经用不到的条目。"""

import argparse
import ast
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

PORT = Path(__file__).resolve().parent
ROOT = PORT.parents[1]
TABLE = PORT / 'i18n/Texts.inc'
RUSSIAN = PORT / 'i18n/TextsRu.inc'
LUPDATE = ROOT / 'build/deps/tools/usr/lib/qt6/bin/lupdate'
CHINESE = re.compile('[\u4e00-\u9fff]')
PLACE = re.compile(r'%L?n|%L?\d')


def table(path=TABLE):
    pairs = re.findall(r'^\{("(?:[^"\\]|\\.)*"),\n ("(?:[^"\\]|\\.)*")\},$', path.read_text(encoding='utf-8'), re.M)
    return {ast.literal_eval(source): ast.literal_eval(text) for source, text in pairs}


def messages(path):
    """每条文案：上下文、原文、译文（没有译完为空）、出处。"""
    folder = Path(path).parent
    for context in ET.parse(path).getroot().iter('context'):
        for message in context.iter('message'):
            translation = message.find('translation')
            done = translation is not None and translation.get('type') is None
            yield (context.findtext('name'), message.findtext('source') or '',
                   ''.join(translation.itertext()).strip() if done else '',
                   [f"{(folder / x.get('filename')).resolve()}:{x.get('line')}" for x in message.findall('location')])


def sources(build):
    """源码。配置时按 Linux 改写过的文件用改写后的副本。"""
    copies = [path for folder in ('app/linux', 'integration', 'capture/qt610', 'gestures/qml', '.')
              for path in (build / folder).glob('*') if path.suffix in ('.cpp', '.qml')]
    yield from copies
    replaced = {path.name for path in copies}
    # 上游源码看改过名的镜像，本移植的看原件。
    upstream = [path for path in (build / 'mirror/src').rglob('*') if 'platform-linux' not in path.parts]
    for path in [*upstream, *PORT.rglob('*')]:
        if path.suffix in ('.cpp', '.h', '.qml', '.inc') and 'tests' not in path.parts and path.is_file() and path.name not in replaced:
            yield path


def main():
    parser = argparse.ArgumentParser(description='Check that every Linux text has English and Russian translations.')
    parser.add_argument('--build-dir', type=Path, required=True)
    build = parser.parse_args().build_dir.resolve()
    known = {}
    for catalog in [build / 'app/linux/linuxshun_en.ts', *(build / 'mirror/src').rglob('*_en.ts')]:
        for context, source, text, _ in messages(catalog):
            if text:
                known.setdefault(source, set()).add(context)
    texts = table()
    # brand/Overrides.inc 整句改写的文字自带英文。
    fixed = {ast.literal_eval(source) for source in re.findall(r'^\{("(?:[^"\\]|\\.)*"),',
                                                            (PORT / 'brand/Overrides.inc').read_text(encoding='utf-8'), re.M)}
    problems = []
    with tempfile.TemporaryDirectory(dir=build) as folder:
        files = Path(folder) / 'files'
        files.write_text('\n'.join(map(str, sources(build))), encoding='utf-8')
        found = Path(folder) / 'found.ts'
        subprocess.run([LUPDATE, '-silent', '-no-obsolete', '-locations', 'absolute', f'@{files}', '-ts', found],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        used = set()
        for context, source, _, places in messages(found):
            used.add(source)
            if not CHINESE.search(source) or source in texts or source in fixed:
                continue
            # lupdate 猜不准上游部分类的命名空间。上游文案以目录为准，本移植的文件必须对得上上下文。
            ours = any(str(PORT) in place or (str(build) in place and '/mirror/' not in place) for place in places)
            named = known.get(source, ())
            if not named or (ours and not any(f'::{name}'.endswith(f'::{context}') for name in named)):
                problems.append(f'{places[0] if places else context}: no English for {source!r}')
    for source, text in texts.items():
        if source not in used:
            problems.append(f'{TABLE}: unused entry {source!r}')
        if CHINESE.search(text) or sorted(PLACE.findall(source)) != sorted(PLACE.findall(text)):
            problems.append(f'{TABLE}: check the English of {source!r}')
    for source in re.findall(r'^\{"(?:windows|files)",\n ("(?:[^"\\]|\\.)*"),', (PORT / 'i18n/DesktopTexts.inc').read_text(encoding='utf-8'), re.M):
        if ast.literal_eval(source) not in used:
            problems.append(f'DesktopTexts.inc: unused entry {source}')
    russian = table(RUSSIAN)
    for source in texts.keys() | fixed:
        if source not in russian:
            problems.append(f'{RUSSIAN}: no Russian for {source!r}')
    for source, text in russian.items():
        if source not in texts and source not in fixed:
            problems.append(f'{RUSSIAN}: unused entry {source!r}')
        if CHINESE.search(text) or sorted(PLACE.findall(source)) != sorted(PLACE.findall(text)):
            problems.append(f'{RUSSIAN}: check the Russian of {source!r}')
    print('\n'.join(problems) or f'{len(texts)} Linux texts have English and Russian')
    return bool(problems)


if __name__ == '__main__':
    sys.exit(main())
