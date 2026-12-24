"""检查实际应用对象对核心库的引用，包括没有被最终链接器保留的函数。"""
import pathlib
import re
import subprocess
import sys

nm, output, source = sys.argv[1:]
root = pathlib.Path(output)
objects = list((root / 'app').rglob('*.cpp.o'))
app = [p for p in objects if '/src/app/' in p.as_posix()]
if not app:
    sys.exit('Missing application objects')

def symbols(files, flags):
    text = subprocess.check_output([nm, '-C', '-j', *flags, *files], text=True)
    return {s for s in text.splitlines() if s.startswith('ws::')}

core = symbols([root / 'libwscore.a'], ['-g', '--defined-only'])
calls = symbols(app, ['-u'])
provided = symbols(objects, ['-g', '--defined-only'])
headers = '\n'.join(h.read_text() for h in pathlib.Path(source).glob('*.h'))
names = set(re.findall(r'(?:class |struct |namespace (?:ws::)?)([A-Za-z_]\w*)\b', headers))
names.update(re.findall(r'^\w+[ \t*&:<>]* (\w+)\(', headers, re.M))
def declared(s):
    prefix = re.match(r'ws::(\w+)', s)
    symbol = s.split('(')[0].split('[')[0].split('::')[-1].lstrip('~')
    return prefix and prefix[1] in names and re.search(r'\b' + re.escape(symbol) + r'\b', headers)

missing = {s for s in calls - provided - core if declared(s)}
if missing:
    sys.exit('Missing core definitions:\n' + '\n'.join(sorted(missing)))
print(f'Checked {len(app)} application objects and {len(calls & core)} core references')
