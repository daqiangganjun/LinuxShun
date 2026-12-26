// 托盘、托盘菜单和通知。
#include "Desktop.h"
#include <QPainter>
#include <QPainterPath>
namespace ws::monologo {
#include "../brand/MonoLogo.inc"
} // namespace ws::monologo
#include "LayerFocus.h"
#include "TrayAction.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QPainter>

using namespace Qt::StringLiterals;
namespace ws {
void showDesktopError(const QString& message)
{
    qWarning("Desktop operation failed");
    if (auto* item = qApp->property("notifier").value<KStatusNotifierItem*>())
        item->showMessage(QObject::tr("LinuxShun"), message, QString());
}
namespace {
QIcon menuIcon(const QString& symbol)
{
    const auto glyph = phosphor::resolve(symbol);
    if (!glyph) return {};
    QPixmap image(40, 40);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    QFont font(glyph->family);
    font.setPixelSize(36);
    painter.setFont(font);
    painter.setPen(qApp->palette().color(QPalette::Text));
    painter.drawText(image.rect(), Qt::AlignCenter, glyph->text);
    return QIcon(image);
}
}

class ActionNotification final : public QObject {
    Q_OBJECT
public:
    explicit ActionNotification(QObject* parent, const QString& title, const QString& body, const QString& icon, std::function<void()> action)
        : QObject(parent), callback(std::move(action))
    {
        auto bus = QDBusConnection::sessionBus();
        const QString service = u"org.freedesktop.Notifications"_s;
        const QString path = u"/org/freedesktop/Notifications"_s;
        bus.connect(service, path, service, u"ActionInvoked"_s, this, SLOT(invoked(uint,QString)));
        bus.connect(service, path, service, u"NotificationClosed"_s, this, SLOT(closed(uint,uint)));
        auto request = QDBusMessage::createMethodCall(service, path, service, u"Notify"_s);
        request << QGuiApplication::applicationDisplayName() << 0u << icon << title << body
            << QStringList{u"default"_s, tr("查看")} << QVariantMap{} << -1;
        auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(request), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* call) {
            QDBusPendingReply<uint> reply = *call;
            if (reply.isError()) { qWarning("Desktop notification failed"); deleteLater(); }
            else id = reply.value();
        });
    }
private slots:
    void invoked(uint entry, const QString& key)
    {
        if (id && id == entry && key == u"default") { id = 0; callback(); deleteLater(); }
    }
    void closed(uint entry, uint) { if (id == entry) deleteLater(); }
private:
    uint id = 0;
    std::function<void()> callback;
};

void Desktop::showNotification(const QString& title, const QString& message, std::function<void()> clicked, const QString& icon)
{
    if (!tray) { qWarning("No tray available for notification"); return; }
    if (clicked) new ActionNotification(tray.get(), title, message, icon, std::move(clicked));
    else tray->showMessage(title, message, QString());
}
void presentMenu(App* owner, Desktop* desktop, const std::vector<shell::MenuItem>& rows, std::function<void(int)> selected)
{
    auto* menu = desktop->menu;
    qDeleteAll(menu->findChildren<QMenu*>(Qt::FindDirectChildrenOnly));
    menu->clear();
    const auto fill = [&](QMenu* menu, const std::vector<shell::MenuItem>& entries, auto& self) -> void {
    for (const auto& row : entries) {
        if (row.text.isEmpty()) { menu->addSeparator(); continue; }
        if (!row.children.empty()) {
            auto* sub = menu->addMenu(menuIcon(row.glyph), row.text);
            sub->setEnabled(row.enabled);
            self(sub, row.children, self);
            continue;
        }
        auto* action = menu->addAction(menuIcon(row.glyph), row.text);
        action->setEnabled(row.enabled);
        if (row.glyph == u"\uE7E8" || row.glyph == u"\uE769" || row.checked) {
            action->setCheckable(true);
            action->setChecked(row.checked);
        }
        if (row.isDefault) menu->setDefaultAction(action);
        QObject::connect(action, &QAction::triggered, owner, [selected, id=row.id] { selected(id); });
    }
    };
    fill(menu, rows, fill);
}

void App::refreshTrayBadge()
{
    if (!m_desktop->tray) return;
    const bool badge = m_updater->badge() || (m_pluginUpdates && m_pluginUpdates->count() > 0);
    const auto color=qApp->palette().color(QPalette::WindowText);
    auto pixmap=m_settings.taskbarIcon==u"mono" ? QPixmap::fromImage(monologo::image(64,color))
                                              : qApp->windowIcon().pixmap(64,64);
    if (badge) {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(Qt::white, 2));
        painter.setBrush(QColor(220, 52, 59));
        painter.drawEllipse(QRect(42, 2, 20, 20));
    }
    m_desktop->tray->setIconByPixmap(QIcon(pixmap));
    m_desktop->tray->setToolTipTitle(tr("LinuxShun") + (m_updater->badge() ? u" "_s + m_updater->availableVersion() : QString()));
    showTrayMenu();
}

void App::setupTray()
{
    auto& d = *m_desktop;
    d.tray = std::make_unique<KStatusNotifierItem>(instanceId());
    qApp->setProperty("notifier", QVariant::fromValue(d.tray.get()));
    d.tray->setTitle(tr("LinuxShun"));
    d.tray->setStandardActionsEnabled(false);
    d.tray->setStatus(KStatusNotifierItem::Active);
    d.menu = new QMenu;
    d.tray->setContextMenu(d.menu);
    connect(d.menu, &QMenu::aboutToShow, this, [this] { showTrayMenu(); prefetchTrayMenus(); });
    const auto click = [this](const QString& action) { runTrayAction(action, steadyMs()); };
    connect(d.tray.get(), &KStatusNotifierItem::activateRequested, this, [this, click] { click(m_settings.trayLeftAction); });
    connect(d.tray.get(), &KStatusNotifierItem::secondaryActivateRequested, this, [this, click] { click(m_settings.trayMiddleAction); });
    connect(d.tray.get(), &KStatusNotifierItem::quitRequested, this, [this]{ if (prepareToQuit()) QCoreApplication::quit(); });
    refreshTrayBadge();
    d.focus = connect(qApp, &QGuiApplication::focusWindowChanged, this, [this] {
        if (m_desktop->stopping) return;
        layerfocus::activated(m_window);
        layerfocus::activated(m_clipWindow);
        const auto launcher = layerfocus::losing(m_window);
        const auto clipboard = layerfocus::losing(m_clipWindow);
        if (!launcher && !clipboard) return;
        QTimer::singleShot(90, this, [this, launcher, clipboard] {
            if (m_desktop->stopping) return;
            auto* focus = qApp->focusWindow();
            if (focus && (focus->type()==Qt::Popup || (focus->transientParent()
                && (focus->transientParent()==m_window || focus->transientParent()==m_clipWindow)))) return;
            // own：焦点给了本程序的其他窗口；other：本程序已没有焦点窗口。
            const char* to = focus ? "own window" : "another program";
            if (launcher && launcher==layerfocus::losing(m_window) && !m_launcher->pinned()
                && (!m_clipWindow || focus!=m_clipWindow)) {
                qInfo("Hiding launcher: keyboard focus moved to %s", to);
                hideLauncher();
            }
            if (clipboard && clipboard==layerfocus::losing(m_clipWindow) && !m_clipboard->pinned()
                && !m_clipboard->dragging()) {
                qInfo("Hiding clipboard: keyboard focus moved to %s", to);
                m_clipWindow->hide();
            }
        });
    });
}
}
#include "Tray.moc"
