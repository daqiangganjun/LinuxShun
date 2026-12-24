#pragma once
#include "NestedInput.h"
#include "SamplePage.h"
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QRasterWindow>
#include <QSaveFile>

namespace ws::captureplugin {
// 由隔离 KWin 的测试窗口应答授权请求，再把离散滚动送进合成器。
class TestPortal : public QRasterWindow, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.RemoteDesktop")
    NestedInput input;
    int offset = 0;
    int sent = 0;
    QRasterWindow* other = nullptr;
    QImage page = SamplePage::make();
    const QString session = QStringLiteral("/org/freedesktop/portal/desktop/session/test/mock");
    QDBusObjectPath respond(const QVariantMap& options, QVariantMap result)
    {
        const auto path = QStringLiteral("/org/freedesktop/portal/desktop/request/")
            + message().service().mid(1).replace(u'.', u'_') + u'/' + options.value(QStringLiteral("handle_token")).toString();
        QTimer::singleShot(10, this, [path, result] {
            auto signal = QDBusMessage::createSignal(path, QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"));
            QDBusConnection::sessionBus().send(signal << 0u << result);
        });
        return QDBusObjectPath(path);
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.fillRect(QRect({}, size()), Qt::white);
        p.drawImage(120, 110, page, 0, offset, 700, 540);
    }
    void wheelEvent(QWheelEvent* e) override
    {
        offset = std::clamp(offset + (e->angleDelta().y() < 0 ? 95 : -95), 0, 1300);
        QSaveFile file(qEnvironmentVariable("WORK") + QStringLiteral("/scroll-position"));
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QByteArray::number(offset));
            file.commit();
        }
        update();
    }
public:
    bool start()
    {
        auto bus = QDBusConnection::sessionBus();
        if (!input.bind() || !bus.registerService(QStringLiteral("org.linuxshun.TestPortal"))
            || !bus.registerObject(QStringLiteral("/org/freedesktop/portal/desktop"), this, QDBusConnection::ExportAllSlots))
            return false;
        setScreen(QGuiApplication::screens().first());
        showFullScreen();
        requestActivate();
        QTimer::singleShot(30000, qApp, &QCoreApplication::quit);
        return true;
    }
public slots:
    int count() { return sent; }
    void cover()
    {
        other = new TestPortal();
        other->setScreen(screen());
        other->showFullScreen();
        other->requestActivate();
    }
    void revoke()
    {
        auto s = QDBusMessage::createSignal(session, QStringLiteral("org.freedesktop.portal.Session"), QStringLiteral("Closed"));
        QDBusConnection::sessionBus().send(s << QVariantMap{});
    }
    QDBusObjectPath CreateSession(const QVariantMap& options)
    {
        return respond(options, {{QStringLiteral("session_handle"), session}});
    }
    QDBusObjectPath SelectDevices(QDBusObjectPath path, const QVariantMap& options)
    {
        if (path.path() != session || options.value(QStringLiteral("types")).toUInt() != 2)
            return QDBusObjectPath(QStringLiteral("/invalid"));
        return respond(options, {});
    }
    QDBusObjectPath Start(QDBusObjectPath, const QString&, const QVariantMap& options)
    {
        return respond(options, {{QStringLiteral("devices"), 2u}});
    }
    void NotifyPointerAxisDiscrete(QDBusObjectPath path, const QVariantMap&, uint axis, int steps)
    {
        ++sent;
        if (path.path() == session && !axis && steps > 0 && steps <= 6)
            input.wheel(steps * 15);
    }
};
}
