"""只在私有测试总线上模拟已解锁的钱包，测试值不写盘。"""
import os
from pathlib import Path

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

work = Path(os.environ['WORK'])
assert os.environ["WINSHUN_NESTED"] == "1" and Path.home() == work/"home"
assert os.environ['DBUS_SESSION_BUS_ADDRESS'].startswith(f'unix:path={work}/run/bus')
dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
service = dbus.service.BusName('org.kde.kwalletd6', bus=bus, do_not_queue=True)
values = {}


def receive(bus, request):
    if request.get_interface() != 'org.kde.KWallet' or request.get_type() != dbus.lowlevel.MESSAGE_TYPE_METHOD_CALL:
        return
    method = request.get_member()
    args = request.get_args_list(byte_arrays=True)
    print(method,request.get_signature(),flush=True)
    if method in ('networkWallet','localWallet'):
        signature,value = 's','test'
    elif method in ('isEnabled','isOpen','hasFolder','createFolder','disconnectApplication'):
        signature,value = 'b',True
    elif method == 'hasEntry':
        signature,value = 'b',args[2] in values
    elif method == 'writeEntry':
        values[args[2]] = args[3]
        signature,value = 'i',0
    elif method == 'readEntry':
        signature,value = 'ay',values[args[2]]
    elif method in ('open','close','openAsync'):
        signature,value = 'i',0 if method == 'close' else 1
    else:
        return
    reply = dbus.lowlevel.MethodReturnMessage(request)
    reply.append(value,signature=signature)
    bus.send_message(reply)
    return dbus.lowlevel.HANDLER_RESULT_HANDLED


bus.add_message_filter(receive)
(work/"wallet-ready").touch()
GLib.MainLoop().run()
