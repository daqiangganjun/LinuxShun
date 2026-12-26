# 桌面后端贡献指南

**English summary.** LinuxShun is built and tested on KDE Plasma Wayland. Everything that depends on the desktop goes through 13 small interfaces in `src/platform-linux/desktop/`; each has a candidate list, and the first backend that reports itself usable wins (otherwise a `none` stub explains why in the UI). To support GNOME, XFCE or a wlroots compositor, implement one interface at a time, register it in `candidates/`, run the shared contract test and attach the output of `linuxshun --desktop-report`. Everything else in this guide is in Chinese; issues and pull requests in English are welcome.

## 架构

```
上层功能（搜索框、剪贴板、截图、手势、插件）
        │  ws::desktop::get<接口>()          设置页按 support() 灰显
        ▼
接口 desktop/<接口>.h  ──  Select.cpp：读 candidates/<接口>.cpp，取第一个可用的
        │
        ├── kde/      KDE Plasma（已完成）
        ├── common/   各桌面通用（Session、SecretService、DataControl、layer-shell、通知）
        ├── portal/   xdg-desktop-portal
        ├── x11/ wlr/ gnome/   待认领
        └── none/     不支持时的实现，带一句中文原因
```

每项能力是一个静态库 `desktop_<能力名>`，构建片段在 `desktop/deps/<能力名>.cmake`。先读 `desktop/Backend.h`、`desktop/Select.h`，再读 `common/Session.cpp`。

## 三步加一个后端

下面是一个完整的最小后端（文件管理器接口，Thunar）。新建 `desktop/x11/Thunar.cpp`：

```cpp
#include "desktop/FileManager.h"

#include <QStandardPaths>

using namespace Qt::StringLiterals;
namespace ws::desktop {
namespace {
class Thunar final : public FileManager {
    Support m_support;
public:
    Thunar()
    {
        if (QStandardPaths::findExecutable(u"thunar"_s).isEmpty())
            m_support = {State::Unsupported, "no-thunar", u"需要先安装 Thunar 文件管理器。"_s};
        else m_support = {State::Ready, "ok", {}};
    }
    const char* name() const override { return "thunar"; }
    Support support() const override { return m_support; }
    bool syncMenus(const QList<MenuEntry>&) override { return false; } // 做不到就如实返回失败
    bool owns(const WindowInfo& window) const override { return window.app == u"thunar"_s; }
    std::optional<bool> showHidden(std::optional<bool>) override { return {}; }
};
}
std::unique_ptr<FileManager> makeThunar() { return std::make_unique<Thunar>(); }
}
```

1. 写实现：如上。继承接口，实现 `name`、`support`、接口方法，导出 `makeXxx()`。构造函数只探测，单次阻塞不超过 100 毫秒，不弹授权窗口。
2. 登记候选：在 `candidates/FileManager.cpp` 里声明 `makeThunar()`，并在列表里从专用到通用排列：
   `return {{"dolphin", ...}, {"thunar", [] { return makeThunar(); }}};`
3. 接构建：在 `deps/files.cmake` 的 `desktop_capability(files FileManager ...)` 里加上源文件路径，新的链接库也写在这个片段里。新增动态库要在合并请求里说明理由。

使用方只认接口，不需要改上层代码。

## 先看现状：`--desktop-report`

```
linuxshun --desktop-report
```

每项能力一行：选了哪个后端、状态、英文短码、能力位和原因。报告不含文件名、窗口标题和剪贴板内容，可以直接贴进议题认领。调试变量：

- `LINUXSHUN_BACKEND=hotkeys:portal,grab:none` 逐项强制。强制的后端不可用时如实报告，不回退。
- `LINUXSHUN_DESKTOP=none` 全部换成 `none`，用来看别的桌面上的灰显和提示。

## 在自己的桌面上测

1. 按 README 的步骤编译。
2. 直接运行 `--desktop-report`，再试你实现的功能。用独立的 `--profile <目录>`，不要拿日常配置试。
3. 不想影响当前会话时，用隔离嵌套会话：`NESTED_COMPOSITOR=labwc src/platform-linux/nested-session.sh <工作目录> <命令>`。可选 `kwin`（默认）、`labwc`、`sway`、`none`；kwin 以外的合成器需在 PATH 里。
4. 测试会话目录成功后自动删除；要保留时设 `KEEP_TEST_SESSION=1`。

## 契约测试

`tests/desktop/contract_<能力>.cpp` 只依赖接口，所有后端跑同一份。新后端要让它通过；接口不支持的能力位由测试显式跳过并打印。

```
ctest --test-dir build/cc -R 'contract_|desktop_bare'
python3 tools/check_repo.py
```

`contract_<能力>_bare` 检查没有合成器和总线时，100 毫秒内返回 Unsupported 且带原因。`desktop_bare` 在全部换成 `none` 时走通启动、呼出、搜索、预览和设置页。没有替身的能力在 `tests/desktop/Fakes.h` 里补。

## 规则

- 做不到就返回 `Unsupported` 和一句用户能照做的中文原因，不猜、不静默失败，不把“查询失败”说成“已被占用”。
- 先看事实（Wayland 全局对象、D-Bus 服务、装了什么程序），不按 `XDG_CURRENT_DESKTOP` 判断能力。
- 构造时不弹授权窗口；锁屏时停止注入按键和取图；不新增常驻服务。
- 日志用英文，不含窗口标题和剪贴板内容。
- 界面里点名某个桌面或程序的句子，在 `i18n/DesktopTexts.inc` 里给别的桌面一句换法；依赖能力的设置行在 `i18n/platform_texts.py` 的 `GATES` 里登记。
- 每个后端目录写一位维护者。长期无人维护且测试失败的后端从候选表摘掉，代码保留。

## 各桌面能力表

“通用”指 `common/` 里已有的实现，多数桌面直接可用。GNOME 一列由 GNOME 后端任务填写实现状态；XFCE、wlroots 待认领。

| 能力（`kId`） | KDE（已完成） | GNOME（基础版） | XFCE（X11） | wlroots（labwc、sway 等） |
|---|---|---|---|---|
| 全局快捷键 `hotkeys` | KGlobalAccel D-Bus | 门户 GlobalShortcuts（已完成） | XGrabKey | 门户 GlobalShortcuts |
| 修饰键状态 `modifiers` | `org_kde_kwin_keystate` | 需 Shell 扩展 | XInput2 | 无公开协议 |
| 窗口列表 `windows` | plasma-window-management | 需 Shell 扩展 | EWMH | `wlr-foreign-toplevel-management` |
| 指针位置 `pointer` | KWin 脚本 | 需 Shell 扩展 | XQueryPointer | 无公开协议 |
| 浮动窗口 `overlays` | layer-shell | 普通窗口（已有退路） | EWMH 置顶 | layer-shell（通用） |
| 静态取屏 `grab` | ScreenShot2 | 门户 Screenshot（已完成） | XGetImage、XShm | `wlr-screencopy` |
| 录屏取流 `cast` | `zkde_screencast` | 门户 ScreenCast（已完成，录屏未充分测试） | 门户或 XShm | 门户 ScreenCast |
| 剪贴板 `clipboard` | `ext-data-control`（通用） | 截图复制、贴剪贴板借用焦点（已有退路）；剪贴板历史需 Shell 扩展 | XFixes 选区 | `wlr-data-control`（通用） |
| 按键注入 `input` | 门户 RemoteDesktop | 门户 RemoteDesktop | XTest | `virtual-keyboard`、`virtual-pointer` |
| 锁屏与空闲 `session` | 通用（freedesktop、logind） | 通用（已核对） | 通用 | 通用 |
| 密钥保存 `secrets` | Secret Service（通用） | 通用 | 通用 | 通用 |
| 系统动作 `shell` | PlasmaShell | GSettings、GNOME 会话接口（部分完成） | xfconf、xfce4-session | 按合成器提供 |
| 文件管理器 `files` | Dolphin | Nautilus（已完成） | Thunar | 按装了哪个 |

表里 KDE 以外的接口名来自协议和项目文档，没有逐项实测；实现前先用 `--desktop-report` 和 `wayland-info` 核对。
