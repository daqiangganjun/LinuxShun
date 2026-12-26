#include "KGlobalAccelBus.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QGuiApplication>
#include <QHash>
#include <QThread>

#include <mutex>

using namespace Qt::StringLiterals;

// 线上格式与 KGlobalAccel 一致。用自己的类型，免得和链接了它的程序撞上 QKeySequence 的登记。
namespace ws::desktop::accel::detail {
struct Chord { QList<int> keys; };
struct Match { int type = 0; };
struct Entry { QString unique, name, component, componentName, context, contextName; QList<int> keys, defaults; };

QDBusArgument& operator<<(QDBusArgument& out, const Chord& chord)
{
    out.beginStructure();
    out << chord.keys;
    out.endStructure();
    return out;
}
const QDBusArgument& operator>>(const QDBusArgument& in, Chord& chord)
{
    in.beginStructure();
    in >> chord.keys;
    in.endStructure();
    return in;
}
QDBusArgument& operator<<(QDBusArgument& out, const Match& match)
{
    out.beginStructure();
    out << match.type;
    out.endStructure();
    return out;
}
const QDBusArgument& operator>>(const QDBusArgument& in, Match& match)
{
    in.beginStructure();
    in >> match.type;
    in.endStructure();
    return in;
}
QDBusArgument& operator<<(QDBusArgument& out, const Entry& e)
{
    out.beginStructure();
    out << e.unique << e.name << e.component << e.componentName << e.context << e.contextName << e.keys << e.defaults;
    out.endStructure();
    return out;
}
const QDBusArgument& operator>>(const QDBusArgument& in, Entry& e)
{
    in.beginStructure();
    in >> e.unique >> e.name >> e.component >> e.componentName >> e.context >> e.contextName >> e.keys >> e.defaults;
    in.endStructure();
    return in;
}
}
Q_DECLARE_METATYPE(ws::desktop::accel::detail::Chord)
Q_DECLARE_METATYPE(ws::desktop::accel::detail::Match)
Q_DECLARE_METATYPE(ws::desktop::accel::detail::Entry)

namespace ws::desktop {
namespace accel {
namespace {
const auto service = u"org.kde.kglobalaccel"_s;
constexpr uint present = 2, noAutoloading = 4;

void registerTypes()
{
    static std::once_flag once;
    std::call_once(once, [] {
        qDBusRegisterMetaType<detail::Chord>();
        qDBusRegisterMetaType<QList<detail::Chord>>();
        qDBusRegisterMetaType<detail::Match>();
        qDBusRegisterMetaType<detail::Entry>();
        qDBusRegisterMetaType<QList<detail::Entry>>();
    });
}
QDBusMessage method(const QString& name, const QVariantList& arguments)
{
    registerTypes();
    auto message = QDBusMessage::createMethodCall(service, u"/kglobalaccel"_s, u"org.kde.KGlobalAccel"_s, name);
    message.setArguments(arguments);
    return message;
}
QDBusMessage ask(const QString& name, const QVariantList& arguments, int timeoutMs = 3000)
{
    return QDBusConnection::sessionBus().call(method(name, arguments), QDBus::Block, timeoutMs);
}
void tell(const QString& name, const QVariantList& arguments) { QDBusConnection::sessionBus().send(method(name, arguments)); }
QVariant value(const QDBusMessage& reply)
{
    return reply.type() == QDBusMessage::ReplyMessage ? reply.arguments().value(0) : QVariant();
}
QList<int> combined(const QKeySequence& key)
{
    return {key[0].toCombined(), key[1].toCombined(), key[2].toCombined(), key[3].toCombined()};
}

// 本进程登记过的动作：服务重启后重新登记，按下时按这张表转发。
class Client final : public QObject {
    Q_OBJECT
public:
    struct Held { QStringList id; QKeySequence key; };
    static Client& instance()
    {
        static auto* client = new Client; // 不析构：退出时静态对象的顺序不可控
        return *client;
    }
    void track(const QStringList& id, const QKeySequence& key)
    {
        const std::lock_guard lock(m_mutex);
        m_held.insert(id.value(0) + u'/' + id.value(1), {id, key});
    }
    void forget(const QString& component, const QString& action)
    {
        const std::lock_guard lock(m_mutex);
        m_held.remove(component + u'/' + action);
    }
    std::optional<Held> held(const QString& component, const QString& action) const
    {
        const std::lock_guard lock(m_mutex);
        const auto found = m_held.constFind(component + u'/' + action);
        return found == m_held.cend() ? std::nullopt : std::optional<Held>(*found);
    }
    bool holdsOther(const QString& component, const QString& action, const QKeySequence& key) const
    {
        const std::lock_guard lock(m_mutex);
        for (const auto& held : m_held)
            if (held.id.value(0) == component && held.id.value(1) != action && held.key == key) return true;
        return false;
    }
signals:
    void pressed(const QString& component, const QString& action);
    void changed(const QString& component, const QString& action, const QString& shown);
    void restarted(bool running);
private slots:
    void globalShortcutPressed(const QString& component, const QString& action, qlonglong)
    {
        if (held(component, action)) emit pressed(component, action);
    }
    void yourShortcutsChanged(const QDBusMessage& message)
    {
        const auto id = message.arguments().value(0).toStringList();
        if (!held(id.value(0), id.value(1))) return;
        const auto keys = unwire(message.arguments().value(1));
        emit changed(id.value(0), id.value(1),
                     keys && !keys->isEmpty() ? keys->first().toString(QKeySequence::NativeText) : QString());
    }
private:
    Client()
    {
        registerTypes();
        auto bus = QDBusConnection::sessionBus();
        bus.connect(service, {}, u"org.kde.kglobalaccel.Component"_s, u"globalShortcutPressed"_s,
                    this, SLOT(globalShortcutPressed(QString,QString,qlonglong)));
        bus.connect(service, u"/kglobalaccel"_s, u"org.kde.KGlobalAccel"_s, u"yourShortcutsChanged"_s,
                    this, SLOT(yourShortcutsChanged(QDBusMessage)));
        auto* watcher = new QDBusServiceWatcher(service, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
        connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
                [this](const QString&, const QString&, const QString& owner) {
                    if (!owner.isEmpty()) {
                        const std::lock_guard lock(m_mutex);
                        for (const auto& held : std::as_const(m_held)) {
                            tell(u"doRegister"_s, {held.id});
                            // 不带 NoAutoloading：用户改过的键位以服务端保存的为准。
                            tell(u"setShortcutKeys"_s, {held.id, wire({held.key}), present});
                        }
                    }
                    emit restarted(!owner.isEmpty());
                });
        if (auto* app = QCoreApplication::instance(); app && thread() != app->thread()) moveToThread(app->thread());
    }
    mutable std::mutex m_mutex;
    QHash<QString, Held> m_held;
};
}

QStringList actionId(const QString& component, const QString& action, const QString& componentName, const QString& title)
{
    return {component, action, componentName, title};
}
QVariant wire(const Keys& keys)
{
    registerTypes();
    QList<detail::Chord> list;
    for (const auto& key : keys) list.append({combined(key)});
    return QVariant::fromValue(list);
}
std::optional<Keys> unwire(const QVariant& value)
{
    if (value.metaType() != QMetaType::fromType<QDBusArgument>()) return {};
    registerTypes();
    Keys keys;
    for (const auto& chord : qdbus_cast<QList<detail::Chord>>(value.value<QDBusArgument>()))
        keys.append(QKeySequence(QKeyCombination::fromCombined(chord.keys.value(0)),
                                 QKeyCombination::fromCombined(chord.keys.value(1)),
                                 QKeyCombination::fromCombined(chord.keys.value(2)),
                                 QKeyCombination::fromCombined(chord.keys.value(3))));
    return keys;
}
std::optional<Keys> keys(const QStringList& id, int timeoutMs)
{
    return unwire(value(ask(u"shortcutKeys"_s, {id}, timeoutMs)));
}
bool setForeignKeys(const QStringList& id, const Keys& list, int timeoutMs)
{
    return ask(u"setForeignShortcutKeys"_s, {id, wire(list)}, timeoutMs).type() == QDBusMessage::ReplyMessage;
}
std::optional<bool> available(const QKeySequence& key, const QString& component)
{
    registerTypes();
    const auto reply = value(ask(u"globalShortcutAvailable"_s,
                                 {QVariant::fromValue(detail::Chord{combined(key)}), component}));
    return reply.isValid() ? std::optional(reply.toBool()) : std::nullopt;
}
std::optional<QList<Info>> holders(const QKeySequence& key)
{
    registerTypes();
    const auto reply = value(ask(u"globalShortcutsByKey"_s,
        {QVariant::fromValue(detail::Chord{combined(key)}), QVariant::fromValue(detail::Match{})}));
    if (reply.metaType() != QMetaType::fromType<QDBusArgument>()) return {};
    QList<Info> list;
    for (const auto& e : qdbus_cast<QList<detail::Entry>>(reply.value<QDBusArgument>()))
        list.append({e.unique, e.name, e.component, e.componentName, e.context});
    return list;
}
bool componentActive(const QString& component)
{
    const auto path = value(ask(u"getComponent"_s, {component})).value<QDBusObjectPath>().path();
    if (path.isEmpty()) return false;
    const auto query = QDBusMessage::createMethodCall(service, path, u"org.kde.kglobalaccel.Component"_s, u"isActive"_s);
    return value(QDBusConnection::sessionBus().call(query, QDBus::Block, 1000)).toBool();
}
void unregister(const QString& component, const QString& action, int timeoutMs)
{
    Client::instance().forget(component, action);
    if (timeoutMs) ask(u"unregister"_s, {component, action}, timeoutMs);
    else tell(u"unregister"_s, {component, action});
}
void detach(const QString& component, const QString& action)
{
    Client::instance().forget(component, action);
    tell(u"setInactive"_s, {actionId(component, action, {}, {})});
}

namespace {
class KdeHotkeys final : public Hotkeys {
    Q_OBJECT
public:
    KdeHotkeys()
    {
        m_support = probeService();
        auto& client = Client::instance();
        connect(&client, &Client::pressed, this, [this](const QString& owner, const QString& id) {
            if (owner == component()) emit activated(id, {});
        });
        connect(&client, &Client::changed, this, [this](const QString& owner, const QString& id, const QString& shown) {
            if (owner == component()) emit assigned(id, shown);
        });
        connect(&client, &Client::restarted, this, [this](bool running) {
            m_support = running ? Support{State::Ready, "ok", {}} : stopped();
            emit supportChanged();
        });
    }
    const char* name() const override { return "kde"; }
    Support support() const override { return m_support; }
    quint32 features() const override { return AnyKey | BareModifier | Transient | TakeOver; }

    Bound bind(const QString& id, const QString& title, const QKeySequence& key) override
    {
        auto& client = Client::instance();
        const auto owner = component();
        auto ownerName = qApp->property("hotkeyComponentName").toString();
        if (ownerName.isEmpty()) ownerName = QGuiApplication::applicationDisplayName();
        const auto action = actionId(owner, id, ownerName, title);
        const auto current = keys(action);
        if (!current) return Bound::Unsupported;
        const auto matches = [&](const std::optional<Keys>& list) {
            if (!list || list->isEmpty() || list->first().isEmpty()) return false;
            if (list->first() == key) return true;
            // 单独的修饰键，服务端记成修饰位。
            const int bare = key[0].key() == Qt::Key_Control ? int(Qt::ControlModifier)
                : key[0].key() == Qt::Key_Shift ? int(Qt::ShiftModifier)
                : key[0].key() == Qt::Key_Alt ? int(Qt::AltModifier) : 0;
            return bare && list->first()[0].toCombined() == bare;
        };
        const auto previous = client.held(owner, id);
        if (previous && previous->key == key && matches(current)) return Bound::Yes;
        const auto free = available(key, owner);
        if (!free) return Bound::Unsupported;
        if ((!*free && !matches(current)) || client.holdsOther(owner, id, key)) return Bound::Taken;
        const auto assign = [&](const QKeySequence& wanted) {
            return unwire(value(ask(u"setShortcutKeys"_s, {action, wire({wanted}), present | noAutoloading})));
        };
        tell(u"doRegister"_s, {action});
        if (!matches(assign(key))) {
            if (!previous) unregister(owner, id);
            else if (available(previous->key, owner).value_or(false)) assign(previous->key);
            return Bound::Taken;
        }
        client.track(action, key);
        return Bound::Yes;
    }
    void unbind(const QString& id) override { unregister(component(), id); }
    Bound probe(const QKeySequence& key) const override
    {
        const auto free = available(key);
        return !free ? Bound::Unsupported : *free ? Bound::Yes : Bound::Taken;
    }
private:
    static QString component()
    {
        const auto named = qApp->property("hotkeyComponent").toString();
        return named.isEmpty() ? QGuiApplication::desktopFileName() : named;
    }
    static Support stopped()
    {
        return {State::Failed, "kglobalaccel-stopped", u"KDE 全局快捷键服务没有运行。"_s};
    }
    static Support probeService()
    {
        const auto missing = Support{State::Unsupported, "no-kglobalaccel", u"当前桌面没有 KDE 全局快捷键服务。"_s};
        const auto desktops = qgetenv("XDG_CURRENT_DESKTOP").split(':');
        // GNOME 上装过 KDE 软件时这个服务可能被总线拉起，却收不到按键。
        if (desktops.contains("GNOME")) return missing;
        auto* bus = QDBusConnection::sessionBus().interface();
        if (!bus) return missing;
        if (bus->isServiceRegistered(service)) return {State::Ready, "ok", {}};
        const QDBusReply<QStringList> startable = bus->call(u"ListActivatableNames"_s);
        if (startable.isValid() && startable.value().contains(service)) return {State::Ready, "ok", {}};
        // 登录早期服务可能还没起来，留着等它。
        return desktops.contains("KDE") ? stopped() : missing;
    }
    Support m_support;
};
}
}
std::unique_ptr<Hotkeys> makeKGlobalAccel() { return std::make_unique<accel::KdeHotkeys>(); }
}
#include "KGlobalAccelBus.moc"
