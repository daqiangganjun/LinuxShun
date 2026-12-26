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
QString tokenPath() { return Settings::dataDir() + u"/paste.restore"_s; }
QPointer<RemoteInput> keyboard;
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
bool screenLocked() { return keyboard && keyboard->isLocked(); }
bool authorized() { return keyboard && keyboard->available() && !screenLocked(); }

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
    keyboard = new RemoteInput(parent,tokenPath(),RemoteInput::Capability::Keyboard,[](bool again) {
        return again ? QObject::tr("键盘连接中断，正在重连。当前仅复制，请按 Ctrl+V。")
                     : QObject::tr("没有拿到模拟按键的授权，这次只复制了。请重新打开“粘贴回原窗口”，在系统的“远程控制”窗口里点允许。");
    });
    QObject::connect(keyboard,&RemoteInput::failure,parent,[](const QString& stage,const QString& message,bool) {
        diagnostics::record(u"clipboard-portal"_s, {{u"stage"_s,stage},{u"copy_only"_s,true}});
        showDesktopError(message);
    });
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
    if (profile::safeFile(tokenPath()) && QFile::exists(tokenPath())) keyboard->enable(true);
}

quint64 focusEpoch() { return epoch; }
void typeText(QObject* parent,HWND target,QString text,std::function<bool()> valid,std::function<void(bool)> done)
{
    if (!authorized() || !isForeground(target)) return done(false);
    auto strokes=keyboard->strokes(text);
    if (strokes.empty()) return done(false);
    auto* clock=new QTimer(parent);
    QObject::connect(clock,&QTimer::timeout,clock,[=,i=0,stamp=epoch]() mutable {
        const bool ok=valid() && authorized() && epoch==stamp && isForeground(target)
            && !modifiersDown() && keyboard->send(strokes.at(i));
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
    return authorized() && target && isForeground(target) && !modifiersDown() && keyboard->send({KEY_LEFTCTRL,KEY_C});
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
    if (insert) return keyboard->send({KEY_LEFTSHIFT,KEY_INSERT});
    if (RemoteInput::isTerminal(name)) return keyboard->send({KEY_LEFTCTRL,KEY_LEFTSHIFT,KEY_V});
    return keyboard->send({KEY_LEFTCTRL,KEY_V});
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
void ws::win::setOnTop(QWindow* window, bool on) { ws::paste::keepAbove(window, on); }
