#include "ServiceMenus.h"
#include "Host.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

using namespace Qt::StringLiterals;
namespace ws::integration {
namespace {
const auto marker=QByteArrayLiteral("[Desktop Entry]\nType=Service\nX-LinuxShun-PluginMenu=1\n");
const auto archives=QStringList{u"zip"_s,u"rar"_s,u"7z"_s,u"tar"_s,u"gz"_s,u"xz"_s,u"bz2"_s,u"zst"_s};
QString escape(QString value)
{
    return value.replace(u'\n',u' ').replace(u'\r',u' ').replace(u'\\',u"\\\\"_s);
}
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
bool managed(const QString& file,QByteArray* data)
{
    const QFileInfo info(file);
    QFile existing(file);
    if (info.isSymLink() || !info.isFile() || info.size()>65536 || !existing.open(QIODevice::ReadOnly)) return false;
    *data=existing.readAll();
    return data->startsWith(marker);
}
}

bool archiveFile(const QString& path) { return archives.contains(QFileInfo(path).suffix().toLower()); }

bool updatePluginMenus(plugin::Host* host)
{
    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+u"/kio/servicemenus"_s);
    auto program=QCoreApplication::applicationFilePath();
    if (program.contains(u'\n') || program.contains(u'\r')) return false;
    auto quoted=program;
    for (const auto c:{u'\\',u'"',u'$',u'`'}) quoted.replace(c,u'\\'+QString(c));
    quoted=escape(quoted.replace(u'%',u"%%"_s));
    QMap<QString,QByteArray> wanted;
    auto add=[&](const QString& id,const QString& cmd,const QString& name,const QString& english,
                 const QStringList& mime,int limit) {
        static const QRegularExpression valid(u"^[A-Za-z0-9_.-]+$"_s);
        if (mime.isEmpty() || !valid.match(id).hasMatch() || !valid.match(cmd).hasMatch()) return;
        const auto action=u"linuxshun-plugin-"_s+id+u'-'+cmd;
        const auto body=u"MimeType=%1;\nActions=%2;\nX-KDE-Protocols=file\nX-KDE-Priority=TopLevel\n"
                        "X-KDE-MaxNumberOfUrls=%3\nTryExec=%4\n[Desktop Action %2]\nName=%5\nName[en]=%6\n"
                        "Icon=org.linuxshun.WinShun\nExec=\"%7\" --plugin-files %8/%9 %10\n"_s
            .arg(mime.join(u';'),action,QString::number(limit),escape(program),escape(name)+u"（LinuxShun）",
                 escape(english)+u" (LinuxShun)",quoted,id,cmd,limit==1?u"%f"_s:u"%F"_s);
        wanted.insert(action+u".desktop",marker+body.toUtf8());
    };
    if (host) {
        auto& catalog=host->catalog();
        for (const auto& e:catalog.entries()) {
            if (e.source!=plugin::Entry::Source::Bundled || !e.usable() || !catalog.enabled(e.id)) continue;
            for (const auto& cmd:e.manifest->commands) {
                for (const auto& trigger:cmd.triggers) {
                    if (trigger.kind!=plugin::Trigger::Kind::Files) continue;
                    if (!trigger.setting.isEmpty() && !host->pluginSettings(e.id).value(trigger.setting).toBool()) continue;
                    const auto title=trigger.title.zh.isEmpty()?cmd.title:trigger.title;
                    add(e.id,cmd.id,title.pick(u"zh"_s),title.pick(u"en"_s),types(trigger.extensions,trigger.fileKind),trigger.maxFiles);
                }
            }
            if (e.id==u"winshun.archive")
                add(e.id,u"find"_s,u"在压缩包内搜索"_s,u"Search inside archive"_s,types(archives,{}),1);
        }
    }
    if (!wanted.isEmpty() && !dir.mkpath(u"."_s)) return false;
    bool ok=true;
    const auto existing=dir.entryList({u"linuxshun-plugin-*.desktop"_s},QDir::Files|QDir::NoSymLinks);
    for (const auto& name:existing) {
        if (wanted.contains(name)) continue;
        auto path=dir.filePath(name);
        QByteArray bytes;
        if (managed(path,&bytes)) ok &= QFile::remove(path);
    }
    for (auto it=wanted.cbegin();it!=wanted.cend();++it) {
        const auto path=dir.filePath(it.key());
        QByteArray bytes;
        if (QFileInfo(path).isSymLink() || (QFileInfo::exists(path) && !managed(path,&bytes))) {ok=false;continue;}
        if (bytes==it.value()) continue;
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(it.value())!=it.value().size()
            || !file.setPermissions(QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner) || !file.commit()) ok=false;
    }
    return ok;
}
}
