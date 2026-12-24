#!/usr/bin/python3
import os
from pathlib import Path
import sys
import time

base = Path.home()
assert os.environ['DBUS_SYSTEM_BUS_ADDRESS'].startswith('unix:path='+str(base)+'/bus')
cmd = Path(sys.argv[0]).name
arg = sys.argv[1]
if cmd == 'plasma-apply-colorscheme':
    (base/'config/kdeglobals').write_text('[General]\nColorScheme='+arg+'\n')
elif cmd == 'kscreen-doctor':
    assert sys.argv[1:] == ['--dpms', 'off']
    (base/'off').touch()
elif arg == 'subscribe':
    time.sleep(24)
elif arg.startswith('get-sink'):
    file = base/arg[9:]
    if arg.endswith('mute'):
        print('Mute: yes' if file.exists() and file.read_text() == '1' else 'Mute: no')
    else:
        print('Volume:', file.read_text() if file.exists() else '35%')
else:
    (base/arg[9:]).write_text(sys.argv[3])
