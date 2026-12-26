#include "Notify.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QGuiApplication>
#include <QVariantMap>

using namespace Qt::StringLiterals;
namespace ws::desktop {
namespace {
const auto service = u"org.freedesktop.Notifications"_s;
const auto path = u"/org/freedesktop/Notifications"_s;

QDBusMessage request(const QString& title, const QString& body, const QString& icon, const QStringList& actions, int timeout)
{
    auto message = QDBusMessage::createMethodCall(service, path, service, u"Notify"_s);
    message << QGuiApplication::applicationDisplayName() << 0u << icon << title << body << actions << QVariantMap{} << timeout;
    return message;
}

class Clickable final : public QObject {
    Q_OBJECT
public:
    Clickable(QObject* parent, const QDBusMessage& message, std::function<void()> action)
        : QObject(parent), callback(std::move(action))
    {
        auto bus = QDBusConnection::sessionBus();
        bus.connect(service, path, service, u"ActionInvoked"_s, this, SLOT(invoked(uint,QString)));
        bus.connect(service, path, service, u"NotificationClosed"_s, this, SLOT(closed(uint,uint)));
        auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* call) {
            QDBusPendingReply<uint> reply = *call;
            if (reply.isError()) { qWarning("Desktop notification failed"); deleteLater(); }
            else id = reply.value();
        });
    }
private slots:
    void invoked(uint entry, const QString& key)
    {
        if (id && id == entry && key == u"default") { id = 0; callback(); deleteLater(); }
    }
    void closed(uint entry, uint) { if (id == entry) deleteLater(); }
private:
    uint id = 0;
    std::function<void()> callback;
};
}

void notify(QObject* owner, const QString& title, const QString& body, const QString& icon,
            std::function<void()> clicked, const QString& action)
{
    if (clicked) new Clickable(owner, request(title, body, icon, {u"default"_s, action}, -1), std::move(clicked));
    else QDBusConnection::sessionBus().asyncCall(request(title, body, icon, {}, 10000));
}
}
#include "Notify.moc"
