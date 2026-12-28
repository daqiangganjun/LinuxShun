#!/usr/bin/env python3
"""按与程序相同的规则改写全部可见文字，列出仍带 Windows 说法或旧名称的条目。"""

import argparse
import ast
import json
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parent))
from sources import literals

BRAND = Path(__file__).resolve().parent
PORT = BRAND.parent
ROOT = PORT.parents[1]
STRING = r'("(?:[^"\\]|\\.)*")'

LEFT = re.compile(r'Win顺|(?<![/.])WinShun(?![A-Za-z]|[.-][A-Za-z])|(?<![A-Za-z_])Windows(?![A-Za-z_])|(?<![A-Za-z])Win(?![A-Za-z0-9_顺])')

# 确实在说 Windows、原项目或另一个产品的文字：(其中一段, 理由)。整句改写见 Overrides.inc，它们同样放行。
ALLOWED = [
    ('这是 Windows 程序', 'the plugin really is a Windows program'),
    ('Windows 专用', 'the plugin really uses a Windows-only API'),
    ('Linux、Windows', 'sync works between Linux and Windows computers'),
    ('Linux and Windows', 'sync works between Linux and Windows computers'),
    ('Windows To Go', 'name of a Windows disk layout'),
    ('Walk Through Windows', 'KWin action id'),
    ('另一台 Windows', 'sync peer'),
]


def entries(name, fields):
    pattern = r'^\{' + r',\s*'.join([STRING] * fields) + r'\},$'
    return [tuple(map(ast.literal_eval, found))
            for found in re.findall(pattern, (BRAND / name).read_text(encoding='utf-8'), re.M)]


TERMS = [(language, re.compile(pattern, re.ASCII), replacement) for language, pattern, replacement in entries('Terms.inc', 3)]
OVERRIDES = {source: (zh, en) for source, zh, en in entries('Overrides.inc', 3)}


def rewrite(text, language):
    for spoken, pattern, replacement in TERMS:
        if spoken == language:
            text = pattern.sub(replacement, text)
    return text


def shown(source, text, language):
    """界面最终显示的文字，与 LinuxTexts.h 的顺序一致。整句改写过的视为已核对。"""
    return None if source in OVERRIDES else rewrite(text, language)


def catalog_texts(build):
    for path in (build / 'mirror/src').rglob('*.ts'):
        language = path.stem.rsplit('_', 1)[-1]
        if language not in ('en', 'ru'):
            continue
        for message in ET.parse(path).getroot().iter('message'):
            source = message.findtext('source') or ''
            yield f'{path.name} (zh)', shown(source, source, 'zh')
            translation = message.find('translation')
            if translation is not None and translation.get('type') is None:
                for form in translation.findall('numerusform') or [translation]:
                    yield f'{path.name} ({language})', shown(source, form.text or '', language)
    for source, text in re.findall(r'^\{' + STRING + r',\s*' + STRING + r'\},$',
                                   (PORT / 'i18n/Texts.inc').read_text(encoding='utf-8'), re.M):
        source, text = ast.literal_eval(source), ast.literal_eval(text)
        yield 'Texts.inc (zh)', shown(source, source, 'zh')
        yield 'Texts.inc (en)', shown(source, text, 'en')
    for source, text in re.findall(r'^\{' + STRING + r',\s*' + STRING + r'\},$',
                                   (PORT / 'i18n/TextsRu.inc').read_text(encoding='utf-8'), re.M):
        yield 'TextsRu.inc (ru)', shown(ast.literal_eval(source), ast.literal_eval(text), 'ru')


def manifest_texts(build):
    def walk(value, language):
        if isinstance(value, str):
            yield language, value
        elif isinstance(value, list):
            for item in value:
                yield from walk(item, language)
        elif isinstance(value, dict):
            for key, item in value.items():
                yield from walk(item, key if key in ('zh', 'en', 'ru') else language)

    for path in (build / 'share/linuxshun/plugins').glob('*/plugin.json'):
        manifest = json.loads(path.read_text(encoding='utf-8'))
        for key in ('name', 'description', 'commands', 'settings', 'permissions'):
            for language, text in walk(manifest.get(key, []), 'zh'):
                yield f'{path.parent.name} ({key})', rewrite(text, language)
        if manifest.get('author') == 'LingCore':
            yield f'{path.parent.name} (author)', 'Windows: original author left in manifest'
        if 'LingCore' in manifest.get('homepage', ''):
            yield f'{path.parent.name} (homepage)', 'Windows: original homepage left in manifest'


def literal_texts(build):
    """不经过翻译器的字面量：Linux 版自己的文件，以及实际编进去的 QML。"""
    skip = re.compile(r'Test|test|Fixture|/brand/|/i18n/|\.cmake$')
    paths = [p for p in PORT.rglob('*') if p.suffix in ('.cpp', '.h', '.qml', '.in', '.desktop', '.json') and not skip.search(str(p))
             and p.name != 'upstream-gaps.json']
    paths.append(PORT / 'integration/Install.cmake')
    replaced = {p.name: p for folder in ('app/linux', 'plugins/brand', 'capture/brand', 'gestures/qml') for p in (build / folder).glob('*.qml')}
    for qml in (build / 'mirror/src').rglob('*.qml'):
        if 'platform-linux' not in qml.parts and 'probes' not in qml.parts and not qml.name.endswith('Preview.qml'):
            paths.append(replaced.get(qml.name, qml))
    translated = re.compile(r'qsTr|qsTranslate|\btr\(|QT_TR|translate\(|qWarning|qDebug|qInfo|qCritical')
    for path in paths:
        previous = ''
        for number, line in enumerate(path.read_text(encoding='utf-8', errors='replace').splitlines(), 1):
            stripped = line.strip()
            if not stripped.startswith(('//', '#', '*')) and not translated.search(line) and not translated.search(previous):
                if path.suffix in ('.in', '.desktop'):
                    if re.match(r'(Name|Comment|GenericName|Description)(\[[a-zA-Z_]+\])?=', stripped):
                        yield f'{path}:{number}', stripped
                else:
                    for text in re.findall(STRING, re.sub(r'(^|\s)//.*', '', line)):
                        # 路径、模块名和进程名是内部标识。
                        if ' ' in text or re.search(r'[一-鿿]', text):
                            yield f'{path}:{number}', text
            previous = stripped if stripped.endswith('(') else ''


def compiled_texts(build):
    """编进去的上游 C++ 里不经过翻译器的旧名称。上游新增了而这里没处理的会在这里出现。"""
    # 运行时改写：协议元数据、ws 的 Text、AI 设置说明。其余是 Windows 专用的数据迁移和窗口标题。
    handled = ('mcp/McpServer.cpp', 'mcp/relay/main.cpp', 'app/AiSettings.cpp', 'cli/Args.cpp', 'cli/Commands.cpp', 'cli/Help.cpp',
               'cli/Plugin.cpp', 'cli/Status.cpp', 'core/ClipStore.cpp', 'capture-plugin/LineWindow.cpp', 'capture-plugin/LineZoom.cpp')
    for entry in json.loads((build / 'compile_commands.json').read_text(encoding='utf-8')):
        path = (Path(entry['directory']) / entry['file']).resolve()
        if path.suffix != '.cpp' or not path.is_file() or path.is_relative_to(PORT) or 'probes' in path.parts or 'tests' in path.parts:
            continue
        if not path.is_relative_to(build / 'mirror/src') and not path.is_relative_to(build / 'upstream'):
            continue
        if str(path).endswith(handled):
            continue
        code = path.read_text(encoding='utf-8-sig', errors='replace')
        for found in literals(code):
            if re.search(r'Win顺', found[0]) and not re.search(r'q(Warning|Debug|Info|Critical)', code[code.rfind('\n', 0, found.start()):found.start()]):
                yield f'{path}:{code.count(chr(10), 0, found.start()) + 1}', found[0]


def donation_problems(build):
    """捐赠按钮不能再有动作，页面里不能再带原作者的收款和网站地址。"""
    rules = {'DonateButton.qml': r'button\.clicked\(\)', 'DonateSideKey.qml': r'key\.clicked\(\)',
             'Gleaning.qml': r'afdian|lcstp|qm\.qq\.com/q/\w+"\s*\)|wechat-reward|MacShun',
             'GleaningPage.qml': r'qqCard\.open\(\)'}
    for name, pattern in rules.items():
        text = re.sub(r'(^|\s)//.*', '', (build / 'app/linux' / name).read_text(encoding='utf-8'))
        for found in re.findall(pattern, text):
            yield f'{name}: donation or author service entry still active: {found}'


def main():
    parser = argparse.ArgumentParser(description='List visible texts that still use Windows wording or the old name.')
    parser.add_argument('--build-dir', type=Path, required=True)
    build = parser.parse_args().build_dir.resolve()
    problems, checked = set(donation_problems(build)), 0
    for source in (catalog_texts(build), manifest_texts(build), literal_texts(build), compiled_texts(build)):
        for where, text in source:
            checked += 1
            if text and LEFT.search(text) and not any(part in text for part, _ in ALLOWED):
                problems.add(f'{where}: {text!r}')
    print('\n'.join(sorted(problems)) or f'{checked} texts checked, no Windows wording or old name left')
    return bool(problems)


if __name__ == '__main__':
    sys.exit(main())
