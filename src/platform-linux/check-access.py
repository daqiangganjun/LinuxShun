#!/usr/bin/env python3
"""插件接口登记表的检查：每个权限都在表里、说法齐全且有英俄译文，插件文档里的权限表与它一致。

用法：check-access.py [--write]    --write 按登记表重写两份文档里的表
"""
import ast
from pathlib import Path
import re
import sys

PORT = Path(__file__).resolve().parent
ROOT = PORT.parents[1]
BEGIN, END = '<!-- linux-permissions -->', '<!-- /linux-permissions -->'
LEVELS = {'zh': {'Normal': '普通', 'Sensitive': '敏感', 'Dangerous': '高危'},
          'en': {'Normal': 'Normal', 'Sensitive': 'Sensitive', 'Dangerous': 'High risk'}}
HEADS = {'zh': ('权限', '名称', '敏感程度', '能做什么', '能拿到什么数据', '官方插件（不在沙箱里）'),
         'en': ('Permission', 'Name', 'Sensitivity', 'What it can do', 'What data it gets', 'Official plugins (not sandboxed)')}
ENFORCED = {'zh': {True: '经 LinuxShun 代办，能拦住', False: '自己直接做，仅声明'},
            'en': {True: 'Done by LinuxShun, enforced', False: 'Done directly, declared only'}}
ENTRY = re.compile(r'\{P::(\w+), Level::(\w+), (true|false), (nullptr|"\w+"),\s*'
                   + r'\s*'.join([r'QT_TRANSLATE_NOOP\("Access", ("(?:[^"\\]|\\.)*")\),?'] * 3) + r'\}', re.S)


def read(path):
    return path.read_text(encoding='utf-8')


def table(path):
    pairs = re.findall(r'^\{("(?:[^"\\]|\\.)*"),\n ("(?:[^"\\]|\\.)*")\},$', read(path), re.M)
    return {ast.literal_eval(source): ast.literal_eval(text) for source, text in pairs}


def markdown(entries, names, english, language):
    say = (lambda text: text) if language == 'zh' else (lambda text: english[text])
    rows = [f'| {" | ".join(HEADS[language])} |', '|' + '---|' * len(HEADS[language])]
    for value, level, hosted, name, data, action in entries:
        rows.append(f'| `{names[value]}` | {say(name)} | {LEVELS[language][level]} | {say(action)} | {say(data)} | '
                    f'{ENFORCED[language][hosted]} |')
    return '\n'.join(rows)


def main():
    header = read(ROOT / 'src/plugin/Manifest.h')
    values = re.findall(r'^\s+(\w+) = 1u << \d+', header[header.index('enum class Permission'):header.index('struct Permissions')], re.M)
    names = dict(re.findall(r'\{Permission::(\w+), u"([^"]+)"\}', read(ROOT / 'src/plugin/Manifest.cpp')))
    entries = [(m[0], m[1], m[2] == 'true', *map(ast.literal_eval, m[4:]))
               for m in ENTRY.findall(read(PORT / 'access/Registry.cpp'))]
    english, russian = table(PORT / 'i18n/Texts.inc'), table(PORT / 'i18n/TextsRu.inc')
    problems = []
    registered = [e[0] for e in entries]
    for value in values:
        if value not in names:
            problems.append(f'Manifest.cpp: no name for Permission::{value}')
        if registered.count(value) != 1:
            problems.append(f'access/Registry.cpp: Permission::{value} must have exactly one entry')
    for value, _, _, *texts in entries:
        for text in texts:
            if not text:
                problems.append(f'access/Registry.cpp: empty text for {value}')
            elif text not in english or text not in russian:
                problems.append(f'access/Registry.cpp: {value} lacks English or Russian for {text!r}')
    if not problems:
        for language, document in (('zh', 'docs/plugins.md'), ('en', 'docs/plugins.en.md')):
            path = ROOT / document
            body = read(path)
            if BEGIN not in body or END not in body:
                problems.append(f'{document}: missing {BEGIN} markers')
                continue
            head, rest = body.split(BEGIN, 1)
            current, tail = rest.split(END, 1)
            wanted = '\n' + markdown(entries, names, english, language) + '\n'
            if current != wanted:
                if '--write' in sys.argv:
                    path.write_text(head + BEGIN + wanted + END + tail, encoding='utf-8')
                else:
                    problems.append(f'{document}: the permission table differs, run check-access.py --write')
    print('\n'.join(problems) or f'{len(entries)} permissions are registered and documented')
    return bool(problems)


if __name__ == '__main__':
    sys.exit(main())
