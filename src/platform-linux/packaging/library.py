#!/usr/bin/env python3
"""从已编译的 Release 目标生成插件库：全部不随包的 .wsplugin、index.json、签名、README 和 LICENSE。

用法：LINUXSHUN_PLUGIN_SIGNING_KEY=key.pem python3 library.py [--build build/cc] [--out dist/plugin-library] [--published 上次的目录]
给了 --published 时，版本没变的插件沿用上次的包和条目，只重新生成变了的。
私钥只从这个环境变量给的文件读。上传见 publish-library.py。
"""
import argparse
import base64
from datetime import datetime, timezone
import hashlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

import layout

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'brand'))
from check import rewrite  # 界面文字的同一份改写规则

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
REPOSITORY = 'daqiangganjun/LinuxShun-plugins'
AUTHOR = 'daqiangganjun'
KEY_ID = 'linuxshun-index-2026a'
KEY_ENV = 'LINUXSHUN_PLUGIN_SIGNING_KEY'
# 插件库的分类，键是去掉前缀的编号；取值见 gallery::kCategories。
CATEGORIES = {
    'web': ['search'], 'bookmarks': ['search'], 'archive': ['files', 'search'], 'devtools': ['developer'],
    'expander': ['productivity'], 'explorer-tabs': ['windows', 'files'], 'break': ['productivity'],
    'window-find': ['windows', 'search'], 'topmost': ['windows'], 'switches': ['system'],
    'localsend': ['files'], 'semantic': ['ai', 'search'], 'ocr-search': ['images', 'search'],
    'cloudbackup': ['files'], 'sync': ['productivity', 'files'], 'models': ['images', 'files'],
    'mic-feedback': ['system'], 'localmodel': ['ai'],
}


def check(condition, message):
    if not condition:
        raise ValueError(message)


def compiled_key(key_id=KEY_ID):
    source = (ROOT/'src/plugin/IndexSignature.cpp').read_text(encoding='utf-8')
    found = re.search(r'\{u"%s", "([0-9a-f]{128})"\}' % re.escape(key_id), source)
    check(found, f'No public key {key_id} in IndexSignature.cpp')
    return bytes.fromhex(found[1])


def public_point(key):
    der = subprocess.check_output(['openssl', 'pkey', '-in', key, '-pubout', '-outform', 'DER'])
    return der[-64:]


def sign(data, key):
    """ECDSA P-256 / SHA-256，IEEE P1363 的 r||s。openssl 给的是 DER。"""
    der = subprocess.run(['openssl', 'dgst', '-sha256', '-sign', key], input=data, stdout=subprocess.PIPE, check=True).stdout
    check(der[0] == 0x30, 'Unexpected signature')
    at = 2 if der[1] < 0x80 else 2 + (der[1] & 0x7f)
    parts = []
    for _ in range(2):
        check(der[at] == 2, 'Unexpected signature')
        length = der[at+1]
        parts.append(int.from_bytes(der[at+2:at+2+length], 'big').to_bytes(32, 'big'))
        at += 2 + length
    return b''.join(parts)


def stage_build(build, work):
    """和 deb.py 一样从安装规则取文件，程序的运行路径与安装版一致。"""
    cmake = ROOT/'build/deps/tools/usr/bin/cmake'
    env = dict(os.environ, DESTDIR=str(work), LD_LIBRARY_PATH=str(cmake.parents[1]/'lib/x86_64-linux-gnu'))
    subprocess.run([cmake, '--install', build, '--prefix', '/usr'], check=True, env=env, stdout=subprocess.DEVNULL)
    prefix = work/'usr'
    # 系统没装 binutils 时用工作树里工具链带的那份。
    strip = shutil.which('strip') or cmake.parent/'x86_64-linux-gnu-strip'
    for target in layout.binaries(prefix/layout.PRIVATE):
        subprocess.run([strip, '--strip-unneeded', '--remove-section=.gnu_debuglink', target], check=True, env=env)
    return prefix


def members(prefix, plugin):
    """包内文件名到内容。share 和 lib 两处合到插件根目录，桌面条目改成安装时填写的目录。"""
    found = {}
    for root in (prefix/layout.SHARE/plugin, prefix/layout.PRIVATE/plugin):
        for path in sorted(root.rglob('*')):
            check(not path.is_symlink(), f'Unexpected link: {path}')
            if path.is_file():
                name = path.relative_to(root).as_posix()
                check(name not in found, f'Duplicate file in {plugin}: {name}')
                found[name] = path.read_bytes()
    entries, mime = layout.integrations(prefix, plugin)
    home = f'/usr/{layout.PRIVATE.as_posix()}/{plugin}'
    for entry in entries:
        found['desktop/' + entry.name] = entry.read_text(encoding='utf-8').replace(home, '@dir@').encode()
    for file in mime:
        name = file.name if file.name.startswith('org.linuxshun.') else 'org.linuxshun.' + file.name.removeprefix('linuxshun-')
        found['mime/' + name] = file.read_bytes()
    for path in layout.binaries(prefix/layout.PRIVATE/plugin):
        # 相对插件目录的搜索路径会落到用户插件目录里，沙箱插件起个同名文件夹就能塞库进来。
        for entry in ':'.join(layout.needed(path, 29)).split(':'):
            check(entry not in ('$ORIGIN', '$ORIGIN/../lib'), f'Unsafe library search path in {plugin}/{path.name}')
    for name, data in found.items():
        for text in (str(ROOT), str(Path.home())):
            check(text.encode() not in data and text.encode('utf-16le') not in data, f'Build path in {plugin}/{name}')
    return found


def package(files):
    """时间和顺序固定，同样的内容得到同样的哈希。"""
    out = io.BytesIO()
    with zipfile.ZipFile(out, 'w') as archive:
        for name, data in sorted(files.items()):
            info = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (0o100755 if data[:4] == b'\x7fELF' else 0o100644) << 16
            archive.writestr(info, data, compresslevel=9)
    return out.getvalue()


def branded(text):
    if isinstance(text, dict):
        return {language: rewrite(value, language) for language, value in text.items()}
    return rewrite(text, 'zh')


def entry(manifest, files, data, name, base, released):
    plugin, version = manifest['id'], manifest['version']
    suffix = plugin.split('.', 1)[1]
    url = f'{base}/{plugin}-v{version}/{name}' if base else f'https://github.com/{REPOSITORY}/releases/download/{plugin}-v{version}/{name}'
    item = {
        'id': plugin, 'version': version, 'name': branded(manifest['name']), 'description': branded(manifest.get('description', '')),
        'author': AUTHOR, 'repo': REPOSITORY, 'review': 'official', 'bundled': False,
        'categories': CATEGORIES.get(suffix, []),
        'keywords': sorted({k for c in manifest.get('commands', []) for k in c.get('keywords', [])}),
        'permissions': manifest.get('permissions', []),
        'url': url, 'sha256': hashlib.sha256(data).hexdigest(), 'size': len(data), 'releaseDate': released,
        'files': {n: hashlib.sha256(d).hexdigest() for n, d in sorted(files.items())},
    }
    if runtime := manifest.get('runtime'):
        item['runtime'] = {k: runtime[k] for k in ('program', 'mode') if k in runtime}
    if minimum := manifest.get('minWinShun'):
        item['minWinShun'] = minimum
    if fit := manifest.get('linux'):
        item['linux'] = fit
    return item


def localized(text, language):
    return text if isinstance(text, str) else text.get(language) or text.get('zh', '')


def readme(items, language):
    zh = language == 'zh'
    rows = '\n'.join(f"| {localized(i['name'], language)} | `{i['id']}` | {i['version']} | {localized(i['description'], language)} |"
                     for i in items)
    if zh:
        return f'''# LinuxShun 插件库

[English](README.en.md)

LinuxShun 是 [WinShun](https://github.com/LingCore/WinShun) 的非官方 Linux 移植，fork 自 WinShun（作者 LingCore，MIT 许可证），感谢原作者。
本仓库与原作者无关，问题请提到这里。安装包只内置 6 个插件，其余的在这里按需下载。

## 安装

在 LinuxShun 的“设置 → 插件 → 插件库”里点“安装”。列表带签名（`index.json.sig`），签名不对时不安装。
离线时把需要的 `.wsplugin` 和 `index.json`、`index.json.sig` 放在同一文件夹，运行 `ws plugin install <文件>`。

## 插件

| 名称 | 编号 | 版本 | 说明 |
|---|---|---|---|
{rows}

程序包在各自的 Release，列表在名为 `index` 的 Release。仅适用于 Ubuntu / Kubuntu 26.04 amd64 的 LinuxShun。

## 许可证

MIT，见 [LICENSE](LICENSE)。第三方组件见 [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt)。
'''
    return f'''# LinuxShun plugin library

[中文](README.md)

LinuxShun is an unofficial Linux port of [WinShun](https://github.com/LingCore/WinShun). It is forked from WinShun
by LingCore (MIT License). Thanks to the original author. This repository is not affiliated with them, so please report
problems here. The package ships 6 plugins, the others are downloaded from here when wanted.

## Install

In LinuxShun open Settings, Plugins, Library and press Install. The list is signed (`index.json.sig`) and nothing is
installed when the signature does not check. Offline, put the `.wsplugin` next to `index.json` and `index.json.sig`
and run `ws plugin install <file>`.

## Plugins

| Name | ID | Version | Description |
|---|---|---|---|
{rows}

Packages are attached to their own releases, the list to the release named `index`. For LinuxShun on
Ubuntu / Kubuntu 26.04 amd64 only.

## License

MIT, see [LICENSE](LICENSE). Third-party components are listed in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).
'''


def license_text():
    original = (ROOT/'LICENSE').read_text(encoding='utf-8')
    line = 'Copyright (c) 2026 LingCore\n'
    check(line in original, 'Unexpected LICENSE')
    return original.replace(line, line + f'Copyright (c) 2026 {AUTHOR}\n') if f'(c) 2026 {AUTHOR}' not in original else original


def generate(prefix, out, key, key_id=KEY_ID, base='', published=None):
    plugins = sorted(p.parent.name for p in (prefix/layout.SHARE).glob('*/plugin.json') if not layout.bundled(p.parent.name))
    check(plugins, 'No plugins for the library')
    released = datetime.fromtimestamp(int(os.environ.get('SOURCE_DATE_EPOCH', datetime.now().timestamp())),
                                      timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')
    out.mkdir(parents=True, exist_ok=True)
    for old in out.glob('*.wsplugin'):
        old.unlink()
    kept = {}
    if published:
        check(published != out, 'Use another folder for --out')
        kept = {(i['id'], i['version']): i for i in json.loads((published/'index.json').read_bytes())['plugins']}
    items = []
    for plugin in plugins:
        files = members(prefix, plugin)
        manifest = json.loads(files['plugin.json'])
        check(manifest['id'] == plugin, f'ID mismatch: {plugin}')
        name = f"{plugin}-{manifest['version']}.wsplugin"
        if old := kept.get((plugin, manifest['version'])):
            data = (published/name).read_bytes()
            check(hashlib.sha256(data).hexdigest() == old['sha256'], f'Published package changed: {name}')
            (out/name).write_bytes(data)
            items.append(old)
            continue
        data = package(files)
        (out/name).write_bytes(data)
        items.append(entry(manifest, files, data, name, base, released))
    index = json.dumps({'schema': 1, 'generated': released, 'plugins': items}, ensure_ascii=False, indent=1).encode() + b'\n'
    check(len(index) < 4 << 20, 'List too large')
    (out/'index.json').write_bytes(index)
    signature = {'schema': 1, 'file': 'index.json', 'signatures': [
        {'key': key_id, 'algorithm': 'ecdsa-p256-sha256', 'signature': base64.b64encode(sign(index, key)).decode()}]}
    (out/'index.json.sig').write_text(json.dumps(signature, indent=1) + '\n')
    (out/'README.md').write_text(readme(items, 'zh'), encoding='utf-8')
    (out/'README.en.md').write_text(readme(items, 'en'), encoding='utf-8')
    (out/'LICENSE').write_text(license_text(), encoding='utf-8')
    notices = prefix/'share/licenses'
    text = ''.join(f'\n----- {p.relative_to(notices)} -----\n\n' + p.read_text(encoding='utf-8', errors='replace')
                   for p in sorted(notices.rglob('*')) if p.is_file()) if notices.is_dir() else ''
    (out/'THIRD-PARTY-NOTICES.txt').write_text('Third-party notices of the LinuxShun build these plugins come from.\n' + text,
                                               encoding='utf-8')
    return items


def main():
    parser = argparse.ArgumentParser(description='Build the LinuxShun plugin library.')
    parser.add_argument('--build', type=Path, default=ROOT/'build/cc')
    parser.add_argument('--stage', type=Path, help='use an installed /usr tree instead of --build')
    parser.add_argument('--out', type=Path, default=ROOT/'dist/plugin-library')
    parser.add_argument('--published', type=Path, help='folder of the last published library')
    parser.add_argument('--base-url', default='', help='package URL prefix, for a local test server')
    parser.add_argument('--key-id', default=KEY_ID, help='key id written to the signature (tests)')
    args = parser.parse_args()
    key = os.environ.get(KEY_ENV)
    check(key and Path(key).is_file(), f'Set {KEY_ENV} to the private key file')
    check(args.key_id != KEY_ID or public_point(key) == compiled_key(), 'The private key does not match the public key built into LinuxShun')
    work = None
    try:
        prefix = args.stage
        if not prefix:
            (ROOT/'build/pkg').mkdir(parents=True, exist_ok=True)
            work = Path(tempfile.mkdtemp(dir=ROOT/'build/pkg', prefix='library-'))
            prefix = stage_build(args.build.resolve(), work)
        items = generate(prefix.resolve(), args.out.resolve(), key, args.key_id, args.base_url.rstrip('/'),
                         args.published and args.published.resolve())
    finally:
        if work:
            shutil.rmtree(work)
    print(f'Wrote {len(items)} plugins to {args.out}')


if __name__ == '__main__':
    os.umask(0o022)
    try:
        main()
    except (ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f'Error: {error}')
