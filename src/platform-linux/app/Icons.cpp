#include "DesktopSearch.h"
#include "FileFacts.h"
#include "FontFile.h"
#include "FileIconProvider.h"
#include "UiFont.h"
#include "Phosphor.h"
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

QJsonObject uifont::initialize(bool freeType)
{
    const auto path = QCoreApplication::applicationDirPath() + u"/../share/linuxshun/fonts/AlibabaPuHuiTi-3-55-Regular.ttf"_s;
    const auto family = QFontDatabase::applicationFontFamilies(addInterfaceFont(path, freeType)).value(0);
    if (!family.isEmpty())
        apply(family);
    return {{u"family"_s, family}};
}

QStringList uifont::families() { return QFontDatabase::families(); }
QString uifont::listedFamily(const QString& family)
{
    for (auto name : families())
        if (name.compare(family, Qt::CaseInsensitive) == 0)
            return name;
    return {};
}
bool uifont::available(const QString& family) { return !listedFamily(family).isEmpty(); }
QString uifont::resolvedFamily(const QString& family)
{
    if (available(family))
        return family;
    for (auto candidate : {u"Noto Sans CJK SC"_s, u"Microsoft YaHei UI"_s})
        if (available(candidate))
            return candidate;
    return QGuiApplication::font().family();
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

FileIconProvider::FileIconProvider() = default;
QString FileIconProvider::iconUrl(const QString& path, bool dir)
{
    if (path.startsWith(u"desktop-icon:")) return u"image://fileicon/"_s + path.mid(13);
    return u"image://fileicon/"_s + (dir ? u"folder"_s : iconName(path));
}
QImage FileIconProvider::image(const QString& name, const QSize& size)
{
    const int px = qBound(16, qMax(size.width(), size.height()), 256);
    if (name.startsWith(u"phosphor-")) {
        bool ok=false;
        const auto code=name.section(u'-',1,1).toUShort(&ok,16);
        if (auto glyph=ok ? phosphor::forSegoe(QString(QChar(code))) : std::nullopt) {
            QImage icon(px,px,QImage::Format_ARGB32_Premultiplied);
            icon.fill(Qt::transparent);
            QPainter painter(&icon);
            QFont font(glyph->family);
            font.setPixelSize(px);
            painter.setFont(font);
            painter.setPen(name.endsWith(u"-dark") ? Qt::white : Qt::black);
            painter.drawText(icon.rect(),Qt::AlignCenter,glyph->text);
            return icon;
        }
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
QImage FileIconProvider::thumbnail(const QString&, int, bool) { unsupported("FileIconProvider::thumbnail"); return {}; }
QString FileIconProvider::appIconUrl(const QString& id, bool, bool) { return u"image://fileicon/"_s + desktopIcon(id); }
QString FileIconProvider::placeIconUrl(const QString& name, bool)
{
    return u"image://fileicon/"_s + (name.isEmpty() ? u"preferences-system"_s : name);
}
QString FileIconProvider::pluginIconUrl(const QString&, const QString& icon, bool dark)
{
    if (icon.startsWith(u"glyph:U+"))
        return u"image://fileicon/phosphor-"_s + icon.mid(8) + (dark ? u"-dark"_s : u"-light"_s);
    return u"image://fileicon/application-x-addon"_s;
}
QString FileIconProvider::webIconUrl(const QString&, bool) { return u"image://fileicon/internet-web-browser"_s; }

} // namespace ws
