#include "platform/Paster.h"
#include "Settings.h"
#include "Query.h"
#include "platform/WindowSearch.h"
#include <QMutex>
#include "Diagnostics.h"
#include "ProfileSafety.h"
#include "Unsupported.h"
#include "desktop/Select.h"
#include "desktop/WindowList.h"
#include <QCoreApplication>
#include "../../RemoteInput.h"
#include "../../input/InputBroker.h"
#include <QSettings>
#include "../../integration/Accessibility.h"
#include "../../integration/Bridge.h"
#include <QGuiApplication>
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <algorithm>
#include <QPointer>
#include <QWindow>
#include <linux/input-event-codes.h>

using namespace Qt::StringLiterals;
namespace ws { void showDesktopError(const QString&); }
namespace ws::win { void setOnTop(QWindow*, bool); }
namespace ws::paste {
using desktop::WindowInfo;
namespace {
const QString pasteClient = u"linuxshun.paste"_s;
QPointer<input::InputBroker> broker;
// “粘贴回原窗口”开关：只决定自动粘贴能不能用统一的授权。
class PasteSwitch final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool allowed READ allowed NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
public:
    explicit PasteSwitch(QObject* parent) : QObject(parent)
    {
        connect(broker, &input::InputBroker::changed, this, &PasteSwitch::changed);
    }
    bool allowed() const { return broker && broker->allowed(pasteClient); }
    bool available() const { return broker && broker->ready(pasteClient); }
    bool busy() const { return broker && broker->busy(); }
    QString problem() const
    {
        if (!allowed() || available()) return {};
        return broker->busy() ? broker->reason() : broker->reason() + tr("这次只复制，请按 Ctrl+V。");
    }
    Q_INVOKABLE void enable(bool on) { if (broker) broker->setAllowed(pasteClient, on); }
signals:
    void changed();
};
QPointer<PasteSwitch> keyboard;
std::function<void()> whenReady;
quint64 epoch=0;
QByteArray lastExternal;
QElapsedTimer lastKeys;
desktop::WindowList& windows() { return desktop::get<desktop::WindowList>(); }
std::optional<WindowInfo> activeWindow()
{
    for (auto& window : windows().windows())
        if (window.flags & WindowInfo::Active) return window;
    return {};
}
// 句柄是窗口的出现次序，窗口关掉后不会被别的窗口顶替。
HWND handleOf(const WindowInfo& window) { return reinterpret_cast<HWND>(quintptr(window.order)); }
std::optional<WindowInfo> lookup(HWND handle)
{
    auto window = handle ? windows().byOrder(reinterpret_cast<quintptr>(handle)) : std::nullopt;
    if (window && (window->flags & WindowInfo::Minimized)) return {};
    return window;
}
}

QObject* settings() { return keyboard; }
bool screenLocked() { return broker && broker->locked(); }
bool authorized() { return broker && broker->ready(pasteClient); }

QMutex tasksMutex;
SearchResults tasks;
void refreshTasks()
{
    SearchResults rows;
    auto list=windows().windows();
    std::ranges::sort(list,{},&WindowInfo::order);
    for (const auto& window : list) {
        if ((window.flags & WindowInfo::SkipTaskbar) || window.title.isEmpty() || window.id.isEmpty()) continue;
        SearchResult row;
        row.name=window.title;
        row.app=AppKind::Window;
        row.windowHandle=window.order;
        row.windowProcess=window.pid;
        row.target=window.app+u".desktop"_s;
        row.path=u"linuxshun-window:"_s+QString::fromLatin1(window.id);
        if (window.flags & WindowInfo::Active) rows.prepend(std::move(row));
        else rows.append(std::move(row));
        if (rows.size()==256) break;
    }
    QMutexLocker lock(&tasksMutex);
    tasks=std::move(rows);
}
void watchWindows(QObject* parent, wl_display*)
{
    const auto folder=Settings::dataDir();
    broker=&input::broker(folder);
    const auto file=folder+u"/input.ini"_s;
    {
        QSettings stored(file,QSettings::IniFormat);
        // 以前授权过自动粘贴的，沿用开着。
        if (!stored.contains(u"PasteAllowed"_s))
            stored.setValue(u"PasteAllowed"_s,QFile::exists(folder+u"/paste.restore"_s));
    }
    broker->attach(pasteClient,QObject::tr("自动粘贴"),quint32(QCoreApplication::applicationPid()),
        {{true,false},
         [file] { return input::Access{QSettings(file,QSettings::IniFormat).value(u"PasteAllowed"_s).toBool(),false}; },
         [file](bool on) {
             QSettings(file,QSettings::IniFormat).setValue(u"PasteAllowed"_s,on);
             if (on && broker) broker->connectInput();
         },{},true});
    keyboard=new PasteSwitch(parent);
    auto* list = &windows();
    QObject::connect(list,&desktop::WindowList::changed,parent,refreshTasks);
    QObject::connect(list,&desktop::WindowList::activeChanged,parent,[] {
        refreshTasks();
        const auto front=activeWindow();
        if (front && front->pid!=QCoreApplication::applicationPid() && front->id!=lastExternal) {
            lastExternal=front->id;
            ++epoch;
        }
    });
    if (whenReady) std::exchange(whenReady,{})();
}

quint64 focusEpoch() { return epoch; }
void typeText(QObject* parent,HWND target,QString text,std::function<bool()> valid,std::function<void(bool)> done)
{
    if (!authorized() || !isForeground(target)) return done(false);
    auto strokes=broker->strokes(text);
    if (strokes.empty()) return done(false);
    auto* clock=new QTimer(parent);
    QObject::connect(clock,&QTimer::timeout,clock,[=,i=0,stamp=epoch]() mutable {
        const bool ok=valid() && authorized() && epoch==stamp && isForeground(target)
            && !modifiersDown() && broker->perform(pasteClient,strokes.at(i)).isEmpty();
        if (!ok || ++i==strokes.size()) {
            clock->stop();
            clock->deleteLater();
            done(ok);
        }
    });
    clock->start(10);
}
bool copySelection(HWND target)
{
    return authorized() && target && isForeground(target) && !modifiersDown() && broker->perform(pasteClient,{KEY_LEFTCTRL,KEY_C}).isEmpty();
}
bool fullscreen() { const auto front = activeWindow(); return front && (front->flags & WindowInfo::FullScreen); }
bool sending() { return lastKeys.isValid() && lastKeys.elapsed()<150; }
HWND foreground()
{
    if (screenLocked()) return nullptr;
    if (!windows().support()) { unsupported("PlasmaWindowManagement: check X-KDE-Wayland-Interfaces"); return nullptr; }
    const auto window = activeWindow();
    if (!window || (window->flags & WindowInfo::Minimized) || window->id.isEmpty()
        || window->pid == QCoreApplication::applicationPid() || window->app.isEmpty()
        || window->app.size() > 256 || window->app.contains(u'/')
        || window->app == u"org.kde.plasmashell" || window->app.startsWith(u"org.freedesktop.impl.portal.")
        || window->app.contains(u"kscreenlocker")) return nullptr;
    return handleOf(*window);
}
QString source()
{
    if (const auto window = lookup(foreground())) return window->app;
    return {};
}
std::wstring programNameOf(HWND target)
{
    if (const auto window = lookup(target)) return window->app.toStdWString();
    return {};
}
// 只处理本程序自己的窗口，按标题对应。
void keepAbove(QWindow* window, bool on)
{
    if (!windows().support()) return unsupported("Keep above: check X-KDE-Wayland-Interfaces");
    const auto apply = [window = QPointer(window), on] {
        if (!window) return false;
        for (const auto& shown : windows().windows()) {
            if (shown.pid != QCoreApplication::applicationPid() || shown.title != window->title()) continue;
            if (bool(shown.flags & WindowInfo::KeepAbove) != on)
                windows().request(shown.id, desktop::WindowList::Action::ToggleKeepAbove);
            return true;
        }
        return false;
    };
    if (apply()) return;
    auto* later = new QObject(window); // 还没映射，出现后再设
    QObject::connect(&windows(), &desktop::WindowList::changed, later, [apply, later] {
        if (!apply()) return;
        QObject::disconnect(&windows(), nullptr, later, nullptr);
        later->deleteLater();
    });
}
HWND usableTarget(HWND target) { return lookup(target) ? target : nullptr; }
bool isForeground(HWND target) { return target && target == foreground() && !QGuiApplication::focusWindow(); }
void activate(HWND target)
{
    const auto window = lookup(target);
    if (!window || screenLocked()) return;
    const auto front = activeWindow();
    if (!front || front->id == window->id || front->pid == QCoreApplication::applicationPid())
        windows().request(window->id, desktop::WindowList::Action::Activate);
}
bool readsClipboardOnActivation(HWND) { return false; }
bool reactivate(HWND) { return false; }

bool sendPasteKeys(HWND target, std::span<const std::wstring> apps)
{
    if (!authorized() || !isForeground(target)) return false;
    const auto program = programNameOf(target);
    const auto id = QString::fromStdWString(program).toLower();
    const auto name = id.section(u'.',-1);
    const bool insert = pastekeys::forTarget({},program,apps) == pastekeys::Keys::ShiftInsert
        || pastekeys::forTarget({},name.toStdWString(),apps) == pastekeys::Keys::ShiftInsert;
    lastKeys.start();
    const QList<unsigned> keys = insert ? QList<unsigned>{KEY_LEFTSHIFT,KEY_INSERT}
        : RemoteInput::isTerminal(name) ? QList<unsigned>{KEY_LEFTCTRL,KEY_LEFTSHIFT,KEY_V} : QList<unsigned>{KEY_LEFTCTRL,KEY_V};
    return broker->perform(pasteClient,keys).isEmpty();
}
}
namespace ws::windowsearch {
#include "windowMatching.inc"
SearchResults snapshot(Own own)
{
    QMutexLocker lock(&paste::tasksMutex);
    auto rows=paste::tasks;
    lock.unlock();
    if (own==Own::Excluded) rows.removeIf([](const auto& row){return row.windowProcess==QCoreApplication::applicationPid();});
    return rows;
}
bool current(const SearchResult& row)
{
    QMutexLocker lock(&paste::tasksMutex);
    return row.isWindow() && std::ranges::any_of(paste::tasks,[&](const auto& w){
        return w.windowHandle==row.windowHandle && w.path==row.path && w.windowProcess==row.windowProcess;
    });
}
Activation activate(const SearchResult& row)
{
    if (!current(row)) return Activation::Gone;
    const auto window=paste::windows().byOrder(row.windowHandle);
    if (!window) return Activation::Gone;
    if (paste::screenLocked()) return Activation::Refused;
    paste::windows().request(window->id,ws::desktop::WindowList::Action::Activate);
    return Activation::Switched;
}
}

#include "../../integration/Focus.inc"
#include "Paster.moc"
void ws::win::setOnTop(QWindow* window, bool on) { ws::paste::keepAbove(window, on); }
