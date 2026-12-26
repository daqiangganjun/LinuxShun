#include "HeldKeys.h"
#include "platform/Paster.h"
#include "app/keystate.h"
#include <QGuiApplication>
#include <cstring>
#include <optional>
#include <wayland-client.h>

namespace ws {
namespace {
// 失焦后 Qt 缓存的修饰键可能一直停在打开面板的 Meta 按下。
std::optional<unsigned> keyState;
quint64 gesture=0;
}
void bindHeldKeys(org_kde_kwin_keystate*& keys, wl_registry* r, uint32_t id, const char* name, uint32_t v)
{
    if (!strcmp(name, org_kde_kwin_keystate_interface.name) && v >= 5) {
        keys = static_cast<org_kde_kwin_keystate*>(wl_registry_bind(r,id,&org_kde_kwin_keystate_interface,5));
        keyState = 0;
        static const org_kde_kwin_keystate_listener states {
            [](void* ptr, org_kde_kwin_keystate*, uint32_t key, uint32_t state) {
                if (key < 3 || key >= 8) return;
                auto& held = *keyState;
                if (state == ORG_KDE_KWIN_KEYSTATE_STATE_PRESSED) {
                    if (!held) ++gesture;
                    held |= 1u << key;
                }
                else held &= ~(1u << key);
            }};
        org_kde_kwin_keystate_add_listener(keys, &states, nullptr);
        org_kde_kwin_keystate_fetchStates(keys);
    }
}
void releaseHeldKeys(org_kde_kwin_keystate* keys)
{
    if (keys) { org_kde_kwin_keystate_destroy(keys); keyState.reset(); }
}
quint64 clipboardGesture() { return gesture; }
Qt::KeyboardModifiers heldClipboardKeys()
{
    if (!keyState) return QGuiApplication::keyboardModifiers();
    Qt::KeyboardModifiers mods;
    if (*keyState & (1u << ORG_KDE_KWIN_KEYSTATE_KEY_ALT)) mods |= Qt::AltModifier;
    if (*keyState & (1u << ORG_KDE_KWIN_KEYSTATE_KEY_CONTROL)) mods |= Qt::ControlModifier;
    if (*keyState & (1u << ORG_KDE_KWIN_KEYSTATE_KEY_SHIFT)) mods |= Qt::ShiftModifier;
    if (*keyState & (1u << ORG_KDE_KWIN_KEYSTATE_KEY_META)) mods |= Qt::MetaModifier;
    return mods;
}
bool paste::modifiersDown()
{
    return keyState ? *keyState != 0 : QGuiApplication::keyboardModifiers() != Qt::NoModifier;
}
}
