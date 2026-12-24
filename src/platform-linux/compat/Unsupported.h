#pragma once
#include <QDebug>
#include <QMutex>
#include <QSet>
inline void unsupported(const char* name)
{
    static QMutex lock;
    static QSet<QByteArray> reported;
    {
        QMutexLocker guard(&lock);
        if (reported.contains(name)) return;
        reported.insert(name);
    }
    qWarning("not implemented on Linux: %s", name);
}
