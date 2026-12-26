#include "Select.h"
#include "i18n/NativeWords.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QStandardPaths>

#include <QCoreApplication>
#include <QMap>
#include <QThread>

using namespace Qt::StringLiterals;
namespace ws::desktop::detail {
QByteArray forced(const char* id)
{
    if (qgetenv("LINUXSHUN_DESKTOP") == "none") return "none";
    for (const auto& entry : qgetenv("LINUXSHUN_BACKEND").split(',')) {
        const auto colon = entry.indexOf(':');
        if (colon > 0 && entry.left(colon).trimmed() == id) return entry.mid(colon + 1).trimmed();
    }
    return {};
}
Support disabled() { return {State::Unsupported, "disabled", u"这项能力已被环境变量停用。"_s}; }
Support unknownBackend(const QByteArray& name)
{
    qWarning("Unknown desktop backend: %s", name.constData());
    return {State::Unsupported, "unknown-backend", u"指定的桌面后端不存在。"_s};
}
Support notMigrated()
{
    return {State::Unsupported, "not-migrated", u"尚未接到接口上，当前仍由原有的 KDE 代码直接实现。"_s};
}
std::recursive_mutex& mutex()
{
    static std::recursive_mutex lock;
    return lock;
}
QMap<QByteArray, QByteArray>& chosen()
{
    static auto* held = new QMap<QByteArray, QByteArray>;
    return *held;
}
void chose(const char* id, const char* name)
{
    if (qstrcmp(name, "none")) chosen().insert(id, name);
}
void adopt(QObject* backend)
{
    auto* app = QCoreApplication::instance();
    if (app && backend->thread() != app->thread()) backend->moveToThread(app->thread());
}
}

namespace {
bool kdeWords(const char* capability)
{
    if (qgetenv("LINUXSHUN_DESKTOP") == "none") return false;
    if (qstrcmp(capability, "files") == 0) return !QStandardPaths::findExecutable(QStringLiteral("dolphin")).isEmpty();
    static const bool kwin = [] {
        const auto bus = QDBusConnection::sessionBus();
        // 没有会话总线时无从判断，保持原来的说法。
        return !bus.isConnected() || bus.interface()->isServiceRegistered(QStringLiteral("org.kde.KWin"));
    }();
    return kwin;
}
[[maybe_unused]] const bool installed = (ws::linuxtexts::nativeWords = &kdeWords, true);
}

namespace ws::desktop {
QByteArray selection()
{
    const std::lock_guard lock(detail::mutex());
    QByteArrayList list;
    for (auto it = detail::chosen().cbegin(); it != detail::chosen().cend(); ++it) list << it.key() + ':' + it.value();
    return list.join(',');
}
}
