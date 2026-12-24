#include "Desktop.h"
using namespace Qt::StringLiterals;
namespace ws {
#include "validPluginKeys.inc"

PluginHotkeys::PluginHotkeys(Pressed pressed) : m_pressed(std::move(pressed)) {}
PluginHotkeys::~PluginHotkeys() { if (m_desktop) remove(u"winshun.capture"_s); }

void PluginHotkeys::remove(const QString& owner)
{
    for (auto it = m_keys.begin(); it != m_keys.end();) {
        if (it->second.owner != owner) { ++it; continue; }
        m_desktop->unbind(it->first);
        it = m_keys.erase(it);
    }
}

QJsonObject PluginHotkeys::replace(const QString& owner, const QStringList& keys)
{
    QJsonObject errors;
    if (!m_desktop || owner != u"winshun.capture" || !valid(keys)) return {{u"invalid"_s, 87}};
    remove(owner);
    int id = 200;
    for (const auto& name : keys) {
        if (!allowed(name)) { errors.insert(name, 87); continue; }
        const auto sequence = hotkeys::normalized(name) == u"printscreen" ? u"Print"_s : name;
        if (!m_suspended && !m_desktop->bind(id, sequence, [this,owner,name] { m_pressed(owner, name); }))
            errors.insert(name, 1409);
        else m_keys.emplace(id++, Key{owner, name, hotkeys::normalized(name)});
    }
    return errors;
}

std::map<QString,QJsonObject> PluginHotkeys::setSuspended(bool suspended)
{
    m_suspended = suspended;
    QStringList wanted;
    for (const auto& [id,key] : m_keys) wanted << key.text;
    if (wanted.isEmpty()) return {};
    const auto capture = u"winshun.capture"_s;
    return {{capture, replace(capture, wanted)}};
}
}
