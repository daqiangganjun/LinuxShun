"""驱动独立插件，所有输入数据由本测试创建。"""
import json
import os
from pathlib import Path
import select
import sqlite3
import subprocess
import sys
import tempfile
import time
import zipfile

root = Path(sys.argv[1]).resolve()
case = sys.argv[2]
screens = root.parent/'plugins-screens'
work = Path(tempfile.mkdtemp(dir=root.parent, prefix='pt.'))
locale = 'zh' if os.environ.get('LC_ALL', '').startswith('zh') else 'en'
env = dict(os.environ, TMPDIR=str(work), PYTHONDONTWRITEBYTECODE='1')
if case == 'protocol':
    env.update(HOME=str(work), XDG_CONFIG_HOME=str(work/'.config'), XDG_DATA_HOME=str(work/'.local/share'),
               XDG_RUNTIME_DIR=str(work), QT_QPA_PLATFORM='offscreen', DBUS_SESSION_BUS_ADDRESS='unix:path=/nonexistent',
               DBUS_SYSTEM_BUS_ADDRESS='unix:path=/nonexistent')
    for var in ['DISPLAY', 'WAYLAND_DISPLAY', 'WAYLAND_SOCKET', 'WS_SETTINGS', 'WS_COMMAND', 'WS_ITEM', 'WS_ACTION']:
        env.pop(var, None)


def manifest(name):
    return json.loads((root/'share/linuxshun/plugins'/('linuxshun.'+name)/'plugin.json').read_text())


def binary(name):
    return root/'lib/linuxshun/plugins'/('linuxshun.'+name)/manifest(name)['runtime']['program']


def until(test, timeout=4):
    end = time.monotonic()+timeout
    while time.monotonic() < end:
        result = test()
        if result:
            return result
        time.sleep(.06)
    raise AssertionError('Condition timed out: '+str(test))


class Plugin:
    def __init__(self, name, settings=None, caps=None, **extra):
        self.name = name
        self.settings = {x['key']: x.get('default') for x in manifest(name).get('settings', [])}
        self.settings.update(settings or {})
        self.caps = caps or {}
        self.extra = extra
        self.seq = 0
        self.events = []
        self.files = []

    def __enter__(self):
        folder = work/('中文-'+self.name)
        folder.mkdir(exist_ok=True)
        self.proc = subprocess.Popen([binary(self.name)], cwd=work, env={**env, **self.extra},
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
        try:
            result = self.call('initialize', settings=self.settings, locale=locale, theme='dark',
                               dataDir=str(folder), capabilities=self.caps,
                               appearance={'locale':locale, 'nativeLook':{'accent':'#ff0398f5'}})
            assert result['name'] == 'linuxshun.'+self.name, result
        except BaseException:
            self.proc.kill()
            self.proc.wait()
            raise
        return self

    def send(self, **obj):
        self.proc.stdin.write((json.dumps(dict(jsonrpc='2.0', **obj))+'\n').encode())

    def note(self, method, **params):
        self.send(method=method, params=params)

    def update(self, **settings):
        self.settings.update(settings)
        self.note('settingsChanged', settings=self.settings)

    def call(self, method, error=False, **params):
        self.seq += 1
        self.send(id=self.seq, method=method, params=params)
        while True:
            assert select.select([self.proc.stdout], [], [], 5)[0], (self.name, method, 'timeout')
            line = self.proc.stdout.readline()
            assert line, (self.name, method, self.proc.poll())
            obj = json.loads(line)
            assert obj['jsonrpc'] == '2.0', obj
            if obj.get('method') == 'winshun/tool':
                tool = obj['params']
                self.events.append(tool)
                if tool['name'] == 'register_hotkeys':
                    self.send(id=obj['id'], result={'errors':{}})
                elif tool['name'] == 'list_files':
                    self.send(id=obj['id'], result={'items':self.files})
                else:
                    raise AssertionError(tool)
            elif 'method' in obj:
                self.events.append(obj)
            else:
                assert obj['id'] == self.seq and ('error' in obj) == error, obj
                return obj['error' if error else 'result']

    def query(self, text='', command=None):
        return self.call('query', command=command or self.name, text=text, queryId=self.seq,
                         trigger='keyword', limit=100)['items']

    def action(self, item, action='default', **params):
        if isinstance(item, str):
            item = {'id':item}
        params.setdefault('command', self.name)
        return self.call('action', item=item, action=action, **params)['effects']

    def __exit__(self, kind, *_):
        try:
            if not kind:
                self.call('shutdown')
                assert self.proc.wait(timeout=3) == 0
        finally:
            if self.proc.poll() is None:
                self.proc.kill()
                self.proc.wait()
            self.proc.stdin.close()
            self.proc.stdout.close()


def controls():
    assert env['DBUS_SYSTEM_BUS_ADDRESS'] == env['DBUS_SESSION_BUS_ADDRESS']
    assert env['DBUS_SYSTEM_BUS_ADDRESS'].startswith('unix:path='+str(Path.home())+'/bus')
    assert env['PATH'].startswith(str(Path.home()/'bin')+':')
    with Plugin('switches') as p:
        assert not p.query()
        def read(key):
            return p.call('systemSwitches/read', id=key)

        def write(key, kind, value=0):
            r = p.call('systemSwitches/write', id=key, intent={'kind':kind, 'value':value})
            assert r['ok'], (key, kind, r)
            return r['after']

        for key in ['theme', 'wlan', 'bluetooth', 'volume']:
            state = read(key)
            assert state['availability'] == 1, (key,state)
            if key == 'wlan':
                assert state['carriesInternet']
            for expected in [1-state['on'], state['on']]:
                assert write(key, 'on' if expected else 'off')['on'] == expected
        view = Path.home()/'data/dolphin/view_properties/global'
        assert write('hidden-files','on')['on'] == 1
        assert write('hidden-files','off')['on'] == 0
        view_file = view/'.directory'
        assert 'HiddenFilesShown=false' in view_file.read_text()
        view_file.write_text('[Desktop Entry]\nIcon=folder\n')
        attr = 'user.kde.fm.viewproperties#1'
        os.setxattr(view,attr,b'[Settings]\nHiddenFilesShown=true\nSortRole=size\n')
        assert read('hidden-files')['on'] == 1
        assert write('hidden-files','off')['on'] == 0
        assert b'SortRole=size' in os.getxattr(view,attr)
        state = read('file-extensions')
        assert state['availability'] == 5 and state['note']
        assert write('volume','set-level',72)['level'] == 72
        assert write('volume','step-level',-5)['level'] == 67
        p.update(keepAwakeLidClosed=True)
        assert write('keep-awake','awake-for',15)['until'] > time.time()*1000
        p.update(keepAwakeScreen=False)
        assert write('keep-awake','off')['on'] == 0
        p.call('systemSwitches/power',action='shutdown',error=True)
        for action in ['lock','logout','shutdown','sleep','restart','hibernate']:
            assert p.call('systemSwitches/power',action=action,confirmed=action!='lock')['ok']
        # 熄屏走合成器协议，这里没有 Wayland，必须报错而不是假装成功。
        p.call('systemSwitches/power',action='screen-off',confirmed=True,error=True)
        p.update(powerCommands=False)
        p.call('systemSwitches/power',action='restart',confirmed=True,error=True)
    calls = (Path.home()/'events').read_text().splitlines()
    assert calls == ['sleep','handle-lid-switch','Lock','logout','PowerOff','Suspend','Reboot','Hibernate'], calls


def bookmarks():
    profiles = ['.config/google-chrome', 'snap/chromium/common/chromium',
                '.var/app/com.microsoft.Edge/config/microsoft-edge', 'snap/brave/current/.config/BraveSoftware/Brave-Browser']
    for n, folder in enumerate(profiles):
        profile = work/folder/'Profile 1'
        profile.mkdir(parents=True)
        bookmark = {'type':'url', 'name':'sample'+str(n), 'url':f'https://example.org/{n}'}
        (profile/('AccountBookmarks' if n == 2 else 'Bookmarks')).write_text(json.dumps({'roots':{'other':{'children':[bookmark]}}}))
        with sqlite3.connect(profile/'History') as db:
            db.execute('CREATE TABLE urls (url TEXT,title TEXT,hidden INTEGER,last_visit_time INTEGER)')
            db.execute('INSERT INTO urls VALUES (?, ?,0,13344473600000000)',(f'https://example.org/h{n}',f'visited{n}'))
    firefox = work/'.var/app/org.mozilla.firefox/.mozilla/firefox/abc.default'
    firefox.mkdir(parents=True)
    with sqlite3.connect(firefox/'places.sqlite') as db:
        db.executescript("""
          CREATE TABLE moz_places (id INTEGER PRIMARY KEY,url TEXT,title TEXT,hidden INTEGER,last_visit_date INTEGER);
          CREATE TABLE moz_bookmarks (id INTEGER PRIMARY KEY,type INTEGER,fk INTEGER,parent INTEGER,position INTEGER,title TEXT,guid TEXT);
          INSERT INTO moz_places VALUES (1,'https://example.org/ff','visited4',0,1700000000000000);
          INSERT INTO moz_bookmarks VALUES (1,2,NULL,0,0,'root','root________'),(2,1,1,1,0,'sample4','abc');
        """)
    def query(command, word, **settings):
        raw = subprocess.check_output([binary('bookmarks')],cwd=work,
              env=dict(env, WS_QUERY=word, WS_COMMAND=command, WS_SETTINGS=json.dumps(settings), WS_LOCALE=locale))
        return [item for item in json.loads(raw)['items'] if item.get('open',{}).get('url','').startswith('https://example.org/')]
    rows = query('bm','sample')
    assert len(rows) == 5, rows
    assert len(query('bm','sample',chromium=False,brave=False,edge=False)) == 2
    assert not query('history','visited')
    rows = query('history','visited',history=True)
    assert len(rows) == 5, rows


def ordinary():
    assert manifest('web')['webSearch'] and 'runtime' not in manifest('web')
    assert {c['id'] for c in manifest('go')['commands'] if c.get('run')} == {'np','code','dl','desk','go','pdf','img'}
    bookmarks()
    with Plugin('tools') as p:
        p.update(menuMd5=False)
        row = p.query('2+3*7','calc')[0]
        assert row['copy'] == '23', row
        assert p.action(row,command='calc')[0]['text'] == '23'
    with Plugin('devtools') as p:
        data = '{"ab":[1,2]}'
        p.update(indent='4')
        assert '    "ab"' in p.call('details',text=data)['text']
        rows = p.query(data,'json')
        copy = next(r for r in rows if r.get('data',{}).get('do') not in (None,'view'))
        assert p.action(copy,text=data)[0]['type'] == 'copy'
    for paste in [False, True]:
        with Plugin('expander',caps={'paste':paste}) as p:
            p.update(phrases='btw = by the way\n;addr = Taipei\nTaiwan')
            row = p.query('BTW')[0]
            assert row['copy'] == 'BY THE WAY', row
            assert ('paste' if paste else 'copy') in [e['type'] for e in p.action(row)]
            p.action('status')
            assert p.query('BTW')[0]['id'] == 'status'
            p.action('status')
    archive = work/'测试.zip'
    with zipfile.ZipFile(archive,'w') as z:
        z.writestr('目录/sample.txt','Example')
        z.writestr('run.desktop','Example')
    with Plugin('archive') as p:
        p.files = [{'path':str(archive),'size':archive.stat().st_size,'modified':1700000000}]
        p.update(folders=str(work))
        row = until(lambda: next((r for r in p.query('sample') if r.get('data',{}).get('archive')),None))
        assert p.action(row,'open')[0]['path'] == str(archive)
        extracted = Path(p.action(row,'extract')[0]['path'])
        assert extracted.read_text() == 'Example'
        sentinel = extracted.parent/'unrelated'
        sentinel.write_text('untouched')
        assert '目录/sample.txt' in row['copy']
        assert Path(p.call('details',item=row)['file']).read_text() == 'Example'
        assert p.action(p.query('run.desktop')[0],'extract')[0]['type'] == 'notify'
    with Plugin('archive') as p:
        p.query()
        assert not extracted.exists() and sentinel.read_text() == 'untouched'
    with Plugin('kill') as p:
        p.update(maxRows=5)
        # 只改测试自己的 comm，验证截断名和非直接父进程下的保护。
        protected = ['kwin_wayland_wr', 'startplasma-way', '(sd-pam)', 'Xwayland', 'linuxshun', 'LinuxShun',
                     'plasmashell', 'kded6', 'kscreenlocker_g', 'polkit-kde-auth']
        for name in protected:
            code = '''import os,time,sys
with open('/proc/self/comm','w') as f: f.write(sys.argv[1])
print('ready',flush=True)
time.sleep(10)
'''
            proc = subprocess.Popen([sys.executable,'-c',code,name],stdout=subprocess.PIPE,env=env)
            try:
                assert proc.stdout.readline() == b'ready\n'
                row = p.query(str(proc.pid))[0]
                assert row.get('valid') is False, name
                assert p.action(row,'killTree')[0]['type'] == 'notify' and proc.poll() is None
            finally:
                proc.terminate()
                proc.wait(2)
        tree = '''import subprocess,sys
child=subprocess.Popen([sys.executable,"-c","import time;open('/proc/self/comm','w').write('linuxshun');print('ready',flush=True);time.sleep(10)"],stdout=subprocess.PIPE)
assert child.stdout.readline()
print('ready',flush=True)
sys.stdin.readline()
child.terminate()
child.wait()
'''
        parent = subprocess.Popen([sys.executable,'-c',tree],env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE)
        try:
            assert parent.stdout.readline()==b'ready\n'
            row=p.query(str(parent.pid))[0]
            assert p.action(row,'killTree') and parent.poll() is None
        finally:
            parent.stdin.close()
            assert parent.wait(timeout=2)==0
        for ignore in (False, True):
            code = 'import signal,time\n'
            if ignore:
                code += 'signal.signal(signal.SIGTERM,signal.SIG_IGN)\n'
            code += 'print("ready",flush=True); time.sleep(15)'
            child = subprocess.Popen([sys.executable,'-c',code],stdout=subprocess.PIPE,env=env)
            try:
                assert child.stdout.readline().strip() == b'ready'
                row = p.query(str(child.pid))[0]
                assert 'CPU ' in row['subtitle'] and ' MB' in row['subtitle'],row
                wrong = dict(row,data=dict(row['data'],started='1'))
                assert p.action(wrong,'kill') and child.poll() is None
                assert p.action(row,'kill')
                assert child.wait(2) == (-9 if ignore else -15)
            finally:
                if child.poll() is None:
                    child.kill()
                    child.wait()
        code = '''import subprocess,signal,time,sys
child = subprocess.Popen([sys.executable,"-c","import time; time.sleep(12)"])
def stop(*_):
    try:
        child.wait(timeout=.5)
    except subprocess.TimeoutExpired:
        child.terminate()
        child.wait()
        sys.exit(3)
    sys.exit(0)
signal.signal(signal.SIGTERM,stop)
print(child.pid,flush=True)
time.sleep(12)
stop()
'''
        parent = subprocess.Popen([sys.executable,'-c',code],stdout=subprocess.PIPE,env=env)
        try:
            grandchild = int(parent.stdout.readline())
            row = p.query(str(parent.pid))[0]
            assert p.action(row,'killTree')
            assert parent.wait(timeout=2) == 0
            assert not Path(f'/proc/{grandchild}').exists()
        finally:
            if parent.poll() is None:
                parent.terminate()
                parent.wait(timeout=2)


if __name__ == '__main__':
    if case == 'switches':
        controls()
    elif case == 'protocol':
        ordinary()
    else:
        raise ValueError(case)
    print('Plugin protocol passed:',case)
    helper = Path(__file__).resolve().parents[2]/'src/platform-linux/test-session.sh'
    subprocess.run(['bash', '-c', 'source "$1"; finish_test_session 0 "$2"', 'cleanup', str(helper), str(work)], check=True)
