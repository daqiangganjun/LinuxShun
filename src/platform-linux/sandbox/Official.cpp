#include "Official.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <sys/stat.h>

using namespace Qt::StringLiterals;

namespace ws::plugin::official {
namespace {

constexpr qint64 kMaxList = 4 << 20;
constexpr auto kMarker = "LinuxShun-PluginDir=";

struct Signed {
    QByteArray list, signature;
};
QMutex lock;
QList<Signed> known; // 最近的几份，新的在前

QByteArray read(const QString& path, qint64 most)
{
    QFile file(path);
    if (QFileInfo(path).isSymLink() || !file.open(QIODevice::ReadOnly) || file.size() > most) return {};
    return file.readAll();
}

bool write(const QString& path, const QByteArray& bytes)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

// 按 stat 缓存，扫描和每次启动不必重读没动过的文件。ctime 改不回去。
QByteArray digest(const QString& path)
{
    struct stat st {};
    if (::lstat(QFile::encodeName(path).constData(), &st) || !S_ISREG(st.st_mode)) return {};
    const auto stamp = u"%1:%2:%3.%4:%5.%6"_s.arg(st.st_ino).arg(st.st_size).arg(st.st_mtim.tv_sec).arg(st.st_mtim.tv_nsec)
                           .arg(st.st_ctim.tv_sec).arg(st.st_ctim.tv_nsec);
    static QHash<QString, std::pair<QString, QByteArray>> cache;
    {
        const QMutexLocker guard(&lock);
        if (const auto found = cache.constFind(path); found != cache.cend() && found->first == stamp) return found->second;
    }
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) return {};
    const auto result = hash.result().toHex();
    const QMutexLocker guard(&lock);
    cache.insert(path, {stamp, result});
    return result;
}

// 列表里 id 这一项的逐文件哈希；签名对不上、没标官方或版本不同时为空。
QJsonObject filesOf(const Signed& record, const QString& id, const QString& version)
{
    if (record.list.isEmpty() || !signing::verify(record.list, record.signature, signing::indexKeys()).ok) return {};
    for (const auto value : QJsonDocument::fromJson(record.list).object().value(u"plugins"_s).toArray()) {
        const auto entry = value.toObject();
        if (entry.value(u"id"_s).toString() == id && entry.value(u"version"_s).toString() == version
            && entry.value(u"review"_s).toString() == u"official")
            return entry.value(u"files"_s).toObject();
    }
    return {};
}

QString versionIn(const QString& dir)
{
    return QJsonDocument::fromJson(read(dir + u"/plugin.json"_s, 1 << 20)).object().value(u"version"_s).toString();
}

bool matches(const QString& dir, const QJsonObject& files, QString* why)
{
    const auto fail = [&](const QString& text) { if (why) *why = text; return false; };
    if (files.isEmpty()) return fail(u"没有与它对应的签名记录"_s);
    int seen = 0;
    QDirIterator it(dir, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo info(it.next());
        const auto name = QDir(dir).relativeFilePath(info.filePath());
        if (info.isSymLink()) return fail(u"里面有符号链接 %1"_s.arg(name));
        if (info.isDir() || name == kList || name == kSignature) continue;
        const auto expected = files.value(name).toString();
        if (expected.isEmpty() || QString::fromLatin1(digest(info.filePath())) != expected) return fail(u"文件与签名列表不符：%1"_s.arg(name));
        ++seen;
    }
    return seen == files.size() || fail(u"缺少文件"_s);
}

void makeExecutable(const QString& dir, const QJsonObject& files)
{
    for (const auto& name : files.keys()) {
        QFile file(dir + u'/' + name);
        if (file.open(QIODevice::ReadOnly) && file.read(4) == "\x7f""ELF")
            file.setPermissions(file.permissions() | QFile::ExeOwner | QFile::ExeUser);
    }
}

// .desktop 里 Exec 参数的转义。
QString quoted(QString path)
{
    path.replace(u'\\', u"\\\\\\\\"_s);
    for (const auto c : u"\"`$"_s) path.replace(c, u"\\\\"_s + c);
    return path.replace(u'%', u"%%"_s);
}
}

void remember(const QByteArray& list, const QByteArray& signature)
{
    if (list.size() > kMaxList || !signing::verify(list, signature, signing::indexKeys()).ok) return;
    const QMutexLocker guard(&lock);
    known.removeIf([&](const Signed& s) { return s.list == list; });
    known.prepend({list, signature});
    if (known.size() > 4) known.removeLast();
}

bool attach(const QString& dir, const QString& id, const QString& package)
{
    const auto version = versionIn(dir);
    QList<Signed> candidates;
    {
        const QMutexLocker guard(&lock);
        candidates = known;
    }
    const auto beside = QFileInfo(package).absolutePath();
    candidates.prepend({read(beside + u"/index.json"_s, kMaxList), read(beside + u"/index.json.sig"_s, signing::kMaxSignatureBytes)});
    for (const auto& record : candidates) {
        const auto files = filesOf(record, id, version);
        QFile::remove(dir + u'/' + kList); // 包里自带的同名文件不算数
        QFile::remove(dir + u'/' + kSignature);
        if (!matches(dir, files, nullptr)) continue;
        if (!write(dir + u'/' + kList, record.list) || !write(dir + u'/' + kSignature, record.signature)) return false;
        makeExecutable(dir, files);
        return true;
    }
    return false;
}

bool verified(const QString& dir, const QString& id, QString* why)
{
    if (QFileInfo(dir).isSymLink()) {
        if (why) *why = u"插件目录是符号链接"_s;
        return false;
    }
    const Signed record {read(dir + u'/' + kList, kMaxList), read(dir + u'/' + kSignature, signing::kMaxSignatureBytes)};
    return matches(dir, filesOf(record, id, versionIn(dir)), why);
}

void syncDesktop(const QString& userDir, const QStringList& pluginDirs)
{
    const auto data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    struct Kind {
        QString from, to, suffix, refresh, refreshed;
    };
    const Kind kinds[] {{u"desktop"_s, data + u"/applications"_s, u".desktop"_s, u"update-desktop-database"_s, data + u"/applications"_s},
        {u"mime"_s, data + u"/mime/packages"_s, u".xml"_s, u"update-mime-database"_s, data + u"/mime"_s}};
    for (const auto& kind : kinds) {
        QHash<QString, QByteArray> wanted;
        for (const auto& dir : pluginDirs) {
            QDir from(dir + u'/' + kind.from);
            for (const auto& name : from.entryList({u"org.linuxshun.*"_s + kind.suffix}, QDir::Files | QDir::NoSymLinks)) {
                auto text = QString::fromUtf8(read(from.filePath(name), 1 << 16));
                const auto marker = QString::fromLatin1(kMarker) + dir;
                if (kind.from == u"desktop")
                    // KWin 按进程的实际路径对照 Exec。
                    text = text.replace(u"@dir@"_s, quoted(QFileInfo(dir).canonicalFilePath())) + u"X-"_s + marker + u'\n';
                else
                    text += u"<!-- "_s + marker + u" -->\n"_s;
                wanted.insert(name, text.toUtf8());
            }
        }
        bool changed = false;
        QDir to(kind.to);
        for (const auto& name : to.entryList({u"org.linuxshun.*"_s + kind.suffix}, QDir::Files | QDir::NoSymLinks)) {
            const auto text = read(to.filePath(name), 1 << 16);
            const auto at = text.indexOf(kMarker);
            if (at < 0 || wanted.contains(name)) continue;
            auto dir = text.mid(at + qsizetype(strlen(kMarker)));
            dir.truncate(dir.indexOf('\n'));
            if (dir.endsWith(" -->")) dir.chop(4);
            const auto owner = QString::fromUtf8(dir);
            // 别的资料目录装的插件还在时，它的入口不归这里清。
            if (owner.startsWith(userDir + u'/') || !QFileInfo::exists(owner)) changed |= QFile::remove(to.filePath(name));
        }
        for (auto it = wanted.cbegin(); it != wanted.cend(); ++it) {
            if (read(to.filePath(it.key()), 1 << 16) == it.value()) continue;
            changed |= QDir().mkpath(kind.to) && write(to.filePath(it.key()), it.value());
        }
        if (changed && !QStandardPaths::findExecutable(kind.refresh).isEmpty())
            QProcess::startDetached(kind.refresh, {kind.refreshed});
    }
}

} // namespace ws::plugin::official
