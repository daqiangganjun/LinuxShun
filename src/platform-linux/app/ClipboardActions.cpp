#include "ClipboardActions.h"
#include "Clipboard.h"
#include "ClipImage.h"
#include "Launcher.h"
#include <QGuiApplication>
#include <QBuffer>
#include <QCryptographicHash>

namespace ws {
#include "pixelHash.inc"

bool rejectCopy(int action, Launcher& launcher)
{
    if (action != Launcher::CopyPath && action != Launcher::CopyName && action != Launcher::CopyText
        && action != Launcher::CopyItem && action != Launcher::CutItem)
        return false;
    if (!qEnvironmentVariableIsSet("WINSHUN_PREVIEW") && QGuiApplication::platformName() == QStringLiteral("wayland")
        && QGuiApplication::focusWindow()) return false;
    unsupported("Launcher::copyOrCut");
    launcher.flash(Launcher::tr("Linux 版暂不支持写入剪贴板"));
    return true;
}

void Clipboard::startPaste(ClipWrite, Into into, std::vector<qint64>, QString)
{
    unsupported("Clipboard::startPaste");
    m_into = into;
    failPaste(tr("Linux 版暂不支持写入剪贴板"));
}

void Clipboard::aimAtFrontProgram() { unsupported("Clipboard::aimAtFrontProgram"); }
void Clipboard::startTypeText(QString, std::vector<qint64>)
{
    unsupported("Clipboard::startTypeText");
    failPaste(tr("Linux 版暂不支持模拟输入"));
}

void Clipboard::dragOut(int)
{
    unsupported("Clipboard::dragOut");
    flash(tr("Linux 版暂不支持拖出剪贴板内容"));
}

void Clipboard::saveAsFiles(int, bool)
{
    unsupported("Clipboard::saveAsFiles");
    flash(tr("Linux 版暂不支持将剪贴板内容另存为文件"));
}

void Clipboard::sendLan(int)
{
    unsupported("Clipboard::sendLan");
    flash(tr("Linux 版暂不支持从剪贴板发送内容"));
}

void Clipboard::copyText(const QString& text, bool remember)
{
    copyFormula(text, ClipFormula::None, {}, {}, remember);
}
void Clipboard::copyFormula(const QString&, ClipFormula, const QByteArray&, QSize, bool)
{
    unsupported("Clipboard::copyFormula");
    startPaste({}, Into::Clipboard, {}, {});
}
void Clipboard::copyImage(const QImage& image, bool, bool, QByteArray, QString, std::optional<QString>, bool)
{
    unsupported("Clipboard::copyImage");
    if (image.isNull())
        return;
    if (!std::exchange(m_writeAnnounced, true))
        emit clipboardWriteStarted();
    startPaste({}, Into::Clipboard, {}, {});
}

void Clipboard::recordImage(const QImage& image, QByteArray project, bool screenshot, std::optional<QString> words)
{
    if (image.isNull() || !m_recording || m_paused)
        return;
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
        qWarning("Could not encode clipboard history image");
        flash(tr("无法编码剪贴板历史图片"));
        return;
    }
    storeImage(bytes, {}, imagePixelHash(image), image.size(), true, screenshot, project, false, 0, {}, words, false);
}

void Clipboard::pasteDirect(qint64, HWND) { startPaste({}, Into::CurrentProgram, {}, {}); }
void Clipboard::pasteByHotkey(qint64, HWND) { startPaste({}, Into::CurrentProgram, {}, {}); }
void Clipboard::pastePlainNow(HWND) { startPaste({}, Into::CurrentProgram, {}, {}); }
bool Clipboard::pasteEntry(qint64, HWND)
{
    startPaste({}, Into::CurrentProgram, {}, {});
    return false;
}
} // namespace ws
