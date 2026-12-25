"""夹在主程序和辅助进程之间。fake 文件里每行是“查询包含的键 回答”，各顶替一次真实回答。"""
import json
from pathlib import Path
import subprocess
import sys

worker = subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
fake = Path('fake')
for line in sys.stdin.buffer:
    keys = set(json.loads(line))
    planned = fake.read_text().splitlines() if fake.exists() else []
    match = next((x for x in planned if x.split(' ', 1)[0] in keys), None)
    if match:
        planned.remove(match)
        fake.write_text('\n'.join(planned))
        answer = match.split(' ', 1)[1].encode() + b'\n'
    else:
        worker.stdin.write(line)
        worker.stdin.flush()
        answer = worker.stdout.readline()
    sys.stdout.buffer.write(answer)
    sys.stdout.buffer.flush()
worker.stdin.close()
worker.wait()
