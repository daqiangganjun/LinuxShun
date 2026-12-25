#!/usr/bin/env python3
"""只有测试在用的假 systemd 用户管理器：收下作用域请求，打印属性，不真的建立限制。"""
import os
import sys
import gi
gi.require_version('Gio', '2.0')
from gi.repository import Gio, GLib

INTERFACE = Gio.DBusNodeInfo.new_for_xml('''<node><interface name="org.freedesktop.systemd1.Manager">
<method name="StartTransientUnit"><arg type="s" direction="in"/><arg type="s" direction="in"/>
<arg type="a(sv)" direction="in"/><arg type="a(sa(sv))" direction="in"/><arg type="o" direction="out"/></method>
<method name="Subscribe"/>
<signal name="JobRemoved"><arg type="u"/><arg type="o"/><arg type="s"/><arg type="s"/></signal>
</interface></node>''').interfaces[0]
UNIT = Gio.DBusNodeInfo.new_for_xml('''<node><interface name="org.freedesktop.systemd1.Unit">
<property name="InvocationID" type="ay" access="read"/></interface></node>''').interfaces[0]
PATH, NAME = '/org/freedesktop/systemd1', INTERFACE.name


def called(bus, sender, path, interface, method, args, call):
    if method != 'StartTransientUnit':
        return call.return_value(None)
    unit, mode, properties, _ = args.unpack()
    values = {k: v for k, v in properties if isinstance(v, (int, str, bool))}
    print(unit, *(f'{k}={v}' for k, v in sorted(values.items())), sep='|', flush=True)
    job = PATH + '/job/1'
    call.return_value(GLib.Variant('(o)', (job,)))
    GLib.idle_add(lambda: bus.emit_signal(None, PATH, NAME, 'JobRemoved', GLib.Variant('(uoss)', (1, job, unit, 'done'))) and False)


def connected(server, bus):
    kept.append(bus)
    bus.register_object(PATH, INTERFACE, called, None, None)
    bus.register_object(PATH + '/unit/self', UNIT, None, lambda *_: GLib.Variant('ay', bytes(range(16))), None)
    return True


kept = []
address = sys.argv[1]
server = Gio.DBusServer.new_sync('unix:path=' + address, Gio.DBusServerFlags.NONE, Gio.dbus_generate_guid(), None, None)
server.connect('new-connection', connected)
server.start()
print('ready', flush=True)
GLib.timeout_add_seconds(25, lambda: os._exit(0))
GLib.MainLoop().run()
