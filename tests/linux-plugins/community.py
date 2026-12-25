#!/usr/bin/env python3
"""下载并校验插件库里的 Python 和 Node 社区插件，备好 installed-community 要用的文件夹。
用法：community.py <index.json> <新文件夹>，再 LINUXSHUN_COMMUNITY=<新文件夹> 跑
installed-test.sh <build> <port> installed-community。包是不可信代码，这里只存不解压。"""
import hashlib
import json
from pathlib import Path
import re
import sys
from urllib.request import Request, urlopen


def event(kind, control, **values):
    return {'type': kind, 'id': control, 'windowId': 'main', 'values': values}


VAULT, SHOTS = '@WORK@/owned/vault', '@WORK@/owned/shots'
TRIALS = [
    dict(id='hypocrisychao.radix', queries=['jz 255', 'jz 0xff']),
    dict(id='xhelyz.labor-tax', queries=['lw 5000', 'lw 税后 5000']),
    dict(id='888bik.obsidian-quicknote', queries=['note hello', 'daily ', 'todo buy milk'], enter='todo buy milk', settings={'vault_1': VAULT}),
    dict(id='cola-ace.exchangerate', queries=['hl 100 usd', 'hl 1000 jpy'], linger=3500),
    dict(id='me.ai-ask', queries=['ai ', 'ai hello'], enter='ai hello'),
    dict(id='me.todo', queries=['todo 买牛奶 明天', 'db '], enter='todo 买牛奶 明天', pick='买牛奶', linger=900),
    dict(id='anghost.translate', queries=['ot hello world'], linger=500, wait=5000),
    dict(id='terryteng.calendarnotes', queries=['calendarnotes '], enter='calendarnotes ',
         events=[event('click', 'day-2026-12-25'), {'press': '保存', 'text': '开会 orbit'}]),
    dict(id='wei.stepmgt', queries=['step '], enter='step ', settings={'@folder': SHOTS},
         events=[event('change', 'docTitle', docTitle='orbit'), event('click', 'reimportFolder', srcFolder=SHOTS),
                 event('click', 'exportWord', srcFolder=SHOTS)]),
    dict(id='learning-kai.obsidian-todo', queries=['td write report', 'td ', '倒计时 5'], enter='td write report', pick='添加待办',
         settings={'vault': VAULT}),
    dict(id='alexzz96.space-colon', queries=['colon '], wait=4000),
    dict(id='crazy-zxx.themeauto', queries=['主题 '], wait=4000),
    dict(id='lanke.shortcut-panel', queries=['捷径 '], wait=4000),
]

index = json.loads(Path(sys.argv[1]).read_text('utf-8'))
out = Path(sys.argv[2])
out.mkdir()
listed = {plugin['id']: plugin for plugin in index['plugins']}
chosen = []
for trial in TRIALS:
    plugin = listed[trial['id']]
    if not re.fullmatch(r'[a-z0-9.-]+', plugin['id']) or not plugin['url'].startswith('https://github.com/'):
        sys.exit(f'Unexpected entry: {plugin["id"]}')
    with urlopen(Request(plugin['url'], headers={'User-Agent': 'curl/8'}), timeout=60) as reply:
        package = reply.read(plugin['size'] + 1)
    if len(package) != plugin['size'] or hashlib.sha256(package).hexdigest() != plugin['sha256'].lower():
        sys.exit(f'Checksum mismatch: {plugin["id"]}')
    name = plugin['id'] + '.wsplugin'
    (out / name).write_bytes(package)
    chosen.append({**plugin, 'url': name})
    print('Verified', plugin['id'], plugin['version'], flush=True)
(out / 'index.json').write_text(json.dumps({**index, 'plugins': chosen}, ensure_ascii=False), 'utf-8')
(out / 'trials.json').write_text(json.dumps(TRIALS, ensure_ascii=False), 'utf-8')
