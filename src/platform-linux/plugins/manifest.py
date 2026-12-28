"""仅转换 Linux 的运行入口、路径和平台提示。"""
import json
from pathlib import Path
import re
import sys

source, output = map(Path, sys.argv[1:])
manifest = json.loads(source.read_text(encoding='utf-8'))
if manifest.get('author') == 'LingCore':
    brand = (Path(__file__).parents[1] / 'brand/Brand.h').read_text(encoding='utf-8')
    manifest['author'], manifest['homepage'] = (re.search(rf'{key} = "([^"]+)"', brand)[1] for key in ('kAuthor', 'kRepository'))
    # Linux 上的官方插件都以当前用户身份运行，不会提权。
    if 'elevated' in manifest.get('permissions', []):
        manifest['permissions'].remove('elevated')
plugin = manifest['id']
runtime = manifest.get('runtime')
if runtime:
    runtime['program'] = runtime['program'].removesuffix('.exe')
settings = {s['key']: s for s in manifest.get('settings', [])}
commands = {c['id']: c for c in manifest['commands']}


def label(zh, en):
    return dict(zh=zh, en=en)


def replace(old, new):
    global manifest
    manifest = json.loads(json.dumps(manifest, ensure_ascii=False).replace(old, new))


if plugin == 'linuxshun.topmost':
    replace('Win顺 以管理员身份运行时，管理员窗口也能置顶', '需要支持窗口置顶的 Wayland 桌面')
    replace('With LinuxShun running as administrator, administrator windows can be kept on top too',
            'Requires a Wayland desktop that can keep windows on top')
    # 原版默认 Win+Ctrl+T 在 Plasma 上是数位板的“启用/禁用触控工具”。
    settings['hotkey']['default'] = 'Win+Ctrl+O'
elif plugin == 'linuxshun.gestures':
    runtime['args'] = ['--plugin']
    manifest['permissions'] = ['ui', 'winshun:open', 'clipboard:write', 'notifications', 'selection:read', 'input:keyboard', 'input:pointer']
    manifest['description'] = label('按住右键、中键或侧键画手势，也可设置角落、屏幕边和划词动作。先打开手势设置的常规页，选择鼠标并授权。紧急停用按 Ctrl+Alt+Shift+F12。',
        'Draw with a mouse button, or use corners, edges and selected text. Choose a mouse in General. Press Ctrl+Alt+Shift+F12 to release it.')
    for key in ('mouse', 'keyboard', 'pointer'):
        manifest['settings'].append(dict(key=key, type='text' if key == 'mouse' else 'bool', title=key, hidden=True))
    at = next(i for i, s in enumerate(manifest['settings']) if s['key'] == 'brightnessStep') + 1
    manifest['settings'].insert(at, dict(key='volumeStep', type='number', min=0, max=25, step=1, unit='%', default=0,
        title=label('音量调节步长', 'Volume step'),
        hint=label('每次“音量加”或“音量减”调整的百分比（1%–25%）。0 为跟随系统的音量步长',
                   'Percentage change per Volume up or down action (1%–25%). 0 follows the system step')))
elif plugin == 'linuxshun.switches':
    settings['powerCommands']['hint'] = label('关机、重启、睡眠、休眠、锁屏、注销和关闭屏幕。除锁屏外会先确认',
        'Shut down, restart, sleep, hibernate, lock, sign out and turn off the display. All but lock ask first')
    settings['volumeStep']['hint'] = label('在音量行按 Alt+← / Alt+→ 每次调整的百分比',
                                           'Percentage step for Alt+Left or Alt+Right on the volume row')
    replace('资源管理器选项，', 'Dolphin 隐藏文件显示，')
    replace('Explorer options and', 'hidden files in Dolphin and')
    replace('按 Windows 的设置', '按系统的电源设置')
    replace('as Windows has it', 'as the power settings say')
elif plugin == 'linuxshun.kill':
    settings['showSystem']['hint'] = label('只列出当前用户的后台服务，保护桌面会话必需的进程',
        'Include background services of the current user. Essential session processes are protected')
    manifest['description'] = label('按名称或 PID 搜索当前用户的进程，显示内存和 CPU。Enter 请求退出，无响应时强制结束。Ctrl+Enter 包括子进程',
        'Find your processes by name or PID, with memory and CPU usage. Enter requests exit, then forces it if needed. Ctrl+Enter includes children')
elif plugin == 'linuxshun.bookmarks':
    manifest['settings'][1:1] = [dict(key=key, type='bool', default=True, title=label('搜 '+name, 'Search '+name))
                                  for key, name in [('chromium', 'Chromium'), ('brave', 'Brave')]]
    manifest['permissions'][0]['files:read'] = [
        'Chrome、Chromium、Edge、Brave、Firefox 本地书签和可选历史（含 Flatpak、Snap） / Local browser bookmarks and optional history including Flatpak and Snap']
    for sep in ['、', ', ', ' / ']:
        replace('Chrome'+sep+'Edge', ('Chrome'+sep+'Chromium'+sep+'Brave'+sep+'Edge'))
elif plugin == 'linuxshun.archive':
    settings['folders']['hint'] = label('用分号隔开，例如 ~/Downloads;/mnt/备份。留空查全部本地磁盘',
        'Separate with semicolons, e.g. ~/Downloads;/mnt/backup. Empty for all local drives')
elif plugin == 'linuxshun.expander':
    manifest['description'] = label('Wayland 下不监听全局输入。输入“缩写”选择短语，按 Enter 粘贴或复制，按 Ctrl+C 复制',
        'Wayland does not monitor global typing. Search for expander, select a phrase and press Enter to paste or copy. Ctrl+C copies')
    commands['expander']['hint'] = label('Enter 展开所选缩写，按结果提示粘贴', 'Enter to expand. Follow the result hint to paste')
    for key in ['instant','dropSpace']:
        settings[key]['disabled'] = True
        settings[key]['hint'] = label('Wayland 下不监听其他窗口输入，无法检测空格、标点或即时触发',
            'Wayland does not expose typing in other windows. Instant and delimiter triggers are unavailable')
    settings['exclude']['hint'] = label('由宿主自动粘贴时排除这些程序。用分号隔开，例如 code;kitty。手动复制不受影响',
        'Exclude these programs from host auto-paste, e.g. code;konsole. Manual copy is unaffected')
elif plugin == 'linuxshun.go':
    commands['code']['run']['program'] = 'code'
    commands['np']['run']['program'] = 'kate'
    commands['np']['title'] = label('用 Kate 打开', 'Open in Kate')
    dirs = {'downloads': '%XDG_DOWNLOAD_DIR%', 'desktop': '%XDG_DESKTOP_DIR%', 'documents': '%XDG_DOCUMENTS_DIR%',
            'pictures': '%XDG_PICTURES_DIR%', 'appdata': '%XDG_DATA_HOME%', 'temp': '%TMPDIR%',
            'startup': '%XDG_CONFIG_HOME%/autostart', 'hosts': '/etc/hosts'}
    commands['dl']['run']['folder'] = dirs['downloads']
    commands['desk']['run']['folder'] = dirs['desktop']
    for item in commands['go']['run']['items']:
        item['subtitle'] = item['open']['path'] = dirs[item['id']]
        if item['id'] == 'appdata':
            item['title'] = '应用数据'
            item['match'] = '应用数据 appdata XDG_DATA_HOME'

def disabled(key, zh, en, ru=None):
    setting = settings[key]
    setting['disabled'] = True
    setting['hint'] = label(zh,en)
    if ru:
        setting['hint']['ru'] = ru

if plugin == 'linuxshun.window-find':
    manifest['description'] = dict(zh='按 Win+Alt+F 或输入“窗内”，用拼音或名称定位当前窗口向 AT-SPI 提供的控件',
        en='Press Win+Alt+F or type wf to find accessible controls by name or pinyin',
        ru='Нажмите Win+Alt+F или введите wf для поиска доступных элементов окна')
    command = commands['window-find']
    command['description'] = dict(zh='在上一个窗口中用拼音或名称查找控件', en='Find controls in the previous window',ru='Поиск элементов в предыдущем окне')
    command['hint'] = dict(zh='Enter 定位，Tab 筛选，Esc 关闭',en='Enter to locate, Tab to filter, Esc to close',ru='Enter — перейти, Tab — фильтр, Esc — закрыть')
    settings['listTyping']['default'] = False
    settings['exclude']['default'] = ''
    disabled('listTyping','Wayland 不提供其他窗口的输入，按快捷键后再输入拼音','Wayland does not expose typing in other windows. Use the shortcut first','Wayland не передаёт ввод из других окон')
    disabled('exclude','仅用于列表直接打字。Wayland 下不监听其他窗口的输入','Applies only to global list typing, unavailable on Wayland','Только для прямого ввода, недоступного на Wayland')
elif plugin == 'linuxshun.explorer-tabs':
    manifest['name'] = commands['tabs']['title'] = label('Dolphin 标签页','Dolphin tabs')
    manifest['description'] = commands['tabs']['description'] = label('让外部打开的文件夹进入现有 Dolphin 窗口，停用时还原接管的选项',
        'Open external folders in existing Dolphin windows. Restore managed settings on shutdown')
    settings['merge']['hint'] = label('外部请求按 Dolphin 设置合并，Ctrl+N 和 --new-window 仍新开窗口','Dolphin handles external folders. Ctrl+N and --new-window still open a window')
    settings['reopen']['title'] = label('重新打开 Dolphin 时恢复会话','Restore the previous Dolphin session')
    settings['reopen']['hint'] = label('使用 Dolphin 自带的记住标签页，请重开 Dolphin 使保存生效。关闭时保留原有偏好','Use Dolphin session saving. Reopen Dolphin to apply. Off leaves existing preferences intact')
    settings['restore']['hint'] = label('登录后插件首次启动时，若已有上次的 Dolphin 会话则恢复','Restore a saved Dolphin session on the first plugin start after login')
    disabled('target','Dolphin 自行选择已有窗口，未提供选择最早窗口的设置','Dolphin selects the destination and offers no oldest-window preference')
    disabled('reuse','Dolphin 会自动切换到已有的同目录标签页，无法单独关闭','Dolphin always reuses an existing tab for the same location')
    disabled('windowsFor','Dolphin 不提供按调用程序区分的设置。可用 dolphin --new-window','No per-caller preference in Dolphin. Use dolphin --new-window')
    disabled('reopenKey','由 Dolphin 管理 Ctrl+Shift+T，可在 Dolphin 快捷键中修改。无法在此恢复已关闭的单独窗口',
        'Dolphin manages Ctrl+Shift+T. Edit Dolphin shortcuts there. Its closed-window history is not exposed')

# 适用范围按代码实际依赖的能力标注，不写的通用。
FIT = {
    # evdev 虚拟鼠标交给 KWin 的输入设备接口接管，指针和窗口也走 KWin。
    'linuxshun.gestures': dict(desktops=['kde'], requires=['pointer', 'windows']),
    # 置顶经 Plasma 的窗口管理接口。
    'linuxshun.topmost': dict(desktops=['kde'], requires=['windows']),
    # 只改 Dolphin 的设置，经 kreadconfig6、kwriteconfig6。
    'linuxshun.explorer-tabs': dict(desktops=['kde']),
    # AT-SPI 的控件要靠窗口列表给出的窗口位置定位。
    'linuxshun.window-find': dict(desktops=['kde'], requires=['windows']),
}
if plugin in FIT:
    manifest['linux'] = FIT[plugin]

# 上游版本没变、Linux 这边的内容变了时加第四位，已安装的才收得到更新。上游升版本后删掉那一行。
REVISION = {
    'linuxshun.explorer-tabs': ('1.3.2', 1),
    'linuxshun.mic-feedback': ('1.0.0', 1),
    'linuxshun.switches': ('1.4.0', 1),
    'linuxshun.topmost': ('1.2.2', 1),
    'linuxshun.window-find': ('1.0.0', 1),
}
if plugin in REVISION and manifest['version'] == REVISION[plugin][0]:
    manifest['version'] += f'.{REVISION[plugin][1]}'

output.parent.mkdir(exist_ok=True, parents=True)
content = json.dumps(manifest, ensure_ascii=False, indent=2)+'\n'
if not output.exists() or output.read_text(encoding='utf-8') != content:
    output.write_text(content, encoding='utf-8')
