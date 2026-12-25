"""只在私有测试总线上模拟 org.freedesktop.secrets，内容只在内存里。

org.linuxshun.Test.Set(名字, 值) 改变行为：locked、answer（accept、cancel）、refuse（从第几次写入起拒绝，0 为不拒绝）、hang。
org.linuxshun.Test.Serve(布尔) 占用或放开服务名。
org.linuxshun.Test.Dump() 返回 JSON：items、prompts。
"""
import json
import os
from pathlib import Path

import dbus
import dbus.lowlevel
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

work = Path(os.environ['WORK'])
assert os.environ['LINUXSHUN_NESTED'] == '1' and os.environ['DBUS_SESSION_BUS_ADDRESS'].startswith(f'unix:path={work}/run/bus')
dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
root = '/org/freedesktop/secrets'
prefix = 'org.freedesktop.Secret.'
login = root + '/collection/login'
none = dbus.ObjectPath('/')
state = dict(locked=os.environ.get('SECRETS_LOCKED') == '1', answer='accept', refuse=0, hang=False)
items, held = {}, []
count = dict(prompts=0, writes=0, serial=0)


def error(request, name):
    bus.send_message(dbus.lowlevel.ErrorMessage(request, name, 'test'))


def reply(request, signature='', *values):
    message = dbus.lowlevel.MethodReturnMessage(request)
    if signature:
        message.append(*values, signature=signature)
    bus.send_message(message)


def announce():
    signal = dbus.lowlevel.SignalMessage(root, prefix + 'Service', 'CollectionChanged')
    signal.append(dbus.ObjectPath(login), signature='o')
    bus.send_message(signal)


def refused():
    count['writes'] += 1
    return state['refuse'] and count['writes'] >= state['refuse']


def handle(request):
    interface, member, path = request.get_interface(), request.get_member(), request.get_path()
    args = request.get_args_list(byte_arrays=True)
    if interface == 'org.linuxshun.Test':
        if member == 'Set':
            state[str(args[0])] = type(state[str(args[0])])(args[1])
            if args[0] == 'refuse':
                count['writes'] = 0
            if args[0] == 'locked' and not args[1]:
                announce()
            if args[0] == 'hang' and not args[1]:
                for waiting in held:
                    handle(waiting)
                held.clear()
            return reply(request)
        if member == 'Serve':  # 模拟服务退出和出现
            (bus.request_name if args[0] else bus.release_name)('org.freedesktop.secrets')
            return reply(request)
        return reply(request, 's', json.dumps(dict(prompts=count['prompts'],
                     items={v['attributes']['key']: v['value'].decode('utf-8', 'backslashreplace') for v in items.values()})))
    if state['hang']:
        return held.append(request)
    kind = f'{interface.rsplit(".", 1)[-1]}.{member}'
    print(kind, flush=True)
    if kind == 'Service.OpenSession':
        if args[0] != 'plain':
            return error(request, 'org.freedesktop.DBus.Error.NotSupported')
        return reply(request, 'vo', dbus.String(''), dbus.ObjectPath(root + '/session/1'))
    if kind == 'Session.Close':
        return reply(request)
    if kind == 'Service.SearchItems':
        found = [dbus.ObjectPath(p) for p, v in items.items() if all(v['attributes'].get(k) == w for k, w in args[0].items())]
        return reply(request, 'aoao', [] if state['locked'] else found, found if state['locked'] else [])
    if kind == 'Service.ReadAlias':
        return reply(request, 'o', dbus.ObjectPath(login))
    if kind == 'Properties.Get':
        if args[1] == 'Locked':
            return reply(request, 'v', dbus.Boolean(state['locked']))
        return reply(request, 'v', dbus.Dictionary(items[path]['attributes'], signature='ss'))
    if kind == 'Service.Unlock':
        if not state['locked']:
            return reply(request, 'aoo', args[0], none)
        count['serial'] += 1
        return reply(request, 'aoo', [], dbus.ObjectPath(f'{root}/prompt/{count["serial"]}'))
    if kind == 'Prompt.Prompt':
        count['prompts'] += 1
        reply(request)
        accept = state['answer'] == 'accept'
        if accept:
            state['locked'] = False
        signal = dbus.lowlevel.SignalMessage(path, prefix + 'Prompt', 'Completed')
        signal.append(not accept, none, signature='bv')
        bus.send_message(signal)
        if accept:
            announce()
        return
    if state['locked']:
        return error(request, 'org.freedesktop.Secret.Error.IsLocked')
    if kind == 'Collection.CreateItem':
        if refused():
            return error(request, 'org.freedesktop.DBus.Error.AccessDenied')
        count['serial'] += 1
        item = f'{login}/{count["serial"]}'
        items[item] = dict(attributes={str(k): str(v) for k, v in args[0][prefix + 'Item.Attributes'].items()}, value=bytes(args[1][2]))
        return reply(request, 'oo', dbus.ObjectPath(item), none)
    if kind == 'Item.SetSecret':
        if refused():
            return error(request, 'org.freedesktop.DBus.Error.AccessDenied')
        items[path]['value'] = bytes(args[0][2])
        return reply(request)
    if kind == 'Item.GetSecret':
        return reply(request, '(oayays)', dbus.Struct((args[0], dbus.ByteArray(b''), dbus.ByteArray(items[path]['value']), 'text/plain')))
    if kind == 'Item.Delete':
        del items[path]
        return reply(request, 'o', none)
    if kind == 'Prompt.Dismiss':
        return reply(request)
    error(request, 'org.freedesktop.DBus.Error.UnknownMethod')


def receive(connection, request):
    if request.get_type() != dbus.lowlevel.MESSAGE_TYPE_METHOD_CALL or not (request.get_path() or '').startswith(root):
        return dbus.lowlevel.HANDLER_RESULT_NOT_YET_HANDLED
    handle(request)
    return dbus.lowlevel.HANDLER_RESULT_HANDLED


bus.add_message_filter(receive)
service = dbus.service.BusName('org.freedesktop.secrets', bus=bus, do_not_queue=True)
(work/'secrets-ready').touch()
GLib.MainLoop().run()
