#include "Select.h"

#include <QCoreApplication>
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
void adopt(QObject* backend)
{
    auto* app = QCoreApplication::instance();
    if (app && backend->thread() != app->thread()) backend->moveToThread(app->thread());
}
}
