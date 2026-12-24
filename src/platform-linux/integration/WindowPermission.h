#pragma once
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusServiceWatcher>

namespace ws::integration {
class WindowPermission final : public QObject {
    Q_OBJECT
    static QString host() { return QStringLiteral("org.linuxshun.Search"); }
    static QDBusMessage request(const QString& method)
    {
        auto call=QDBusMessage::createMethodCall(host(),QStringLiteral("/Search"),host(),method);
        call.setAutoStartService(false);
        return QDBusConnection::sessionBus().call(call,QDBus::Block,350);
    }
public:
    explicit WindowPermission(QObject* parent) : QObject(parent)
    {
        auto bus=QDBusConnection::sessionBus();
        bus.connect(host(),QStringLiteral("/Search"),host(),QStringLiteral("AccessibilityChanged"),
                    this,SLOT(changed(bool)));
        auto* watch=new QDBusServiceWatcher(host(),bus,QDBusServiceWatcher::WatchForOwnerChange,this);
        connect(watch,&QDBusServiceWatcher::serviceOwnerChanged,this,&WindowPermission::revoked);
    }
    static bool enabled()
    {
        QDBusReply<bool> reply=request(QStringLiteral("AccessibilityEnabled"));
        return reply.isValid() && reply.value();
    }
    static bool showSettings()
    {
        return request(QStringLiteral("RequestAccessibility")).type()==QDBusMessage::ReplyMessage;
    }
signals:
    void revoked();
private slots:
    void changed(bool allowed) { if (!allowed) emit revoked(); }
};
}
