#include "Desktop.h"
using namespace Qt::StringLiterals;
namespace ws {
#include "validPluginKeys.inc"
namespace {
const auto capture = u"linuxshun.capture"_s;
}
PluginHotkeys::PluginHotkeys(Pressed pressed) : m_pressed(std::move(pressed)) {}
PluginHotkeys::~PluginHotkeys() { if (m_desktop) for (const auto& owner : m_wanted.keys()) remove(owner); }

void PluginHotkeys::remove(const QString& owner)
{
    replace(owner,{});
    m_wanted.remove(owner);
    m_errors.remove(owner);
}

QStringList PluginHotkeys::activeKeys() const
{
    QStringList active;
    for (const auto& [id,key] : m_keys)
        if (key.owner==capture && m_desktop->shortcuts.contains(id)) active << key.text;
    return active;
}

QJsonObject PluginHotkeys::replace(const QString& owner, const QStringList& keys)
{
    if (!m_desktop || owner.isEmpty() || !valid(keys)) return {{u"invalid"_s,87}};
    m_wanted[owner]=keys;
    m_errors.remove(owner);
    QJsonObject failures;
    for (auto it=m_keys.begin(); it!=m_keys.end();) {
        if (it->second.owner!=owner) { ++it; continue; }
        if (keys.contains(it->second.text) && !m_suspended && m_desktop->shortcuts.contains(it->first)) { ++it; continue; }
        m_desktop->unbind(it->first);
        it=m_keys.erase(it);
    }
    if (m_suspended) return {};
    QSet<QString> seen;
    for (const auto& name : keys) {
        const auto norm=hotkeys::normalized(name);
        if (!allowed(name)) { failures.insert(name,87); continue; }
        if (seen.contains(norm)) { failures.insert(name,1409); continue; }
        seen.insert(norm);
        int id=400;
        if (const auto found=std::ranges::find_if(m_keys,[&](const auto& row){return row.second.owner==owner && row.second.text==name;}); found!=m_keys.end())
            id=found->first;
        else while (m_keys.contains(id)) ++id;
        const auto sequence=norm==u"printscreen" ? u"Print"_s : name;
        if (!m_desktop->bind(id,sequence,[this,owner,name]{m_pressed(owner,name);})) {
            failures.insert(name,1409);
            m_desktop->unbind(id);
            m_keys.erase(id);
        } else m_keys.emplace(id,Key{owner,name,norm});
    }
    if (!failures.isEmpty()) m_errors[owner]=failures;
    return failures;
}

std::map<QString,QJsonObject> PluginHotkeys::setSuspended(bool suspended)
{
    m_suspended=suspended;
    std::map<QString,QJsonObject> result;
    for (const auto& owner : m_wanted.keys()) result[owner]=replace(owner,m_wanted.value(owner));
    return result;
}

bool PluginHotkeys::retry()
{
    if (m_suspended || m_wanted.empty()) return false;
    const auto old = m_errors;
    for (const auto& owner : m_wanted.keys()) replace(owner,m_wanted.value(owner));
    return old != m_errors;
}
}
