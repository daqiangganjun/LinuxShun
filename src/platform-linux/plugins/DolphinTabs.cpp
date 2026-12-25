#include "DolphinTabs.h"
#include "Unsupported.h"
#include <QDBusConnectionInterface>
#include <QDir>
#include <QProcess>
#include <QStandardPaths>
#include <QFileInfo>
using namespace Qt::StringLiterals;

namespace tabs {
namespace {
const auto mergeKey=u"OpenExternallyCalledFolderInNewTab"_s;
const auto sessionKey=u"RememberOpenedTabs"_s;
const auto absent=u"__none__"_s;
QString config(const QString& key,QString value={})
{
    const auto rc=QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)+u"/dolphinrc";
    if (QFileInfo(rc).isSymLink()) return {};
    QStringList args{u"--file"_s,rc,u"--group"_s,u"General"_s,u"--key"_s,key};
    if (value.isEmpty()) args<<u"--default"_s<<absent;
    else {
        args<<u"--notify"_s;
        if (value==absent) args<<u"--delete"_s;
        else args<<value;
    }
    QProcess process;
    process.start(value.isEmpty()?u"/usr/bin/kreadconfig6"_s:u"/usr/bin/kwriteconfig6"_s,args);
    if (!process.waitForFinished(500) || process.exitCode() || process.exitStatus()!=QProcess::NormalExit) {
        qWarning("Dolphin configuration command failed");
        return {};
    }
    return value.isEmpty()?QString::fromUtf8(process.readAllStandardOutput()).trimmed():value;
}
}
DolphinTabs::DolphinTabs(const QString& dir)
    : journal(QDir(dir).filePath(u"dolphin.ini"_s),QSettings::IniFormat)
{
    unsupported("Dolphin chooses tab target, reuses URLs and handles local shortcuts");
    unsupported("Dolphin cannot select a new window by caller");
}
DolphinTabs::~DolphinTabs()
{
    release(sessionKey);
    release(mergeKey);
}
bool DolphinTabs::paused() const { return journal.value(u"paused"_s).toBool(); }

bool DolphinTabs::change(const QString& key,const QString& value)
{
    auto current=config(key);
    if (current.isEmpty()) return false;
    const auto written=key+u"/written";
    if (current==value) return true;
    if (journal.value(written).toString()!=current) journal.setValue(key+u"/before",current);
    journal.setValue(written,value);
    journal.sync();
    return journal.status()==QSettings::NoError && !config(key,value).isEmpty() && config(key)==value;
}
void DolphinTabs::release(const QString& key)
{
    const auto written=journal.value(key+u"/written").toString();
    if (written.isEmpty()) return;
    const auto current=config(key);
    if (current.isEmpty()) return;
    // 用户在 Dolphin 中又改过的选项不覆盖。
    if (current==written && config(key,journal.value(key+u"/before").toString()).isEmpty()) return;
    journal.remove(key);
    journal.sync();
}
bool DolphinTabs::configure()
{
    problem.clear();
    if (QStandardPaths::findExecutable(u"dolphin"_s).isEmpty()) {
        problem=chinese?u"请先安装 Dolphin 文件管理器"_s:u"Install Dolphin file manager"_s;
        return false;
    }
    if (!QFileInfo::exists(u"/usr/bin/kreadconfig6"_s) || !QFileInfo::exists(u"/usr/bin/kwriteconfig6"_s)) {
        problem=chinese?u"需要 KDE 的配置工具，请安装 libkf6config-bin"_s:u"Needs the KDE configuration tools. Install libkf6config-bin"_s;
        return false;
    }
    if (!remember) release(sessionKey);
    if (!change(mergeKey,merge && !paused()?u"true"_s:u"false"_s) || (remember && !change(sessionKey,u"true"_s))) {
        problem=chinese?u"请检查 dolphinrc 的写入权限"_s:
            u"Check write access to dolphinrc"_s;
        return false;
    }
    return true;
}
bool DolphinTabs::pause(bool on)
{
    journal.setValue(u"paused"_s,on);
    journal.sync();
    if (configure()) return true;
    journal.setValue(u"paused"_s,!on);
    return false;
}
void DolphinTabs::apply(Settings s,bool reopen,bool login,bool startup,bool zh)
{
    merge=s.merge;
    remember=reopen || login;
    chinese=zh;
    if (!configure()) return;
    const auto id=qEnvironmentVariable("XDG_SESSION_ID");
    const auto previous=journal.value(u"session"_s).toString();
    if (startup && !id.isEmpty()) {
        journal.setValue(u"session"_s,id);
        if (login && !previous.isEmpty() && previous!=id && canRestore() && !restore())
            problem=zh?u"无法启动 Dolphin 恢复会话"_s:u"Cannot start Dolphin to restore tabs"_s;
    }
}
bool DolphinTabs::canRestore() const
{
    auto* bus=QDBusConnection::sessionBus().interface();
    if (!bus) return false;
    const auto names=bus->registeredServiceNames();
    if (!names.isValid()) return false;
    for (auto& name:names.value()) if (name.startsWith(u"org.kde.dolphin-")) return false;
    const QDir sessions(QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)+u"/session");
    return config(sessionKey)!=u"false" && !sessions.entryList({u"dolphin_dolphin_dolphin*"_s},QDir::Files).isEmpty();
}
bool DolphinTabs::restore()
{
    return canRestore() && QProcess::startDetached(u"/usr/bin/dolphin"_s,{});
}
}
