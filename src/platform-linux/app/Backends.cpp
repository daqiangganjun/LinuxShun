#include "ClipImport.h"
#include "CopyQFiles.h"
#include "FilePreview.h"
#include "SettingsEditor.h"
#include "SoundClip.h"
#include <QStorageInfo>
#include "Updater.h"
#include "Version.h"
#include "VideoView.h"
#include "platform/ComWorker.h"
#include "platform/IniStore.h"
#include "platform/ShortcutCapture.h"
#include "Unsupported.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QQuickWindow>
#include <map>

using namespace Qt::StringLiterals;
namespace ws {


QVariantList SettingsEditor::drives() const
{
    QVariantList list;
    QSet<QString> visible;
    for (const auto& volume : QStorageInfo::mountedVolumes()) {
        const auto root = volume.rootPath();
        if (!volume.isReady() || visible.contains(root) || (!volume.isRoot() && !volume.device().startsWith("/dev/")
            && !root.startsWith(u"/media/") && !root.startsWith(u"/run/media/") && !root.startsWith(u"/mnt/"))) continue;
        visible.insert(root);
        const auto device = QFileInfo(QString::fromLocal8Bit(volume.device())).canonicalFilePath();
        const auto sys = QFileInfo(u"/sys/class/block/"_s + QFileInfo(device).fileName()).canonicalFilePath();
        QFile removable(sys + u"/removable"_s);
        if (!sys.isEmpty() && !removable.exists()) removable.setFileName(sys + u"/../removable"_s);
        const bool external = !volume.isRoot() && (root.startsWith(u"/media/") || root.startsWith(u"/run/media/")
            || sys.contains(u"/usb") || (!sys.isEmpty() && removable.open(QIODevice::ReadOnly) && removable.read(1) == "1"));
        const bool enabled = !external || m_settings.includeRemovableDrives;
        list.append(QVariantMap{{u"root"_s, root}, {u"selected"_s, allDrives() ? enabled : m_settings.selectedDrives->contains(root)},
            {u"enabled"_s, enabled}, {u"status"_s, enabled ? QString() : tr("请先开启包括 U 盘和移动硬盘")}});
    }
    if (m_settings.selectedDrives) {
        for (const auto& root : *m_settings.selectedDrives) if (!visible.contains(root))
            list.append(QVariantMap{{u"root"_s, root}, {u"selected"_s, true}, {u"enabled"_s, true},
                {u"status"_s, tr("未连接，选择会保留")}});
    }
    return list;
}


QString copyq::dataFolder()
{
    unsupported("copyq::dataFolder");
    return {};
}
namespace copyq {
namespace {
#include "copyqTabs.inc"
}
#include "copyqFile.inc"
}
namespace clipimport {
#include "importSource.inc"
Report importFile(const QString&, const Options&, const Hooks&)
{
    unsupported("clipimport::importFile");
    return {.failed = 1, .error = Error::Unreadable};
}
}

ComWorker::ComWorker(Apartment mode, std::function<void()> last) : m_apartment(mode), m_last(std::move(last))
{
    unsupported("ComWorker::ComWorker");
}
ComWorker::~ComWorker() = default;
ShortcutCapture::~ShortcutCapture() = default;

SoundClip::SoundClip(QObject* parent) : QObject(parent), m_failed(true) { unsupported("SoundClip::SoundClip"); }
SoundClip::~SoundClip() = default;
VideoView::VideoView(QQuickItem* parent) : QQuickItem(parent), m_status(Failed) { unsupported("VideoView::VideoView"); }
VideoView::~VideoView() = default;
void VideoView::itemChange(ItemChange change, const ItemChangeData& data) { QQuickItem::itemChange(change, data); }
void VideoView::geometryChange(const QRectF& now, const QRectF& before) { QQuickItem::geometryChange(now, before); }

FilePreview::FilePreview(QObject* parent) : FilePreview(u"preview"_s, false, parent) {}
FilePreview::FilePreview(QString scheme, bool embedded, QObject* parent)
    : QObject(parent), m_imageScheme(std::move(scheme)), m_embedded(embedded)
{
    unsupported("FilePreview::FilePreview");
}
FilePreview::~FilePreview() = default;
} // namespace ws
