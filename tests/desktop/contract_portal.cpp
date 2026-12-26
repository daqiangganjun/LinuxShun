// 门户后端对假门户跑：快捷键等系统确认、激活带令牌、整幅截图按屏切开并删掉。
// 假门户是本程序的子进程，用独立的会话总线（dbus-run-session）。
#include "Contract.h"
#include "desktop/portal/Portals.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QDBusVirtualObject>
#include <QGuiApplication>
#include <QImage>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

using namespace Qt::StringLiterals;
using namespace ws::desktop;

struct FakeShortcut {
    QString id;
    QVariantMap properties;
};
Q_DECLARE_METATYPE(FakeShortcut)
QDBusArgument& operator<<(QDBusArgument& out, const FakeShortcut& v)
{
    out.beginStructure();
    out << v.id << v.properties;
    out.endStructure();
    return out;
}
const QDBusArgument& operator>>(const QDBusArgument& in, FakeShortcut& v)
{
    in.beginStructure();
    in >> v.id >> v.properties;
    in.endStructure();
    return in;
}

namespace {
const auto root = u"/org/freedesktop/portal/desktop"_s;

class FakePortal : public QDBusVirtualObject {
public:
    explicit FakePortal(QString shot) : m_shot(std::move(shot)) {}
    QString introspect(const QString&) const override { return {}; }
    bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override
    {
        auto bus = connection;
        const auto method = message.member();
        const auto args = message.arguments();
        if (method == u"Get") {
            bus.send(message.createReply(QVariant::fromValue(QDBusVariant(QVariant(2u)))));
            return true;
        }
        if (method == u"Register" || method == u"Close") {
            bus.send(message.createReply());
            return true;
        }
        const auto options = qdbus_cast<QVariantMap>(args.last());
        const auto request = root + u"/request/"_s + message.service().mid(1).replace(u'.', u'_') + u'/'
            + options.value(u"handle_token"_s).toString();
        bus.send(message.createReply(QVariant::fromValue(QDBusObjectPath(request))));
        QVariantMap results;
        const auto session = root + u"/session/fake"_s;
        if (method == u"CreateSession") results.insert(u"session_handle"_s, session);
        else if (method == u"BindShortcuts") {
            auto list = qdbus_cast<QList<FakeShortcut>>(args.at(1).value<QDBusArgument>());
            for (auto& item : list) item.properties = {{u"trigger_description"_s, u"Fake "_s + item.id}};
            results.insert(u"shortcuts"_s, QVariant::fromValue(list));
            QTimer::singleShot(100, this, [bus, session, id = list.value(0).id, to = message.service()]() mutable {
                auto signal = QDBusMessage::createTargetedSignal(to, root, u"org.freedesktop.portal.GlobalShortcuts"_s, u"Activated"_s);
                signal << QVariant::fromValue(QDBusObjectPath(session)) << id << qulonglong(1)
                       << QVariantMap {{u"activation_token"_s, u"tok"_s}};
                bus.send(signal);
            });
        } else if (method == u"Screenshot") {
            QImage image(QGuiApplication::primaryScreen()->size() * 2, QImage::Format_RGB32);
            image.fill(Qt::red);
            image.save(m_shot);
            results.insert(u"uri"_s, QUrl::fromLocalFile(m_shot).toString());
        }
        auto response = QDBusMessage::createTargetedSignal(message.service(), request, u"org.freedesktop.portal.Request"_s, u"Response"_s);
        response << 0u << results;
        bus.send(response);
        return true;
    }
private:
    const QString m_shot;
};
}

class PortalContract : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    QProcess m_fake;
    QString shot() const { return m_dir.path() + u"/shot.png"_s; }
private slots:
    void initTestCase()
    {
        m_fake.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(u"FAKE_PORTAL"_s, shot());
        m_fake.setProcessEnvironment(env);
        m_fake.start(QCoreApplication::applicationFilePath(), QStringList());
        QVERIFY(m_fake.waitForReadyRead(5000));
    }
    void cleanupTestCase()
    {
        m_fake.kill();
        m_fake.waitForFinished(3000);
    }
    void hotkeys()
    {
        const auto keys = ws::portal::makeHotkeys();
        contract::backend(*keys);
        QSignalSpy assigned(keys.get(), &Hotkeys::assigned), activated(keys.get(), &Hotkeys::activated);
        QCOMPARE(keys->bind(u"open1"_s, u"Open"_s, QKeySequence(u"Alt+Space"_s)), Hotkeys::Bound::Pending);
        QCOMPARE(keys->bind(u"open4"_s, u"Tap"_s, QKeySequence(Qt::Key_Control)), Hotkeys::Bound::Unsupported);
        QTRY_COMPARE(assigned.size(), 1);
        QCOMPARE(assigned.at(0).at(1).toString(), u"Fake open1"_s);
        QCOMPARE(keys->bind(u"open1"_s, u"Open"_s, QKeySequence(u"Alt+Space"_s)), Hotkeys::Bound::Yes);
        QTRY_COMPARE(activated.size(), 1);
        QCOMPARE(activated.at(0).at(1).toString(), u"tok"_s);
    }
    void screenshot()
    {
        const auto grab = ws::portal::makeScreenGrab();
        contract::backend(*grab);
        auto* screen = QGuiApplication::primaryScreen();
        QList<Shot> shots;
        bool done = false;
        grab->grab({screen}, false, false, [&](QList<Shot> result, Support) {
            shots = std::move(result);
            done = true;
        });
        QTRY_VERIFY(done);
        QCOMPARE(shots.size(), 1);
        // 合成图是两倍，这块屏缩回自己的物理像素。
        QCOMPARE(shots[0].image.size(), screen->size());
        QCOMPARE(shots[0].scale, 1.0);
        QVERIFY(!QFile::exists(shot()));
    }
};

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    qDBusRegisterMetaType<FakeShortcut>();
    qDBusRegisterMetaType<QList<FakeShortcut>>();
    if (const auto path = qEnvironmentVariable("FAKE_PORTAL"); !path.isEmpty()) {
        FakePortal portal(path);
        auto bus = QDBusConnection::sessionBus();
        if (!bus.registerVirtualObject(root, &portal, QDBusConnection::SubPath)
            || !bus.registerService(u"org.freedesktop.portal.Desktop"_s)) return 1;
        fputs("ready\n", stdout);
        fflush(stdout);
        return app.exec();
    }
    PortalContract test;
    return QTest::qExec(&test, argc, argv);
}
#include "contract_portal.moc"
