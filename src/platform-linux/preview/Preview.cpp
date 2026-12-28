#include "decor/WindowDecor.h"
#include "Backup.h"
#include "Clipboard.h"
#include "ClipImportJob.h"
#include "FileIconProvider.h"
#include "History.h"
#include "Launcher.h"
#include "Session.h"
#include "PreviewSearch.h"
#include "PreviewAdaptation.h"
#include "NameSearch.h"
#include "Phosphor.h"
#include "Placement.h"
#include "QmlRuntime.h"
#include "SettingsEditor.h"
#include "UiFont.h"
#include "Updater.h"
#include "WindowFrame.h"
#include "WorkerPool.h"
#include "Wtf8.h"

#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QSettings>
#include <QTimer>
#include <QThread>

using namespace Qt::StringLiterals;
using namespace ws;

namespace {
int failure(int code, const char* reason)
{
    qCritical("Preview failed (%d): %s", code, reason);
    return code;
}

bool completed(auto pending)
{
    QDeadlineTimer limit(3000);
    while (pending() && !limit.hasExpired()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (pending()) QThread::msleep(2);
    }
    return !pending();
}

int render(const QString& type, const QString& file, const QVariantMap& inputs, WindowFrame& frame)
{
    bool warnings = false;
    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const auto&) { warnings = true; });
    engine.addImageProvider(u"fileicon"_s, new FileIconProvider);
    engine.setInitialProperties(inputs);
    engine.loadFromModule(u"LinuxShun"_s, type);
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0));
    if (!window)
        return failure(2, "QML root window was not created");
    frame.setWindow(window);
    if (auto* p = inputs.value(u"placement"_s).value<Placement*>())
        p->setWindow(window);
    if (auto* e = inputs.value(u"editor"_s).value<SettingsEditor*>()) {
        e->setWindow(window);
        if (!QMetaObject::invokeMethod(window, "showClipboardPage")
            || window->property("currentPage") != window->property("clipboardPage"))
            return failure(13, "Failed to open clipboard preferences");
        qInfo("SettingsWindow switched to clipboard preferences");
        if (!QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, u"general"_s), Q_ARG(QVariant, QVariant()))
            || window->property("currentPage") != window->property("generalPage"))
            return failure(14, "Failed to open general preferences");
    }
    if (auto* l = inputs.value(u"launcher"_s).value<Launcher*>()) {
        l->setWindow(window);
        l->setQuery(u"项目"_s);
    }
    window->show();
    QTimer::singleShot(1200, window, [&] {
        if (!window->isExposed() || !window->winId()) {
            qCritical("Preview window was not exposed");
            QCoreApplication::exit(17);
            return;
        }
        qInfo() << "Exposed window" << window->winId();
        const auto image = window->grabWindow();
        const auto small = image.scaled(32, 32, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        bool content = false;
        for (int y = 0; y < small.height() && !content; ++y)
            for (int x = 0; x < small.width(); ++x)
                if (small.pixel(x, y) != small.pixel(0, 0))
                    content = true;
        if (!content || image.width() < 300 || image.height() < 200 || QFileInfo(file).isSymLink() || !image.save(file)) {
            qCritical("Could not save preview window");
            QCoreApplication::exit(3);
            return;
        }
        qInfo().noquote() << "Captured" << type << window->metaObject()->className() << image.size() << file;
        QCoreApplication::exit(warnings ? 4 : 0);
    });
    return QCoreApplication::exec();
}

int settings(const QString& file)
{
    Settings prefs;
    prefs.explorerMenu = false;
    prefs.uriProtocol = false;
    SettingsEditor editor(prefs, u"software"_s);
    if (!prefs.saveChecked()) return failure(30, "Cannot save isolated settings");
    const int original = editor.maxRows();
    editor.setMaxRows(original == 7 ? 8 : 7);
    QSettings saved(Settings::filePath(), QSettings::IniFormat);
    if (saved.value(u"Appearance/MaxRows"_s).toInt() != editor.maxRows())
        return failure(5, "MaxRows did not persist");
    qInfo() << "SettingsEditor persisted MaxRows" << editor.maxRows();
    editor.setMaxRows(original);
    WindowFrame frame(true);
    Updater updater;
    Backup backup;
    return render(u"SettingsWindow"_s, file, {
        {u"editor"_s, QVariant::fromValue(&editor)}, {u"frame"_s, QVariant::fromValue(&frame)},
        {u"updater"_s, QVariant::fromValue(&updater)}, {u"backup"_s, QVariant::fromValue(&backup)}}, frame);
}

int list(const QString& file, bool clips)
{
    const auto now = QDateTime::currentMSecsSinceEpoch();
    ClipStore store(Settings::profile() + u"/history"_s);
    if (!store.open(now))
        return failure(6, "Cannot open the preview history");
    int age = 12;
    for (auto line : {u"周五前确认评审时间，整理反馈意见", u"会议纪要  |  产品设计与研发", u"git status --short",
                      u"设计规范与组件库", u"#3875D7", u"明天下午三点，在二楼会议室讨论原型。", u"项目资料整理完成"})
        if (store.add({.text = QString(line)}, now - 60000 * age--) <= 0)
            return failure(7, "Cannot insert a sample clipboard entry");
    Clipboard clipboard(&store, nullptr);
    WindowFrame frame(false);
    Placement placement(Settings::filePath(), clips ? u"Clipboard"_s : u"Launcher"_s);
    QVariantMap props {{u"frame"_s, QVariant::fromValue(&frame)}, {u"placement"_s, QVariant::fromValue(&placement)},
                       {u"clipboard"_s, QVariant::fromValue(&clipboard)}};
    if (file.isEmpty()) {
        Settings prefs;
        prefs.explorerMenu = false;
        prefs.uriProtocol = false;
        SettingsEditor editor(prefs, u"software"_s);
        const auto key = editor.clipboardDoubleTap();
        if (editor.recordClipboardDoubleTap(Qt::Key_F8, 0).isEmpty() || editor.clipboardDoubleTap() != key)
            return failure(24, "Unsupported double-tap key changed the shortcut or returned no error");
        const QString filePath = Settings::profile() + u"/copyq_tab_YQ==.dat"_s;
        QFile tab(filePath);
        if (!tab.open(QIODevice::NewOnly | QIODevice::WriteOnly)) return failure(25, "Cannot create the CopyQ tab fixture");
        tab.close();
        if (clipimport::sourceOf(Settings::profile()) != clipimport::Source::CopyQ
            || clipimport::sourceOf(filePath) != clipimport::Source::CopyQ || editor.clipboardImportAsksSplit(filePath))
            return failure(26, "CopyQ source or split detection failed");
        int finished = 0;
        bool unread = false;
        ClipImportJob job(&store);
        QObject::connect(&editor, &SettingsEditor::clipboardImportRequested, &job, [&](const QString& path, int) {
            job.start(path, clipimport::Split::Lines);
        });
        QObject::connect(&job, &ClipImportJob::finished, &editor, [&](const clipimport::Report& report, const QString& group) {
            ++finished;
            unread = report.added == 0 && !report.unread.isEmpty();
            editor.setClipboardImportDone(report, group);
        });
        editor.importClipboard(filePath, 0);
        if (!completed([&] { return editor.clipboardImporting(); }))
            return failure(27, "CopyQ import did not finish");
        if (finished != 1 || !unread || editor.clipboardImportMessage().isEmpty())
            return failure(27, "Expected one unread CopyQ tab and a completion message");
        qInfo("CopyQ import reported an unread tab");

        const auto client = Settings::profile() + u"/claude"_s;
        QFile blocker(client);
        if (!blocker.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return failure(28, "Cannot create the private skill installation fixture");
        blocker.close();
        for (int attempt = 0; attempt < 2; ++attempt) {
            editor.installMcpSkill(u"claude-code"_s);
            if (!editor.mcpSkillBusy())
                return failure(28, "Skill installer did not start, check the bundled ws executable");
            if (!completed([&] { return editor.mcpSkillBusy(); }))
                return failure(28, "Timed out waiting for the ws skill callback");
            const auto target = client + u"/skills/linuxshun/SKILL.md"_s;
            if (editor.mcpMessage().isEmpty() || (QFileInfo(target).size() > 0) != (attempt == 1))
                return failure(28, "Unexpected skill installation result or missing status message");
            if (!attempt && !blocker.remove())
                return failure(28, "Cannot clear the private installation blocker");
        }
        qInfo("Verified failed skill installation and successful retry in the preview profile");
        Updater updater;
        updater.check(true);
        if (updater.checking() || updater.problem().isEmpty()) return failure(29, "Preview update check was not rejected locally");
        clipboard.setState(true, false, {});
        int starts = 0, failures = 0, successes = 0;
        QObject::connect(&clipboard, &Clipboard::clipboardWriteStarted, [&] { ++starts; });
        QObject::connect(&clipboard, &Clipboard::clipboardWritten, [&](qint64 seq) { seq ? ++successes : ++failures; });
        QImage image(8, 8, QImage::Format_ARGB32);
        image.fill(Qt::red);
        for (int i = 1; i <= 2; ++i) {
            clipboard.copyImage(image, true, true);
            if (starts != i || failures != i || successes)
                return failure(20, "Image write did not produce one start and one failure");
            clipboard.copyText(u"must not be recorded"_s, true);
            if (clipboard.items()->count() != 7 || !clipboard.flashing())
                return failure(21, "Failed text copy changed history or returned no feedback");
        }
        clipboard.recordImage(image, {});
        if (!completed([&] { return clipboard.items()->count() == 7; })
            || clipboard.items()->count() != 8 || starts != 2 || failures != 2)
            return failure(22, "Record-only image did not add exactly one item without writing the clipboard");
        qInfo("Two failed image writes paired, text rejected, record-only preserved");
        return PreviewSearch().verify(true) ? 0 : failure(23, "Search results or copy action status did not match");
    }
    if (clips) {
        clipboard.setActive(true);
        clipboard.setQuery(u"会议"_s);
        if (clipboard.items()->count() != 2)
            return failure(8, "Wrong number of filtered clipboard entries");
        clipboard.setQuery({});
        qInfo() << "Clipboard rows" << clipboard.items()->count();
        if (clipboard.items()->count() != 7)
            return failure(9, "Wrong number of clipboard entries");
        return render(u"ClipboardWindow"_s, file, props, frame);
    }
    PreviewSearch sample;
    if (!sample.verify())
        return failure(10, "Search verification failed");
    props.insert(u"launcher"_s, QVariant::fromValue(&sample.launcher));
    return render(u"Main"_s, file, props, frame);
}
}

int main(int argc, char** argv)
{
    if (argc != 5 || !QByteArray(argv[1]).startsWith("--preview-") || !QByteArray(argv[2]).startsWith('/'))
        return failure(1, "Expected a preview command, absolute output path and profile");
    const auto platform = qgetenv("QT_QPA_PLATFORM");
    const bool nested = platform == "wayland" && qgetenv("LINUXSHUN_NESTED") == "1"
        && qgetenv("WAYLAND_DISPLAY") == "wayland-nested"
        && qgetenv("XDG_RUNTIME_DIR") == qgetenv("WORK") + "/run";
    if (argc != 5 || QByteArray(argv[3]) != "--profile" || (!nested && platform != "offscreen")
        || !preview::prepareSession(QFile::decodeName(argv[4]))) {
        qCritical("Refusing preview profile: require a fresh private directory with no symlinks");
        return 1;
    }
    qmlruntime::prepare();
    QGuiApplication app(argc, argv);
    if (app.platformName().toLatin1() != platform)
        return failure(16, "Unexpected Qt platform");
    qInfo() << "QPA" << app.platformName();
    app.setApplicationName(u"linuxshun"_s);
    app.setApplicationDisplayName(u"LinuxShun"_s);
    app.setQuitOnLastWindowClosed(false);
    QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));
    Settings::useProfile(app.arguments().at(4));
    const std::wstring sample = L"项目\U00020000";
    if (wtf8::wview(wtf8::view(sample)) != sample)
        return failure(11, "UTF-16 path round trip failed");
    QIcon::setThemeSearchPaths({u"/usr/share/icons"_s});
    QIcon::setThemeName(u"breeze"_s);
    const auto font = uifont::initialize();
    qInfo() << "UI font" << font.value(u"family"_s).toString();
    if (font.value(u"family"_s).toString().isEmpty())
        return failure(15, "Cannot load the bundled interface font");
    phosphor::loadFonts();
    WindowFrame::setIcon(u"qrc:/branding/logo.png"_s);
    if (qEnvironmentVariable("PREVIEW_DARK") == u"1") decor::setColorScheme(Qt::ColorScheme::Dark);
    const auto option = app.arguments().at(1);
    const QDir output(app.arguments().at(2));
    if (output.canonicalPath() != output.absolutePath())
        return failure(18, "Output directory does not match its canonical path");
    if (option == u"--preview-actions")
        return list({}, true);
    if (option == u"--preview-adaptation")
        return previewAdaptation(output.filePath(u"adaptation.png"_s));
    if (option == u"--preview-settings")
        return settings(output.filePath(u"settings.png"_s));
    if (option == u"--preview-clipboard" || option == u"--preview-search")
        return list(output.filePath(option == u"--preview-clipboard" ? u"clipboard.png"_s : u"search.png"_s),
                    option == u"--preview-clipboard");
    qCritical("Unknown preview option");
    return 1;
}
