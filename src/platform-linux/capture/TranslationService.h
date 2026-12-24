#pragma once
#include <QJsonObject>
#include <atomic>
#include <memory>

namespace ws::captureplugin {
using Cancel = std::shared_ptr<std::atomic<bool>>;
QJsonObject translateWords(const QString& ini, const QString& text, const Cancel& cancel);
}
