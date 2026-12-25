#include "OpenUri.h"
#include <QCoreApplication>
#include <QDesktopServices>
#include <QThreadPool>
#include <QUrl>

using namespace Qt::StringLiterals;
namespace ws::opening {
namespace {
class Links final : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    std::function<void()> failed;
public slots:
    void open(const QUrl& url)
    {
        QThreadPool::globalInstance()->start([uri = url.toEncoded(), failed = failed] {
            if (openUri(uri)) return;
            qWarning("Cannot open a link. Check the default applications");
            if (failed) QMetaObject::invokeMethod(qApp, failed, Qt::QueuedConnection);
        });
    }
};
}
void handleLinks(std::function<void()> failed)
{
    auto* links = new Links(qApp);
    links->failed = std::move(failed);
    for (const auto& scheme : {u"http"_s, u"https"_s, u"mailto"_s, u"file"_s}) QDesktopServices::setUrlHandler(scheme, links, "open");
}
}
#include "OpenLinks.moc"
