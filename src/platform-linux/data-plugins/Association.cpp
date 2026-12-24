#include "Association.h"
#include <QDir>
#include <QSaveFile>
#include <QLockFile>
#include <QStandardPaths>
#include <QProcess>
using namespace Qt::StringLiterals;
namespace ws::modelview {
namespace {
const QString desktop=u"org.linuxshun.models.desktop"_s;
const QStringList types{u"model/obj"_s,u"model/fbx"_s};
QString config(){return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)+u"/mimeapps.list"_s;}
QStringList read()
{
    QFile file(config());
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(file.readAll()).split(u'\n');
}
bool update(bool enable)
{
    QDir().mkpath(QFileInfo(config()).absolutePath());
    QLockFile lock(config()+u".linuxshun.lock"_s);
    if (!lock.tryLock() || QFileInfo(config()).isSymLink()) return false;
    auto lines=read();
    if (lines.isEmpty() && QFileInfo::exists(config())) return false;
    int header=lines.indexOf(u"[Default Applications]"_s);
    if (header<0) {
        if (!enable) return true;
        header=lines.size();lines.append(u"[Default Applications]"_s);
    }
    for (const auto& type:types) {
        int i=header+1;
        while (i<lines.size() && !lines[i].startsWith(u'[') && !lines[i].startsWith(type+u'=')) ++i;
        const bool existing=i<lines.size() && lines[i].startsWith(type+u'=');
        QStringList apps;
        if (existing) apps=lines.takeAt(i).section(u'=',1).split(u';',Qt::SkipEmptyParts);
        apps.removeAll(desktop);
        if (enable) apps.prepend(desktop);
        if (!apps.empty()) lines.insert(i,type+u'='+apps.join(u';')+u';');
    }
    QSaveFile file(config());
    auto bytes=lines.join(u'\n').toUtf8();
    return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
}
}
Association::Association(QString exe,QString classes,QString fileExts)
    :m_exe(std::move(exe)),m_classes(std::move(classes)),m_fileExts(std::move(fileExts)) {}
bool Association::isSet()const
{
    const auto lines=read();
    return std::ranges::all_of(types,[&](const auto& type){return std::ranges::any_of(lines,[&](auto& line){
        return line.startsWith(type+u'='+desktop+u';');
    });});
}
bool Association::set(const QString&)const {return update(true);}
void Association::clear()const{update(false);}
void Association::refresh(const QString&)const
{
    // .desktop 的 Exec 由安装器维护，不因再次启动覆盖用户的选择。
    if (isSet() && !QFileInfo::exists(m_exe)) clear();
}
}
