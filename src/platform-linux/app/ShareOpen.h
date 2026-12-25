#pragma once
#include <QMetaType>
#include <QString>

#include <functional>
#include <memory>

namespace ws {
// 显示一条可点击的通知。由主程序放进 qApp 的 "offerAction" 属性。
using OfferAction = std::function<void(const QString& title, const QString& text, std::function<void()> clicked)>;
}
Q_DECLARE_METATYPE(std::shared_ptr<ws::OfferAction>)
