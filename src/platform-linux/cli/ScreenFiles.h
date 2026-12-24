#pragma once
#include "BootTime.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTimer>
#include <algorithm>
#include <deque>
#include <memory>

namespace ws::mcp {
// 每次开启接口创建独立的文件清单。只移除本实例实际写出的文件。
class ScreenFiles {
    struct Item { QString path; qint64 size, used; };
    static constexpr qint64 bytesLimit=64LL<<20;
    static constexpr int countLimit=16;
    static constexpr qint64 readWindow=30'000, lifetime=600'000;
    std::deque<Item> files;
    qint64 total=0;
    QTimer sweep;
    std::unique_ptr<QTemporaryDir> history;
    const QString runtime=QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);

    bool dropFirst()
    {
        const auto& item=files.front();
        if (!QFile::remove(item.path) && QFileInfo::exists(item.path)) return false;
        total-=item.size;
        files.pop_front();
        return true;
    }
    bool reserve(qint64 size)
    {
        const auto now=bootMillis();
        if (size<=0 || size>bytesLimit || now<0) return false;
        while (files.size()>=countLimit || total>bytesLimit-size) {
            if (now-files.front().used<readWindow || !dropFirst()) return false;
        }
        return true;
    }
    QString remember(const QString& path,qint64 size)
    {
        files.push_back({path,size,bootMillis()});
        total+=size;
        return path;
    }
public:
    quint64 generation=0;
    ScreenFiles()
    {
        QObject::connect(&sweep,&QTimer::timeout,&sweep,[this] {
            const auto now=bootMillis();
            while (!files.empty() && now-files.front().used>=lifetime)
                if (!dropFirst()) break;
        });
        sweep.start(30'000);
    }
    ~ScreenFiles()
    {
        for (const auto& item:files)
            if (!QFile::remove(item.path) && QFileInfo::exists(item.path)) qWarning("Cannot remove MCP screenshot");
        if (history && history->isValid()) QDir().rmdir(history->path());
    }
    QString save(const QByteArray& png)
    {
        if (runtime.isEmpty() || !reserve(png.size())) return {};
        QTemporaryFile file(runtime+QStringLiteral("/linuxshun-XXXXXX.png"));
        if (!file.open() || file.write(png)!=png.size() || !file.flush()) return {};
        const auto path=file.fileName();
        if (path.isEmpty()) return {};
        file.setAutoRemove(false);
        return remember(path,png.size());
    }
    QString copy(qint64 id,const QString& source,QString folder)
    {
        if (folder.isEmpty()) {
            if (runtime.isEmpty()) return {};
            if (!history) {
                history=std::make_unique<QTemporaryDir>(runtime+QStringLiteral("/linuxshun-history-XXXXXX"));
                history->setAutoRemove(false);
            }
            if (!history->isValid()) return {};
            folder=history->path();
        } else if (!QDir().mkpath(folder)) return {};
        const auto path=QDir(folder).filePath(QString::number(id)+u'.'+QFileInfo(source).suffix());
        const auto size=QFileInfo(source).size();
        auto it=std::ranges::find(files,path,&Item::path);
        if (it!=files.end()) {
            if (it->size!=size || !QFileInfo::exists(path)) return {};
            total-=it->size;
            files.erase(it);
            return remember(path,size);
        }
        if (!reserve(size)) return {};
        QFile in(source),out(path);
        if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::NewOnly|QIODevice::WriteOnly,QFile::ReadOwner|QFile::WriteOwner))
            return {};
        while (out.pos()<size) {
            const auto data=in.read(std::min<qint64>(65536,size-out.pos()));
            if (data.isEmpty() || out.write(data)!=data.size()) { out.remove(); return {}; }
        }
        if (!out.flush() || in.size()!=size) { out.remove(); return {}; }
        return remember(path,size);
    }
};
}
