#include "DesktopSearch.h"
#include "IndexService.h"
#include "SearchEngine.h"
#include "Query.h"
#include "NameSearch.h"
#include "WorkerPool.h"
#include "Wtf8.h"
#include "../core/SearchSource.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QFileInfo>
#include <QDir>
#include <QThreadPool>
#include <QPointer>
#include <QReadWriteLock>
#include <QLocale>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
class DesktopEngine final : public SearchEngine, public SearchSource {
public:
    DesktopEngine(IndexService* index, AppCatalog* apps, SystemCatalog* places)
        : SearchEngine(index, apps, places), m_files(index), m_programs(apps) {}
    SearchResults find(const Request& request) override
    {
        if (request.scope == Scope::Content) return {};
        SearchResults rows;
        const auto parsed = parseQuery(request.text, request.regex);
        const NameMatcher matcher(parsed, request.fuzzyMode == FuzzyMode::On);
        if (request.apps && request.scope == Scope::All) {
            const auto apps = m_programs->apps();
            if (request.text.trimmed().isEmpty()) {
                for (const auto& path : request.history) {
                    auto id = appIdOf(path);
                    for (const auto& app : *apps) if (app.id == id) rows.append(desktopResult(app));
                    if (rows.size() >= request.recentItems) break;
                }
            } else {
                for (const auto& hit : desktopMatches(*apps, matcher)) {
                    auto row = desktopResult(apps->at(hit.index));
                    row.score = hit.score;
                    rows.append(std::move(row));
                    if (rows.size() >= request.limit) break;
                }
            }
        }
        if (auto files = m_files->index(); files && files->liveCount() && !request.text.isEmpty()) {
            const auto lock = files->readLock();
            NameSearchOptions options;
            options.foldersOnly = request.scope == Scope::Folders;
            options.filter = request.filter;
            options.limit = request.limit;
            for (const auto& hit : searchNames(*files, matcher, options, m_workers, [] { return false; }).hits) {
                rows.append({.name = wtf8::toQString(files->name(hit.id)), .path = files->path(hit.id),
                    .isDir = files->scan(hit.id).isDir(), .modified = hit.modified});
            }
        }
        return rows;
    }
private:
    IndexService* m_files;
    AppCatalog* m_programs;
    WorkerPool m_workers {2};
};
}

std::unique_ptr<SearchEngine> desktopEngine(IndexService* files, AppCatalog* apps, SystemCatalog* places)
{
    return std::make_unique<DesktopEngine>(files, apps, places);
}

std::vector<AppHit> desktopMatches(const AppList& apps, const NameMatcher& matcher)
{
    std::vector<AppHit> matches;
    for (std::size_t i = 0; i < apps.size(); ++i) {
        const auto& app = apps[i];
        int score = std::max(matcher.matchName(app.nameUtf8), matcher.matchName(app.program));
        for (const auto& other : app.otherNamesUtf8) score = std::max(score, matcher.matchName(other));
        if (score >= 0) matches.push_back({.index = i, .score = score});
    }
    std::stable_sort(matches.begin(), matches.end(), [](auto a, auto b) { return a.score > b.score; });
    return matches;
}

SearchResult desktopResult(const AppInfo& app)
{
    SearchResult row;
    row.name = app.name;
    row.path = app.launchPath();
    row.target = app.target;
    row.app = AppKind::Desktop;
    return row;
}
}
