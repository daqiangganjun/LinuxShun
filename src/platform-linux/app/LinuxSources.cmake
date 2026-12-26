# 只修改 Linux 构建副本，原文变化时停止配置。
function(adapt before after)
    string(FIND "${body}" "${before}" position)
    if(position LESS 0)
        message(FATAL_ERROR "Review Linux adaptation in ${source}: ${before}")
    endif()
    string(REPLACE "${before}" "${after}" result "${body}")
    set(body "${result}" PARENT_SCOPE)
endfunction()

macro(copy_source file)
    set(source "${app}/${file}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(READ "${source}" body)
endmacro()

include("${port}/brand/Qml.cmake")
macro(save_qml)
    brand_qml()
    get_filename_component(name "${source}" NAME)
    set(output "${CMAKE_CURRENT_BINARY_DIR}/linux/${name}")
    file(CONFIGURE OUTPUT "${output}" CONTENT "${body}" @ONLY)
    list(REMOVE_ITEM qml_files "${source}")
    list(APPEND qml_files "${output}")
endmacro()

copy_source(SettingsEditor.cpp)
adapt([=[tr("选择程序"), {{tr("程序"), u"*.exe"_s}}]=] [=[tr("选择程序"), {{tr("程序"), u"*"_s}}]=])
adapt([=[    if (!path.endsWith(u".exe", Qt::CaseInsensitive)) {
        m_fileActionError = tr("请选择 .exe 程序");]=] [=[    const QFileInfo programInfo(path);
    if (!programInfo.isFile() || !programInfo.isExecutable()) {
        m_fileActionError = tr("请选择有执行权限的程序文件");]=])
adapt("path.compare(program.path, Qt::CaseInsensitive) == 0" "path == program.path")
adapt([=[    const QString root = givenRoot.trimmed().toUpper();
    if (allDrives() || root.size() != 2 || root[0] < u'A' || root[0] > u'Z' || root[1] != u':')]=]
    [=[    const QString root = QDir::cleanPath(givenRoot);
    if (allDrives() || !root.startsWith(u'/') || root != givenRoot)]=])
adapt([=[    return path.size() >= folder.size() && win32::equalsIgnoreCase(path.substr(0, folder.size()), folder)
        && (path.size() == folder.size() || path[folder.size()] == L'\\');]=]
    [=[    return path == folder || (path.starts_with(folder) && !folder.empty()
        && (folder.back() == L'/' || path[folder.size()] == L'/'));]=])
adapt([=[return QString::fromStdWString(win32::expandEnvironment(QDir::toNativeSeparators(path.trimmed()).toStdWString()));]=]
    [=[return Settings::cleanFolderPath(path);]=])
adapt([=[m_settings.selectedDrives && !m_settings.selectedDrives->contains(QString::fromStdWString(key.substr(0, 2)))]=]
    [=[!rootProblem(m_settings, expanded).isEmpty()]=])
adapt([=[status = tr("所在的磁盘未勾选，不会索引");]=] [=[status = rootProblem(m_settings, expanded);]=])
adapt([=[#include "SettingsEditor.h"]=] [=[#include "SettingsEditor.h"
#include "IndexDesktop.h"
#include "MountPaths.h"
#include "Unsupported.h"
#include "desktop/Select.h"
#include "desktop/Hotkeys.h"]=])
adapt("    const auto isAbsolutePath = [](const QString& p) {" "    const auto isAbsolutePath = [](const QString& p) {\n        if (p.startsWith(u'/')) return true;")
adapt("bool hasEnvVar(QStringView text) { return Settings::hasEnvVar(text); }" "bool hasEnvVar(QStringView text) { return !text.startsWith(u'/') && Settings::hasEnvVar(text); }")
adapt(".compare(folder, Qt::CaseInsensitive)" ".compare(folder, Qt::CaseSensitive)")
adapt("win32::equalsIgnoreCase(" "linuxMounts::same(")
adapt("hasDirectoryLink(" "linuxMounts::linked(")
adapt("k.path.compare(expanded, Qt::CaseInsensitive)" "k.path.compare(expanded, Qt::CaseSensitive)")
adapt([=[    if (recording)
        m_capture = captureForWindow(m_window, [editor = QPointer(this)] { return editor && editor->m_recordingHotkey; });]=] "")
adapt([=[    if (askSystem && m_hotkeyProbe) {
        if (const auto vk = ClipboardKeys::toVirtualKey(key); vk && !m_hotkeyProbe(vk->modifiers, vk->vk))]=]
    [=[    if (askSystem && property("globalHotkeysAvailable").toBool()) {
        if (desktop::get<desktop::Hotkeys>().probe(QKeySequence(key)) == desktop::Hotkeys::Bound::Taken)]=])
adapt([=[list.insert(list.size() - 1, QVariantMap]=] [=[list.append(QVariantMap]=])
adapt("%1（没找到，现在开命令提示符）" "%1（未安装，请重新选择）")
adapt("const QString app = Settings::programFileName(name);" "const QString app = QFileInfo(name.trimmed()).fileName();")
adapt("value.compare(QDir::fromNativeSeparators(Settings::dataDir()), Qt::CaseInsensitive)" "value.compare(QDir(Settings::dataDir()).filePath(u\"index\"_s), Qt::CaseSensitive)")
adapt("folder.compare(QDir::fromNativeSeparators(other), Qt::CaseInsensitive)" "folder.compare(QDir::fromNativeSeparators(other), Qt::CaseSensitive)")
adapt("m_settings.usageReport = on;" "m_settings.usageReport = false;")
adapt("if (m_settings.usageReport == on)" "if (!m_settings.usageReport)")
# 网络共享：SMB 用 libsmbclient，WebDAV 直接访问，登录信息存进密钥环。
adapt([=[#include "SettingsEditor.h"
#include "IndexDesktop.h"]=] [=[#include "SettingsEditor.h"
#include "Login.h"
#include "RemoteFs.h"
#include "IndexDesktop.h"]=])
adapt([=[    // WebDAV goes through Windows' WebClient service: with it disabled, no address opens.
]=] [=[    if (share::smbPath(s.path) && !net::available(net::Kind::Smb))
        return SettingsEditor::missingSmbText();
    if (s.problem == P::NeedsSignIn && net::loginLocked(unc::host(s.path)))
        return SettingsEditor::tr("密钥环已锁定，点“登录”解锁后继续");
    if (s.problem == P::Signing && webdav::isWebDavPath(s.path))
        return SettingsEditor::tr("%1 的证书不受信任：请换用有效的证书，或把它的证书装进系统的信任列表").arg(host);
    // WebDAV goes through Windows' WebClient service: with it disabled, no address opens.
]=])
adapt([=[需要登录：Windows 还没有 %1 的用户名和密码]=] [=[需要登录：还没有 %1 的用户名和密码，或者不正确]=])
adapt([=[%1 不支持 Windows 要求的 SMB 签名，多见于老 NAS：请升级它的固件，或请管理员调整签名设置]=] [=[%1 不支持要求的 SMB 签名，多见于老 NAS：请升级它的固件，或请管理员调整签名设置]=])
adapt([=[%1 只支持老旧的 SMB1，Windows 不再用它连接：请在 %1 上启用 SMB 2 或 SMB 3]=] [=[%1 只支持老旧的 SMB1，系统默认不用它连接：请在 %1 上启用 SMB 2 或 SMB 3]=])
adapt([=[可能需要登录：%1 不让 Windows 读取，点“登录”输入用户名和密码试试]=] [=[可能需要登录：%1 拒绝读取，点“登录”输入用户名和密码试试]=])
adapt([=[这是网络或 WSL 位置，请在“网络与 WSL”里添加]=] [=[这是网络位置，请在“网络”里添加]=])
adapt([=[请选择本地文件夹。网络共享可在「网络与 WSL」中设置。]=] [=[请选择本地文件夹。网络共享可在「网络」中设置。]=])
adapt([=[            return tr("请使用带发行版名的 WSL 路径，例如 %1；可以从资源管理器复制文件夹路径")
                .arg(u"\\\\wsl.localhost\\"_s
                    + (m_knownWsl.empty() ? u"Ubuntu"_s : QString::fromStdWString(m_knownWsl.front().name)) + u"\\home"_s);
        if (t.size()]=] [=[            return tr("这是本机上的文件夹。已经挂载好的网络目录，请到“文件夹”页添加");
        if (t.size()]=])
adapt([=[WebDAV 网址要以 http:// 或 https:// 开头，例如 https://192.168.1.10:5006/资料]=] [=[地址要以 smb://、https:// 或 http:// 开头，例如 smb://192.168.1.10/资料、https://192.168.1.10:5006/资料]=])
adapt([=[请输入服务器、共享路径或 WebDAV 网址，例如 \\\\192.168.1.10、\\\\192.168.1.10\\资料、https://192.168.1.10:5006/资料]=] [=[请输入服务器、共享路径或 WebDAV 网址，例如 smb://192.168.1.10、smb://192.168.1.10/资料、https://192.168.1.10:5006/资料]=])
adapt([=[QString SettingsEditor::addShare(const QString& text)
{
    const QString path = Settings::sharePath(text);
]=] [=[QString SettingsEditor::missingSmbText()
{
    return tr("没有安装 libsmbclient，打不开 SMB 共享。请从系统的软件源安装它（Debian、Ubuntu 的包名是 libsmbclient0，Fedora、Arch 分别是 libsmbclient、smbclient），再重新启动本程序。WebDAV 不受影响");
}

QString SettingsEditor::addShare(const QString& text)
{
    if (net::hasPassword(text.toStdWString()))
        return tr("地址里不要写密码。请删掉它再添加，然后点“登录”输入");
    const QString path = Settings::sharePath(text);
    if (share::smbPath(path.toStdWString()) && !net::available(net::Kind::Smb))
        return missingSmbText();
]=])
adapt([=[        t = t.mid(1, t.size() - 2).trimmed();
    t = QDir::toNativeSeparators(t);
    if (!t.startsWith(u"\\\\"_s))]=] [=[        t = t.mid(1, t.size() - 2).trimmed();
    if (const auto smb = net::fromSmbUrl(t.toStdWString()); !smb.empty()) t = QString::fromStdWString(smb);
    else if (t.startsWith(u"//"_s)) t.replace(u'/', u'\\');
    if (!t.startsWith(u"\\\\"_s))]=])
adapt([=[                    status = tr("所在的磁盘现在不在，接上后再索引");
]=] [=[                    status = tr("所在的磁盘现在不在，接上后再索引");
                    if (s.network) {
                        verifiable = true; // 马上再试一次
                        status = tr("离线：没有挂载，或服务器没有应答。恢复后自动核对");
                        if (s.items > 0) status += u'\n' + tr("已收录的 %1照常能搜到").arg(itemsText(s.items));
                    }
]=])
adapt([=[                if (!s.watching && (s.state == State::Ready || s.state == State::Waiting))
]=] [=[                if (s.network && (s.state == State::Ready || s.state == State::Waiting)) {
                    const int hours = m_settings.networkVerifyHoursUnwatched;
                    status += u'\n' + (hours <= 0 ? tr("服务器不会通知变化，只在启动时核对")
                        : hours == 1 ? tr("服务器不会通知变化，每小时核对一次") : tr("服务器不会通知变化，每 %n 小时核对一次", "", hours));
                } else if (!s.watching && (s.state == State::Ready || s.state == State::Waiting))
]=])
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/linux/SettingsEditor.cpp" CONTENT "${body}" @ONLY)

copy_source(qml/SettingsWindow.qml)
# 挂载选择使用与索引相同的快照。
adapt("索引所有固定磁盘上的文件" "索引选中的磁盘，按下方选项包含移动盘")
adapt("没有索引服务、也没有以管理员身份运行时只索引选中的文件夹，否则索引整个磁盘" "自动模式默认索引主目录，可在下方增减文件夹")
adapt("通知区域和任务栏搜索框里的图标。单色随任务栏的浅色、深色变成黑或白，和系统图标一致" "设置托盘和 Plasma 搜索部件图标，单色图标跟随桌面主题。")
adapt("在“全部”里列出 Windows 设置页、控制面板和系统开关（如“关蓝牙”“音量 30”）；关掉后只找文件和内容" "在“全部”里列出 KDE 系统设置页，关掉后只找文件和内容")


adapt([=[title: qsTr("备份插件的密码和密钥")]=] [=[title: window.backup.walletProblem.length ? qsTr("本次会话只备份普通设置") : qsTr("备份插件的密码和密钥")]=])
adapt("description: window.backup.sealing" "description: window.backup.walletProblem.length ? window.backup.walletProblem : window.backup.sealing")
adapt("checked: window.backup.sealing || sealRow.editing" "checked: window.backup.walletProblem.length ? window.backup.ordinaryOnly : window.backup.sealing || sealRow.editing")
adapt("if (on) {\n                                sealRow.editing = true" "if (window.backup.walletProblem.length) {\n                                window.backup.ordinaryOnly = on\n                            } else if (on) {\n                                sealRow.editing = true")
adapt("    id: window\n" "    id: window\n    property string linuxWriteError: \"\"\n")
include(clipboard/Settings.cmake)
adapt("d3d11" "opengl")
adapt("的 Windows 凭据管理器" "的系统密码保管服务")
adapt([=[visible: window.backup.sealing && !sealRow.editing
                        text: qsTr("更改密码")]=] [=[objectName: "backupUnlock"
                        visible: window.backup.walletProblem.length > 0 && typeof linuxSecrets !== "undefined" && linuxSecrets.problem.length > 0
                        enabled: visible && !linuxSecrets.busy && !window.backup.busy
                        highlighted: true
                        text: typeof linuxSecrets !== "undefined" && linuxSecrets.locked ? qsTr("解锁") : qsTr("重试")
                        onClicked: linuxSecrets.unlock()
                    }
                    FlatButton {
                        dpr: window.dpr
                        visible: window.backup.sealing && !sealRow.editing && !window.backup.walletProblem.length
                        text: qsTr("更改密码")]=])

adapt("登录 Windows 后在后台运行" "登录桌面后在后台运行")
adapt("检查更新和匿名统计都不发送文件、剪贴板或任何个人信息。" "仅检查 LinuxShun 的 GitHub Release，不发送本机信息。")
adapt([=[note: qsTr("仅检查 LinuxShun 的 GitHub Release，不发送本机信息。")]=]
    [=[note: window.linuxWriteError || qsTr("仅检查 LinuxShun 的 GitHub Release，不发送本机信息。")]=])
adapt("检查 Win顺 更新访问 lcstp.com，只发送 Windows 版本和安装方式；检查插件更新从 GitHub 或镜像下载插件库列表。" "向 GitHub 查询 LinuxShun 的最新版本和插件库列表，不发送本机信息。")
adapt("每天最多一次，只发送电脑标识的单向哈希（不能还原）、版本号和 Windows 版本。" "Linux 版暂不发送统计。")
adapt("每天最多一次告诉 lcstp.com 这台电脑在用 Win顺，用来统计用户数" "Linux 版暂不发送统计。")
adapt("checked: window.editor.usageReport" "checked: false")
adapt("onToggled: (on) => window.editor.usageReport = on" "enabled: false\n                        objectName: \"linuxStatistics\"")
adapt("不要新权限的插件更新自动装上，Win顺 更新时一起更新；正在用的插件，等你离开电脑时再换" "不要新权限的第三方插件自动更新，正在用的等你离开电脑时再换。官方插件随 LinuxShun 安装包更新。")
adapt([=[: window.updater.available ? qsTr("有新版本 %1").arg(window.updater.availableVersion)
                               : window.updater.problem.length > 0 ? window.updater.problem]=]
    [=[: window.updater.problem.length > 0 ? window.updater.problem
                               : window.updater.available ? qsTr("有新版本 %1").arg(window.updater.availableVersion)]=])
adapt("!isNaN(window.updater.lastChecked.getTime())" "window.updater.noReleases ? qsTr(\"还没有发布版本\")\n                               : !isNaN(window.updater.lastChecked.getTime())")
adapt("管理员或部分输入法窗口中需要 Win顺 服务支持" "由 KDE 全局快捷键服务处理。")
foreach(title IN ITEMS "任务栏入口" "系统搜索接管" "文件管理器整合" "文件夹快捷菜单" "对话框联动" "索引方式"

         "默认使用系统右键菜单" "在资源管理器里按空格预览" "记住以管理员身份运行"
        "打开时切换为英文输入"
          "记录浏览器无痕窗口里的复制"
        "任务栏搜索框里的常用应用" "透明效果")
    adapt("title: qsTr(\"${title}\")" "linuxUnavailable: true\n                    enabled: false\n                    title: qsTr(\"${title}\")")
endforeach()
adapt([=[SettingsLinkRow { // GitHub #637
                    linuxUnavailable: true]=] [=[SettingsLinkRow { // GitHub #637]=])
adapt([=[destination: window.editor.spacePreview ? qsTr("已开启") : qsTr("去开启")]=] [=[destination: qsTr("Linux 版暂不支持此功能。")]=])
adapt("QuickLook 或 Seer 在后台运行时交给它，否则用 Win顺 自己的预览" "Linux 使用 Win顺 内置预览，文档格式由本地提取器读取。")
adapt("current: window.editor.previewWith === \"builtin\" ? 1 : 0" "current: 1\n                        enabled: false")
adapt("id: indexServiceRow\n" "id: indexServiceRow\n                    enabled: false\n                    linuxUnavailable: true\n")
adapt("索引引擎与服务" "文件扫描和索引位置")
adapt("输入程序文件名，例如 TheFinals.exe" "输入应用标识或程序名，例如 org.kde.konsole")
adapt("连按两下打开，再连按两下收起。可以用左右 Ctrl、Alt、Shift，Caps Lock 或 F 键" "连按两下打开，再连按两下收起。KDE 支持 Ctrl、Alt 或 Shift，不区分左右。")
adapt("输入中途按 Esc 或切换窗口会立即停止，且不会覆盖系统剪贴板；管理员身份运行的程序里无法模拟输入" "需先授权模拟键盘。仅支持当前键盘布局可直接输入的字符，切换窗口即停止，不改动剪贴板。")
adapt("点一下就粘贴，和 Windows 自带的剪贴板一样" "点一下就粘贴")
adapt("像 Windows 自带的剪贴板，每条只显示复制的内容：" "每条只显示复制的内容：")
adapt("Windows 设置里关掉了“动画效果”时，始终没有动画" "切换时使用窗口弹出动画")
adapt("Windows 只给带阴影的窗口画圆角。搜索面板和其他窗口照常有阴影" "搜索面板和其他窗口照常有阴影")
adapt([=[                SettingRow { // GitHub #412
                    id: searchShadowRow]=] [=[                SettingRow {
                    objectName: "windowDrawingRow"
                    title: qsTr("应用绘制")
                    description: qsTr("原生窗口：设置、编辑器和插件窗口改用系统的标题栏、边框和阴影，重新打开后生效。搜索框、剪贴板、菜单、提示和截图遮罩始终自绘")
                    keywords: qsTr("应用绘制;原生窗口;自绘;标题栏;边框;装饰;decoration;native;frame;title bar").split(";")

                    ScopeTabs {
                        objectName: "windowDrawingTabs"
                        readonly property var choices: ["self", "native"]
                        labels: [qsTr("自绘制"), qsTr("原生窗口")]
                        current: Math.max(0, choices.indexOf(window.editor.windowDrawing))
                        onActivated: (index) => window.editor.windowDrawing = choices[index]
                    }
                }

                SettingRow { // GitHub #412
                    id: searchShadowRow]=])
adapt("没找到 LinuxShunSearch.exe，重新安装 Win顺 就有了" "链接处理程序由桌面安装包注册")
adapt("Windows 11 在“显示更多选项”里" "由文件管理器的服务菜单提供")
adapt("例如搜 curl 时 curl.exe 排在文件夹 curl 和 curl.h 前面" "例如搜 report 时 report.pdf 排在文件夹 report 和 report.txt 前面")
adapt("比如 curl.exe 排在同名文件夹前" "比如 report.pdf 排在同名文件夹前")
adapt("title: qsTr(\"用哪个 %1\")" "enabled: false\n                    title: qsTr(\"用哪个 %1\")")
adapt("同一个 %1 连按两下才算。和别的软件撞了时，可以只用一边" "KDE Wayland 只提供合并的 %1 状态，无法区分左右键。")
adapt("游戏全屏或藏起鼠标时不打开，免得误触" "忽略桌面应用分类为游戏的程序和 Steam 游戏。")
adapt("游戏全屏或藏起鼠标时不打开，免得蹲下时误触" "忽略桌面应用分类为游戏的程序和 Steam 游戏。")
adapt("例如 exe; bat; cmd" "例如 desktop; AppImage; sh")
adapt("扩展名;exe;bat;cmd;ps1;msi" "扩展名;desktop;AppImage;sh")
adapt("音量跟着 Windows 的“系统声音”" "音量跟随桌面的通知音量")
adapt("支持 %USERPROFILE% 等环境变量" "可使用绝对路径")
adapt([=["D:\\Work").arg("%USERPROFILE%\\Documents"]=] [=["/mnt/work").arg("/home/me/Documents"]=])
adapt([=["\"C:\\Program Files\\Tessoa\\tessoa.exe\" {path}"]=] [=["dolphin {path}"]=])
adapt("例如 exe、lnk" "例如 desktop、AppImage")
adapt("例如 exe, lnk" "例如 desktop, AppImage")
adapt("Windows 的“最近使用”记录和 " "")
adapt("程序或 Windows 原本选的位置" "程序或桌面原本选的位置")
adapt("资源管理器" "文件管理器")
adapt("要找的可能是 Windows 的设置：" "要找的可能是 KDE 的设置：")
adapt("跟随 Windows 显示语言" "跟随桌面显示语言")
adapt("随 Windows 的浅色、深色模式" "随桌面的浅色、深色模式")
adapt("用 Windows 设置里的代理（包括自动检测和 PAC 脚本）" "用系统代理")
adapt("Windows、Program Files、AppData 等" "系统、程序和用户数据目录等")
adapt("，和 Windows 10 一样" "")
adapt("结果上的“在终端中打开”用哪个。选“Windows 终端”就用它里面设的默认配置" "选择在结果所在目录中打开的终端；管理员终端需要通过系统身份验证")
adapt([=[qsTr("网络与 WSL")]=] [=[qsTr("网络")]=])
adapt([=[没有选择本机磁盘，只搜索你添加的网络和 WSL 位置]=] [=[没有选择本机磁盘，只搜索你添加的网络位置]=])
adapt([=[qsTr("网络与 WSL 文件夹")]=] [=[qsTr("网络文件夹")]=])
adapt([=[映射;网络驱动器;WSL;Linux;Ubuntu;子系统;WebDAV]=] [=[映射;网络驱动器;WebDAV]=])
adapt([=[qsTr("添加整台服务器（如 %1）、共享文件夹或 WSL 目录，和本机文件一起搜索").arg("\\\\192.168.1.10")]=] [=[qsTr("添加整台服务器（如 %1）、共享文件夹或 WebDAV 网址，和本机文件一起搜索。已经挂载好的网络目录请到“文件夹”页添加").arg("smb://192.168.1.10")]=])
adapt([=[粘贴服务器、共享路径、WebDAV 或 WSL 路径]=] [=[粘贴 smb:// 地址、共享路径或 WebDAV 网址]=])
adapt([=[                            FlatButton {
                                dpr: window.dpr
                                text: qsTr("选择文件夹…")
                                onClicked: {
                                    const path = window.editor.pickFolder(qsTr("选择要搜索的网络或 WSL 文件夹"))]=] [=[                            FlatButton {
                                dpr: window.dpr
                                visible: false // 系统的选择窗口只给出本机路径，那些在“文件夹”页添加
                                text: qsTr("选择文件夹…")
                                onClicked: {
                                    const path = window.editor.pickFolder(qsTr("选择要搜索的网络或 WSL 文件夹"))]=])
adapt([=[统一限制所有网络与 WSL 位置的自动扫描时段；时段外暂停后台核对与内容读取，已有结果照常可搜，下方各位置也可单独覆盖]=] [=[统一限制所有网络位置和本机文件夹的自动核对时段；时段外暂停后台核对与内容读取，已有结果照常可搜，下方各网络位置也可单独覆盖]=])
adapt([=[服务器离线或 WSL 停止时，收录过的照样能搜到；恢复后自动更新。]=] [=[读取内容需要下载文件。服务器离线时，收录过的照样能搜到；恢复后自动更新。]=])
# 别的桌面做不到的能力灰显并写明原因，给出替代办法。
adapt("readonly property bool anyDoubleTap: editor.doubleCtrl || editor.clipboardTapInForce.length > 0"
    "readonly property bool linuxTaps: typeof linuxDesktop === \"undefined\" || linuxDesktop.tapReason.length === 0\n    readonly property bool anyDoubleTap: linuxTaps && (editor.doubleCtrl || editor.clipboardTapInForce.length > 0)")
adapt("sub: true\n                    shown: window.editor.doubleCtrl\n" "sub: true\n                    shown: window.linuxTaps && window.editor.doubleCtrl\n")
adapt([=[                SettingRow {
                    title: qsTr("双击 Ctrl、Alt 或 Shift 打开")
]=] [=[                SettingRow {
                    objectName: "systemShortcutRow"
                    shown: typeof linuxDesktop !== "undefined" && linuxDesktop.tapReason.length > 0
                    title: qsTr("用系统快捷键呼出")
                    description: qsTr("在系统键盘设置里新建自定义快捷键，命令填 linuxshun --toggle。也可以在下面的“打开搜索框”里录一个组合键")

                    FlatButton {
                        dpr: window.dpr
                        text: qsTr("复制命令")
                        onClicked: linuxDesktop.copyToggleCommand()
                    }
                    FlatButton {
                        dpr: window.dpr
                        text: qsTr("打开键盘设置")
                        onClicked: linuxDesktop.openKeyboardSettings()
                    }
                }

                SettingRow {
                    title: qsTr("双击 Ctrl、Alt 或 Shift 打开")
                    linuxReason: typeof linuxDesktop === "undefined" ? "" : linuxDesktop.tapReason
                    linuxUnavailable: linuxReason.length > 0
                    enabled: !linuxUnavailable
]=])
adapt([=[                    title: qsTr("记录剪贴板历史")
]=] [=[                    title: qsTr("记录剪贴板历史")
                    linuxReason: typeof linuxDesktop === "undefined" ? "" : linuxDesktop.clipboardReason
                    linuxUnavailable: linuxReason.length > 0
                    enabled: !linuxUnavailable
]=])
save_qml()
foreach(section AiAccessSection AiCommandLineSection AiClientsSection)
    copy_source(qml/${section}.qml)
    string(REGEX REPLACE [=[(qsTr\("[^"]*\.exe[^"]*"\))]=] [=[\1.replace(".exe", "")]=] body "${body}")
    save_qml()
endforeach()
copy_source(qml/OnboardingWindow.qml)
adapt("用 Win+V 打开，替代 Windows 剪贴板历史" "用 Meta+V 打开，替代 Plasma 剪贴板历史")
save_qml()
copy_source(qml/OcrPackageRow.qml)
adapt("未安装时，剪贴板使用 Windows 支持的识别语言。" "识别需要本地文字识别组件。")
save_qml()
copy_source(qml/FavoriteForm.qml)
adapt([=["C:\\Tools\\Code.exe" {query}]=] "kate {query}")
adapt([=["D:\\Projects"]=] [=["/home/me/Projects"]=])
adapt("在资源管理器里右键文件或文件夹，“Win顺 命令”里选它，就把完整路径交给 {query}；Windows 11 在“显示更多选项”里" "Dolphin 只注册随包插件声明的文件命令。")
adapt([=[objectName: "favoriteFileMenu"
            visible: form.runsCommand]=] [=[objectName: "favoriteFileMenu"
            visible: false]=])
adapt("控制台程序、.bat、.cmd 和 .ps1 不弹出黑色窗口，输出不显示。自带窗口的程序照常显示" "在后台运行命令，不打开终端。自带窗口的程序照常显示")
save_qml()
copy_source(qml/GuidePage.qml)
adapt("选中文件按空格，看一眼里面是什么" "在 Dolphin 中预览文件")
adapt("资源管理器和桌面里都行：图片、文档、代码、视频直接看，再按一次空格关掉" "选中文件后按 Ctrl+Alt+Space，或右键选择预览。")
adapt("在资源管理器或桌面的空白处双击，弹出文件夹菜单" "Wayland 不允许监听其他窗口里的空白处双击。")
adapt("拖文件时按 ` 键或点中键，扔进收藏的文件夹" "用快捷键打开收藏圆盘")
adapt("键就是 Esc 下面那个。弹出一圈文件夹，往哪个方向松手就放进哪个" "选中文件后按下快捷键，点选目标文件夹。")
save_qml()
copy_source(qml/Shortcuts.qml)
adapt("在资源管理器、桌面里预览选中的文件" "在 Dolphin 中预览选中的文件")
save_qml()
copy_source(qml/ResultRow.qml)
adapt("    required property bool missing // a favorite no longer there: dimmed, tagged\n" "    required property bool missing // a favorite no longer there: dimmed, tagged\n    required property bool unavailable\n")
adapt("opacity: (row.offline && !row.startWsl) || row.missing ? 0.6 : 1" "opacity: (row.offline && !row.startWsl) || row.missing || row.unavailable ? 0.6 : 1")
save_qml()
copy_source(qml/UserAppsSection.qml)
adapt("里面的程序（.exe 和快捷方式）像开始菜单里的软件一样搜得到；每个软件一个文件夹时也看下一层，有和文件夹同名的程序就只取它" "搜索文件夹里的应用启动器和可执行程序。")
save_qml()
copy_source(qml/PasteFileCard.qml)
adapt("资源管理器" "文件管理器")
adapt("；Windows 11 在“显示更多选项”里" "")
save_qml()
copy_source(qml/RowActionsEditor.qml)
adapt("资源管理器" "文件管理器")
save_qml()
copy_source(qml/FavoritesSection.qml)
adapt("文件和文件夹可以拖到这里；Win顺 以管理员身份运行时，Windows 不让浏览器里的链接拖进来，用“添加网址”粘贴。" "文件和文件夹可以拖到这里，用“添加网址”粘贴链接。")
adapt("在资源管理器或桌面空白处弹出" "在文件管理器或桌面空白处弹出")
adapt("拖文件时按 ` 键或点中键，弹出收藏圆盘" "用快捷键打开收藏圆盘")
adapt("在文件上按住左键（不用拖动），再按数字 1 左边那个键（一般是 `，中文输入法下是 ·），或点一下鼠标中键。朝文件夹的方向拖，松开就放进去：同一个盘里移动，到别的盘复制，按住 Ctrl 复制、按住 Shift 移动。拖到“收藏”上，就把它们加进收藏（都已收藏时是取消收藏）" "选中文件后按下方快捷键，点文件夹移动或复制，点收藏可添加或取消收藏。Wayland 不支持拦截其他程序的拖放。")
adapt("在资源管理器或桌面选中文件后按它，点文件夹就移过去（按住 Ctrl 复制）。鼠标手势软件里把手势设成发送这个键就行" "在搜索结果中选中文件后按下快捷键。文件管理器需要先在剪贴板设置授权模拟键盘。按住 Ctrl 复制，按住 Shift 移动。")
adapt("section.favorites.remove(removed)" "section.favorites.removeStable(favRow.modelData.path)")
save_qml()
copy_source(qml/PluginGallerySection.qml)
adapt("delegate: PluginGalleryEntry {" "delegate: PluginGalleryEntry {\n                            bundledSettings: gallerySection.plugins")
# 分类后面多一个开关：藏起 Windows 程序。
adapt([=[model: [{ key: "", label: qsTr("全部") }].concat(gallerySection.gallery.categories)]=]
    [=[model: [{ key: "", label: qsTr("全部") }].concat(gallerySection.gallery.categories, [{ key: "linux", label: qsTr("能在 Linux 上用的") }])]=])
adapt("isAll: modelData.key.length === 0\n                        checkable: false\n                        checked: modelData.key === gallerySection.gallery.category"
    "readonly property bool runnable: modelData.key === \"linux\"\n                        isAll: modelData.key.length === 0\n                        checkable: false\n                        checked: runnable ? gallerySection.gallery.runnableOnly : modelData.key === gallerySection.gallery.category")
adapt("Accessible.role: Accessible.RadioButton" "Accessible.role: runnable ? Accessible.CheckBox : Accessible.RadioButton")
adapt("onClicked: gallerySection.gallery.category = modelData.key" "onClicked: if (runnable) gallerySection.gallery.runnableOnly = !gallerySection.gallery.runnableOnly\n                                   else gallerySection.gallery.category = modelData.key")
save_qml()
copy_source(qml/PluginGalleryEntry.qml)
adapt("id: entry\n" "id: entry\n    required property PluginSettings bundledSettings\n    required property bool runnable\n    required property string supportNote\n")
adapt("        Text { // not reviewed, or its interpreter is not installed here" "        Text { // 能不能在 Linux 上用
            objectName: \"pluginSupport-\" + entry.pluginId
            width: parent.width
            visible: text.length > 0
            text: entry.supportNote
            textFormat: Text.PlainText
            color: entry.runnable ? Theme.faint : Theme.caution
            font.pixelSize: Theme.fontCaption
            elide: Text.ElideRight
        }

        Text { // not reviewed, or its interpreter is not installed here")
adapt("bool hasPrimaryAction: busy" "bool hasPrimaryAction: stage === \"bundled\" || busy")
adapt("text: entry.busy ? qsTr(\"取消\")" "text: entry.stage === \"bundled\" ? (entry.pluginEnabled ? qsTr(\"停用\") : qsTr(\"启用\")) : entry.busy ? qsTr(\"取消\")")
adapt("enabled: entry.busy ||" "enabled: entry.stage === \"bundled\" || entry.busy ||")
adapt("if (entry.busy)\n                        entry.gallery.cancel" "if (entry.stage === \"bundled\") entry.bundledSettings.setEnabled(entry.pluginId, !entry.pluginEnabled)\n                    else if (entry.busy)\n                        entry.gallery.cancel")
save_qml()
copy_source(qml/PluginsSection.qml)
adapt("资源管理器" "文件管理器")
foreach(tile IN ITEMS paste folderMenu dialogBar explorerTyping opusTyping oneCommanderTyping arkeTyping)
    adapt("visible: builtinRow.kept(builtinRow.${tile}Found)" "visible: builtinRow.kept(builtinRow.${tile}Found)\n                enabled: false\n                opacity: 0.5")
endforeach()
adapt("    SettingRow { // over the cards: in sight of 添加插件 and of a file dropped" [=[    SettingRow {
        id: secretsRow
        objectName: "secretsRow"
        readonly property var service: typeof linuxSecrets === "undefined" ? null : linuxSecrets
        title: qsTr("保存的密码和密钥")
        keywords: qsTr("密码;密钥;解锁;钱包;密钥环;password;key;unlock;keyring;wallet").split(";")
        description: service ? qsTr("%1插件填过的密码、密钥和剪贴板同步暂时用不了。").arg(service.problem) : ""
        shown: !!service && service.problem.length > 0

        FlatButton {
            objectName: "secretsUnlock"
            dpr: pluginsSection.dpr
            highlighted: true
            enabled: secretsRow.shown && !secretsRow.service.busy
            text: secretsRow.service && secretsRow.service.locked ? qsTr("解锁") : qsTr("重试")
            onClicked: secretsRow.service.unlock()
        }
    }

    SettingRow { // over the cards: in sight of 添加插件 and of a file dropped]=])
adapt("用到哪个开哪个" "可启用收藏圆盘。其他卡片依赖 Windows 外壳或跨窗口键盘监听。")
adapt("按住文件时按数字 1 左边那个键或点鼠标中键，收藏的文件夹围着指针弹出，朝哪个拖就放进哪个" "选中文件后用快捷键打开圆盘，选择要放入的文件夹。")
save_qml()
copy_source(qml/PluginDevSection.qml)
adapt([=[["powershell", "python", "python-resident", "python-ui", "cpp", "zero"]]=] [=[["python", "python-resident", "python-ui", "zero"]]=])
adapt([=[[qsTr("PowerShell 常驻"), qsTr("Python 一次性"), qsTr("Python 常驻"), qsTr("Python 界面"), qsTr("C++ 常驻"), qsTr("零代码")]]=]
    [=[[qsTr("Python 一次性"), qsTr("Python 常驻"), qsTr("Python 界面"), qsTr("零代码")]]=])
adapt("按模板在插件文件夹里建一个，SDK 文件一起放进去：PowerShell、Python、Python 主程序界面、C++ 常驻，Python 一次性，或零代码" "按模板在插件文件夹里建一个，SDK 文件一起放进去：Python 一次性、Python 常驻、Python 界面或零代码。")
save_qml()
copy_source(qml/SettingRow.qml)
adapt("    id: row\n" "    id: row\n    property bool linuxUnavailable: false\n    property string linuxReason: \"\"\n")
adapt("text: row.found ? row.hit.description : row.description" [=[text: row.linuxUnavailable ? row.linuxReason || qsTr("Linux 版暂不支持此功能。") : row.found ? row.hit.description : row.description]=])
save_qml()
copy_source(qml/SettingsSection.qml)
adapt("    id: section\n" "    id: section\n    property bool linuxUnavailable: false\n    property string linuxReason: \"\"\n")
adapt("visible: section.note.length > 0" "visible: section.linuxUnavailable || section.note.length > 0")
adapt("text: section.note" [=[text: section.linuxUnavailable ? section.linuxReason || qsTr("Linux 版暂不支持此功能。") : section.note]=])
save_qml()
# 确认框里逐个勾选个人文件夹；内容多时能滚动，不超出窗口。
copy_source(qml/PluginDialog.qml)
adapt("    property bool open: false\n" "    property bool open: false\n    property var openFolders: []\n")
adapt("        info = details\n" "        info = details\n        openFolders = (details.folders ?? []).filter(f => f.chosen).map(f => f.key)\n")
adapt("        close()\n        if (kind === \"permissions\")\n            plugins.confirmEnable(details.id)"
    "        close()\n        if (listsPermissions && (details.folders ?? []).length > 0)\n            plugins.chooseFolders(details.id, openFolders)\n        if (kind === \"permissions\")\n            plugins.confirmEnable(details.id)")
adapt("height: dialog.info.unreviewed === true ? Math.min(content.implicitHeight + 48, dialog.height - 32) : content.implicitHeight + 48" "height: Math.min(content.implicitHeight + 48, dialog.height - 32)")
adapt("visible: dialog.info.unreviewed === true && dialogScroll" "visible: dialogScroll")
adapt("text: qsTr(\"仅声明\")" "text: permissionRow.modelData.tag || qsTr(\"仅声明\")")
adapt("                Text { // the plugin design, §3.3: what is enforced and what is only said"
    "                PluginFolderChoices {
                    visible: dialog.listsPermissions && folders.length > 0
                    width: parent.width
                    folders: dialog.info.folders ?? []
                    marksNew: dialog.info.more === true
                    chosen: dialog.openFolders
                    onPicked: (keys) => dialog.openFolders = keys
                }

                Text { // the plugin design, §3.3: what is enforced and what is only said")
save_qml()
list(APPEND qml_files "${CMAKE_CURRENT_SOURCE_DIR}/PluginFolderChoices.qml")
copy_source(qml/PluginTile.qml)
adapt("(p.enforced ? \"\" : qsTr(\"（仅声明）\"))" "(p.enforced ? \"\" : p.tag ? \"（\" + p.tag + \"）\" : qsTr(\"（仅声明）\"))")
save_qml()
copy_source(qml/PluginCard.qml)
adapt("(p.enforced ? \"\" : qsTr(\"（仅声明）\"))" "(p.enforced ? \"\" : p.tag ? \"（\" + p.tag + \"）\" : qsTr(\"（仅声明）\"))")
adapt("id: settingControl\n" "id: settingControl\n                            objectName: \"pluginControl-\" + card.pluginId + \"/\" + settingRow.modelData.key\n                            enabled: !settingRow.modelData.disabled\n")
# 收回已经开放的文件夹。
adapt("                                                                                : card.plugins.pickFileSetting(card.pluginId, settingRow.modelData.key)\n                                    }\n"
    "                                                                                : card.plugins.pickFileSetting(card.pluginId, settingRow.modelData.key)
                                    }
                                    FlatButton {
                                        dpr: card.dpr
                                        implicitHeight: 32
                                        flat: true
                                        visible: String(settingRow.modelData.value ?? \"\").length > 0
                                        text: qsTr(\"清除\")
                                        onClicked: card.plugins.setSettingValue(card.pluginId, settingRow.modelData.key, \"\")
                                    }\n")
save_qml()
copy_source(qml/PreviewWindow.qml)
adapt("property QuickLook quickLook: null" "property var quickLook: null")
save_qml()
copy_source(qml/HealthPage.qml)
adapt("healthPage.monitor.watching: healthPage.shown" "target: healthPage.monitor\n        property: \"watching\"\n        value: healthPage.shown")
save_qml()
copy_source(qml/GleaningPage.qml)
adapt("        updater.fetchUserCounts();" "")
save_qml()
copy_source(qml/UpdateDialog.qml)
adapt("Text.MarkdownText" "Text.PlainText")
adapt([=[: qsTr("已经是最新版本")]=] [=[: dialog.updater.noReleases ? qsTr("还没有发布版本") : qsTr("已经是最新版本")]=])
adapt([=[: qsTr("Win顺 %1 是目前最新的版本。")]=] [=[: dialog.updater.noReleases ? "" : qsTr("Win顺 %1 是目前最新的版本。")]=])
adapt([=[qsTr("你现在用的是 %1。下载并校验后自动安装并重新打开，设置和索引都会保留。")]=]
    [=[(dialog.updater.packageInstall ? qsTr("你现在用的是 %1。下载并校验后自动安装并重新打开，设置和索引都会保留。") : qsTr("当前版本为 %1。请前往 LinuxShun 的 GitHub Release 页面获取更新。"))]=])
adapt([=[dialog.updater.portable ? qsTr("下载并更新") : qsTr("下载并安装")]=]
    [=[dialog.updater.packageInstall ? qsTr("下载并安装") : qsTr("打开 Release 页面")]=])
adapt("readonly property bool newer: dialog.updater.available" "readonly property bool newer: dialog.updater.available && !dialog.updater.problem.length")
save_qml()

foreach(name IN ITEMS ContextMenu DonateButton DonateSideKey Gleaning)
    copy_source(qml/${name}.qml)
    save_qml()
endforeach()

function(translation context zh en ru)
    foreach(lang IN ITEMS en ru)
        set(messages_${lang} "${messages_${lang}}<context><name>${context}</name><message><source>${zh}</source><translation>${${lang}}</translation></message></context>\n" PARENT_SCOPE)
    endforeach()
endfunction()
translation(ws::SettingsEditor "请选择有执行权限的程序文件" "Select an executable file" "Выберите исполняемый файл")
translation(ws::PluginSettings "以当前用户身份运行，不提升权限。" "Runs as the current user without elevation." "Работает от имени текущего пользователя без повышения прав.")
include("${port}/sandbox/Translations.cmake")
translation(ws::PluginSettings "在隔离环境中以普通用户身份运行，仅插件数据目录可写。" "Runs in a sandbox. Only the plugin data directory is writable." "В изолированной среде запись доступна только в каталог данных плагина.")
translation(ws::PluginSettings "从搜索框执行电源操作时需要确认，锁屏除外。" "Power actions from search require confirmation, except locking the screen." "Действия с питанием из поиска, кроме блокировки экрана, требуют подтверждения.")
translation(ws::FilePreview "未安装 LibreOffice，仅显示文字" "LibreOffice is not installed. Showing text only." "LibreOffice не установлен. Доступен только текст.")
translation(ws::FilePreview "无法安全转换文档，仅显示文字。请检查 LibreOffice 和 bubblewrap。" "Only text is available. Check LibreOffice and bubblewrap for secure conversion." "Доступен только текст. Для безопасного преобразования проверьте LibreOffice и bubblewrap.")
translation(ws::PluginCommands "此插件已随包安装，使用 ws plugin enable 启用。" "This plugin is bundled. Enable it with ws plugin enable." "Плагин входит в комплект. Включите его командой ws plugin enable.")
translation(GuidePage "在 Dolphin 中预览文件" "Preview files in Dolphin" "Просмотр файлов в Dolphin")
translation(GuidePage "选中文件后按 Ctrl+Alt+Space，或右键选择预览。" "Press Ctrl+Alt+Space or select Preview in the context menu." "Нажмите Ctrl+Alt+Пробел или выберите просмотр в контекстном меню.")
translation(Shortcuts "在 Dolphin 中预览选中的文件" "Preview the selected file in Dolphin" "Просмотр выбранного файла в Dolphin")
translation(GuidePage "Wayland 不允许监听其他窗口里的空白处双击。" "Wayland does not expose double-clicks in other windows." "Wayland не передаёт двойные щелчки из других окон.")
translation(PluginsSection "可启用收藏圆盘。其他卡片依赖 Windows 外壳或跨窗口键盘监听。" "The favorites wheel is available. Other cards require the Windows shell or system-wide typing access." "Круговое меню избранного доступно. Остальные функции зависят от оболочки Windows или глобального ввода.")
translation(PluginsSection "选中文件后用快捷键打开圆盘，选择要放入的文件夹。" "Select files, press the shortcut and choose a destination on the wheel." "Выберите файлы, нажмите сочетание клавиш и выберите папку.")
translation(SettingsWindow "设置托盘和 Plasma 搜索部件图标，单色图标跟随桌面主题。" "Tray and Plasma search widget icons. Monochrome follows the desktop theme." "Значки в трее и виджете поиска Plasma. Одноцветный значок следует теме рабочего стола.")
translation(GuidePage "Linux 版暂不支持此功能。" "Unavailable on Linux." "Недоступно в Linux.")
translation(ws::Clipboard "识别文字" "Recognize text" "Распознать текст")
translation(ws::Launcher "（请在 Dolphin 中操作）" " (Use Dolphin)" " (Откройте в Dolphin)")
translation(ws::Launcher "（不以特权启动应用）" " (No elevated launch)" " (Без повышения прав)")
include(Messages.cmake)
translation(SettingsWindow "原版透明材质依赖 DWM，Plasma 的模糊效果由合成器控制。" "The original material requires DWM. Plasma blur is controlled by the compositor." "Исходный эффект требует DWM. Размытием в Plasma управляет композитор.")
translation(SettingsWindow "Linux 使用普通用户权限扫描目录并通过 inotify 监听变更。" "Linux scans folders as the current user and tracks changes with inotify." "В Linux папки сканируются от текущего пользователя, изменения отслеживает inotify.")
translation(SettingsWindow "Linux 不使用 Windows 索引服务。可在上方更改索引位置。" "Linux does not use the Windows indexing service. Change the index location above." "Служба индексирования Windows не используется. Путь к индексу можно изменить выше.")
translation(SettingsWindow "Dolphin 的原生菜单不能嵌入搜索结果。可在 Dolphin 中打开所在位置。" "Use Open containing folder for Dolphin’s own context menu." "Откройте папку с файлом для доступа к контекстному меню Dolphin.")
translation(SettingsWindow "Wayland 没有统一的按窗口切换输入法接口。" "Wayland has no standard per-window input method switch." "В Wayland нет стандартного переключения метода ввода для отдельного окна.")
translation(SettingsWindow "主程序只以普通用户身份启动应用。" "Applications run as the current user." "Приложения запускаются от текущего пользователя.")
translation(SettingsWindow "Plasma 面板由用户在编辑模式中管理。" "Manage the Plasma panel in edit mode." "Настройте панель Plasma в режиме редактирования.")
translation(SettingsWindow "Plasma 应用启动器不向外部应用转发输入。可使用 Meta+S。" "Plasma’s application launcher keeps its own input. Use Meta+S." "Меню приложений Plasma не передаёт ввод. Используйте Meta+S.")
translation(SettingsWindow "Wayland 不提供可靠的跨窗口选区位置。" "Wayland does not expose reliable selection geometry in other windows." "В Wayland недоступны точные координаты выделения в других окнах.")
translation(SettingsWindow "此接口要求 Windows 窗口消息和 Everything IPC。" "Requires Windows messages and Everything IPC." "Требуются оконные сообщения Windows и IPC Everything.")
translation(SettingsWindow "Wayland 不允许监听其他窗口里的空白处双击。" "Wayland does not expose double-clicks in other windows." "Wayland не передаёт двойные щелчки из других окон.")
translation(SettingsWindow "Wayland 无法可靠区分浏览器的普通窗口和无痕窗口。" "Wayland cannot reliably identify private browser windows." "В Wayland нельзя надёжно распознать приватные окна браузера.")
translation(SettingsWindow "Wayland 不转发其他窗口中的按键。请用全局快捷键打开搜索框。" "Wayland does not forward typing from other windows. Use a global shortcut." "Wayland не передаёт ввод из других окон. Используйте глобальное сочетание клавиш.")
translation(SettingsWindow "此选项针对 Windows 文件管理器。Linux 版支持 Dolphin。" "This option requires a Windows file manager. Linux supports Dolphin." "Настройка для файлового менеджера Windows. В Linux поддерживается Dolphin.")
translation(SettingsWindow "依赖外部窗口定位或自动联动。请在支持的文件对话框中按 Ctrl+G。" "Requires external window positioning or automation. Use Ctrl+G in supported file dialogs." "Требуется управление чужим окном. Используйте Ctrl+G в поддерживаемых диалогах.")
translation(SettingsWindow "请先在“插件”里启用截图插件。" "Enable Capture in Plugins first." "Сначала включите плагин снимков экрана.")
translation(SettingsWindow "右键单张图片，使用截图插件识别文字" "Use the Capture plugin to read text in an image" "Распознать текст на изображении с помощью плагина снимков экрана")
translation(ws::Launcher "此文件名无法原样复制为文字，请使用复制文件。" "This name cannot be copied as plain text. Copy the file instead." "Имя невозможно передать текстом. Скопируйте сам файл.")
translation(ws::App "（Linux 暂不支持）" " (Unavailable on Linux)" " (Недоступно в Linux)")
translation(ws::ResultModel "KDE 系统设置" "KDE System Settings" "Параметры системы KDE")
translation(SettingsWindow "索引选中的磁盘，按下方选项包含移动盘" "Index selected drives, including removable media if selected below" "Индексировать выбранные диски, включая отмеченные ниже съёмные носители")
translation(SettingsWindow "自动模式默认索引主目录，可在下方增减文件夹" "Automatic mode indexes only the folders listed below on selected drives" "Автоматически индексировать только папки из списка ниже на выбранных дисках")
translation(SettingsWindow "在“全部”里列出 KDE 系统设置页，关掉后只找文件和内容" "Include KDE System Settings pages in All" "Показывать параметры системы KDE во вкладке «Все»")
foreach(context IN ITEMS ws::FavoritesSettings ws::Launcher)
    translation(${context} "收藏夹未能保存，请检查磁盘空间和写入权限。" "Cannot save favorites. Check free space and write permissions." "Не удалось сохранить избранное. Проверьте место на диске и права на запись.")
endforeach()
translation(SettingsWindow "本次会话只备份普通设置" "Back up ordinary settings only for this session" "В этом сеансе сохранять только обычные настройки")
translation(SettingsWindow "登录桌面后在后台运行" "Run in the background at login" "Запускать в фоновом режиме при входе")
translation(SettingsWindow "仅检查 LinuxShun 的 GitHub Release，不发送本机信息。" "Only LinuxShun releases on GitHub are checked. No device information is sent." "Проверяются только выпуски LinuxShun на GitHub. Данные устройства не отправляются.")
translation(SettingsWindow "Linux 版暂不发送统计。" "Statistics are currently disabled on Linux." "В Linux отправка статистики пока отключена.")
translation(SettingsWindow "由 KDE 全局快捷键服务处理。" "Handled by KDE global shortcuts." "Используются глобальные сочетания клавиш KDE.")
translation(ws::Launcher "文件索引暂不可用" "File index unavailable" "Индекс файлов недоступен")
translation(ws::App "文件索引暂不可用" "File index unavailable" "Индекс файлов недоступен")
foreach(context IN ITEMS SettingRow SettingsSection)
    translation(${context} "Linux 版暂不支持此功能。" "This feature is not yet available on Linux." "Эта функция пока недоступна в Linux.")
endforeach()
translation(ws::FilePreview "连续分页" "Continuous pages" "Непрерывный просмотр")
translation(ws::FilePreview "未安装 LibreOffice，仅显示文字" "LibreOffice is not installed. Text only." "LibreOffice не установлен. Только текст.")
translation(PluginGalleryEntry "启用" "Enable" "Включить")
translation(PluginGalleryEntry "停用" "Disable" "Отключить")
translation(SettingsWindow "KDE Wayland 只提供合并的 %1 状态，无法区分左右键。" "KDE Wayland reports one %1 state for both sides." "KDE Wayland передаёт общее состояние левой и правой клавиш %1.")
translation(SettingsWindow "忽略桌面应用分类为游戏的程序和 Steam 游戏。" "Ignore applications categorized as games and Steam games." "Игнорировать приложения из категории игр и игры Steam.")
translation(SettingsWindow "输入应用标识或程序名，例如 org.kde.konsole" "Enter an app ID or executable name, e.g. org.kde.konsole" "Введите идентификатор приложения или имя программы, например org.kde.konsole")
translation(SettingsWindow "连按两下打开，再连按两下收起。KDE 支持 Ctrl、Alt 或 Shift，不区分左右。" "Double tap Ctrl, Alt or Shift to toggle. KDE combines both sides." "Дважды нажмите Ctrl, Alt или Shift, чтобы открыть или закрыть. KDE не различает стороны.")
translation(SettingsWindow "需先授权模拟键盘。仅支持当前键盘布局可直接输入的字符，切换窗口即停止，不改动剪贴板。" "Allow keyboard input first. Only characters in the current layout can be typed. Switching windows stops typing. The clipboard stays unchanged." "Разрешите ввод с клавиатуры. Доступны только символы текущей раскладки. При смене окна ввод прекращается. Буфер обмена не меняется.")
translation(SettingsWindow "文件扫描和索引位置" "File scans and index location" "Сканирование файлов и расположение индекса")
translation(SettingsWindow "Linux 使用 Win顺 内置预览，文档格式由本地提取器读取。" "Linux uses the built-in preview and local document extractor." "В Linux используется встроенный просмотр и локальное извлечение документов.")
translation(FavoritesSection "用快捷键打开收藏圆盘" "Open the favorites wheel with a shortcut" "Открывать круговое меню избранного сочетанием клавиш")
translation(FavoritesSection "选中文件后按下方快捷键，点文件夹移动或复制，点收藏可添加或取消收藏。Wayland 不支持拦截其他程序的拖放。" "Press the shortcut on selected files, then click a folder to move or copy, or toggle favorites. Wayland cannot intercept drags from other applications." "Выберите файлы, нажмите сочетание клавиш и выберите папку или избранное. Wayland не перехватывает перетаскивание из других приложений.")
translation(FavoritesSection "在搜索结果中选中文件后按下快捷键。文件管理器需要先在剪贴板设置授权模拟键盘。按住 Ctrl 复制，按住 Shift 移动。" "Select search results or allow keyboard control for the file manager. Ctrl copies, Shift moves." "Выберите результаты поиска или разрешите ввод с клавиатуры для файлового менеджера. Ctrl копирует, Shift перемещает.")
foreach(context IN ITEMS SettingsWindow UpdateDialog)
    translation(${context} "还没有发布版本" "No releases yet" "Выпусков пока нет")
endforeach()
translation(UpdateDialog "当前版本为 %1。请前往 LinuxShun 的 GitHub Release 页面获取更新。" "Current version: %1. Get updates from LinuxShun releases on GitHub." "Текущая версия: %1. Обновления доступны на странице выпусков LinuxShun на GitHub.")
translation(UpdateDialog "打开 Release 页面" "Open release page" "Открыть страницу выпуска")
translation(ws::Updater "GitHub 请求已达限额，请在 %1 后重试。" "GitHub rate limit reached. Try again after %1." "Достигнут лимит запросов GitHub. Повторите после %1.")
translation(ws::Updater "GitHub 发布信息格式错误" "Invalid GitHub release data" "Неверный формат данных о выпуске GitHub")
translation(ws::Updater "检查更新失败，请检查网络连接（HTTP %1，%2）。" "Check your connection (HTTP %1, %2)." "Проверьте подключение к сети (HTTP %1, %2).")
# 网络共享
translation(ws::SettingsEditor [=[密钥环已锁定，点“登录”解锁后继续]=] [=[The keyring is locked. Click Sign in to unlock it]=] [=[Связка ключей заблокирована. Нажмите «Войти», чтобы разблокировать]=])
translation(ws::SettingsEditor [=[%1 的证书不受信任：请换用有效的证书，或把它的证书装进系统的信任列表]=] [=[The certificate of %1 is not trusted. Use a valid certificate or add it to the system trust store]=] [=[Сертификат %1 не является доверенным. Используйте действительный сертификат или добавьте его в системное хранилище]=])
translation(ws::SettingsEditor [=[需要登录：还没有 %1 的用户名和密码，或者不正确]=] [=[Sign in required: no valid user name and password for %1]=] [=[Требуется вход: нет верного имени пользователя и пароля для %1]=])
translation(ws::SettingsEditor [=[%1 不支持要求的 SMB 签名，多见于老 NAS：请升级它的固件，或请管理员调整签名设置]=] [=[%1 does not support the required SMB signing. Update its firmware or ask its administrator]=] [=[%1 не поддерживает требуемую подпись SMB. Обновите прошивку или обратитесь к администратору]=])
translation(ws::SettingsEditor [=[%1 只支持老旧的 SMB1，系统默认不用它连接：请在 %1 上启用 SMB 2 或 SMB 3]=] [=[%1 only supports SMB 1, which is disabled by default. Enable SMB 2 or SMB 3 on %1]=] [=[%1 поддерживает только SMB 1, отключённый по умолчанию. Включите на %1 SMB 2 или SMB 3]=])
translation(ws::SettingsEditor [=[可能需要登录：%1 拒绝读取，点“登录”输入用户名和密码试试]=] [=[%1 refused access. Try signing in]=] [=[%1 отказал в доступе. Попробуйте войти]=])
translation(ws::SettingsEditor [=[这是网络位置，请在“网络”里添加]=] [=[This is a network location. Add it under Network]=] [=[Это сетевое расположение. Добавьте его в разделе «Сеть»]=])
translation(ws::SettingsEditor [=[请选择本地文件夹。网络共享可在「网络」中设置。]=] [=[Choose a local folder. Network shares are set up under Network.]=] [=[Выберите локальную папку. Сетевые папки настраиваются в разделе «Сеть».]=])
translation(ws::SettingsEditor [=[这是本机上的文件夹。已经挂载好的网络目录，请到“文件夹”页添加]=] [=[This is a folder on this computer. Add mounted network folders on the Folders page]=] [=[Это папка на этом компьютере. Подключённые сетевые папки добавляйте на странице «Папки»]=])
translation(ws::SettingsEditor [=[地址要以 smb://、https:// 或 http:// 开头，例如 smb://192.168.1.10/资料、https://192.168.1.10:5006/资料]=] [=[Addresses start with smb://, https:// or http://, for example smb://192.168.1.10/docs or https://192.168.1.10:5006/docs]=] [=[Адрес должен начинаться с smb://, https:// или http://, например smb://192.168.1.10/docs или https://192.168.1.10:5006/docs]=])
translation(ws::SettingsEditor [=[请输入服务器、共享路径或 WebDAV 网址，例如 smb://192.168.1.10、smb://192.168.1.10/资料、https://192.168.1.10:5006/资料]=] [=[Enter a server, a share or a WebDAV address, for example smb://192.168.1.10, smb://192.168.1.10/docs or https://192.168.1.10:5006/docs]=] [=[Введите сервер, общую папку или адрес WebDAV, например smb://192.168.1.10, smb://192.168.1.10/docs или https://192.168.1.10:5006/docs]=])
translation(ws::SettingsEditor [=[没有安装 libsmbclient，打不开 SMB 共享。请从系统的软件源安装它（Debian、Ubuntu 的包名是 libsmbclient0，Fedora、Arch 分别是 libsmbclient、smbclient），再重新启动本程序。WebDAV 不受影响]=] [=[libsmbclient is not installed, so SMB shares cannot be opened. Install it from your distribution (libsmbclient0 on Debian and Ubuntu, libsmbclient on Fedora, smbclient on Arch) and restart. WebDAV is not affected]=] [=[Библиотека libsmbclient не установлена, папки SMB недоступны. Установите её из репозитория (libsmbclient0 в Debian и Ubuntu, libsmbclient в Fedora, smbclient в Arch) и перезапустите программу. WebDAV работает]=])
translation(ws::SettingsEditor [=[地址里不要写密码。请删掉它再添加，然后点“登录”输入]=] [=[Do not put a password in the address. Remove it, add the address, then click Sign in]=] [=[Не указывайте пароль в адресе. Удалите его, добавьте адрес и нажмите «Войти»]=])
translation(ws::SettingsEditor [=[离线：没有挂载，或服务器没有应答。恢复后自动核对]=] [=[Offline: not mounted, or the server does not answer. Checked again once it is back]=] [=[Не в сети: папка не подключена или сервер не отвечает. Проверка возобновится автоматически]=])
translation(SettingsWindow [=[网络]=] [=[Network]=] [=[Сеть]=])
translation(SettingsWindow [=[没有选择本机磁盘，只搜索你添加的网络位置]=] [=[No local drives selected. Only your network locations are searched]=] [=[Локальные диски не выбраны. Поиск только в сетевых расположениях]=])
translation(SettingsWindow [=[网络文件夹]=] [=[Network folders]=] [=[Сетевые папки]=])
translation(SettingsWindow [=[添加整台服务器（如 %1）、共享文件夹或 WebDAV 网址，和本机文件一起搜索。已经挂载好的网络目录请到“文件夹”页添加]=] [=[Add a whole server (such as %1), a share or a WebDAV address to search it with your local files. Add mounted network folders on the Folders page]=] [=[Добавьте сервер (например, %1), общую папку или адрес WebDAV для поиска вместе с локальными файлами. Подключённые папки добавляйте на странице «Папки»]=])
translation(SettingsWindow [=[粘贴 smb:// 地址、共享路径或 WebDAV 网址]=] [=[Paste an smb:// address, share path or WebDAV address]=] [=[Вставьте адрес smb://, путь к папке или адрес WebDAV]=])
translation(SettingsWindow [=[统一限制所有网络位置和本机文件夹的自动核对时段；时段外暂停后台核对与内容读取，已有结果照常可搜，下方各网络位置也可单独覆盖]=] [=[Limit when network locations and local folders are checked automatically. Outside these hours, background checks and content reading pause and existing results stay searchable. Each network location below can override this]=] [=[Ограничить время автоматической проверки сетевых расположений и локальных папок. В другое время проверка и чтение содержимого приостановлены, найденное остаётся доступным. Для каждого расположения ниже можно задать своё время]=])
translation(SettingsWindow [=[默认只收录文件名和文件夹名；打开“搜索文件内容”的，会在电脑空闲时读取文件内容。读取内容需要下载文件。服务器离线时，收录过的照样能搜到；恢复后自动更新。]=] [=[Only file and folder names are indexed by default. With “Search file contents” on, contents are read while the computer is idle, which downloads the files. Indexed items stay searchable while a server is offline and update once it is back.]=] [=[По умолчанию индексируются только имена. Если включён поиск по содержимому, файлы читаются во время простоя, для этого они загружаются. Когда сервер недоступен, найденное остаётся в поиске и обновится после восстановления.]=])
translation(ShareLogin [=[用户名（域账户写成 %1）]=] [=[User name (%1 for a domain account)]=] [=[Имя пользователя (%1 для домена)]=])
translation(ShareLogin [=[用户名]=] [=[User name]=] [=[Имя пользователя]=])
translation(ShareLogin [=[密码]=] [=[Password]=] [=[Пароль]=])
translation(ShareLogin [=[取消]=] [=[Cancel]=] [=[Отмена]=])
translation(ShareLogin [=[登录]=] [=[Sign in]=] [=[Войти]=])
translation(ShareLogin [=[记住我的凭据，保存到系统密钥环]=] [=[Remember my credentials in the system keyring]=] [=[Сохранить в системной связке ключей]=])
translation(ShareLogin [=[只在本次运行期间有效。]=] [=[Valid until this program exits.]=] [=[Действует до выхода из программы.]=])
translation(ShareLogin [=[没有可用的密钥服务。]=] [=[No keyring service is available.]=] [=[Служба связки ключей недоступна.]=])
translation(ShareLogin [=[输入服务器上的账户，例如 NAS 的用户名和密码。]=] [=[Enter an account on the server, such as your NAS user name and password.]=] [=[Введите учётную запись на сервере, например имя и пароль для NAS.]=])
translation(ShareLogin [=[用户名或密码不正确，请重新输入。]=] [=[The user name or password is incorrect. Try again.]=] [=[Неверное имя пользователя или пароль. Повторите попытку.]=])
translation(ShareLogin [=[这个地址没有加密，密码会以明文传送。服务器支持时请改用 https 地址。]=] [=[This address is not encrypted and the password is sent in plain text. Use an https address if the server supports it.]=] [=[Соединение не шифруется, пароль передаётся открытым текстом. Если сервер поддерживает https, используйте его.]=])
translation(ShareLogin [=[已登录，但没有保存密码：%1本次运行期间有效，下次启动需要重新登录。]=] [=[Signed in, but the password was not saved: %1 It stays valid until this program exits.]=] [=[Вход выполнен, но пароль не сохранён: %1 Он действует до выхода из программы.]=])
translation(ws::Launcher [=[没有能打开 %1 地址的程序，请安装支持它的文件管理器，或先在系统里挂载这个共享。]=] [=[No program opens %1 addresses. Install a file manager that does, or mount the share first.]=] [=[Нет программы для адресов %1. Установите подходящий файловый менеджер или подключите папку в системе.]=])
translation(ws::Launcher [=[没有能直接打开“%1”的程序]=] [=[No program can open “%1” directly]=] [=[Нет программы, которая откроет «%1» напрямую]=])
translation(ws::Launcher [=[点此下载到本机后打开。打开的是只读副本，改动不会写回服务器。]=] [=[Click to download and open it. This is a read-only copy, changes are not written back.]=] [=[Нажмите, чтобы загрузить и открыть. Это копия только для чтения, изменения не попадут на сервер.]=])
translation(ws::Launcher [=[没能下载“%1”（错误 %2），请检查网络和本机的剩余空间。]=] [=[Cannot download “%1” (error %2). Check the network and free disk space.]=] [=[Не удалось загрузить «%1» (ошибка %2). Проверьте сеть и свободное место.]=])
translation(ws::Launcher [=[没有能打开“%1”的程序]=] [=[No program can open “%1”]=] [=[Нет программы для открытия «%1»]=])
translation(ws::Launcher [=[服务器上的文件没有回收站，请在文件管理器里删除]=] [=[Files on a server have no trash. Delete them in your file manager.]=] [=[Для файлов на сервере нет корзины. Удалите их в файловом менеджере.]=])
translation(ws::Launcher [=[终端只能在本机路径里打开，请先在系统里挂载这个共享。]=] [=[A terminal needs a local path. Mount this share first.]=] [=[Терминалу нужен локальный путь. Сначала подключите эту папку.]=])
translation(ws::FilePreview [=[服务器上的文件夹，按回车打开]=] [=[Folder on a server. Press Enter to open]=] [=[Папка на сервере. Нажмите Enter, чтобы открыть]=])
translation(ws::FilePreview [=[文件超过 %1，不自动下载预览]=] [=[Larger than %1, not downloaded for preview]=] [=[Больше %1, для просмотра не загружается]=])
translation(ws::FilePreview [=[读不到服务器上的文件，请检查网络和登录状态（错误 %1）]=] [=[Cannot read the file on the server. Check the network and sign-in (error %1)]=] [=[Не удаётся прочитать файл на сервере. Проверьте сеть и вход (ошибка %1)]=])
translation(ws::App [=[这个账户没有权限访问，请换一个账户]=] [=[This account has no access. Use another one]=] [=[У этой учётной записи нет доступа. Используйте другую]=])
include("${port}/packaging/Translations.cmake")
foreach(lang IN ITEMS en ru)
    copy_source("i18n/linuxshun_${lang}.ts")
    adapt("</TS>" "${messages_${lang}}</TS>")
    set(catalog "${CMAKE_CURRENT_BINARY_DIR}/linux/linuxshun_${lang}")
    file(CONFIGURE OUTPUT "${catalog}.ts" CONTENT "${body}" @ONLY)
    add_custom_command(OUTPUT "${catalog}.qm" COMMAND "${repo}/build/deps/tools/usr/lib/qt6/bin/lrelease"
        "${catalog}.ts" -qm "${catalog}.qm" DEPENDS "${catalog}.ts" VERBATIM)
    list(APPEND catalogs "${catalog}.qm")
endforeach()
qt_add_resources(linuxshun translations PREFIX /i18n BASE "${CMAKE_CURRENT_BINARY_DIR}/linux" FILES ${catalogs})
include("${BRAND_DIR}/Tests.cmake")
