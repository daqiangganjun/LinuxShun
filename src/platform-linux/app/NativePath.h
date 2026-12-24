#pragma once
#include "PosixPath.h"
#include <sys/stat.h>

namespace ws {
inline bool nativeExists(QStringView path)
{
    const auto raw = posix::native(path);
    struct stat st{};
    return !raw.isEmpty() && ::lstat(raw.constData(), &st) == 0;
}
}
