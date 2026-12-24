import dbus,sys,subprocess,os,time,signal
signal.signal(signal.SIGTERM, lambda *args: sys.exit(0))
s=dbus.SessionBus()
p=subprocess.Popen(['/usr/lib/x86_64-linux-gnu/libexec/xdg-desktop-portal-kde'])
try:
 for i in range(60):
  if s.name_has_owner('org.freedesktop.impl.portal.desktop.kde'):break
  time.sleep(.05)
 portal=s.get_object('org.freedesktop.impl.portal.desktop.kde','/org/freedesktop/portal/desktop')
 method=portal.get_dbus_method('OpenFile' if sys.argv[1]=='portal' else 'SaveFile','org.freedesktop.impl.portal.FileChooser')
 opts=dbus.Dictionary({'modal':dbus.Boolean(True),'current_folder':dbus.ByteArray((os.environ['HOME']+'/资料\0').encode())},signature='sv')
 print(method(dbus.ObjectPath('/org/freedesktop/portal/desktop/request/1_42/test'),'org.example.Sample','','File test',opts))
finally:p.terminate();p.wait()
