namespace ws::integration {
using desktop::WindowInfo;
Front front()
{
    const auto active = paste::activeWindow();
    if (!active || (active->flags & WindowInfo::Minimized) || active->id.isEmpty() || paste::screenLocked()) return {};
    return {active->pid, active->id, active->app, !active->parent.isEmpty()};
}

QByteArray parentProgram()
{
    const auto active = paste::activeWindow();
    if (!active) return {};
    const auto parent = paste::windows().window(active->parent);
    return (parent ? parent->app : active->app).toUtf8();
}

QRect frameOf(const QByteArray& uuid)
{
    const auto found = paste::windows().window(uuid);
    return found ? found->frame : QRect();
}

void follow(const QByteArray& uuid,QObject* context,std::function<void(QRect)> moved,std::function<void()> closed)
{
    const auto found = paste::windows().window(uuid);
    if (!found) return;
    auto* link = new QObject(context);
    QObject::connect(&paste::windows(),&desktop::WindowList::changed,link,
        [uuid,link,last=found->frame,moved=std::move(moved),closed=std::move(closed)]() mutable {
            const auto now = paste::windows().window(uuid);
            if (!now) {
                QObject::disconnect(&paste::windows(),nullptr,link,nullptr);
                link->deleteLater();
                closed();
            } else if (now->frame != last) {
                last = now->frame;
                moved(last);
            }
        });
}

void activateDialog(const QByteArray& uuid)
{
    if (!paste::screenLocked()) paste::windows().request(uuid, desktop::WindowList::Action::Activate);
}

QList<qint64> dolphinProcesses()
{
    QList<qint64> processes;
    if (paste::screenLocked()) return processes;
    for (const auto& window : paste::windows().windows())
        if ((window.app==u"org.kde.dolphin" || window.app==u"dolphin") && !processes.contains(window.pid))
            processes.append(window.pid);
    return processes;
}

void returnFocus()
{
    if (paste::screenLocked()) return;
    for (const auto& window : paste::windows().windows())
        if (!(window.flags & WindowInfo::Minimized) && window.id==paste::lastExternal) {
            paste::windows().request(window.id, desktop::WindowList::Action::Activate);
            return;
        }
}

void observe(QObject* observer, std::function<void()> change)
{
    if (!paste::keyboard) {
        paste::whenReady=[observer=QPointer(observer),change=std::move(change)]{
            if (observer) observe(observer,change);
        };
        return;
    }
    QObject::connect(paste::broker, &input::InputBroker::changed, observer, change);
    if (!paste::windows().support()) return;
    // 只在前台窗口换了，或它的父窗口、应用标识变了时通知。
    struct Seen {
        QByteArray id, parent;
        QString app;
        bool operator==(const Seen&) const = default;
    };
    const auto current = [] {
        const auto active = paste::activeWindow();
        return active ? Seen{active->id, active->parent, active->app} : Seen{};
    };
    const auto seen = std::make_shared<Seen>(current());
    QObject::connect(&paste::windows(),&desktop::WindowList::changed,observer,[seen,current,change]{
        const auto now = current();
        if (now == *seen) return;
        *seen = now;
        change();
    });
    change();
}

bool chord(const Front& target, unsigned code)
{
    if ((code != KEY_ENTER && code != KEY_L) || !accessibility().enabled() || !paste::authorized() || target != front()
        || paste::modifiersDown() || QGuiApplication::focusWindow()) return false;
    const auto keys = code==KEY_ENTER ? QList<unsigned>{KEY_ENTER} : QList<unsigned>{KEY_LEFTCTRL,KEY_L};
    return paste::broker->perform(paste::pasteClient,keys).isEmpty();
}
}
