#include "KWinPointer.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDateTime>
#include <QMutex>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QUuid>

#include <chrono>
#include <optional>

using namespace Qt::StringLiterals;
namespace ws::desktop::kde {
namespace {
const auto scripting = u"org.kde.kwin.Scripting"_s;
QString kwin() { return u"org.kde.KWin"_s; }
quint64 steadyNow()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

class KWinPointer final : public desktop::Pointer, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.linuxshun.Pointer")
public:
    KWinPointer()
    {
        const auto bus = QDBusConnection::sessionBus();
        m_present = bus.isConnected() && bus.interface()->isServiceRegistered(kwin()).value();
    }
    ~KWinPointer() override { stop(); }
    const char* name() const override { return "kde"; }
    Support support() const override
    {
        if (!m_present) return {State::Unsupported, "no-kwin", u"当前桌面不向程序提供指针位置。"_s};
        if (m_failed) return {State::Failed, "script-failed", u"KWin 指针跟踪脚本启动失败。请检查脚本接口与运行目录权限。"_s};
        return {State::Ready, "ok", {}};
    }
    void track(QObject* user, bool on) override
    {
        if (on && !m_users.contains(user)) {
            m_users.insert(user);
            connect(user, &QObject::destroyed, this, [this, user] { track(user, false); });
            if (m_users.size() == 1) start(user->property("scriptName").toString());
        } else if (!on && m_users.remove(user)) {
            user->disconnect(this);
            if (m_users.isEmpty()) stop();
        }
    }
    void guard(QPoint point) override
    {
        m_guard = point;
        if (m_script.isEmpty()) return;
        const auto name = m_script;
        stop();
        start(name);
    }
    Sample last() const override
    {
        const QMutexLocker lock(&m_mutex);
        return m_last;
    }

public slots:
    void position(int x, int y, const QString& window, bool clear, const QString& sampled)
    {
        if (!calledFromDBus() || message().service() != m_compositor) return;
        const auto age = std::max<qint64>(0, QDateTime::currentMSecsSinceEpoch() - sampled.toLongLong());
        Sample sample {{x, y}, window.toLatin1(), clear ? window.toLatin1() : QByteArray(), steadyNow() - age};
        {
            const QMutexLocker lock(&m_mutex);
            m_last = sample;
        }
        emit moved(sample);
    }
    void interactive(const QString& window, bool active)
    {
        if (calledFromDBus() && message().service() == m_compositor) emit moving(window.toLatin1(), active);
    }

private:
    void start(QString name)
    {
        m_failed = true;
        if (name.isEmpty()) name = u"linuxshun-pointer-%1"_s.arg(QCoreApplication::applicationPid());
        auto bus = QDBusConnection::sessionBus();
        if (!unloadScript(name)) return;
        m_compositor = bus.interface()->serviceOwner(kwin()).value();
        m_object = u"/Pointer_"_s + QUuid::createUuid().toString(QUuid::Id128);
        if (m_compositor.isEmpty() || !bus.registerObject(m_object, this, QDBusConnection::ExportAllSlots)) return;
        m_script = name;
        QTemporaryFile file(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + u"/pointer-XXXXXX.js"_s);
        const QPoint at = m_guard.value_or(QPoint());
        // guard 非空时（自动滚动）核对那一点与指针下最上层的窗口、前台窗；否则按 KWin 的命中结果区分桌面和面板。
        const auto js = QString::fromLatin1(R"(
const owner = "%1", path = "%2";
const guard = %4, self = %7;
function topAt(x,y,initial) {
    const windows = workspace.stackingOrder;
    for (let i = windows.length-1; i >= 0; --i) {
        const w = windows[i], r = w.frameGeometry;
        if ((initial && w.pid === self) || w.minimized || w.hidden || w.deleted || w.opacity === 0 || w.desktopWindow) continue;
        if (w.desktops.length && !w.desktops.includes(workspace.currentDesktop)) continue;
        if (x >= r.x && y >= r.y && x < r.x+r.width && y < r.y+r.height) return w;
    }
    return null;
}
const original = guard ? topAt(%5,%6,true) : null;
let alive = true;
function update() {
    if (!alive) return;
    const p = workspace.cursorPos;
    let id = "", clear = false;
    if (guard) {
        const active = workspace.activeWindow;
        const w = topAt(p.x,p.y);
        clear = !!(w && w === original && w === topAt(%5,%6) && !w.deleted && w.pid !== self &&
                   (w === active || (active && active.pid === self)));
        id = w ? String(w.internalId) : "";
    } else {
        const w = workspace.windowAt(p,1)[0];
        id = !w ? "" : w.desktopWindow || w.dock ? "shell" : w.specialWindow ? "" : String(w.internalId);
    }
    callDBus(owner, path, "org.linuxshun.Pointer", "position", Math.round(p.x), Math.round(p.y), id, clear, String(Date.now()));
}
function observe(w) {
    const report = function(active) {
        if (alive) callDBus(owner, path, "org.linuxshun.Pointer", "interactive", String(w.internalId), active);
    };
    w.interactiveMoveResizeStarted.connect(function(){ if (w.move) report(true); });
    w.interactiveMoveResizeFinished.connect(function(){ report(false); });
}
var check;
if (guard) {
    check = new QTimer();
    check.interval = 25;
    check.timeout.connect(update);
    check.start();
}
// 程序异常退出后脚本自行卸载。
const watch = new QTimer();
watch.interval = 500;
watch.timeout.connect(function(){
    update();
    callDBus("org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus","NameHasOwner",owner,function(active){
        if (active) return;
        alive = false;
        workspace.cursorPosChanged.disconnect(update);
        watch.stop();
        callDBus("org.kde.KWin","/Scripting","org.kde.kwin.Scripting","unloadScript","%3");
    });
});
watch.start();
workspace.cursorPosChanged.connect(update);
workspace.windowActivated.connect(update);
workspace.windowAdded.connect(observe);
workspace.windowAdded.connect(update);
workspace.windowRemoved.connect(update);
workspace.windowList().forEach(observe);
update();
)").arg(bus.baseService(), m_object, name, m_guard ? u"true"_s : u"false"_s,
         QString::number(at.x()), QString::number(at.y()), QString::number(QCoreApplication::applicationPid())).toUtf8();
        if (!file.open() || file.write(js) != js.size() || !file.flush()) return stop();
        auto load = QDBusMessage::createMethodCall(kwin(), u"/Scripting"_s, scripting, u"loadScript"_s);
        load << file.fileName() << name;
        const QDBusReply<int> id = bus.call(load, QDBus::Block, 750);
        if (!id.isValid() || id.value() < 0) {
            qWarning("KWin pointer tracking unavailable");
            return stop();
        }
        const auto run = QDBusMessage::createMethodCall(kwin(), u"/Scripting/Script%1"_s.arg(id.value()),
                                                        u"org.kde.kwin.Script"_s, u"run"_s);
        const auto result = bus.call(run, QDBus::Block, 750);
        if (result.type() != QDBusMessage::ReplyMessage) {
            qWarning() << "Could not start pointer script" << result.errorName();
            return stop();
        }
        m_failed = false;
    }
    void stop()
    {
        if (m_script.isEmpty()) return;
        unloadScript(std::exchange(m_script, {}));
        QDBusConnection::sessionBus().unregisterObject(m_object);
    }

    bool m_present = false, m_failed = false;
    QSet<QObject*> m_users;
    std::optional<QPoint> m_guard;
    QString m_script, m_object, m_compositor;
    mutable QMutex m_mutex;
    Sample m_last;
};
}

bool unloadScript(const QString& name)
{
    auto bus = QDBusConnection::sessionBus();
    const auto invoke = [&](const QString& action) {
        auto request = QDBusMessage::createMethodCall(kwin(), u"/Scripting"_s, scripting, action);
        return QDBusReply<bool>(bus.call(request << name, QDBus::Block, 750));
    };
    const auto active = invoke(u"isScriptLoaded"_s);
    if (active.isValid() && !active.value()) return true;
    const auto removed = invoke(u"unloadScript"_s);
    if (removed.isValid() && removed.value()) return true;
    qWarning() << "Could not unload pointer script" << name;
    return false;
}
std::unique_ptr<desktop::Pointer> makePointer() { return std::make_unique<KWinPointer>(); }
}
#include "KWinPointer.moc"
