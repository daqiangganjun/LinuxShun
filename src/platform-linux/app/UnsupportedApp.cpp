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

void diagnostics::watchHighlightFont(const QFont &)
{
    unsupported("diagnostics::watchHighlightFont");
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
