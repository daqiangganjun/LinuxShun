#pragma once
#include <QDBusUnixFileDescriptor>
#include <QString>
namespace ws {
class Inhibitor {
public:
    bool hold(const QString& what);
    bool holdScreen(bool on);
    ~Inhibitor();
private:
    QDBusUnixFileDescriptor fd;
    uint cookie = 0;
};
QString powerCommand(const QString& action);
}
