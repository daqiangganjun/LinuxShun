<p align="center"><img src="src/platform-linux/brand/icons/256.png" width="128" height="128" alt="LinuxShun"></p>

# LinuxShun

双击 `Ctrl`，在一个框里找文件、文件里的字、应用、系统设置和剪贴板历史。

LinuxShun fork 自 [WinShun](https://github.com/LingCore/WinShun)（作者 LingCore，MIT 许可证），感谢原作者。这是非官方的 Linux 移植，由 daqiangganjun 独立维护，与原作者无关。目标是在 Linux 上保留原版的界面、设置和操作，只替换系统接口，并持续合并上游更新。

<a id="english"></a>

**English** · LinuxShun is an unofficial Linux fork of [WinShun](https://github.com/LingCore/WinShun) by LingCore (MIT License), maintained by daqiangganjun. Thanks to the original author. Press Ctrl twice to search files, text inside files, apps, settings and clipboard history. AppImages and executables found there run directly (asking first when they are not yet executable). The target is Ubuntu / Kubuntu 26.04 with KDE Plasma on Wayland; GNOME on Wayland has basic support (bind a system shortcut to `linuxshun --toggle`; double-tap Ctrl and clipboard history are unavailable there). Mouse gestures ask for administrator permission once per login, or only once if you turn on "Remember authorization" (off by default; other programs running as you can then read that mouse too). No release has been published yet.

项目主页与问题反馈：<https://github.com/daqiangganjun/LinuxShun>。LinuxShun 不接收捐赠。

## 支持的系统

| 项目 | 要求 |
|---|---|
| 发行版 | Ubuntu / Kubuntu 26.04，amd64 |
| 桌面 | KDE Plasma 6.6，Wayland 会话 |
| Qt | 6.10（随系统） |

GNOME 50（Wayland）是基础支持：搜索、打开应用和文件、设置、截图与标注、录屏、深浅色、Nautilus 右键“脚本”菜单可用。呼出用系统快捷键（首次启动会引导确认，或在系统键盘设置里新建，命令 `linuxshun --toggle`）；双击 Ctrl、后台剪贴板历史、窗口列表与置顶、鼠标手势做不到，界面里灰显。原版 GNOME 没有托盘扩展时，从应用图标的右键菜单进设置。

其他桌面和 X11 会话没有支持。系统能力都走接口，欢迎为 Xfce 等补充实现，做法见[桌面后端贡献指南](docs/desktop-backends.md)。目前是初版，自动测试和虚拟机验证已通过，真机使用时间还不长，已知问题见[复刻进度](复刻进度.md)。

<a id="下载安装"></a>

## 安装和卸载

从 [Releases](https://github.com/daqiangganjun/LinuxShun/releases) 下载 `linuxshun_<版本>_amd64.deb`，在下载目录里执行：

```bash
sudo apt install ./linuxshun_<版本>_amd64.deb
```

以后可以在 **设置 › 常规** 里检查并一键更新，安装前会核对发布签名。也可以自己制包，见[编译](#编译)。

装好后在应用启动器里打开 LinuxShun，它常驻托盘。连按两下 `Ctrl` 打开搜索框，也可以在设置里改用别的快捷键。

卸载：

```bash
sudo apt remove linuxshun
```

卸载会先让程序正常退出；个人设置、索引和历史保留在用户目录里。

## 主要功能

- **搜文件**：按名字、拼音、首字母查本机磁盘、U 盘和网络共享（SMB、WebDAV）。
- **搜文件里的字**：Office、PDF、电子书、文本和代码，结果显示命中的那一行。
- **应用和系统设置**：应用启动器里的应用和 KDE 系统设置页。
- **剪贴板历史**：文字、图片和文件，可用 `Meta+V` 打开，并粘贴回原窗口。
- **截图**：标注、贴图、长截图、录屏、文字识别和翻译。
- **运行程序文件**：搜到的 AppImage 和可执行程序直接打开，缺运行权限时先问一句。
- **插件**：计算换算、系统开关、结束进程、鼠标手势、局域网传输等。
- **命令行和 AI 助手**：`ws` 命令和 MCP 服务。
- 四套界面风格，浅色和深色；设置备份和同步。

上游版本的更新记录：[0.99.13](docs/release-notes/v0.99.13.md)、[0.99.14](docs/release-notes/v0.99.14.md)、[0.99.15](docs/release-notes/v0.99.15.md)、[0.99.16](docs/release-notes/v0.99.16.md)。

功能的详细用法沿用上游的[使用说明](docs/使用说明.md)和[功能清单（英文）](docs/features.en.md)，截图见[上游截图](docs/截图.md)。这些文档描述的是 Windows 版，和 Linux 版的差别以下表为准。

## 和原版的差别

| 原版做法 | LinuxShun |
|---|---|
| 读 NTFS 主文件表建索引，可装索引服务 | 按普通用户权限扫描目录，用 inotify 跟踪改动 |
| 资源管理器、任务栏、打开/另存为对话框旁的搜索框 | Dolphin 右键菜单和 `Ctrl+Alt+空格`，Plasma 面板部件，KDE 和门户对话框旁的搜索框与 `Ctrl+G`；GTK 自带的打开窗口只填好路径 |
| 到处直接打字搜索、缩写即打即换 | Wayland 不转发别的窗口的按键；用快捷键呼出，缩写改为选择后粘贴 |
| 区分左右 `Ctrl` | 不能区分 |
| 窗口透明材质、保存 HDR 截图 | 没有 |
| NTFS 直读、Windows 服务、WSL、Everything 兼容 | 不移植 |

做不到的设置项在界面里灰显并写明原因。

## 插件

安装包内置 6 个插件：快速跳转、结束进程、小工具、截图与录屏、翻译、鼠标手势。其余 18 个在 **设置 › 插件 › 插件库** 里按需安装，来自 [LinuxShun-plugins](https://github.com/daqiangganjun/LinuxShun-plugins)，列表带签名，安装前逐文件核对。

别人写的插件在沙箱里运行。每次打开插件开关都列出它请求的接口让你确认，非官方插件另外标明。只能在 Windows 上运行的第三方插件装不了。

## 权限

Wayland 不让程序直接模拟按键、鼠标或读别的窗口，需要时由系统弹窗授权：

| 用途 | 授权 | 不授权时 |
|---|---|---|
| 剪贴板粘贴回原窗口、手势里的按键动作 | KDE 的授权窗口标题是“远程控制”，只在本机模拟按键，不会让别人连进来 | 只复制到剪贴板，自己按 `Ctrl+V`；按键类手势不执行 |
| 手势里的单击和滚轮 | 同上，单独授权鼠标 | 鼠标类动作不执行 |
| 鼠标手势读取你选的鼠标 | 每次登录授权一次；手势设置里打开“记住授权”后只需授权一次（默认关；本机以你身份运行的其他程序也因此能读取这只鼠标） | 手势不工作 |
| 读取选中项和文件对话框 | 在设置里打开后启用 KDE 辅助功能 | 不能用快捷键预览选中项和 `Ctrl+G` |
| 保存插件和备份密码 | 系统密码保管服务（KDE 钱包等） | 密码不保存 |

程序以普通用户身份运行，不上传文件或剪贴板内容。更新检查和插件库只访问 GitHub。

## 编译

```bash
bash src/platform-linux/build.sh                    # 编译并跑测试，产物在 build/native-port
bash src/platform-linux/packaging/build-deb.sh      # 制作 deb，输出到 dist/
```

构建脚本把工具链和开发包下载解包到 `build/deps`，不改动系统。制包、签名和发布见[打包说明](src/platform-linux/packaging/README.Debian)。开发约定见 [AGENTS.md](AGENTS.md)。

## 致谢与许可证

感谢 LingCore 和 [WinShun](https://github.com/LingCore/WinShun) 的贡献者。本项目沿用 [MIT 许可证](LICENSE)，版权归 LingCore 和 daqiangganjun 各自所有。第三方组件的许可随安装包提供。
