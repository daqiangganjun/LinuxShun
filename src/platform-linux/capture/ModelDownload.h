#pragma once

#include "platform/Http.h"
#include "Download.h"
#include <QEventLoop>
#include <QFileInfo>
#include <QDir>
#include <unistd.h>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QUrl>
#include <QTimer>
#include <QTemporaryDir>
#include <QSaveFile>
#include <QCryptographicHash>
#include <atomic>
#include <fcntl.h>
#include <sys/stat.h>

namespace ws::models {
using namespace Qt::StringLiterals;

inline bool ownedFolder(const QString& folder)
{
    const QFileInfo info(folder);
    return info.isDir() && !info.isSymLink() && info.ownerId() == geteuid()
        && info.canonicalFilePath() == QDir::cleanPath(info.absoluteFilePath());
}

inline bool removeFiles(const QString& folder, const QStringList& files)
{
    if (!ownedFolder(folder))
        return false;
    const QDir dir(folder);
    QFile::remove(dir.filePath(u".ready"_s));
    for (const auto& file : files)
        QFile::remove(dir.filePath(file));
    return QDir().rmdir(folder);
}

// 同一文件系统内一次交换。失败时旧目录没有离开过安装位置。
inline bool publish(QTemporaryDir& staged, const QString& to, const QStringList& files, const std::atomic_bool& cancel)
{
    const QFileInfo target(to);
    if (cancel.load() || !ownedFolder(staged.path()) || target.isSymLink()
        || target.absolutePath() != QFileInfo(staged.path()).absolutePath())
        return false;
    const bool replace = target.exists();
    if (replace) {
        if (!ownedFolder(to))
            return false;
        for (const auto& entry : QDir(to).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
            if (entry.isSymLink() || !entry.isFile() || (entry.fileName() != u".ready" && !files.contains(entry.fileName())))
                return false;
    }
    if (renameat2(AT_FDCWD, QFile::encodeName(staged.path()).constData(), AT_FDCWD, QFile::encodeName(to).constData(),
            replace ? RENAME_EXCHANGE : RENAME_NOREPLACE) != 0)
        return false;
    staged.setAutoRemove(false);
    if (replace && !removeFiles(staged.path(), files))
        qWarning("Model replacement kept unrecognized files in previous folder");
    return true;
}

class Parts {
    QString folder;
public:
    explicit Parts(const QString& root)
    {
        const auto cache = root + u"/.verified"_s;
        if (ownedFolder(root) && (QDir(root).mkdir(u".verified"_s) || ownedFolder(cache)))
            folder = cache;
    }
    QString path(const QByteArray& hash) const
    {
        if (folder.isEmpty() || !ownedFolder(folder) || hash.size() != 64 || QByteArray::fromHex(hash).toHex() != hash)
            return {};
        return folder + u'/' + QString::fromLatin1(hash);
    }
    QByteArray read(const QByteArray& hash, qint64 size) const
    {
        QFile file(path(hash));
        if (file.fileName().isEmpty() || QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly) || file.size() != size)
            return {};
        auto bytes = file.read(size);
        return bytes.size() == size && QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() == hash
            ? bytes : QByteArray();
    }
    void save(const QByteArray& hash, const QByteArray& bytes) const
    {
        const auto destination = path(hash);
        if (destination.isEmpty() || QFileInfo::exists(destination) || QFileInfo(destination).isSymLink())
            return;
        QSaveFile file(destination);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
            qWarning("Failed to cache verified model part");
    }
    void clear(const QByteArray& hash) const
    {
        const auto name = path(hash);
        if (!name.isEmpty() && !QFileInfo(name).isSymLink())
            QFile::remove(name);
    }
};

inline bool allowed(const QUrl& url)
{
    if (url.scheme() != u"https" || !url.userInfo().isEmpty())
        return false;
    const auto host = url.host();
    for (auto domain : {u"github.com", u"githubusercontent.com", u"modelscope.cn", u"modelscope.net",
             u"aliyuncs.com", u"hf-mirror.com", u"huggingface.co", u"hf.co"})
        if (host == domain || host.endsWith(u"."_s + QString(domain)))
            return true;
    return false;
}

inline void proxy(QNetworkAccessManager& manager)
{
    const QUrl url(qEnvironmentVariable("https_proxy", qEnvironmentVariable("HTTPS_PROXY")));
    if (url.scheme() == u"http" && !url.host().isEmpty())
        manager.setProxy(QNetworkProxy(QNetworkProxy::HttpProxy, url.host(), url.port(80), url.userName(), url.password()));
}

inline http::Response transfer(QUrl url, qint64 offset, qint64 limit, const http::Sink& sink, bool loopback = false, const std::atomic_bool* cancel = nullptr)
{
    QNetworkAccessManager manager;
    if (!loopback)
        proxy(manager);
    for (int redirects = 0; redirects < 6 && (loopback ? url.host() == u"127.0.0.1" : allowed(url)); ++redirects) {
        if (cancel && cancel->load()) return {0, {}, 1};
        QNetworkRequest request(url);
        request.setTransferTimeout(20000);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        if (offset)
            request.setRawHeader("Range", "bytes=" + QByteArray::number(offset) + '-');
        auto* reply = manager.get(request);
        reply->setReadBufferSize(256 * 1024);
        QEventLoop loop;
        QTimer stop;
        if (cancel) {
            QObject::connect(&stop, &QTimer::timeout, &loop, [reply, cancel] { if (cancel->load()) reply->abort(); });
            stop.start(15);
        }
        qint64 received = 0;
        bool failed = false;
        const auto status = [&] { return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(); };
        const auto read = [&] {
            while (!failed && reply->bytesAvailable()) {
                const QByteArray bytes = reply->read(256 * 1024);
                if (status() != (offset ? 206 : 200))
                    continue;
                received += bytes.size();
                if (received > limit || !sink(bytes.constData(), bytes.size())) {
                    failed = true;
                    reply->abort();
                }
            }
        };
        QObject::connect(reply, &QIODevice::readyRead, &loop, read);
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        if (!reply->isFinished())
            loop.exec();
        read();
        const auto redirect = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (!failed && !redirect.isEmpty() && status() >= 300 && status() < 400) {
            url = url.resolved(redirect);
            continue;
        }
        if (failed || reply->error()) {
            qWarning() << "Model transfer failed:" << url.host() << status() << int(reply->error());
            return {0, {}, static_cast<unsigned long>(reply->error()) + 1};
        }
        return {status()};
    }
    qWarning() << "Model download host rejected:" << url.host();
    return {0, {}, 1};
}

inline download::Fetched get(const QString& url, qint64 limit, const download::Progress& progress, bool loopback, const std::atomic_bool* cancel = nullptr)
{
    QByteArray data;
    auto response = transfer(QUrl(url), 0, limit, [&](const char* part, qsizetype size) {
        data.append(part, size);
        return !progress || progress(data.size());
    }, loopback, cancel);
    return {response.status, std::move(data), response.error};
}

inline download::Fetcher fetcher(const std::shared_ptr<std::atomic_bool>& cancel)
{
    return [cancel](const QString& url, qint64 limit, const download::Progress& progress) {
        return get(url, limit, progress, false, cancel.get());
    };
}
}
