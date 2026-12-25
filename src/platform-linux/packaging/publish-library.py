#!/usr/bin/env python3
"""把 library.py 生成的目录发到插件库仓库。默认只演练，不联网；--execute 才用 gh 上传。

可重复执行：内容相同的包跳过；先传完并回读校验所有包，最后才换列表。仓库需事先建好。
"""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.parse import urlsplit

import library

FILES = ('README.md', 'README.en.md', 'LICENSE', 'THIRD-PARTY-NOTICES.txt')
INDEX = ('index.json.sig', 'index.json')


def check(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify_signature(index, signature, point):
    record = json.loads(signature)['signatures'][0]
    raw = base64.b64decode(record['signature'])
    check(len(raw) == 64, 'Unexpected signature length')

    def integer(value):
        value = value.lstrip(b'\0') or b'\0'
        value = b'\0' + value if value[0] & 0x80 else value
        return bytes([2, len(value)]) + value

    body = integer(raw[:32]) + integer(raw[32:])
    spki = bytes.fromhex('3059301306072a8648ce3d020106082a8648ce3d03010703420004') + point
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        (folder/'key.der').write_bytes(spki)
        (folder/'sig').write_bytes(bytes([0x30, len(body)]) + body)
        result = subprocess.run(['openssl', 'dgst', '-sha256', '-keyform', 'DER', '-verify', folder/'key.der', '-signature', folder/'sig'],
                                input=index, stdout=subprocess.DEVNULL)
    check(result.returncode == 0, 'The list signature does not check against the key built into LinuxShun')


def load(folder, point):
    index = (folder/'index.json').read_bytes()
    verify_signature(index, (folder/'index.json.sig').read_bytes(), point)
    packages = []
    for item in json.loads(index)['plugins']:
        url = urlsplit(item['url'])
        parts = url.path.split('/')
        check(url.scheme == 'https' and url.netloc == 'github.com' and '/'.join(parts[1:3]) == library.REPOSITORY,
              f"Package address is not in {library.REPOSITORY}: {item['url']}")
        tag, name = parts[-2], parts[-1]
        check((folder/name).is_file() and digest(folder/name) == item['sha256'], f'Package does not match the list: {name}')
        packages.append((tag, folder/name, item))
    for name in FILES:
        check((folder/name).is_file(), f'Missing {name}')
    return packages


class Hub:
    def __init__(self, repository):
        self.repository = repository

    def gh(self, *args, missing=False, **kw):
        result = subprocess.run(['gh', *args], capture_output=True, **kw)
        if result.returncode == 0:
            return result.stdout
        error = result.stderr.decode(errors='replace')
        if missing and any(t in error.lower() for t in ('not found', 'http 404', 'could not resolve')):
            return None
        raise ValueError(f"gh {' '.join(args[:3])} failed: {error.strip()}")

    def assets(self, tag):
        out = self.gh('release', 'view', tag, '--repo', self.repository, '--json', 'assets', missing=True)
        return None if out is None else {a['name'] for a in json.loads(out)['assets']}

    def release(self, tag, title):
        assets = self.assets(tag)
        if assets is None:
            self.gh('release', 'create', tag, '--repo', self.repository, '--title', title, '--notes', title)
            assets = set()
        return assets

    def upload(self, tag, *files, replace=False):
        self.gh('release', 'upload', tag, *map(str, files), '--repo', self.repository, *(['--clobber'] if replace else []))

    def download(self, tag, name):
        with tempfile.TemporaryDirectory() as folder:
            self.gh('release', 'download', tag, '--repo', self.repository, '--pattern', name, '--dir', folder)
            return (Path(folder)/name).read_bytes()

    def put(self, path, data):
        """仓库里的文件；内容没变就不提交。"""
        url = f'repos/{self.repository}/contents/{path}'
        have = self.gh('api', url, missing=True)
        # 不写明的话 GitHub 会用账号的主邮箱署名，公开出去。
        person = {'name': library.AUTHOR, 'email': f'{library.AUTHOR}@users.noreply.github.com'}
        body = {'message': f'Update {path}', 'content': base64.b64encode(data).decode(), 'author': person, 'committer': person}
        if have is not None:
            have = json.loads(have)
            if base64.b64decode(have['content']) == data:
                return False
            body['sha'] = have['sha']
        self.gh('api', '--method', 'PUT', url, '--input', '-', input=json.dumps(body).encode())
        return True


def publish(folder, packages, replace):
    hub = Hub(library.REPOSITORY)
    check(hub.gh('repo', 'view', hub.repository, '--json', 'name', missing=True) is not None,
          f'Repository {hub.repository} does not exist. Create it first: gh repo create {hub.repository} --public')
    for name in FILES:
        print(('Updated ' if hub.put(name, (folder/name).read_bytes()) else 'Unchanged ') + name)
    for tag, path, item in packages:
        assets = hub.release(tag, f"{item['id']} {item['version']}")
        if path.name in assets:
            if hashlib.sha256(hub.download(tag, path.name)).hexdigest() == item['sha256']:
                print('Already published', path.name)
                continue
            # 同一版本换内容会让装过的人对不上记录，默认拒绝。
            check(replace, f'{path.name} is published with different content. Raise the plugin version, or pass --replace')
        hub.upload(tag, path, replace=replace)
        check(hashlib.sha256(hub.download(tag, path.name)).hexdigest() == item['sha256'], f'Read-back mismatch: {path.name}')
        print('Uploaded', path.name)
    hub.release('index', 'Plugin list')
    for name in INDEX:
        hub.upload('index', folder/name, replace=True)
    for name in INDEX:
        check(hashlib.sha256(hub.download('index', name)).hexdigest() == digest(folder/name), f'Read-back mismatch: {name}')
    print('Published the list')


def main():
    parser = argparse.ArgumentParser(description='Publish the LinuxShun plugin library with gh.')
    parser.add_argument('folder', nargs='?', type=Path, default=library.ROOT/'dist/plugin-library')
    parser.add_argument('--execute', action='store_true', help='really upload; without it only the plan is printed')
    parser.add_argument('--replace', action='store_true', help='replace a published package of the same version')
    parser.add_argument('--public-key', help='PEM private or public key to check the list with (tests)')
    args = parser.parse_args()
    folder = args.folder.resolve()
    point = library.compiled_key()
    if args.public_key:
        flags = ['-pubin'] if 'PUBLIC KEY' in Path(args.public_key).read_text() else ['-pubout']
        point = subprocess.check_output(['openssl', 'pkey', '-in', args.public_key, *flags, '-outform', 'DER'])[-64:]
    packages = load(folder, point)
    if not args.execute:
        print(f'Dry run. Repository {library.REPOSITORY}, nothing is sent.')
        for name in FILES:
            print('  would update repository file', name)
        for tag, path, _ in packages:
            print(f'  would upload {path.name} to release {tag}')
        print('  would then replace index.json.sig and index.json in release index, and read both back')
        print('Run again with --execute to publish.')
        return
    publish(folder, packages, args.replace)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, subprocess.CalledProcessError, OSError) as error:
        sys.exit(f'Error: {error}')
