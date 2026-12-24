#include "Clipboard.h"
#include "Jobs.h"
#include "CaptureOcr.h"
#include <QTimer>
#include <deque>
#include "PinHistory.h"
#include <QUrl>
#include <QCoreApplication>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSocketNotifier>
#include <QScopeGuard>
#include <sys/syscall.h>
#include <QProcess>
#include <QUuid>
#include <sys/socket.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace ws::capture {
// 按操作发起顺序排队，宿主确认和本地回退属于同一项。
namespace {
struct Write {
    QPointer<QObject> owner;
    std::function<void(CopyDone)> start;
    QList<CopyDone> notify;
    Job keepAlive;
};
std::deque<std::shared_ptr<Write>> queue;

void startWrite()
{
    if (queue.empty())
        return;
    auto op = queue.front();
    auto finish = [weak = std::weak_ptr(op)](bool success) {
        auto current = weak.lock();
        if (!current || queue.empty() || queue.front() != current)
            return;
        queue.pop_front();
        if (!success)
            qWarning("Clipboard write not confirmed");
        const bool queued = !queue.empty();
        for (const auto& cb : current->notify)
            cb(success);
        if (queued)
            QTimer::singleShot(0, qApp, startWrite);
    };
    if (!op->owner)
        return finish(false);
    auto cleanup = QObject::connect(op->owner, &QObject::destroyed, qApp, [finish] { finish(false); });
    op->notify.prepend([cleanup](bool) { QObject::disconnect(cleanup); });
    std::exchange(op->start, {})(finish);
}
}

void submitCopy(QObject* owner, std::function<void(CopyDone)> begin)
{
    auto item = std::make_shared<Write>();
    item->owner = owner;
    item->start = std::move(begin);
    queue.push_back(std::move(item));
    if (queue.size() == 1)
        QTimer::singleShot(0, qApp, startWrite);
}

void afterCopy(QObject* receiver, CopyDone done)
{
    if (queue.empty())
        return;
    queue.back()->notify.append([self = QPointer(receiver), done = std::move(done)](bool ok) {
        if (self) done(ok);
    });
}

void CaptureOcr::afterCopy(QJSValue callback)
{
    capture::afterCopy(this, [this, round = m_round, callback](bool ok) mutable {
        if (m_round != round) return;
        if (ok)
            callback.call();
        else {
            m_translationNote = tr("复制失败，识别结果已保留，请重试。");
            emit translationChanged();
        }
    });
}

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
bool offerRich(const QString& text, const QString& extra, bool math)
{
    if (extra.isEmpty())
        return copyText(text);
    return offer(math ? 'M' : 'H', text.toUtf8() + '\0' + extra.toUtf8());
}
bool copySync(char type,const QByteArray& bytes) { return offer(type,bytes,type=='S' ? u"sync:secret"_s : u"sync:local"_s); }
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
    } else if (header.startsWith('M') || header.startsWith('H')) {
        mime = header.startsWith('M') ? "application/mathml+xml" : "text/html";
    } else if (header.startsWith('T') || header.startsWith('S')) {
        mime = "text/plain";
    } else {
        return 2;
    }
    const auto origin=QString::fromUtf8(QByteArray::fromBase64(header.split(' ').value(1).trimmed()));
    int source=-1;
    const auto closeSource=qScopeGuard([&]{ if (source>=0) ::close(source); });
    std::unique_ptr<QSocketNotifier> lifetime;
    if (origin.startsWith(u"sync:")) {
        ucred sender{};
        socklen_t size=sizeof(sender);
        if (::getsockopt(channel.socketDescriptor(),SOL_SOCKET,SO_PEERCRED,&sender,&size)) return 2;
        source=int(::syscall(SYS_pidfd_open,sender.pid,0));
        if (source<0) return 2;
        lifetime=std::make_unique<QSocketNotifier>(source,QSocketNotifier::Read);
        QObject::connect(lifetime.get(),&QSocketNotifier::activated,qApp,[]{QCoreApplication::quit();});
    }
    return holdSelection(mime, data, [&] {
        channel.write("OK");
        channel.flush();
        channel.disconnectFromServer();
    },origin);
}
}
