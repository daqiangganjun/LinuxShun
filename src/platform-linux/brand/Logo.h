#pragma once
// 程序图标，每个尺寸各有一张，小尺寸不靠缩放。
#include <QIcon>

namespace ws::brand {
inline QIcon logo(bool dark = false)
{
    QIcon icon;
    for (const int size : {16, 22, 24, 32, 48, 64, 128, 256})
        icon.addFile(QStringLiteral(":/branding/%1%2.png").arg(size).arg(dark ? QStringLiteral("-dark") : QString()), {size, size});
    return icon;
}
}
