#pragma once
#include <QFile>

class FileHold {
public:
    explicit FileHold(const QString& path) : file(path), before(file.permissions()) { file.setPermissions({}); }
    ~FileHold() { let(); }
    bool held() const { return !QFile(file.fileName()).open(QIODevice::ReadOnly); }
    void let() { file.setPermissions(before); }
private:
    QFile file;
    QFileDevice::Permissions before;
};
