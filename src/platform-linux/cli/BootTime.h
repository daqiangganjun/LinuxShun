#pragma once
#include <QtTypes>
#include <ctime>

namespace ws::mcp {
// CLOCK_BOOTTIME 在挂起期间继续走。读时钟失败时不能继续授权。
inline qint64 bootMillis()
{
    timespec now{};
    if (clock_gettime(CLOCK_BOOTTIME,&now)) return -1;
    return qint64(now.tv_sec)*1000+now.tv_nsec/1000000;
}
}
