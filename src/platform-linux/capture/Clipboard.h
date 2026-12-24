#pragma once
#include <functional>
#include <QImage>
#include <QString>

namespace ws::capture {
bool copyImage(const QImage& image, const QString& origin = {});
bool offerFile(const QString& path);
void observeClipboard();
qint64 lastClipboardOwner();
quint32 clipboardSequence();
bool copyText(const QString& text);
int serveClipboard(const QString& socket);

struct Selection {
    QByteArray mime;
    QByteArray bytes;
    QString error;
    QString origin;
};
Selection readSelection(const QByteArray& requested = {}, const std::function<void(qsizetype)>& progress = {});
int holdSelection(const QByteArray& mime, const QByteArray& bytes, const std::function<void()>& ready, const QString& origin = {});
}
