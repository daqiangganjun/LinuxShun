#include "WinV.h"
#include "Desktop.h"
#include "ProfileSafety.h"
#include "desktop/Select.h"
#include "desktop/kde/KGlobalAccelBus.h"
#include <QJsonDocument>
#include <QSaveFile>
#include <QDeadlineTimer>
#include <QScopedValueRollback>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::winv {
namespace {
namespace accel = ws::desktop::accel;
constexpr int slot = 6;
const QKeySequence key(Qt::META | Qt::Key_V);
using Keys = accel::Keys;
QString journal() { return Settings::dataDir() + u"/meta-v.json"_s; }
QStringList own() { return {instanceId(), u"open6"_s, u"LinuxShun"_s, u"剪贴板历史"_s}; }
bool plasma(const QStringList& id)
{
    return id.size() == 4 && (id[0] == u"plasmashell" || id[0] == u"klipper") && id[1] == u"show-on-mouse-pos";
}
QDeadlineTimer* returning=nullptr;
int budget() { return returning ? int(qBound<qint64>(1LL,returning->remainingTime(),500LL)) : 1000; }
std::optional<Keys> read(const QStringList& id)
{
    if (returning && returning->hasExpired()) return {};
    return accel::keys(id,budget());
}
bool assign(const QStringList& id, const Keys& keys)
{
    if (returning && returning->hasExpired()) return false;
    return accel::setForeignKeys(id,keys,budget()) && read(id) == keys;
}
bool takeOver()
{
    auto& hotkeys = ws::desktop::get<ws::desktop::Hotkeys>();
    return hotkeys.features() & ws::desktop::Hotkeys::TakeOver;
}
Keys released(Keys original)
{
    for (auto& k : original) if (k == key) k = {};
    return original;
}
bool save(const QStringList& id, const Keys& original)
{
    QJsonArray list;
    for (const auto& k : original) list.append(k.toString(QKeySequence::PortableText));
    const auto bytes = QJsonDocument(QJsonObject{{u"component"_s,instanceId()},
        {u"id"_s,QJsonArray::fromStringList(id)},{u"keys"_s,list}}).toJson();
    QSaveFile file(journal());
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFile::ReadOwner|QFile::WriteOwner)
        || file.write(bytes) != bytes.size() || !file.commit()) return false;
    const int dir = ::open(QFile::encodeName(Settings::dataDir()),O_RDONLY|O_CLOEXEC|O_DIRECTORY);
    if (dir < 0) return false;
    const bool saved = ::fsync(dir) == 0;
    ::close(dir);
    return saved;
}
}

void detach(Desktop& desktop)
{
    if (auto* action=desktop.shortcuts.take(slot)) {
        accel::detach(instanceId(),u"open6"_s);
        delete action;
    }
    desktop.registered.remove(slot);
}

bool giveBack(Desktop* desktop)
{
    QDeadlineTimer deadline(1500);
    QScopedValueRollback limit(returning,&deadline);
    if (!profile::safeFile(journal())) return false;
    QFile file(journal());
    if (!file.exists()) return true;
    if (!file.open(QIODevice::ReadOnly) || file.size() > 65536) return false;
    const auto record = QJsonDocument::fromJson(file.readAll()).object();
    if (record.value(u"component"_s).toString() != instanceId()) return false;
    const auto id = record.value(u"id"_s).toVariant().toStringList();
    if (!id.isEmpty() && !plasma(id)) return false;
    Keys original;
    for (const auto& k : record.value(u"keys"_s).toArray())
        original.append(QKeySequence::fromString(k.toString(),QKeySequence::PortableText));
    if (!id.isEmpty() && !original.contains(key)) return false;
    const auto assigned = read(own());
    if (!assigned) return false;
    if (*assigned==Keys{key}) {
        if (desktop) delete desktop->shortcuts.take(slot);
        accel::unregister(instanceId(),u"open6"_s,budget());
        if (read(own())!=Keys{}) return false;
    } else {
        // KDE 设置中追加的键仍归用户。只释放本程序曾接管的槽。
        if (assigned->contains(key) && !assign(own(),released(*assigned))) return false;
        if (desktop) detach(*desktop);
    }
    if (!id.isEmpty() && read(id) != original) {
        if (read(id) != released(original) || !accel::available(key).value_or(false)
            || !assign(id,original)) return false;
    }
    return file.remove();
}

bool reconcile(Desktop& desktop, bool enabled, std::function<void()> trigger)
{
    // 退出时已归还，排队中的设置重载不能再接管。
    if (desktop.stopping) return true;
    if (enabled && desktop.shortcuts.contains(slot) && read(own()) == Keys{key}) return true;
    if (!giveBack(&desktop)) return false;
    if (!enabled) return true;
    if (!takeOver() || read(own()) != Keys{}) return false;
    const auto holders = accel::holders(key);
    if (!holders || holders->size() > 1) return false;
    QStringList id;
    Keys original;
    if (!holders->isEmpty()) {
        const auto& info = holders->first();
        id = {info.component,info.unique,info.componentName,info.name};
        if (!plasma(id) || (!info.context.isEmpty() && info.context != u"default")) return false;
        auto keys = read(id);
        if (!keys || !keys->contains(key)) return false;
        original = *keys;
    } else if (!accel::available(key).value_or(false)) return false;
    if (!save(id,original)) return false;
    if ((!id.isEmpty() && (read(id) != original || !assign(id,released(original))))
        || !desktop.bind(slot,u"Meta+V"_s,std::move(trigger)) || read(own()) != Keys{key}) {
        if (!giveBack(&desktop)) qWarning("Meta+V rollback pending");
        return false;
    }
    return true;
}
}
