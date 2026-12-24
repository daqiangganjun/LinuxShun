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

macro(save_qml)
    get_filename_component(name "${source}" NAME)
    set(output "${CMAKE_CURRENT_BINARY_DIR}/linux/${name}")
    file(CONFIGURE OUTPUT "${output}" CONTENT "${body}" @ONLY)
    list(REMOVE_ITEM qml_files "${source}")
    list(APPEND qml_files "${output}")
endmacro()

copy_source(SettingsEditor.cpp)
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
#include <KGlobalAccel>]=])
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
        if (!KGlobalAccel::isGlobalShortcutAvailable(QKeySequence(key)))]=])
adapt([=[list.insert(list.size() - 1, QVariantMap]=] [=[list.append(QVariantMap]=])
adapt("%1（没找到，现在开命令提示符）" "%1（未安装，请重新选择）")
adapt([=[QString SettingsEditor::pickClipboardBackup()
{]=] [=[QString SettingsEditor::pickClipboardBackup()
{
    unsupported("SettingsEditor::pickClipboardBackup");
    setClipboardBackupDone(tr("Linux 版暂不支持还原剪贴板历史。"));
    return {};]=])
adapt([=[void SettingsEditor::restoreClipboard(const QString& path)
{]=] [=[void SettingsEditor::restoreClipboard(const QString& path)
{
    unsupported("SettingsEditor::restoreClipboard");
    setClipboardBackupDone(tr("Linux 版暂不支持还原剪贴板历史。"));
    return;]=])
adapt("m_settings.usageReport = on;" "m_settings.usageReport = false;")
adapt("if (m_settings.usageReport == on)" "if (!m_settings.usageReport)")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/linux/SettingsEditor.cpp" CONTENT "${body}" @ONLY)

copy_source(qml/SettingsWindow.qml)
foreach(method IN ITEMS chooseIndexFolder resetIndexFolder)
    adapt("enabled: !indexFolderRow.moving\n                        onClicked: window.editor.${method}()"
          "enabled: false\n                        onClicked: window.editor.${method}()")
endforeach()
adapt("；可以移到其他内置硬盘" "")
# 挂载选择使用与索引相同的快照。
adapt("索引所有固定磁盘上的文件" "索引选中的磁盘，按下方选项包含移动盘")
adapt("没有索引服务、也没有以管理员身份运行时只索引选中的文件夹，否则索引整个磁盘" "自动模式默认索引主目录，可在下方增减文件夹")
adapt("在“全部”里列出 Windows 设置页、控制面板和系统开关（如“关蓝牙”“音量 30”）；关掉后只找文件和内容" "在“全部”里列出 KDE 系统设置页，关掉后只找文件和内容")
adapt("enabled: !indexFolderRow.moving" "enabled: !indexFolderRow.moving && window.editor.indexFolder.startsWith(\"/\")")

adapt("value: window.visible && !window.searching && window.currentPage === window.pluginsPage && window.currentTab === 1" "value: false")
adapt("onTriggered: window.editor.plugins.gallery.readList()" "onTriggered: stop()")
adapt("id: pluginGallerySection\n" "id: pluginGallerySection\n                enabled: false\n                note: qsTr(\"Linux 插件沙箱尚未移植，仅支持随包截图插件。\")\n")
adapt("id: pluginDevSection\n" "id: pluginDevSection\n                enabled: false\n                note: qsTr(\"Linux 插件沙箱尚未移植，仅支持随包截图插件。\")\n")
adapt([=[title: qsTr("备份插件的密码和密钥")]=] [=[title: window.backup.walletProblem.length ? qsTr("本次会话只备份普通设置") : qsTr("备份插件的密码和密钥")]=])
adapt("description: window.backup.sealing" "description: window.backup.walletProblem.length ? window.backup.walletProblem : window.backup.sealing")
adapt("checked: window.backup.sealing || sealRow.editing" "checked: window.backup.walletProblem.length ? window.backup.ordinaryOnly : window.backup.sealing || sealRow.editing")
adapt("if (on) {\n                                sealRow.editing = true" "if (window.backup.walletProblem.length) {\n                                window.backup.ordinaryOnly = on\n                            } else if (on) {\n                                sealRow.editing = true")
adapt("    id: window\n" "    id: window\n    property string linuxWriteError: \"\"\n")
adapt([=[objectName: "clipboardRestoreButton"
                        dpr: window.dpr
                        enabled: !clipBackupRow.busy]=] [=[objectName: "clipboardRestoreButton"
                        dpr: window.dpr
                        enabled: false]=])
adapt("把全部历史、分组、备注和图片存成一个 ZIP 文件；换电脑或重装系统后从它还原" "可备份历史、分组、备注和图片，Linux 版暂不支持还原剪贴板历史。")
adapt("d3d11" "opengl")
adapt("登录 Windows 后在后台运行" "登录桌面后在后台运行")
adapt("检查更新和匿名统计都不发送文件、剪贴板或任何个人信息。" "仅检查 LinuxShun 的 GitHub Release，不发送本机信息。")
adapt([=[note: qsTr("仅检查 LinuxShun 的 GitHub Release，不发送本机信息。")]=]
    [=[note: window.linuxWriteError || qsTr("仅检查 LinuxShun 的 GitHub Release，不发送本机信息。")]=])
adapt("检查 Win顺 更新访问 lcstp.com，只发送 Windows 版本和安装方式；检查插件更新从 GitHub 或镜像下载插件库列表。" "向 GitHub 查询 LinuxShun 的最新版本。此版本不自动下载或安装。")
adapt("每天最多一次，只发送电脑标识的单向哈希（不能还原）、版本号和 Windows 版本。" "Linux 版暂不发送统计。")
adapt("每天最多一次告诉 lcstp.com 这台电脑在用 Win顺，用来统计用户数" "Linux 版暂不发送统计。")
adapt("checked: window.editor.usageReport" "checked: false")
adapt("onToggled: (on) => window.editor.usageReport = on" "enabled: false\n                        objectName: \"linuxStatistics\"")
adapt("checked: window.editor.pluginAutoUpdate" "checked: false")
adapt("onToggled: (on) => window.editor.pluginAutoUpdate = on" "enabled: false")
adapt("不要新权限的插件更新自动装上，Win顺 更新时一起更新；正在用的插件，等你离开电脑时再换" "Linux 版暂不支持自动更新插件。")
adapt([=[: window.updater.available ? qsTr("有新版本 %1").arg(window.updater.availableVersion)
                               : window.updater.problem.length > 0 ? window.updater.problem]=]
    [=[: window.updater.problem.length > 0 ? window.updater.problem
                               : window.updater.available ? qsTr("有新版本 %1").arg(window.updater.availableVersion)]=])
adapt("!isNaN(window.updater.lastChecked.getTime())" "window.updater.noReleases ? qsTr(\"还没有发布版本\")\n                               : !isNaN(window.updater.lastChecked.getTime())")
adapt("管理员或部分输入法窗口中需要 Win顺 服务支持" "由 KDE 全局快捷键服务处理。")
foreach(title IN ITEMS "任务栏入口" "系统搜索接管" "文件管理器整合" "文件夹快捷菜单" "对话框联动" "索引引擎与服务"
        "用哪个 %1" "玩游戏时不响应双击 %1" "任何程序全屏时都不响应双击 %1" "在这些程序里不响应双击 %1"
        "列出已打开的窗口" "默认使用系统右键菜单" "在资源管理器里按空格预览" "记住以管理员身份运行"
        "用 Win+V 打开，代替 Windows 自带的剪贴板" "粘贴到以管理员身份运行的程序" "导入剪贴板历史" "双击按键打开"
        "诊断日志" "已不存在的文件记录" "网络与 WSL 文件夹" "复制提示音" "记录图片" "记录截图" "记录浏览器无痕窗口里的复制" "不记录这些程序复制的内容"
        "默认粘贴为纯文本" "用模拟键盘逐字输入粘贴文字" "粘贴为纯文本的快捷键" "按住连按快捷键，松开粘贴" "用 Shift+Insert 粘贴的程序"
        "不打开面板直接粘贴" "单条内容的快捷键" "其他功能的快捷键" "任务栏图标" "任务栏搜索框里的常用应用" "透明效果")
    adapt("title: qsTr(\"${title}\")" "linuxUnavailable: true\n                    enabled: false\n                    title: qsTr(\"${title}\")")
endforeach()
adapt([=[SettingsLinkRow { // GitHub #637
                    linuxUnavailable: true]=] [=[SettingsLinkRow { // GitHub #637]=])
adapt([=[destination: window.editor.spacePreview ? qsTr("已开启") : qsTr("去开启")]=] [=[destination: qsTr("Linux 版暂不支持此功能。")]=])
save_qml()
copy_source(qml/FavoritesSection.qml)
adapt("section.favorites.remove(removed)" "section.favorites.removeStable(favRow.modelData.path)")
save_qml()
copy_source(qml/PluginsSection.qml)
adapt("id: addButton\n" "id: addButton\n            enabled: false\n")
adapt("id: dropArea\n" "id: dropArea\n                    enabled: false\n")
adapt("id: builtinRow\n" "id: builtinRow\n        enabled: false\n        linuxUnavailable: true\n")
adapt("title: qsTr(\"开发者模式\")" "enabled: false\n        linuxUnavailable: true\n        title: qsTr(\"开发者模式\")")
adapt("description: pluginsSection.plugins.count > 0" "description: qsTr(\"Linux 插件沙箱尚未移植，仅支持随包截图插件。\") + (pluginsSection.plugins.count > 0")
adapt("还没有插件：点“添加插件”，或把插件文件夹、.zip / .wsplugin 拖到这里\")" "未找到随包插件。\"))")
adapt("把插件文件夹或 .zip / .wsplugin 拖到这一页也能安装。" "Linux 插件沙箱尚未移植，仅支持随包截图插件。")
save_qml()
copy_source(qml/SettingRow.qml)
adapt("    id: row\n" "    id: row\n    property bool linuxUnavailable: false\n")
adapt("text: row.found ? row.hit.description : row.description" [=[text: row.linuxUnavailable ? qsTr("Linux 版暂不支持此功能。") : row.found ? row.hit.description : row.description]=])
save_qml()
copy_source(qml/SettingsSection.qml)
adapt("    id: section\n" "    id: section\n    property bool linuxUnavailable: false\n")
adapt("visible: section.note.length > 0" "visible: section.linuxUnavailable || section.note.length > 0")
adapt("text: section.note" [=[text: section.linuxUnavailable ? qsTr("Linux 版暂不支持此功能。") : section.note]=])
save_qml()
copy_source(qml/HealthPage.qml)
adapt("onClicked: healthPage.editor.giveMemoryBack()" "enabled: false")
adapt("healthPage.monitor.watching: healthPage.shown" "target: healthPage.monitor\n        property: \"watching\"\n        value: healthPage.shown")
adapt("正在读取内存占用…" "Linux 版暂不支持此诊断。")
save_qml()
copy_source(qml/GleaningPage.qml)
adapt("        updater.fetchUserCounts();" "")
save_qml()
copy_source(qml/UpdateDialog.qml)
adapt("Text.MarkdownText" "Text.PlainText")
adapt([=[: qsTr("已经是最新版本")]=] [=[: dialog.updater.noReleases ? qsTr("还没有发布版本") : qsTr("已经是最新版本")]=])
adapt([=[: qsTr("Win顺 %1 是目前最新的版本。")]=] [=[: dialog.updater.noReleases ? "" : qsTr("Win顺 %1 是目前最新的版本。")]=])
adapt("你现在用的是 %1。下载并校验后自动安装并重新打开，设置和索引都会保留。" "当前版本为 %1。请前往 LinuxShun 的 GitHub Release 页面获取更新。")
adapt([=[dialog.updater.portable ? qsTr("下载并更新") : qsTr("下载并安装")]=] [=[qsTr("打开 Release 页面")]=])
adapt("readonly property bool newer: dialog.updater.available" "readonly property bool newer: dialog.updater.available && !dialog.updater.problem.length")
adapt("dialog.updater.install()" "dialog.updater.openDownloadPage()")
save_qml()

function(translation context zh en ru)
    foreach(lang IN ITEMS en ru)
        set(messages_${lang} "${messages_${lang}}<context><name>${context}</name><message><source>${zh}</source><translation>${${lang}}</translation></message></context>\n" PARENT_SCOPE)
    endforeach()
endfunction()
translation(ws::Launcher "此文件名无法原样复制为文字，请使用复制文件。" "This name cannot be copied as plain text. Copy the file instead." "Имя невозможно передать текстом. Скопируйте сам файл.")
translation(ws::App "（Linux 暂不支持）" " (Unavailable on Linux)" " (Недоступно в Linux)")
translation(ws::ResultModel "KDE 系统设置" "KDE System Settings" "Параметры системы KDE")
translation(SettingsWindow "索引选中的磁盘，按下方选项包含移动盘" "Index selected drives, including removable media if selected below" "Индексировать выбранные диски, включая отмеченные ниже съёмные носители")
translation(SettingsWindow "自动模式默认索引主目录，可在下方增减文件夹" "Automatic mode indexes only the folders listed below on selected drives" "Автоматически индексировать только папки из списка ниже на выбранных дисках")
translation(SettingsWindow "在“全部”里列出 KDE 系统设置页，关掉后只找文件和内容" "Include KDE System Settings pages in All" "Показывать параметры системы KDE во вкладке «Все»")
foreach(context IN ITEMS SettingsWindow PluginsSection ws::PluginSettings)
    translation(${context} "Linux 插件沙箱尚未移植，仅支持随包截图插件。" "Only the bundled capture plugin is available until sandboxing is supported on Linux." "Пока в Linux нет изоляции, доступен только встроенный плагин снимков.")
endforeach()
foreach(context IN ITEMS ws::FavoritesSettings ws::Launcher)
    translation(${context} "收藏夹未能保存，请检查磁盘空间和写入权限。" "Cannot save favorites. Check free space and write permissions." "Не удалось сохранить избранное. Проверьте место на диске и права на запись.")
endforeach()
translation(SettingsWindow "本次会话只备份普通设置" "Back up ordinary settings only for this session" "В этом сеансе сохранять только обычные настройки")
translation(SettingsWindow "登录桌面后在后台运行" "Run in the background at login" "Запускать в фоновом режиме при входе")
translation(SettingsWindow "仅检查 LinuxShun 的 GitHub Release，不发送本机信息。" "Only LinuxShun releases on GitHub are checked. No device information is sent." "Проверяются только выпуски LinuxShun на GitHub. Данные устройства не отправляются.")
translation(SettingsWindow "向 GitHub 查询 LinuxShun 的最新版本。此版本不自动下载或安装。" "Checks GitHub for LinuxShun releases. No automatic downloads or installation." "Проверка выпусков LinuxShun на GitHub без автоматической загрузки и установки.")
translation(SettingsWindow "Linux 版暂不发送统计。" "Statistics are currently disabled on Linux." "В Linux отправка статистики пока отключена.")
translation(SettingsWindow "Linux 版暂不支持自动更新插件。" "Automatic plugin updates are unavailable on Linux." "Автообновление плагинов в Linux пока недоступно.")
translation(SettingsWindow "由 KDE 全局快捷键服务处理。" "Handled by KDE global shortcuts." "Используются глобальные сочетания клавиш KDE.")
translation(ws::Launcher "文件索引暂不可用" "File index unavailable" "Индекс файлов недоступен")
translation(ws::App "文件索引暂不可用" "File index unavailable" "Индекс файлов недоступен")
foreach(context IN ITEMS SettingRow SettingsSection)
    translation(${context} "Linux 版暂不支持此功能。" "This feature is not yet available on Linux." "Эта функция пока недоступна в Linux.")
endforeach()
translation(HealthPage "Linux 版暂不支持此诊断。" "Diagnostics unavailable on Linux." "Диагностика недоступна в Linux.")
foreach(context IN ITEMS SettingsWindow UpdateDialog)
    translation(${context} "还没有发布版本" "No releases yet" "Выпусков пока нет")
endforeach()
translation(UpdateDialog "当前版本为 %1。请前往 LinuxShun 的 GitHub Release 页面获取更新。" "Current version: %1. Get updates from LinuxShun releases on GitHub." "Текущая версия: %1. Обновления доступны на странице выпусков LinuxShun на GitHub.")
translation(UpdateDialog "打开 Release 页面" "Open release page" "Открыть страницу выпуска")
translation(ws::Updater "GitHub 请求已达限额，请在 %1 后重试。" "GitHub rate limit reached. Try again after %1." "Достигнут лимит запросов GitHub. Повторите после %1.")
translation(ws::Updater "GitHub 发布信息格式错误" "Invalid GitHub release data" "Неверный формат данных о выпуске GitHub")
translation(ws::Updater "检查更新失败，请检查网络连接（HTTP %1，%2）。" "Check your connection (HTTP %1, %2)." "Проверьте подключение к сети (HTTP %1, %2).")
foreach(lang IN ITEMS en ru)
    copy_source("i18n/winshun_${lang}.ts")
    adapt("</TS>" "${messages_${lang}}</TS>")
    set(catalog "${CMAKE_CURRENT_BINARY_DIR}/linux/winshun_${lang}")
    file(CONFIGURE OUTPUT "${catalog}.ts" CONTENT "${body}" @ONLY)
    add_custom_command(OUTPUT "${catalog}.qm" COMMAND "${repo}/build/deps/tools/usr/lib/qt6/bin/lrelease"
        "${catalog}.ts" -qm "${catalog}.qm" DEPENDS "${catalog}.ts" VERBATIM)
    list(APPEND catalogs "${catalog}.qm")
endforeach()
qt_add_resources(WinShun translations PREFIX /i18n BASE "${CMAKE_CURRENT_BINARY_DIR}/linux" FILES ${catalogs})
