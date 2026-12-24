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
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QGuiApplication>
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QPointer>
#include <QSaveFile>
#include <QSocketNotifier>
#include <QTimer>
#include <QUuid>
#include <linux/input-event-codes.h>
#include <libei.h>
#include <xkbcommon/xkbcommon.h>

using namespace Qt::StringLiterals;
namespace ws { void showDesktopError(const QString&); }
namespace ws::paste {
using namespace KWayland::Client;
namespace {
const QString service = u"org.freedesktop.portal.Desktop"_s;
const QString portal = u"/org/freedesktop/portal/desktop"_s;
const QString remote = u"org.freedesktop.portal.RemoteDesktop"_s;
const QString request = u"org.freedesktop.portal.Request"_s;
const QString sessionInterface = u"org.freedesktop.portal.Session"_s;
QString tokenPath() { return Settings::dataDir() + u"/paste.restore"_s; }
QString handle() { return u"linuxshun_"_s + QUuid::createUuid().toString(QUuid::Id128); }

class Keyboard : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)
public:
    explicit Keyboard(QObject* parent) : QObject(parent)
    {
        timeout.setSingleShot(true);
        connect(&timeout, &QTimer::timeout, this, [this] { failed("timeout"); });
        bus.connect(u"org.freedesktop.ScreenSaver"_s,u"/ScreenSaver"_s,u"org.freedesktop.ScreenSaver"_s,
            u"ActiveChanged"_s,this,SLOT(lockChanged(bool)));
    }
    ~Keyboard() override { reset(); }
    bool available() const { return device != nullptr; }
    bool locked = false;
    bool busy() const { return timeout.isActive(); }
    QString problem() const { return message; }
    Q_INVOKABLE void enable(bool on)
    {
        retries=0;
        start(on);
    }
    void start(bool on)
    {
        reset();
        message.clear();
        if (!on) {
            if (QFile::exists(tokenPath()) && (!profile::safeFile(tokenPath()) || !QFile::remove(tokenPath())))
                message = tr("未能清除自动粘贴授权记录，请检查数据目录权限。");
            emit changed();
            return;
        }
        timeout.start(60000);
        emit changed();
        ask(u"CreateSession"_s, {{u"session_handle_token"_s,handle()}});
    }
#include "TypeKeys.inc"
    bool send(bool insert, bool terminal, bool copy=false)
    {
        if (!sender) return false;
        dispatch();
        if (!device || !sender || locked) return false;
        const auto stamp=generation;
        ei_device_start_emulating(device, ++sequence);
        auto key = [this](unsigned key, bool down) {
            ei_device_keyboard_key(device, key, down);
            ei_device_frame(device,ei_now(sender));
        };
        if (!insert) key(KEY_LEFTCTRL,true);
        if (insert || terminal) key(KEY_LEFTSHIFT,true);
        key(copy ? KEY_C : insert ? KEY_INSERT : KEY_V,true);
        key(copy ? KEY_C : insert ? KEY_INSERT : KEY_V,false);
        if (insert || terminal) key(KEY_LEFTSHIFT,false);
        if (!insert) key(KEY_LEFTCTRL,false);
        ei_device_stop_emulating(device);
        dispatch();
        return stamp==generation && device && !locked;
    }
signals:
    void changed();
private:
    QDBusConnection bus = QDBusConnection::sessionBus();
    QTimer timeout;
    QString path, session, method, message;
    ei* sender = nullptr;
    ei_device* device = nullptr;
    QSocketNotifier* notifier = nullptr;
    uint32_t sequence = 0;
    quint64 generation = 0;
    int retries = 0;

    void reset(bool keepSession=false)
    {
        ++generation;
        timeout.stop();
        if (!path.isEmpty()) {
            bus.disconnect(service,path,request,u"Response"_s,this,SLOT(response(uint,QVariantMap)));
            bus.send(QDBusMessage::createMethodCall(service,path,request,u"Close"_s));
            path.clear();
        }
        if (!session.isEmpty() && !keepSession) {
            bus.disconnect(service,session,sessionInterface,u"Closed"_s,this,SLOT(closed()));
            bus.send(QDBusMessage::createMethodCall(service,session,sessionInterface,u"Close"_s));
            session.clear();
        }
        if (notifier) { notifier->setEnabled(false); notifier->deleteLater(); notifier = nullptr; }
        if (device) device = ei_device_unref(device);
        if (sender) sender = ei_unref(sender);
    }
    void failed(const char* stage,bool transient=false)
    {
        qWarning("RemoteDesktop keyboard unavailable at %s", stage);
        diagnostics::record(u"clipboard-portal"_s, {{u"stage"_s,QString::fromLatin1(stage)},{u"copy_only"_s,true}});
        const bool again=transient && retries<2 && profile::safeFile(tokenPath()) && QFileInfo::exists(tokenPath());
        // 撤销时 libei 的断线可能比门户 Closed 先到，重连前继续接收撤销通知。
        reset(again);
        if (!transient && profile::safeFile(tokenPath())) QFile::remove(tokenPath());
        message=again ? tr("键盘连接中断，正在重连。当前仅复制，请按 Ctrl+V。")
                      : tr("未取得远程桌面键盘权限，已改为仅复制。请检查 KDE 桌面门户后重试。");
        emit changed();
        showDesktopError(message);
        if (again) {
            ++retries;
            QTimer::singleShot(350*retries,this,[this,stamp=generation] {
                if (stamp==generation && !locked) start(true);
            });
        }
    }
    void ask(QString step, QVariantMap options)
    {
        method = step;
        const auto id = handle();
        options.insert(u"handle_token"_s,id);
        path = portal + u"/request/"_s + bus.baseService().mid(1).replace(u'.',u'_') + u'/' + id;
        if (!bus.connect(service,path,request,u"Response"_s,this,SLOT(response(uint,QVariantMap)))) {
            failed("subscribe");
            return;
        }
        auto call = QDBusMessage::createMethodCall(service,portal,remote,step);
        if (!session.isEmpty()) call << QVariant::fromValue(QDBusObjectPath(session));
        if (step == u"Start") call << QString();
        call << options;
        auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call),this);
        connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,watcher,expected=path] {
            QDBusPendingReply<QDBusObjectPath> reply = *watcher;
            watcher->deleteLater();
            if (path == expected && (reply.isError() || reply.value().path() != expected))
                failed(qPrintable(method));
        });
    }
    void connectEis()
    {
        auto call = QDBusMessage::createMethodCall(service,portal,remote,u"ConnectToEIS"_s);
        call << QVariant::fromValue(QDBusObjectPath(session)) << QVariantMap{};
        auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call),this);
        connect(watcher,&QDBusPendingCallWatcher::finished,this,[this,watcher,epoch=generation] {
            QDBusPendingReply<QDBusUnixFileDescriptor> reply = *watcher;
            watcher->deleteLater();
            if (epoch != generation) return;
            if (reply.isError() || !reply.value().isValid()) {
                const auto type=reply.error().type();
                failed("ConnectToEIS",type==QDBusError::Disconnected || type==QDBusError::NoReply
                    || type==QDBusError::Timeout || type==QDBusError::TimedOut);
                return;
            }
            sender = ei_new_sender(nullptr);
            ei_configure_name(sender,"LinuxShun clipboard");
            if (ei_setup_backend_fd(sender,reply.value().takeFileDescriptor()) != 0) { failed("EIS fd",true); return; }
            notifier = new QSocketNotifier(ei_get_fd(sender),QSocketNotifier::Read,this);
            connect(notifier,&QSocketNotifier::activated,this,[this,epoch] { if (epoch == generation) dispatch(); });
            dispatch();
        });
    }
    void dispatch()
    {
        ei_dispatch(sender);
        while (auto* event = ei_get_event(sender)) {
            switch (ei_event_get_type(event)) {
            case EI_EVENT_KEYBOARD_MODIFIERS:
                group=ei_event_keyboard_get_xkb_group(event);
                lockedMods=ei_event_keyboard_get_xkb_mods_locked(event);
                break;
            case EI_EVENT_SEAT_ADDED:
                ei_seat_bind_capabilities(ei_event_get_seat(event),EI_DEVICE_CAP_KEYBOARD,nullptr);
                break;
            case EI_EVENT_DEVICE_RESUMED: {
                auto* keyboard = ei_event_get_device(event);
                if (!device && ei_device_has_capability(keyboard,EI_DEVICE_CAP_KEYBOARD)) {
                    device = ei_device_ref(keyboard);
                    timeout.stop();
                    QTimer::singleShot(10000,this,[this,stamp=generation] {
                        if (stamp==generation && device) retries=0;
                    });
                    emit changed();
                }
                break;
            }
            case EI_EVENT_DEVICE_REMOVED:
            case EI_EVENT_DEVICE_PAUSED:
                if (device && ei_event_get_device(event) == device) {
                    device = ei_device_unref(device);
                    emit changed();
                    QTimer::singleShot(450,this,[this,stamp=generation] {
                        if (generation==stamp && !device) failed("keyboard paused",true);
                    });
                }
                break;
            case EI_EVENT_DISCONNECT:
                ei_event_unref(event);
                failed("EIS disconnect",true);
                return;
            default: break;
            }
            ei_event_unref(event);
        }
    }
private slots:
    void lockChanged(bool on) { locked = on; }
    void closed() { if (!session.isEmpty()) failed("session closed"); }
    void response(uint status, const QVariantMap& values)
    {
        bus.disconnect(service,path,request,u"Response"_s,this,SLOT(response(uint,QVariantMap)));
        path.clear();
        if (status) { failed(qPrintable(method)); return; }
        if (method == u"CreateSession") {
            session = values.value(u"session_handle"_s).toString();
            if (!session.startsWith(portal + u"/session/"_s)) { session.clear(); failed("session handle"); return; }
            bus.connect(service,session,sessionInterface,u"Closed"_s,this,SLOT(closed()));
            QVariantMap opts{{u"types"_s,1u},{u"persist_mode"_s,2u}};
            QFile token(tokenPath());
            if (profile::safeFile(tokenPath()) && token.open(QIODevice::ReadOnly) && token.size() <= 4096)
                opts.insert(u"restore_token"_s,QString::fromUtf8(token.readAll()));
            ask(u"SelectDevices"_s,opts);
        } else if (method == u"SelectDevices") ask(u"Start"_s,{});
        else {
            if (!(values.value(u"devices"_s).toUInt() & 1)) { failed("keyboard denied"); return; }
            const auto bytes = values.value(u"restore_token"_s).toString().toUtf8();
            if (!bytes.isEmpty() && bytes.size() <= 4096) {
                QSaveFile token(tokenPath());
                if (!profile::safeFile(tokenPath()) || !token.open(QIODevice::WriteOnly)
                    || !token.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
                    || token.write(bytes) != bytes.size() || !token.commit()) {
                    message = tr("授权仅在本次运行有效，无法保存凭据。");
                    qWarning("Cannot persist keyboard restore token");
                }
            } else if (profile::safeFile(tokenPath())) QFile::remove(tokenPath());
            connectEis();
        }
    }
};

QPointer<Keyboard> keyboard;
QPointer<PlasmaWindowManagement> manager;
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
bool screenLocked() { return keyboard && keyboard->locked; }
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
        row.path=u"winshun-window:"_s+QString::fromLatin1(window->uuid());
        if (window->isActive()) rows.prepend(std::move(row));
        else rows.append(std::move(row));
        if (rows.size()==256) break;
    }
    QMutexLocker lock(&tasksMutex);
    tasks=std::move(rows);
}
void watchWindows(QObject* parent, wl_display* display)
{
    keyboard = new Keyboard(parent);
    auto* registry = new Registry(parent);
    QObject::connect(registry,&Registry::plasmaWindowManagementAnnounced,registry,[registry](quint32 id, quint32 version) {
        manager = registry->createPlasmaWindowManagement(id,version,registry);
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
            && !modifiersDown() && keyboard->stroke(strokes.at(i));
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
    return authorized() && target && isForeground(target) && !modifiersDown() && keyboard->send(false,false,true);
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
    static const QStringList terminals{u"konsole"_s,u"yakuake"_s,u"kitty"_s,u"alacritty"_s,u"wezterm"_s,
        u"terminal"_s,u"gnome-terminal"_s,u"xfce4-terminal"_s,u"tilix"_s,u"foot"_s,u"ghostty"_s,u"ptyxis"_s};
    lastKeys.start();
    return keyboard->send(insert,terminals.contains(name));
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
#include "Paster.moc"
