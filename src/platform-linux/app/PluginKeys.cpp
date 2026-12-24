#include "Desktop.h"
using namespace Qt::StringLiterals;
namespace ws {
#include "validPluginKeys.inc"
namespace {
const auto capture = u"winshun.capture"_s;
}
PluginHotkeys::PluginHotkeys(Pressed pressed) : m_pressed(std::move(pressed)) {}
PluginHotkeys::~PluginHotkeys() { if (m_desktop) remove(capture); }

void PluginHotkeys::remove(const QString& owner)
{
    if (owner!=capture) return;
    for (const auto& [id,key] : m_keys) m_desktop->unbind(id);
    m_keys.clear();
    m_wanted.clear();
    m_errors={};
}

QStringList PluginHotkeys::activeKeys() const
{
    QStringList active;
    for (const auto& [id,key] : m_keys)
        if (m_desktop->shortcuts.contains(id)) active << key.text;
    return active;
}

QJsonObject PluginHotkeys::replace(const QString& owner, const QStringList& keys)
{
    if (!m_desktop || owner!=capture || !valid(keys)) return {{u"invalid"_s,87}};
    m_wanted=keys;
    m_errors={};
    for (auto it=m_keys.begin(); it!=m_keys.end();) {
        if (keys.contains(it->second.text) && !m_suspended && m_desktop->shortcuts.contains(it->first)) { ++it; continue; }
        m_desktop->unbind(it->first);
        it=m_keys.erase(it);
    }
    if (m_suspended) return {};
    QSet<QString> seen;
    for (const auto& name : keys) {
        const auto norm=hotkeys::normalized(name);
        if (!allowed(name)) { m_errors.insert(name,87); continue; }
        if (seen.contains(norm)) { m_errors.insert(name,1409); continue; }
        seen.insert(norm);
        int id=200;
        if (const auto found=std::ranges::find_if(m_keys,[&](const auto& row){return row.second.text==name;}); found!=m_keys.end())
            id=found->first;
        else while (m_keys.contains(id)) ++id;
        const auto sequence=norm==u"printscreen" ? u"Print"_s : name;
        if (!m_desktop->bind(id,sequence,[this,owner,name]{m_pressed(owner,name);})) {
            m_errors.insert(name,1409);
            m_desktop->unbind(id);
            m_keys.erase(id);
        } else m_keys.emplace(id,Key{owner,name,norm});
    }
    return m_errors;
}

std::map<QString,QJsonObject> PluginHotkeys::setSuspended(bool suspended)
{
    m_suspended=suspended;
    return {{capture,replace(capture,m_wanted)}};
}

bool PluginHotkeys::retry()
{
    if (m_suspended || m_wanted.empty()) return false;
    const auto old = m_errors;
    replace(capture,m_wanted);
    return old != m_errors;
}
}
