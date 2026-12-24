#pragma once
#include <QStringView>

namespace ws {
inline bool deferredCapture(QStringView id)
{
    return id == u"record" || id == u"present";
}
}
