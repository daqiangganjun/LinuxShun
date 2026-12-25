import os
from pathlib import Path
import subprocess
import sys
import time
import signal

work = Path(os.environ['WORK'])
assert os.environ['LINUXSHUN_NESTED'] == '1' and Path.home() == work/'home'
assert os.environ['DBUS_SESSION_BUS_ADDRESS'].startswith('unix:path='+str(work)+'/run/bus')
assert os.environ['AT_SPI_BUS_ADDRESS'] == os.environ['DBUS_SESSION_BUS_ADDRESS']
mode = sys.argv[1]
if mode == 'bus':
    import dbus.service
    import dbus.mainloop.glib
    from gi.repository import GLib
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    class Broker(dbus.service.Object):
        @dbus.service.method('org.a11y.Bus', out_signature='s')
        def GetAddress(self):
            return os.environ['AT_SPI_BUS_ADDRESS']

        @dbus.service.method('org.freedesktop.DBus.Properties', in_signature='ss',out_signature='v')
        def Get(self,interface,key):
            return True
    session = dbus.SessionBus()
    name = dbus.service.BusName('org.a11y.Bus', bus=session)
    broker = Broker(session,'/org/a11y/bus')
    GLib.MainLoop().run()
    sys.exit()
if mode == 'gtk':
    import gi
    gi.require_version('Gtk','3.0')
    from gi.repository import Gtk
    win = Gtk.Window(title='GTK 764')
    win.set_default_size(550,400)
    box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
    btn = Gtk.Button(label='保存文件')
    btn.connect('clicked',lambda *_: (work/'clicked').touch())
    box.pack_start(btn,False,False,20)
    box.pack_start(Gtk.Entry(),False,False,20)
    win.add(box)
    win.show_all()
    Gtk.main()
    sys.exit()
if mode == 'qt':
    from PyQt6.QtWidgets import (QApplication,QWidget,QPushButton,QTabWidget,QCheckBox,QLineEdit,QVBoxLayout,QListWidget)
    app = QApplication([])
    win = QWidget()
    win.setWindowTitle('Qt 913')
    win.resize(680,480)
    layout = QVBoxLayout(win)
    save = QPushButton('保存文件')
    save.clicked.connect(lambda *_: (work/'clicked').touch())
    layout.addWidget(save)
    tab = QTabWidget()
    tab.addTab(QWidget(),'首页')
    tab.addTab(QWidget(),'项目管理')
    tab.currentChanged.connect(lambda i: i==1 and (work/'tab').touch())
    layout.addWidget(tab)
    files = QListWidget()
    files.addItems(['成都','重庆'])
    files.itemSelectionChanged.connect(lambda: files.selectedItems() and (work/'list').touch())
    layout.addWidget(files)
    toggle=QCheckBox('启用同步')
    toggle.toggled.connect(lambda on: on and (work/'toggle').touch())
    layout.addWidget(toggle)
    edit = QLineEdit()
    edit.setAccessibleName('搜索词')
    edit.textChanged.connect(lambda text:(work/'edit').touch())
    layout.addWidget(edit)
    password = QLineEdit()
    password.setAccessibleName('Never expose')
    password.setEchoMode(QLineEdit.EchoMode.Password)
    layout.addWidget(password)
    win.show()
    sys.exit(app.exec())

import gi
gi.require_version('Atspi','2.0')
from gi.repository import Atspi
out = Path(sys.argv[2])
browsers = out.parent/'deps/access/browsers/usr/lib'
page = work/'sample.html'
page.write_text('<meta charset=utf-8><title>Probe 714</title><button style="background:#ffcc74;border:1px solid #696969" onclick="document.title=123">保存文件</button><input aria-label="搜索词">')
def start(target):
    env = os.environ.copy()
    args = [sys.executable,__file__,target]
    if target == 'kate':
        (work/'sample.txt').write_text('Sample')
        (work/'other.txt').write_text('Other')
        args = ['kate','-b','-n',str(work/'other.txt'),str(work/'sample.txt')]
    if target in ['chromium','firefox']:
        env['LD_LIBRARY_PATH'] = str(browsers/'x86_64-linux-gnu')
        if target == 'chromium':
            env['TMPDIR'] = '/proc/'+str(os.getpid())+'/cwd/tmp'
            args = [browsers/'chromium/chromium','--user-data-dir='+str(work/'chromium'),'--ozone-platform=wayland',
                '--no-first-run','--disable-background-networking','--disable-sync','--disable-default-apps',
                '--disable-gpu','--force-renderer-accessibility',page.as_uri()]
        else:
            profile = work/'ff'
            profile.mkdir()
            (profile/'user.js').write_text('user_pref("accessibility.force_disabled", -1);\nuser_pref("browser.shell.checkDefaultBrowser", false);\nuser_pref("browser.startup.firstrunSkipsHomepage",true);')
            args = [browsers/'firefox-esr/firefox-esr','--no-remote','--profile',profile,page.as_uri()]
    with open(target+'.log','w') as log:
        return subprocess.Popen(args,env=env,stdout=log,stderr=log,start_new_session=True)

def stop(p):
    try:
        os.killpg(p.pid,signal.SIGTERM)
    except ProcessLookupError:
        pass
    try:
        p.wait(2)
    except subprocess.TimeoutExpired:
        os.killpg(p.pid,signal.SIGKILL)
        p.wait()

def inspect(node,depth=0):
    if depth > 18:
        return
    if depth < 2 or (mode=='probe' and target=='kate' and node.get_role_name() in ['button','page tab','list item','menu','menu bar','tool bar','filler','panel','table cell']) or node.get_name() in ('保存文件','搜索词','项目管理','启用同步','成都','Never expose'):
        comp = node.get_component_iface()
        ext = comp.get_extents(Atspi.CoordType.WINDOW) if comp else None
        if node.get_name()=='保存文件':
            act=node.get_action_iface()
            print([act.get_action_name(i) for i in range(act.get_n_actions())],flush=True)
        print(node.get_process_id(),node.get_role_name(),node.get_name()[:50],
              [Atspi.state_get_name(state) if hasattr(Atspi,'state_get_name') else state.value_nick for state in node.get_state_set().get_states()],
              (ext.x,ext.y,ext.width,ext.height) if ext else None,node.get_interfaces(),flush=True)
    for i in range(min(100,node.get_child_count())):
        child = node.get_child_at_index(i)
        if child:
            inspect(child,depth+1)

if mode == 'probe':
    for target in ['qt','gtk','kate','firefox','chromium']:
        p = start(target)
        try:
            time.sleep(3 if target in ('firefox','chromium','kate') else 1)
            print(target,p.pid,p.poll(),flush=True)
            desk = Atspi.get_desktop(0)
            for i in range(desk.get_child_count()):
                try:
                    inspect(desk.get_child_at_index(i))
                except Exception as error:
                    print(str(error),flush=True)
        finally:
            stop(p)

if mode != 'probe':
    sys.path.insert(0,str(Path(__file__).parent.parent/'linux-plugins'))
    sys.argv[1:]=[str(out),mode]
    from protocol import Plugin,until,locale
    import dbus
    import json
    from PIL import Image
    screens=out.parent/'plugins2-screens'
    device=out/'app/nested_input'

def shot(name):
    time.sleep(.35)
    subprocess.run([device,'snapshot'],check=True,timeout=5)
    im=Image.open(work/'desktop.png').convert('RGB')
    im.save(screens/(name+'-'+locale+'.png'))
    return im


def window_find(target):
    p = start(target)
    try:
        def ready():
            assert p.poll() is None, (target, p.returncode)
            desk=Atspi.get_desktop(0)
            for i in range(desk.get_child_count()):
                app=desk.get_child_at_index(i)
                if app and app.get_process_id()==p.pid and app.get_child_count():
                    frame=app.get_child_at_index(0)
                    if not frame:
                        continue
                    text=frame.get_name()
                    if text and any(name in text for name in ('Qt 913','GTK 764','Probe 714','sample.txt','other.txt')):
                        return text
        caption=until(ready,8)
        time.sleep(.5)
        with Plugin('window-find',{'hotkey':'Ctrl+Shift+F8'}, {'hostHotkeys':True}) as plugin:
            query=('other.txt' if 'sample.txt' in caption else 'sample.txt') if target=='kate' else 'bcwj'
            rows=until(lambda: next((r for r in [plugin.query(query)] if r[0]['id']=='search'),None),2)
            assert rows[0]['id']=='search',rows
            assert any(e.get('name')=='register_hotkeys' for e in plugin.events)
            if target=='qt':
                plugin.note('hotkey',key='Ctrl+Shift+F8')
                subprocess.run([device,'move'],check=True)
                time.sleep(.5)
                shot('window-filter')
                subprocess.run([device,'esc'],check=True)
                time.sleep(.15)
            plugin.update(highlight=True)
            plugin.action(rows[0])
            time.sleep(.55 if target in ['qt','gtk'] else 2.5)
            image=shot('find-'+target)
            assert any(count>120 and r<10 and 140<g<159 and b>235 for count,(r,g,b) in image.getcolors(2000000)), 'No accent outline'
            if target in ['chromium','firefox']:
                # 用夹具按钮的底色定位，检查高亮四边，避免只验证画出了框。
                area=image.crop((0,0,360,250))
                def bounds(test):
                    points=[(i%area.width,i//area.width) for i,pixel in enumerate(area.getdata()) if test(*pixel)]
                    assert points
                    x,y=zip(*points)
                    return min(x),min(y),max(x),max(y)
                control=bounds(lambda r,g,b:(r,g,b)==(255,204,116))
                edge=bounds(lambda r,g,b:r<10 and 140<g<159 and b>235)
                assert max(abs(a-b) for a,b in zip(control,edge))<=4,(control,edge)
            subprocess.run([device,'enter'],check=True)
            if target in ['qt','gtk']:
                until(lambda:(work/'clicked').exists(),2)
                (work/'clicked').unlink()
            else:
                def activated():
                    desk=Atspi.get_desktop(0)
                    for i in range(desk.get_child_count()):
                        app=desk.get_child_at_index(i)
                        if app and app.get_process_id()==p.pid:
                            for j in range(app.get_child_count()):
                                frame=app.get_child_at_index(j)
                                expected=query if target=='kate' else '123'
                                if frame and expected in frame.get_name(): return True
                until(activated,4)
                shot('activated-'+target)
            assert plugin.query()[0]['id']=='search'
            if target=='qt':
                for text,marker in [('qytb','toggle'),('xmgl','tab'),('成都','list'),('ssc','edit')]:
                    plugin.action(plugin.query(text)[0])
                    time.sleep(.45)
                    shot('qt-'+marker)
                    subprocess.run([device,'enter'],check=True)
                    if marker=='edit':
                        time.sleep(.25)
                        subprocess.run([device,'focus'],input=b'z',check=True)
                    try:
                        until(lambda:(work/marker).exists(),1.5)
                    except AssertionError:
                        shot('qt-'+marker+'-error')
                        raise
        print('AT-SPI action passed',target,caption,flush=True)
    finally:
        stop(p)

def dolphin():
    bus=dbus.SessionBus()
    name='OpenExternallyCalledFolderInNewTab'
    def read():
        return subprocess.check_output(['kreadconfig6','--file','dolphinrc','--group','General','--key',name,'--default','none'],text=True).strip()
    cfg=Path(os.environ['XDG_CONFIG_HOME'])/'dolphinrc'
    cfg.write_text('[General]\nOpenExternallyCalledFolderInNewTab=false\nRememberOpenedTabs=false\n')
    folders=[work/'First',work/'Second']
    for folder in folders: folder.mkdir()
    processes=[]
    try:
        with Plugin('explorer-tabs') as plugin:
            rows=plugin.query()
            assert rows[0].get('valid',True) and read()=='true',rows
            plugin.action('status')
            assert read()=='false'
            plugin.action('status')
            assert read()=='true'
            plugin.update(reopen=True)
            assert plugin.query() and 'RememberOpenedTabs=true' in cfg.read_text()
            def services():
                return [n for n in bus.list_names() if n.startswith('org.kde.dolphin-')]
            def opened(folder):
                for service in services():
                    try:
                        obj=bus.get_object(service,'/dolphin/Dolphin_1')
                        if obj.isUrlOpen(folder.as_uri(),dbus_interface='org.kde.dolphin.MainWindow'):
                            return service
                    except dbus.DBusException as exc:
                        print(exc.get_dbus_name(),flush=True)
                return ''
            ids=[]
            for i,folder in enumerate(folders):
                args=['dolphin']+(['--new-window'] if i==0 else [])+[str(folder)]
                with open('dolphin.log','a') as log:
                    processes.append(subprocess.Popen(args,stdout=log,stderr=log,start_new_session=True))
                ids.append(until(lambda:opened(folder),5))
            assert ids[0]==ids[1] and len(services())==1 and opened(folders[0])
            shot('dolphin-tabs')
            # 用户后来改过的值不能在插件退出时被恢复覆盖。
            subprocess.check_call(['kwriteconfig6','--file','dolphinrc','--group','General','--key',name,'--delete'])
        assert read()=='none'
        assert 'RememberOpenedTabs=false' in cfg.read_text()
    finally:
        for p in reversed(processes): stop(p)

if mode == 'window':
    window_find('qt')
    window_find('gtk')
elif mode in ('firefox','chromium','kate'):
    window_find(mode)
elif mode=='dolphin':
    dolphin()
elif mode in ('bridge','shortcuts'):
    from bundled import exercise
    target = start('qt') if mode=='shortcuts' else None
    try:
        exercise(work,shot,until,locale,device,mode)
    finally:
        if target:
            stop(target)
elif mode in ('host','lifecycle'):
    from host import exercise
    exercise(out,work,shot,until,locale,device,mode)
