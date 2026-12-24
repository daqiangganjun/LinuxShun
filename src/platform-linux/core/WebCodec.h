#pragma once

#include <QByteArrayView>
#include <QString>
#include <optional>

namespace ws::webcodec {
std::optional<QString> decode(QByteArrayView bytes, unsigned codePage, bool strict = true);
}
