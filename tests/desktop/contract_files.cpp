// FileManager 的契约测试：替身和 Dolphin 后端跑同一份，只写临时目录。
#include "Contract.h"
#include "Fakes.h"

#include <QDir>
#include <QProcess>
#include <QFile>
#include <QGuiApplication>
#include <QTemporaryDir>

using namespace Qt::StringLiterals;
using namespace ws::desktop;

namespace ws::desktop {
std::unique_ptr<FileManager> makeDolphin();
std::unique_ptr<FileManager> makeNautilus();
}

class FilesContract : public QObject {
    Q_OBJECT
    QTemporaryDir m_home;
    static QByteArray read(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static WindowInfo window(const QString& app)
    {
        WindowInfo info;
        info.app = app;
        return info;
    }
    static void hidden(FileManager& files)
    {
        QVERIFY(files.showHidden(true).value_or(false));
        QVERIFY(files.showHidden().value_or(false));
        QVERIFY(!files.showHidden(false).value_or(true));
        QVERIFY(!files.showHidden().value_or(true));
    }
private slots:
    void initTestCase()
    {
        qputenv("XDG_DATA_HOME", (m_home.path() + u"/data"_s).toUtf8());
        QDir().mkpath(m_home.path() + u"/data/kio/servicemenus"_s);
    }
    void fake()
    {
        fakes::FakeFileManager files;
        contract::backend(files);
        hidden(files);
    }
    void dolphin()
    {
        const auto files = makeDolphin();
        contract::backend(*files);
        QVERIFY(files->support());
        QVERIFY(files->owns(window(u"org.kde.dolphin"_s)));
        QVERIFY(!files->owns(window(u"org.kde.kate"_s)));
        hidden(*files);
    }
    void menus()
    {
        const auto files = makeDolphin();
        const auto dir = m_home.path() + u"/data/kio/servicemenus/"_s;
        QFile foreign(dir + u"linuxshun-plugin-mine.desktop"_s);
        QVERIFY(foreign.open(QIODevice::WriteOnly));
        foreign.write("[Desktop Entry]\n");
        foreign.close();
        const MenuEntry entry{u"a.b-run"_s, u"运行"_s, u"icon"_s, {u"/opt/x y/app"_s, u"--plugin-files"_s, u"a.b/run"_s},
                              {u"text/plain"_s}, u"Run"_s, 2};
        QVERIFY(files->syncMenus({entry}));
        const auto text = read(dir + u"linuxshun-plugin-a.b-run.desktop"_s);
        QVERIFY(text.contains("Exec=\"/opt/x y/app\" --plugin-files a.b/run %F\n"));
        QVERIFY(text.contains("Name[en]=Run\n"));
        QVERIFY(files->syncMenus({})); // 只删带本程序标记的
        QVERIFY(!QFile::exists(dir + u"linuxshun-plugin-a.b-run.desktop"_s));
        QVERIFY(foreign.exists());
        auto clash = entry;
        clash.id = u"mine"_s;
        QVERIFY(!files->syncMenus({clash}));
        QCOMPARE(read(foreign.fileName()), QByteArray("[Desktop Entry]\n"));
    }
    void nautilusScripts()
    {
        const auto files = makeNautilus();
        const auto dir = m_home.path() + u"/data/nautilus/scripts/"_s;
        QVERIFY(QDir().mkpath(dir));
        QFile foreign(dir + u"Mine"_s);
        QVERIFY(foreign.open(QIODevice::WriteOnly));
        foreign.write("#!/bin/sh\n");
        foreign.close();
        // 脚本真正跑一遍：带空格和引号的选中项原样传给程序。
        const auto seen = m_home.path() + u"/seen"_s;
        const auto program = m_home.path() + u"/it's here"_s;
        QFile tool(program);
        QVERIFY(tool.open(QIODevice::WriteOnly));
        tool.write("#!/bin/sh\nprintf '%s\\n' \"$@\" >\"" + seen.toUtf8() + "\"\n");
        tool.close();
        QVERIFY(tool.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const MenuEntry entry{u"run"_s, u"Run/it"_s, {}, {program, u"--plugin-files"_s}, {u"text/plain"_s}, u"Run/it"_s, 2};
        QVERIFY(files->syncMenus({entry}));
        QProcess script;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(u"NAUTILUS_SCRIPT_SELECTED_FILE_PATHS"_s, u"/a b/*\n/c\n"_s);
        script.setProcessEnvironment(env);
        script.start(dir + u"Run／it"_s, QStringList());
        QVERIFY(script.waitForFinished(5000));
        QCOMPARE(read(seen), QByteArray("--plugin-files\n/a b/*\n/c\n"));
        QVERIFY(files->syncMenus({}));
        QVERIFY(!QFile::exists(dir + u"Run／it"_s));
        QVERIFY(foreign.exists());
        auto clash = entry;
        clash.english = clash.title = u"Mine"_s;
        QVERIFY(!files->syncMenus({clash}));
    }
    void missingFileManager()
    {
        const auto path = qgetenv("PATH");
        const auto data = qgetenv("XDG_DATA_HOME");
        qputenv("PATH", m_home.path().toUtf8());
        qputenv("XDG_DATA_HOME", (m_home.path() + u"/none"_s).toUtf8());
        QCOMPARE(contract::missing([] { return makeDolphin(); }), 0);
        qputenv("PATH", path);
        qputenv("XDG_DATA_HOME", data);
    }
};

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    FilesContract test;
    return QTest::qExec(&test, argc, argv);
}
#include "contract_files.moc"
