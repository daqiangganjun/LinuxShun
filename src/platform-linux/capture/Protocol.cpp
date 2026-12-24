#include "Protocol.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QSocketNotifier>
#include <QTimer>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::captureplugin {
std::optional<QJsonObject> Protocol::readFirst(QByteArray* rest)
{
    QByteArray buffer;
    while (!buffer.contains('\n')) {
        char bytes[16384];
        const auto n = ::read(0, bytes, sizeof bytes);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0 || buffer.size() + n > (16 << 20))
            return {};
        buffer.append(bytes, n);
    }
    const auto end = buffer.indexOf('\n');
    *rest = buffer.mid(end + 1);
    return QJsonDocument::fromJson(buffer.first(end)).object();
}

Protocol::Protocol(QByteArray pending, QObject* parent) : QObject(parent)
{
    if (qApp->property("standaloneCapture").toBool())
        return;
    auto* reader = new QSocketNotifier(STDIN_FILENO, QSocketNotifier::Read, this);
    auto input = std::make_shared<QByteArray>(std::move(pending));
    auto drain = [this, input] {
        for (;;) {
            const auto end = input->indexOf('\n');
            if (end < 0)
                break;
            const auto line = input->first(end).trimmed();
            input->remove(0, end + 1);
            if (!line.isEmpty())
                received(line);
        }
    };
    reader->setEnabled(false);
    QTimer::singleShot(0, this, [reader, drain] { drain(); reader->setEnabled(true); });
    connect(reader, &QSocketNotifier::activated, this, [this, reader, input, drain] {
        char bytes[65536];
        const auto count = ::read(STDIN_FILENO, bytes, sizeof bytes);
        if (count < 0 && errno == EINTR)
            return;
        if (count <= 0 || input->size() + count > 16 * 1024 * 1024) {
            reader->setEnabled(false);
            emit closed();
            return;
        }
        input->append(bytes, count);
        drain();
    });
    const int flags = fcntl(STDOUT_FILENO, F_GETFL);
    if (flags < 0 || fcntl(STDOUT_FILENO, F_SETFL, flags | O_NONBLOCK) < 0) {
        QTimer::singleShot(0, this, &Protocol::closed);
        return;
    }
    writer = new QSocketNotifier(STDOUT_FILENO, QSocketNotifier::Write, this);
    writer->setEnabled(false);
    connect(writer, &QSocketNotifier::activated, this, &Protocol::flush);
}

Protocol::~Protocol() = default;
#include "captureMessages.inc"

void Protocol::write(const QJsonObject& message)
{
    if (!writer)
        return;
    auto object = message;
    object.insert(u"jsonrpc"_s, u"2.0"_s);
    output += QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    flush();
}

void Protocol::flush()
{
    while (!output.isEmpty()) {
        const auto count = ::write(STDOUT_FILENO, output.constData(), output.size());
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0 && errno == EAGAIN && output.size() <= (16 << 20))
            break;
        if (count <= 0) {
            writer->setEnabled(false);
            writer = nullptr;
            QTimer::singleShot(0, this, &Protocol::closed);
            return;
        }
        output.remove(0, count);
    }
    writer->setEnabled(!output.isEmpty());
}
#include "captureReplies.inc"
}
