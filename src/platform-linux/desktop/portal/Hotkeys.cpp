// org.freedesktop.portal.GlobalShortcuts。键位由用户在系统对话框里确认（Bound::Pending），系统记在应用标识名下。
// 在 GNOME 50 上验证过。不支持单按修饰键和接管别人的键；一个会话只能登记一次，改动时换新会话。
#include "Portals.h"
#include "Portal.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QMap>
#include <QTimer>

struct PortalShortcut {
    QString id;
    QVariantMap properties;
};
Q_DECLARE_METATYPE(PortalShortcut)
QDBusArgument& operator<<(QDBusArgument& out, const PortalShortcut& value)
{
    out.beginStructure();
    out << value.id << value.properties;
    out.endStructure();
    return out;
}
const QDBusArgument& operator>>(const QDBusArgument& in, PortalShortcut& value)
{
    in.beginStructure();
    in >> value.id >> value.properties;
    in.endStructure();
    return in;
}

using namespace Qt::StringLiterals;
namespace ws::portal {
namespace {
const auto interface = u"org.freedesktop.portal.GlobalShortcuts"_s;

// XDG 快捷键写法：修饰键大写，键名用 xkb 的名字。认不出的键返回空。
QString trigger(const QKeySequence& sequence)
{
    if (sequence.count() != 1) return {};
    const auto combination = sequence[0];
    const int key = combination.key();
    if (key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Shift || key == Qt::Key_Meta) return {};
    QString name;
    if (key >= Qt::Key_A && key <= Qt::Key_Z) name = QChar(u'a' + key - Qt::Key_A);
    else if (key >= Qt::Key_0 && key <= Qt::Key_9) name = QChar(u'0' + key - Qt::Key_0);
    else if (key >= Qt::Key_F1 && key <= Qt::Key_F35) name = u"F%1"_s.arg(key - Qt::Key_F1 + 1);
    else {
        static const QMap<int, QString> names {{Qt::Key_Space, u"space"_s}, {Qt::Key_Return, u"Return"_s},
            {Qt::Key_Print, u"Print"_s}, {Qt::Key_Tab, u"Tab"_s}, {Qt::Key_Escape, u"Escape"_s},
            {Qt::Key_Insert, u"Insert"_s}, {Qt::Key_Delete, u"Delete"_s}, {Qt::Key_Home, u"Home"_s},
            {Qt::Key_End, u"End"_s}, {Qt::Key_PageUp, u"Page_Up"_s}, {Qt::Key_PageDown, u"Page_Down"_s},
            {Qt::Key_Left, u"Left"_s}, {Qt::Key_Right, u"Right"_s}, {Qt::Key_Up, u"Up"_s}, {Qt::Key_Down, u"Down"_s},
            {Qt::Key_QuoteLeft, u"grave"_s}, {Qt::Key_Minus, u"minus"_s}, {Qt::Key_Equal, u"equal"_s},
            {Qt::Key_Comma, u"comma"_s}, {Qt::Key_Period, u"period"_s}, {Qt::Key_Slash, u"slash"_s}};
        name = names.value(key);
    }
    if (name.isEmpty()) return {};
    QString out;
    const auto mods = combination.keyboardModifiers();
    if (mods & Qt::ControlModifier) out += u"CTRL+"_s;
    if (mods & Qt::AltModifier) out += u"ALT+"_s;
    if (mods & Qt::ShiftModifier) out += u"SHIFT+"_s;
    if (mods & Qt::MetaModifier) out += u"LOGO+"_s;
    return out + name;
}

class PortalHotkeys final : public desktop::Hotkeys {
    Q_OBJECT
    struct Entry { QString title, trigger; };
public:
    PortalHotkeys()
    {
        qDBusRegisterMetaType<PortalShortcut>();
        qDBusRegisterMetaType<QList<PortalShortcut>>();
        if (version(interface)) m_support = {desktop::State::NeedsConsent, "needs-consent", {}};
        else m_support = {desktop::State::Unsupported, "no-global-shortcuts",
                          u"当前桌面没有全局快捷键门户，请在系统键盘设置里新建快捷键，命令为 linuxshun --toggle。"_s};
        m_flush.setParent(this);
        m_flush.setSingleShot(true);
        m_flush.setInterval(400); // 启动时各处接连登记，合成一次系统询问
        connect(&m_flush, &QTimer::timeout, this, &PortalHotkeys::flush);
        bus().connect({}, {}, interface, u"Activated"_s, this, SLOT(pressed(QDBusObjectPath,QString,qulonglong,QVariantMap)));
        bus().connect({}, {}, interface, u"ShortcutsChanged"_s, this, SLOT(changed(QDBusMessage)));
    }
    ~PortalHotkeys() override { closeSession(m_session); }
    const char* name() const override { return "portal"; }
    desktop::Support support() const override { return m_support; }

    Bound bind(const QString& id, const QString& title, const QKeySequence& key) override
    {
        const auto wanted = trigger(key);
        if (m_support.state == desktop::State::Unsupported || wanted.isEmpty()) return Bound::Unsupported;
        m_wanted.insert(id, {title, wanted});
        if (m_registered.value(id) == wanted) return Bound::Yes;
        if (m_refused.value(id) == wanted) return Bound::Unsupported;
        m_flush.start();
        return Bound::Pending;
    }
    // 会话不因解绑而重建，免得每次录键都弹一次系统框；解绑后的按键在这里丢掉。
    void unbind(const QString& id) override { m_wanted.remove(id); }
    Bound probe(const QKeySequence& key) const override
    {
        return trigger(key).isEmpty() ? Bound::Unsupported : Bound::Pending;
    }

private slots:
    void pressed(const QDBusObjectPath& session, const QString& id, qulonglong, const QVariantMap& options)
    {
        if (session.path() == m_session && m_wanted.contains(id))
            emit activated(id, options.value(u"activation_token"_s).toString());
    }
    void changed(const QDBusMessage& message)
    {
        if (message.arguments().value(0).value<QDBusObjectPath>().path() != m_session) return;
        report(message.arguments().value(1));
    }
private:
    QMap<QString, QString> report(const QVariant& value)
    {
        QList<PortalShortcut> list;
        value.value<QDBusArgument>() >> list;
        QMap<QString, QString> shown;
        for (const auto& item : list) {
            const auto text = item.properties.value(u"trigger_description"_s).toString();
            shown.insert(item.id, text);
            emit assigned(item.id, text);
        }
        return shown;
    }
    void flush()
    {
        if (m_busy) return; // 当前这次结束后再看
        bool covered = true;
        for (auto it = m_wanted.cbegin(); it != m_wanted.cend(); ++it)
            covered &= m_registered.value(it.key()) == it->trigger || m_refused.value(it.key()) == it->trigger;
        if (covered) return;
        m_busy = true;
        closeSession(std::exchange(m_session, {}));
        m_registered.clear();
        const auto asked = m_wanted;
        Request::call(this, interface, u"CreateSession"_s, {}, {{u"session_handle_token"_s, token()}}, 10000,
            [this, asked](uint status, const QVariantMap& results) {
                m_session = results.value(u"session_handle"_s).toString();
                if (status || m_session.isEmpty()) return finished(asked, {});
                QList<PortalShortcut> list;
                for (auto it = asked.cbegin(); it != asked.cend(); ++it)
                    list.append({it.key(), {{u"description"_s, it->title}, {u"preferred_trigger"_s, it->trigger}}});
                Request::call(this, interface, u"BindShortcuts"_s,
                    {QVariant::fromValue(QDBusObjectPath(m_session)), QVariant::fromValue(list), QString()}, {}, 120000,
                    [this, asked](uint status, const QVariantMap& results) {
                        QList<PortalShortcut> bound;
                        results.value(u"shortcuts"_s).value<QDBusArgument>() >> bound;
                        QMap<QString, QString> shown;
                        if (!status)
                            for (const auto& item : bound)
                                shown.insert(item.id, item.properties.value(u"trigger_description"_s).toString());
                        finished(asked, shown);
                    });
            });
    }
    void finished(const QMap<QString, Entry>& asked, const QMap<QString, QString>& shown)
    {
        m_busy = false;
        for (auto it = asked.cbegin(); it != asked.cend(); ++it) {
            if (shown.contains(it.key())) m_registered.insert(it.key(), it->trigger);
            else m_refused.insert(it.key(), it->trigger);
        }
        if (shown.isEmpty()) {
            qWarning("Global shortcuts were not confirmed");
            m_support = {desktop::State::Failed, "shortcut-declined",
                         u"系统没有确认快捷键。可在系统键盘设置里新建快捷键，命令为 linuxshun --toggle。"_s};
        } else {
            m_support = {desktop::State::Ready, "ok", {}};
        }
        for (auto it = asked.cbegin(); it != asked.cend(); ++it) emit assigned(it.key(), shown.value(it.key()));
        m_flush.start();
    }

    desktop::Support m_support;
    QTimer m_flush;
    QString m_session;
    QMap<QString, Entry> m_wanted;
    QMap<QString, QString> m_registered, m_refused;
    bool m_busy = false;
};
}
std::unique_ptr<desktop::Hotkeys> makeHotkeys() { return std::make_unique<PortalHotkeys>(); }
}
#include "Hotkeys.moc"
