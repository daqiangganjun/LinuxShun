#include "PictureWrite.h"
#include "Capture.h"
#include "Jobs.h"
#include "Desktop.h"
#include "Clipboard.h"
#include "PinHistory.h"
#include <QImageReader>
#include <QTemporaryFile>
#include <QStandardPaths>
#include <QDateTime>
#include <QCursor>
#include <QUrl>
#include <unistd.h>
#include "PinImage.h"
#include "PinTools.h"
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageWriter>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <QTextLayout>

using namespace Qt::StringLiterals;
static int MulDiv(int pixels, int dpi, int base) { return qRound(double(pixels) * dpi / base); }
namespace ws::captureplugin::pinimage {
namespace {
#include "cardText.inc"
#include "pinImageText.inc"
}

namespace ws::capture {
namespace {
#include "imageTypes.inc"
}
#include "imageSource.inc"
#include "shortName.inc"

QString writeImageFile(const QImage& image, const QString& path)
{
    if (!isPdfExtension(path) && !isWritableImageExtension(path))
        return u"Unsupported image format"_s;
    QSaveFile file(path);
    if (image.isNull())
        return u"Image is empty"_s;
    if (!file.open(QIODevice::WriteOnly))
        return file.errorString();
    if (isPdfExtension(path)) {
        QPdfWriter pdf(&file);
        pdf.setResolution(96);
        pdf.setPageSize(QPageSize(QSizeF(image.size()) * (25.4 / 96), QPageSize::Millimeter));
        pdf.setPageMargins({}, QPageLayout::Millimeter);
        QPainter painter(&pdf);
        if (!painter.isActive())
            return u"Cannot start PDF writer"_s;
        painter.drawImage(0, 0, image);
        if (!painter.end())
            return u"Cannot finish PDF page"_s;
    } else {
        const auto type = formatForPath(path).value_or(Format::Png);
        const char* format = type == Format::Tiff ? "tiff" : type == Format::Bmp ? "bmp" : type == Format::Jpeg ? "jpg" : "png";
        QImageWriter writer(&file, format);
        if (!writer.write(type == Format::Jpeg || type == Format::Bmp ? pinOnPage(image) : image))
            return writer.errorString();
    }
    return file.commit() ? QString() : file.errorString();
}
}

namespace ws::capture {
bool isWritableSourceFile(const QString& path, const QString& internal)
{
    const QFileInfo info(path);
    const auto canonical = info.canonicalFilePath();
    if (!info.isAbsolute() || !info.isFile() || info.isSymLink() || !info.isWritable() || canonical.isEmpty()
        || !isWritableImageExtension(canonical))
        return false;
    if (!internal.isEmpty()) {
        QDir root(internal);
        if (root.dirName() == u"winshun.capture.data")
            root.cd(u"../.."_s);
        if (root.canonicalPath().isEmpty() || canonical.startsWith(root.canonicalPath() + u'/'))
            return false;
    }
    QImageReader reader(canonical);
    const auto type = reader.format();
    if (reader.supportsAnimation() || reader.imageCount() > 1)
        return false;
    const auto format = formatForPath(canonical);
    return (type == "png" && format == Format::Png) || (type == "jpeg" && format == Format::Jpeg)
        || (type == "bmp" && format == Format::Bmp) || (type == "tiff" && format == Format::Tiff);
}

bool writeClipboardImageFile(const QString& path, const QImage& image)
{
    if (image.isNull() || image.width() > INT_MAX / 4)
        return false;
    auto frame = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (frame.isNull())
        return false;
    const int stride = image.width() * 4;
    const qint32 header[6]{0x474D4957, 1, image.width(), image.height(), stride, frame.format()};
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
        file.write(reinterpret_cast<const char*>(header), sizeof header) != sizeof header)
        return false;
    for (int y = 0; y < frame.height(); ++y)
        if (file.write(reinterpret_cast<const char*>(frame.constScanLine(y)), stride) != stride)
            return false;
    return file.flush();
}

QString publishPng(const QImage& image, QDir dir, const QString& nameFormat, const QString& sourceApp, QString& path)
{
    if (!dir.mkpath(u"."_s))
        return u"Cannot create screenshot directory"_s;
    QTemporaryFile temp(dir.filePath(u".capture-XXXXXX"_s));
    if (!temp.open())
        return temp.errorString();
    QImageWriter writer(&temp, "png");
    writer.setQuality(80);
    if (!writer.write(image) || !temp.flush())
        return writer.errorString();
    const auto stamp = QDateTime::currentDateTime();
    const auto from = QFile::encodeName(temp.fileName());
    // 同目录硬链接一次发布已写完的文件。重名只重试选名，绝不替换已有文件。
    int failure = 0;
    QString published;
    const auto name = screenshotFileName(stamp, [&](const QString& candidate) {
        if (candidate == published)
            return false;
        if (QFileInfo(candidate).fileName() != candidate) {
            failure = EINVAL;
            return false;
        }
        if (!::link(from.constData(), QFile::encodeName(dir.filePath(candidate)).constData())) {
            failure = 0;
            published = candidate;
            return false;
        }
        failure = errno;
        return failure == EEXIST;
    }, nameFormat, image.size(), sourceApp);
    if (failure || name.isEmpty() || published != name)
        return u"Cannot publish screenshot: "_s + QString::fromLocal8Bit(strerror(failure));
    path = dir.filePath(name);
    return {};
}

void saveImage(std::jthread&, QObject* context, const QImage& image, const QString& path,
    std::function<void(const QString&, const QString&)> done, const QString& preferredFolder,
    std::shared_ptr<const HdrPixels>, const QString& nameFormat, const QString& sourceApp)
{
    struct Result { QString file, error = u"Image encoding failed"_s; };
    dispatch(context, [=] {
        Result result;
        result.file = path;
        if (!path.isEmpty())
            result.error = writeImageFile(image, path);
        else {
            const auto folder = preferredFolder.isEmpty()
                ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + u"/Screenshots"_s : preferredFolder;
            result.error = publishPng(image, QDir(folder), nameFormat, sourceApp, result.file);
        }
        return result;
    }, [done = std::move(done)](Result result) {
        if (!result.error.isEmpty())
            qWarning().noquote() << "Image save failed:" << result.error;
        if (done)
            done(result.file, result.error);
    });
}
}

namespace ws::captureplugin::pinimage {
#include "awaitWrite.inc"

std::optional<Placement> cursorPlacement()
{
    const auto outputs = capture::currentOutputs();
    if (outputs.empty())
        return {};
    const auto cursor = QCursor::pos();
    for (const auto& output : outputs) {
        if (!cursor.isNull() && output.logical.contains(cursor))
            return Placement{output.pixels.topLeft() + output.local(cursor),
                output.fromLogical(output.screen->availableGeometry()), qRound(output.scale * 96)};
    }
    const auto& primary = outputs.front();
    return Placement{primary.pixels.center(), primary.pixels, qRound(primary.scale * 96)};
}

QImage readFile(const QString& path, bool* downscaled)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const auto size = reader.size();
    const auto pixels = qint64(size.width()) * size.height();
    const bool shrink = pixels > 60'000'000;
    if (shrink)
        reader.setScaledSize(size * std::sqrt(60'000'000. / pixels));
    if (downscaled)
        *downscaled = shrink;
    return reader.read();
}

ClipboardPicture readClipboard(const LastCapture& last)
{
    ClipboardPicture result;
    result.clipboardSequence = capture::clipboardSequence();
    const auto offer = capture::readSelection();
    if (!offer.error.isEmpty()) {
        result.status = ClipboardStatus::Unreadable;
        qWarning().noquote() << "Clipboard read:" << offer.error;
    } else if (!last.id.isEmpty() && (offer.origin == last.id ||
        (last.clipboardSequence && last.clipboardSequence == result.clipboardSequence))) {
        result.status = ClipboardStatus::LastCapture;
    } else if (offer.mime.startsWith("image/")) {
        QImageReader::setAllocationLimit(512);
        result.image = QImage::fromData(offer.bytes);
        result.status = result.image.isNull() ? ClipboardStatus::Unreadable : ClipboardStatus::Image;
    } else if (offer.mime == "text/uri-list") {
        result.sourcePath = QUrl::fromEncoded(offer.bytes.split('\n').first().trimmed()).toLocalFile();
        result.image = readFile(result.sourcePath, &result.downscaled);
        result.status = result.image.isNull() ? ClipboardStatus::Unreadable : ClipboardStatus::Image;
    } else if (offer.mime.startsWith("text/plain")) {
        result.text = QString::fromUtf8(offer.bytes).left(kPinTextChars);
        result.status = ClipboardStatus::Text;
    }
    return result;
}
}
