#include <QDirIterator>
#include <QAbstractEventDispatcher>
#include <QEventLoop>
#include <QTimer>
#include <chrono>
#include <fcntl.h>
#include <unistd.h>
#include "IndexService.h"
#include "NameSearch.h"
#include "SearchEngine.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <sys/resource.h>
#include <malloc.h>

using namespace Qt::StringLiterals;
using namespace ws;

namespace {
constexpr int groups = 1000, width = 500;
constexpr std::size_t expected = groups * (width + 1) + 1;
double percentile(std::vector<double> times, int p)
{
    std::ranges::sort(times);
    return times.at((times.size() * p + 99) / 100 - 1);
}
bool indexed(IndexService& service, const std::wstring& path)
{
    const auto data = service.index();
    auto lock = data->readLock();
    return data->findPath(path) != kNoEntry;
}
}

using namespace std::chrono_literals;
static bool waitFor(const std::function<bool()>& ready)
{
    auto until = std::chrono::steady_clock::now() + 60s;
    while (!ready()) {
        QCoreApplication::processEvents();
        if (std::chrono::steady_clock::now() >= until) return false;
        QThread::msleep(1);
    }
    return true;
}

static int stress(QByteArrayView mode, const QString& root, const QString& cache)
{
    const bool text = mode == "--text";
    if (text) {
        for (int i = 0; i < 10000; ++i) {
            QFile file(root + u"/test-%1.txt"_s.arg(i));
            const auto line = "searchable sample " + QByteArray::number(i);
            if (!file.open(QIODevice::NewOnly | QIODevice::WriteOnly) || file.write(line) != line.size()) return 21;
        }
    }
    IndexService::Options options;
    options.folders = std::vector {root.toStdWString()};
    options.content.enabled = text;
    options.content.extensions = {u"txt"_s};
    IndexService service(cache, options);
    QElapsedTimer clock;
    clock.start();
    service.start();
    if (!waitFor([&] { return !service.isRefreshing() && service.state() == IndexService::State::Ready; })) return 22;
    const auto scan = clock.elapsed();
    if (text) {
        if (!waitFor([&] { return service.contentIndex()->stats().documents == 10000 && !service.readingContent(); })) return 23;
        auto elapsed = clock.elapsed();
        auto lookup = service.contentIndex()->lookup(u"searchable"_s);
        const auto hits = std::ranges::count_if(lookup.known, [](auto id) { return id & ContentIndex::Lookup::kMatch; });
        qInfo("10000 documents: first scan %lld ms, total %lld ms, matches %lld", scan, elapsed, qlonglong(hits));
        return hits == 10000 ? 0 : 24;
    }
    if (mode == "--idle") {
        QEventLoop loop;
        QTimer::singleShot(3s, &loop, &QEventLoop::quit);
        loop.exec();
        int wakes = 0;
        QObject::connect(QAbstractEventDispatcher::instance(), &QAbstractEventDispatcher::awake, &loop, [&]{ ++wakes; });
        rusage before {}, after {};
        getrusage(RUSAGE_SELF, &before);
        clock.restart();
        QTimer::singleShot(60s, Qt::PreciseTimer, &loop, &QEventLoop::quit);
        loop.exec();
        getrusage(RUSAGE_SELF, &after);
        auto cpu = [](timeval t) { return t.tv_sec * 1000000LL + t.tv_usec; };
        qInfo("Idle %lld ms, process CPU %lld us, event loop wakeups %d, voluntary switches %ld, involuntary %ld",
            clock.elapsed(), cpu(after.ru_utime)+cpu(after.ru_stime)-cpu(before.ru_utime)-cpu(before.ru_stime),
            wakes, after.ru_nvcsw-before.ru_nvcsw, after.ru_nivcsw-before.ru_nivcsw);
        return 0;
    }
    const auto base = QFile::encodeName(root) + '/';
    std::size_t peak = 0, previous = 0, compactions = 0;
    for (int round = 0; round < 400; ++round) {
        QList<QByteArray> names;
        for (int j = 0; j < 500; ++j) {
            names.append(base + "temporary-" + QByteArray::number(500 * round + j));
            int fd = open(names.back(), O_CREAT | O_EXCL | O_WRONLY, 0600);
            if (fd < 0) return 25;
            close(fd);
        }
        if (!waitFor([&] { return service.itemCount() == 501; })) return 26;
        for (auto& path : names) {
            if (::rename(path, path+".new")) return 27;
            path += ".new";
        }
        const auto last = QString::fromUtf8(names.back()).toStdWString();
        if (!waitFor([&] { return indexed(service, last); })) return 28;
        for (const auto& path : names)
            if (::unlink(path)) return 29;
        if (!waitFor([&] { return service.itemCount() == 1; })) return 30;
        auto idx = service.index();
        const auto lock = idx->readLock();
        const auto m = idx->memoryUse();
        const auto allocated = m.privateChunks + m.mappedFiles + m.childTables;
        peak = std::max(peak, allocated);
        if (idx->slotCount() < previous) ++compactions;
        previous = idx->slotCount();
        if (previous > 67000 || allocated > 64u*1024*1024) return 31;
        if ((round+1) % 50 == 0) {
            QFile status(u"/proc/self/status"_s);
            if (!status.open(QIODevice::ReadOnly)) return 33;
            const auto memory = status.readAll();
            const auto rss = memory.mid(memory.indexOf("VmRSS:")).split('\n').first().simplified();
            qInfo("Cycles %d, live %zu, slots %zu, bytes %zu, peak %zu, compactions %zu, %s", (round+1)*500,
                idx->liveCount(), previous, allocated, peak, compactions, rss.constData());
        }
    }
    return compactions >= 200000 / 65536 && service.folderStatuses().front().overflows == 0 ? 0 : 32;
}

namespace {
void spin(std::chrono::milliseconds time)
{
    QEventLoop loop;
    QTimer::singleShot(time, &loop, &QEventLoop::quit);
    loop.exec();
}

double cpuSeconds()
{
    rusage u {};
    getrusage(RUSAGE_SELF, &u);
    return u.ru_utime.tv_sec + u.ru_stime.tv_sec + (u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6;
}

qlonglong procKiB(const char* file, QByteArrayView key)
{
    QFile f(QString::fromLatin1(file));
    if (!f.open(QIODevice::ReadOnly)) return -1;
    for (const auto& line : f.readAll().split('\n'))
        if (line.startsWith(key)) return line.mid(key.size()).simplified().split(' ').front().toLongLong();
    return -1;
}

void report(const char* stage, const IndexService& service)
{
    if (const auto to = qEnvironmentVariable("BENCH_SMAPS"); !to.isEmpty()) {
        QFile in(u"/proc/self/smaps"_s), out(to + u'.' + QLatin1StringView(stage));
        if (in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly)) out.write(in.readAll());
    }
    FileIndex::MemoryUse use;
    std::size_t live = 0, total = 0;
    {
        const auto index = service.index();
        const auto lock = index->readLock();
        use = index->memoryUse();
        live = index->liveCount();
        total = index->slotCount();
    }
    const auto heap = mallinfo2();
    qInfo("[%s] RSS %lld MiB, PSS %lld MiB, heap used %zu MiB, heap free %zu MiB, live %zu, dead %zu, threads %lld", stage,
        procKiB("/proc/self/smaps_rollup", "Rss:") >> 10, procKiB("/proc/self/smaps_rollup", "Pss:") >> 10,
        (heap.uordblks + heap.hblkhd) >> 20, heap.fordblks >> 20, live, total - live, procKiB("/proc/self/status", "Threads:"));
    qInfo("[%s] index KiB: entries %zu, times %zu, sizes %zu, names %zu, childTables %zu, mappedFiles %zu", stage,
        use.entries >> 10, use.times >> 10, use.sizes >> 10, use.names >> 10, use.childTables >> 10, use.mappedFiles);
}

// Memory of the index over a tree made beforehand: scanned, idle, then churned
// (files created and removed again in batches) and idle once more.
int memory(const QString& tree, const QString& cache, int churn)
{
    IndexService::Options options;
    options.folders = std::vector {tree.toStdWString()};
    options.content.enabled = false;
    QElapsedTimer clock;
    clock.start();
    IndexService service(cache, options);
    service.start();
    while (service.isRefreshing() || service.state() != IndexService::State::Ready) spin(20ms);
    qInfo("Scan %lld ms, CPU %.2f s, watching %d", clock.elapsed(), cpuSeconds(),
        int(service.folderStatuses().front().watching));
    report("scanned", service);
    spin(25s);
    report("idle", service);
    if (!churn) return 0;
    const auto base = service.itemCount();
    const auto verified = service.folderStatuses().front().lastVerified;
    const auto began = cpuSeconds();
    clock.restart();
    const auto dirs = QDir(tree).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    std::vector<QByteArray> names;
    for (int i = 0; i < churn; ++i)
        names.push_back(QFile::encodeName(tree + u'/' + dirs[i / 200 % dirs.size()] + u"/build-output-object-%1.tmp"_s.arg(i)));
    for (std::size_t at = 0; at < names.size(); at += 20000) {
        const auto end = std::min(names.size(), at + 20000);
        for (auto i = at; i < end; ++i)
            if (const int fd = open(names[i], O_CREAT | O_EXCL | O_WRONLY, 0600); fd >= 0) close(fd);
            else return 2;
        spin(200ms);
    }
    while (service.itemCount() != base + names.size()) spin(100ms);
    report("added", service);
    for (std::size_t at = 0; at < names.size(); at += 20000) {
        const auto end = std::min(names.size(), at + 20000);
        for (auto i = at; i < end; ++i)
            if (unlink(names[i])) return 3;
        spin(200ms);
    }
    while (service.itemCount() != base) spin(100ms);
    qInfo("Churn %d files: %lld ms, process CPU %.2f s", churn, clock.elapsed(), cpuSeconds() - began);
    names = {};
    const auto status = service.folderStatuses().front();
    qInfo("Kernel queue overflows %llu, rewalked %d", static_cast<unsigned long long>(status.overflows), int(status.lastVerified != verified));
    report("churned", service);
    spin(25s);
    report("idle after churn", service);
    // Temporary files that are gone as soon as they are made, as a compiler's:
    // ~10k a second for 20 s. CPU of this process without the generator's.
    const auto threadCpu = [] {
        rusage u {};
        getrusage(RUSAGE_THREAD, &u);
        return u.ru_utime.tv_sec + u.ru_stime.tv_sec + (u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6;
    };
    const auto overflowed = service.folderStatuses().front().overflows;
    const auto flicker = cpuSeconds();
    double generator = 0;
    clock.restart();
    for (int round = 0; round < 400; ++round) {
        const auto before = threadCpu();
        for (int i = 0; i < 500; ++i) {
            const auto& name = QFile::encodeName(tree + u'/' + dirs[(round + i / 50) % dirs.size()] + u"/cc%1-%2.s"_s.arg(round).arg(i));
            if (const int fd = open(name, O_CREAT | O_EXCL | O_WRONLY, 0600); fd >= 0) close(fd);
            unlink(name);
        }
        generator += threadCpu() - before;
        spin(std::chrono::milliseconds(std::max<qint64>(0, (round + 1) * 50 - clock.elapsed())));
    }
    spin(8s);
    qInfo("Flicker 200000 files in %lld ms: CPU %.2f s, overflows %llu", clock.elapsed(), cpuSeconds() - flicker - generator,
        static_cast<unsigned long long>(service.folderStatuses().front().overflows - overflowed));
    return 0;
}
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    if ((argc == 4 || argc == 5) && QByteArrayView(argv[1]) == "--memory")
        return memory(QFile::decodeName(argv[2]), QFile::decodeName(argv[3]), argc == 5 ? atoi(argv[4]) : 0);
    const auto mode = argc == 2 ? QByteArrayView(argv[1]) : QByteArrayView{};
    if (mode != "--generate-500k" && mode != "--churn" && mode != "--idle" && mode != "--text") {
        qWarning("Usage: index_bench --generate-500k | --churn | --idle | --text");
        return 1;
    }
    const auto base = QFileInfo(qEnvironmentVariable("BENCH_DIR", QStringLiteral(INDEX_BENCH_DIR))).canonicalFilePath();
    if (!base.contains(u"/build/")) return 2;
    QTemporaryDir temp(base + u"/bench-XXXXXX"_s);
    temp.setAutoRemove(false);
    if (!temp.isValid() || !temp.path().startsWith(base + u"/bench-"_s)) return 3;
    qInfo("Synthetic data: %s", qPrintable(temp.path()));
    const auto root = temp.filePath(u"files"_s);
    if (!QDir().mkdir(root)) return 4;
    int result = 0;
    if (mode != "--generate-500k") {
        result = stress(mode, root, temp.filePath(u"index"_s));
    } else {
        const auto directory = [&](int i) { return root + u"/group-%1"_s.arg(i); };
        const auto name = [](int i, int j) {
            static const QStringList stems {u"年度报告"_s, u"project"_s, u"readme"_s, u"会议记录"_s, u"invoice"_s};
            static const QStringList types {u"txt"_s, u"cpp"_s, u"md"_s, u"pdf"_s, u"docx"_s};
            return u"%1-%2-%3.%4"_s.arg(stems[j%5]).arg(i).arg(j).arg(types[(j+i)%5]);
        };
        for (int i = 0; i < groups; ++i) {
            auto path = directory(i);
            if (!QDir().mkdir(path)) return 5;
            for (int j = 0; j < width; ++j) {
                QFile file(path + u'/' + name(i, j));
                if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return 6;
            }
        }

        IndexService::Options options;
        options.folders = std::vector{root.toStdWString()};
        options.content.enabled = false;
        IndexService service(temp.filePath(u"index"_s), options);
        QElapsedTimer clock;
        clock.start();
        service.start();
        while (service.isRefreshing() && clock.elapsed() < 120000)
            QThread::msleep(1);
        const auto ms = clock.elapsed();
        if (service.itemCount() != expected || !service.folderStatuses().front().watching) return 7;
        rusage usage {};
        getrusage(RUSAGE_SELF, &usage);
        qInfo("Files 500000, entries %zu, first scan %lld ms, peak RSS %ld KiB", service.itemCount(), ms, usage.ru_maxrss);
        if (!service.saveSnapshot()) return 8;
        {
            auto index = service.index();
            const auto lock = index->longReadLock();
            clock.restart();
            if (!warmSearchAccel(*index) || !index->hasSearchAccel()) return 9;
            qInfo("SearchAccel build %lld ms", clock.elapsed());
        }
        SearchEngine engine(&service);
        QSignalSpy ready(&engine, &SearchEngine::resultsReady);
        for (const auto& query : {u"project-42"_s, u"报告"_s, u"niandubaogao"_s, u"ext:cpp readme"_s, u"fz:prjct"_s}) {
            std::vector<double> timings;
            for (int i = 0; i < 32; ++i) {
                SearchEngine::Request request;
                request.scope = Scope::Files;
                request.text = query;
                request.limit = 50;
                ready.clear();
                clock.restart();
                const auto id = engine.submit(request);
                if (ready.isEmpty() && !ready.wait(5000)) return 10;
                const auto ms = clock.nsecsElapsed() / 1e6;
                if (ready.first()[0].toULongLong() != id || ready.first()[1].value<SearchResults>().empty()) {
                    qWarning("Missing result for %s", qPrintable(query));
                    return 11;
                }
                if (i >= 2) timings.push_back(ms);
            }
            qInfo("Query %s p50 %.3f ms p95 %.3f ms", qPrintable(query), percentile(timings,50), percentile(timings,95));
        }
        std::vector<double> latency;
        for (int i = 0; i < 50; ++i) {
            auto path = directory(i) + u"/created"_s;
            QFile file(path);
            const auto wide = path.toStdWString();
            clock.restart();
            if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return 12;
            file.close();
            while (!indexed(service, wide)) {
                if (clock.elapsed() > 5000) return 13;
                QThread::usleep(100);
            }
            latency.push_back(clock.nsecsElapsed() / 1e6);
            if (!file.remove()) return 14;
        }
        getrusage(RUSAGE_SELF, &usage);
        qInfo("Create p50 %.3f ms p95 %.3f ms, peak RSS after queries %ld KiB",
            percentile(latency,50), percentile(latency,95), usage.ru_maxrss);
        const auto log = QFile::encodeName(directory(0) + u"/active.log"_s);
        std::atomic<int> writes {};
        const auto began = std::chrono::steady_clock::now();
        std::jthread writing([&] {
            const int fd = open(log, O_CREAT | O_EXCL | O_WRONLY, 0600);
            if (fd < 0) return;
            for (int i = 0; i < 1000; ++i) {
                std::this_thread::sleep_until(began + i*10ms);
                if (write(fd, "x", 1) == 1) ++writes;
            }
            close(fd);
        });
        std::vector<double> busy;
        for (int i = 0; i < 200; ++i) {
            std::this_thread::sleep_until(began + i*50ms);
            SearchEngine::Request request;
            request.scope = Scope::Files;
            request.limit = 50;
            request.text = u"niandubaogao"_s;
            ready.clear();
            clock.restart();
            const auto id = engine.submit(request);
            if ((ready.isEmpty() && !ready.wait(5000)) || ready.first()[0].toULongLong() != id
                || ready.first()[1].value<SearchResults>().empty()) return 18;
            busy.push_back(clock.nsecsElapsed()/1e6);
        }
        writing.join();
        qInfo("Concurrent writes %d in %.3f s, search p50 %.3f ms p95 %.3f ms", writes.load(),
            std::chrono::duration<double>(std::chrono::steady_clock::now()-began).count(),
            percentile(busy,50), percentile(busy,95));
        if (writes != 1000) result = 19;
    }
    if (QDir(temp.path()).canonicalPath() != temp.path()) return 15;
    QDirIterator files(temp.path(), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System | QDir::Hidden, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        files.next();
        if (files.fileInfo().isSymLink()) return 16;
    }
    if (!temp.remove()) return 17;
    qInfo("Synthetic data removed");
    return result;
}
