"""仅供私有 KWin 会话的翻译、向量和云存储回环服务。"""
import json
import os
import time
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

work = Path(os.environ["WORK"])
assert os.environ["LINUXSHUN_NESTED"] == "1" and Path.home() == work/"home"
with zipfile.ZipFile(work/"owned/example.zip", "w") as archive:
    archive.writestr("chapter/orbit-note.txt", "Archive member")
files = {}


class Handler(BaseHTTPRequestHandler):
    def send(self, value, code=200, mime="application/json"):
        data = value if isinstance(value, bytes) else json.dumps(value, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(data)

    def do_GET(self):
        if self.path.startswith("/lookup/"):
            return self.send([{"word":"apple","meanings":[{"partOfSpeech":"noun","definitions":[{"definition":"Orbital dictionary fruit"}]}]}])
        if self.path.endswith("/models"):
            return self.send({"data":[{"id":"fixture"}]})
        self.send(files.get(self.path,b""), 200 if self.path in files else 404)

    do_HEAD = do_GET

    def do_POST(self):
        payload = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        if "input" in payload:
            rows = payload["input"]
            if isinstance(rows, str):
                rows = [rows]
            (work/"embedded").touch()
            return self.send({"data":[{"embedding":[1.0]+[0.0]*127,"index":i} for i in range(len(rows))]})
        text = str(payload.get("messages", ""))
        if "sample in orbit" in text:
            (work/"requested").write_text(text)
        if "stall-request" in text:
            (work/"blocked").touch()
            time.sleep(.35)
            return self.send({"error":{"message":"Request timed out"}},504)
        if "cancel-request" in text:
            (work/"canceling").touch()
            time.sleep(.5)
        translated = "Orbit translation"
        if "2026" in text or "LinuxShun" in text:
            with (work/"translated").open("a") as output:
                print("screen",file=output)
        if "definitions" in text:
            translated = json.dumps({"term":"orbit","definitions":[{"meaning":translated,"partOfSpeech":"noun"}]})
        if payload.get("stream"):
            self.send_response(200)
            self.send_header("Content-Type","text/event-stream")
            self.end_headers()
            try:
                for token in ["Orbit", " translation"]:
                    self.wfile.write(b"data: "+json.dumps({"choices":[{"delta":{"content":token}}]}).encode()+b"\n\n")
                    self.wfile.flush()
                    if token=="Orbit" and "sample text" in text:
                        for _ in range(240):
                            if (work/"stream-read").exists():
                                break
                            time.sleep(.025)
                    else:
                        time.sleep(.14)
                self.wfile.write(b"data: [DONE]\n\n")
            except (BrokenPipeError,ConnectionResetError):
                (work/"disconnected").touch()
            return
        self.send({"choices":[{"message":{"content":translated}}]})

    def do_PROPFIND(self):
        self.send(b'<?xml version="1.0"?><d:multistatus xmlns:d="DAV:"></d:multistatus>',207,"application/xml")

    def do_PUT(self):
        files[self.path] = self.rfile.read(int(self.headers["Content-Length"]))
        (work/"upload").write_bytes(files[self.path])
        self.send(b"",201)

    def do_MKCOL(self):
        self.send(b"",201)


server = ThreadingHTTPServer(("127.0.0.1",0),Handler)
(work/"port").write_text(str(server.server_port))
server.serve_forever()
