#include "BackupFiles.h"
#include "ProfileSafety.h"
#include "BackupSecrets.h"
#include "Credentials.h"
#include "LinuxFiles.h"
#include "Secrets.h"
#include "Settings.h"
#include "ClipStore.h"
#include "SettingsSyncFiles.h"
#include "platform/IniStore.h"
#include <QDir>
#include <QFile>
#include <QElapsedTimer>
#include <QLockFile>
#include <QTemporaryDir>
#include <QTest>
#include <unistd.h>

using namespace Qt::StringLiterals;
using namespace ws;
namespace secrets = ws::backupsecrets;
namespace ws {
void beginSettingsWrites(QObject*, std::function<void(QString)>);
void finishSettingsWrites();
}
class DataTest : public QObject {
    Q_OBJECT
    QTemporaryDir session;
    QStringList failed;
private slots:
    void initTestCase()
    {
        QVERIFY(session.isValid());
        Settings::useProfile(session.path());
        beginSettingsWrites(this, [this](const QString& file) { failed << file; });
    }
    void cleanupTestCase() { finishSettingsWrites(); }

    void writes()
    {
        const auto path = session.filePath(u"prefs.ini"_s);
        QLockFile lock(path + u".lock"_s);
        QVERIFY(lock.tryLock());
        QElapsedTimer timer;
        timer.start();
        ini::write(path, [](QSettings& s){ s.setValue(u"first"_s, 1); });
        ini::write(path, [](QSettings& s){ s.setValue(u"second"_s, s.value(u"first"_s).toInt()+1); });
        QVERIFY(timer.elapsed() < 200);
        QVERIFY(!ini::flush(path, std::chrono::milliseconds(25)));
        lock.unlock();
        QVERIFY(ini::flush(path, std::chrono::seconds(3)));
        QCOMPARE(QSettings(path, QSettings::IniFormat).value(u"second"_s).toInt(), 2);
        const auto invalid = path + u"/settings.ini"_s;
        ini::write(invalid, [](QSettings&) {});
        QVERIFY(!ini::flush(invalid, std::chrono::seconds(3)));
        QTRY_VERIFY(failed.contains(invalid));
        QVERIFY(QFile::rename(path, path + u".saved"_s));
        ini::write(invalid, [](auto& s){s.setValue(u"retried"_s, true);});
        QVERIFY(ini::flush(invalid, std::chrono::seconds(3)));
        QTRY_VERIFY(failed.last().isEmpty());
    }
    void recoverSeparateFiles()
    {
        failed.clear();
        auto a = session.filePath(u"dirty-a.ini"_s);
        auto b = session.filePath(u"dirty-b.ini"_s);
        QLockFile first(a + u".lock"_s), second(b + u".lock"_s);
        QVERIFY(first.tryLock() && second.tryLock());
        for (auto file : {a,b})
            ini::write(file, [](QSettings& s) { s.setValue(u"position"_s, 123); });
        QVERIFY(!ini::flush(b, std::chrono::seconds(4)));
        QTRY_COMPARE(failed.size(), 2);
        first.unlock();
        ini::write(a, [](auto& s) { s.setValue(u"other"_s, 1); });
        QVERIFY(ini::flush(a, std::chrono::seconds(3)));
        QCOMPARE(QSettings(a, QSettings::IniFormat).value(u"position"_s).toInt(), 123);
        QVERIFY(!ini::flush(b, std::chrono::milliseconds(10)));
        QCoreApplication::processEvents();
        QVERIFY(!failed.last().isEmpty());
        second.unlock();
        ini::write(b, [](auto& s) { s.setValue(u"other"_s, 2); });
        QVERIFY(ini::flush(b, std::chrono::seconds(3)));
        QCOMPARE(QSettings(b, QSettings::IniFormat).value(u"position"_s).toInt(), 123);
        QTRY_VERIFY(failed.last().isEmpty());
    }
    void localPaths()
    {
        const auto path = session.filePath(u"sync.ini"_s);
        QSettings settings(path, QSettings::IniFormat);
        const QString local = u"Plugin.demo/Path"_s;
        const QString list = u"Plugin.demo/List"_s;
        const auto file = session.filePath(u"名字\\file"_s);
        settings.setValue(local, file);
        settings.setValue(list, QStringList{u"one"_s, file});
        settings.setValue(u"Plugin.demo/Other"_s, u"text"_s);
        settings.sync();
        QStringList kept;
        using namespace settingssync;
        auto values = settingsValues(path, &kept);
        QCOMPARE(kept.size(), 2);
        QCOMPARE(values.size(), 1);
        for (const auto& key : kept) {
            writeSettings(settings, {{key, {.value=u"remote"_s}}}, {key});
            writeSettings(settings, {{key, {.removed=true}}}, {key});
        }
        QCOMPARE(settings.value(local).toString(), file);
        QCOMPARE(settings.value(list).toStringList().last(), file);
        const auto key = u"ini:Plugin.demo/Other"_s;
        writeSettings(settings, {{key, {.value=u"/remote/path"_s}}}, {key});
        QCOMPARE(settings.value(u"Plugin.demo/Other"_s).toString(), u"text"_s);
        Ledger ledger;
        Entries old {{key, {.value = u"/private/secret"_s}}};
        QVERIFY(merge(ledger, old, true).isEmpty() && ledger.entries.isEmpty());
        ledger.entries = old;
        QVERIFY(!pack(ledger, u"test"_s).contains("/private/secret"));
        QCOMPARE(Settings::indexFolderPath(u"/var/%HOME%/Foo\\Bar"_s), std::wstring(L"/var/%HOME%/Foo\\Bar"));
        QVERIFY(linuxFiles::probe(file).gone);
        QVERIFY(!linuxFiles::probe(u"/media/OfflineDrive/missing"_s).gone);
        QVERIFY(linuxFiles::probe(path).found);
    }
    void rotation()
    {
        using namespace backupfiles;
        const auto dir = session.filePath(u"rotation"_s);
        const auto name = session.filePath(u"base.ini"_s);
        QFile source(name);
        QVERIFY(source.open(QIODevice::NewOnly | QIODevice::WriteOnly));
        QVERIFY(source.write("[Launcher]\nHotkey=Ctrl+Alt+F9\n") > 0);
        source.close();
        const auto now = QDateTime::currentDateTime();
        QList<File> payload {{u"linuxshun.ini"_s, name}, {u"data/plugins/Alpha/Logo.svg"_s, name}};
        auto good = pack(payload, u"1"_s, now);
        QCOMPARE(write(dir, good, now, {.keep=1}), QString());
        const auto original = list(dir).first().path;
        for (auto entry : {u"logo.svg"_s, u"con.txt"_s, u"bad\\dir"_s, u"bad."_s, u"bad "_s}) {
            auto items = payload;
            items.append({u"data/plugins/Alpha/"_s + entry, name});
            QVERIFY(!write(dir, pack(items, u"1"_s, now), now.addSecs(2), {.keep=1}).isEmpty());
            QCOMPARE(list(dir).size(), 1);
            QVERIFY(QFileInfo::exists(original));
        }
        auto bad = good;
        bad.zip.truncate(10);
        QVERIFY(!write(dir, bad, now.addDays(1), {.keep=1}).isEmpty());
        QCOMPARE(unpack(original, session.filePath(u"staging"_s)), QString());
        QCOMPARE(write(dir, good, now.addDays(1), {.keep=1}), QString());
        QCOMPARE(list(dir).size(), 1);
        QVERIFY(!QFileInfo::exists(original));
    }
    void ownership()
    {
        const auto folder = session.filePath(u"Alpha.data"_s);
        const auto other = session.filePath(u"alpha.data"_s);
        QVERIFY(QDir().mkpath(folder) && QDir().mkpath(other));
        using backupfiles::insideFolder;
        QVERIFY(insideFolder(folder + u"/a.zip"_s, folder));
        QVERIFY(!insideFolder(other + u"/a.zip"_s, folder));
        QVERIFY(!insideFolder(folder + u"/../alpha.data/a.zip"_s, folder));
        const auto link = folder + u"/link"_s;
        QVERIFY(QFile::link(other, link));
        const bool parentEscape = insideFolder(link + u"/a.zip"_s, folder);
        const bool rootEscape = insideFolder(link + u"/a.zip"_s, link);
        QVERIFY(QFile::remove(link));
        QVERIFY(!parentEscape && !rootEscape);
        QFile existing(other + u"/origin"_s);
        QVERIFY(existing.open(QIODevice::WriteOnly));
        existing.close();
        QVERIFY(::link(QFile::encodeName(existing.fileName()), QFile::encodeName(link)) == 0);
        const bool hard = insideFolder(link, folder);
        QVERIFY(QFile::remove(link));
        QVERIFY(!hard);
    }
    void walletUnavailable()
    {
        plugin::Manifest manifest;
        plugin::Setting secret;
        secret.key = u"password"_s;
        secret.type = u"password"_s;
        manifest.settings << secret;
        QList<std::pair<QString, QString>> values;
        const auto id = u"fixture"_s;
        QVERIFY(plugin::secrets::store(id, manifest, u"ordinary"_s, u"text"_s, values));
        QCOMPARE(plugin::secrets::settingsOf(id, manifest, values).value(u"ordinary"_s).toString(), u"text"_s);
        QVERIFY(!plugin::secrets::store(id, manifest, secret.key, u"do-not-save"_s, values));
        QVERIFY(!credentials::problem().isEmpty());
        QCOMPARE(values.size(), 1);
        QVERIFY(!secrets::setPassword(u"password"_s).isEmpty());
        QVERIFY(secrets::sealedNow().isEmpty() && !credentials::problem().isEmpty());
    }
    void unsafeAttachments()
    {
        const auto root = session.filePath(u"guard"_s);
        const auto outside = session.filePath(u"photos"_s);
        QVERIFY(QDir().mkpath(root) && QDir().mkpath(outside));
        QFile keeper(outside + u"/family.png"_s);
        QVERIFY(keeper.open(QIODevice::NewOnly | QIODevice::WriteOnly));
        keeper.close();
        for (auto name : {u"images"_s, u"projects"_s}) {
            auto link = root + u'/' + name;
            QVERIFY(QFile::link(outside, link));
            const bool safe = profile::safeHistory(root);
            QVERIFY(QFile::remove(link));
            QVERIFY(!safe && keeper.exists());
        }
        QVERIFY(QDir().mkpath(root + u"/images"_s));
        QVERIFY(keeper.copy(root + u"/images/12.png"_s));
        QVERIFY(!profile::safeHistory(root));
        QVERIFY(QFileInfo::exists(root + u"/images/12.png"_s));
    }
    void confirmation()
    {
        using namespace backupfiles;
        const auto path = session.filePath(u"input.ini"_s);
        const auto output = session.filePath(u"result.ini"_s);
        const auto zip = session.filePath(u"real.zip"_s);
        const auto legacy = session.filePath(u"restore"_s);
        auto change = [](const QString& file, const QString& value) {
            QSettings(file, QSettings::IniFormat).setValue(u"Launcher/Test"_s, value);
        };
        change(path, u"before"_s);
        change(output, u"keep"_s);
        QCOMPARE(exportTo(zip, pack({{u"linuxshun.ini"_s, path}}, u"1"_s, QDateTime::currentDateTime())), QString());
        QCOMPARE(unpack(zip, legacy), QString());
        QVERIFY(!unpack(zip, legacy).isEmpty());
        QVERIFY(!apply(legacy, output, session.path()).isEmpty());
        QCOMPARE(profile::consume(session.path(), output), QString());
        QVERIFY(QFileInfo::exists(legacy + u"/backup.json"_s));
        for (bool corrupt : {true, false}) {
            auto txn = profile::Restore::create(session.path());
            QVERIFY(txn);
            QCOMPARE(txn->extract(zip), QString());
            QCOMPARE(txn->confirm(Part::Settings), QString());
            if (corrupt) change(txn->folder + u"/linuxshun.ini"_s, u"tamper"_s);
            QCOMPARE(profile::consume(session.path(), output).isEmpty(), !corrupt);
            QCOMPARE(QSettings(output, QSettings::IniFormat).value(u"Launcher/Test"_s).toString(), corrupt ? u"keep"_s : u"before"_s);
            change(output, u"keep"_s);
            QCOMPARE(profile::consume(session.path(), output), QString());
            QCOMPARE(QSettings(output, QSettings::IniFormat).value(u"Launcher/Test"_s).toString(), u"keep"_s);
        }
    }
    void reopenHistory()
    {
        const auto now = QDateTime::currentMSecsSinceEpoch();
        ClipStore store(session.filePath(u"history"_s));
        QVERIFY(store.open(now));
        QStringList lines;
        for (int i = 0; i != 7; ++i) {
            lines.prepend(u"test 文本 %1"_s.arg(i));
            QVERIFY(store.add({.text = lines.first()}, now - 7 + i) > 0);
        }
        store.flush();
        store.close();
        QVERIFY(store.open(now));
        QCOMPARE(store.clips().size(), 7U);
        for (int i = 0; i != 7; ++i) QCOMPARE(store.clips().at(i).text, lines.at(i));
        store.close();
    }
    void sealedBackup() { sealsThePasswords(); }
private:
#include "sealTest.inc"
};
QTEST_GUILESS_MAIN(DataTest)
#include "DataTest.moc"
