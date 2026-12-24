#include "Unsupported.h"
#include "BackupSecrets.h"
#include "ClipFiles.h"
#include "ClipThumbnailProvider.h"
#include "CommandLine.h"
#include "DisplayDiagnostics.h"
#include "FilePreview.h"
#include "HealthMonitor.h"
#include "McpClients.h"
#include "PluginUpdates.h"
#include "SoundClip.h"
#include "ThumbnailProvider.h"
#include "Updater.h"
#include "VideoView.h"

namespace ws {

auto cli::binFolder() -> QString
{
    unsupported("cli::binFolder");
    return {};
}

auto cli::wsExe(const QString &) -> QString
{
    unsupported("cli::wsExe");
    return {};
}

auto cli::probe(const Locations &) -> Status
{
    unsupported("cli::probe");
    return {};
}

auto cli::toVariant(const Status &) -> QVariantMap
{
    unsupported("cli::toVariant");
    return {};
}

auto cli::addToUserPath(const QString &, const Locations &) -> DWORD
{
    unsupported("cli::addToUserPath");
    return ERROR_NOT_SUPPORTED;
}

auto cli::removeFromUserPath(const QString &, const Locations &) -> DWORD
{
    unsupported("cli::removeFromUserPath");
    return ERROR_NOT_SUPPORTED;
}

void diagnostics::watchHighlightFont(const QFont &)
{
    unsupported("diagnostics::watchHighlightFont");
}

auto mcpclients::relayPath() -> QString
{
    unsupported("mcpclients::relayPath");
    return {};
}

auto mcpclients::detect() -> std::vector<Client>
{
    unsupported("mcpclients::detect");
    return {};
}

auto mcpclients::toVariant(const std::vector<Client> &) -> QVariantList
{
    unsupported("mcpclients::toVariant");
    return {};
}


auto mcpclients::snippet(const QString &) -> QString
{
    unsupported("mcpclients::snippet");
    return {};
}

auto mcpclients::skillPath() -> QString
{
    unsupported("mcpclients::skillPath");
    return {};
}


void PluginUpdates::setList(const QByteArray &)
{
    unsupported("PluginUpdates::setList");
}

auto PluginUpdates::count() const -> int
{
    unsupported("PluginUpdates::count");
    return {};
}

auto PluginUpdates::stagedVersion(const QString &) const -> QString
{
    unsupported("PluginUpdates::stagedVersion");
    return {};
}

auto PluginUpdates::claim(const QString &) -> bool
{
    unsupported("PluginUpdates::claim");
    return false;
}

void PluginUpdates::release(const QString &)
{
    unsupported("PluginUpdates::release");
}

void PluginUpdates::forget(const QString &)
{
    unsupported("PluginUpdates::forget");
}

void PluginUpdates::dismiss(const QString &, const QString &)
{
    unsupported("PluginUpdates::dismiss");
}

auto PluginUpdates::applyNow(const QString &) -> QString
{
    unsupported("PluginUpdates::applyNow");
    return QStringLiteral("Unsupported on Linux");
}

void SoundClip::setSource(const QString &)
{
    unsupported("SoundClip::setSource");
}

void SoundClip::prepare()
{
    unsupported("SoundClip::prepare");
}

void SoundClip::play()
{
    unsupported("SoundClip::play");
}

void SoundClip::stop()
{
    unsupported("SoundClip::stop");
}

auto SoundClip::level() const -> double
{
    unsupported("SoundClip::level");
    return {};
}

} // namespace ws
