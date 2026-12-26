#include "Portal.h"

#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusReply>
#include <QDBusVariant>
#include <QTimer>
#include <QUuid>

using namespace Qt::StringLiterals;
namespace ws::portal {
namespace {
const auto service = u"org.freedesktop.portal.Desktop"_s;
const auto root = u"/org/freedesktop/portal/desktop"_s;
}

QDBusConnection bus()
{
    static const QDBusConnection connection = [] {
        auto own = QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"linuxshun-portal"_s);
        auto call = QDBusMessage::createMethodCall(service, root, u"org.freedesktop.host.portal.Registry"_s, u"Register"_s);
        call << u"org.linuxshun.LinuxShun"_s << QVariantMap();
        const auto reply = own.call(call, QDBus::Block, 1000);
        // 旧版门户没有 Registry；没装 desktop 文件（开发目录）时登记失败，功能仍可用，只是授权不记到本应用名下。
        if (reply.type() == QDBusMessage::ErrorMessage)
            qInfo("Portal registry unavailable: %s", qPrintable(reply.errorName()));
        return own;
    }();
    return connection;
}

uint version(const QString& interface)
{
    auto call = QDBusMessage::createMethodCall(service, root, u"org.freedesktop.DBus.Properties"_s, u"Get"_s);
    call << interface << u"version"_s;
    const QDBusReply<QDBusVariant> reply = bus().call(call, QDBus::Block, 100);
    return reply.isValid() ? reply.value().variant().toUInt() : 0;
}

QString token() { return u"linuxshun_"_s + QUuid::createUuid().toString(QUuid::Id128); }

void Request::call(QObject* context, const QString& interface, const QString& method, QVariantList arguments,
                   QVariantMap options, int timeoutMs, Done done)
{
    auto connection = bus();
    auto* self = new Request(context, std::move(done));
    const auto handle = token();
    options.insert(u"handle_token"_s, handle);
    self->m_path = root + u"/request/"_s + connection.baseService().mid(1).replace(u'.', u'_') + u'/' + handle;
    if (!connection.connect(service, self->m_path, u"org.freedesktop.portal.Request"_s, u"Response"_s,
                            self, SLOT(response(uint,QVariantMap)))) {
        QTimer::singleShot(0, self, [self] { self->finish(2, {}); });
        return;
    }
    auto message = QDBusMessage::createMethodCall(service, root, interface, method);
    arguments << options;
    message.setArguments(arguments);
    auto* watcher = new QDBusPendingCallWatcher(connection.asyncCall(message, 5000), self);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, self, [self, watcher] {
        watcher->deleteLater();
        if (!watcher->isError()) return;
        qWarning("Portal call failed: %s", qPrintable(watcher->error().name()));
        self->finish(2, {});
    });
    // 用户一直不理会授权框时不能永远挂着。
    QTimer::singleShot(timeoutMs, self, [self] {
        bus().send(QDBusMessage::createMethodCall(service, self->m_path, u"org.freedesktop.portal.Request"_s, u"Close"_s));
        self->finish(2, {});
    });
}

void Request::response(uint status, const QVariantMap& results) { finish(status, results); }

void Request::finish(uint status, const QVariantMap& results)
{
    if (!m_done) return;
    bus().disconnect(service, m_path, u"org.freedesktop.portal.Request"_s, u"Response"_s,
                     this, SLOT(response(uint,QVariantMap)));
    deleteLater();
    std::exchange(m_done, {})(status, results);
}

void closeSession(const QString& session)
{
    if (!session.isEmpty())
        bus().send(QDBusMessage::createMethodCall(service, session, u"org.freedesktop.portal.Session"_s, u"Close"_s));
}
}
