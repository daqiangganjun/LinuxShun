<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="src/platform-linux/brand/icons-dark/256.png">
    <img src="src/platform-linux/brand/icons/256.png" width="128" height="128" alt="LinuxShun">
  </picture>
</p>

<h1 align="center">LinuxShun</h1>

<p align="center">
  <b>双击 Ctrl，在一个框里找文件、应用、设置和剪贴板历史</b><br>
  Press Ctrl twice to find files, apps, settings and clipboard history
</p>

<p align="center"><a href="#中文">中文</a> · <a href="#english">English</a></p>

<p align="center">
  <img src="docs/images/linux/hero.png" width="760" alt="LinuxShun 搜索框的浅色和深色外观 / the LinuxShun search box, light and dark">
</p>

---

<a id="中文"></a>

## 中文

LinuxShun 是 [WinShun](https://github.com/LingCore/WinShun)（作者 LingCore，MIT 许可证）的非官方 Linux 移植，由 daqiangganjun 独立维护，与原作者无关。感谢原作者。目标是保留原版的界面和操作，只替换系统接口，并持续合并上游更新。

连按两下 `Ctrl` 弹出搜索框，边打字边出结果，按 `Enter` 打开。

界面是什么样子，见 [Linux 版截图](docs/linux/截图.md)。

### 支持的系统

| 项目 | 说明 |
|---|---|
| 发行版 | Ubuntu / Kubuntu 26.04，amd64，Qt 随系统（6.10） |
| KDE Plasma 6.6（Wayland） | 完整支持 |
| GNOME 50（Wayland） | 基础支持：搜索、打开应用和文件、设置、截图与标注、录屏、深浅色、文件管理器右键“脚本”菜单 |

GNOME 上做不到、界面里灰显的：双击 Ctrl 呼出、后台剪贴板历史、窗口列表与置顶、鼠标手势。呼出改用系统快捷键，命令填 `linuxshun --toggle`。没有托盘扩展时，从应用图标的右键菜单进设置。

其他桌面和 X11 会话没有支持。欢迎为它们补充实现，见[桌面后端贡献指南](docs/desktop-backends.md)。

<a id="下载安装"></a>

### 下载安装和卸载

从 [Releases](https://github.com/daqiangganjun/LinuxShun/releases) 下载 `linuxshun_<版本>_amd64.deb`，在下载目录里执行：

```bash
sudo apt install ./linuxshun_<版本>_amd64.deb
```

装好后在应用启动器里打开 LinuxShun，它常驻托盘，以后登录时自动启动。

卸载：

```bash
sudo apt remove linuxshun
```

个人设置、索引和历史保留在 `~/.config/linuxshun` 和 `~/.local/share/linuxshun`。

### 更新

**设置 › 常规 › 更新** 里点“检查更新”，有新版本时可以直接安装，安装前核对发布签名。更新检查只访问 GitHub。

### 三步上手

1. 安装后打开 LinuxShun，首次引导里选好呼出按键、要不要开内容索引、剪贴板历史和截图。
2. 连按两下 `Ctrl`，打字（支持拼音和首字母），按 `Enter` 打开。
3. 在搜索框里打 `帮助`，看看还能做什么。

各功能的详细用法见 [Linux 版使用说明](docs/linux/使用说明.md)。

### 能做什么

| 功能 | 说明 |
|---|---|
| 搜文件 | 按名字、拼音、首字母找本机磁盘、U 盘和网络共享（SMB、WebDAV） |
| 搜文件里的字 | Office、PDF、电子书、文本和代码，结果显示命中的那一行 |
| 应用和系统设置 | 应用启动器里的应用和系统设置页 |
| 打开程序文件 | 搜到的 AppImage 和可执行程序直接运行，缺运行权限时先问一句 |
| 剪贴板历史 | 文字、图片和文件，可用 `Meta+V` 打开并粘贴回原窗口 |
| 截图 | 标注、贴图、长截图、录屏、识别文字和翻译 |
| 打开/另存为对话框 | 旁边的搜索条和 `Ctrl+G`，直接转到要去的文件夹 |
| 插件 | 计算换算、翻译、鼠标手势、局域网传输等 |
| 命令行和 AI 助手 | `ws` 命令和 MCP 服务 |
| 外观和备份 | 四套界面风格，浅色和深色；设置备份和同步 |

### 插件

安装包内置 6 个，在 **设置 › 插件** 里开关；截图、翻译、鼠标手势默认开启。

| 内置插件 | 做什么 |
|---|---|
| 快捷跳转 | `code` 用 VS Code 打开、`dl` 下载文件夹、`go` 常用位置等 |
| 结束进程 | `kill` 加进程名或 PID，结束自己的进程 |
| 小工具 | 计算器、单位换算、颜色、时间戳、UUID、Base64、哈希 |
| 截图与录屏 | 截图、标注、贴图、长截图、拼图、识别文字、录屏、白板 |
| 翻译 | `tr` 翻译、`dict` 查词典、`aidict` AI 释义 |
| 鼠标手势 | 按住鼠标键画手势，执行动作（仅 KDE） |

另外 18 个在 **设置 › 插件 › 插件库** 里按需安装，来自 [LinuxShun-plugins](https://github.com/daqiangganjun/LinuxShun-plugins)，列表带签名，安装前逐个核对文件。

| 插件库 | 做什么 |
|---|---|
| 网页搜索 | 用关键词打开网站或搜索网页 |
| 浏览器书签 | `bm` 搜 Chrome、Chromium、Brave、Edge、Firefox 书签 |
| 压缩包搜索 | 按文件名找压缩包里的文件 |
| 开发工具 | JSON 格式化、压缩、树形查看 |
| 缩写展开 | 在搜索框里选短语，粘贴或复制 |
| 休息提醒 | 定时提醒起来活动 |
| 系统开关 | 主题、音量、蓝牙和无线网络、保持唤醒、关机重启 |
| 局域网传输 | 兼容 LocalSend，手机电脑互传 |
| 按意思找 | `?` 加一句话，按内容大意找文档 |
| 图片文字搜索 | 离线搜图片和扫描件里的字 |
| 云备份 | 设置备份传到 WebDAV 或 GitHub 私有仓库 |
| 剪贴板同步 | 在自己的几台电脑间端到端加密同步剪贴板 |
| 模型预览 | 查看 FBX、OBJ 模型 |
| 麦克风反馈 | 说话时显示本机麦克风波形 |
| 本地模型 | 离线的 AI 模型，可用于翻译和按意思找 |
| 窗口置顶 | 让当前窗口保持在最前（仅 KDE） |
| Dolphin 标签页 | 新开的文件夹并进已有窗口（仅 KDE） |
| 窗内定位 | 按名称找当前窗口里的按钮等控件（仅 KDE） |

插件各自有适用范围，当前桌面用不了的会写明原因。别人写的插件标“非官方”，在沙箱里运行。只能在 Windows 上运行的第三方插件装不了。

### 常用按键

| 按键 | 作用 |
|---|---|
| 连按两下 `Ctrl` | 打开或收起搜索框（GNOME 用系统快捷键） |
| `Meta+V` | 剪贴板历史（需在设置里打开） |
| `Enter` | 打开选中的结果 |
| `→` 或 `Ctrl+O` | 打开操作菜单 |
| `Alt+P` | 预览选中的文件 |
| `Ctrl+C` / `Ctrl+Shift+C` | 复制文件 / 复制路径 |
| `Ctrl+E` | 展开为搜索面板 |
| `Ctrl+Alt+Space` | 在文件管理器里预览选中的文件（需先授权读取选中项） |
| `Ctrl+G` | 在打开/另存为对话框里跳到文件夹（同上） |
| `Ctrl+Alt+Shift+F12` | 紧急停用鼠标手势 |
| `Esc` | 关闭 |

全部按键见 **设置 › 快捷键 › 按键一览**。

### 权限与授权

Wayland 不让程序直接模拟键鼠或读别的窗口，需要时由系统弹窗授权：

| 用途 | 怎么授权 | 不授权时 |
|---|---|---|
| 模拟键鼠：粘贴回原窗口、手势里的按键和点击、长截图自动滚动、插件 | 统一授权一次，系统的授权窗口可能叫“远程控制”，只在本机模拟输入，别人连不进来 | 只复制到剪贴板，手动按 `Ctrl+V`；相应动作不执行 |
| 鼠标手势读取你选的鼠标 | 管理员密码，默认每次登录一次；打开“记住授权”后只需一次（默认关；本机以你身份运行的其他程序也因此能读取这只鼠标） | 手势不工作 |
| 读取选中项和文件对话框 | 在设置里打开开关，会启用桌面辅助功能 | 不能用快捷键预览选中项，不能用 `Ctrl+G` |
| 保存插件和备份密码 | 系统密码保管服务 | 密码不保存 |

模拟键鼠的授权状态在 **设置 › 运行状况 › 软件适配状况** 里查看和结束，每个插件还能单独关掉。

每次打开插件开关，都会列出它请求的接口（读文件、联网、模拟按键等），确认后才打开。

程序以普通用户身份运行，本体不上传文件或剪贴板内容。联网的功能有：更新检查和插件库（GitHub），以及你自己打开的翻译、同步、云备份等插件。

### 和原版的差别

| 原版做法 | LinuxShun |
|---|---|
| 读 NTFS 主文件表建索引，可装索引服务 | 按普通用户权限扫描目录（默认主目录），跟踪改动 |
| 资源管理器、任务栏、打开/另存为对话框旁的搜索框 | 文件管理器右键菜单和快捷键、桌面面板部件、对话框旁的搜索条；部分对话框只填好路径，回车由你按 |
| 在任何地方直接打字搜索、缩写即打即换 | Wayland 不转发别的窗口的按键；用快捷键呼出，缩写改为选择后粘贴 |
| 区分左右 `Ctrl` | 不能区分 |
| 窗口透明材质、保存 HDR 截图 | 没有 |
| Windows 服务、WSL、Everything 兼容 | 不移植 |

做不到的设置项在界面里灰显并写明原因。

上游版本的更新记录：[0.99.13](docs/release-notes/v0.99.13.md)、[0.99.14](docs/release-notes/v0.99.14.md)、[0.99.15](docs/release-notes/v0.99.15.md)、[0.99.16](docs/release-notes/v0.99.16.md)。上游的[使用说明](docs/使用说明.md)、[功能清单（英文）](docs/features.en.md)和[截图](docs/截图.md)描述的是 Windows 版，Linux 版以本页和 [Linux 版使用说明](docs/linux/使用说明.md)为准。

### 常见问题

**双击 Ctrl 没反应。** GNOME 上做不到，请在系统的键盘设置里新建快捷键，命令填 `linuxshun --toggle`。KDE 上检查 **设置 › 快捷键** 里“双击修饰键呼出”是否开着。

**AppImage 打不开。** 按提示操作；常见原因是系统缺 FUSE 2，装上 `libfuse2t64`（有的系统叫 `libfuse2`）即可。

**复制后没有自动粘贴。** 多半是没有授权模拟键鼠，到 **设置 › 运行状况 › 软件适配状况** 点“授权”。

**某个功能用不了。** 同一页的“系统连接状态”逐项列出原因。

**有些文件搜不到。** 默认只索引主目录，在 **设置 › 搜索范围** 里添加文件夹或磁盘。

**截图没有快捷键。** 默认不设。可以从托盘菜单开始，在搜索框打 `截图`，在应用启动器里打开“LinuxShun 截图”，或在截图设置里录一个快捷键。

### 反馈

到[问题页](https://github.com/daqiangganjun/LinuxShun/issues)反馈。可以附上 **设置 › 常规** 里“导出诊断日志”生成的压缩包（里面可能含文件路径），或软件适配状况里“复制信息”的内容。已知问题和进展见[复刻进度](复刻进度.md)。LinuxShun 不接收捐赠。

<a id="编译"></a>

### 从源码编译

```bash
bash src/platform-linux/build.sh                    # 编译并跑测试，产物在 build/native-port
bash src/platform-linux/packaging/build-deb.sh      # 制作 deb，输出到 dist/
```

构建脚本把工具链和开发包下载解包到 `build/deps`，不改动系统。制包、签名和发布见[打包说明](src/platform-linux/packaging/README.Debian)，开发约定见 [AGENTS.md](AGENTS.md)。

### 许可证与致谢

感谢 LingCore 和 [WinShun](https://github.com/LingCore/WinShun) 的贡献者。本项目沿用 [MIT 许可证](LICENSE)，版权归 LingCore 和 daqiangganjun 各自所有。第三方组件的许可随安装包提供。

---

<a id="english"></a>

## English

LinuxShun is an unofficial Linux port of [WinShun](https://github.com/LingCore/WinShun) by LingCore (MIT License), maintained independently by daqiangganjun and not affiliated with the original author. Thanks to the original author. The aim is to keep the original interface and behaviour, replace only the system layer, and keep merging upstream changes.

Press `Ctrl` twice to open the search box, see results as you type, and press `Enter` to open.

To see what it looks like, browse the [screenshots](docs/linux/截图.md).

### Supported systems

| Item | Notes |
|---|---|
| Distribution | Ubuntu / Kubuntu 26.04, amd64, with the system Qt (6.10) |
| KDE Plasma 6.6 (Wayland) | Fully supported |
| GNOME 50 (Wayland) | Basic support: search, opening apps and files, settings, screenshots and annotation, screen recording, light and dark, a Scripts context menu in the file manager |

Not possible on GNOME and greyed out there: double-tap Ctrl, background clipboard history, the window list and always-on-top, mouse gestures. Open the search box with a system shortcut running `linuxshun --toggle`. Without a tray extension, reach Settings from the app icon's context menu.

Other desktops and X11 sessions are not supported. Contributions are welcome, see the [desktop backend guide](docs/desktop-backends.md) (mostly in Chinese, with an English summary).

### Install and uninstall

Download `linuxshun_<version>_amd64.deb` from [Releases](https://github.com/daqiangganjun/LinuxShun/releases) and run this in the download folder:

```bash
sudo apt install ./linuxshun_<version>_amd64.deb
```

Then open LinuxShun from the application launcher. It stays in the tray and starts when you log in.

To uninstall:

```bash
sudo apt remove linuxshun
```

Your settings, index and history remain in `~/.config/linuxshun` and `~/.local/share/linuxshun`.

### Updates

Choose “Check for updates” under **Settings › General › Update**. A new version can be installed from there, and its release signature is verified first. Update checks only contact GitHub.

### Three steps

1. Open LinuxShun after installing. The first-run guide lets you choose the key that opens it, and whether to turn on content indexing, clipboard history and screenshots.
2. Press `Ctrl` twice, type (Chinese names also match by pinyin and initials), press `Enter`.
3. Type `help` in the search box to see what else it can do.

### What it does

| Feature | Details |
|---|---|
| File search | By name, pinyin or initials, on local disks, USB drives and network shares (SMB, WebDAV) |
| Text inside files | Office, PDF, e-books, text and code, showing the matching line |
| Apps and system settings | Applications from the launcher and system settings pages |
| Program files | AppImages and executables found in search run directly, asking first if they are not executable yet |
| Clipboard history | Text, pictures and files; open with `Meta+V` and paste back into the previous window |
| Screenshots | Annotation, pinning, long screenshots, screen recording, text recognition and translation |
| Open and Save dialogs | A search bar beside them and `Ctrl+G` to jump to a folder |
| Plugins | Calculator and units, translation, mouse gestures, LAN transfer and more |
| Command line and AI | The `ws` command and an MCP server |
| Appearance and backup | Four interface styles, light and dark; settings backup and sync |

### Plugins

Six come with the package and are switched under **Settings › Plugins**. Screenshot, Translate and Mouse gestures are on by default.

| Bundled plugin | What it does |
|---|---|
| Go to | `code` opens in VS Code, `dl` Downloads, `go` common places, and so on |
| Kill process | `kill` plus a name or PID ends your own processes |
| Tools | Calculator, units, colours, timestamps, UUIDs, Base64, hashes |
| Screenshot and recording | Screenshots, annotation, pins, long screenshots, collages, text recognition, recording, whiteboard |
| Translate | `tr` translates, `dict` looks up words, `aidict` explains with AI. Online services need your own key in the plugin settings; the Local models plugin works offline |
| Mouse gestures | Hold a mouse button and draw to run an action (KDE only) |

Eighteen more are installed on demand from **Settings › Plugins › Library**, served from [LinuxShun-plugins](https://github.com/daqiangganjun/LinuxShun-plugins) with a signed list; every file is checked before installation.

| Library plugin | What it does |
|---|---|
| Web search | Open sites or search the web by keyword |
| Browser bookmarks | `bm` searches Chrome, Chromium, Brave, Edge and Firefox bookmarks |
| Archive search | Find files by name inside archives |
| Developer tools | Format, minify and browse JSON |
| Text expander | Pick a phrase in the search box to paste or copy it |
| Break reminder | Reminds you to take breaks |
| System switches | Theme, volume, Bluetooth and Wi-Fi, keep awake, shut down and restart |
| LAN transfer | Works with LocalSend |
| Search by meaning | `?` plus a sentence finds documents by what they are about |
| Image text search | Offline search of text in pictures and scans |
| Cloud Backup | Settings backups on WebDAV or a private GitHub repository |
| Clipboard sync | End-to-end encrypted clipboard sync between your computers |
| Model preview | View FBX and OBJ models |
| Microphone feedback | A live waveform of your local microphone while you speak |
| Local models | Offline AI models for translation and search by meaning |
| Always on top | Keep a window in front (KDE only) |
| Dolphin tabs | Open new folders as tabs of an existing window (KDE only) |
| Find in window | Find buttons and other controls of the current window by name (KDE only) |

Each plugin states where it works; one that cannot run on your desktop says why. Third-party plugins are marked “Unofficial” and run in a sandbox. Windows-only third-party plugins cannot be installed.

### Keys

| Key | Action |
|---|---|
| `Ctrl` twice | Open or close the search box (GNOME: your system shortcut) |
| `Meta+V` | Clipboard history (turn it on in Settings) |
| `Enter` | Open the selected result |
| `→` or `Ctrl+O` | Actions menu |
| `Alt+P` | Preview the selected file |
| `Ctrl+C` / `Ctrl+Shift+C` | Copy the file / its path |
| `Ctrl+E` | Expand into the search panel |
| `Ctrl+Alt+Space` | Preview the file selected in the file manager (needs access to selections) |
| `Ctrl+G` | Jump to a folder in an Open or Save dialog (same requirement) |
| `Ctrl+Alt+Shift+F12` | Emergency stop for mouse gestures |
| `Esc` | Close |

All keys are listed under **Settings › Shortcut**, on the “Keys at a glance” tab.

### Permissions

Wayland does not let programs simulate input or read other windows directly, so the system asks when needed:

| Purpose | How it is granted | Without it |
|---|---|---|
| Simulated keyboard and mouse: pasting back, gesture keys and clicks, long-screenshot auto scroll, plugins | One shared permission. The system dialog may be titled “Remote control”; it only simulates input on this computer and does not let anyone connect | Text is only copied, press `Ctrl+V` yourself; the action does not run |
| Gestures reading the mouse you chose | Administrator password, once per login by default; only once if you turn on “Remember authorization” (off by default; other programs running as you can then read that mouse too) | Gestures do not work |
| Reading selections and file dialogs | A switch in Settings, which enables desktop accessibility | No preview shortcut and no `Ctrl+G` |
| Saving plugin and backup passwords | The system password service | Passwords are not saved |

See or end the input permission under **Settings › Health › System support**, where each plugin can also be turned off individually.

Every time you turn a plugin on, LinuxShun lists what it asks for (reading files, network, simulating keys and so on) and waits for your confirmation.

LinuxShun runs as a normal user, and the app itself does not upload files or clipboard contents. Network access comes from update checks and the plugin library (GitHub), and from plugins you turn on such as translation, sync or cloud backup.

### Differences from the original

| WinShun | LinuxShun |
|---|---|
| Indexes from the NTFS file table, optionally with a service | Scans folders with normal user rights (your home folder by default) and tracks changes |
| Search boxes in Explorer, the taskbar and beside file dialogs | File manager context menus and shortcuts, a panel widget, a bar beside dialogs; some dialogs only get the path filled in and you press Enter |
| Type anywhere to search; abbreviations expand as you type | Wayland does not forward other windows' keys; use a shortcut, and pick abbreviations to paste |
| Left and right `Ctrl` told apart | Not possible |
| Translucent window materials, HDR screenshots | Not available |
| Windows service, WSL, Everything compatibility | Not ported |

Settings that cannot work are greyed out with the reason.

The upstream [feature list](docs/features.en.md) and [screenshots](docs/截图.md) describe the Windows version. There is also a more detailed [guide for Linux, in Chinese](docs/linux/使用说明.md).

### FAQ

**Double Ctrl does nothing.** It is not possible on GNOME: create a system shortcut running `linuxshun --toggle`. On KDE, check the double-tap option under **Settings › Shortcut**.

**An AppImage does not start.** Follow the message. A common cause is missing FUSE 2: install `libfuse2t64` (`libfuse2` on some systems).

**Copying from history does not paste.** The input permission is probably missing: grant it under **Settings › Health › System support**.

**A feature is unavailable.** The same tab lists every connection to the system with the reason.

**Some files are not found.** Only your home folder is indexed by default; add folders or disks under **Settings › Search scope**.

**Screenshots have no shortcut.** None is set by default. Use the tray menu, type `screenshot` in the search box, open “LinuxShun Screenshot” from the launcher, or record a shortcut in the screenshot settings.

### Feedback

Please use the [issue tracker](https://github.com/daqiangganjun/LinuxShun/issues). You can attach the archive made by “Export diagnostic logs” under **Settings › General** (it may contain file paths), or the text from the copy button under **Settings › Health › System support**. Known issues and progress are in [复刻进度.md](复刻进度.md) (in Chinese). LinuxShun accepts no donations.

### Build from source

```bash
bash src/platform-linux/build.sh                    # build and test, output in build/native-port
bash src/platform-linux/packaging/build-deb.sh      # make the deb in dist/
```

The scripts unpack the toolchain and development packages into `build/deps` and do not change your system. Packaging and signing: [packaging notes](src/platform-linux/packaging/README.Debian).

### License and thanks

Thanks to LingCore and the [WinShun](https://github.com/LingCore/WinShun) contributors. Released under the [MIT License](LICENSE), copyright LingCore and daqiangganjun. Third-party licenses ship with the package.
