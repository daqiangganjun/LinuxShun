#include "AppCatalog.h"
#include "ContentIndex.h"
#include "Crawler.h"
#include "DocExtractor.h"
#include "Documents.h"
#include "IndexFolder.h"
#include "SearchEngine.h"
#include "SystemCatalog.h"
#include "Unc.h"
#include "Win32Util.h"
#include "Unsupported.h"

#include <QDir>
#include <QRegularExpression>
#include <QStorageInfo>

using namespace Qt::StringLiterals;
namespace ws {

bool win32::equalsIgnoreCase(std::wstring_view a, std::wstring_view b) noexcept
{
    return QString::fromWCharArray(a.data(), a.size()).compare(QString::fromWCharArray(b.data(), b.size()), Qt::CaseInsensitive) == 0;
}

std::wstring win32::expandEnvironment(std::wstring_view text)
{
    QString path = QString::fromWCharArray(text.data(), text.size());
    static const QRegularExpression var(u"%([A-Za-z_][A-Za-z0-9_]*)%"_s);
    auto matches = var.globalMatch(path);
    while (matches.hasNext()) {
        const auto match = matches.next();
        const QByteArray key = match.captured(1).toLatin1();
        if (qEnvironmentVariableIsSet(key.constData()))
            path.replace(match.captured(), qEnvironmentVariable(key.constData()));
    }
    return path.toStdWString();
}

std::wstring unc::fromMappedDrive(std::wstring_view)
{
    unsupported("unc::fromMappedDrive");
    return {};
}

std::vector<unc::Known> unc::knownShares()
{
    unsupported("unc::knownShares");
    return {};
}

unc::DiskProbe unc::DiskProbe::windows()
{
    unsupported("unc::DiskProbe::windows");
    return {};
}

unc::PathProbeResult unc::probePath(std::wstring_view path, const DiskProbe&)
{
    const QFileInfo file(QString::fromWCharArray(path.data(), path.size()));
    return {.found = file.exists(), .isDir = file.isDir(), .size = file.size(),
            .writtenTicks = static_cast<std::uint64_t>(file.lastModified().toMSecsSinceEpoch() + 11644473600000LL) * 10000,
            .createdTicks = static_cast<std::uint64_t>(file.birthTime().toMSecsSinceEpoch() + 11644473600000LL) * 10000};
}

bool indexfolder::onlyIndexFiles(const QString&)
{
    unsupported("indexfolder::onlyIndexFiles");
    return false;
}

constexpr QStringView appPrefix = u"shell:AppsFolder\\";
constexpr QStringView placePrefix = u"winshun-place:";
QString AppInfo::launchPath() const { return portable ? id : appPrefix + id; }
bool isAppLaunchPath(QStringView path) noexcept { return path.startsWith(appPrefix, Qt::CaseInsensitive); }
QString appIdOf(QStringView path) { return isAppLaunchPath(path) ? path.mid(appPrefix.size()).toString() : QString(); }
QString cleanAppName(QStringView name) { return name.toString().simplified().left(kMaxAppNameLength); }
QString placePath(const QString& key) { return placePrefix + key; }
bool isPlacePath(QStringView path) noexcept { return path.startsWith(placePrefix); }
QString placeKeyOf(QStringView path) { return isPlacePath(path) ? path.mid(placePrefix.size()).toString() : QString(); }

AppCatalog::AppCatalog(QObject* parent)
    : QObject(parent), m_apps(std::make_shared<AppList>()), m_programs(m_apps)
{
    unsupported("AppCatalog::AppCatalog");
}
AppCatalog::~AppCatalog() = default;
std::shared_ptr<const AppList> AppCatalog::apps() const { return m_apps; }
std::shared_ptr<const AppList> AppCatalog::programs() const { return m_programs; }

SystemCatalog::SystemCatalog(QObject* parent) : QObject(parent), m_places(std::make_shared<PlaceList>())
{
    unsupported("SystemCatalog::SystemCatalog");
}
SystemCatalog::~SystemCatalog() = default;
std::shared_ptr<const PlaceList> SystemCatalog::places() const { return m_places; }

class RecentOnDisk {};
SearchEngine::SearchEngine(IndexService* index, AppCatalog* apps, SystemCatalog* places, QObject* parent)
    : QObject(parent), m_index(index), m_apps(apps), m_places(places), m_slowReads(0)
{
    unsupported("SearchEngine::SearchEngine");
}
SearchEngine::~SearchEngine() = default;
Crawler::Crawler(CrawlRules rules) : m_rules(std::move(rules)) { unsupported("Crawler::Crawler"); }
struct DocExtractor::Process {};
DocExtractor::DocExtractor(int maximum, Priority priority, std::uint64_t alone)
    : m_max(maximum), m_priority(priority), m_codePage(CP_UTF8), m_alone(alone)
{
    unsupported("DocExtractor::DocExtractor");
}
DocExtractor::~DocExtractor() = default;

ContentSizeLimits::Kind ContentSizeLimits::kindOf(std::string_view extension) noexcept
{
    const auto ext = QString::fromLatin1(extension.data(), extension.size()).toLower().toLatin1();
    if (isDocumentExtension(ext.toStdString()))
        return Document;
    const auto mime = QByteArray(" ") + ext + " ";
    if (QByteArrayView(" html htm json jsonl plist sql svg xml xhtml xsd ").contains(mime))
        return Data;
    if (QByteArrayView(" c cc cpp cs css go h hpp java js kt php py qml rs sh ts ").contains(mime))
        return Code;
    return Text;
}

std::int64_t ContentSizeLimits::of(std::wstring_view path) const noexcept
{
    auto suffix = QFileInfo(QString::fromWCharArray(path.data(), path.size())).suffix().toLatin1();
    return bytes[kindOf(suffix.toStdString())];
}
} // namespace ws
