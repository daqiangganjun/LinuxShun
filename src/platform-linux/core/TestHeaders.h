#pragma once
#include "AppCatalog.h"
#include "ContentDetails.h"
#include "ContentIndexer.h"
#include "ContentReport.h"
#include "DiagnosticLog.h"
#include "Documents.h"
#include "Favorites.h"
#include "FileText.h"
#include "FolderSize.h"
#include "FuzzyMatch.h"
#include "History.h"
#include "IndexFolder.h"
#include "IndexService.h"
#include "KeyChord.h"
#include "NameSearch.h"
#include "PathText.h"
#include "Pinyin.h"
#include "PosixPath.h"
#include "Query.h"
#include "QueryHistory.h"
#include "SaveDue.h"
#include "SearchAccel.h"
#include "SearchEngine.h"
#include "Snapshot.h"
#include "SystemCatalog.h"
#include "TextUtil.h"
#include "Wtf8.h"
#include "miniz.h"
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStringEncoder>
#include <QTemporaryDir>
#include <QTest>
#include <QXmlStreamReader>
#include <numeric>
#include <random>
#include <set>
#include <sys/file.h>

using namespace ws;
using namespace Qt::StringLiterals;
namespace cd = ws::contentdetails;
#ifdef TEST_EXTRACT
#include "ExcelDate.h"
#include "Extract.h"
#include "Render.h"
#include "Writer.h"
#include "Xml.h"
#endif

namespace {
#include "scannerReader.inc"
QByteArray encode(const QString& text, unsigned page)
{
    auto codec = "CP" + QByteArray::number(page);
    return QStringEncoder(codec.constData())(text);
}
#include "scannerData.inc"
#include "sampleTree.inc"
#include "favoriteData.inc"
#ifdef TEST_EXTRACT
#include "extractData.inc"
#endif

class FileHold {
    posix::Fd fd;
public:
    explicit FileHold(const QString& path) : fd(posix::openRegular(posix::native(path))) {}
    bool held() const { return flock(fd.fd, LOCK_EX | LOCK_NB) == 0; }
    void let() { flock(fd.fd, LOCK_UN); }
};
}

constexpr unsigned long FILE_ATTRIBUTE_DIRECTORY = 16, FILE_ATTRIBUTE_REPARSE_POINT = 1024;
inline bool fileBacked(const void* address, std::size_t size)
{
    QFile maps(QStringLiteral("/proc/self/maps"));
    if (!maps.open(QIODevice::ReadOnly)) return false;
    const auto first = reinterpret_cast<uintptr_t>(address);
    for (const auto& line : maps.readAll().split('\n')) {
        unsigned long lo, hi, inode;
        char mode[5];
        if (sscanf(line.constData(), "%lx-%lx %4s %*x %*s %lu", &lo, &hi, mode, &inode) == 4 &&
            lo <= first && first + size <= hi && mode[3] == 's' && inode)
            return true;
    }
    return false;
}

#include "QueuedResults.h"

#ifdef TEST_NETWORK
#include "RemoteContent.h"
#include "RemoteFs.h"
#include "ShareIndexer.h"
#include "ShareLister.h"
#include "ShareReach.h"
#include "Unc.h"
#include "WebDav.h"
#include <QElapsedTimer>
#include <atomic>
#include <mutex>
#include <thread>
#include <winsock2.h>
#define closesocket(s) winsock::close(s)
using namespace std::chrono_literals;
constexpr unsigned long ERROR_FILE_TOO_LARGE = net::kFileTooLarge, ERROR_INVALID_DATA = 13;
namespace {
#include "netFixtures.inc"
namespace {
#include "smbFixture.inc"
#endif

#ifdef TEST_WALKED
#include "localTree.inc"
#include "localOptions.inc"
#include "localStatus.inc"
#endif
