#!/usr/bin/env python3
"""只在回环地址提供测试发行物，不调用系统授权程序。"""
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading

VERSION = '99.98.97.4'
DEB = f'linuxshun_{VERSION}_amd64.deb'
BASE = f'/daqiangganjun/LinuxShun/releases/download/v{VERSION}/'
PAYLOAD = b'!<arch>\n' + bytes(range(256)) * 2048
SUMS = f'{hashlib.sha256(PAYLOAD).hexdigest()}  {DEB}\n'.encode()


class Release(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.seen.append(self.path)
        data = self.server.assets.get(self.path)
        if data is None:
            self.send_error(404)
            return
        if data == b'redirect':
            self.send_response(302)
            self.send_header('Location', '/untrusted')
            self.end_headers()
            return
        self.send_response(200)
        self.send_header('Content-Length', len(data))
        self.end_headers()
        if self.server.cut and self.path.endswith('.deb'):
            data = data[:15]
        try:
            self.wfile.write(data)
        except (ConnectionResetError, BrokenPipeError):
            pass


def test(work, server):
    env = dict(os.environ, HOME=str(work), XDG_RUNTIME_DIR=str(work), TMPDIR=str(work),
               LINUXSHUN_UPDATE_FEED=f'http://127.0.0.1:{server.server_port}/latest',
               LINUXSHUN_TEST_INSTALLED='1', LINUXSHUN_TEST_INSTALLER=str(work/'fake-installer'))
    env.pop('LINUXSHUN_PREVIEW', None)
    for name in ['test', 'other']:
        key = work/name
        subprocess.run(['openssl', 'genpkey', '-algorithm', 'ED25519', '-out', key], check=True)
        (work/'SHA256SUMS').write_bytes(SUMS)
        subprocess.run(['openssl', 'pkeyutl', '-sign', '-inkey', key, '-rawin', '-in', work/'SHA256SUMS',
                        '-out', work/(name + '.sig')], check=True)
    pub = subprocess.check_output(['openssl', 'pkey', '-in', work/'test', '-pubout', '-outform', 'DER'])
    env['LINUXSHUN_TEST_PUB'] = pub[-32:].hex()
    fake = work/'fake-installer'
    fake.write_text("""#!/bin/sh
set -e
printf '%s\\n' "$@" > "$HOME/args"
cat > "$HOME/received"
exit "${TEST_STATUS:-0}"
""")
    fake.chmod(0o700)
    sig = (work/'test.sig').read_bytes()
    for case in ('ok', 'bad-hash', 'wrong-key', 'interrupted', 'cancel-auth', 'denied', 'installer-error',
                 'redirect', 'missing-signature', 'cancel-download', 'unsigned', 'prefix'):
        server.seen = []
        server.cut = case == 'interrupted'
        server.assets = {
            '/latest': json.dumps({'tag_name': 'v'+VERSION, 'body': 'Test',
                                   'html_url': 'https://example.invalid/ignored',
                                   'assets': [{'name': DEB, 'browser_download_url': 'https://example.invalid/ignored'}]}).encode(),
            BASE+'SHA256SUMS': SUMS,
            BASE+'SHA256SUMS.sig': (work/'other.sig').read_bytes() if case == 'wrong-key' else sig,
            BASE+DEB: PAYLOAD if case != 'bad-hash' else PAYLOAD[:-1]+b'?'}
        if case == 'redirect': server.assets[BASE+DEB] = b'redirect'
        if case == 'missing-signature': del server.assets[BASE+'SHA256SUMS.sig']
        current = env.copy()
        if case == 'prefix': current['LINUXSHUN_TEST_INSTALLED'] = '0'
        if case == 'unsigned': current.pop('LINUXSHUN_TEST_PUB')
        calls = {'ok': 0, 'cancel-auth': 126, 'denied': 127, 'installer-error': 100}
        current['TEST_STATUS'] = str(calls.get(case, 0))
        (work/'received').unlink(missing_ok=True)
        args = [sys.argv[1], '--package']
        if case == 'cancel-download': args.append('--cancel')
        result = subprocess.run(args, env=current, capture_output=True, timeout=6)
        ok = case in ('prefix', 'unsigned', 'ok', 'cancel-download')
        assert result.returncode == (0 if ok else 7), (case, result.returncode, result.stderr)
        assert (work/'received').exists() == (case in calls), case
        if case in calls:
            assert (work/'received').read_bytes() == PAYLOAD
            assert (work/'args').read_text().splitlines() == [VERSION, SUMS[:64].decode(), sig.hex()]
        if case in ('unsigned', 'prefix'):
            assert server.seen == ['/latest'] and b'Manual release only' in result.stderr
        if case == 'wrong-key': assert BASE+DEB not in server.seen
        assert not list(work.glob('linuxshun-update-*')), case
        assert set(server.seen) <= set(server.assets) | {BASE+'SHA256SUMS.sig'}
        print('Passed:', case)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='release-') as directory, ThreadingHTTPServer(('127.0.0.1', 0), Release) as http:
        thread = threading.Thread(target=http.serve_forever, daemon=True)
        thread.start()
        try:
            test(Path(directory), http)
        finally:
            http.shutdown()
            thread.join()
