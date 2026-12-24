#include "Unsupported.h"
#include "BackupSecrets.h"
#include "ClipFiles.h"
#include "ClipThumbnailProvider.h"
#include "CommandLine.h"
#include "DisplayDiagnostics.h"
#include "FilePreview.h"
#include "HealthMonitor.h"
#include "McpClients.h"
#include "SoundClip.h"
#include "ThumbnailProvider.h"
#include "Updater.h"
#include "VideoView.h"

namespace ws {

void diagnostics::watchHighlightFont(const QFont &)
{
    unsupported("diagnostics::watchHighlightFont");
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
