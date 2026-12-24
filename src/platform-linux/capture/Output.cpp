#include "Platform.h"
#include "FileClip.h"
#include "Geometry.h"
#include "Capture.h"
#include "Jobs.h"
#include "FileNameTemplate.h"
#include "Desktop.h"
#include "platform/Shell.h"
#include "Clipboard.h"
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
#include "copyFiles.inc"

QString writePictureCopy(const QImage& image, const QString& folder)
{
    const QDir dir(folder);
    if (folder.isEmpty() || QFileInfo(folder).isSymLink() || !dir.mkpath(u"."_s))
        return {};
    dropOldCopies(folder, kCopyKeptMs);
    QString path;
    if (!capture::publishPng(image, dir, {}, {}, path).isEmpty())
        return {};
    return path;
}

void copyPictureAsFile(QObject* context, const QImage& image, const QString& folder, std::function<void(const QString&)> done)
{
    capture::dispatch(context, [image, folder] {
        if (QFileInfo(folder).isSymLink())
            return QString();
        const auto path = writePictureCopy(image, folder);
        return copyFileToClipboard(path) ? path : QString();
    }, [done = std::move(done)](const QString& file) { if (done) done(file); });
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
