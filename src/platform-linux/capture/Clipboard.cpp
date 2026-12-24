#include "Clipboard.h"
#include "PinHistory.h"
#include <QUrl>
#include <QCoreApplication>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QUuid>
#include <sys/socket.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace ws::capture {
namespace {
std::atomic<qint64> lastOwner = 0;
bool peer(QLocalSocket* socket, qint64 pid)
{
    ucred cred {};
    socklen_t size = sizeof(cred);
    return !getsockopt(socket->socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &cred, &size)
        && cred.uid == geteuid() && (!pid || cred.pid == pid);
}

// Wayland 按需向拥有者索取内容。交给仅持有本次数据的子进程，换剪贴板时自动退出。
bool offer(char type, const QByteArray& bytes, const QString& origin = {})
{
    if (bytes.isEmpty() || bytes.size() > (512LL << 20))
        return false;
    QLocalServer server;
    server.setSocketOptions(QLocalServer::AbstractNamespaceOption);
    const auto token = QUuid::createUuid().toString(QUuid::Id128);
    qint64 pid = 0;
    QProcess child;
    child.setProgram(QCoreApplication::applicationFilePath());
    child.setArguments({u"--clipboard-owner"_s, token});
    child.setStandardInputFile(QProcess::nullDevice());
    child.setStandardOutputFile(QProcess::nullDevice());
    child.setStandardErrorFile(QProcess::nullDevice());
    if (!server.listen(token) || !child.startDetached(&pid) || !server.waitForNewConnection(5000))
        return false;
    auto* channel = server.nextPendingConnection();
    if (!channel || !peer(channel, pid))
        return false;
    const auto header = QByteArray(1, type) + QByteArray::number(bytes.size()) + ' ' + origin.toUtf8().toBase64() + '\n';
    if (channel->write(header) != header.size() || channel->write(bytes) != bytes.size())
        return false;
    while (channel->bytesToWrite())
        if (!channel->waitForBytesWritten(5000))
            return false;
    const bool accepted = (channel->bytesAvailable() || channel->waitForReadyRead(5000)) && channel->readAll() == "OK";
    if (accepted)
        lastOwner = pid;
    return accepted;
}
}

qint64 lastClipboardOwner() { return lastOwner.load(); }
bool copyText(const QString& text) { return offer('T', text.toUtf8()); }
bool copyImage(const QImage& image, const QString& origin)
{
    return image.sizeInBytes() <= (512LL << 20) && offer('I', PinHistory::encodePng(image), origin);
}
bool offerFile(const QString& path) { return !path.isEmpty() && offer('F', QUrl::fromLocalFile(path).toEncoded() + "\r\n"); }

int serveClipboard(const QString& token)
{
    QLocalSocket channel;
    channel.setSocketOptions(QLocalSocket::AbstractNamespaceOption);
    channel.connectToServer(token);
    if (!channel.waitForConnected(5000) || !peer(&channel, 0))
        return 2;
    while (!channel.canReadLine())
        if (channel.bytesAvailable() > 256 || !channel.waitForReadyRead(5000))
            return 2;
    const QByteArray header = channel.readLine(256);
    const auto count = header.mid(1).split(' ').first().toLongLong();
    if (count <= 0 || count > (512LL << 20))
        return 2;
    QByteArray data;
    while (data.size() < count) {
        if (!channel.bytesAvailable() && !channel.waitForReadyRead(5000))
            return 2;
        data += channel.read(count - data.size());
    }
    QByteArray mime;
    if (header.startsWith('I')) {
        mime = "image/png";
    } else if (header.startsWith('F')) {
        mime = "text/uri-list";
    } else if (header.startsWith('T')) {
        mime = "text/plain";
    } else {
        return 2;
    }
    return holdSelection(mime, data, [&] {
        channel.write("OK");
        channel.flush();
        channel.disconnectFromServer();
    }, QString::fromUtf8(QByteArray::fromBase64(header.split(' ').value(1).trimmed())));
}
}
