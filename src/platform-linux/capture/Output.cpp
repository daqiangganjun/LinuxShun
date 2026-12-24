#include "Platform.h"
#include "PrivateDir.h"
#include <QImageWriter>
#include "FileClip.h"
#include "LineHost.h"
#include "Geometry.h"
#include "Capture.h"
#include "Jobs.h"
#include "FileNameTemplate.h"
#include "Desktop.h"
#include "platform/Shell.h"
#include "Clipboard.h"
#include "Protocol.h"
#include "CaptureOcr.h"
#include "PictureWrite.h"
#include "PinImage.h"
#include "Phosphor.h"
#include "SystemTheme.h"
#include <LayerShellQt/Window>
#include <QApplication>
#include <QFileDialog>
#include <QImageReader>
#include <QMenu>
#include <QPainter>
#include <QStandardPaths>

using namespace Qt::StringLiterals;
namespace ws::shell {
namespace {
void populate(QMenu& menu, const std::vector<MenuItem>& items)
{
    for (const auto& item : items) {
        if (item.text.isEmpty()) {
            menu.addSeparator();
            continue;
        }
        QAction* action;
        if (item.children.empty()) {
            action = menu.addAction(item.text);
            action->setData(item.id);
        } else {
            auto* sub = menu.addMenu(item.text);
            populate(*sub, item.children);
            action = sub->menuAction();
        }
        if (!item.glyph.isEmpty() && !item.checked) {
            const auto glyph = item.glyph.startsWith(u"ph:") ? phosphor::resolve(item.glyph) : phosphor::forSegoe(item.glyph);
            if (glyph) {
                QPixmap pixmap(48, 48);
                pixmap.setDevicePixelRatio(3);
                pixmap.fill(Qt::transparent);
                QPainter painter(&pixmap);
                QFont font(glyph->family);
                font.setPixelSize(16);
                painter.setFont(font);
                painter.setPen(menu.palette().windowText().color());
                painter.drawText(QRect(0, 0, 16, 16), Qt::AlignCenter, glyph->text);
                painter.end();
                action->setIcon(QIcon(pixmap));
            }
        }
        action->setCheckable(item.checked);
        action->setChecked(item.checked);
        action->setEnabled(item.enabled);
    }
}
}

int popupMenu(HWND owner, const std::vector<MenuItem>& items, POINT at, std::function<void()> shown)
{
    QMenu menu;
    populate(menu, items);
    using Layer = LayerShellQt::Window;
    menu.setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    menu.winId();
    const QPoint point(int(at.x), int(at.y));
    const auto output = capture::nearest(capture::currentOutputs(), point);
    const auto size = menu.sizeHint().boundedTo(output.logical.size());
    auto offset = (point - output.pixels.topLeft()) / output.scale;
    offset.setX(qBound(0, offset.x(), output.logical.width() - size.width()));
    offset.setY(qBound(0, offset.y(), output.logical.height() - size.height()));
    auto* layer = Layer::get(menu.windowHandle());
    layer->setScope(u"linuxshun-pin-menu"_s);
    layer->setScreen(output.screen);
    layer->setAnchors(Layer::Anchors(Layer::AnchorTop) | Layer::AnchorLeft);
    layer->setMargins({offset.x(), offset.y(), 0, 0});
    layer->setLayer(Layer::LayerOverlay);
    layer->setExclusiveZone(-1);
    layer->setKeyboardInteractivity(Layer::KeyboardInteractivityOnDemand);
    if (shown)
        QObject::connect(&menu, &QMenu::aboutToShow, std::move(shown));
    QObject::connect(reinterpret_cast<QWindow*>(owner), &QWindow::visibleChanged, &menu,
        [&](bool visible) { if (!visible) menu.close(); });
    int selected = 0;
    QObject::connect(&menu, &QMenu::triggered, &menu, [&](QAction* action) {
        selected = action->data().toInt();
        menu.close();
    });
    QAction* result = menu.exec(output.logical.topLeft() + offset);
    return result ? result->data().toInt() : selected;
}

QString pickFolder(HWND, const QString& title, const QString& start)
{
    return QFileDialog::getExistingDirectory(nullptr, title, start, QFileDialog::DontUseNativeDialog);
}

QString pickSaveFile(HWND, const QString& title, const QString& path,
    const std::vector<SaveFileFilter>& filters, int index)
{
    QFileDialog dialog(nullptr, title);
    dialog.setOption(QFileDialog::DontUseNativeDialog);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    QStringList names;
    for (const auto& filter : filters)
        names.append(filter.name + u" ("_s + QString(filter.pattern).replace(u';', u' ') + u')');
    dialog.setNameFilters(names);
    dialog.selectNameFilter(names.at(index));
    dialog.setDefaultSuffix(filters[index].extension);
    QObject::connect(&dialog, &QFileDialog::filterSelected, [&](const QString& filter) {
        const auto i = names.indexOf(filter);
        if (i < 0)
            return;
        dialog.setDefaultSuffix(filters[i].extension);
        const auto file = dialog.selectedFiles().value(0);
        if (!file.isEmpty())
            dialog.selectFile(QFileInfo(file).completeBaseName() + u'.' + filters[i].extension);
    });
    dialog.selectFile(path);
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles().value(0) : QString();
}
}


namespace ws::captureplugin {
int dropOldCopies(const QString& folder, qint64 age)
{
    capture::PrivateDir dir(folder);
    if (!dir.claim("copies"))
        return 0;
    int removed = 0;
    const auto before = QDateTime::currentMSecsSinceEpoch() - age;
    for (const auto& name : QDir(dir.anchored()).entryList(QDir::Files | QDir::NoSymLinks))
        removed += dir.remove(name, before);
    return removed;
}

static QString stage(const QString& folder, const std::function<bool(QFile&)>& write)
{
    capture::PrivateDir dir(folder, true);
    if (!dir.claim("copies"))
        return {};
    dropOldCopies(folder, kCopyKeptMs);
    const auto name = capture::screenshotFileName(QDateTime::currentDateTime(), [&](const QString& file) {
        return QFileInfo::exists(dir.anchored() + u'/' + file);
    });
    return dir.write(name, write) ? QDir(folder).filePath(name) : QString();
}

QString stageFileCopy(const QString& file, const QString& folder)
{
    const QFileInfo source(file);
    capture::PrivateDir line(source.absolutePath());
    if (!line.valid() || !line.plain(source.fileName()))
        return {};
    QFile input(line.anchored() + u'/' + source.fileName());
    if (!input.open(QIODevice::ReadOnly))
        return {};
    return stage(folder, [&](QFile& out) {
        QByteArray block(256 * 1024, Qt::Uninitialized);
        while (!input.atEnd()) {
            const auto n = input.read(block.data(), block.size());
            if (n <= 0 || out.write(block.constData(), n) != n)
                return false;
        }
        return out.pos() > 0;
    });
}

QString writePictureCopy(const QImage& image, const QString& folder)
{
    return stage(folder, [&](QFile& out) { return QImageWriter(&out, "png").write(image); });
}

void copyPictureAsFile(QObject* context, const QImage& image, const QString& folder, std::function<void(const QString&)> done)
{
    capture::submitCopy(context, [context, image, folder, done](auto finish) {
        capture::dispatch(context, [image, folder] {
            const auto path = writePictureCopy(image, folder);
            return copyFileToClipboard(path) ? path : QString();
        }, [done,finish](const QString& file) {
            if (done) done(file);
            finish(!file.isEmpty());
        });
    });
}

bool copyFileToClipboard(const QString& path)
{
    return capture::offerFile(path);
}

void CaptureApp::saveEdit(const QImage& image, const QString& path, bool source)
{
    auto done = m_editor->pendingOutput();
    if (source && !capture::isWritableSourceFile(path, m_dataDir)) {
        done(false);
        return;
    }
    capture::saveImage(m_pinSaver, this, image, path, [this, done, source](const QString& file, const QString& error) {
        notifySaved(file, error, source);
        done(error.isEmpty());
    }, m_settings.options().saveFolder, {}, m_settings.options().saveNameFormat);
}

void CaptureApp::copyImage(const QImage& image, const QByteArray& project, bool copy, bool screenshot, const QString& origin,
    const std::optional<QList<capture::RedactLine>>& read, bool quiet, std::function<void(bool)> done)
{
    if (!copy) {
        transferImage(image, project, false, screenshot, origin, read, quiet, {});
        return;
    }
    capture::submitCopy(this, [=, this](auto finish) {
        if (image.isNull())
            return finish(false);
        transferImage(image, project, true, screenshot, origin, read, quiet, finish);
    });
    capture::afterCopy(this, [this, done, image, project](bool ok) {
        if (done)
            done(ok);
        else if (!ok && m_capture)
            m_capture->recover(image, project, {});
    });
}

void CaptureApp::copyWords(const QString& text, const QString& html, const QString& format, const QByteArray& look)
{
    capture::submitCopy(this, [=, this](auto finish) {
        const bool math = format == u"word";
        auto local = [=, this] {
            capture::dispatch(this, [=] { return capture::offerRich(text, math ? text : html, math); }, finish);
        };
        if (standalone || !html.isEmpty())
            return local();
        QJsonObject args{{u"text"_s, text}};
        if (!format.isEmpty()) {
            args.insert(u"formula"_s, format);
            args.insert(u"look"_s, QString::fromLatin1(look.toBase64()));
        }
        m_protocol.tool(u"clipboard_copy"_s, args, [self = QPointer(this), local, finish, math](const QJsonValue& result, const QString& error) {
            if (!self)
                return;
            if (result.toObject().value(u"superseded"_s).toBool() || error.contains(u"superseded"_s, Qt::CaseInsensitive)) return finish(false);
            if (!error.isEmpty() || (math && !result.toObject().value(u"formula"_s).toBool()))
                local();
            else
                finish(true);
        });
    });
    capture::afterCopy(this, [this](bool ok) {
        if (!ok) outputError(tr("未能写入剪贴板，请重试。"));
    });
}

void CaptureApp::quickCopyResult(int ticket, const QString& text, const QString& html, const QString& phase, const QString& message)
{
    copyWords(text, html);
    capture::afterCopy(this, [=, this](bool ok) {
        if (ticket != m_quickOcrTicket)
            return;
        if (!ok) {
            const auto where = m_quickOcrWhere;
            closeOcrBubble();
            showCaptureOcr({}, 1, where);
            captureOcr().showTexts({text}, tr("复制失败，请重试"), {});
        } else if (m_settings.options().ocrBubble || phase == u"copiedFallback") {
            showOcrBubble(phase, text, message);
        } else {
            m_quickOcrImage = {};
        }
    });
}

void CaptureApp::copyHistoryEntry(qint64 id)
{
    auto done = m_editor->pendingOutput();
    if (id < 0) {
        if (!m_line)
            return done(false);
        m_line->copy(quint64(-id));
    } else {
        capture::submitCopy(this, [this, id](auto finish) {
            m_protocol.tool(u"clipboard_copy_entry"_s, {{u"id"_s, id}},
                [finish](const QJsonValue&, const QString& error) { finish(error.isEmpty()); });
        });
    }
    capture::afterCopy(this, done);
}

bool CaptureApp::copyLineFile(const QString& source)
{
    capture::submitCopy(this, [this, source](auto done) {
        capture::dispatch(this, [source, folder = QDir(m_dataDir).filePath(u"copied"_s)] {
            const auto path = stageFileCopy(source, folder);
            if (path.isEmpty()) return false;
            if (copyFileToClipboard(path)) return true;
            capture::PrivateDir(folder).remove(QFileInfo(path).fileName());
            return false;
        }, done);
    });
    capture::afterCopy(this, [this](bool ok) {
        if (!ok) outputError(tr("未能复制为文件，图片仍保留在晾衣绳上。"));
    });
    return true;
}

void CaptureApp::copyLocal(const QImage& image, const QByteArray& project, const QString& origin, std::function<void(bool)> done)
{
    capture::dispatch(this, [image, origin] { return capture::copyImage(image, origin); },
        [this, image, project, done](bool ok) {
            if (done)
                done(ok);
            else if (!ok && m_capture)
                m_capture->recover(image, project, {});
            if (!ok)
                outputError(tr("未能复制图片，请检查 Wayland 剪贴板支持"));
        });
}

void CaptureApp::copyAttachment(const QImage& image, const QByteArray& project)
{
    const QString folder = QDir(m_dataDir).filePath(u"copied"_s);
    copyPictureAsFile(this, image, folder, [this, image, project](const QString& file) {
        if (file.isEmpty()) {
            outputError(tr("未能复制为文件"));
            m_capture->recover(image, project, {});
        }
    });
}
}
