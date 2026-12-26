// WindowList 的契约测试：替身和 KDE 后端跑同一份；KDE 后端另与 KWayland 的独立观察对照。
#include "Contract.h"
#include "Fakes.h"
#include "desktop/Select.h"

#include <KWayland/Client/plasmawindowmanagement.h>
#include <KWayland/Client/registry.h>
#include <QGuiApplication>
#include <QPainter>
#include <QRasterWindow>
#include <QSet>
#include <QSignalSpy>
#include <QtGui/qguiapplication_platform.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
using namespace ws::desktop;
namespace kw = KWayland::Client;

namespace {
class Plain : public QRasterWindow {
public:
    explicit Plain(const QString& title) { setTitle(title); resize(320, 200); }
    void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(QRect({}, size()), Qt::darkCyan); }
};
}

class WindowsContract : public QObject {
    Q_OBJECT
    static std::optional<WindowInfo> titled(const WindowList& list, const QString& title)
    {
        for (const auto& window : list.windows())
            if (window.title == title) return window;
        return {};
    }
    // 任何实现都要满足的部分。
    static void exercise(WindowList& list, const QString& title)
    {
        QSet<QByteArray> ids;
        QSet<quint64> orders;
        for (const auto& window : list.windows()) {
            QVERIFY(!window.id.isEmpty() && !ids.contains(window.id) && !orders.contains(window.order));
            ids.insert(window.id);
            orders.insert(window.order);
        }
        const auto found = titled(list, title);
        QVERIFY(found);
        QCOMPARE(list.window(found->id)->order, found->order);
        QCOMPARE(list.byOrder(found->order)->id, found->id);
        QVERIFY(!list.window("missing"));
    }
private slots:
    void bare() { contract::bare<WindowList>(); }
    void kde()
    {
        CONTRACT_SERVICE_ONLY();
        auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        const auto list = WindowList::candidates().front().make();
        contract::backend(*list);
        QVERIFY(list->support());
        list->sync();

        kw::Registry registry;
        kw::PlasmaWindowManagement* observer = nullptr;
        connect(&registry, &kw::Registry::plasmaWindowManagementAnnounced, this, [&](quint32 name, quint32 version) {
            observer = registry.createPlasmaWindowManagement(name, version, &registry);
        });
        registry.create(wayland->display());
        registry.setup();
        QTRY_VERIFY(observer);

        // 前台通知发出时，标题和进程号必须已经到了。
        QStringList incomplete;
        connect(list.get(), &WindowList::activeChanged, this, [&](const QByteArray& id) {
            if (id.isEmpty()) return;
            const auto window = list->window(id);
            if (!window || window->title.isEmpty() || !window->pid || !(window->flags & WindowInfo::Active))
                incomplete << QString::fromUtf8(id);
        });
        QSignalSpy changed(list.get(), &WindowList::changed);
        const auto pid = QCoreApplication::applicationPid();
        Plain first(u"Contract first"_s), second(u"Contract second"_s);
        first.show();
        QTRY_VERIFY(titled(*list, first.title()));
        second.show();
        second.requestActivate();
        QTRY_VERIFY(titled(*list, second.title()) && (titled(*list, second.title())->flags & WindowInfo::Active));
        QVERIFY(changed.size() > 0);
        QCOMPARE(list->windows().front().title, second.title()); // 顶层在前
        exercise(*list, first.title());

        const auto one = *titled(*list, first.title());
        QCOMPARE(one.pid, pid);
        QCOMPARE(one.frame.size(), one.client.isEmpty() ? one.frame.size() : one.frame.size().expandedTo(one.client.size()));
        QVERIFY(one.flags & WindowInfo::OnThisDesktop);
        // 与 KWayland 看到的一致。
        QTRY_VERIFY(std::ranges::count_if(observer->windows(), [pid](auto* w) { return w->pid() == quint32(pid); }) == 2);
        for (auto* other : observer->windows()) {
            const auto mine = list->window(other->uuid());
            QVERIFY(mine);
            QTRY_COMPARE(list->window(other->uuid())->frame, other->geometry());
            QCOMPARE(mine->title, other->title());
            QCOMPARE(mine->app, other->appId());
            QCOMPARE(mine->pid, qint64(other->pid()));
            QCOMPARE(bool(mine->flags & WindowInfo::Active), other->isActive());
            QCOMPARE(bool(mine->flags & WindowInfo::SkipTaskbar), other->skipTaskbar());
            QCOMPARE(bool(mine->flags & WindowInfo::Movable), other->isMovable());
        }

        QVERIFY(list->request(one.id, WindowList::Action::Activate));
        QTRY_VERIFY(list->window(one.id)->flags & WindowInfo::Active);
        QVERIFY(list->request(one.id, WindowList::Action::ToggleKeepAbove));
        QTRY_VERIFY(list->window(one.id)->flags & WindowInfo::KeepAbove);
        QVERIFY(list->request(one.id, WindowList::Action::ToggleMinimize));
        QTRY_VERIFY(list->window(one.id)->flags & WindowInfo::Minimized);
        first.destroy();
        QTRY_VERIFY(!list->window(one.id));
        QVERIFY(!list->request(one.id, WindowList::Action::Activate));
        QVERIFY2(incomplete.isEmpty(), qPrintable(incomplete.join(u' ')));
    }
    void fake()
    {
        CONTRACT_SERVICE_ONLY();
        fakes::FakeWindowList list;
        list.list = {{"a", {}, u"app"_s, u"One"_s, 1, {}, 0, {}, 1}, {"b", "a", u"app"_s, u"Two"_s, 1, {}, 0, {}, 2}};
        contract::backend(list);
        exercise(list, u"One"_s);
    }
};
QTEST_MAIN(WindowsContract)
#include "contract_windows.moc"
