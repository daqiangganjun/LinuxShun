#pragma once
// org.kde.KWin.ScreenShot2 v5 取屏。
#include "../ScreenGrab.h"

#include <QVariantMap>

namespace ws::desktop::kde {
// 按 KWin 回报的元数据分配缓冲；与输出不符时返回空图。
QImage rawFrame(const QVariantMap& metadata, const QString& output, const QSize& logical, qreal& scale);
std::unique_ptr<desktop::ScreenGrab> makeScreenGrab();
}
