#include "platform/DragOut.h"
#include <QDrag>
#include <QGuiApplication>
#include <QMimeData>
#include <QWindow>
#include <QUrl>
#include <QScopedValueRollback>

namespace ws::dragout {
namespace { bool active = false; }

bool inProgress() { return active; }
Outcome drag(const QStringList& paths, HWND source, bool allowLink, const QImage& picture, QPoint hotspot)
{
    QWindow* window = nullptr;
    for (auto* w : QGuiApplication::allWindows())
        if (w->handle() && reinterpret_cast<HWND>(w->winId()) == source) window = w;
    if (!window || active || paths.isEmpty()) return Outcome::Failed;
    QScopedValueRollback during(active, true);
    auto* drag = new QDrag(window);
    auto* mime = new QMimeData;
    QList<QUrl> urls;
    for (const auto& path : paths) urls.append(QUrl::fromLocalFile(path));
    mime->setUrls(urls);
    drag->setMimeData(mime);
    if (!picture.isNull()) {
        drag->setPixmap(QPixmap::fromImage(picture));
        drag->setHotSpot(hotspot);
    }
    auto allowed = allowLink ? Qt::CopyAction | Qt::LinkAction : Qt::CopyAction;
    return drag->exec(allowed, Qt::CopyAction) == Qt::IgnoreAction ? Outcome::Cancelled : Outcome::Dropped;
}
}
