#include "ModifierInput.h"
#include "DoubleTapDetector.h"
#include "desktop/ModifierKeys.h"
#include "desktop/Select.h"
#include <QGuiApplication>
#include <QStyleHints>

namespace ws {
std::uint64_t steadyMs();
namespace {
using Key = DoubleTapDetector::Key;
constexpr Qt::Key kKeys[] {Qt::Key_Alt, Qt::Key_Control, Qt::Key_Shift, Qt::Key_Meta, Qt::Key_AltGr};
constexpr unsigned kCodes[] {0x12, 0x11, 0x10, 0x5b, 0xa5};
}
struct ModifierInput::Detector {
    DoubleTapDetector tap;
    bool held[5] {};
};
ModifierInput::ModifierInput(const QString& key, std::function<void(quint64,quint64)> trigger)
    : m_key(key), m_trigger(std::move(trigger))
{
    const auto type = key == u"Alt" ? Key::Alt : key == u"Shift" ? Key::Shift : Key::Ctrl;
    const Qt::Key target = type == Key::Ctrl ? Qt::Key_Control : type == Key::Alt ? Qt::Key_Alt : Qt::Key_Shift;
    const unsigned gap = QGuiApplication::styleHints()->mouseDoubleClickInterval();
    m_detector = std::make_unique<Detector>(Detector {DoubleTapDetector({.maxGapMs=gap, .key=type})});
    connect(&desktop::get<desktop::ModifierKeys>(), &desktop::ModifierKeys::edge, this,
            [this, target](Qt::Key pressed, bool down, quint64 now) { edge(target, pressed, down, now); });
}
void ModifierInput::edge(Qt::Key target, Qt::Key key, bool down, quint64 now)
{
    const auto found = std::ranges::find(kKeys, key);
    if (found == std::end(kKeys)) return;
    const auto index = found - kKeys;
    auto& self = *m_detector;
    if (self.held[index] == down) return;
    self.held[index] = down;
    if (down) {
        self.tap.keyDown(kCodes[index], now, 0, 0);
        for (int i = 0; i < 5; ++i) if (kKeys[i] != target && self.held[i]) self.tap.unseen();
    } else {
        const bool twice = self.tap.keyUp(kCodes[index], now, 0, 0);
        if (key != target) return;
        release(now, twice ? now - (uint32_t(now) - self.tap.firstPressTime()) : 0);
    }
}
ModifierInput::~ModifierInput() = default;
void ModifierInput::action()
{
    if (qgetenv("LINUXSHUN_APP_TEST")=="instant") qInfo() << "Action at" << steadyMs();
    m_actions.push_back(steadyMs());
    check();
}
void ModifierInput::release(quint64 time, quint64 first)
{
    if (qgetenv("LINUXSHUN_APP_TEST")=="instant") qInfo() << "Release at" << time << first << "delivered" << steadyMs();
    m_releases.push_back({time,first,steadyMs()});
    check();
}
void ModifierInput::check()
{
    const auto now = steadyMs();
    while (!m_releases.empty() && m_releases.front().received + 250 < now) m_releases.pop_front();
    while (!m_actions.empty() && m_actions.front() + 250 < now) m_actions.pop_front();
    if (m_actions.empty() || m_releases.empty()) return;
    const auto [released, first, received] = m_releases.front();
    m_releases.pop_front();
    m_actions.pop_front();
    if (first && m_firstAccepted >= first && m_firstAccepted < released) {
        m_firstAccepted = 0;
        m_trigger(first, released);
    } else m_firstAccepted = released;
}
}
