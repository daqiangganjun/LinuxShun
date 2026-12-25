#include "PreviewPlatform.h"
#include "../WorkArea.h"
#include "FileIconProvider.h"
#include "platform/FileTypeName.h"
#include "DocExtractor.h"
#include "ThumbnailHost.h"
#include <LayerShellQt/Window>
#include <private/qhighdpiscaling_p.h>
#include <QImageReader>
#include <QMimeDatabase>
#include <QStandardPaths>
#include <QCryptographicHash>
#include <QScreen>
#include <QQuickWindow>
#include <QUrl>
#include <QDir>

using namespace Qt::StringLiterals;
namespace ws {
QString fileTypeName(const QString& path,bool folder)
{
    return folder ? QCoreApplication::translate("ws::FilePreview","文件夹")
                  : QMimeDatabase().mimeTypeForFile(path,QMimeDatabase::MatchExtension).comment();
}
bool linuxThumbnailType(const QString& type)
{
    return type==u"svg" || QImageReader::supportedImageFormats().contains(type.toLatin1());
}
QImage linuxPreviewImage(const QString& path,int px,QSize* original)
{
    const auto suffix=QFileInfo(path).suffix().toLower();
    if (suffix==u"pdf" || suffix==u"psd" || suffix==u"ai" || suffix==u"psb") {
        DocExtractor extractor(1,DocExtractor::Priority::Normal);
        const auto result=extractor.renderFile(path.toStdWString(),px,{});
        if (result.status!=extractproto::Status::Ok) return {};
        return QImage(reinterpret_cast<const uchar*>(result.bgra.data()),result.size.width,result.size.height,QImage::Format_RGB32).copy();
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const auto size=reader.size();
    if (original) *original=size;
    if (size.isValid() && qMax(size.width(),size.height())>px) reader.setScaledSize(size.scaled(px,px,Qt::KeepAspectRatio));
    return reader.read();
}

QImage FileIconProvider::thumbnail(const QString& path,int px,bool cached)
{
    if (!cached) return linuxPreviewImage(path,px);
    const auto base=QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)+u"/thumbnails/"_s;
    const auto uri=QUrl::fromLocalFile(path).toEncoded();
    const auto name=QString::fromLatin1(QCryptographicHash::hash(uri,QCryptographicHash::Md5).toHex())+u".png"_s;
    for (const auto& bucket:{u"large/"_s,u"x-large/"_s,u"normal/"_s}) {
        QImage image(base+bucket+name);
        if (!image.isNull() && image.text(u"Thumb::URI"_s).toUtf8()==uri &&
            image.text(u"Thumb::MTime"_s).toLongLong()==QFileInfo(path).lastModified().toSecsSinceEpoch())
            return image.scaled(px,px,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    }
    return {};
}
QImage FileIconProvider::largeImage(const QString& path,int px,bool)
{
    return thumbnail(path,px,true);
}
QRect linuxWorkArea(QScreen* screen) { return workarea::relative(screen); }
QRect linuxLauncherArea(QWindow* window)
{
    if (!window || !window->isVisible()) return {};
    if (!window->property("layerWindow").toBool()) return window->geometry();
    const auto m=LayerShellQt::Window::get(window)->margins();
    const auto offset=QHighDpi::fromNativeLocalPosition(QPoint(m.left(),m.top()),window);
    return {window->screen()->geometry().topLeft()+offset,window->size()};
}
void placeLinuxPreview(QWindow* window,QWindow* owner,QRect area,bool standalone)
{
    if (!area.isValid()) return;
    if (window->property("dragPoint").isValid()) return;
    window->setProperty("userResize",false);
    if (standalone || QGuiApplication::platformName()!=u"wayland") {window->setGeometry(area);return;}
    using Layer=LayerShellQt::Window;
    auto* screen=owner ? owner->screen() : window->screen();
    auto* layer=Layer::get(window);
    window->setProperty("previewLayer",true);
    layer->setScope(u"linuxshun-preview"_s);
    layer->setLayer(Layer::LayerOverlay);
    layer->setActivateOnShow(false);
    layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
    layer->setAnchors(Layer::Anchors(Layer::AnchorTop)|Layer::AnchorLeft);
    layer->setExclusiveZone(owner && owner->property("layerWindow").toBool() ? Layer::get(owner)->exclusionZone() : -1);
    layer->setScreen(screen);
    const auto point=QHighDpi::toNativeLocalPosition(area.topLeft()-screen->geometry().topLeft(),window);
    layer->setMargins(QMargins(point.x(),point.y(),0,0));
    layer->setDesiredSize(QHighDpi::toNativePixels(area.size(),window));
    window->resize(area.size());
    window->requestUpdate();
}
}
