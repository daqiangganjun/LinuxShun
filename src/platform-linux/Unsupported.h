#pragma once
#include <QDebug>
inline void unsupported(const char* name)
{
    qWarning("not implemented on Linux: %s", name);
}
