"""真实插件通过宿主打开设置。测试会话不代替用户授予许可。"""
from pathlib import Path
import os
import subprocess
import sys
from PIL import Image

work = Path(os.environ['WORK'])
assert os.environ.get('LINUXSHUN_NESTED') == '1' and os.environ.get('HOME') == str(work/'home')
assert os.environ.get('WAYLAND_DISPLAY') == 'wayland-nested'
assert os.environ['DBUS_SESSION_BUS_ADDRESS'].startswith(f'unix:path={work}/run/bus')
sys.path.insert(0, str(Path(__file__).resolve().parents[4]/'tests/linux-plugins'))
sys.argv[1:] = [str(work/'prefix'), 'window-permission']
from protocol import Plugin, until

def state_is(on):
    state = subprocess.check_output(['busctl','--user','get-property','org.a11y.Bus','/org/a11y/bus',
                                     'org.a11y.Status','IsEnabled'], text=True)
    return state.strip() == ('b true' if on else 'b false')

def check_state():
    assert state_is(False)

def key(action):
    subprocess.run([work/'prefix/bin/nested_input',action],check=True)

def picture(name):
    key('snapshot')
    folder = Path(__file__).resolve().parents[4]/'build/final2-screens'/os.environ['LANG']
    (folder/f'{name}.png').write_bytes((work/'desktop.png').read_bytes())

with Plugin('window-find', {'hotkey':'Ctrl+Shift+F8'}, {'hostHotkeys':True}) as plugin:
    check_state()
    rows=plugin.query('test')
    assert len(rows)==1 and rows[0]['id']=='accessibility' and rows[0].get('valid',True), rows
    assert 'AT-SPI' in str(rows)
    # 弹窗跟随上一个外部窗口，位置可能不同。检查面板底色与模式标签。
    def visible(popup):
        key('snapshot')
        with Image.open(work/'desktop.png') as frame:
            colors={rgb:n for n,rgb in frame.convert('RGB').getcolors(2000000)}
        panel=colors.get((32,32,32),0)>30000 and colors.get((0,103,192),0)>300
        return panel if popup else not panel and (work/'desktop.png').stat().st_size>50000

    assert plugin.action(rows[0])
    until(lambda:visible(False),6)
    check_state()
    key('esc')
    plugin.note('hotkey',key='Ctrl+Shift+F8')
    until(lambda:visible(True),5)
    picture('window-find-disabled')
    check_state()
    key('enter')
    until(lambda:visible(False),6)
    picture('window-find-settings')
    check_state()
    key('integration:904,260 272')
    until(lambda: state_is(True) and plugin.query('test')[0]['id']!='accessibility',4)
    picture('window-find-allowed')
    key('integration:904,260 272')
    # 宿主先撤销插件读取权，再归还系统开关。两个状态都要等到。
    until(lambda: state_is(False) and plugin.query('test')[0]['id']=='accessibility',4)
    record=Path(os.environ['XDG_CONFIG_HOME'])/'linuxshun/integration.ini'
    until(lambda: 'accessibilityOwned=false' in record.read_text(),2)
    print('Window Find followed the host permission, including revocation')
