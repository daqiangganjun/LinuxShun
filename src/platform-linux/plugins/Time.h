#pragma once
#include <windows.h>
#include <QDateTime>
#include <QTimeZone>
#include <chrono>
using WORD = unsigned short;
using ULONGLONG = unsigned long long;
using SIZE_T = size_t;
struct SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; };
union ULARGE_INTEGER { struct { DWORD LowPart, HighPart; }; ULONGLONG QuadPart; };
inline ULONGLONG GetTickCount64()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
inline QDateTime toTime(const SYSTEMTIME* s, QTimeZone zone)
{
    return QDateTime(QDate(s->wYear,s->wMonth,s->wDay),QTime(s->wHour,s->wMinute,s->wSecond,s->wMilliseconds),zone);
}
inline bool fromTime(const QDateTime& dt, SYSTEMTIME* out)
{
    if (!dt.isValid() || dt.date().year() < 1601 || dt.date().year() > 30827) return false;
    auto d = dt.date();
    auto t = dt.time();
    *out = {WORD(d.year()),WORD(d.month()),WORD(d.dayOfWeek()%7),WORD(d.day()),WORD(t.hour()),WORD(t.minute()),WORD(t.second()),WORD(t.msec())};
    return true;
}
inline bool SystemTimeToFileTime(const SYSTEMTIME* s, FILETIME* ft)
{
    auto dt = toTime(s,QTimeZone::UTC);
    if (!dt.isValid() || s->wYear < 1601 || s->wYear > 30827) return false;
    auto t = (dt.toMSecsSinceEpoch()+11644473600000LL)*10000ULL;
    *ft = {DWORD(t),DWORD(t>>32)};
    return true;
}
inline bool FileTimeToSystemTime(const FILETIME* ft,SYSTEMTIME* s)
{
    auto t = ((quint64(ft->dwHighDateTime)<<32)|ft->dwLowDateTime)/10000;
    return fromTime(QDateTime::fromMSecsSinceEpoch(qint64(t)-11644473600000LL,QTimeZone::UTC),s);
}
inline bool SystemTimeToTzSpecificLocalTime(void*,const SYSTEMTIME* a,SYSTEMTIME* b)
{
    return fromTime(toTime(a,QTimeZone::UTC).toLocalTime(),b);
}
inline bool TzSpecificLocalTimeToSystemTime(void*,const SYSTEMTIME* a,SYSTEMTIME* b)
{
    return fromTime(toTime(a,QTimeZone::LocalTime).toUTC(),b);
}
inline void GetSystemTimeAsFileTime(FILETIME* ft)
{
    auto t = (QDateTime::currentMSecsSinceEpoch()+11644473600000LL)*10000ULL;
    *ft = {DWORD(t),DWORD(t>>32)};
}
