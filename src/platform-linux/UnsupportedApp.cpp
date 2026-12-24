#include "Unsupported.h"
#include "../app/BackupSecrets.h"
#include "../app/ClipFiles.h"
#include "../app/ClipThumbnailProvider.h"
#include "../app/CommandLine.h"
#include "../app/DisplayDiagnostics.h"
#include "../app/FilePreview.h"
#include "../app/HealthMonitor.h"
#include "../app/McpClients.h"
#include "../app/PluginUpdates.h"
#include "../app/SoundClip.h"
#include "../app/ThumbnailProvider.h"
#include "../app/Updater.h"
#include "../app/VideoView.h"

namespace ws {

auto backupsecrets::write(const Values &) -> QString
{
    unsupported("backupsecrets::write");
    return QStringLiteral("Unsupported on Linux");
}

auto backupsecrets::hasPassword() -> bool
{
    unsupported("backupsecrets::hasPassword");
    return false;
}

auto backupsecrets::password() -> std::optional<QString>
{
    unsupported("backupsecrets::password");
    return {};
}

auto backupsecrets::setPassword(const QString &) -> QString
{
    unsupported("backupsecrets::setPassword");
    return QStringLiteral("Unsupported on Linux");
}

auto backupsecrets::sealedNow() -> QByteArray
{
    unsupported("backupsecrets::sealedNow");
    return {};
}

auto backupsecrets::open(const QByteArray &, const QString &) -> std::optional<Values>
{
    unsupported("backupsecrets::open");
    return {};
}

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

auto clipfiles::images(const ClipStore &, const std::vector<const Clip *> &, const QString &, const QString &) -> Export
{
    unsupported("clipfiles::images");
    return {.error = Error::WriteFailed};
}

auto clipfiles::plan(const ClipStore &, const std::vector<const Clip *> &, bool, bool, const QString &) -> Plan
{
    unsupported("clipfiles::plan");
    return {};
}

auto clipfiles::save(const Plan &, const QString &) -> Saved
{
    unsupported("clipfiles::save");
    return {.failed = 1};
}

auto clipfiles::planSend(const ClipStore &, const std::vector<const Clip *> &, bool, const QString &) -> SendPlan
{
    unsupported("clipfiles::planSend");
    return {};
}

auto clipfiles::prepareSend(const Plan &, const QString &) -> Export
{
    unsupported("clipfiles::prepareSend");
    return {.error = Error::WriteFailed};
}

auto ClipThumbnailProvider::url(const QString &, qint64) -> QString
{
    unsupported("ClipThumbnailProvider::url");
    return {};
}

void FilePreview::setDark(bool)
{
    unsupported("FilePreview::setDark");
}

auto FilePreview::showsElsewhere() const -> bool
{
    unsupported("FilePreview::showsElsewhere");
    return false;
}

void FilePreview::forgetClosedExternal()
{
    unsupported("FilePreview::forgetClosedExternal");
}

auto FilePreview::isShowing(const QString &) const -> bool
{
    unsupported("FilePreview::isShowing");
    return false;
}

void FilePreview::show(const Item &)
{
    unsupported("FilePreview::show");
}

void FilePreview::follow(const std::optional<Item> &)
{
    unsupported("FilePreview::follow");
}

void FilePreview::postponeHandler()
{
    unsupported("FilePreview::postponeHandler");
}

void FilePreview::close()
{
    unsupported("FilePreview::close");
}

void FilePreview::closeByUser()
{
    unsupported("FilePreview::closeByUser");
}

auto FilePreview::iconUrl() const -> QString
{
    unsupported("FilePreview::iconUrl");
    return {};
}

void FilePreview::setSelection(int, int, int, int)
{
    unsupported("FilePreview::setSelection");
}

auto FilePreview::selectedText() const -> QString
{
    unsupported("FilePreview::selectedText");
    return {};
}

auto FilePreview::allText() const -> QString
{
    unsupported("FilePreview::allText");
    return {};
}

void FilePreview::copySelection() const
{
    unsupported("FilePreview::copySelection");
}

auto FilePreview::copyAllText() const -> bool
{
    unsupported("FilePreview::copyAllText");
    return false;
}

auto FilePreview::selectAll() -> bool
{
    unsupported("FilePreview::selectAll");
    return false;
}

auto FilePreview::scroll(ScrollAction) -> bool
{
    unsupported("FilePreview::scroll");
    return false;
}

auto FilePreview::zoom(ZoomAction) -> bool
{
    unsupported("FilePreview::zoom");
    return false;
}

auto FilePreview::allSelected() const -> bool
{
    unsupported("FilePreview::allSelected");
    return false;
}

auto FilePreview::markdownBlockKind(int) const -> int
{
    unsupported("FilePreview::markdownBlockKind");
    return {};
}

auto FilePreview::markdownBlockText(int) const -> QString
{
    unsupported("FilePreview::markdownBlockText");
    return {};
}

auto FilePreview::markdownBlockImageUrl(int) const -> QUrl
{
    unsupported("FilePreview::markdownBlockImageUrl");
    return {};
}

auto FilePreview::markdownBlockImageSize(int) const -> QSize
{
    unsupported("FilePreview::markdownBlockImageSize");
    return {};
}

auto FilePreview::markdownBlockTopGap(int) const -> qreal
{
    unsupported("FilePreview::markdownBlockTopGap");
    return {};
}

auto FilePreview::markdownBlockBottomGap(int) const -> qreal
{
    unsupported("FilePreview::markdownBlockBottomGap");
    return {};
}

void FilePreview::toggleMarkdownSource()
{
    unsupported("FilePreview::toggleMarkdownSource");
}

void FilePreview::setPickedText(const QString &)
{
    unsupported("FilePreview::setPickedText");
}

void FilePreview::setMarkdownSelection(int, int, int, int, const QString &, const QString &)
{
    unsupported("FilePreview::setMarkdownSelection");
}

auto FilePreview::styleMarkdownBlock(QQuickTextDocument *, qreal, const QColor &, const QColor &, const QColor &, const QColor &, qreal) const -> bool
{
    unsupported("FilePreview::styleMarkdownBlock");
    return false;
}

void FilePreview::resizeMarkdownBlockImages(QQuickTextDocument *, qreal) const
{
    unsupported("FilePreview::resizeMarkdownBlockImages");
}

void FilePreview::styleMarkdown(QQuickTextDocument *, qreal, const QColor &, const QColor &, const QColor &, const QColor &, qreal) const
{
    unsupported("FilePreview::styleMarkdown");
}

void FilePreview::openLink(const QString &) const
{
    unsupported("FilePreview::openLink");
}

void FilePreview::setEnlarged(bool)
{
    unsupported("FilePreview::setEnlarged");
}

void FilePreview::openFile()
{
    unsupported("FilePreview::openFile");
}

void FilePreview::exportDiagnostics()
{
    unsupported("FilePreview::exportDiagnostics");
}

void FilePreview::showFormatted()
{
    unsupported("FilePreview::showFormatted");
}

void FilePreview::setHandlerArea(QQuickItem *)
{
    unsupported("FilePreview::setHandlerArea");
}

void FilePreview::placeHandler()
{
    unsupported("FilePreview::placeHandler");
}

void diagnostics::watchHighlightFont(const QFont &)
{
    unsupported("diagnostics::watchHighlightFont");
}

void HealthMonitor::setWatching(bool)
{
    unsupported("HealthMonitor::setWatching");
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

void mcpclients::connect(const QString &, QObject *, std::function<void (Result)>)
{
    unsupported("mcpclients::connect");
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

void mcpclients::installSkill(const QString &, QObject *, std::function<void (Result)>)
{
    unsupported("mcpclients::installSkill");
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

auto ThumbnailProvider::url(const QString &, std::uint32_t) -> QString
{
    unsupported("ThumbnailProvider::url");
    return {};
}

auto Updater::skipped() const -> bool
{
    unsupported("Updater::skipped");
    return false;
}

auto Updater::urgent() const -> bool
{
    unsupported("Updater::urgent");
    return false;
}

auto Updater::badge() const -> bool
{
    unsupported("Updater::badge");
    return false;
}

auto Updater::summary() const -> QString
{
    unsupported("Updater::summary");
    return {};
}

auto Updater::highlights() const -> QVariantList
{
    unsupported("Updater::highlights");
    return {};
}

auto Updater::scoopRuns() const -> bool
{
    unsupported("Updater::scoopRuns");
    return false;
}

auto Updater::installStage() const -> QString
{
    unsupported("Updater::installStage");
    return {};
}

auto Updater::installProgress() const -> double
{
    unsupported("Updater::installProgress");
    return {};
}

void Updater::check(bool)
{
    unsupported("Updater::check");
}

void Updater::openDownloadPage()
{
    unsupported("Updater::openDownloadPage");
}

void Updater::openDownloads()
{
    unsupported("Updater::openDownloads");
}

void Updater::skip()
{
    unsupported("Updater::skip");
}

void Updater::noteShown()
{
    unsupported("Updater::noteShown");
}

void Updater::install()
{
    unsupported("Updater::install");
}

void Updater::cancelInstall()
{
    unsupported("Updater::cancelInstall");
}

void Updater::skipPluginsWait()
{
    unsupported("Updater::skipPluginsWait");
}

void Updater::copyScoopCommand()
{
    unsupported("Updater::copyScoopCommand");
}

void Updater::fetchUserCounts()
{
    unsupported("Updater::fetchUserCounts");
}

void VideoView::setSource(const QString &)
{
    unsupported("VideoView::setSource");
}

auto VideoView::volume() const -> double
{
    unsupported("VideoView::volume");
    return {};
}

void VideoView::setVolume(double)
{
    unsupported("VideoView::setVolume");
}

auto VideoView::muted() const -> bool
{
    unsupported("VideoView::muted");
    return false;
}

void VideoView::setMuted(bool)
{
    unsupported("VideoView::setMuted");
}

auto VideoView::videoRect() const -> QRectF
{
    unsupported("VideoView::videoRect");
    return {};
}

void VideoView::togglePlay()
{
    unsupported("VideoView::togglePlay");
}

void VideoView::seek(double)
{
    unsupported("VideoView::seek");
}

auto VideoView::updatePaintNode(QSGNode *, UpdatePaintNodeData *) -> QSGNode *
{
    unsupported("VideoView::updatePaintNode");
    return {};
}

} // namespace ws
