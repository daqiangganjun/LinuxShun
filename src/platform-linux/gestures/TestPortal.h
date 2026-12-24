#pragma once
#include "../RemoteInputFixture.h"
#include <atomic>

class Devices final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.kde.KWin.InputDeviceManager")
    Q_PROPERTY(QStringList devicesSysNames READ names)
public:
    std::atomic_bool ready=false;
    std::atomic_int checks=0;
    QStringList names(){++checks;return {ready?u"event73"_s:u"event72"_s};}
    void publish(bool on)
    {
        QMetaObject::invokeMethod(this,[this,on]{
            ready=on;
            if (on) emit deviceAdded(u"event73"_s);
            else emit deviceRemoved(u"event73"_s);
        },Qt::BlockingQueuedConnection);
    }
signals:
    void deviceAdded(QString);
    void deviceRemoved(QString);
};
class Power final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.linuxshun.TestPower")
public:
    QStringList received;
public slots:
    void Lock(){received<<u"lock"_s;}
    void ScreenOff(){received<<u"screenoff"_s;}
    void PowerOff(bool interactive){if (!interactive) received<<u"shutdown"_s;}
    void Reboot(bool interactive){if (!interactive) received<<u"restart"_s;}
    void Logout(){received<<u"signout"_s;}
    void Suspend(bool interactive){if (!interactive) received<<u"sleep"_s;}
};
