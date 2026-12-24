#pragma once
#include <QStringView>

namespace ws {
inline bool deferredCapture(QStringView id)
{
    return id == u"record" || id == u"long" || id == u"ocr" || id == u"ocrTable"
        || id == u"translate" || id == u"present" || id == u"line";
}
}
