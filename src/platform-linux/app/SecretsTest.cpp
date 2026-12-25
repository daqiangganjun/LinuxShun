// 插件密码、备份密码和同步密钥在密码保管服务上的行为。由 secrets-test.sh 在私有总线上配合替身运行。
#include "BackupSecrets.h"
#include "Credentials.h"
#include "Crypto.h"
#include "../plugins/PluginSettings.h"
#include "Secrets.h"
#include "Settings.h"
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

using namespace Qt::StringLiterals;
using namespace ws;
namespace own = ws::backupsecrets;

class SecretsTest : public QObject {
    Q_OBJECT
    QTemporaryDir m_profile;
    plugin::Manifest m_manifest;
    QString m_prefix;

    static QVariantList call(const QString& method, const QVariantList& arguments = {})
    {
        auto message = QDBusMessage::createMethodCall(u"org.freedesktop.secrets"_s, u"/org/freedesktop/secrets"_s, u"org.linuxshun.Test"_s, method);
        message.setArguments(arguments);
        return QDBusConnection::sessionBus().call(message).arguments();
    }
    static void set(const QString& name, const QVariant& value) { call(u"Set"_s, {name, value}); }
    static QJsonObject dump() { return QJsonDocument::fromJson(call(u"Dump"_s).value(0).toString().toUtf8()).object(); }
    static QJsonObject items() { return dump()[u"items"].toObject(); }
    static int prompts() { return dump()[u"prompts"].toInt(); }
    static void inWorker(const std::function<void()>& job)
    {
        const std::unique_ptr<QThread> thread(QThread::create(job));
        thread->start();
        QVERIFY(thread->wait(9000));
    }
    static QString save(const QString& key, const QString& value)
    {
        std::optional<QString> why;
        credentials::save(qApp, u"fixture"_s, key, value, [&](const QString& problem) { why = problem; });
        return QTest::qWaitFor([&] { return why.has_value(); }, 6000) ? *why : u"no answer"_s;
    }
    QString shown() const { return plugin::secrets::settingsOf(u"fixture"_s, m_manifest, {})[u"password"].toString(); }

private slots:
    void initTestCase()
    {
        QVERIFY(qEnvironmentVariableIsSet("DATA_SECRETS") && m_profile.isValid());
        Settings::useProfile(m_profile.path());
        for (const auto* key : {"password", "token"}) {
            plugin::Setting setting;
            setting.key = QString::fromLatin1(key);
            setting.type = u"password"_s;
            m_manifest.settings << setting;
        }
        credentials::Monitor::instance();
    }
    void init()
    {
        set(u"answer"_s, u"accept"_s);
        set(u"refuse"_s, 0);
        set(u"locked"_s, false);
        QTRY_VERIFY(credentials::Monitor::instance()->problem().isEmpty());
    }
    void pluginPassword()
    {
        QCOMPARE(shown(), QString());
        QCOMPARE(credentials::status(), credentials::Status::Missing);
        QCOMPARE(save(u"password"_s, u"s3cret-密码 1"_s), QString());
        const auto stored = items();
        QCOMPARE(stored.size(), 1);
        const auto name = stored.keys().first();
        QVERIFY(name.startsWith(u"profile/") && name.endsWith(u"/plugin/fixture/password")); // 非默认配置有自己的前缀
        m_prefix = name.chopped(QStringLiteral("plugin/fixture/password").size());
        QCOMPARE(stored[name].toString(), u"s3cret-密码 1"_s);
        QCOMPARE(shown(), u"s3cret-密码 1"_s);
        QCOMPARE(plugin::secrets::keysOf(u"fixture"_s), QStringList {u"password"_s});
        // 插件进程用同一把键读取。
        winshun::Json::Object values;
        QVERIFY(plugins::readKey(Settings::filePath(), u"fixture"_s, u"password"_s, values));
        QCOMPARE(QString::fromStdString(values["password"].toString()), u"s3cret-密码 1"_s);
        QVERIFY(!plugins::readKey(Settings::filePath(), u"fixture"_s, u"token"_s, values));
        QCOMPARE(save(u"password"_s, {}), QString());
        QVERIFY(items().isEmpty() && shown().isEmpty());
        QCOMPARE(prompts(), 0);
    }
    void refusedWriteIsNotSuccess()
    {
        QCOMPARE(save(u"password"_s, u"s3cret-old"_s), QString());
        set(u"refuse"_s, 1);
        const auto why = save(u"password"_s, u"s3cret-new"_s);
        QVERIFY(why.contains(u"拒绝"));
        QCOMPARE(shown(), u"s3cret-old"_s);
        QCOMPARE(items()[m_prefix + u"plugin/fixture/password"].toString(), u"s3cret-old"_s);
    }
    void lockedAsksOnlyTheUser()
    {
        QCOMPARE(save(u"password"_s, u"s3cret-kept"_s), QString());
        set(u"locked"_s, true);
        const int before = prompts();
        inWorker([] { own::read(); }); // 后台重新读取
        QCOMPARE(shown(), QString());
        QCOMPARE(credentials::status(), credentials::Status::Locked);
        QVERIFY(!plugin::secrets::write(u"fixture"_s, u"password"_s, u"s3cret-background"_s));
        QCOMPARE(prompts(), before);
        auto* const monitor = credentials::Monitor::instance();
        QTRY_VERIFY(monitor->locked());
        QVERIFY(monitor->problem().contains(u"锁定"));

        set(u"answer"_s, u"cancel"_s);
        const auto why = save(u"password"_s, u"s3cret-new"_s);
        QVERIFY2(why.contains(u"没有解锁"), qPrintable(why));
        QCOMPARE(prompts(), before + 1);
        QSignalSpy readable(monitor, &credentials::Monitor::readable);
        monitor->unlock();
        QVERIFY(monitor->busy());
        QTRY_VERIFY(!monitor->busy());
        QVERIFY(monitor->locked() && readable.isEmpty());
        QCOMPARE(prompts(), before + 2);

        set(u"answer"_s, u"accept"_s);
        monitor->unlock();
        QTRY_COMPARE(readable.count(), 1);
        QTRY_VERIFY(!monitor->busy());
        QVERIFY(monitor->problem().isEmpty());
        QCOMPARE(prompts(), before + 3);
        QCOMPARE(shown(), u"s3cret-kept"_s); // 取消过的保存没有写入
    }
    void unlockedElsewhere()
    {
        set(u"locked"_s, true);
        const int before = prompts();
        inWorker([] { own::read(); });
        auto* const monitor = credentials::Monitor::instance();
        QTRY_VERIFY(monitor->locked());
        QSignalSpy readable(monitor, &credentials::Monitor::readable);
        set(u"locked"_s, false);
        QTRY_COMPARE(readable.count(), 1);
        QCOMPARE(shown(), u"s3cret-kept"_s);
        QCOMPARE(prompts(), before);
    }
    void startedLater() // 登录时密码服务可能比本程序晚出现
    {
        auto* const monitor = credentials::Monitor::instance();
        auto bus = QDBusConnection::sessionBus();
        const auto name = u"org.freedesktop.secrets"_s;
        const auto toggle = [&](bool on) { call(u"Serve"_s, {on}); };
        const auto owner = bus.interface()->serviceOwner(name).value();
        toggle(false);
        inWorker([] { own::read(); });
        QCOMPARE(shown(), QString());
        QCOMPARE(credentials::status(), credentials::Status::Unavailable);
        QTest::qWait(20);
        QVERIFY(monitor->problem().isEmpty()); // 没装服务的人不该一直看到提示
        QVERIFY(save(u"password"_s, u"s3cret-lost"_s).contains(u"没有找到"));
        QSignalSpy readable(monitor, &credentials::Monitor::readable);
        auto message = QDBusMessage::createMethodCall(owner, u"/org/freedesktop/secrets"_s, u"org.linuxshun.Test"_s, u"Serve"_s);
        message.setArguments({true});
        bus.call(message);
        QTRY_COMPARE(readable.count(), 1);
        QCOMPARE(shown(), u"s3cret-kept"_s);
    }
    void slowServiceDoesNotHoldTheWindow()
    {
        inWorker([] { own::write({}); }); // 清掉缓存
        auto* const monitor = credentials::Monitor::instance();
        QSignalSpy readable(monitor, &credentials::Monitor::readable);
        set(u"hang"_s, true);
        QElapsedTimer timer;
        timer.start();
        QCOMPARE(shown(), QString());
        QVERIFY(timer.elapsed() < 2500);
        QCOMPARE(credentials::status(), credentials::Status::Failed);
        QTRY_VERIFY(monitor->problem().contains(u"没有应答") && !monitor->locked());
        set(u"hang"_s, false);
        QTRY_COMPARE(readable.count(), 1); // 迟到的结果仍然生效
        QCOMPARE(shown(), u"s3cret-kept"_s);
    }
    void backupPassword()
    {
        QCOMPARE(save(u"token"_s, u"s3cret-token"_s), QString());
        inWorker([] {
            QVERIFY(!own::hasPassword());
            QCOMPARE(credentials::problem(), QString()); // 没设过不是故障
            QVERIFY(!own::setPassword(u"short"_s).isEmpty());
            QCOMPARE(own::setPassword(u"backup-pass: 含冒号"_s), QString());
            QCOMPARE(own::password().value_or(QString()), u"backup-pass: 含冒号"_s);
            const auto sealed = own::sealedNow();
            QVERIFY(!sealed.isEmpty() && !sealed.contains("s3cret"));
            QCOMPARE(sealed, own::sealedNow());
            const auto values = own::open(sealed, u"backup-pass: 含冒号"_s);
            QVERIFY(values);
            QCOMPARE(values->size(), 2); // 不含备份密码自己
            QCOMPARE(values->value(u"fixture/token"_s), u"s3cret-token"_s);
        });
        const auto kept = items();
        // 恢复到第二条失败，第一条要还原。
        set(u"refuse"_s, 2);
        inWorker([] {
            QVERIFY(!own::write({{u"fixture/added"_s, u"s3cret-a"_s}, {u"fixture/token"_s, u"s3cret-b"_s}}).isEmpty());
        });
        set(u"refuse"_s, 0);
        QCOMPARE(items(), kept);
        inWorker([] { QCOMPARE(own::write({{u"fixture/added"_s, u"s3cret-a"_s}, {u"fixture/token"_s, u"s3cret-b"_s}}), QString()); });
        QCOMPARE(items().size(), kept.size() + 1);
        set(u"locked"_s, true);
        const int before = prompts();
        inWorker([] {
            QVERIFY(!own::hasPassword());
            QVERIFY(credentials::problem().contains(u"锁定")); // 不能当成没有备份密码
            QVERIFY(own::sealedNow().isEmpty() && !credentials::problem().isEmpty());
        });
        QCOMPARE(prompts(), before);
        inWorker([] {
            const credentials::Interactive user;
            QVERIFY(own::hasPassword());
        });
        QCOMPARE(prompts(), before + 1);
        inWorker([] { QCOMPARE(own::setPassword({}), QString()); });
        QCOMPARE(plugin::secrets::removeAll(u"fixture"_s), 3);
        QVERIFY(items().isEmpty());
    }
    void syncKey()
    {
        const auto once = [](std::function<void()> job) { inWorker(job); };
        set(u"locked"_s, true);
        once([] { QVERIFY(!shunsync::protectForUser("group")); });
        set(u"locked"_s, false);
        QVERIFY(items().isEmpty());
        std::optional<shunsync::Bytes> sealed;
        once([&] { sealed = shunsync::protectForUser("group"); });
        QVERIFY(sealed && sealed->find("group") == std::string::npos);
        QCOMPARE(items().keys(), QStringList {u"sync/key"_s});
        once([&] { QCOMPARE(shunsync::unprotectForUser(*sealed).value_or(""), std::string("group")); });
    }
};
QTEST_GUILESS_MAIN(SecretsTest)
#include "SecretsTest.moc"
