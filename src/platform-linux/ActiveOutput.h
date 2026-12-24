#pragma once
#include <QDBusConnection>
#include <QDBusReply>
#include <QGuiApplication>
#include <QScreen>

namespace ws {
inline QScreen* kwinActiveOutput()
{
    using namespace Qt::StringLiterals;
    const auto screens = QGuiApplication::screens();
    if (screens.size() > 1) {
        const auto request = QDBusMessage::createMethodCall(u"org.kde.KWin"_s, u"/KWin"_s, u"org.kde.KWin"_s, u"activeOutputName"_s);
        // 只在 KWin 繁忙时才会等，此时窗口也无法显示。超时过短会让窗口开到主屏。
        QDBusReply<QString> output = QDBusConnection::sessionBus().call(request, QDBus::Block, 1000);
        for (auto* screen : screens) if (screen->name() == output.value()) return screen;
        qWarning("Cannot resolve KWin active output");
    }
    return QGuiApplication::primaryScreen();
}
}
