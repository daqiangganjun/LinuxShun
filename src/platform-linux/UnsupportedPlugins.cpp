#include "Unsupported.h"
#include "../plugin/Details.h"
#include "../plugin/Host.h"
#include "../plugin/Install.h"
#include "../plugin/Programs.h"
#include "../plugin/Secrets.h"
#include "../plugin/ZeroCode.h"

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

auto plugin::install::unconfirmed(const Manifest &, const QStringList &) -> QStringList
{
    unsupported("plugin::install::unconfirmed");
    return {};
}

auto plugin::Host::request(const QString &, const QString &, const QJsonObject &, Reply, bool) -> bool
{
    unsupported("plugin::Host::request");
    return false;
}

auto plugin::Host::requestSettings(const QString &, SettingsReply) -> bool
{
    unsupported("plugin::Host::requestSettings");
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

void plugin::Host::action(std::uint64_t, const QString &, const QString &, const QString &, const QJsonObject &, const QString &, const QStringList &)
{
    unsupported("plugin::Host::action");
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
    return {};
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
