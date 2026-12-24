#pragma once
#include "platform/ClipboardWatcher.h"
#include <QMap>
#include <QSet>

namespace ws::clipmime {
using Formats = QMap<QByteArray,QByteArray>;
struct Recent {
    QString m_lastText;
    std::chrono::steady_clock::time_point m_lastTextAt;
    bool accepts(const ClipCapture& capture);
};
QString textOf(const Formats& data);
ClipCapture capture(const Formats& data,const QSet<QByteArray>& oversized,
    const ClipboardWatcher::Options& options,const QString& app,qint64& skipped);
QList<QByteArray> wanted(const QList<QByteArray>& types,bool plain,bool images);
void restoreCustom(Formats& result,const QByteArray& formats);
}
