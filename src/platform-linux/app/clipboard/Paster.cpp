#include "platform/Paster.h"
#include "Settings.h"
#include "Query.h"
#include "platform/WindowSearch.h"
#include <QMutex>
#include "Diagnostics.h"
#include "ProfileSafety.h"
#include "Unsupported.h"
#include <KWayland/Client/registry.h>
#include <KWayland/Client/plasmawindowmanagement.h>
#include <QCoreApplication>
#include "../../RemoteInput.h"
#include "../../integration/Accessibility.h"
#include "../../integration/Bridge.h"
#include <QGuiApplication>
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QPointer>
#include <QWindow>
#include <linux/input-event-codes.h>

using namespace Qt::StringLiterals;
namespace ws { void showDesktopError(const QString&); }
namespace ws::win { void setOnTop(QWindow*, bool); }
namespace ws::paste {
using namespace KWayland::Client;
namespace {
QString tokenPath() { return Settings::dataDir() + u"/paste.restore"_s; }
QPointer<RemoteInput> keyboard;
QPointer<PlasmaWindowManagement> manager;
std::function<void()> whenReady;
QHash<quintptr,QPointer<PlasmaWindow>> targets;
quintptr nextId = 0;
quint64 epoch=0;
QByteArray lastExternal;
QElapsedTimer lastKeys;
PlasmaWindow* lookup(HWND handle)
{
    auto window = targets.value(reinterpret_cast<quintptr>(handle));
    return window && window->isValid() && !window->isMinimized() && manager && manager->windows().contains(window)
        ? window.data() : nullptr;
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
    if (manager) for (auto* window : manager->windows()) {
        if (!window->isValid() || window->skipTaskbar() || window->title().isEmpty() || window->uuid().isEmpty()) continue;
        auto id=targets.key(window);
        if (!id) {
            id=++nextId;
            targets.insert(id,window);
            QObject::connect(window,&QObject::destroyed,[id]{targets.remove(id);});
        }
        SearchResult row;
        row.name=window->title();
        row.app=AppKind::Window;
        row.windowHandle=id;
        row.windowProcess=window->pid();
        row.target=window->appId()+u".desktop"_s;
        row.path=u"linuxshun-window:"_s+QString::fromLatin1(window->uuid());
        if (window->isActive()) rows.prepend(std::move(row));
        else rows.append(std::move(row));
        if (rows.size()==256) break;
    }
    QMutexLocker lock(&tasksMutex);
    tasks=std::move(rows);
}
void watchWindows(QObject* parent, wl_display* display)
{
    keyboard = new RemoteInput(parent,tokenPath(),RemoteInput::Capability::Keyboard,[](bool again) {
        return again ? QObject::tr("键盘连接中断，正在重连。当前仅复制，请按 Ctrl+V。")
                     : QObject::tr("没有拿到模拟按键的授权，这次只复制了。请重新打开“粘贴回原窗口”，在系统的“远程控制”窗口里点允许。");
    });
    QObject::connect(keyboard,&RemoteInput::failure,parent,[](const QString& stage,const QString& message,bool) {
        diagnostics::record(u"clipboard-portal"_s, {{u"stage"_s,stage},{u"copy_only"_s,true}});
        showDesktopError(message);
    });
    auto* registry = new Registry(parent);
    QObject::connect(registry,&Registry::plasmaWindowManagementAnnounced,registry,[registry](quint32 id, quint32 version) {
        manager = registry->createPlasmaWindowManagement(id,version,registry);
        if (manager && whenReady) std::exchange(whenReady,{})();
        QObject::connect(manager,&PlasmaWindowManagement::windowCreated,registry,[registry](PlasmaWindow* window) {
            QObject::connect(window,&PlasmaWindow::titleChanged,registry,refreshTasks);
            QObject::connect(window,&PlasmaWindow::appIdChanged,registry,refreshTasks);
            QObject::connect(window,&PlasmaWindow::skipTaskbarChanged,registry,refreshTasks);
            QObject::connect(window,&PlasmaWindow::unmapped,registry,refreshTasks,Qt::QueuedConnection);
            refreshTasks();
        });
        QObject::connect(manager,&PlasmaWindowManagement::activeWindowChanged,registry,[] {
            refreshTasks();
            auto* front=manager->activeWindow();
            if (front && front->pid()!=QCoreApplication::applicationPid() && front->uuid()!=lastExternal) {
                lastExternal=front->uuid();
                ++epoch;
            }
        });
    });
    registry->create(display);
    registry->setup();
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
bool fullscreen() { return manager && manager->activeWindow() && manager->activeWindow()->isFullscreen(); }
bool sending() { return lastKeys.isValid() && lastKeys.elapsed()<150; }
HWND foreground()
{
    if (screenLocked()) return nullptr;
    if (!manager) { unsupported("PlasmaWindowManagement: check X-KDE-Wayland-Interfaces"); return nullptr; }
    auto* window = manager->activeWindow();
    if (!window || !window->isActive() || !window->isValid() || window->isMinimized() || window->uuid().isEmpty()
        || window->pid() == QCoreApplication::applicationPid() || window->appId().isEmpty()
        || window->appId().size() > 256 || window->appId().contains(u'/')
        || window->appId() == u"org.kde.plasmashell" || window->appId().startsWith(u"org.freedesktop.impl.portal.")
        || window->appId().contains(u"kscreenlocker")) return nullptr;
    // 句柄只在同一个窗口对象与 UUID 的生命周期内有效，避免重用地址。
    auto id = targets.key(window);
    if (!id) {
        id = ++nextId;
        targets.insert(id,window);
        QObject::connect(window,&QObject::destroyed,[id]{ targets.remove(id); });
    }
    return reinterpret_cast<HWND>(id);
}
QString source()
{
    if (auto* window = lookup(foreground())) return window->appId();
    return {};
}
std::wstring programNameOf(HWND target)
{
    if (auto* window = lookup(target)) return window->appId().toStdWString();
    return {};
}
// 只处理本程序自己的窗口，按标题对应。
void keepAbove(QWindow* window, bool on)
{
    if (!manager) return unsupported("Keep above: check X-KDE-Wayland-Interfaces");
    const auto apply = [window = QPointer(window), on](PlasmaWindow* shown) {
        if (!window || shown->pid() != QCoreApplication::applicationPid() || shown->title() != window->title()) return false;
        if (shown->isKeepAbove() != on) shown->requestToggleKeepAbove();
        return true;
    };
    if (std::ranges::any_of(manager->windows(), apply)) return;
    auto* later = new QObject(window); // 还没映射，出现后再设
    const auto once = [apply, later](PlasmaWindow* shown) {
        if (apply(shown)) later->deleteLater();
    };
    QObject::connect(manager, &PlasmaWindowManagement::windowCreated, later, [once, later](PlasmaWindow* shown) {
        QObject::connect(shown, &PlasmaWindow::titleChanged, later, [once, shown] { once(shown); });
        once(shown);
    });
}
HWND usableTarget(HWND target) { return lookup(target) ? target : nullptr; }
bool isForeground(HWND target) { return target && target == foreground() && !QGuiApplication::focusWindow(); }
void activate(HWND target)
{
    auto* window = lookup(target);
    if (!window || !manager || screenLocked()) return;
    auto* front = manager->activeWindow();
    if (!front || front == window || front->pid() == QCoreApplication::applicationPid()) window->requestActivate();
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
    auto* window=paste::targets.value(row.windowHandle).data();
    if (!window || !window->isValid()) return Activation::Gone;
    if (paste::screenLocked()) return Activation::Refused;
    window->requestActivate();
    return Activation::Switched;
}
}

#include "../../integration/Focus.inc"
void ws::win::setOnTop(QWindow* window, bool on) { ws::paste::keepAbove(window, on); }
