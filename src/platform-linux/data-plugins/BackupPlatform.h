#pragma once
#include "Proxy.h"
#include <QHostInfo>
#include <QSaveFile>
#include <QDateTime>
#include <QDBusInterface>
#include <QCoreApplication>
#include <csignal>

inline SYSTEMTIME systemTime(QDateTime now)
{
    auto d=now.date();
    auto t=now.time();
    return {d.year(),d.month(),d.dayOfWeek(),d.day(),t.hour(),t.minute(),t.second(),0};
}
