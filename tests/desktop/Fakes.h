#pragma once
// 各能力的替身：数据可设，调用记在 calls 里；信号直接 emit。用法：
//   auto fake = std::make_unique<FakeSession>(); auto* session = fake.get();
//   ws::desktop::inject<ws::desktop::Session>(std::move(fake)); // 在使用者连接信号之前
#include "desktop/Select.h"
#include "desktop/none/Stubs.h"

#include <QHash>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>

namespace fakes {
using namespace ws::desktop;

inline Support ready() { return {State::Ready, "ok", {}}; }

template<class Base> struct Fake : Base {
    Fake() : Base(ready()) {}
    const char* name() const override { return "fake"; }
    quint32 features() const override { return has; }
    quint32 has = ~0u;
    mutable QStringList calls;
};

struct FakeHotkeys : Fake<none::Hotkeys> {
    Bound bind(const QString& id, const QString&, const QKeySequence& key) override
    {
        if (probe(key) == Bound::Taken && keys.value(id) != key) return Bound::Taken;
        calls << QStringLiteral("bind ") + id;
        keys.insert(id, key);
        return Bound::Yes;
    }
    void unbind(const QString& id) override { calls << QStringLiteral("unbind ") + id; keys.remove(id); }
    Bound probe(const QKeySequence& key) const override
    {
        return taken.contains(key.toString()) || keys.values().contains(key) ? Bound::Taken : Bound::Yes;
    }
    QHash<QString, QKeySequence> keys;
    QSet<QString> taken; // 别的程序占用的键
};

struct FakeModifierKeys : Fake<none::ModifierKeys> {
    Qt::KeyboardModifiers held() const override { return down; }
    Qt::KeyboardModifiers down;
};

struct FakeWindowList : Fake<none::WindowList> {
    QList<WindowInfo> windows() const override { return list; }
    bool request(const QByteArray& id, Action action, const QString&) override
    {
        calls << QString::fromUtf8(id) + u' ' + QString::number(int(action));
        return true;
    }
    void showDesktop(bool on) override { calls << QStringLiteral("show-desktop ") + QString::number(on); }
    QList<WindowInfo> list;
};

struct FakePointer : Fake<none::Pointer> {
    void track(QObject*, bool on) override { calls << QStringLiteral("track ") + QString::number(on); }
    void guard(QPoint point) override { guarded = point; }
    Sample last() const override { return sample; }
    Sample sample;
    QPoint guarded;
};

struct FakeOverlays : Fake<none::Overlays> {
    void apply(QWindow* window, QScreen*, const Role& role) override { roles.insert(window, role); }
    Role role(QWindow* window) const override { return roles.value(window); }
    QPoint offset(QWindow* window) const override { return roles.value(window).offset; }
    void takeFocus(QQuickWindow*, const QString&, std::function<void(bool)> done) override { done(focusable); }
    QHash<QWindow*, Role> roles;
    bool focusable = true;
};

struct FakeScreenGrab : Fake<none::ScreenGrab> {
    void grab(const QList<QScreen*>&, bool, bool, std::function<void(QList<Shot>, Support)> done) override { done(shots, ready()); }
    QList<Shot> shots;
};

struct FakeScreenCast : Fake<none::ScreenCast> {
    std::unique_ptr<QObject> open(const QRect& region, const QByteArray&, int, Stream& stream, Support& result) override
    {
        stream = next;
        stream.covers = region;
        result = ready();
        return std::make_unique<QObject>();
    }
    Stream next;
};

struct FakeClipboardControl : Fake<none::ClipboardControl> {
    QList<QByteArray> types(bool primary) const override { return (primary ? selection : data).keys(); }
    void receive(const QByteArray& type, int fd, bool primary) override
    {
        const auto bytes = (primary ? selection : data).value(type);
        if (::write(fd, bytes.constData(), bytes.size()) != bytes.size()) calls << QStringLiteral("short write");
        ::close(fd);
    }
    void publish(const Formats& formats) override { data = formats; emit selectionChanged(false); }
    void clear() override { data.clear(); emit selectionChanged(false); }
    Formats data, selection;
};

struct FakeInputInjector : Fake<none::InputInjector> {
    void enable(bool on) override { calls << QStringLiteral("enable ") + QString::number(on); }
    bool send(const QList<unsigned>& keys) override { sent << keys; return true; }
    bool move(int dx, int dy) override { calls << QStringLiteral("move %1 %2").arg(dx).arg(dy); return true; }
    bool click(int button, bool down, int wheel) override { calls << QStringLiteral("click %1 %2 %3").arg(button).arg(down).arg(wheel); return true; }
    QList<QList<unsigned>> sent;
};

struct FakeSession : Fake<none::Session> {
    bool locked() const override { return isLocked; }
    void watchIdle(QObject* owner, int ms, std::function<void(bool)> changed, bool) override
    {
        watches << Watch {owner, ms, std::move(changed)};
    }
    bool inhibit(QObject*, bool screen) override { calls << QStringLiteral("inhibit ") + QString::number(screen); return true; }
    void lock(bool on) { if (isLocked != on) { isLocked = on; emit lockedChanged(on); } }
    void idle(bool on) { for (const auto& watch : watches) if (watch.owner) watch.changed(on); }
    struct Watch { QPointer<QObject> owner; int ms; std::function<void(bool)> changed; };
    QList<Watch> watches;
    bool isLocked = false;
};

struct FakeSecretStore : Fake<none::SecretStore> {
    std::optional<QByteArray> read(const QString& key, Support& result) override
    {
        result = ready();
        if (!values.contains(key)) { result.code = "not-found"; return {}; }
        return values.value(key);
    }
    bool write(const QString& key, const QByteArray& value, Support& result) override
    {
        result = ready();
        if (value.isEmpty()) values.remove(key);
        else values.insert(key, value);
        return true;
    }
    QStringList keys(const QString& prefix, Support& result) override
    {
        result = ready();
        return values.keys().filter(QRegularExpression(u'^' + QRegularExpression::escape(prefix)));
    }
    bool unlock(Support& result) override { result = ready(); return true; }
    QHash<QString, QByteArray> values;
};

struct FakeShellControls : Fake<none::ShellControls> {
    Support can(Action) const override { return ready(); }
    bool run(Action action) override { calls << QStringLiteral("run ") + QString::number(int(action)); return true; }
    std::optional<bool> dark() const override { return isDark; }
    bool setDark(bool on) override { isDark = on; return true; }
    bool isDark = false;
};

struct FakeFileManager : Fake<none::FileManager> {
    bool syncMenus(const QList<MenuEntry>& entries) override { menus = entries; return true; }
    bool owns(const WindowInfo& window) const override { return window.app == program; }
    std::optional<bool> showHidden(std::optional<bool> change) override { if (change) hidden = *change; return hidden; }
    QList<MenuEntry> menus;
    QString program;
    bool hidden = false;
};
}
