// InputInjector 与共用的门户授权。门户是私有总线上的替身。
#include "Contract.h"
#include "Fakes.h"
#include "desktop/Select.h"
#include "desktop/portal/RemoteDesktop.h"

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>

using namespace Qt::StringLiterals;
using namespace ws::desktop;
using ws::portal::RemoteDesktop;

class FakePortal : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.RemoteDesktop")
public:
    int dialogs = 0; // 没带凭据时门户会弹一次授权
    bool refuse = false;
    QString session;
    QDBusObjectPath reply(const QVariantMap& options, uint status, const QVariantMap& values)
    {
        const auto handle = u"/org/freedesktop/portal/desktop/request/"_s + message().service().mid(1).replace(u'.', u'_')
            + u'/' + options.value(u"handle_token"_s).toString();
        const auto bus = connection();
        QTimer::singleShot(10, this, [bus, handle, status, values] {
            auto signal = QDBusMessage::createSignal(handle, u"org.freedesktop.portal.Request"_s, u"Response"_s);
            signal << status << values;
            bus.send(signal);
        });
        return QDBusObjectPath(handle);
    }
public slots:
    Q_SCRIPTABLE QDBusObjectPath CreateSession(const QVariantMap& options)
    {
        session = u"/org/freedesktop/portal/desktop/session/x/"_s + options.value(u"session_handle_token"_s).toString();
        return reply(options, 0, {{u"session_handle"_s, session}});
    }
    Q_SCRIPTABLE QDBusObjectPath SelectDevices(const QDBusObjectPath&, const QVariantMap& options)
    {
        if (options.value(u"restore_token"_s).toString() != u"remembered"_s) ++dialogs;
        return reply(options, 0, {});
    }
    Q_SCRIPTABLE QDBusObjectPath Start(const QDBusObjectPath&, const QString&, const QVariantMap& options)
    {
        return reply(options, refuse ? 1 : 0, {{u"devices"_s, 2u}, {u"restore_token"_s, u"remembered"_s}});
    }
};

class InputContract : public QObject {
    Q_OBJECT
    FakePortal m_portal;
    QTemporaryDir m_dir;
    const QString m_service = u"org.linuxshun.FakePortal"_s;
private slots:
    void initTestCase()
    {
        // 嵌套会话的总线不带系统服务目录，门户不会被自动拉起。
        auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"fake"_s);
        QVERIFY(bus.registerService(m_service));
        QVERIFY(bus.registerObject(u"/org/freedesktop/portal/desktop"_s, &m_portal, QDBusConnection::ExportScriptableSlots));
    }
    void noPortalIsReportedQuickly()
    {
        QElapsedTimer timer;
        timer.start();
        auto& input = get<InputInjector>();
        const auto support = input.support();
        QVERIFY(timer.elapsed() < 100);
        contract::backend(input);
        QCOMPARE(support.state, State::Unsupported);
        QVERIFY(!input.send({1}));
    }
    void consentIsAskedOnce()
    {
        const auto token = m_dir.filePath(u"token"_s);
        for (int round = 0; round < 2; ++round) {
            RemoteDesktop grant(nullptr, m_service, token, RemoteDesktop::Pointer);
            QSignalSpy granted(&grant, &RemoteDesktop::granted);
            grant.start();
            QTRY_COMPARE(granted.size(), 1);
            QCOMPARE(grant.session(), m_portal.session);
        }
        QCOMPARE(m_portal.dialogs, 1);
        QCOMPARE(QFile::permissions(token) & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
    }
    void refusalAndRevocation()
    {
        RemoteDesktop grant(nullptr, m_service, m_dir.filePath(u"other"_s), RemoteDesktop::Keyboard);
        QSignalSpy failed(&grant, &RemoteDesktop::failed);
        grant.start(); // 只给了指针，要键盘的人视为拒绝
        QTRY_COMPARE(failed.size(), 1);
        QSignalSpy closed(&grant, &RemoteDesktop::closed);
        auto signal = QDBusMessage::createSignal(grant.session(), u"org.freedesktop.portal.Session"_s, u"Closed"_s);
        signal << QVariantMap {};
        QVERIFY(QDBusConnection(u"fake"_s).send(signal));
        QTRY_COMPARE(closed.size(), 1);
    }
    void fakeFollowsTheSameRules()
    {
        fakes::FakeInputInjector fake;
        contract::backend(fake);
        QVERIFY(fake.send({1}));
    }
};
QTEST_GUILESS_MAIN(InputContract)
#include "contract_input.moc"
