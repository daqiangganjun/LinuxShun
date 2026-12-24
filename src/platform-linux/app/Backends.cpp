#include "ClipImport.h"
#include "CopyQFiles.h"
#include "FilePreview.h"
#include "SettingsEditor.h"
#include "SoundClip.h"
#include "IndexDesktop.h"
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
    for (const auto& volume : selectableVolumes()) {
        if (!volume.local) continue;
        const auto& root = volume.root;
        const bool external = volume.external;
        visible.insert(root);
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
