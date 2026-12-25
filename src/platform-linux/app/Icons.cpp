#include "DesktopSearch.h"
#include "FileFacts.h"
#include "FontFile.h"
#include "../BundledFont.h"
#include "FileIconProvider.h"
#include "UiFont.h"
#include "Phosphor.h"
#include "Items.h"
#include "SiteIconImage.h"
#include "SystemTheme.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QImageReader>
#include <QMutex>
#include <QPainter>
#include "Unsupported.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QMimeDatabase>
#include <QTimer>

using namespace Qt::StringLiterals;
namespace ws {

namespace {
QString s_bundledFamily; // 空的字体设置就是它
}
QJsonObject uifont::initialize(bool freeType)
{
    const auto path = bundledFont();
    s_bundledFamily = QFontDatabase::applicationFontFamilies(addInterfaceFont(path, freeType)).value(0);
    if (!s_bundledFamily.isEmpty())
        apply({});
    return {{u"family"_s, s_bundledFamily}};
}

QStringList uifont::families() { return QFontDatabase::families(); }
QString uifont::listedFamily(const QString& family)
{
    for (auto name : families())
        if (name.compare(family, Qt::CaseInsensitive) == 0)
            return name;
    return {};
}
bool uifont::available(const QString& family) { return family.isEmpty() || !listedFamily(family).isEmpty(); }
QString uifont::resolvedFamily(const QString& family)
{
    if (const auto listed = listedFamily(family); !listed.isEmpty())
        return listed;
    return s_bundledFamily.isEmpty() ? QGuiApplication::font().family() : s_bundledFamily;
}
void uifont::apply(const QString& family)
{
    QFont font = QGuiApplication::font();
    font.setHintingPreference(QFont::PreferVerticalHinting);
    font.setFamily(resolvedFamily(family));
    QGuiApplication::setFont(font);
}

namespace {
bool onNetworkDrive(const QString& path)
{
    return !path.startsWith(u'/') || path.startsWith(u"/run/user/") || path.startsWith(u"/mnt/");
}

QString createdOf(const QString& path)
{
    const auto date = QFileInfo(path).birthTime();
    return date.isValid() ? date.toString(u"yyyy-MM-dd HH:mm"_s) : QString();
}
}

#include "fileFacts.inc"

namespace {
class IconResponse final : public QQuickImageResponse {
public:
    IconResponse(const QString& id, QSize size)
    {
        // KDE 主题创建应用级对象，必须在 GUI 线程获取图标。
        QTimer::singleShot(0, this, [this, id, size] {
            moveToThread(qApp->thread());
            QTimer::singleShot(0, this, [this, id, size] {
                m_icon = FileIconProvider().image(id, size);
                emit finished();
            });
        });
    }
    QQuickTextureFactory* textureFactory() const override { return QQuickTextureFactory::textureFactoryForImage(m_icon); }
private:
    QImage m_icon;
};

QString iconName(const QString& path)
{
    return QMimeDatabase().mimeTypeForFile(path, QMimeDatabase::MatchExtension).iconName();
}
}

namespace {
#include "iconCodes.inc"
#include "pluginGlyphs.inc"

// 第三方插件给的图片只按文档写明的三种格式读，不交给系统装的其他解码器。
QImage plainPicture(QIODevice* device)
{
    const auto head = device->peek(8);
    const char* format = head.startsWith("\x89PNG") ? "png" : head.startsWith("\xff\xd8\xff") ? "jpeg"
        : head.startsWith(QByteArray("\0\0\1\0", 4)) ? "ico" : nullptr;
    if (!format) return {};
    QImageReader reader(device, format);
    const auto size = reader.size();
    return size.width() > 4096 || size.height() > 4096 ? QImage() : reader.read();
}

QImage pluginPicture(const QStringList& parts, int px)
{
    const bool dark = parts.last() == u"dark";
    if (parts[0] == u"glyph") return glyphIcon(decode(parts.value(1)), px, dark);
    if (parts[0] == u"ph") return phosphorImage(decode(parts.value(1)), px, dark);
    if (parts[0] == u"color") return colorIcon(decode(parts.value(1)), px, dark);
    QImage image;
    bool variant = false;
    if (parts[0] == u"pdata") {
        QMutexLocker lock(&g_pluginMutex);
        QBuffer bytes(&g_pluginData[parts.value(1)]);
        if (bytes.open(QIODevice::ReadOnly)) image = plainPicture(&bytes);
    } else {
        QMutexLocker lock(&g_pluginMutex);
        const auto folder = g_pluginFolders.value(decode(parts.value(1)));
        lock.unlock();
        const auto name = QDir::fromNativeSeparators(decode(parts.value(2)));
        if (folder.isEmpty() || !plugin::insideFolder(name)) return {};
        QFileInfo file(folder + u'/' + name);
        const QFileInfo night(file.path() + u'/' + file.completeBaseName() + u".dark."_s + file.suffix());
        variant = dark && night.isFile();
        QFile bytes(variant ? night.filePath() : file.filePath());
        if (bytes.size() <= 4 << 20 && bytes.open(QIODevice::ReadOnly)) image = plainPicture(&bytes);
    }
    if (image.isNull()) return {};
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    return !variant && siteicon::fadesInto(image, dark) ? siteicon::drawn(image, px, dark)
        : image.scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}
}

#include "pluginIcons.inc"

FileIconProvider::FileIconProvider() = default;
QString FileIconProvider::iconUrl(const QString& path, bool dir)
{
    if (path.startsWith(u"desktop-icon:")) return u"image://fileicon/"_s + path.mid(13);
    return u"image://fileicon/"_s + (dir ? u"folder"_s : iconName(path));
}
QImage FileIconProvider::image(const QString& name, const QSize& size)
{
    const int px = qBound(16, qMax(size.width(), size.height()), 256);
    if (name.startsWith(u"ext/")) return image(iconName(u"x."_s + decode(QStringView(name).mid(4))), size);
    for (const auto kind : {u"glyph/"_s, u"ph/"_s, u"color/"_s, u"pdata/"_s, u"plugin/"_s}) {
        if (!name.startsWith(kind)) continue;
        const auto picture = pluginPicture(name.split(u'/'), px);
        return picture.isNull() ? glyphIcon(u"U+EA86"_s, px, name.endsWith(u"/dark")) : picture;
    }
    if (name.startsWith(u'/')) return QIcon(name).pixmap(px).toImage();
    auto icon = QIcon::fromTheme(name, QIcon::fromTheme(u"text-x-generic"_s));
    if (!icon.isNull())
        return icon.pixmap(px).toImage();
    return QImage(u":/branding/logo.svg"_s).scaled(px, px, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}
QQuickImageResponse* FileIconProvider::requestImageResponse(const QString& id, const QSize& size)
{
    return new IconResponse(id, size);
}
QImage FileIconProvider::fileIcon(const QString& path, int px)
{
    return FileIconProvider().image(iconName(path), {px, px});
}
QString FileIconProvider::folderIconUrl(const QString&) { return iconUrl({}, true); }
QString FileIconProvider::commandIconUrl(const QString& cmd, const QString&, const QString&, bool) { return iconUrl(cmd, false); }
QString FileIconProvider::thumbnailUrl(const QString& path) { return iconUrl(path, false); }

QString FileIconProvider::appIconUrl(const QString& id, bool, bool) { return u"image://fileicon/"_s + desktopIcon(id); }
QString FileIconProvider::placeIconUrl(const QString& name, bool)
{
    return u"image://fileicon/"_s + (name.isEmpty() ? u"preferences-system"_s : name);
}
QString FileIconProvider::webIconUrl(const QString&, bool) { return u"image://fileicon/internet-web-browser"_s; }

} // namespace ws
