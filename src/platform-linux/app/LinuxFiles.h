#pragma once
#include "Unc.h"
#include <QDateTime>
#include <QString>

namespace ws {
inline bool isLocal(const QString& path) { return path.startsWith(u'/'); }
namespace linuxFiles {
inline unc::PathProbeResult probe(const QString& path)
{
    return unc::probePath(path.toStdWString(), unc::DiskProbe::windows());
}
}
using WORD = int;
struct SYSTEMTIME { int wYear, wMonth, wDay, wHour, wMinute; };
inline bool localSystemTime(qint64 epochMs, SYSTEMTIME* out)
{
    const auto time = QDateTime::fromMSecsSinceEpoch(epochMs);
    *out = {time.date().year(), time.date().month(), time.date().day(), time.time().hour(), time.time().minute()};
    return time.isValid();
}
}
