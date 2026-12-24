#include "Backup.h"
#include "Clipboard.h"
#include "FileIconProvider.h"
#include "History.h"
#include "Launcher.h"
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

using namespace Qt::StringLiterals;
using namespace ws;

namespace {
int render(const QString& type, const QString& file, const QVariantMap& inputs, WindowFrame& frame)
{
    bool warnings = false;
    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const auto&) { warnings = true; });
    engine.addImageProvider(u"fileicon"_s, new FileIconProvider);
    engine.setInitialProperties(inputs);
    engine.loadFromModule(u"WinShun"_s, type);
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0));
    if (!window)
        return 2;
    frame.setWindow(window);
    if (auto* p = inputs.value(u"placement"_s).value<Placement*>())
        p->setWindow(window);
    if (auto* e = inputs.value(u"editor"_s).value<SettingsEditor*>()) {
        e->setWindow(window);
        if (!QMetaObject::invokeMethod(window, "showClipboardPage")
            || window->property("currentPage") != window->property("clipboardPage"))
            return 13;
        qInfo("SettingsWindow switched to clipboard preferences");
        if (!QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, u"general"_s), Q_ARG(QVariant, QVariant()))
            || window->property("currentPage") != window->property("generalPage"))
            return 14;
    }
    if (auto* l = inputs.value(u"launcher"_s).value<Launcher*>()) {
        l->setWindow(window);
        l->setQuery(u"项目"_s);
    }
    window->show();
    QTimer::singleShot(1200, window, [&] {
        const auto image = window->grabWindow();
        if (image.isNull() || !image.save(file)) {
            qCritical("Could not save offscreen window");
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
    const int original = editor.maxRows();
    editor.setMaxRows(original == 7 ? 8 : 7);
    QSettings saved(Settings::filePath(), QSettings::IniFormat);
    if (saved.value(u"Appearance/MaxRows"_s).toInt() != editor.maxRows())
        return 5;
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
        return 6;
    int age = 12;
    for (auto line : {u"周五前确认评审时间，整理反馈意见", u"会议纪要  |  产品设计与研发", u"git status --short",
                      u"设计规范与组件库", u"#3875D7", u"明天下午三点，在二楼会议室讨论原型。", u"项目资料整理完成"})
        if (store.add({.text = QString(line)}, now - 60000 * age--) <= 0)
            return 7;
    Clipboard clipboard(&store, nullptr);
    WindowFrame frame(false);
    Placement placement(Settings::filePath(), clips ? u"Clipboard"_s : u"Launcher"_s);
    QVariantMap props {{u"frame"_s, QVariant::fromValue(&frame)}, {u"placement"_s, QVariant::fromValue(&placement)},
                       {u"clipboard"_s, QVariant::fromValue(&clipboard)}};
    if (clips) {
        clipboard.setActive(true);
        clipboard.setQuery(u"会议"_s);
        if (clipboard.items()->count() != 2)
            return 8;
        clipboard.setQuery({});
        qInfo() << "Clipboard rows" << clipboard.items()->count();
        if (clipboard.items()->count() != 7)
            return 9;
        return render(u"ClipboardWindow"_s, file, props, frame);
    }
    History history(Settings::profile() + u"/recent.json"_s);
    Launcher launcher(nullptr, nullptr, nullptr, nullptr, &history);
    FileIndex index(0); // 强制映射存储，连同中文文件名匹配一起验证
    const auto root = index.addRoot("/home/demo/文档");
    for (auto name : {"项目计划", "季度项目总结.pdf", "项目进度表.xlsx", "项目管理手册.docx", "项目会议纪要.txt", "预算表.xlsx"})
        index.add(root, name, std::string_view(name) == "项目计划" ? EntryFlag::Directory : 0);
    WorkerPool workers(2);
    const auto match = [&](const QString& query) {
        const auto lock = index.readLock();
        const auto parsed = parseQuery(query);
        return searchNames(index, NameMatcher(parsed), {}, workers, [] { return false; });
    };
    const auto found = match(u"项目"_s);
    const auto pinyin = match(u"xiangmu"_s);
    const auto memory = index.memoryUse();
    qInfo() << "Search hits, pinyin hits, mapped bytes" << found.totalMatches << pinyin.totalMatches << memory.mappedFiles;
    if (found.totalMatches != 5 || pinyin.totalMatches != 5 || memory.mappingFailures || !memory.mappedFiles)
        return 12;
    SearchResults rows;
    for (const auto& hit : found.hits) {
        const QString name = wtf8::toQString(index.name(hit.id));
        rows.append({.name = name, .path = u"/home/demo/文档/"_s + name, .isDir = index.scan(hit.id).isDir(),
                     .modified = static_cast<std::uint32_t>(now / 1000 - 86400 * rows.size())});
    }
    launcher.results()->assign(std::move(rows), {u"项目"_s});
    qInfo() << "Launcher result rows" << launcher.results()->count();
    if (launcher.results()->count() != 5)
        return 10;
    props.insert(u"launcher"_s, QVariant::fromValue(&launcher));
    return render(u"Main"_s, file, props, frame);
}
}

int main(int argc, char** argv)
{
    if (qgetenv("QT_QPA_PLATFORM") != "offscreen" || argc != 5 || QByteArray(argv[3]) != "--profile"
        || QByteArray(argv[4]) != qgetenv("HOME") || !QFileInfo::exists(QString::fromLocal8Bit(argv[4]) + u"/.preview")) {
        qCritical("Use run-preview.sh with an isolated offscreen profile");
        return 1;
    }
    qmlruntime::prepare();
    QGuiApplication app(argc, argv);
    app.setApplicationName(u"WinShun"_s);
    app.setApplicationDisplayName(u"Win顺"_s);
    app.setQuitOnLastWindowClosed(false);
    QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));
    Settings::useProfile(app.arguments().at(4));
    const std::wstring sample = L"项目\U00020000";
    if (wtf8::wview(wtf8::view(sample)) != sample)
        return 11;
    QIcon::setThemeSearchPaths({u"/usr/share/icons"_s});
    QIcon::setThemeName(u"breeze"_s);
    const auto font = uifont::initialize();
    qInfo() << "UI font" << font.value(u"family"_s).toString();
    if (font.value(u"family"_s).toString().isEmpty())
        return 15;
    phosphor::loadFonts();
    WindowFrame::setIcon(u"qrc:/branding/logo.svg"_s);
    const auto option = app.arguments().at(1);
    const QDir output(app.arguments().at(2));
    if (option == u"--preview-settings")
        return settings(output.filePath(u"settings.png"_s));
    if (option == u"--preview-clipboard" || option == u"--preview-search")
        return list(output.filePath(option == u"--preview-clipboard" ? u"clipboard.png"_s : u"search.png"_s),
                    option == u"--preview-clipboard");
    qCritical("Unknown preview option");
    return 1;
}
