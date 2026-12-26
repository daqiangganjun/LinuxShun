#pragma once
// 桌面通知：主程序的通知都经这里发给 org.freedesktop.Notifications。
#include <QString>

#include <functional>

class QObject;

namespace ws::desktop {
// clicked 非空时附带“查看”按钮，点击通知时调用；owner 销毁后不再回调。
void notify(QObject* owner, const QString& title, const QString& body, const QString& icon = {},
            std::function<void()> clicked = {}, const QString& action = {});
}
