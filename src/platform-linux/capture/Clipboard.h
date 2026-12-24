#pragma once
#include <functional>
#include <QImage>
#include <QString>

class QObject;
namespace ws::capture {
using CopyDone = std::function<void(bool)>;
void submitCopy(QObject* owner, std::function<void(CopyDone)> begin);
void afterCopy(QObject* receiver, CopyDone done);
bool copyImage(const QImage& image, const QString& origin = {});
bool offerFile(const QString& path);
void observeClipboard();
QString selectedWords();
qint64 lastClipboardOwner();
quint32 clipboardSequence();
bool offerRich(const QString& text, const QString& extra, bool math);
bool copyText(const QString& text);
bool copySync(char type,const QByteArray& bytes);
int serveClipboard(const QString& socket);

struct Selection {
    QByteArray mime;
    QByteArray bytes;
    QString error;
    QString origin;
};
Selection readSelection(const QByteArray& requested = {}, const std::function<void(qsizetype)>& progress = {},bool skipSecret=false);
int holdSelection(const QByteArray& mime, const QByteArray& bytes, const std::function<void()>& ready, const QString& origin = {});
}
