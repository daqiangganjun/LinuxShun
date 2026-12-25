#!/usr/bin/env python3
"""只监听 127.0.0.1 的最小 WebDAV 服务，供网络文件夹测试使用。

Usage: dav.py ROOT CONTROL_DIR [--user NAME --password PASS] [--port N] [--delay MS] [--cert PEM]
CONTROL_DIR/port 写入监听端口。CONTROL_DIR/hang 存在时不应答，CONTROL_DIR/empty 存在时根目录显示为空，
CONTROL_DIR/status 里的数字作为根目录的应答状态。
CONTROL_DIR/requests.json 记录各请求方法的次数和下载字节数。
"""
import argparse
import base64
from email.utils import formatdate
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
import ssl
from pathlib import Path
import threading
import time
from urllib.parse import quote, unquote, urlsplit
from xml.sax.saxutils import escape

parser = argparse.ArgumentParser()
parser.add_argument('root', type=Path)
parser.add_argument('control', type=Path)
parser.add_argument('--user', default='')
parser.add_argument('--password', default='')
parser.add_argument('--port', type=int, default=0)
parser.add_argument('--delay', type=float, default=0)
parser.add_argument('--cert', type=Path)
args = parser.parse_args()
root = args.root.resolve()
counts = {}
lock = threading.Lock()


def count(name, amount=1):
    with lock:
        counts[name] = counts.get(name, 0) + amount


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    server_version = 'LoopbackDav'
    disable_nagle_algorithm = True

    def log_message(self, *_):
        pass

    def reply(self, status, body=b'', headers=()):
        self.send_response(status)
        for key, value in headers:
            self.send_header(key, value)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(body)

    def ready(self):
        count(self.command)
        length = int(self.headers.get('Content-Length') or 0)
        if length:
            self.rfile.read(length)
        while (args.control / 'hang').exists():
            time.sleep(0.05)
        if args.delay:
            time.sleep(args.delay / 1000)
        if args.user:
            given = self.headers.get('Authorization', '')
            wanted = 'Basic ' + base64.b64encode(f'{args.user}:{args.password}'.encode()).decode()
            if given != wanted:
                count('refused' if given else 'unauthorized')
                self.reply(401, headers=[('WWW-Authenticate', 'Basic realm="loopback"')])
                return None
        path = Path(os.path.normpath(root / unquote(urlsplit(self.path).path).lstrip('/')))
        if path != root and root not in path.parents:
            self.reply(403)
            return None
        if not path.exists():
            self.reply(404)
            return None
        if path == root and (args.control / 'status').exists():
            self.reply(int((args.control / 'status').read_text()))
            return None
        return path

    def do_OPTIONS(self):
        if self.ready() is not None:
            self.reply(200, headers=[('DAV', '1'), ('Allow', 'OPTIONS, PROPFIND, GET, HEAD')])

    def entry(self, path):
        info = path.stat()
        href = '/' + quote(path.relative_to(root).as_posix() if path != root else '')
        folder = path.is_dir()
        if folder and not href.endswith('/'):
            href += '/'
        kind = '<D:collection/>' if folder else ''
        size = '' if folder else f'<D:getcontentlength>{info.st_size}</D:getcontentlength>'
        return (f'<D:response><D:href>{escape(href)}</D:href><D:propstat><D:prop>'
                f'<D:displayname>{escape(path.name)}</D:displayname><D:resourcetype>{kind}</D:resourcetype>{size}'
                f'<D:getlastmodified>{formatdate(info.st_mtime, usegmt=True)}</D:getlastmodified>'
                '</D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>')

    def do_PROPFIND(self):
        path = self.ready()
        if path is None:
            return
        rows = [self.entry(path)]
        if path.is_dir() and self.headers.get('Depth', '1') != '0' and not (path == root and (args.control / 'empty').exists()):
            rows += [self.entry(child) for child in sorted(path.iterdir())]
        body = ('<?xml version="1.0" encoding="utf-8"?><D:multistatus xmlns:D="DAV:">' + ''.join(rows)
                + '</D:multistatus>').encode()
        self.reply(207, body, [('Content-Type', 'application/xml; charset=utf-8')])

    def do_GET(self):
        path = self.ready()
        if path is None:
            return
        if path.is_dir():
            return self.reply(200, b'<html></html>', [('Content-Type', 'text/html')])
        data = path.read_bytes()
        count('bytes', len(data) if self.command == 'GET' else 0)
        self.reply(200, data, [('Content-Type', 'application/octet-stream'),
                               ('Last-Modified', formatdate(path.stat().st_mtime, usegmt=True))])

    do_HEAD = do_GET


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, *_):
        pass  # 客户端提前断开


server = Server(('127.0.0.1', args.port), Handler)
if args.cert:
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(args.cert)
    server.socket = context.wrap_socket(server.socket, server_side=True, do_handshake_on_connect=False)
args.control.mkdir(parents=True, exist_ok=True)


def report():
    while True:
        with lock:
            text = json.dumps(counts)
        temp = args.control / 'requests.tmp'
        temp.write_text(text)
        temp.replace(args.control / 'requests.json')
        time.sleep(0.2)


threading.Thread(target=report, daemon=True).start()
(args.control / 'port').write_text(str(server.server_port))
server.serve_forever()
