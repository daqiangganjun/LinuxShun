#pragma once
#include <QByteArray>

namespace ws::gestureTransfer {
inline const QByteArray temporary="application/x-linuxshun-gesture-";
inline const QByteArray restored="application/x-linuxshun-restored-gesture-";

inline bool matches(const QByteArray& type,const QByteArray& prefix)
{
    if (type.size()!=prefix.size()+32 || !type.startsWith(prefix)) return false;
    const auto token=type.right(32);
    return QByteArray::fromHex(token).toHex()==token;
}
}
