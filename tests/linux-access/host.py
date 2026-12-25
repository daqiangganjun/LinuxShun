"""真实宿主与两个命令行入口的隔离往返。"""
import json
from PIL import Image
import os
from pathlib import Path
import select
import socket
import stat
import subprocess
import time


class Relay:
    def __init__(self,out,env):
        self.p=subprocess.Popen([out/'bin/LinuxShunMcp'],stdout=subprocess.PIPE,stdin=subprocess.PIPE,env=env,bufsize=0)
        self.seq=0

    def send(self,method,**params):
        doc={'jsonrpc':'2.0','method':method,'params':params}
        if not method.startswith('notifications/'):
            self.seq+=1
            doc['id']=self.seq
        self.p.stdin.write(json.dumps(doc).encode()+b'\n')

    def get(self):
        while True:
            assert select.select([self.p.stdout],[],[],4)[0],'MCP timeout'
            result=json.loads(self.p.stdout.readline())
            if result.get('id')==self.seq:
                return result

    def call(self,name,**args):
        self.send('tools/call',name=name,arguments=args)
        return self.get()

    def close(self):
        self.p.stdin.close()
        try:
            self.p.wait(3)
        except subprocess.TimeoutExpired:
            self.p.kill()
            self.p.wait()
            raise


def exercise(out,work,shot,until,locale,device,mode):
    assert os.getenv('LINUXSHUN_NESTED')=='1'
    profile=work/'profile'
    ini=profile/'linuxshun/linuxshun.ini'
    ini.parent.mkdir(parents=True)
    public=work/'owned'
    hidden=public/'hidden'
    hidden.mkdir(parents=True)
    secret=hidden/'private-sample.txt'
    secret.write_text('never-share-this-test-string')
    (public/'public-sample.txt').write_text('read-this-sample')
    (public/'alias.txt').symlink_to(secret)
    (public/'linked.txt').hardlink_to(secret)
    (public/'view').symlink_to(hidden,target_is_directory=True)
    env=dict(os.environ,WS_SETTINGS=str(ini),WS_LANG=locale,QML_DISK_CACHE_PATH=str(out/'test-cache/qml-access'),LINUXSHUN_UPDATE_FEED='http://127.0.0.1:1/latest',
             PATH=str(out/'bin')+':/usr/bin:/bin')
    profile_args=[out/'bin/linuxshun','--profile',profile]

    def config(enabled):
        temp=ini.with_suffix('.new')
        temp.write_text(f'''[Launcher]
ExplorerMenu=false
UriProtocol=false
[Appearance]
Language={locale}
OpenAnimation=true
[Index]
Scope=folders
Folders={public}
[Update]
Automatic=false
UsageReport=false
[Clipboard]
Enabled=false
[Plugin.linuxshun.capture]
Enabled=false
[Mcp]
Enabled={str(enabled).lower()}
ExcludedPaths={hidden}
AllowOpen=false
Clipboard=false
Settings=ask
Screenshot=true
''')
        temp.replace(ini)

    def ws(*args):
        return subprocess.run([out/'bin/ws',*args],env=env,capture_output=True,timeout=5)
    config(False)
    assert ws('find','sample','--no-start').returncode==4
    if mode=='lifecycle':
        confirmation_checks(out,work,env,profile_args,config,until)
        return
    with (work/'host.log').open('w') as log:
        host=subprocess.Popen(profile_args+['--settings','--settings-at','ai,0'],env=env,stdout=log,stderr=log)
        relay=None
        try:
            until(lambda:(profile/'instance.lock').exists(),6)
            assert host.poll() is None
            def click(x,y):
                subprocess.run([out/'cli/access_input',f'click,{x},{y}'],check=True,timeout=3)
            def button(image,region):
                # 取上游设置页、确认卡片中高亮按钮的中心，适应两种语言的不同宽度。
                data=image.crop(region)
                color,count=max(((rgb,count) for count,rgb in data.getcolors(1000000)
                                 if rgb[2]>130 and rgb[2]>rgb[0]+55 and rgb[2]>rgb[1]+25),key=lambda item:item[1],default=(None,0))
                if count<750: return None
                for y in range(data.height):
                    line=[x for x in range(data.width) if data.getpixel((x,y))==color]
                    if len(line)>48:
                        return region[0]+(line[0]+line[-1])//2,region[1]+y+15
            enable=until(lambda:button(shot('ai-off'),(790,325,1090,760)),12)
            assert ws('find','sample','--no-start').returncode==4
            click(*enable)
            run=Path(env['XDG_RUNTIME_DIR'])
            path=until(lambda:next((p for p in run.glob('ls-*') if p.is_socket()),None),7)
            assert stat.S_IMODE(path.stat().st_mode)==0o600 and path.owner()==Path.home().owner()
            def connected():
                result=ws('status','--json')
                if result.returncode==0:
                    return json.loads(result.stdout).get('connected')
            until(connected,5)
            shot('ai-on')
            args=ws('find','sample','--json','--wait','4s')
            assert args.returncode==0 and b'public-sample.txt' in args.stdout and b'private-sample' not in args.stdout, args
            assert ws('text',public/'public-sample.txt').stdout.strip()==b'read-this-sample'
            for file in (secret,public/'alias.txt',public/'linked.txt',public/'view'/secret.name):
                result=ws('text',file)
                assert result.returncode==6 and b'never-share' not in result.stdout, result
            relay=Relay(out,env)
            relay.send('initialize',protocolVersion='2025-11-25',capabilities={},clientInfo={'name':'fixture','version':'1'})
            assert 'result' in relay.get()
            relay.send('notifications/initialized')
            relay.send('tools/list')
            tools={t['name']:t for t in relay.get()['result']['tools']}
            assert 'read_file_text' in tools and tools['read_file_text']['annotations']['readOnlyHint']
            assert 'change_settings' in tools and not tools['change_settings']['annotations']['readOnlyHint']
            assert not {'clipboard_history','clipboard_get','open_item','show_in_folder','screenshot_history'} & tools.keys()
            for tool,args in [('read_file_text',{'path':str(secret)}),('clipboard_get',{'id':1}),('open_item',{'path':str(secret)})]:
                reply=relay.call(tool,**args)
                assert 'error' in reply or reply['result']['isError'],reply
                assert 'never-share' not in str(reply)
            response=relay.call('search_files',query='sample')
            assert 'public-sample.txt' in str(response) and 'private-sample' not in str(response),response
            for name,arguments in [('change_settings',{'changes':[{'key':'Appearance/OpenAnimation','value':False}],
                                                       'reason':'Fixture confirmation'}),('take_screenshot',{})]:
                relay.send('tools/call',name=name,arguments=arguments)
                time.sleep(.5)
                shot(name)
                subprocess.run([device,'esc'],check=True)
                reply=relay.get()
                assert reply['result']['isError'] and any(word in str(reply).lower() for word in ['refus','declined']),reply
            assert 'OpenAnimation=true' in ini.read_text()
            logtext=(profile/'mcp.log').read_text()
            assert 'read_file_text' in logtext and 'never-share' not in logtext and 'not visible to AI' in logtext
            relay.send('tools/call',name='take_screenshot',arguments={})
            allow=until(lambda:button(shot('allow-screen'),(610,420,875,640)),4)
            click(*allow)
            reply=relay.get()
            assert not reply['result'].get('isError'),str(reply)[:250]
            captured=next(run.glob('linuxshun-*.png'))
            assert stat.S_IMODE(captured.stat().st_mode)==0o600
            with Image.open(captured) as pixels:
                assert pixels.size==(1280,860) and pixels.getbbox()
            relay.send('tools/call',name='change_settings',arguments={'changes':[{'key':'Appearance/OpenAnimation','value':False}],
                                                                     'reason':'Apply fixture setting'})
            allow=until(lambda:button(shot('allow-setting'),(615,420,875,670)),4)
            click(*allow)
            reply=relay.get()
            assert not reply['result'].get('isError'),str(reply)[:250]
            until(lambda:'OpenAnimation=false' in ini.read_text(),3)
            shot('ai-changed')
            subprocess.run(profile_args+['--settings','--settings-at','ai,0'],env=env,check=True,timeout=5)
            time.sleep(.5)
            shot('ai-status')
            for i,name in [(1,'ai-clients'),(2,'ai-privacy')]:
                subprocess.run(profile_args+['--settings','--settings-at','ai,'+str(i)],env=env,check=True,timeout=4)
                shot(name)
            config(False)
            until(lambda:not path.exists(),5)
            until(lambda:not captured.exists(),2) # 套接字先消失，截图随后删除
            assert ws('find','sample','--no-start').returncode==4
            with socket.socket(socket.AF_UNIX) as client:
                assert client.connect_ex(str(path))!=0
            assert host.poll() is None
            print('Live ws, MCP gates, exclusion, audit and shutdown passed')
        finally:
            if relay:
                relay.close()
            if host.poll() is None:
                subprocess.run(profile_args+['--quit'],env=env,timeout=5)
                try:
                    host.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    host.terminate()
                    host.wait(3)


def confirmation_checks(out,work,env,profile_args,config,until):
    config(True)
    clock=work/'sleep'
    host_env=dict(env,LD_PRELOAD=str(out/'cli/libaccess_clock.so'),TEST_SLEEP_SECONDS=str(clock))
    log=work/'confirmation.log'
    with log.open('w') as stream:
        host=subprocess.Popen(profile_args+['--background'],stdout=stream,stderr=stream,env=host_env)
    relay=None
    try:
        until(lambda:any(p.is_socket() for p in (work/'run').glob('ls-*')),8)
        relay=Relay(out,env)
        relay.send('initialize',protocolVersion='2025-11-25',capabilities={},clientInfo={'name':'cards','version':'1'})
        assert 'result' in relay.get()
        relay.send('notifications/initialized')
        elapsed=0
        for tool,args in [('take_screenshot',{}),('change_settings',{'changes':[{'key':'Appearance/OpenAnimation','value':False}],
                                                                    'reason':'Confirmation lifetime'})]:
            def ask():
                marker=tool+': asking the user'
                n=log.read_text().count(marker)
                relay.send('tools/call',name=tool,arguments=args)
                until(lambda:log.read_text().count(marker)>n,3)
                time.sleep(.25)
            ask()
            relay.send('notifications/cancelled',requestId=relay.seq)
            ask()
            subprocess.run([out/'cli/access_input',f'close,{host.pid}'],check=True,timeout=3)
            assert relay.get()['result']['isError']
            ask()
            elapsed+=65
            clock.write_text(str(elapsed))
            reply=relay.get()['result']
            assert reply['isError'] and 'did not answer' in str(reply), reply
        assert not list((work/'run').glob('linuxshun-*.png'))
        assert 'OpenAnimation=true' in (work/'profile/linuxshun/linuxshun.ini').read_text()
    finally:
        if relay: relay.close()
        if host.poll() is None:
            subprocess.run(profile_args+['--quit'],env=env,timeout=5)
            try: host.wait(4)
            except subprocess.TimeoutExpired:
                host.kill()
                host.wait()
                raise
