#include "Desktop.h"
#include "IndexTools.h"
#include "McpTools.h"
#include "ContentIndex.h"
#include "ContentIndexer.h"
#include "ContentIo.h"
#include "DocExtractor.h"
#include "Documents.h"
#include "FileText.h"
#include "FileIndex.h"
#include <QThreadPool>
#include <QJsonDocument>

using namespace Qt::StringLiterals;
namespace ws {
void appendSwitchPlaces(PlaceList& own,const QString& language,bool power)
{
    QFile file(u":/winshun/places.txt"_s);
    if (!file.open(QIODevice::ReadOnly)) {qWarning("Cannot read switch metadata");return;}
    PlaceList entries;
    auto words=QString::fromUtf8(file.readAll());
    words+=u"\n[power-screen-off]\nname = 关闭屏幕 | Turn screen off\nopen = winshun:power/screen-off\nkeywords = 息屏; 关屏; screen off\n"_s;
    applyPlaceExtras(entries,words,language.startsWith(u"zh"));
    static const QHash<QString,QString> pages{{u"theme"_s,u"kcm_lookandfeel"_s},{u"volume"_s,u"kcm_pulseaudio"_s},
        {u"bluetooth"_s,u"kcm_bluetooth"_s},{u"wlan"_s,u"kcm_networkmanagement"_s},{u"keep-awake"_s,u"kcm_powerdevilprofilesconfig"_s}};
    for (auto& entry : entries) {
        if (entry.switchId.isEmpty()) {
            if (!power || !isPowerCommand(entry.command)) continue;
        } else {
            if (entry.switchId==u"file-extensions") continue;
            entry.command=pages.contains(entry.switchId) ? u"systemsettings "_s+pages.value(entry.switchId) : u"file:///"_s;
        }
        entry.icon=entry.switchId.isEmpty()?u"system-shutdown"_s:u"preferences-system"_s;
        entry.prepare();
        own.push_back(std::move(entry));
    }
}

namespace {
using mcp::ToolResult;
#include "toolLimits.inc"
#include "toolArgs.inc"
constexpr qint64 kAnswerBudget=qint64{15}<<20;
#include "toolBudget.inc"

struct Call {
    QJsonObject arguments;
    bool cli=false;
    struct Limits { int textChars=4000000; };
    Limits limits() const {return {};}
};
ToolResult failure(const QString& text) {return {{},true,text};}
ToolResult notFound(const QString& text) {return failure(text);}
struct AsideContext {
    std::atomic_bool& stop;
    bool stopped() const {return stop.load();}
    bool sees(const QString& path) const {return path.startsWith(u'/') && !path.contains(QChar::Null);}
    bool canRead(const QString& path) const {return ::access(posix::native(path),R_OK)==0;}
};
bool excludedIndexPath(const std::shared_ptr<const Crawler>& rules,const QString& path) {return rules->isExcludedPath(path.toStdWString());}
using AsideWork=std::function<ToolResult(AsideContext&)>;
class ToolHost {
    struct {IndexService* index;} m_services;
    const Settings& m_policy;
    std::shared_ptr<const Crawler> m_excluded;
    AsideContext aside;
    ToolResult answer;
    void finish(const std::shared_ptr<Call>&,ToolResult value) {answer=std::move(value);}
    void runAside(const std::shared_ptr<Call>& c,AsideWork work) {finish(c,work(aside));}
    void listDocuments(const std::shared_ptr<Call>&);
    void listFiles(const std::shared_ptr<Call>&);
    void indexStatus(const std::shared_ptr<Call>& call,qint64 idle)
    {
        auto* service=m_services.index;
#include "toolStatus.inc"
        finish(call,{{{u"running"_s,true},{u"index"_s,index},{u"content_index"_s,content},{u"user_idle_seconds"_s,idle}}});
    }
    void readFileText(const std::shared_ptr<Call>& call)
    {
        Args args(call->arguments);
#include "toolTextArgs.inc"
        const auto path=given;
        if (!aside.sees(path) || excludedIndexPath(m_excluded,path)) return finish(call,failure(u"File outside the index"_s));
        auto index=m_services.index->index();
        const auto final=path.toStdWString();
        {
            auto lock=index->readLock();
            const auto id=index->findPath(final);
            if (id==kNoEntry || index->path(id)!=path || index->scan(id).isDir() || index->scan(id).isDeleted())
                return finish(call,failure(u"File outside the index"_s));
        }
        posix::Fd fd(posix::openRegular(posix::native(path)));
        if (fd.fd<0 || QFileInfo(u"/proc/self/fd/%1"_s.arg(fd.fd)).canonicalFilePath()!=path)
            return finish(call,failure(u"Cannot read indexed file"_s));
        DocExtractor extractor(1,DocExtractor::Priority::Normal);
        filetext::Sources sources{index,m_services.index->contentIndex(),&extractor};
        auto read=filetext::read(posix::handle(fd.fd),final,sources,m_policy.contentSizeLimits().of(final),[this]{return aside.stopped();});
        const bool cli=false;
        answer=[&]()->ToolResult {
#include "toolTextResult.inc"
        }();
    }
public:
    ToolHost(IndexService* index,const Settings& settings,std::atomic_bool& stop)
        : m_services{index},m_policy(settings),m_excluded(std::make_shared<Crawler>(settings.crawlRules())),aside{stop} {}
    ToolResult run(const QString& name,const QJsonObject& args,qint64 idle)
    {
        auto call=std::make_shared<Call>(Call{args});
        if (name==u"index_status") indexStatus(call,idle);
        else if (!m_services.index->index()) return failure(u"The index is not ready"_s);
        else if (name==u"list_documents") listDocuments(call);
        else if (name==u"list_files") listFiles(call);
        else if (name==u"read_file_text") readFileText(call);
        else return failure(u"Unknown index tool"_s);
        return answer;
    }
};
#include "linuxListing.inc"

class Queries final : public QObject {
public:
    using QObject::QObject;
    QThreadPool pool;
    QHash<quint64,std::shared_ptr<std::atomic_bool>> jobs;
    ~Queries() override {
        for (const auto& cancel : std::as_const(jobs)) cancel->store(true);
        pool.clear();
        pool.waitForDone();
    }
};
}
plugin::ToolBridge indexTools(plugin::Host* host,IndexService* index,std::function<Settings()> settings)
{
    auto* queries=new Queries(host);
    queries->pool.setMaxThreadCount(2);
    plugin::ToolBridge bridge;
    bridge.known=[](const QString& name) {
        using Known=mcp::ToolHost::Known;
        return name==u"index_status" || name==u"list_files" || name==u"read_file_text" || name==u"list_documents" ? Known::Yes : Known::No;
    };
    bridge.cancel=[queries](quint64 id){if(auto job=queries->jobs.take(id)) job->store(true);};
    bridge.call=[queries,index,settings](quint64 id,const QString&,const QString& name,const QJsonObject& args,auto done) {
        if (queries->jobs.size()>=32) { done(failure(u"Index request queue is full"_s));return; }
        auto stop=std::make_shared<std::atomic_bool>(false);
        queries->jobs.insert(id,stop);
        auto since=qApp->property("desktopIdleSince").toULongLong();
        qint64 idle=since ? (steadyMs()-since)/1000 : 0;
        queries->pool.start([=,prefs=settings()]{
            if (*stop) return;
            ToolResult result;
            try {result=ToolHost(index,prefs,*stop).run(name,args,idle);}
            catch (...) {result=failure(u"Index lookup failed"_s);}
            QMetaObject::invokeMethod(queries,[=]{if(queries->jobs.remove(id) && !*stop) done(result);},Qt::QueuedConnection);
        });
    };
    return bridge;
}
}
