"""仅转换 Linux 的运行入口、路径和平台提示。"""
import json
from pathlib import Path
import sys

source, output = map(Path, sys.argv[1:])
manifest = json.loads(source.read_text(encoding='utf-8'))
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


if plugin == 'winshun.topmost':
    replace('Win顺 以管理员身份运行时，管理员窗口也能置顶', '需要 KDE Plasma Wayland 会话')
    replace('With WinShun running as administrator, administrator windows can be kept on top too',
            'Requires KDE Plasma on Wayland')
elif plugin == 'winshun.gestures':
    runtime['args'] = ['--plugin']
    manifest['permissions'] = ['ui', 'winshun:open', 'clipboard:write', 'notifications', 'selection:read']
    manifest['description'] = label('按住右键、中键或侧键画手势，也可设置角落、屏幕边和划词动作。先打开手势设置的常规页，选择鼠标并授权。紧急停用按 Ctrl+Alt+Shift+F12。',
        'Draw with a mouse button, or use corners, edges and selected text. Choose a mouse in General. Press Ctrl+Alt+Shift+F12 to release it.')
    for key in ('mouse', 'keyboard', 'pointer'):
        manifest['settings'].append(dict(key=key, type='text' if key == 'mouse' else 'bool', title=key, hidden=True))
elif plugin == 'winshun.switches':
    settings['powerCommands']['hint'] = label('关机、重启、睡眠、休眠、锁屏、注销和关闭屏幕。除锁屏外会先确认',
        'Shut down, restart, sleep, hibernate, lock, sign out and turn off the display. All but lock ask first')
    settings['volumeStep']['hint'] = label('在音量行按 Alt+← / Alt+→ 每次调整的百分比',
                                           'Percentage step for Alt+Left or Alt+Right on the volume row')
    replace('资源管理器选项，', 'Dolphin 隐藏文件显示，')
    replace('Explorer options and', 'hidden files in Dolphin and')
    replace('Windows', 'Plasma')
elif plugin == 'winshun.kill':
    settings['showSystem']['hint'] = label('只列出当前用户的后台服务，保护桌面会话必需的进程',
        'Include background services of the current user. Essential session processes are protected')
    manifest['description'] = label('按名称或 PID 搜索当前用户的进程，显示内存和 CPU。Enter 请求退出，无响应时强制结束。Ctrl+Enter 包括子进程',
        'Find your processes by name or PID, with memory and CPU usage. Enter requests exit, then forces it if needed. Ctrl+Enter includes children')
elif plugin == 'winshun.bookmarks':
    manifest['settings'][1:1] = [dict(key=key, type='bool', default=True, title=label('搜 '+name, 'Search '+name))
                                  for key, name in [('chromium', 'Chromium'), ('brave', 'Brave')]]
    manifest['permissions'][0]['files:read'] = [
        'Chrome、Chromium、Edge、Brave、Firefox 本地书签和可选历史（含 Flatpak、Snap） / Local browser bookmarks and optional history including Flatpak and Snap']
    for sep in ['、', ', ', ' / ']:
        replace('Chrome'+sep+'Edge', ('Chrome'+sep+'Chromium'+sep+'Brave'+sep+'Edge'))
elif plugin == 'winshun.archive':
    settings['folders']['hint'] = label('用分号隔开，例如 ~/Downloads;/mnt/备份。留空查全部本地磁盘',
        'Separate with semicolons, e.g. ~/Downloads;/mnt/backup. Empty for all local drives')
elif plugin == 'winshun.expander':
    manifest['description'] = label('Wayland 下不监听全局输入。输入“缩写”选择短语，按 Enter 粘贴或复制，按 Ctrl+C 复制',
        'Wayland does not monitor global typing. Search for expander, select a phrase and press Enter to paste or copy. Ctrl+C copies')
    commands['expander']['hint'] = label('Enter 展开所选缩写，按结果提示粘贴', 'Enter to expand. Follow the result hint to paste')
    for key in ['instant','dropSpace']:
        settings[key]['disabled'] = True
        settings[key]['hint'] = label('Wayland 下不监听其他窗口输入，无法检测空格、标点或即时触发',
            'Wayland does not expose typing in other windows. Instant and delimiter triggers are unavailable')
    settings['exclude']['hint'] = label('由宿主自动粘贴时排除这些程序。用分号隔开，例如 code;konsole。手动复制不受影响',
        'Exclude these programs from host auto-paste, e.g. code;konsole. Manual copy is unaffected')
elif plugin == 'winshun.go':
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

output.parent.mkdir(exist_ok=True, parents=True)
content = json.dumps(manifest, ensure_ascii=False, indent=2)+'\n'
if not output.exists() or output.read_text(encoding='utf-8') != content:
    output.write_text(content, encoding='utf-8')
