"""在现有 Linux QML 副本中启用已接线的系统整合选项。"""
from pathlib import Path
import sys

path = Path(sys.argv[1])
body = path.read_text()


def edit(old, new):
    global body
    if old not in body:
        raise ValueError('Check SettingsWindow.qml: ' + old)
    body = body.replace(old, new)


def between(start, end, replacement):
    i = body.index(start)
    j = body.index(end, i)
    edit(body[i:j], replacement)


edit('import LinuxShun\n', 'import LinuxShun\nimport LinuxShun.Desktop 1.0\n')
for title in ('任务栏入口','系统搜索接管','文件管理器整合','对话框联动','任务栏搜索框里的常用应用'):
    anchor = f'title: qsTr("{title}")'
    edit('linuxUnavailable: true\n                    enabled: false\n                    '+anchor,anchor)
edit('任务栏搜索框可单独使用，也可与 Windows 搜索并存。',
     '右键 Plasma 面板，选择“添加部件”，搜索“Win顺”。安装不会更改面板。')
between('id: taskbarButtonRow','id: taskbarStyleRow','''id: taskbarButtonRow
                    property int chosen: -1
                    title: qsTr("把 Win顺 按钮固定到任务栏")
                    description: qsTr("右键 Win顺 搜索部件，选择“把 Win顺 固定到任务栏”，也可以在应用程序启动器里右键固定。")
                }

                SettingRow {
                    ''')
edit('shown: taskbarButtonRow.boxes && taskbarButtonRow.boxOn','shown: true')
edit('shown: taskbarStyleRow.shown && window.editor.searchBoxCanChooseSide','shown: false')
edit('title: qsTr("隐藏任务栏上的 Windows 搜索")','linuxUnavailable: true\n                    enabled: false\n                    title: qsTr("隐藏任务栏上的 Windows 搜索")')
edit('用 Win+S 打开 Win顺','用 Meta+S 打开 Win顺')
edit('切换时文件管理器会重启，打开的文件夹窗口会关闭','使用 KDE 全局快捷键。如果有冲突，请先在系统设置中解除占用。')
between('                            // Explorer takes the change','                    title: qsTr("在开始菜单里打字，也用 Win顺 搜索")','''                            window.editor.taskbarWinS = on
                        }
                    }
                }

                SettingRow {
                    linuxUnavailable: true
                    enabled: false
''')
edit("需先在“插件”里启用“截图”插件才会显示","使用前请在“插件”里启用“截图”插件")
edit('文件管理器右键“','Dolphin 右键“')
edit('右键文件夹、文件夹空白处或磁盘，只在那里面搜；由文件管理器的服务菜单提供','右键文件夹或文件夹空白处，只在那里面搜')
edit('                SettingRow { // GitHub #358\n                    title: qsTr("linuxshun:// 链接")','''                SettingRow {
                    title: qsTr("Dolphin 右键“识别文字（Win顺）”")
                    enabled: window.editor.screenshotHistory
                    description: window.editor.screenshotHistory ? qsTr("右键单张图片，使用截图插件识别文字")
                        : qsTr("请先在“插件”里启用截图插件。")
                    ToggleSwitch {
                        dpr: window.dpr
                        checked: window.editor.screenshotHistory && DesktopOptions.ocr
                        onToggled: (on) => DesktopOptions.ocr = on
                    }
                }

                SettingRow {
                    title: qsTr("linuxshun:// 链接")''')
edit('在文件管理器、Directory Opus 或桌面选中文件按空格，不打开就能看内容',
     '在 Dolphin 中右键预览，或启用桌面辅助功能后按 Ctrl+Alt+Space。Wayland 不监听单独的空格键，直接读取选区，剪贴板保持不变。')
edit('按空格预览文件','Dolphin 预览文件')
edit('在文件管理器里按空格预览','在 Dolphin 里按 Ctrl+Alt+Space 预览')
edit('不用打开搜索框：在文件管理器、Directory Opus 或桌面选中文件按空格','在 Dolphin 选中文件后按 Ctrl+Alt+Space，或使用右键菜单')
edit('destination: qsTr("Linux 版暂不支持此功能。")','destination: window.editor.spacePreview ? qsTr("已开启") : qsTr("去开启")')
edit('SettingsLinkRow { // GitHub #637\n                    enabled: false','SettingsLinkRow { // GitHub #637')
edit('已开启 · 用 Win+S 代替 Windows 自带搜索','已开启 · 用 Meta+S 打开 Win顺')
edit('未开启 · 也可在开始菜单里直接打字搜索','未开启 · 使用 KDE 全局快捷键')
edit('editor.taskbarWinS ? "Win+S"', 'editor.taskbarWinS ? "Meta+S"')
edit('window.editor.spacePreview ? qsTr("空格")','window.editor.spacePreview ? "Ctrl+Alt+Space"')
edit('选中文件夹按空格','选中文件夹按预览快捷键')
edit('这些扩展名的文件按空格','这些扩展名的文件按预览快捷键')
edit('Ctrl+G 转到文件管理器的文件夹','Ctrl+G 跳转到文件夹')
edit('在“打开”“另存为”里按 Ctrl+G，转到文件管理器当前的文件夹',
     '仅在识别出的 KDE 和 GTK 文件对话框中启用。请开启桌面辅助功能，并在剪贴板设置授权自动粘贴所需的键盘权限。')
edit('在“打开”“另存为”旁搜文件夹和文件，选中后直接转过去',
     '在“打开”“另存为”旁搜文件夹和文件，选中后直接转过去；GTK 自带的打开窗口只填好路径，回车由你按。需要上面的辅助功能开关和键盘授权。')
for name in ('arkePreviewRow','explorerTypingRow','explorerTypingFrameRow','desktopTypingRow','opusTypingRow',
             'oneCommanderTypingRow','arkeTypingRow','opusScopeRow','folderTypingRow','dialogTypingRow','dialogRulesRow'):
    edit('id: '+name+'\n','id: '+name+'\n                    enabled: false\n                    linuxUnavailable: true\n')
for title in ('让其他软件把 Win顺 当作 Everything 搜索',):
    edit('title: qsTr("'+title+'")','enabled: false\n                    linuxUnavailable: true\n                    title: qsTr("'+title+'")')
between('id: dialogBarSuggestionSourcesRow','                    ScopeTabs {','''id: dialogBarSuggestionSourcesRow
                    sub: true
                    shown: DesktopOptions.access && (window.editor.dialogBar || window.editor.dialogJump)
                    stackControl: true
                    title: qsTr("常用位置里列出的内容")
                    description: qsTr("搜索框没打字时和 Ctrl+G 列出 Dolphin 打开着的文件夹、收藏夹和 Win顺 最近使用的位置。")

''')
edit('qsTr("已打开文件夹"), qsTr("剪贴板"), qsTr("收藏夹")','qsTr("已打开文件夹"), qsTr("收藏夹")')
edit('if (window.editor.dialogBarSuggestClipboard) list.push(1)','')
edit('else if (index === 1) window.editor.dialogBarSuggestClipboard = on','')
for key, index in (('Favorites',2),('Recent',3)):
    edit(f'dialogBarSuggest{key}) list.push({index})',f'dialogBarSuggest{key}) list.push({index-1})')
    edit(f'index === {index}) window.editor.dialogBarSuggest{key}',f'index === {index-1}) window.editor.dialogBarSuggest{key}')
permission = '''                SettingRow {
                    title: qsTr("允许读取 Dolphin 选中项和文件对话框")
                    description: DesktopOptions.accessProblem || qsTr("打开后会启用 KDE 的辅助功能，部分程序可能略微变慢。关闭时会保留原本已开启的辅助功能。")
                    ToggleSwitch {
                        objectName: "accessSwitch"
                        dpr: window.dpr
                        checked: DesktopOptions.access
                        onToggled: on => DesktopOptions.access = on
                    }
                }

'''
for section, name in (('文件管理器整合','dolphinAccessSwitch'),('对话框联动','dialogAccessSwitch')):
    start = body.index(f'title: qsTr("{section}")')
    pos = body.index('                SettingRow {',start)
    body = body[:pos] + permission.replace('accessSwitch',name) + body[pos:]

# 右键菜单只需要文件参数，和读取选区的权限分开。
start = body.index('                SettingRow { // GitHub #637\n                    id: spacePreviewRow')
end = body.index('                SettingRow { // GitHub #691',start)
shortcut = body[start:end]
menu = '''                SettingRow {
                    title: qsTr("Dolphin 右键“预览（Win顺）”")
                    description: qsTr("直接预览右键选中的文件，无需开启辅助功能。")
                    ToggleSwitch {
                        dpr: window.dpr
                        checked: DesktopOptions.previewMenu
                        onToggled: on => DesktopOptions.previewMenu = on
                    }
                }

'''
edit(shortcut,menu)
after = body.index('                SettingRow {',body.index('objectName: "dolphinAccessSwitch"'))
body = body[:after]+shortcut+body[after:]
hint = 'qsTr("请先开启上方的“允许读取 Dolphin 选中项和文件对话框”。")'
edit('id: spacePreviewRow\n','id: spacePreviewRow\n                    enabled: DesktopOptions.access\n')
edit('title: qsTr("Ctrl+G 跳转到文件夹")','enabled: DesktopOptions.access\n                    title: qsTr("Ctrl+G 跳转到文件夹")')
edit('qsTr("Dolphin 预览文件")','qsTr("在 Dolphin 中按 Ctrl+Alt+Space 预览")')
between('                    description: qsTr("在 Dolphin 中右键预览，','                    unlocks: [spacePreviewFoldersRow',
        '                    description: DesktopOptions.access ? qsTr("选中文件后按 Ctrl+Alt+Space。Wayland 不监听单独的空格键，预览不会改动剪贴板。") : '+hint+'\n')
edit('description: qsTr("仅在识别出的 KDE 和 GTK 文件对话框中启用。请开启桌面辅助功能，并在剪贴板设置授权自动粘贴所需的键盘权限。")',
     'description: DesktopOptions.access ? qsTr("仅在识别出的 KDE 和 GTK 文件对话框中启用。还需在剪贴板设置中授权自动粘贴所用的键盘权限。") : '+hint)
edit('id: dialogBarRow\n','id: dialogBarRow\n                    enabled: DesktopOptions.access\n')
edit('description: qsTr("在“打开”“另存为”旁搜文件夹和文件，选中后直接转过去；GTK 自带的打开窗口只填好路径，回车由你按。需要上面的辅助功能开关和键盘授权。")',
     'description: DesktopOptions.access ? qsTr("在“打开”“另存为”旁搜文件夹和文件，选中后直接转过去；GTK 自带的打开窗口只填好路径，回车由你按。需要上面的辅助功能开关和键盘授权。") : '+hint)
edit('title: qsTr("对话框自动转到文件管理器的文件夹")','enabled: DesktopOptions.access\n                    title: qsTr("对话框自动转到文件管理器的文件夹")')
for key in ('spacePreview','dialogJump','dialogBar','dialogAutoJump'):
    edit('checked: window.editor.'+key+'\n','checked: DesktopOptions.access && window.editor.'+key+'\n')
for key in ('spacePreview','dialogBar'):
    edit('shown: window.editor.'+key+'\n','shown: DesktopOptions.access && window.editor.'+key+'\n')
edit('destination: window.editor.spacePreview ?','destination: !DesktopOptions.access ? qsTr("需先允许读取选中项") : window.editor.spacePreview ?')
edit('spacePreviewKey: window.editor.spacePreview ?', 'spacePreviewKey: DesktopOptions.access && window.editor.spacePreview ?')
edit('只管按空格打开','只影响预览快捷键')
# 每个不可用入口必须有明确的平台原因。新增条目时在配置阶段提醒复核。
import re
reasons = {
    '透明效果': '原版透明材质依赖 DWM，Plasma 的模糊效果由合成器控制。',
    '索引方式': 'Linux 使用普通用户权限扫描目录并通过 inotify 监听变更。',
    '索引服务': 'Linux 不使用 Windows 索引服务。可在上方更改索引位置。',
    '网络与 WSL 文件夹': '请先挂载共享目录，再把挂载路径加入搜索范围。Linux 不枚举 WSL。',
    '默认使用系统右键菜单': 'Dolphin 的原生菜单不能嵌入搜索结果。可在 Dolphin 中打开所在位置。',
    '打开时切换为英文输入': 'Wayland 没有统一的按窗口切换输入法接口。',
    '记住以管理员身份运行': '主程序只以普通用户身份启动应用。',
    '隐藏任务栏上的 Windows 搜索': 'Plasma 面板由用户在编辑模式中管理。',
    '在开始菜单里打字，也用 Win顺 搜索': 'Plasma 应用启动器不向外部应用转发输入。可使用 Meta+S。',
    '给选中的文件加框': 'Wayland 不提供可靠的跨窗口选区位置。',
    '让其他软件把 Win顺 当作 Everything 搜索': '此接口要求 Windows 窗口消息和 Everything IPC。',
    '文件夹快捷菜单': 'Wayland 不允许监听其他窗口里的空白处双击。',
    '记录浏览器无痕窗口里的复制': 'Wayland 无法可靠区分浏览器的普通窗口和无痕窗口。',
}
for title in ('在文件管理器里直接打字搜索','在桌面上直接打字搜索','在文件夹里打字时','在文件列表里直接打字搜索'):
    reasons[title]='Wayland 不转发其他窗口中的按键。请用全局快捷键打开搜索框。'
# 只针对 Windows 软件的几行在 Linux 上没有意义，不显示。
windows_only=('Arke 空格预览','在 Directory Opus 里直接打字搜索','在 OneCommander 里直接打字搜索',
              '在 Arke 里直接打字搜索','在 Directory Opus 里搜索的范围')
reasons['程序自己的选文件窗口']='依赖外部窗口定位或自动联动。请在支持的文件对话框中按 Ctrl+G。'
for match in reversed(list(re.finditer('linuxUnavailable: true',body))):
    title=re.search(r'title: qsTr\("([^"]+)"',body[match.end():])[1]
    if title in windows_only:
        rest=body[match.end():]
        # 有的行原本就写了显示条件，改它；没写的补一条。
        own=re.search(r'\n {20}shown: [^\n]*',rest[:rest.index('\n                }\n')])
        rest=rest[:own.start()]+'\n                    shown: false'+rest[own.end():] if own else '\n                    shown: false'+rest
        body=body[:match.end()]+rest
        continue
    body=body[:match.end()]+'\n                    linuxReason: qsTr("'+reasons[title]+'")'+body[match.end():]
path.write_text(body)
