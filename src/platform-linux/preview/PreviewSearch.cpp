#include "PreviewSearch.h"
#include "NameSearch.h"
#include "Settings.h"
#include "Wtf8.h"
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QThread>

using namespace ws;
using namespace Qt::StringLiterals;

PreviewSearch::Data::Data() : history(Settings::profile() + u"/recent.json"_s)
{
    apps.setApps(std::make_shared<AppList>());
    places.setPlaces(std::make_shared<PlaceList>());
    auto index = service.index();
    const auto root = index->addRoot("/home/demo/文档");
    for (auto name : {"项目计划", "季度项目总结.pdf", "项目进度表.xlsx", "项目管理手册.docx", "项目会议纪要.txt", "预算表.xlsx"})
        index->add(root, name, std::string_view(name) == "项目计划" ? EntryFlag::Directory : 0);
    service.start();
}

PreviewSearch::PreviewSearch() : PreviewSearch(std::make_unique<Data>()) {}

PreviewSearch::PreviewSearch(std::unique_ptr<Data> data)
    : SearchEngine(&data->service, &data->apps, &data->places)
    , m_data(std::move(data))
    , launcher(&m_data->service, &m_data->apps, &m_data->places, this, &m_data->history)
{
    launcher.setWebFallback(false);
    launcher.setWebSuggestions(false);
}

SearchResults PreviewSearch::find(const Request& request)
{
    if (request.text.isEmpty() || request.scope == ws::Scope::Content)
        return {};
    auto index = m_data->service.index();
    const auto lock = index->readLock();
    const auto parsed = parseQuery(request.text);
    NameSearchOptions options;
    options.foldersOnly = request.scope == ws::Scope::Folders;
    const auto found = searchNames(*index, NameMatcher(parsed), options, m_data->workers, [] { return false; });
    SearchResults rows;
    for (const auto& hit : found.hits) {
        const QString name = wtf8::toQString(index->name(hit.id));
        rows.append({.name = name, .path = u"/home/demo/文档/"_s + name, .isDir = index->scan(hit.id).isDir(),
                     .modified = static_cast<std::uint32_t>(QDate::currentDate().addDays(-rows.size()).startOfDay().addSecs(11 * 3600 + 5 * 60).toSecsSinceEpoch())});
    }
    return rows;
}

bool PreviewSearch::verify(bool testActions)
{
    const auto check = [this, testActions](Launcher::Scope scope, const QString& query, int expected) {
        launcher.chooseScope(scope);
        launcher.setQuery(query);
        QDeadlineTimer limit(3000);
        do {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            if (!launcher.searching())
                break;
            QThread::msleep(2);
        } while (!limit.hasExpired());
        qInfo() << "Search scope, expected, rows, pending" << scope << expected << launcher.results()->count() << launcher.searching();
        if (testActions && scope == Launcher::Files && expected == 1) {
            for (auto action : {Launcher::CopyItem, Launcher::CopyPath, Launcher::CopyName, Launcher::CutItem}) {
                launcher.trigger(0, action);
                if (!launcher.statusText().contains(u"暂不支持")) {
                    qCritical() << "Missing rejection for offscreen clipboard action" << action;
                    return false;
                }
            }
        }
        return !launcher.searching() && launcher.results()->count() == expected;
    };
    auto memory = m_data->service.index()->memoryUse();
    qInfo() << "Mapped bytes" << memory.mappedFiles;
    return memory.mappedFiles && !memory.mappingFailures
        && check(Launcher::All, u"项目"_s, 5) && check(Launcher::Files, u"预算"_s, 1)
        && check(Launcher::Content, u"预算"_s, 0) && check(Launcher::Folders, u"项目"_s, 1)
        && check(Launcher::All, u"xiangmu"_s, 5) && check(Launcher::All, {}, 0);
}
