#include "ServiceMenus.h"
#include "Host.h"
#include "desktop/FileManager.h"
#include "desktop/Select.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QRegularExpression>

using namespace Qt::StringLiterals;
namespace ws::integration {
namespace {
const auto archives=QStringList{u"zip"_s,u"rar"_s,u"7z"_s,u"tar"_s,u"gz"_s,u"xz"_s,u"bz2"_s,u"zst"_s};
QStringList types(const QStringList& extensions, const QString& kind)
{
    if (extensions.isEmpty()) {
        if (kind==u"folder") return {u"inode/directory"_s};
        if (kind==u"any") return {u"application/octet-stream"_s,u"inode/directory"_s};
        return {u"application/octet-stream"_s};
    }
    QMimeDatabase db;
    QStringList result;
    for (const auto& ext:extensions) {
        if (ext==u"obj" || ext==u"fbx") result.append(u"model/"_s+ext);
        else for (const auto& mime:db.mimeTypesForFileName(u"item."_s+ext)) result.append(mime.name());
    }
    result.removeDuplicates();
    return result;
}
}

bool archiveFile(const QString& path) { return archives.contains(QFileInfo(path).suffix().toLower()); }

bool updatePluginMenus(plugin::Host* host, QList<desktop::MenuEntry> extra)
{
    auto& manager=desktop::get<desktop::FileManager>();
    if (!manager.support()) return true;
    const auto program=QCoreApplication::applicationFilePath();
    QList<desktop::MenuEntry> wanted=std::move(extra);
    auto add=[&](const QString& id,const QString& cmd,const QString& name,const QString& english,
                 const QStringList& mime,int limit) {
        static const QRegularExpression valid(u"^[A-Za-z0-9_.-]+$"_s);
        if (mime.isEmpty() || !valid.match(id).hasMatch() || !valid.match(cmd).hasMatch()) return;
        wanted.append({id+u'-'+cmd,name+u"（LinuxShun）",u"org.linuxshun.LinuxShun"_s,
                       {program,u"--plugin-files"_s,id+u'/'+cmd},mime,english+u" (LinuxShun)",limit});
    };
    if (host) {
        auto& catalog=host->catalog();
        for (const auto& e:catalog.entries()) {
            if (!e.trusted() || !e.usable() || !catalog.enabled(e.id)) continue;
            for (const auto& cmd:e.manifest->commands) {
                for (const auto& trigger:cmd.triggers) {
                    if (trigger.kind!=plugin::Trigger::Kind::Files) continue;
                    if (!trigger.setting.isEmpty() && !host->pluginSettings(e.id).value(trigger.setting).toBool()) continue;
                    const auto title=trigger.title.zh.isEmpty()?cmd.title:trigger.title;
                    add(e.id,cmd.id,title.pick(u"zh"_s),title.pick(u"en"_s),types(trigger.extensions,trigger.fileKind),trigger.maxFiles);
                }
            }
            if (e.id==u"linuxshun.archive")
                add(e.id,u"find"_s,u"在压缩包内搜索"_s,u"Search inside archive"_s,types(archives,{}),1);
        }
    }
    return manager.syncMenus(wanted);
}
}
