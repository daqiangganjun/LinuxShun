#pragma once
#include <QSet>
#include "PosixPath.h"
#include <QTemporaryFile>
#include <QTimer>

namespace ws::posix {
QString dataPath(const QString& file);
QByteArray identity(const QString& file);
QByteArray identity(int fd);

class Output : public QTemporaryFile {
public:
    explicit Output(const QString& name, bool index = true);
    bool open(OpenMode mode);
    bool commit();
    void cancelWriting() { close(); }
    QByteArray previous;
private:
    QString target;
    bool labelled;
};

// 值类型的历史对象复制时不能复制指向旧对象的回调。
struct Persistence {
    QByteArray baseline;
    QSet<QString> removed;
    bool pending = false;
    bool failed = false;
    std::unique_ptr<QTimer> timer;
    Persistence() = default;
    Persistence(const Persistence& other) : baseline(other.baseline), removed(other.removed), pending(other.pending), failed(other.failed) {}
    Persistence& operator=(const Persistence& other)
    {
        timer.reset();
        baseline = other.baseline;
        removed = other.removed;
        pending = other.pending;
        failed = other.failed;
        return *this;
    }
    void retry(std::function<void()> attempt);
    void loaded(const QFile& file, Read state);
};
}
