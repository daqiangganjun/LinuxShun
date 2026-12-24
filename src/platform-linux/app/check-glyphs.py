#!/usr/bin/env python3
"""核对所有页面的字形常量和具名图标。"""
from pathlib import Path
import re
import sys

src = Path(__file__).resolve().parents[2]
app = src / "app"
aliases = {int(n,16) for n in re.findall(r'\{0x([A-F0-9]{4}),', (app/'PhosphorAliases.h').read_text())}
names = set(re.findall(r'"([a-z0-9-]+)"', (app/'PhosphorIcons.generated.h').read_text()))
caption = {0xe921,0xe922,0xe923}
failures = []
files = list((app/'qml').rglob('*.qml')) + list((src/'capture-plugin/qml').rglob('*.qml'))
for path in files:
    for number, line in enumerate(path.read_text().splitlines(),1):
        for a,b in re.findall(r'([\ue000-\uf8ff])|(?:0x|\\u|U\+)([EeFf][0-9a-fA-F]{3})\b',line):
            code = ord(a) if a else int(b,16)
            if code not in aliases and not (path.name == 'TitleBar.qml' and code in caption):
                failures.append(f'{path.name}:{number}: missing glyph U+{code:04X}')
        for name in re.findall(r'(?:iconName:\s*"|"ph(?:-fill)?:)([a-z0-9-]+)"',line):
            if name not in names:
                failures.append(f'{path.name}:{number}: missing icon {name}')
print(f'Checked {len(files)} QML files and {len(aliases)} glyph aliases')
if failures:
    sys.exit('\n'.join(failures))
