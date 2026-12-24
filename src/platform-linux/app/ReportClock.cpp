#include <ctime>

// ZIP 条目的 DOS 时间戳只有两秒精度。两次独立导出用同一秒作输入，仍逐字节比较整个文件。
extern "C" std::time_t __wrap_time(std::time_t* value)
{
    static const std::time_t first = 1735689600;
    if (value) *value = first;
    return first;
}
