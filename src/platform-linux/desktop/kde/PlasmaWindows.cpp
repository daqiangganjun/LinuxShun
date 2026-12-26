// 事件处理顺序与 KWayland 一致：窗口对象延后一轮事件循环创建，出现即进列表，属性随后到达。
#include "PlasmaWindows.h"
#include "plasma-window.h"
#include "plasma-desktop.h"

#include <QGuiApplication>
#include <QMutex>
#include <QtGui/qguiapplication_platform.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>
#include <unistd.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
namespace ws::desktop::kde {
namespace {
struct Impl;
struct Window {
    Impl* owner = nullptr;
    org_kde_plasma_window* proxy = nullptr;
    QByteArray uuid;
    quint64 order = 0;
    QString app, title;
    quint32 pid = 0, state = 0;
    QRect frame, client;
    Window* parent = nullptr;
    QStringList desktops;
};
struct VirtualDesktop {
    Impl* owner = nullptr;
    org_kde_plasma_virtual_desktop* proxy = nullptr;
    QByteArray id;
    bool active = false;
};

struct Impl final : desktop::WindowList {
    mutable QMutex mutex; // 保护下面的状态，信号一律在解锁后发出
    std::vector<std::unique_ptr<Window>> list; // 出现次序
    std::vector<std::unique_ptr<VirtualDesktop>> spaces;
    QList<QByteArray> stacking; // 底层在前
    Window* active = nullptr;
    bool showing = false;
    quint64 created = 0;

    wl_display* display = nullptr;
    wl_event_queue* queue = nullptr;
    wl_registry* registry = nullptr;
    org_kde_plasma_window_management* management = nullptr;
    org_kde_plasma_virtual_desktop_management* desktopManagement = nullptr;

    Impl();
    ~Impl() override;
    const char* name() const override { return "kde"; }
    Support support() const override
    {
        if (management) return {State::Ready, "ok", {}};
        return {State::Unsupported, "no-window-management",
                u"当前桌面没有提供窗口列表。请确认使用 KDE Plasma，且桌面条目声明了窗口管理接口。"_s};
    }
    quint32 features() const override
    {
        return management ? Geometry | Stacking | Pid | KeepAbove | Move | ShowDesktop : 0;
    }
    QList<WindowInfo> windows() const override;
    bool request(const QByteArray& id, Action action, const QString& activationToken) override;
    void showDesktop(bool on) override;
    bool showingDesktop() const override { const QMutexLocker lock(&mutex); return showing; }
    void sync() override;

    void announce(const QByteArray& uuid);
    void create(const QByteArray& uuid);
    void removed(Window* window);
    void stacked(QList<QByteArray> order);
    void requestStacking();
    Window* find(const QByteArray& uuid) const
    {
        for (const auto& window : list)
            if (window->uuid == uuid) return window.get();
        return nullptr;
    }
    template<class Change> void apply(Change change)
    {
        bool changedValue;
        {
            const QMutexLocker lock(&mutex);
            changedValue = change();
        }
        if (changedValue) emit changed();
    }
};

template<class T> bool set(T& field, T value)
{
    if (field == value) return false;
    field = std::move(value);
    return true;
}
Window* self(void* data) { return static_cast<Window*>(data); }
QByteArray now(Impl* owner);

void windowState(void* data, org_kde_plasma_window*, uint32_t state)
{
    auto* w = self(data);
    auto* owner = w->owner;
    bool activation = false, any = false;
    {
        const QMutexLocker lock(&owner->mutex);
        any = set(w->state, state);
        const bool focused = state & ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_ACTIVE;
        if (focused && owner->active != w) { owner->active = w; activation = true; }
        else if (!focused && owner->active == w) { owner->active = nullptr; activation = true; }
    }
    if (activation) emit owner->activeChanged(now(owner));
    if (any) emit owner->changed();
}

const org_kde_plasma_window_listener windowListener = {
    .title_changed = [](void* d, auto*, const char* title) {
        self(d)->owner->apply([&] { return set(self(d)->title, QString::fromUtf8(title)); });
    },
    .app_id_changed = [](void* d, auto*, const char* app) {
        self(d)->owner->apply([&] { return set(self(d)->app, QString::fromUtf8(app)); });
    },
    .state_changed = windowState,
    .virtual_desktop_changed = [](void*, auto*, int32_t) {},
    .themed_icon_name_changed = [](void*, auto*, const char*) {},
    .unmapped = [](void* d, auto*) { self(d)->owner->removed(self(d)); },
    .initial_state = [](void* d, auto*) { emit self(d)->owner->changed(); },
    .parent_window = [](void* d, auto*, org_kde_plasma_window* parent) {
        auto* w = self(d);
        w->owner->apply([&] {
            Window* found = nullptr;
            for (const auto& other : w->owner->list)
                if (other->proxy == parent) found = other.get();
            return set(w->parent, found);
        });
    },
    .geometry = [](void* d, auto*, int32_t x, int32_t y, uint32_t width, uint32_t height) {
        self(d)->owner->apply([&] { return set(self(d)->frame, QRect(x, y, width, height)); });
    },
    .icon_changed = [](void*, auto*) {},
    .pid_changed = [](void* d, auto*, uint32_t pid) {
        self(d)->owner->apply([&] { return set(self(d)->pid, pid); });
    },
    .virtual_desktop_entered = [](void* d, auto*, const char* id) {
        self(d)->owner->apply([&] { self(d)->desktops << QString::fromUtf8(id); return true; });
    },
    .virtual_desktop_left = [](void* d, auto*, const char* id) {
        self(d)->owner->apply([&] { return self(d)->desktops.removeAll(QString::fromUtf8(id)) > 0; });
    },
    .application_menu = [](void*, auto*, const char*, const char*) {},
    .activity_entered = [](void*, auto*, const char*) {},
    .activity_left = [](void*, auto*, const char*) {},
    .resource_name_changed = [](void*, auto*, const char*) {},
    .client_geometry = [](void* d, auto*, int32_t x, int32_t y, uint32_t width, uint32_t height) {
        self(d)->owner->apply([&] { return set(self(d)->client, QRect(x, y, width, height)); });
    },
};

const org_kde_plasma_stacking_order_listener stackingListener = {
    .window = [](void* data, auto*, const char* uuid) {
        static_cast<std::pair<Impl*, QList<QByteArray>>*>(data)->second << uuid;
    },
    .done = [](void* data, org_kde_plasma_stacking_order* order) {
        auto* pending = static_cast<std::pair<Impl*, QList<QByteArray>>*>(data);
        pending->first->stacked(std::move(pending->second));
        delete pending;
        org_kde_plasma_stacking_order_destroy(order);
    },
};

const org_kde_plasma_window_management_listener managementListener = {
    .show_desktop_changed = [](void* d, auto*, uint32_t state) {
        auto* owner = static_cast<Impl*>(d);
        owner->apply([&] {
            return set(owner->showing, state == ORG_KDE_PLASMA_WINDOW_MANAGEMENT_SHOW_DESKTOP_ENABLED);
        });
    },
    .window = [](void*, auto*, uint32_t) {}, // 版本 13 起改发 window_with_uuid
    .stacking_order_changed = [](void*, auto*, wl_array*) {},
    .stacking_order_uuid_changed = [](void* d, auto*, const char* uuids) {
        static_cast<Impl*>(d)->stacked(QByteArray(uuids).split(';'));
    },
    .window_with_uuid = [](void* d, auto*, uint32_t, const char* uuid) { static_cast<Impl*>(d)->announce(uuid); },
    .stacking_order_changed_2 = [](void* d, auto*) { static_cast<Impl*>(d)->requestStacking(); },
};

const org_kde_plasma_virtual_desktop_listener desktopListener = {
    .desktop_id = [](void*, auto*, const char*) {},
    .name = [](void*, auto*, const char*) {},
    .activated = [](void* d, auto*) {
        auto* space = static_cast<VirtualDesktop*>(d);
        space->owner->apply([&] { return set(space->active, true); });
    },
    .deactivated = [](void* d, auto*) {
        auto* space = static_cast<VirtualDesktop*>(d);
        space->owner->apply([&] { return set(space->active, false); });
    },
    .done = [](void*, auto*) {},
    .removed = [](void*, auto*) {},
    .position = [](void*, auto*, uint32_t) {},
};

const org_kde_plasma_virtual_desktop_management_listener spacesListener = {
    .desktop_created = [](void* d, org_kde_plasma_virtual_desktop_management* management, const char* id, uint32_t) {
        auto* owner = static_cast<Impl*>(d);
        auto space = std::make_unique<VirtualDesktop>();
        space->owner = owner;
        space->id = id;
        space->proxy = org_kde_plasma_virtual_desktop_management_get_virtual_desktop(management, id);
        org_kde_plasma_virtual_desktop_add_listener(space->proxy, &desktopListener, space.get());
        owner->apply([&] { owner->spaces.push_back(std::move(space)); return true; });
    },
    .desktop_removed = [](void* d, auto*, const char* id) {
        auto* owner = static_cast<Impl*>(d);
        owner->apply([&] {
            return std::erase_if(owner->spaces, [id](const auto& space) {
                if (space->id != id) return false;
                org_kde_plasma_virtual_desktop_destroy(space->proxy);
                return true;
            }) > 0;
        });
    },
    .done = [](void*, auto*) {},
    .rows = [](void*, auto*, uint32_t) {},
};

struct Globals {
    uint32_t management = 0, managementVersion = 0, desktops = 0, desktopsVersion = 0;
};

Impl::Impl()
{
    auto* wayland = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>() : nullptr;
    if (!wayland) return;
    display = wayland->display();
    // 探测走自己的队列，不在构造时派发 Qt 队列里的事件。
    queue = wl_display_create_queue(display);
    auto* wrapped = static_cast<wl_display*>(wl_proxy_create_wrapper(display));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrapped), queue);
    registry = wl_display_get_registry(wrapped);
    wl_proxy_wrapper_destroy(wrapped);
    static const wl_registry_listener listener {
        [](void* data, wl_registry*, uint32_t name, const char* interface, uint32_t version) {
            auto& found = *static_cast<Globals*>(data);
            if (!std::strcmp(interface, org_kde_plasma_window_management_interface.name)) {
                found.management = name;
                found.managementVersion = version;
            } else if (!std::strcmp(interface, org_kde_plasma_virtual_desktop_management_interface.name)) {
                found.desktops = name;
                found.desktopsVersion = version;
            }
        }, [](void*, wl_registry*, uint32_t) {}};
    Globals found;
    wl_registry_add_listener(registry, &listener, &found);
    wl_display_roundtrip_queue(display, queue);
    wl_registry_set_user_data(registry, nullptr);
    // 绑定得到的对象归默认队列，事件由 Qt 在界面线程派发。
    auto* binder = static_cast<wl_registry*>(wl_proxy_create_wrapper(registry));
    wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(binder), nullptr);
    if (found.management && found.managementVersion >= 13) {
        management = static_cast<org_kde_plasma_window_management*>(wl_registry_bind(binder, found.management,
            &org_kde_plasma_window_management_interface,
            std::min<uint32_t>(found.managementVersion, org_kde_plasma_window_management_interface.version)));
        org_kde_plasma_window_management_add_listener(management, &managementListener, this);
        if (org_kde_plasma_window_management_get_version(management)
            >= ORG_KDE_PLASMA_WINDOW_MANAGEMENT_GET_STACKING_ORDER_SINCE_VERSION) requestStacking();
    }
    if (found.desktops) {
        desktopManagement = static_cast<org_kde_plasma_virtual_desktop_management*>(wl_registry_bind(binder,
            found.desktops, &org_kde_plasma_virtual_desktop_management_interface,
            std::min<uint32_t>(found.desktopsVersion, org_kde_plasma_virtual_desktop_management_interface.version)));
        org_kde_plasma_virtual_desktop_management_add_listener(desktopManagement, &spacesListener, this);
    }
    wl_proxy_wrapper_destroy(binder);
    wl_display_flush(display);
}

// 只在注入替身或换掉后端时走到；进程退出时对象不析构。
Impl::~Impl()
{
    for (const auto& window : list) org_kde_plasma_window_destroy(window->proxy);
    for (const auto& space : spaces) org_kde_plasma_virtual_desktop_destroy(space->proxy);
    if (desktopManagement) org_kde_plasma_virtual_desktop_management_destroy(desktopManagement);
    if (management) org_kde_plasma_window_management_destroy(management);
    if (registry) wl_registry_destroy(registry);
    if (queue) wl_event_queue_destroy(queue);
}

QByteArray now(Impl* owner)
{
    const QMutexLocker lock(&owner->mutex);
    return owner->active ? owner->active->uuid : QByteArray();
}

void Impl::announce(const QByteArray& uuid)
{
    QMetaObject::invokeMethod(this, [this, uuid] { create(uuid); }, Qt::QueuedConnection);
}

void Impl::create(const QByteArray& uuid)
{
    auto window = std::make_unique<Window>();
    window->owner = this;
    window->uuid = uuid;
    window->order = ++created;
    window->proxy = org_kde_plasma_window_management_get_window_by_uuid(management, uuid.constData());
    org_kde_plasma_window_add_listener(window->proxy, &windowListener, window.get());
    apply([&] { list.push_back(std::move(window)); return true; });
}

void Impl::removed(Window* window)
{
    bool wasActive;
    {
        const QMutexLocker lock(&mutex);
        wasActive = active == window;
        if (wasActive) active = nullptr;
        for (const auto& other : list)
            if (other->parent == window) other->parent = nullptr;
        org_kde_plasma_window_destroy(window->proxy);
        std::erase_if(list, [window](const auto& entry) { return entry.get() == window; });
    }
    if (wasActive) emit activeChanged({});
    emit changed();
}

void Impl::stacked(QList<QByteArray> order)
{
    apply([&] { return set(stacking, std::move(order)); });
}

void Impl::requestStacking()
{
    auto* pending = new std::pair<Impl*, QList<QByteArray>> {this, {}};
    org_kde_plasma_stacking_order_add_listener(
        org_kde_plasma_window_management_get_stacking_order(management), &stackingListener, pending);
}

QList<WindowInfo> Impl::windows() const
{
    const QMutexLocker lock(&mutex);
    QByteArray space;
    for (const auto& entry : spaces)
        if (entry->active) space = entry->id;
    std::vector<std::pair<qsizetype, const Window*>> sorted;
    sorted.reserve(list.size());
    for (const auto& window : list)
        sorted.emplace_back(stacking.isEmpty() ? qsizetype(active == window.get()) : stacking.indexOf(window->uuid),
                            window.get());
    std::ranges::stable_sort(sorted, std::greater<>(), &std::pair<qsizetype, const Window*>::first);
    QList<WindowInfo> result;
    result.reserve(qsizetype(sorted.size()));
    for (const auto& [rank, w] : sorted) {
        WindowInfo info;
        info.id = w->uuid;
        if (w->parent) info.parent = w->parent->uuid;
        info.app = w->app;
        info.title = w->title;
        info.pid = w->pid;
        info.frame = w->frame;
        info.client = w->client;
        info.order = w->order;
        const auto flag = [&](quint32 from, WindowInfo::Flag to) { if (w->state & from) info.flags |= to; };
        if (active == w) info.flags |= WindowInfo::Active;
        flag(ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_MINIMIZED, WindowInfo::Minimized);
        flag(ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_MAXIMIZED, WindowInfo::Maximized);
        flag(ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_FULLSCREEN, WindowInfo::FullScreen);
        flag(ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_KEEP_ABOVE, WindowInfo::KeepAbove);
        flag(ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_SKIPTASKBAR, WindowInfo::SkipTaskbar);
        flag(ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_MOVABLE, WindowInfo::Movable);
        if (w->desktops.isEmpty() || space.isEmpty() || w->desktops.contains(QString::fromUtf8(space)))
            info.flags |= WindowInfo::OnThisDesktop;
        if (w->app == u"org.kde.plasmashell") info.flags |= WindowInfo::Shell;
        result << std::move(info);
    }
    return result;
}

bool Impl::request(const QByteArray& id, Action action, const QString&)
{
    const QMutexLocker lock(&mutex);
    auto* w = find(id);
    if (!w) return false;
    const auto toggle = [w](quint32 bit) {
        org_kde_plasma_window_set_state(w->proxy, bit, w->state & bit ? 0 : bit);
    };
    switch (action) {
    case Action::Activate:
        org_kde_plasma_window_set_state(w->proxy, ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_ACTIVE,
                                        ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_ACTIVE);
        break;
    case Action::Close: org_kde_plasma_window_close(w->proxy); break;
    case Action::ToggleMinimize: toggle(ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_MINIMIZED); break;
    case Action::ToggleMaximize: toggle(ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_MAXIMIZED); break;
    case Action::ToggleKeepAbove: toggle(ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_KEEP_ABOVE); break;
    case Action::StartMove: org_kde_plasma_window_request_move(w->proxy); break;
    }
    wl_display_flush(display);
    return true;
}

void Impl::showDesktop(bool on)
{
    if (!management) return;
    org_kde_plasma_window_management_show_desktop(management, on ? ORG_KDE_PLASMA_WINDOW_MANAGEMENT_SHOW_DESKTOP_ENABLED
                                                                : ORG_KDE_PLASMA_WINDOW_MANAGEMENT_SHOW_DESKTOP_DISABLED);
    wl_display_flush(display);
}

void Impl::sync()
{
    if (!display) return;
    // 管理器、窗口及桌面的初始属性分批到达。
    for (int i = 0; i < 3; ++i) {
        if (wl_display_roundtrip(display) < 0) break;
        QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
    }
}
}
std::unique_ptr<desktop::WindowList> makeWindowList() { return std::make_unique<Impl>(); }
}
