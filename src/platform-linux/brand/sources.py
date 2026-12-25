#!/usr/bin/env python3
"""不走翻译器的字面量里的产品名：只替换 tr() 之外的。identifiers.py 生成镜像时调用。"""

from pathlib import Path
import re

TOKEN = re.compile(r'''//[^\n]*|/\*.*?\*/|"(?:[^"\\\n]|\\.)*"|'(?:[^'\\\n]|\\.)+'|\b(?:tr|qsTr|qsTranslate|translate|QT_TR\w*|QT_TRANSLATE\w*)\s*\(|[()]''', re.S)
HAN = '[一-鿿]'
NAME = re.search(r'kName = "([^"]+)"', (Path(__file__).with_name('Brand.h')).read_text(encoding='utf-8'))[1]


def renamed(literal, name):
    literal = re.sub(f'({HAN})Win顺', lambda m: f'{m[1]} {name}', literal)
    literal = re.sub(f'Win顺({HAN})', lambda m: f'{name} {m[1]}', literal)
    literal = literal.replace('Win顺', name).replace('win顺', name.lower())
    # 后面紧跟字母、点、斜杠的是程序名、路径等内部标识。
    return re.sub(r'(?<![A-Za-z/\\.])WinShun(?=[ \'’,，:：)）]|"$)', name, literal)


def literals(code):
    """tr() 之外的字符串字面量。"""
    depth = 0
    for found in TOKEN.finditer(code):
        token = found[0]
        if depth:
            # tr() 的原文是译文目录的键，保持原样。
            depth += 1 if token.endswith('(') else -1 if token == ')' else 0
        elif token.endswith('(') and len(token) > 1:
            depth = 1
        elif token.startswith('"') and token != '"WinShun"':
            yield found


def rewrite(code, name):
    pieces, last = [], 0
    for found in literals(code):
        pieces += code[last:found.start()], renamed(found[0], name)
        last = found.end()
    return ''.join(pieces) + code[last:]

