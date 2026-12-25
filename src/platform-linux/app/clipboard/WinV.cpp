#include "WinV.h"
#include "Desktop.h"
#include "ProfileSafety.h"
#include <KGlobalShortcutInfo>
#include <QDBusConnection>
#include <QDBusReply>
#include <QJsonDocument>
#include <QSaveFile>
#include <QDeadlineTimer>
#include <QScopedValueRollback>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::winv {
namespace {
constexpr int slot = 6;
const QKeySequence key(Qt::META | Qt::Key_V);
using Keys = QList<QKeySequence>;
QString journal() { return Settings::dataDir() + u"/meta-v.json"_s; }
QStringList own() { return {instanceId(), u"open6"_s, u"LinuxShun"_s, u"剪贴板历史"_s}; }
bool plasma(const QStringList& id)
{
    return id.size() == 4 && (id[0] == u"plasmashell" || id[0] == u"klipper") && id[1] == u"show-on-mouse-pos";
}
QDeadlineTimer* returning=nullptr;
QDBusMessage call(const QString& method, QVariantList args)
{
    auto msg = QDBusMessage::createMethodCall(u"org.kde.kglobalaccel"_s,u"/kglobalaccel"_s,u"org.kde.KGlobalAccel"_s,method);
    msg.setArguments(args);
    if (returning && returning->hasExpired()) return {};
    return QDBusConnection::sessionBus().call(msg,QDBus::Block,returning ? int(qBound<qint64>(1LL,returning->remainingTime(),500LL)) : 1000);
}
std::optional<Keys> read(const QStringList& id)
{
    QDBusReply<Keys> reply = call(u"shortcutKeys"_s,{id});
    if (!reply.isValid()) return {};
    return reply.value();
}
bool assign(const QStringList& id, const Keys& keys)
{
    const auto result = call(u"setForeignShortcutKeys"_s,{id,QVariant::fromValue(keys)});
    return result.type() == QDBusMessage::ReplyMessage && read(id) == keys;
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
    delete desktop.shortcuts.take(slot);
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
    KGlobalAccel::self();
    const auto assigned = read(own());
    if (!assigned) return false;
    if (*assigned==Keys{key}) {
        if (desktop && desktop->shortcuts.contains(slot)) {
            auto* action=desktop->shortcuts.take(slot);
            KGlobalAccel::self()->removeAllShortcuts(action);
            delete action;
        } else call(u"unregister"_s,{instanceId(),u"open6"_s});
        if (read(own())!=Keys{}) return false;
    } else {
        // KDE 设置中追加的键仍归用户。只释放本程序曾接管的槽。
        if (assigned->contains(key) && !assign(own(),released(*assigned))) return false;
        if (desktop) detach(*desktop);
    }
    if (!id.isEmpty() && read(id) != original) {
        if (read(id) != released(original) || !KGlobalAccel::isGlobalShortcutAvailable(key)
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
    KGlobalAccel::self();
    if (read(own()) != Keys{}) return false;
    const auto actions = KGlobalAccel::globalShortcutsByKey(key);
    if (actions.size() > 1) return false;
    for (const auto& action : KGlobalAccel::globalShortcutsByKey(key,KGlobalAccel::Shadowed))
        for (const auto& sequence : action.keys())
            if (sequence.count()>1 && sequence[0] == key[0]) return false;
    QStringList id;
    Keys original;
    if (!actions.isEmpty()) {
        const auto& info = actions.first();
        id = {info.componentUniqueName(),info.uniqueName(),info.componentFriendlyName(),info.friendlyName()};
        if (!plasma(id) || (!info.contextUniqueName().isEmpty() && info.contextUniqueName() != u"default")) return false;
        auto keys = read(id);
        if (!keys || !keys->contains(key)) return false;
        original = *keys;
    } else if (!KGlobalAccel::isGlobalShortcutAvailable(key)) return false;
    if (!save(id,original)) return false;
    if ((!id.isEmpty() && (read(id) != original || !assign(id,released(original))))
        || !desktop.bind(slot,u"Meta+V"_s,std::move(trigger)) || read(own()) != Keys{key}) {
        if (!giveBack(&desktop)) qWarning("Meta+V rollback pending");
        return false;
    }
    return true;
}
}
