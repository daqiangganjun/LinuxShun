#!/usr/bin/env python3
"""官方插件测试用的假安装树：经 library.py 打包、用临时密钥签名。"""
import argparse
import json
import os
from pathlib import Path
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'src/platform-linux/packaging'))
import library

PLUGIN = 'linuxshun.demo'
DESKTOP = '''[Desktop Entry]
Type=Application
Name=LinuxShun demo
Exec="/usr/lib/linuxshun/plugins/linuxshun.demo/LinuxShunDemo" %f
MimeType=model/x-linuxshun-demo;
'''
MIME = '''<?xml version="1.0" encoding="UTF-8"?>
<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">
<mime-type type="model/x-linuxshun-demo"><glob pattern="*.lsdemo"/></mime-type>
</mime-info>
'''


def stage(root, version):
    """返回 usr 目录。程序是系统的 true，只要是真正的 ELF。"""
    prefix = root/'usr'
    share = prefix/'share/linuxshun/plugins'/PLUGIN
    lib = prefix/'lib/linuxshun/plugins'/PLUGIN
    for folder in (share, lib, prefix/'share/applications', prefix/'share/mime/packages'):
        folder.mkdir(parents=True, exist_ok=True)
    manifest = {'manifest': 1, 'id': PLUGIN, 'name': 'Demo', 'version': version,
                'runtime': {'program': 'LinuxShunDemo', 'mode': 'resident'},
                'commands': [{'id': 'demo', 'title': 'Demo', 'keywords': ['demo']}]}
    (share/'plugin.json').write_text(json.dumps(manifest))
    (share/'README.md').write_text(f'Demo {version}\n')
    shutil.copyfile(shutil.which('true'), lib/'LinuxShunDemo')
    (lib/'LinuxShunDemo').chmod(0o755)
    (prefix/'share/applications/org.linuxshun.demo.desktop').write_text(DESKTOP)
    (prefix/'share/mime/packages/linuxshun-demo.xml').write_text(MIME)
    return prefix


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description='Make a signed plugin library for tests.')
    parser.add_argument('work', type=Path)
    parser.add_argument('key')
    parser.add_argument('--version', default='1.0.0')
    parser.add_argument('--key-id', default='test-key')
    parser.add_argument('--base-url', default='')
    args = parser.parse_args()
    library.generate(stage(args.work/('stage-' + args.version), args.version), args.work/args.version, args.key,
                     args.key_id, args.base_url)
