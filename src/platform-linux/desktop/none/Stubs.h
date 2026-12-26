#pragma once
// 全部能力的“不支持”实现，也是测试替身（tests/desktop/Fakes.h）的基类。
#include "../Hotkeys.h"
#include "../ModifierKeys.h"
#include "../WindowList.h"
#include "../Pointer.h"
#include "../Overlays.h"
#include "../ScreenGrab.h"
#include "../ScreenCast.h"
#include "../ClipboardControl.h"
#include "../InputInjector.h"
#include "../Session.h"
#include "../SecretStore.h"
#include "../ShellControls.h"
#include "../FileManager.h"

#include <QGuiApplication>
#include <QScreen>
#include <unistd.h>

namespace ws::desktop::none {
template<class Interface> struct Stub : Interface {
    explicit Stub(Support reason = {}) : why(std::move(reason)) {}
    const char* name() const override { return "none"; }
    Support support() const override { return why; }
    Support why;
};

struct Hotkeys : Stub<desktop::Hotkeys> {
    using Stub<desktop::Hotkeys>::Stub;
    Bound bind(const QString&, const QString&, const QKeySequence&) override { return Bound::Unsupported; }
    void unbind(const QString&) override {}
    Bound probe(const QKeySequence&) const override { return Bound::Unsupported; }
};

struct ModifierKeys : Stub<desktop::ModifierKeys> {
    using Stub<desktop::ModifierKeys>::Stub;
    Qt::KeyboardModifiers held() const override { return {}; }
};

struct WindowList : Stub<desktop::WindowList> {
    using Stub<desktop::WindowList>::Stub;
    QList<WindowInfo> windows() const override { return {}; }
    bool request(const QByteArray&, Action, const QString&) override { return false; }
    void showDesktop(bool) override {}
};

struct Pointer : Stub<desktop::Pointer> {
    using Stub<desktop::Pointer>::Stub;
    void track(QObject*, bool) override {}
    void guard(QPoint) override {}
    Sample last() const override { return {}; }
};

struct Overlays : Stub<desktop::Overlays> {
    using Stub<desktop::Overlays>::Stub;
    // 当作普通窗口，位置和层级由桌面决定。
    void apply(QWindow*, QScreen*, const Role&) override {}
    QPoint offset(QWindow*) const override { return {}; }
    void takeFocus(QQuickWindow*, const QString&, std::function<void(bool)> done) override { done(false); }
    void dropFocus(QQuickWindow*) override {}
    QScreen* activeScreen() const override { return QGuiApplication::primaryScreen(); }
    QRect workArea(QScreen* screen) const override { return screen ? screen->availableGeometry() : QRect(); }
};

struct ScreenGrab : Stub<desktop::ScreenGrab> {
    using Stub<desktop::ScreenGrab>::Stub;
    void grab(const QList<QScreen*>&, bool, bool, std::function<void(QList<Shot>, Support)> done) override { done({}, why); }
};

struct ScreenCast : Stub<desktop::ScreenCast> {
    using Stub<desktop::ScreenCast>::Stub;
    std::unique_ptr<QObject> open(const QRect&, const QByteArray&, int, Stream&, Support& result) override
    {
        result = why;
        return {};
    }
};

struct ClipboardControl : Stub<desktop::ClipboardControl> {
    using Stub<desktop::ClipboardControl>::Stub;
    QList<QByteArray> types(bool) const override { return {}; }
    void receive(const QByteArray&, int fd, bool) override { ::close(fd); }
    void publish(const Formats&) override {}
    void clear() override {}
};

struct InputInjector : Stub<desktop::InputInjector> {
    using Stub<desktop::InputInjector>::Stub;
    void enable(bool) override {}
    bool send(const QList<unsigned>&) override { return false; }
    QList<QList<unsigned>> strokes(const QString&) override { return {}; }
    bool move(int, int) override { return false; }
    bool click(int, bool, int) override { return false; }
};

struct Session : Stub<desktop::Session> {
    using Stub<desktop::Session>::Stub;
    bool locked() const override { return false; }
    void watchIdle(QObject*, int, std::function<void(bool)>, bool) override {}
    bool inhibit(QObject*, bool) override { return false; }
};

struct SecretStore : Stub<desktop::SecretStore> {
    using Stub<desktop::SecretStore>::Stub;
    std::optional<QByteArray> read(const QString&, Support& result) override { result = why; return {}; }
    bool write(const QString&, const QByteArray&, Support& result) override { result = why; return false; }
    QStringList keys(const QString&, Support& result) override { result = why; return {}; }
    bool unlock(Support& result) override { result = why; return false; }
};

struct ShellControls : Stub<desktop::ShellControls> {
    using Stub<desktop::ShellControls>::Stub;
    Support can(Action) const override { return why; }
    bool run(Action) override { return false; }
    std::optional<bool> dark() const override { return {}; }
    bool setDark(bool) override { return false; }
    Support changeBrightness(int) override { return why; }
    void settings(std::vector<PlaceInfo>&, const std::stop_token&) override {}
    QStringList settingsCommand(const QString&) const override { return {}; }
};

struct FileManager : Stub<desktop::FileManager> {
    using Stub<desktop::FileManager>::Stub;
    bool syncMenus(const QList<MenuEntry>&) override { return false; }
    bool owns(const WindowInfo&) const override { return false; }
    std::optional<bool> showHidden(std::optional<bool>) override { return {}; }
};
}
