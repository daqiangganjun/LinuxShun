"""从私有安装目录运行宿主、ws 和 stdio 中继。"""
import json
import os
from pathlib import Path
import subprocess
import time
from PIL import ImageChops
from host import Relay


def exercise(work, shot, until, locale, device, mode):
    assert os.environ['LINUXSHUN_NESTED']=='1' and Path.home()==work/'home'
    prefix=work/'prefix'
    profile=work/'profile'
    ini=profile/'linuxshun/linuxshun.ini'
    ini.parent.mkdir(parents=True)
    scope=work/'owned'
    scope.mkdir()
    env=dict(os.environ,WS_SETTINGS=str(ini),WS_LANG=locale,LINUXSHUN_UPDATE_FEED='http://127.0.0.1:1/latest',LINUXSHUN_PLUGIN_INDEX='http://127.0.0.1:1/index.json',
             PATH=str(prefix/'bin')+':/usr/bin:/bin')
    for key in ['LD_LIBRARY_PATH','LD_PRELOAD']:
        env.pop(key,None)
    manifest=prefix/'share/linuxshun/plugins'
    ids={file.parent.name for file in manifest.glob('*/plugin.json')}
    assert {'linuxshun.window-find','linuxshun.explorer-tabs','linuxshun.gestures','linuxshun.tools'} <= ids
    tool='plugin_linuxshun_tools_calc'
    program=[prefix/'bin/linuxshun','--profile',profile]

    def configure(plugins=False,actions=False,ai=True,tools=False,custom=False):
        if ini.exists():
            # 保留常驻插件刚写回的字段，按 QSettings 的文件锁协议更新。
            from PyQt6.QtCore import QSettings
            settings=QSettings(str(ini),QSettings.Format.IniFormat)
            if custom:
                settings.setValue('Plugin.linuxshun.window-find/Setting.hotkey','Ctrl+Alt+Y')
            else:
                settings.setValue('Mcp/Plugins',plugins)
                settings.setValue('Mcp/PluginActions',actions)
                settings.setValue('Plugin.linuxshun.tools/Ai',ai)
            settings.sync()
            assert settings.status()==QSettings.Status.NoError
            return
        text=f'''[Launcher]
ExplorerMenu=false
UriProtocol=false
[Appearance]
Language={locale}
[Index]
Scope=folders
Folders={scope}
[Update]
Automatic=false
UsageReport=false
[Clipboard]
Enabled=false
[Mcp]
Enabled=true
Plugins={str(plugins).lower()}
PluginActions={str(actions).lower()}
[Plugin.linuxshun.capture]
Enabled=false
[Plugin.linuxshun.gestures]
Enabled=false
[Plugin.linuxshun.translate]
Enabled=false
[Plugin.linuxshun.tools]
Enabled={str(tools).lower()}
Ai={str(ai).lower()}
'''
        pending=ini.with_suffix('.new')
        pending.write_text(text)
        pending.replace(ini)

    def ws(*args, success=True):
        answer=subprocess.run([prefix/'bin/ws','plugin',*args,'--json','--no-start'],env=env,capture_output=True,timeout=4)
        if success:
            assert answer.returncode==0, (args,answer.returncode,answer.stderr[:240],answer.stdout[:240])
            return json.loads(answer.stdout)
        assert answer.returncode!=0, args

    def running():
        answer=subprocess.run([prefix/'bin/ws','status','--json'],env=env,capture_output=True,timeout=3)
        return answer.returncode==0 and json.loads(answer.stdout).get('connected')

    def switch(name,on):
        if not on:
            result=ws('disable',name)
            assert result['plugin']['state']=='off',result
            return
        # ws 打开插件要用户在窗口里点确认，这里直接改设置文件，应用会重新读。
        from PyQt6.QtCore import QSettings
        settings=QSettings(str(ini),QSettings.Format.IniFormat)
        settings.setValue('Plugin.'+name+'/Enabled','true')
        settings.sync()
        assert settings.status()==QSettings.Status.NoError
        until(lambda:any(row['id']==name and row['state']=='on' for row in ws('list')),3)

    def listing():
        relay.send('tools/list')
        return {entry['name'] for entry in relay.get()['result']['tools']}

    def denied(name,**args):
        response=relay.call(name,**args)
        assert 'error' in response or response['result'].get('isError'),response

    def press(key):
        subprocess.run([device,key],check=True,timeout=3)

    def popup(key):
        time.sleep(.35)
        previous=shot(key+'-idle')
        press(key)
        opened=shot(key)
        assert sum(1 for value in ImageChops.difference(previous,opened).convert('L').getdata() if value>36)>1000,key
        press('esc')
        time.sleep(.25)

    configure()
    relay=None
    with (work/'host.log').open('w') as log:
        host=subprocess.Popen(program+['--background'],env=env,stdout=log,stderr=log)
        try:
            until(running,6)
            entries={row['id']:row for row in ws('list')}
            assert set(entries)==ids, set(entries)^ids
            assert entries['linuxshun.window-find']['state']=='off'
            if mode=='shortcuts':
                cfg=Path(os.environ['XDG_CONFIG_HOME'])/'dolphinrc'
                setting='OpenExternallyCalledFolderInNewTab'
                cfg.write_text('[General]\n'+setting+'=false\n')
                switch('linuxshun.explorer-tabs',True)
                until(lambda:setting+'=true' in cfg.read_text(),3)
                switch('linuxshun.explorer-tabs',False)
                until(lambda:setting+'=false' in cfg.read_text(),3)
                switch('linuxshun.window-find',True)
                popup('window-default')
                configure(custom=True)
                time.sleep(.7)
                popup('window-custom')
                switch('linuxshun.window-find',False)
                print('Default and custom shortcuts delivered and Dolphin setting restored')
                return
            found=ws('search','window-find')
            assert any(row['id']=='linuxshun.window-find' and row['state']=='bundled' for row in found),found
            ws('install','third.party',success=False)
            ws('remove','linuxshun.tools',success=False)
            switch('linuxshun.tools',True)
            relay=Relay(prefix,env)
            relay.send('initialize',protocolVersion='2025-11-25',capabilities={},clientInfo={'name':'fixture','version':'1'})
            assert 'result' in relay.get()
            relay.send('notifications/initialized')
            assert tool not in listing()
            denied(tool,query='6*7')
            denied('plugins_switch',id='linuxshun.tools',on=False)
            configure(plugins=True,tools=True)
            until(lambda:tool in listing())
            assert tool+'_run' not in listing()
            denied(tool+'_run',item_id='result')
            response=relay.call(tool,query='6*7')
            result=response['result']['structuredContent']
            assert any('42' in row['title'] for row in result['items']),response
            configure(plugins=True,actions=True,tools=True)
            until(lambda:tool+'_run' in listing())
            configure(plugins=True,actions=True,tools=True,ai=False)
            until(lambda:tool not in listing())
            denied(tool,query='6*7')
            configure(plugins=True,tools=True)
            until(lambda:tool in listing())
            switch('linuxshun.tools',False)
            until(lambda:tool not in listing())
            denied(tool,query='6*7')
            print('Verified installed ws and MCP permissions with a resident calculator')
        finally:
            if relay:
                relay.close()
            if host.poll() is None:
                subprocess.run(program+['--quit'],env=env,timeout=4)
                try:
                    host.wait(4)
                except subprocess.TimeoutExpired:
                    host.terminate()
                    host.wait(3)
            assert host.returncode==0
