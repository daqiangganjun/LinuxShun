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
#include "platform/NumberKeys.h"
#include "platform/ShortcutCapture.h"
#include "platform/TextRecognizer.h"
#include "Unsupported.h"

#include <QDir>
#include <QFile>
#include <QQuickWindow>
#include <QThreadPool>
#include <map>

using namespace Qt::StringLiterals;
namespace ws {

bool SettingsEditor::searchBoxSupported() const { return false; }

QVariantList SettingsEditor::drives() const
{
    QVariantList list;
    for (const auto& volume : QStorageInfo::mountedVolumes()) {
        if (!volume.isReady() || (!volume.isRoot() && !volume.rootPath().startsWith(u"/media/")))
            continue;
        const auto root = volume.rootPath();
        list.append(QVariantMap{{u"root"_s, root}, {u"selected"_s, allDrives() || m_settings.selectedDrives->contains(root)},
            {u"enabled"_s, true}, {u"status"_s, QString()}});
    }
    return list;
}

namespace ini {
void write(const QString& file, std::function<void(QSettings&)> change, std::function<void(QSettings::Status)> done)
{
    QSettings settings(file, QSettings::IniFormat);
    change(settings);
    settings.sync();
    if (settings.status() != QSettings::NoError)
        qWarning("INI write failed (%d)", int(settings.status()));
    if (done)
        done(settings.status());
}

// 本预览进程同步写入，返回时已没有排队的写请求。
bool flush(const QString& file, std::chrono::milliseconds)
{
    QSettings settings(file, QSettings::IniFormat);
    settings.sync();
    return settings.status() == QSettings::NoError;
}

Store::Store(QString file) : m_file(std::move(file)) {}
Store& Store::of(const QString& file)
{
    static QMutex mutex;
    static std::map<QString, std::unique_ptr<Store>> stores;
    QMutexLocker lock(&mutex);
    auto& store = stores[QDir::cleanPath(file)];
    if (!store)
        store.reset(new Store(file));
    return *store;
}
void Store::setValue(const QString& key, const QVariant& value)
{
    write(m_file, [&](QSettings& settings) { settings.setValue(key, value); });
}
QVariant Store::value(const QString& key, const QVariant& fallback) const
{
    return QSettings(m_file, QSettings::IniFormat).value(key, fallback);
}
} // namespace ini

QString copyq::dataFolder()
{
    unsupported("copyq::dataFolder");
    return {};
}
clipimport::Source clipimport::sourceOf(const QString& path)
{
    if (QFileInfo(path).suffix().compare(u"csv", Qt::CaseInsensitive) == 0)
        return Source::Csv;
    QFile file(path);
    if (file.open(QIODevice::ReadOnly) && file.read(15) == "SQLite format 3")
        return Source::Ditto;
    return Source::Text;
}

ComWorker::ComWorker(Apartment mode, std::function<void()> last) : m_apartment(mode), m_last(std::move(last))
{
    unsupported("ComWorker::ComWorker");
}
ComWorker::~ComWorker() = default;
void ComWorker::post(std::function<void()>) { unsupported("ComWorker::post"); }
ShortcutCapture::~ShortcutCapture() = default;
std::vector<int> numberkeys::heldAsHotkeys(Modifier)
{
    unsupported("numberkeys::heldAsHotkeys");
    return {};
}

TextRecognizer::TextRecognizer(QObject* parent) : QObject(parent), m_paddle(false)
{
    unsupported("TextRecognizer::TextRecognizer");
}
TextRecognizer::~TextRecognizer() = default;
void TextRecognizer::setGuardFile(const QString& file) { m_guardFile = file; }
QString TextRecognizer::engine() const { unsupported("TextRecognizer::engine"); return {}; }
void TextRecognizer::read(qint64 id, const QString&, bool)
{
    unsupported("TextRecognizer::read");
    emit done(id, {}, false);
}
bool TextRecognizer::refreshEngine() { unsupported("TextRecognizer::refreshEngine"); return false; }

Updater::Updater(QObject* parent) : QObject(parent) { unsupported("Updater::Updater"); }
Updater::~Updater() = default;
QString Updater::currentVersion() const { return QStringLiteral(WINSHUN_VERSION); }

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
