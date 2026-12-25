"""仅在 verify-deb 的私有 PID 和挂载命名空间中检查包管理事务。"""
from pathlib import Path
import json
import os
import shutil
import subprocess
import sys
import time

work = Path(os.environ['WORK'])
assert os.geteuid()==0 and Path.cwd()==work and Path.home()==work/'home'
assert os.environ.get('LINUXSHUN_NESTED')=='1' and Path('/probe/verify-deb.sh').is_file()
assert subprocess.check_output(['findmnt','-n','-o','FSTYPE','-M','/usr']).strip()==b'tmpfs'
assert Path('/input/old.deb').is_file() and Path('/input/new.deb').is_file()
stage=work/sys.argv[1]
stage.mkdir()
base=Path('/usr/lib/linuxshun')
jobs=[]
labels={}
deadline=time.monotonic()+90
server=stage/'llama-server'
helper=base/'LinuxShunMouse'
# 仅在上述临时 /usr 内放置替身。测试从不启动真正的鼠标助手。
helper.unlink()
for target in (server,helper):
    shutil.copy('/usr/bin/python3',target)
    target.chmod(0o755)
sleeper=['-I','-B','-c','import time;time.sleep(95)']
model_launcher='''
from pathlib import Path
import subprocess,os,sys
worker=subprocess.Popen([sys.argv[1],'-I','-B','-c','import time;time.sleep(95)'])
Path(sys.argv[2]).write_text(str(worker.pid))
os.execv(sys.argv[3],sys.argv[3:])
'''


def start(exe,args,folder):
    env=dict(os.environ,WS_DATA_DIR=str(folder),WS_PLUGIN_DIR=str(exe.parent),
             WS_LOCALE='en',WS_SETTINGS='{}',QT_QPA_PLATFORMTHEME='generic')
    with (stage/(exe.name+'.log')).open('w') as log:
        proc=subprocess.Popen(args,stdin=subprocess.PIPE,stdout=log,stderr=log,env=env)
    jobs.append(proc)
    labels[exe.name]=proc.pid
    return proc


def check_path(pid,expected):
    return Path(f'/proc/{pid}/exe').readlink()==expected


try:
    start(helper,[helper,*sleeper],stage)
    editor=base/'plugins/linuxshun.gestures/LinuxShunGesturesEditor'
    start(editor,[editor],stage)
    singles=[]
    for manifest in sorted(Path('/usr/share/linuxshun/plugins').glob('*/plugin.json')):
        info=json.loads(manifest.read_text())
        runtime=info.get('runtime')
        if not runtime or info['id']=='linuxshun.tools':
            continue
        folder=stage/info['id']
        folder.mkdir()
        exe=base/'plugins'/info['id']/runtime['program']
        args=[exe,*runtime.get('args',[])]
        if info['id']=='linuxshun.localmodel':
            # exec 前拉起同 UID 子进程，实际存活的父进程仍是包里的模型程序。
            args=['/usr/bin/python3','-I','-B','-c',model_launcher,server,stage/'child',*args]
        job=start(exe,args,folder)
        if runtime['mode']=='once':
            singles.append(job)
            job.stdin.close()
    for child in singles:
        assert child.wait(timeout=5)==0,child.args
    # 本地模型只在还带全部插件的旧包里，新包从插件库装。
    model='LinuxShunLocalModel' in labels
    for _ in range(150 if model else 0):
        if (stage/'child').exists() and (stage/'child').stat().st_size and check_path(labels['LinuxShunLocalModel'],base/'plugins/linuxshun.localmodel/LinuxShunLocalModel'):
            break
        time.sleep(.02)
    child=None
    if model:
        child=int((stage/'child').read_text())
        assert check_path(child,server)
        labels['llama-server']=child
        assert int(Path(f'/proc/{child}/stat').read_text().rsplit(')',1)[1].split()[1])==labels['LinuxShunLocalModel']
    time.sleep(.35)
    early=[(name,pid) for name,pid in labels.items() if not Path(f'/proc/{pid}/exe').exists() and pid not in [p.pid for p in singles]]
    assert not early,early
    (stage/'pids').write_text(json.dumps(labels))
    print('Tracked plugin and helper processes:',len(labels), 'including',len(singles),'once',flush=True)
    while any(p.poll() is None for p in jobs):
        if time.monotonic()>deadline:
            raise TimeoutError('Package did not stop the plugin set')
        time.sleep(.04)
    assert child is None or not Path(f'/proc/{child}/exe').exists()
    print('Package transaction stopped all test workers',flush=True)
finally:
    for p in jobs:
        if p.poll() is None:
            p.terminate()
            p.wait(3)
