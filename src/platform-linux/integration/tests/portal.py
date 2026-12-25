import dbus
import os
import signal
import subprocess
import sys
import time
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
service = 'org.freedesktop.impl.portal.desktop.kde'
loop = GLib.MainLoop()
GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, signal.SIGTERM, loop.quit)
process = subprocess.Popen(['/usr/lib/x86_64-linux-gnu/libexec/xdg-desktop-portal-kde'])
try:
    for _ in range(60):
        if bus.name_has_owner(service):
            break
        time.sleep(.05)
    portal = bus.get_object(service, '/org/freedesktop/portal/desktop')
    mode = sys.argv[1]
    method = portal.get_dbus_method('SaveFile' if mode in ('portals', 'bar_save') else 'OpenFile',
                                    'org.freedesktop.impl.portal.FileChooser')
    opts = dbus.Dictionary({'modal':dbus.Boolean(True),
        'current_folder':dbus.ByteArray((os.environ['HOME']+'/资料\0').encode())},signature='sv')
    if mode == 'bar_folder':
        opts['directory'] = dbus.Boolean(True)
    def answered(response, results):
        print(response, *results.get('uris', []), flush=True)
        loop.quit()
    method(dbus.ObjectPath('/org/freedesktop/portal/desktop/request/1_42/test'),
           'org.example.Sample','','File test',opts,reply_handler=answered, timeout=600,
           error_handler=lambda error: loop.quit())
    loop.run()
finally:
    process.terminate()
    process.wait()
