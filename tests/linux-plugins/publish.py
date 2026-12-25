#!/usr/bin/env python3
"""library.py 与 publish-library.py：用临时密钥生成，对着替身 gh 演练、发布、重发。不联网。"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
PACKAGING = HERE.parents[1]/'src/platform-linux/packaging'

# 只实现发布脚本用到的几个子命令，仓库内容放在 FAKE_GH 目录里。
FAKE_GH = '''#!/usr/bin/env python3
import base64, json, os, shutil, sys
from pathlib import Path
store = Path(os.environ['FAKE_GH'])
args = sys.argv[1:]
with (store/'log').open('a') as log:
    log.write(' '.join(args[:4]) + chr(10))
def option(name):
    return args[args.index(name)+1]
if args[:2] == ['repo', 'view']:
    print('{}')
elif args[0] == 'api':
    path = store/'files'/args[-1 if '--method' not in args else 3].split('/contents/')[1]
    if '--method' in args:
        body = json.load(sys.stdin)
        path.parent.mkdir(exist_ok=True)
        path.write_bytes(base64.b64decode(body['content']))
    elif path.is_file():
        print(json.dumps({'content': base64.b64encode(path.read_bytes()).decode(), 'sha': 'x'}))
    else:
        sys.exit('HTTP 404: Not Found')
elif args[0] == 'release':
    action, tag = args[1], args[2]
    folder = store/'releases'/tag
    if action == 'view':
        if not folder.is_dir():
            sys.exit('release not found')
        print(json.dumps({'assets': [{'name': p.name} for p in folder.iterdir()]}))
    elif action == 'create':
        folder.mkdir(parents=True)
    elif action == 'upload':
        for name in args[3:args.index('--repo')]:
            target = folder/Path(name).name
            if target.exists() and '--clobber' not in args:
                sys.exit('asset already exists')
            shutil.copyfile(name, target)
    elif action == 'download':
        shutil.copyfile(folder/option('--pattern'), Path(option('--dir'))/option('--pattern'))
else:
    sys.exit('unexpected')
'''


def main():
    work = Path(tempfile.mkdtemp(prefix='publish-'))
    try:
        run(work)
    finally:
        shutil.rmtree(work)
    print('Plugin library publishing passed')


def run(work):
    key = work/'key.pem'
    subprocess.run(['openssl', 'genpkey', '-algorithm', 'EC', '-pkeyopt', 'ec_paramgen_curve:P-256', '-out', key],
                   check=True, stderr=subprocess.DEVNULL)
    subprocess.run([sys.executable, HERE/'official.py', work, key], check=True)
    library = work/'1.0.0'
    index = json.loads((library/'index.json').read_text())
    item = index['plugins'][0]
    assert item['author'] == 'daqiangganjun' and item['review'] == 'official' and not item['bundled']
    assert set(item['files']) == {'plugin.json', 'README.md', 'LinuxShunDemo', 'desktop/org.linuxshun.demo.desktop',
                                  'mime/org.linuxshun.demo.xml'}, item['files']
    assert 'Copyright (c) 2026 LingCore\nCopyright (c) 2026 daqiangganjun\n' in (library/'LICENSE').read_text()
    # 同样的内容打出同样的包。
    first = (library/'linuxshun.demo-1.0.0.wsplugin').read_bytes()
    subprocess.run([sys.executable, HERE/'official.py', work, key], check=True)
    assert (library/'linuxshun.demo-1.0.0.wsplugin').read_bytes() == first

    hub = work/'hub'
    (hub/'releases').mkdir(parents=True)
    (hub/'log').touch()
    (work/'bin').mkdir()
    (work/'bin/gh').write_text(FAKE_GH)
    (work/'bin/gh').chmod(0o755)
    env = dict(os.environ, FAKE_GH=str(hub), PATH=f"{work/'bin'}:{os.environ['PATH']}")

    def publish(*extra):
        return subprocess.run([sys.executable, PACKAGING/'publish-library.py', library, '--public-key', key, *extra],
                              env=env, capture_output=True, text=True)

    dry = publish()
    assert dry.returncode == 0 and 'Dry run' in dry.stdout and not (hub/'log').read_text(), dry
    # 不用测试公钥时按编进程序的公钥核对，测试列表过不了。
    wrong = subprocess.run([sys.executable, PACKAGING/'publish-library.py', library], env=env, capture_output=True, text=True)
    assert wrong.returncode and 'signature' in wrong.stderr, wrong
    done = publish('--execute')
    assert done.returncode == 0 and 'Published the list' in done.stdout, done
    log = (hub/'log').read_text()
    assert log.index('release upload linuxshun.demo-v1.0.0') < log.index('release upload index'), log
    assert (hub/'releases/index/index.json').read_bytes() == (library/'index.json').read_bytes()
    assert (hub/'files/README.md').is_file()
    again = publish('--execute')
    assert again.returncode == 0 and 'Already published' in again.stdout and 'Unchanged README.md' in again.stdout, again
    (hub/'releases/linuxshun.demo-v1.0.0/linuxshun.demo-1.0.0.wsplugin').write_bytes(b'other')
    (hub/'releases/index/index.json').write_bytes(b'old list')
    refused = publish('--execute')
    assert refused.returncode and 'different content' in refused.stderr, refused
    assert (hub/'releases/index/index.json').read_bytes() == b'old list'
    (library/'linuxshun.demo-1.0.0.wsplugin').write_bytes(b'damaged')
    damaged = publish()
    assert damaged.returncode and 'does not match' in damaged.stderr, damaged


if __name__ == '__main__':
    main()
