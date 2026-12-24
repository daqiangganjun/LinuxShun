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
