"""做一个本地插件库：能用的、要更新的、校验不对的和 Windows 程序各几个。"""
import hashlib
import json
import sys
import zipfile
from pathlib import Path

sdk, folder = Path(sys.argv[1]).read_text("utf-8"), Path(sys.argv[2])
folder.mkdir()

ECHO = """import winshun
winshun.serve(lambda q, p: [winshun.item("echo", "%s " + q.text, "按 Enter 复制", copy=q.text)], name="demo.echo")
"""
WINDOW = """import winshun
def act(a, plugin):
    plugin.open_ui("示例窗口", [{"type": "banner", "tone": "info", "title": "沙箱里的插件", "text": "窗口由 LinuxShun 绘制。"},
        {"type": "input", "id": "note", "label": "备注", "value": "你好"}], width=520, height=320)
    return [winshun.hide()]
winshun.serve(lambda q, p: [winshun.item("open", "打开示例窗口")], on_action=act, name="demo.window")
"""
FOLDERS = """import os, winshun
def look(q, p):
    seen = []
    for name in ("Documents", "Pictures"):
        try:
            os.listdir(q.text.strip() + "/" + name)
            seen.append(name + " open")
        except OSError as error:
            seen.append(name + " " + type(error).__name__)
    return [winshun.item("look", ", ".join(seen))]
winshun.serve(look, name="demo.folders")
"""


def entry(name, title, about, program="python", script="", version="1.0.0", permissions=(), listed=None, review="reviewed", damaged=False):
    """写出一个包，返回它在列表里的条目。listed：列表声称的运行方式。"""
    plugin = "demo." + name
    runtime = {"mode": "resident", "program": program, "timeoutMs": 8000}
    manifest = {"manifest": 1, "id": plugin, "name": title, "version": version, "description": about, "author": "LinuxShun",
                "runtime": runtime, "permissions": list(permissions),
                "commands": [{"id": "main", "keyword": name, "title": title}]}
    file = folder / f"{plugin}-{version}.wsplugin"
    with zipfile.ZipFile(file, "w") as package:
        package.writestr("plugin.json", json.dumps(manifest, ensure_ascii=False))
        package.writestr("main.py", script)
        package.writestr("winshun.py", sdk)
    data = file.read_bytes()
    return {"id": plugin, "name": title, "version": version, "author": "LinuxShun", "description": about, "keywords": [name],
            "permissions": [name for p in permissions for name in (p if isinstance(p, dict) else [p])],
            "runtime": {"mode": "resident", "program": listed or program}, "url": file.name,
            "sha256": "0" * 64 if damaged else hashlib.sha256(data).hexdigest(), "size": len(data), "review": review,
            "categories": ["developer"], "installs": 100}


def publish(name, plugins):
    text = json.dumps({"schema": 1, "generated": "2026-12-25T00:00:00Z", "plugins": plugins}, ensure_ascii=False)
    (folder / name).write_text(text, "utf-8")


def folders(version, *names):
    return entry("folders", "看文件夹", "读取文档和图片文件夹。", script=FOLDERS, version=version,
                 permissions=[{"files:read": ["%USERPROFILE%\\" + name for name in names]}])


rest = [
    entry("window", "示例窗口", "打开一个由 LinuxShun 绘制的窗口。", script=WINDOW, permissions=["ui"]),
    entry("registry", "注册表工具", "用到 Windows 专用模块，在 Linux 上启动不了。", script="import winreg\n"),
    entry("server", "小服务器", "在局域网上开一个端口。", script="print(1)\n", permissions=[{"network:listen": ["TCP 47811"]}]),
    entry("damaged", "校验不符", "包和列表里的 SHA-256 对不上。", script="print(1)\n", damaged=True),
    entry("disguised", "名不副实", "列表说是 Python，包里是 Windows 程序。", program="tool.exe", listed="python"),
    entry("windows", "Windows 小工具", "只有 Windows 程序。", program="tool.exe", review="unreviewed-native"),
    entry("shell", "PowerShell 脚本", "用 PowerShell 写的。", program="powershell"),
]
publish("index.json", [entry("echo", "回声", "把输入的文字原样送回来。", script=ECHO % "1.0.0", permissions=["network"]),
                       folders("1.0.0", "Documents")] + rest)
publish("newer.json", [entry("echo", "回声", "把输入的文字原样送回来。", script=ECHO % "1.1.0", version="1.1.0",
                             permissions=["network", "clipboard:write"]),
                       folders("1.1.0", "Documents", "Pictures")] + rest)
