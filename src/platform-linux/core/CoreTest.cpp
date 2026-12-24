#include "AppCatalog.h"
#include "IndexService.h"
#include "LinkPage.h"
#include "SearchEngine.h"
#include "SystemCatalog.h"
#include "Unc.h"
#include "WebCodec.h"
#include <QCoreApplication>
#include <QDebug>
#include "ShareLister.h"

using namespace Qt::StringLiterals;
using namespace ws;

namespace ws { bool applicationIndexApi(); }
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    if (!applicationIndexApi()) return 12;
    IndexService service({}, {});
    AppCatalog apps;
    SystemCatalog places;
    SearchEngine engine(nullptr, &apps, &places);
    if (!service.index() || !service.contentIndexer() || service.metaObject() != &IndexService::staticMetaObject)
        return 1;
    const auto saved = std::make_shared<AppList>(1);
    apps.setApps(saved);
    apps.refresh();
    if (apps.apps() != saved || !apps.isLoaded())
        return 2;
    int replies = 0;
    quint64 id = 0;
    QObject::connect(&engine, &SearchEngine::resultsReady, &app, [&](quint64 request, const auto&, qint64 total, qint64) {
        if (request == id && total < 0)
            ++replies;
    });
    id = engine.submit({.text = u"unavailable"_s});
    app.processEvents();
    if (!id || replies != 1)
        return 3;
    if (cleanAppName(u"a\u200bb") != u"ab" || cleanAppName(QString(39, u'x') + u"\U00020000"_s).size() != 39
        || ContentSizeLimits::kindOf("tsx") != ContentSizeLimits::Code || ContentSizeLimits::kindOf("vue") != ContentSizeLimits::Code
        || ContentSizeLimits::kindOf("ndjson") != ContentSizeLimits::Data)
        return 4;
    for (unsigned page : {65001, 54936, 950, 932, 20932, 949, 28592, 28595, 28605, 20866, 21866,
                          874, 1250, 1251, 1252, 1253, 1254, 1255, 1256, 1257, 1258}) {
        if (webcodec::decode("text", page) != u"text" || webcodec::decode({}, page) != QString())
            return 5;
    }
    if (webcodec::decode("text", 0) || webcodec::decode(QByteArrayView("\xA4", 1), 20932))
        return 6;
    if (linkpage::read("<title>\xA4\xA2</title>", u"charset=euc-jp").title != u"あ"
        || linkpage::read("<title>\xA4</title>", u"charset=iso-8859-15").title != u"€")
        return 7;
    if (webcodec::decode("\xa3", 28592) != u"Ł" || webcodec::decode("\xcf", 28595) != u"Я"
        || webcodec::decode("\xf1", 20866) != u"Я" || webcodec::decode("\xb7", 21866) != u"Ї"
        || webcodec::decode("\xcf\xee", 54936) != u"项" || webcodec::decode("\xa4\xa4", 950) != u"中"
        || webcodec::decode("\x82\xa0", 932) != u"あ" || webcodec::decode("\xc7\xd1", 949) != u"한")
        return 10;
    unsigned long networkError = 0;
    share::listShares(L"example.invalid", &networkError);
    if (networkError != ERROR_NOT_SUPPORTED || share::classify(networkError, true) != share::Problem::Other)
        return 11;
    unc::DiskProbe probe;
    unsigned long code = 2;
    probe.stat = [&](auto, bool*, std::int64_t*, std::uint64_t*, std::uint64_t*) { return code; };
    if (!unc::probePath(L"/missing", probe).gone)
        return 8;
    code = 5;
    auto result = unc::probePath(L"/denied", probe);
    if (result.found || result.gone || result.createdTicks || result.writtenTicks)
        return 9;
    qInfo("Core-only link, request completion, rules, disk probe and 21 code pages passed");
}
