#include "Unsupported.h"
#include "Details.h"
#include "Host.h"
#include "Install.h"
#include "Programs.h"
#include "Secrets.h"
#include "ZeroCode.h"

namespace ws {

auto plugin::install::inspect(const QString &, const QString &) -> std::optional<Candidate>
{
    unsupported("plugin::install::inspect");
    return {};
}

auto plugin::install::obstacle(const QString &, const QString &) -> Obstacle
{
    unsupported("plugin::install::obstacle");
    return Obstacle::Foreign;
}

auto plugin::install::asideName(const QString &, const QString &) -> QString
{
    unsupported("plugin::install::asideName");
    return {};
}

auto plugin::install::place(const Candidate &, const QString &, QString *, const QString &) -> QString
{
    unsupported("plugin::install::place");
    return QStringLiteral("Unsupported on Linux");
}

void plugin::install::discard(Candidate &)
{
    unsupported("plugin::install::discard");
}

auto plugin::install::remove(const QString &, const QString &, const QString &, bool) -> QString
{
    unsupported("plugin::install::remove");
    return QStringLiteral("Unsupported on Linux");
}

namespace plugin::install::upstream {
#include "unconfirmed.inc"
}

QStringList plugin::install::unconfirmed(const Manifest& candidate, const QStringList& approved)
{
    std::uint32_t known = 0;
    for (const auto& name : candidate.permissions.names()) {
        if (const auto permission = permissionFromName(name))
            known |= static_cast<std::uint32_t>(*permission);
    }
    if (known != candidate.permissions.flags) {
        unsupported("plugin::install::unconfirmed");
        return {QStringLiteral("未知权限，需确认")};
    }
    return upstream::unconfirmed(candidate, approved);
}

namespace pipe { class LineChannel {}; }
struct plugin::Host::Plugin {};
struct plugin::Host::CommandCall {};
plugin::Runner::~Runner() = default;
plugin::Host::Host(Options options, QObject* parent)
    : QObject(parent), m_options(std::move(options)), m_catalog(m_options.userPluginDir, m_options.bundledPluginDir)
{
    unsupported("plugin::Host::Host");
}
plugin::Host::~Host() = default;

auto plugin::Host::request(const QString &, const QString &, const QJsonObject &, Reply reply, bool) -> bool
{
    unsupported("plugin::Host::request");
    if (reply) reply(false, QJsonValue(QJsonValue::Undefined));
    return false;
}

auto plugin::Host::requestSettings(const QString &, SettingsReply reply) -> bool
{
    unsupported("plugin::Host::requestSettings");
    if (reply) reply(false, QStringLiteral("not implemented on Linux: plugin::Host::requestSettings"));
    return false;
}

auto plugin::Host::dataDir(const QString &) const -> QString
{
    unsupported("plugin::Host::dataDir");
    return {};
}

void plugin::Host::setPluginSettings(const QString &, const QJsonObject &)
{
    unsupported("plugin::Host::setPluginSettings");
}

auto plugin::Host::pluginSettings(const QString &) const -> QJsonObject
{
    unsupported("plugin::Host::pluginSettings");
    return {};
}

auto plugin::Host::query(const QString &, Scope, std::uint64_t, const QJsonObject &) -> bool
{
    unsupported("plugin::Host::query");
    return false;
}

void plugin::Host::cancelAll()
{
    unsupported("plugin::Host::cancelAll");
}

void plugin::Host::action(std::uint64_t requestId, const QString &id, const QString &, const QString &, const QJsonObject &, const QString &, const QStringList &)
{
    unsupported("plugin::Host::action");
    emit actionDone(requestId, id, {}, false, QStringLiteral("not implemented on Linux: plugin::Host::action"));
}

void plugin::Host::stop(const QString &)
{
    unsupported("plugin::Host::stop");
}

void plugin::Host::reload(const QString &)
{
    unsupported("plugin::Host::reload");
}

auto plugin::Host::state(const QString &) const -> State
{
    unsupported("plugin::Host::state");
    return {.status = State::Status::Unusable, .error = QStringLiteral("not implemented on Linux: plugin::Host")};
}

void plugin::Host::statusAction(const QString &, const QString &)
{
    unsupported("plugin::Host::statusAction");
}

auto plugin::rowFile(const PluginRow &) -> QString
{
    unsupported("plugin::rowFile");
    return {};
}

auto plugin::parseDetails(const QJsonValue &, const QString &) -> DetailsAnswer
{
    unsupported("plugin::parseDetails");
    return {};
}

auto plugin::programs::find(Program, QString *) -> QString
{
    unsupported("plugin::programs::find");
    return {};
}

auto plugin::secrets::removeAll(const QString &) -> int
{
    unsupported("plugin::secrets::removeAll");
    return {};
}

auto plugin::secrets::store(const QString &, const Manifest &, const QString &, const QString &, QList<std::pair<QString, QString>> &) -> bool
{
    unsupported("plugin::secrets::store");
    return false;
}

auto plugin::secrets::settingsOf(const QString &, const Manifest &, const QList<std::pair<QString, QString>> &) -> QJsonObject
{
    unsupported("plugin::secrets::settingsOf");
    return {};
}

auto plugin::runZeroCode(const Command &, const QString &, const QString &) -> Items
{
    unsupported("plugin::runZeroCode");
    return {};
}

auto plugin::zeroCodePathArgument(const Run &, const QString &) -> QString
{
    unsupported("plugin::zeroCodePathArgument");
    return {};
}

} // namespace ws
