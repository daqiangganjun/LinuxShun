#include "Registry.h"

#include <QCoreApplication>

using namespace Qt::StringLiterals;
namespace ws::access {
namespace {
using P = plugin::Permission;
constexpr Access kTable[] {
    {P::FilesRead, Level::Sensitive, false, nullptr,
        QT_TRANSLATE_NOOP("Access", "读你的文件"),
        QT_TRANSLATE_NOOP("Access", "你的文件里的内容和名字"),
        QT_TRANSLATE_NOOP("Access", "读取文件")},
    {P::FilesWrite, Level::Dangerous, false, nullptr,
        QT_TRANSLATE_NOOP("Access", "改你的文件"),
        QT_TRANSLATE_NOOP("Access", "你的文件里的内容和名字"),
        QT_TRANSLATE_NOOP("Access", "新建、改写和删除文件")},
    {P::Processes, Level::Dangerous, false, nullptr,
        QT_TRANSLATE_NOOP("Access", "运行程序和命令"),
        QT_TRANSLATE_NOOP("Access", "它启动的程序给出的结果"),
        QT_TRANSLATE_NOOP("Access", "运行程序和命令，打开文件和非网页链接")},
    {P::ClipboardRead, Level::Sensitive, false, "clipboard",
        QT_TRANSLATE_NOOP("Access", "读剪贴板"),
        QT_TRANSLATE_NOOP("Access", "你复制过的文字、图片和文件名"),
        QT_TRANSLATE_NOOP("Access", "读取剪贴板和剪贴板历史")},
    {P::ClipboardWrite, Level::Normal, false, "clipboard",
        QT_TRANSLATE_NOOP("Access", "写剪贴板"),
        QT_TRANSLATE_NOOP("Access", "没有"),
        QT_TRANSLATE_NOOP("Access", "替换剪贴板里的内容")},
    {P::Ui, Level::Normal, false, "overlays",
        QT_TRANSLATE_NOOP("Access", "打开窗口"),
        QT_TRANSLATE_NOOP("Access", "你在它的窗口里输入的内容"),
        QT_TRANSLATE_NOOP("Access", "打开自己的窗口、切换前台")},
    {P::Network, Level::Sensitive, false, nullptr,
        QT_TRANSLATE_NOOP("Access", "联网"),
        QT_TRANSLATE_NOOP("Access", "网上取回的内容"),
        QT_TRANSLATE_NOOP("Access", "访问互联网和局域网，把它拿到的数据发出去")},
    {P::NetworkListen, Level::Sensitive, false, nullptr,
        QT_TRANSLATE_NOOP("Access", "接受网络连接"),
        QT_TRANSLATE_NOOP("Access", "别的设备发来的内容"),
        QT_TRANSLATE_NOOP("Access", "开端口，让局域网里的设备连进来")},
    {P::WinshunSearch, Level::Sensitive, true, nullptr,
        QT_TRANSLATE_NOOP("Access", "搜索文件"),
        QT_TRANSLATE_NOOP("Access", "索引里的文件名、路径和匹配的内容"),
        QT_TRANSLATE_NOOP("Access", "经 LinuxShun 搜索")},
    {P::WinshunOpen, Level::Normal, true, nullptr,
        QT_TRANSLATE_NOOP("Access", "打开文件和网址"),
        QT_TRANSLATE_NOOP("Access", "没有"),
        QT_TRANSLATE_NOOP("Access", "让 LinuxShun 打开文件和网址")},
    {P::WinshunHistory, Level::Sensitive, true, nullptr,
        QT_TRANSLATE_NOOP("Access", "读最近项目"),
        QT_TRANSLATE_NOOP("Access", "最近打开过的项目"),
        QT_TRANSLATE_NOOP("Access", "读取打开记录")},
    {P::WinshunContent, Level::Sensitive, true, nullptr,
        QT_TRANSLATE_NOOP("Access", "读文档文字"),
        QT_TRANSLATE_NOOP("Access", "从文档和文本文件里取出的文字"),
        QT_TRANSLATE_NOOP("Access", "经 LinuxShun 读取文件内容")},
    {P::Notifications, Level::Normal, true, nullptr,
        QT_TRANSLATE_NOOP("Access", "弹出通知"),
        QT_TRANSLATE_NOOP("Access", "没有"),
        QT_TRANSLATE_NOOP("Access", "弹出系统通知")},
    {P::SystemSettings, Level::Dangerous, false, "shell",
        QT_TRANSLATE_NOOP("Access", "更改系统设置"),
        QT_TRANSLATE_NOOP("Access", "主题、音量、无线网络等开关的当前状态"),
        QT_TRANSLATE_NOOP("Access", "更改这些系统设置")},
    {P::Elevated, Level::Dangerous, false, nullptr,
        QT_TRANSLATE_NOOP("Access", "管理员权限"),
        QT_TRANSLATE_NOOP("Access", "管理员能看到的一切"),
        QT_TRANSLATE_NOOP("Access", "以管理员身份运行")},
    {P::WinshunBackup, Level::Sensitive, true, nullptr,
        QT_TRANSLATE_NOOP("Access", "备份与恢复设置"),
        QT_TRANSLATE_NOOP("Access", "LinuxShun 的设置备份"),
        QT_TRANSLATE_NOOP("Access", "取得备份，并用备份恢复设置")},
    {P::SystemPower, Level::Sensitive, true, "shell",
        QT_TRANSLATE_NOOP("Access", "关机和重启"),
        QT_TRANSLATE_NOOP("Access", "没有"),
        QT_TRANSLATE_NOOP("Access", "关机、重启、睡眠")},
    {P::SelectionRead, Level::Sensitive, true, nullptr,
        QT_TRANSLATE_NOOP("Access", "读选中文字"),
        QT_TRANSLATE_NOOP("Access", "你在其他程序里选中的文字"),
        QT_TRANSLATE_NOOP("Access", "读取选中的文字")},
    {P::InputKeyboard, Level::Dangerous, true, "input",
        QT_TRANSLATE_NOOP("Access", "模拟按键"),
        QT_TRANSLATE_NOOP("Access", "没有，只能发送，读不到你的按键"),
        QT_TRANSLATE_NOOP("Access", "替你按键。能按键就能操作这台电脑，包括在终端里执行命令")},
    {P::InputPointer, Level::Dangerous, true, "input",
        QT_TRANSLATE_NOOP("Access", "模拟鼠标"),
        QT_TRANSLATE_NOOP("Access", "没有，只能发送，读不到你的操作"),
        QT_TRANSLATE_NOOP("Access", "替你移动和点击鼠标。能点击就能操作这台电脑")},
    {P::SystemInfo, Level::Normal, true, nullptr,
        QT_TRANSLATE_NOOP("Access", "查看系统信息"),
        QT_TRANSLATE_NOOP("Access", "发行版、内核、架构、桌面和版本、窗口与文件管理器、各接口能否使用；不含用户名、主机名和路径"),
        QT_TRANSLATE_NOOP("Access", "读取这些信息")},
};
QString tr(const char* text) { return QCoreApplication::translate("Access", text); }
}

std::span<const Access> table() { return kTable; }
const Access* find(plugin::Permission permission)
{
    for (const Access& entry : kTable)
        if (entry.permission == permission) return &entry;
    return nullptr;
}
QString name(plugin::Permission permission)
{
    const Access* entry = find(permission);
    return entry ? tr(entry->name) : plugin::permissionName(permission);
}
QString levelName(Level level)
{
    return level == Level::Dangerous ? QCoreApplication::translate("Access", "高危")
        : level == Level::Sensitive ? QCoreApplication::translate("Access", "敏感") : QCoreApplication::translate("Access", "普通");
}
QVariantMap row(plugin::Permission permission, bool enforced, const QString& note)
{
    const Access* entry = find(permission);
    const QString title = name(permission), data = entry ? tr(entry->data) : QString(), action = entry ? tr(entry->action) : QString();
    const Level level = entry ? entry->level : Level::Dangerous;
    return {{u"name"_s, plugin::permissionName(permission)}, {u"title"_s, title}, {u"data"_s, data}, {u"action"_s, action},
        {u"text"_s, QCoreApplication::translate("Access", "%1：%2。能拿到：%3").arg(title, action, data)},
        {u"level"_s, level == Level::Dangerous ? u"dangerous"_s : level == Level::Sensitive ? u"sensitive"_s : u"normal"_s},
        {u"enforced"_s, enforced}, {u"note"_s, note}};
}
}
