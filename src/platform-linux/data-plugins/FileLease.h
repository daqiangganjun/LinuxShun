#pragma once
#include <QFile>
#include <sys/file.h>
class FileHold {
    QFile file;
public:
    explicit FileHold(const QString& path):file(path)
    {
        if (file.open(QIODevice::ReadOnly) && ::flock(file.handle(),LOCK_EX|LOCK_NB)) file.close();
    }
    bool held() const { return file.isOpen(); }
    void let(){ file.close(); }
};
