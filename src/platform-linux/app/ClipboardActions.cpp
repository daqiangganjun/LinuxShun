#include "ClipboardActions.h"
#include "Clipboard.h"
#include "ClipImage.h"
#include "Launcher.h"
#include <QGuiApplication>

namespace ws {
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

void Clipboard::confirmCopy(bool ok)
{
    m_encodingCopy = false;
    if (auto reply = std::exchange(m_copyReply, {})) reply(ok);
}

void Clipboard::confirmedCopy(std::function<void()> begin, std::function<void(bool)> reply)
{
    if (m_pasting || m_writeAnnounced || m_copyReply || !m_watcher || !m_watcher->running()) {
        reply(false);
        return;
    }
    m_copyReply = std::move(reply);
    begin();
    m_encodingCopy = m_writeAnnounced && !m_pasting && bool(m_copyReply);
    if (!m_pasting && !m_encodingCopy) confirmCopy(false);
}

void Clipboard::startTypeText(QString, std::vector<qint64>)
{
    unsupported("Clipboard::startTypeText");
    failPaste(tr("Linux 版暂不支持模拟输入"));
}

void Clipboard::sendLan(int)
{
    unsupported("Clipboard::sendLan");
    flash(tr("Linux 版暂不支持从剪贴板发送内容"));
}

} // namespace ws
