from contextlib import contextmanager
import os
from pathlib import Path
import select
import subprocess
import time
import dbus
from PIL import Image
from protocol import Plugin, case, root, screens, locale, until

assert os.environ['LINUXSHUN_NESTED'] == '1'
assert os.environ['WAYLAND_DISPLAY'] == 'wayland-nested'
assert os.environ['DBUS_SESSION_BUS_ADDRESS'].startswith('unix:path='+os.environ['WORK']+'/run/bus')
device = root/'app/nested_input'
bus = dbus.SessionBus()


@contextmanager
def fixture():
    proc = subprocess.Popen([root/'plugins/plugin_fixture'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,bufsize=0)

    def command(key=''):
        if key:
            proc.stdin.write(key.encode())
        assert select.select([proc.stdout],[],[],4)[0], ('No response', key)
        reply = proc.stdout.readline().decode().strip()
        assert reply, ('Fixture closed',proc.poll())
        if key == '?':
            return tuple(map(int,reply.split())) if reply != 'missing' else None
        if key:
            assert reply == 'ok', (key,reply)
        return reply

    try:
        assert command() == 'ready'
        until(lambda: command('?'))
        yield command
    finally:
        proc.stdin.close()
        try:
            proc.wait(2)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


def screenshot(name):
    time.sleep(.28)
    subprocess.run([device,'snapshot'],check=True,timeout=3)
    image = Image.open('desktop.png').convert('RGB')
    image.save(screens/(name+'-'+locale+'.png'))
    return image


def border(name, rect=None):
    img = screenshot(name)
    mask = img.convert('P',palette=Image.Palette.ADAPTIVE)
    colors = mask.getpalette()
    # 使用唯一强调色，排除提示条和客户区颜色。
    indices = [i for i in range(len(colors)//3) if colors[3*i] < 12 and 145 < colors[3*i+1] < 160 and colors[3*i+2] > 235]
    box = mask.point([255 if i in indices else 0 for i in range(256)],'L').getbbox()
    if rect is None:
        assert not box,(name,box)
    else:
        x,y,w,h = rect[:4]
        assert box and max(abs(a-b) for a,b in zip(box,(x,y,x+w,y+h))) <= 3,(name,box,rect)


def move():
    script = Path.cwd()/'move.js'
    script.write_text('for (const w of workspace.windowList()) { if (w.caption.includes("Editor 713")) {'
                      'let r = w.frameGeometry; w.frameGeometry = {x:80, y:270, width:r.width, height:r.height}; }}')
    kwin = bus.get_object('org.kde.KWin','/Scripting')
    idx = kwin.loadScript(str(script),'movetest',signature='ss',dbus_interface='org.kde.kwin.Scripting')
    assert idx >= 0
    bus.get_object('org.kde.KWin','/Scripting/Script'+str(idx)).run(dbus_interface='org.kde.kwin.Script')


def test_pin(win):
    with Plugin('topmost',{'hotkey':'Ctrl+Shift+F8'}, {'hostHotkeys':True}) as p:
        row = until(lambda: next((r for r in p.query('Editor') if r['id'].startswith('window:')),None))
        assert next(e for e in p.events if e.get("name") == "register_hotkeys")["arguments"]["keys"] == ['Ctrl+Shift+F8'], p.events
        win('k')
        def press():
            subprocess.run([device,'focus'],input=b'f',check=True,timeout=3)
            assert win() == 'pressed'
            p.note('hotkey',key='Ctrl+Shift+F8')
        press()
        until(lambda: win('?')[4])
        border('pinned',win('?'))
        win('r')
        until(lambda: win('?')[2] < 720)
        move()
        until(lambda: win('?')[:2] == (80,270))
        border('moved',win('?'))
        # 窗口顶部提示条正好覆盖 (400,300)，点击必须交给下面的客户区。
        press()
        until(lambda: not win('?')[4])
        press()
        until(lambda: win('?')[4])
        time.sleep(.14)
        subprocess.run([device,'left'],check=True)
        assert win() == 'clicked'
        win('m')
        until(lambda: win('?')[5])
        border('minimized')
        win('n')
        until(lambda: win('?')[7])
        win('d')
        time.sleep(.3)
        win('2')
        until(lambda: not win('?')[7])
        border('other-desktop')
        win('1')
        until(lambda: win('?')[7])
        border('restored',win('?'))
        win('f')
        until(lambda: win('?')[6])
        border('fullscreen')
        win('n')
        until(lambda: not win('?')[6])
        win('x')
        until(lambda: win('?')[2] >= 1275)
        border('maximized',win('?'))
        win('n')
        until(lambda: win('?')[2] < 1000)
        p.update(border=False)
        border('disabled')
        p.update(border=True)
        border('enabled',win('?'))
        press()
        until(lambda: not win('?')[4])
        with subprocess.Popen([device,'focus'],stdin=subprocess.PIPE) as keys:
            keys.stdin.write(b'ff')
            keys.stdin.close()
            subprocess.run([device,'away'],check=True)
            for _ in range(2):
                assert win() == 'pressed'
                p.note('hotkey',key='Ctrl+Shift+F8')
        assert p.query("Editor")[0]["data"]["on"]
        win('b')
        other = until(lambda: next((r for r in p.query('Browser') if r['id'].startswith('window:')),None))
        p.action(row)
        p.action(other)
        until(lambda: any(r['id']=='none' for r in p.query()))
        p.action('none')
        assert all(r['data']['on'] for r in p.query() if r['id'].startswith('window:'))
        p.action(row)
        until(lambda: win('?')[4])
    until(lambda: not win('?')[4])


def test_break(win):
    win('f')
    until(lambda: win('?')[6])
    with Plugin('break',{'interval':1,'headsUp':0,'away':20},LINUXSHUN_BREAK_FAST='1') as p:
        def status():
            return p.query()[0]['title']
        until(lambda: '全屏' in status() or 'full screen' in status())
        win('n')
        p.update(interval=1,headsUp=6,shortSeconds=10)
        time.sleep(1.15)
        screenshot('notice')
        p.update(interval=60,headsUp=0,shortSeconds=10)
        p.action('restart')
        p.action('short')
        def active():
            text = status()
            return '还剩' in text or ' left' in text
        until(active)
        img = screenshot('short')
        assert img.getpixel((25,25))[0] in range(12,28)
        subprocess.run([device,'esc'],check=True)
        until(lambda: not active())
        p.update(strict='all')
        p.action('long')
        until(active)
        screenshot('long')
        subprocess.run([device,'esc'],check=True)
        time.sleep(.2)
        assert active()
        win('h')
        time.sleep(3.25)
        win('u')
        until(lambda: not active())
        p.action('long')
        until(active)
        assert bus.request_name('org.freedesktop.ScreenSaver') == 1
        def lock(value):
            message = dbus.lowlevel.SignalMessage('/ScreenSaver','org.freedesktop.ScreenSaver','ActiveChanged')
            message.append(value, signature='b')
            bus.send_message(message)
            bus.flush()
        lock(True)
        until(lambda: not active())
        lock(False)
        p.action('pause')
        assert '暂停' in status() or 'paused' in status()
        p.action('resume')


def test_json():
    with Plugin('devtools') as p:
        text = '{"site":"LinuxShun","projects":[1,2,3],"enabled":true}'
        p.update(indent='4')
        p.action('view',text=text)
        img = screenshot('json')
        assert len(img.getcolors(1000000)) > 100


with fixture() as target:
    if case == 'pin':
        test_pin(target)
    elif case == 'rest':
        test_break(target)
        test_json()
    else:
        raise ValueError(case)
print('Private KWin test passed:',case)
