#include "ReadHandle.h"
#include "ContentIndexer.h"
#include "ContentIo.h"
#include "DiagnosticLog.h"
#include "Documents.h"
#include "HiddenFolders.h"
#include "TextUtil.h"
#include "Unc.h"
#include "UnderFolder.h"
#include "Unsupported.h"
#include "Wtf8.h"

#include <QCryptographicHash>
#include <QDir>
#include <map>
#include <QScopeGuard>
#include <QStandardPaths>
#include <sys/resource.h>

namespace ws {
using namespace std::chrono_literals;
using namespace Qt::StringLiterals;

std::vector<std::wstring> win32::userFolders()
{
    std::vector<std::wstring> paths;
    for (auto folder : {QStandardPaths::DesktopLocation, QStandardPaths::DocumentsLocation,
             QStandardPaths::DownloadLocation, QStandardPaths::PicturesLocation, QStandardPaths::HomeLocation})
        paths.push_back(QStandardPaths::writableLocation(folder).toStdWString());
    return paths;
}

namespace posix {
static std::atomic<std::shared_ptr<IdleProbe>> idle;
void setIdleProbe(IdleProbe probe)
{
    idle.store(probe ? std::make_shared<IdleProbe>(std::move(probe)) : nullptr);
}
bool idleAvailable() { return idle.load() || qEnvironmentVariableIsSet("LINUXSHUN_USER"); }
}
bool win32::userAway(std::chrono::milliseconds quiet)
{
    if (const auto probe = posix::idle.load()) return (*probe)(quiet);
    return qgetenv("LINUXSHUN_USER") == "away";
}
namespace posix {
std::optional<QByteArray> hashDocument(const std::wstring& path, std::uint32_t stamp, const std::function<bool()>& cancelled)
{
    posix::Input file(path, cancelled);
    struct stat st {};
    if (file.fd < 0 || !file.stat(st, cancelled) || posix::stamp(st) != stamp) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    thread_local std::array<char, 65536> buffer;
    while (!cancelled()) {
        const auto count = file.read(buffer.data(), buffer.size(), cancelled);
        if (count < 0) return {};
        if (!count) {
            if (!file.stat(st, cancelled) || posix::stamp(st) != stamp) return {};
            return hash.result();
        }
        hash.addData(QByteArrayView(buffer.data(), count));
    }
    return {};
}

constexpr auto kChunkBytes = ContentScanner::kChunkBytes;
ContentIndexer::Scanned readLocal(std::wstring_view path, std::int64_t limit, const std::function<bool()>& cancelled,
    DocExtractor* extractor, const ContentScanner* scanner)
{
    using Outcome = ContentIndexer::Outcome;
    ContentIndexer::Scanned out;
    auto& text = out.text;
    posix::Input file(path, cancelled);
    struct stat st {};
    if (file.fd < 0 || !file.stat(st, cancelled)) {
        text.error = errno;
        return out;
    }
    if (cancelled && cancelled()) return {};
    if (!st.st_size || (limit > 0 && st.st_size > limit)) {
        text.large = st.st_size > 0;
        text.outcome = Outcome::Empty;
    } else if (!scanner && isDocumentPath(path)) {
        text = ContentIndexer::extractDocument(posix::handle(file.fd), st.st_size, extractor, cancelled);
    } else {
        std::optional<grams::Collector> grams;
        std::int64_t remaining = st.st_size;
        const auto pull = [&](char* dst, std::size_t capacity) -> std::size_t {
            const auto want = std::min<std::size_t>(remaining, capacity);
            std::size_t got = 0;
            while (got < want) {
                if (cancelled && cancelled()) return 0;
                const auto n = file.read(dst + got, want - got, cancelled);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) {
                    text.error = n < 0 ? errno : EIO;
                    return 0;
                }
                got += n;
            }
            std::size_t bom = 0;
            if (!grams)
                grams.emplace(ContentScanner::detect({dst, got}, &bom), ContentScanner::legacyCodePage());
            grams->feed(dst + bom, got - bom);
            remaining -= got;
            return got;
        };
        if (scanner)
            out.match = scanner->scan(pull, kChunkBytes, cancelled);
        thread_local std::vector<char> scratch(kChunkBytes);
        while (remaining && !text.error && pull(scratch.data(), scratch.size())) {}
        if (remaining || !grams)
            return out;
        text.keys = grams->finish();
        text.outcome = Outcome::Indexed;
    }
    struct stat after {};
    if (!file.stat(after, cancelled) || posix::stamp(st) != posix::stamp(after))
        return {};
    text.stamp = posix::stamp(st);
    text.bytes = st.st_size;
    text.written = (st.st_mtim.tv_sec + 11644473600LL) * 10000000LL + st.st_mtim.tv_nsec / 100;
    return out;
}
}

}
