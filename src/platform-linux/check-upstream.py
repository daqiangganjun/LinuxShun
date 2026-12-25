#!/usr/bin/env python3
"""检查上游文件里既未直接编译、又没有被 Linux 提取的区间。"""

import argparse
import base64
from collections import defaultdict
import difflib
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

PORT = Path(__file__).resolve().parent
ROOT = PORT.parents[1]
MANIFEST = PORT / 'upstream-gaps.json'
sys.path.insert(0, str(PORT / 'brand'))
import identifiers

DIRECTIVE = re.compile(r'^\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)')
WINDOWS = {'WIN32', '_WIN32', '_WIN64', '_MSC_VER', 'Q_OS_WIN', 'Q_OS_WIN32', 'Q_OS_WIN64', '0'}
LINUX = {'__linux__', 'Q_OS_LINUX', '__unix__', 'Q_OS_UNIX', '1'}


def condition(kind, expression):
    """只认平台条件。对不确定的表达式保守地检查两边。"""
    expr = re.split(r'//|/\*', expression)[0].strip()
    match = re.fullmatch(r'(!?)\s*(?:defined\s*)?\(?\s*(\w+)\s*\)?', expr)
    if not match or match[2] not in WINDOWS | LINUX:
        return None
    return (match[2] in LINUX) ^ bool(match[1]) ^ (kind == 'ifndef')


def excluded(lines, compiled):
    # 栈中记住外层是否被排除、是否已经选中过分支。
    stack = []
    skip = not compiled
    for number, line in enumerate(lines, 1):
        match = DIRECTIVE.match(line.decode("utf-8", "replace")) if compiled else None
        if not match:
            yield skip
            continue
        kind, expr = match.groups()
        if kind in ('if', 'ifdef', 'ifndef'):
            outer, taken = skip, False
        elif stack:
            outer, taken = stack.pop()
        else:
            raise ValueError(f'unmatched #{kind} on line {number}')
        if kind == 'endif':
            skip = outer
        else:
            value = True if kind == 'else' else condition(kind, expr)
            stack.append((outer, None if taken is None or value is None else taken or value))
            skip = outer or taken is not False or value is not True
        yield outer
    if stack:
        raise ValueError('unterminated conditional')


def gaps(source, anchors, compiled):
    # CMake 允许片段相交，也允许一个锚点从行中开始。
    used = bytearray(len(source))
    for first, after in anchors:
        start, end = source.find(first), source.find(after)
        if start < 0 or end <= start:
            raise ValueError(f'missing or reversed anchors {first!r} ... {after!r}')
        used[start:end] = b'\x01' * (end - start)
    lines = source.splitlines(keepends=True)
    offset = 0
    for number, (line, skip) in enumerate(zip(lines, excluded(lines, compiled), strict=True), 1):
        end = offset + len(line)
        if skip:
            for part in re.finditer(b'\x00+', used[offset:end]):
                yield number, line[part.start():part.end()]
        offset = end


def fingerprint(rows):
    intervals, hints = [], bytearray()
    digest = hashlib.sha256()
    for number, text in rows:
        if not intervals or intervals[-1][1] + 1 != number:
            intervals.append([number, number])
            digest.update(b'\0')
        intervals[-1][1] = number
        digest.update(text)
        # 整体 SHA-256 判定变化。行摘要只用于在没有旧源码时定位差异。
        hints.extend(hashlib.sha256(text).digest()[:4])
    encoded = base64.b64encode(hints).decode('ascii')
    return {'ranges': intervals, 'sha256': digest.hexdigest(),
            'lines': [encoded[i:i+128] for i in range(0, len(encoded), 128)]}


def signatures(entry):
    data = base64.b64decode(''.join(entry['lines']), validate=True)
    return [data[i:i+4] for i in range(0, len(data), 4)]


def show_changes(path, old, current, rows):
    if current is None:
        print(f'{path}: removed block source, previous gaps: {old["ranges"]}')
        return
    if old is None:
        print(f'{path}: new block source, gaps: {current["ranges"]}')
        for number, line in rows:
            print(f'{path}:{number}: + {line.decode("utf-8", "replace").rstrip()}')
        return
    before = [i for first, last in old['ranges'] for i in range(first, last + 1)]
    diff = difflib.SequenceMatcher(None, signatures(old), signatures(current))
    shown = False
    for tag, a, b, c, d in diff.get_opcodes():
        if tag == 'equal':
            continue
        if a < b:
            print(f'{path}:{before[a]}-{before[b-1]}: previous uncovered lines removed or changed')
        for number, text in rows[c:d]:
            print(f'{path}:{number}: + {text.decode("utf-8", "replace").rstrip()}')
        shown = True
    if not shown:
        print(f'{path}: uncovered boundaries changed: {current["ranges"]}')


def mirrored(build):
    """改名镜像里的文件 -> 源码树里的原件。"""
    table = build / 'mirror/files.tsv'
    rows = (line.split('\t') for line in table.read_text(encoding='utf-8').splitlines()) if table.is_file() else ()
    return {build / 'mirror' / copy: ROOT / original for copy, original in rows}


def build_sources(build, commands):
    """翻译单元和 Ninja 记录的实际包含文件。忽略旧配置残留的目标。"""
    files, objects = set(), set()
    originals = mirrored(build)
    for cmd in commands:
        base = Path(cmd["directory"])
        source = (base / cmd["file"]).resolve()
        source = originals.get(source, source)
        files.add(source)
        if cmd.get("output"):
            objects.add((base / cmd["output"]).resolve())
        # 保留目录的构建副本可精确定位原件，不能用 main.cpp 等同名文件猜测。
        if source.is_relative_to(build / 'upstream'):
            files.add(ROOT / 'src' / source.relative_to(build / 'upstream'))
            continue
        for part in ('app', 'core', 'plugin', 'capture', 'capture-plugin'):
            original = ROOT / 'src' / part / source.name
            if build in source.parents and original.is_file():
                files.add(original)
    cache = (build / 'CMakeCache.txt').read_text(encoding='utf-8')
    ninja = re.search(r'^CMAKE_MAKE_PROGRAM:FILEPATH=(.+)$', cache, re.M)
    if ninja and (build / '.ninja_deps').is_file():
        deps = subprocess.check_output([ninja[1], '-t', 'deps'], cwd=build)
        prefix = b'    ' + bytes(build / 'mirror/src') + b'/'
        headers = set()
        active = True
        for line in deps.splitlines():
            if not line.startswith(b' '):
                active = (not objects or (build / line.partition(b': #deps ')[0].decode()).resolve() in objects)
            elif active and line.startswith(prefix):
                headers.add(line[4:])
        files.update(originals.get(Path(p.decode()), Path(p.decode())) for p in headers)
    # 构建前也能检查头文件，不受预编译头和增量构建缓存影响。
    for path in (ROOT / 'src').rglob('*.h'):
        if PORT not in path.parents and re.search(rb'(?m)^\s*#\s*if.*(?:_WIN32|Q_OS_WIN|__linux__|Q_OS_LINUX)', path.read_bytes()):
            files.add(path)
    return {p for p in files if (ROOT/'src') in p.parents and PORT not in p.parents and p.is_file()}


def main():
    parser = argparse.ArgumentParser(description='Check upstream code outside Linux builds and extracted blocks.')
    parser.add_argument('--build-dir', type=Path, default=ROOT / 'build/native-port')
    parser.add_argument('--update', action='store_true', help='Record reviewed gaps after configuring CMake.')
    args = parser.parse_args()
    catalog = args.build_dir / 'upstream-blocks.tsv'
    commands = args.build_dir / 'compile_commands.json'
    if not catalog.is_file() or not commands.is_file():
        parser.error('Configure the Linux CMake project first or specify --build-dir.')
    compiled = build_sources(args.build_dir.resolve(), json.loads(commands.read_text(encoding='utf-8')))
    direct = {p.relative_to(ROOT).as_posix() for p in compiled
              if p.suffix in {'.c', '.cpp', '.cc', '.hpp', '.h', '.inc', '.cxx'}
              and re.search(rb'(?m)^\s*#\s*(?:if|elif).*\b(?:WIN32|_WIN32|_WIN64|_MSC_VER|Q_OS_WIN\w*|__linux__|Q_OS_LINUX|Q_OS_UNIX)\b', p.read_bytes())}
    blocks = defaultdict(list)
    for row in catalog.read_text(encoding='utf-8').splitlines():
        name, first, after = row.split('\t')
        blocks[name].append((bytes.fromhex(first), bytes.fromhex(after)))
    if not blocks:
        parser.error('Empty upstream block catalog.')
    previous = {} if args.update else json.loads(MANIFEST.read_text(encoding='utf-8'))
    current = {}
    changed = False
    for name in sorted(direct | blocks.keys() | previous.keys()):
        rows = []
        if name in blocks or name in direct:
            path = ROOT / name
            source = path.read_bytes().replace(b'\r\n', b'\n')
            source = identifiers.rename(source.decode('utf-8'), path.suffix).encode('utf-8')
            try:
                rows = list(gaps(source, blocks.get(name, []), path.resolve() in compiled))
            except ValueError as exc:
                parser.error(f'{name}: {exc}')
            if rows or name in blocks:
                current[name] = fingerprint(rows)
        if not args.update and previous.get(name, {}).get('sha256') != current.get(name, {}).get('sha256'):
            changed = True
            show_changes(name, previous.get(name), current.get(name), rows)
    if changed:
        print('Review uncovered upstream changes, then run check-upstream.py --update.')
        return 1
    if args.update:
        MANIFEST.write_text(json.dumps(current, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')
    count = sum(len(entry['ranges']) for entry in current.values())
    print(f'{"Recorded" if args.update else "Checked"} {count} gaps in {len(current)} files '
          f'({sum(map(len, blocks.values()))} blocks)')
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (ValueError, KeyError, OSError) as exc:
        sys.exit(f'Upstream check failed: {exc}')
