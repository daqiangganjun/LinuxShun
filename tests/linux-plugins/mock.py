import os
import select
from pathlib import Path
import dbus
import dbus.service
import dbus.mainloop.glib
from gi.repository import GLib

assert os.environ['DBUS_SYSTEM_BUS_ADDRESS'].startswith('unix:path='+str(Path.home())+'/bus')
dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
login = 'org.freedesktop.login1'
saver = 'org.freedesktop.ScreenSaver'
nm = 'org.freedesktop.NetworkManager'
props = 'org.freedesktop.DBus.Properties'
names = [dbus.service.BusName(name, bus=bus) for name in
         [login, saver, nm, 'org.bluez', 'org.kde.Shutdown', 'org.freedesktop.UPower']]
events = Path.home()/'events'


def record(text):
    with events.open('a') as f:
        print(text, file=f)


class Login(dbus.service.Object):
    fds = {}
    screen = False

    @dbus.service.method(login+'.Manager', in_signature='ssss', out_signature='h')
    def Inhibit(self, what, who, why, mode):
        assert mode == 'block' and what in ('sleep', 'handle-lid-switch')
        r, w = os.pipe()
        fd = dbus.types.UnixFd(w)
        os.close(w)
        self.fds[r] = what
        record(what)
        return fd

    @dbus.service.method('org.linuxshun.Fixture', in_signature='', out_signature='u')
    def State(self):
        for fd in select.select(list(self.fds), [], [], 0)[0]:
            os.close(fd)
            del self.fds[fd]
        return int('sleep' in self.fds.values()) + 2 * int(self.screen)

    @dbus.service.method(login+'.Manager', in_signature='b')
    def Suspend(self, confirm):
        assert confirm
        record('Suspend')

    @dbus.service.method(login+'.Manager', in_signature='b')
    def PowerOff(self, confirm):
        assert confirm
        record('PowerOff')

    @dbus.service.method(login+'.Manager', in_signature='b')
    def Reboot(self, confirm):
        assert confirm
        record('Reboot')

    @dbus.service.method(login+'.Manager', in_signature='b')
    def Hibernate(self, confirm):
        assert confirm
        record('Hibernate')


class Screen(dbus.service.Object):
    @dbus.service.method(saver, in_signature='ss', out_signature='u')
    def Inhibit(self, name, reason):
        power.screen = True
        return 42

    @dbus.service.method(saver, in_signature='u')
    def UnInhibit(self, cookie):
        assert cookie == 42
        power.screen = False

    @dbus.service.method(saver)
    def Lock(self):
        record('Lock')

    @dbus.service.method('org.kde.Shutdown')
    def logout(self):
        record('logout')


class Properties(dbus.service.Object):
    values = {'WirelessEnabled': True, 'WirelessHardwareEnabled': True, 'Connectivity': 4,
              'PrimaryConnectionType': '802-11-wireless', 'Powered': True, 'LidIsPresent': True,
              'DeviceType': 2, 'State': 100}

    @dbus.service.method(nm, out_signature='ao')
    def GetDevices(self):
        return ['/org/freedesktop/NetworkManager/Devices/1']

    @dbus.service.method(props, in_signature='ss', out_signature='v')
    def Get(self, interface, name):
        return self.values[name]

    @dbus.service.method(props, in_signature='ssv')
    def Set(self, interface, name, value):
        assert name in ('WirelessEnabled', 'Powered')
        self.values[name] = value
        self.PropertiesChanged(interface, {name: value}, [])

    @dbus.service.signal(props, signature='sa{sv}as')
    def PropertiesChanged(self, interface, changed, invalid):
        pass

    @dbus.service.method('org.freedesktop.DBus.ObjectManager', out_signature='a{oa{sa{sv}}}')
    def GetManagedObjects(self):
        return {'/org/bluez/hci2': {'org.bluez.Adapter1': {'Powered': self.values['Powered']}}}


power = Login(bus, '/org/freedesktop/login1')
screens = [Screen(bus, p) for p in ['/Shutdown', '/ScreenSaver']]
devices = [Properties(bus, p) for p in ['/', '/org/bluez/hci2', '/org/freedesktop/NetworkManager', '/org/freedesktop/NetworkManager/Devices/1', '/org/freedesktop/UPower']]
(Path.home()/'ready').touch()
GLib.MainLoop().run()
