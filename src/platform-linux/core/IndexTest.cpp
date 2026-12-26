#include "PosixPath.h"
#include "IdleProbe.h"
#include "Scan.h"
#include "StableFile.h"
#include "IndexFolder.h"
#include "FileText.h"
#include "Snapshot.h"
#include "miniz.h"
#include <QScopeGuard>
#include <QSignalSpy>
#include "IndexService.h"
#include "PathText.h"
#include "History.h"
#include "QueryHistory.h"
#include "Favorites.h"
#include "ClipStore.h"
#include "HeldFile.h"
#include "SearchEngine.h"
#include "AppCatalog.h"
#include "SystemCatalog.h"
#include <QTemporaryDir>
#include <QTest>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <csignal>
#include <malloc.h>
#include "WatchPaths.h"
#include <unistd.h>

using namespace ws;
using namespace Qt::StringLiterals;

namespace {
#include "docFixtures.inc"

bool writeFile(const QString& path, const QByteArray& bytes = "sample")
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

std::size_t heapUsed()
{
    const auto heap = mallinfo2();
    return heap.uordblks + heap.hblkhd;
}

std::size_t residentBytes()
{
    QFile file(u"/proc/self/statm"_s);
    return file.open(QIODevice::ReadOnly) ? file.readAll().split(' ').value(1).toULongLong() * sysconf(_SC_PAGESIZE) : 0;
}

EntryId find(const IndexService& service, const QString& path)
{
    auto index = service.index();
    auto lock = index->readLock();
    return index->findPath(path.toStdWString());
}
}
class IndexTest : public QObject {
    Q_OBJECT
private slots:
    void identity()
    {
        FileIndex index;
        auto root = index.addRoot("/home/demo/\xf0\xa0\x80\x80");
        auto dir = index.add(root, "dir", EntryFlag::Directory);
        auto first = index.add(dir, "A\\", 0);
        auto second = index.add(dir, "a\\", 0);
        QCOMPARE(index.path(first), u"/home/demo/\U00020000/dir/A\\");
        QCOMPARE(index.findPath(index.wpath(root)), root);
        QCOMPARE(index.pathForUpdate(index.wpath(first)), first);
        QCOMPARE(index.findChild(dir, "a\\"), second);
        QVERIFY(!pathtext::samePath(index.path(first), index.path(second)));
        auto nested = index.addRoot("/home/demo/\xf0\xa0\x80\x80/new");
        QCOMPARE(index.findPath(index.wpath(nested)), nested);
    }
    void preallocationFailure()
    {
        rlimit limit {};
        QVERIFY(!getrlimit(RLIMIT_FSIZE, &limit));
        const auto original = std::signal(SIGXFSZ, SIG_IGN);
        const auto restore = qScopeGuard([&] {
            setrlimit(RLIMIT_FSIZE, &limit);
            std::signal(SIGXFSZ, original);
        });
        auto small = limit;
        small.rlim_cur = 1 << 20;
        QVERIFY(!setrlimit(RLIMIT_FSIZE, &small));
        FileIndex index(0);
        auto root = index.addRoot("/tree");
        const auto id = index.add(root, "entry", 0);
        QVERIFY(index.memoryUse().mappingFailures > 0);
        QCOMPARE(index.memoryUse().mappedFiles, 0u);
        QCOMPARE(index.findPath(L"/tree/entry"), id);
    }
    void persistence()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QStringList names{u"/case/A"_s, u"/case/a"_s, u"/case/\\ "_s, u"/case/a\t\nb"_s};
        Clip clip;
        clip.kind = ClipKind::Files;
        clip.text = posix::fileList(names);
        QCOMPARE(clip.files(), names);
        const Clip* clips[] = {&clip, &clip};
        QCOMPARE(bundle(clips, {}, {}).files, names);
        auto path = dir.filePath(u"history"_s);
        History history(path, 9);
        history.load();
        FavoriteList list;
        for (const auto& name : names) {
            history.record(name, 1);
            list.append(favoriteForPath(name, false));
        }
        history.load();
        QCOMPARE(history.items().size(), names.size());
        auto parsed = readFavoritesFile(writeFavoritesFile(list, {}, {}));
        QVERIFY(parsed);
        QCOMPARE(parsed->favorites.size(), names.size());
        for (auto i = 0; i < names.size(); ++i) {
            QVERIFY(history.items().contains(names[i]));
            QCOMPARE(parsed->favorites[i].path, names[i]);
        }
        auto fifo = dir.filePath(u"fifo"_s);
        QVERIFY(::mkfifo(QFile::encodeName(fifo), 0600) == 0);
        QVERIFY(fileHeld(fifo.toStdWString(), {}));
        auto locked = dir.filePath(u"locked"_s);
        QVERIFY(QDir().mkdir(locked));
        auto old = locked + u"/history"_s;
        QVERIFY(QFile::copy(path, old));
        QVERIFY(::chmod(QFile::encodeName(locked), 0000) == 0);
        History held(old, 9);
        held.load();
        QVERIFY(::chmod(QFile::encodeName(locked), 0700) == 0);
        held.record(u"/new"_s, 1);
        held.load();
        QVERIFY(held.items().contains(u"/new"_s));
        for (auto item : history.items()) QVERIFY(held.items().contains(item));
    }
    void restoredFiles()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto actual = tmp.filePath(u"actual"_s);
        const auto alias = tmp.filePath(u"alias"_s);
        QVERIFY(QDir().mkdir(actual) && QFile::link(actual, alias));
        auto clear = qScopeGuard([&] { QFile::remove(alias); });
        for (const auto& prefix : {actual + u"/a"_s, alias + u"/b"_s}) {
            History old(prefix), live(prefix);
            QueryHistory q(prefix+u".json"_s), other(prefix+u".json"_s);
            Favorites a(prefix+u".fav"_s), b(prefix+u".fav"_s);
            live.load();
            q.load();
            a.load();
            old.record(u"/old"_s, 1);
            QVERIFY(other.record(u"old"_s));
            QVERIFY(b.add(favoriteForPath(u"/old", false)));
            live.record(u"/new"_s, 2);
            QVERIFY(q.record(u"new"_s));
            QVERIFY(a.add(favoriteForPath(u"/new", false)));
            live.load();
            q.load();
            a.load();
            QCOMPARE(live.items().size(), 2);
            QCOMPARE(q.items().size(), 2);
            QCOMPARE(a.items().size(), 2);
        }
    }

    void snapshotCollision()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto path = tmp.filePath(u"index.bin"_s);
        FileIndex index;
        index.addRoot("/tree");
        for (const bool existing : {false, true}) {
            if (existing) QVERIFY(snapshot::save(index, {}, {}, {}, path));
            const bool saved = snapshot::save(index, {}, {}, {}, path, [&](const auto&) {
                if (existing) QFile::rename(path, path + u".old"_s);
                writeFile(path, "sentinel");
                return std::vector<char>{};
            });
            QVERIFY(!saved);
            QFile check(path);
            QVERIFY(check.open(QIODevice::ReadOnly));
            QCOMPARE(check.readAll(), "sentinel");
            QVERIFY(check.remove());
        }
    }

    void defaultHomeAndScope()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto home = dir.filePath(u"home"_s);
        const auto data = home + u"/data"_s;
        const auto plugins = data + u"/plugins"_s;
        const auto other = dir.filePath(u"other"_s);
        QVERIFY(QDir().mkpath(plugins) && QDir().mkpath(other));
        QVERIFY(writeFile(home + u"/found"_s) && writeFile(data + u"/private"_s));
        QVERIFY(writeFile(plugins + u"/visible"_s) && writeFile(other + u"/added"_s));
        const auto before = qgetenv("HOME");
        const auto restore = qScopeGuard([&] { qputenv("HOME", before); });
        qputenv("HOME", home.toUtf8());
        QCOMPARE(QDir::homePath(), home);
        IndexService::Options options;
        options.content.enabled = false;
        options.rules.excludedPaths = {data.toStdWString()};
        options.rules.keptPaths = {plugins.toStdWString()};
        IndexService service(dir.filePath(u"cache"_s), options);
        service.start();
        QTRY_VERIFY(!service.isRefreshing());
        QVERIFY(find(service, home + u"/found"_s) != kNoEntry);
        QVERIFY(find(service, plugins + u"/visible"_s) != kNoEntry);
        QCOMPARE(find(service, data + u"/private"_s), kNoEntry);
        QCOMPARE(find(service, other + u"/added"_s), kNoEntry);
        service.setScope(std::vector {other.toStdWString()});
        QTRY_VERIFY(!service.isRefreshing());
        QCOMPARE(find(service, home + u"/found"_s), kNoEntry);
        QVERIFY(find(service, other + u"/added"_s) != kNoEntry);
    }

    void live()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        auto root = temp.filePath(u"root"_s);
        auto other = temp.filePath(u"other"_s);
        auto store = temp.filePath(u"cache"_s);
        auto dir = root + u"/子目录"_s;
        auto link = root + u"/link"_s;
        QVERIFY(QDir().mkpath(dir) && QDir().mkpath(other));
        QVERIFY(QDir().mkpath(root + u"/skip"_s));
        QVERIFY(QDir().mkpath(root + u"/hidden"_s));
        QVERIFY(writeFile(root + u"/skip/never.txt"_s));
        QVERIFY(writeFile(root + u"/hidden/预算.txt"_s));
        QVERIFY(writeFile(root + u"/.dot"_s));
        QVERIFY(writeFile(dir + u"/预算.txt"_s));
        QVERIFY(writeFile(other + u"/record"_s));
        QVERIFY(QFile::link(other, link));
        const auto unlink = qScopeGuard([&] { QFile::remove(link); });
        QVERIFY(hasDirectoryLink(link.toStdWString()));
        for (auto path : {L"/proc/1", L"/sys", L"/dev", L"/run/user"})
            QVERIFY(Crawler({}).isExcludedPath(path));
        QList<QByteArray> rawNames {"a\\b", "A\\b", "x\xc0\xaf", "x\xff", "x\xfe", "x\xed\xa0\x80", "x\xf4\x90\x80\x80", "\xee\x80\x80" "ff"};
        for (auto& name : rawNames) {
            name.prepend(QFile::encodeName(dir) + '/');
            posix::Fd file(::open(name, O_CREAT | O_EXCL | O_WRONLY, 0600));
            QVERIFY(file.fd >= 0);
        }
        const auto clearNames = qScopeGuard([&] { for (const auto& name : rawNames) ::unlink(name); });
        IndexService::Options options;
        options.folders = std::vector {root.toStdWString(), other.toStdWString()};
        options.rules.excludedNames = {L"skip"};
        options.hidden.excludedPaths = {(root + u"/hidden"_s).toStdWString()};
        options.content.enabled = false;
        {
            IndexService service(store, options);
            service.start();
            QTRY_VERIFY(!service.isRefreshing() && service.state() == IndexService::State::Ready);
            QCOMPARE(service.folderStatuses().size(), 2u);
            QVERIFY(service.folderStatuses()[0].watching);
            QCOMPARE(find(service, root + u"/skip"_s), kNoEntry);
            QCOMPARE(find(service, link + u"/record"_s), kNoEntry);
            QVERIFY(find(service, other + u"/record"_s) != kNoEntry);
            const auto dot = find(service, root + u"/.dot"_s);
            QVERIFY(dot != kNoEntry);
            auto index = service.index();
            {
                auto lock = index->readLock();
                QVERIFY(index->scan(dot).flags & EntryFlag::Hidden);
                for (const auto& name : rawNames) {
                    const auto shown = QString::fromUtf8(posix::display(name));
                    const auto id = index->findPath(shown.toStdWString());
                    QVERIFY(id != kNoEntry);
                    const auto raw = name.mid(name.lastIndexOf('/') + 1);
                    QCOMPARE(index->name(id), std::string_view(raw));
                    QCOMPARE(posix::native(index->path(id)), name);
                    QCOMPARE(index->findPath(index->wpath(id)), id);
                }
            }
            SearchEngine engine(&service);
            QSignalSpy results(&engine, &SearchEngine::resultsReady);
            QSignalSpy counts(&engine, &SearchEngine::typeCounts);
            SearchEngine::Request request;
            request.text = u"yusuan"_s;
            request.scope = Scope::Files;
            request.countTypes.append({{u"txt"_s}, {}});
            engine.submit(request);
            QTRY_COMPARE(results.size(), 1);
            auto rows = results.takeFirst().at(1).value<SearchResults>();
            QCOMPARE(rows.size(), 1);
            QCOMPARE(rows.front().path, dir + u"/预算.txt"_s);
            QTRY_COMPARE(counts.size(), 1);
            QCOMPARE(counts.front().at(1).value<NameTypeCounts>().types, QList<qint64> {1});
            request.text = uR"("a\b")"_s;
            engine.submit(request);
            QTRY_COMPARE(results.size(), 1);
            rows = results.takeFirst().at(1).value<SearchResults>();
            QCOMPARE(rows.size(), 2);
            QVERIFY(rows[0].path != rows[1].path);
            auto file = dir + u"/new.txt"_s;
            QVERIFY(writeFile(file));
            QTRY_VERIFY(find(service, file) != kNoEntry);
            QVERIFY(QFile::rename(file, file + u".bak"_s));
            QTRY_VERIFY(find(service, file) == kNoEntry && find(service, file + u".bak"_s) != kNoEntry);
            QVERIFY(QFile::remove(file + u".bak"_s));
            QTRY_COMPARE(find(service, file + u".bak"_s), kNoEntry);
            QVERIFY(QDir().mkpath(root + u"/move/nested"_s));
            QVERIFY(writeFile(root + u"/move/nested/item"_s));
            QTRY_VERIFY(find(service, root + u"/move/nested/item"_s) != kNoEntry);
            QVERIFY(QDir().rename(root + u"/move"_s, other + u"/moved"_s));
            QTRY_VERIFY(find(service, other + u"/moved/nested/item"_s) != kNoEntry);
            QTRY_COMPARE(find(service, root + u"/move"_s), kNoEntry);
            QVERIFY(writeFile(other + u"/moved/nested/added"_s));
            QTRY_VERIFY(find(service, other + u"/moved/nested/added"_s) != kNoEntry);
            QVERIFY(service.saveSnapshot());
        }
        QVERIFY(QFile::remove(other + u"/record"_s));
        {
            IndexService service(store, options);
            std::atomic<bool> restored {}, stable {};
            connect(&service, &IndexService::stateChanged, &service, [&] {
                if (service.state() != IndexService::State::Ready) return;
                if (service.isRefreshing() && find(service, other + u"/record"_s) != kNoEntry) restored = true;
                if (!service.isRefreshing()) stable = true;
            }, Qt::QueuedConnection);
            service.start();
            QTRY_VERIFY(restored && stable);
            QCOMPARE(find(service, other + u"/record"_s), kNoEntry);
            for (const auto& name : rawNames)
                QVERIFY(find(service, posix::text(std::string_view(name))) != kNoEntry);
        }
        auto snapshot = indexfolder::snapshotPath(store);
        QVERIFY(writeFile(snapshot, "damaged"));
        {
            IndexService service(store, options);
            service.start();
            QTRY_VERIFY(!service.isRefreshing());
            QVERIFY(find(service, dir + u"/预算.txt"_s) != kNoEntry);
            QVERIFY(service.saveSnapshot());
            QVERIFY(snapshot::load(snapshot));
        }
        QVERIFY(QFile::remove(snapshot));
        QVERIFY(writeFile(snapshot, "user"));
        FileIndex index;
        QVERIFY(!snapshot::save(index, {}, {}, {}, snapshot));
        QFile check(snapshot);
        QVERIFY(check.open(QIODevice::ReadOnly));
        QCOMPARE(check.readAll(), "user");
        check.close();
        QVERIFY(QFile::remove(snapshot));
        QVERIFY(QFile::link(dir + u"/预算.txt"_s, snapshot));
        const auto clearLink = qScopeGuard([&] { QFile::remove(snapshot); });
        QVERIFY(!snapshot::save(index, {}, {}, {}, snapshot));
    }

    void overflow()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto root = dir.filePath(u"watched"_s);
        const auto unchanged = dir.filePath(u"other"_s);
        QVERIFY(QDir().mkdir(root) && QDir().mkdir(unchanged));
        QFile limit(QStringLiteral("/proc/sys/fs/inotify/max_queued_events"));
        QVERIFY(limit.open(QIODevice::ReadOnly));
        const auto n = limit.readAll().trimmed().toInt();
        QVERIFY(n > 0 && n <= 1000000);
        IndexService::Options options;
        options.folders = std::vector {root.toStdWString(), unchanged.toStdWString()};
        options.content.enabled = false;
        IndexService service(dir.filePath(u"cache"_s), options);
        const auto last = root + u"/last"_s;
        service.start();
        QTRY_VERIFY(!service.isRefreshing());
        const auto otherVerified = service.folderStatuses()[1].lastVerified;
        {
            auto lock = service.index()->writeLock();
            QVERIFY(writeFile(root + u"/block"_s));
            QThread::msleep(100);
            const auto a = QFile::encodeName(root + u"/first"_s);
            const auto b = QFile::encodeName(root + u"/second"_s);
            for (int i = 0; i <= n; ++i) {
                posix::Fd fd(::open(i % 2 ? a : b, O_WRONLY | O_CREAT, 0600));
                QVERIFY(fd.fd >= 0);
            }
            QVERIFY(writeFile(last));
        }
        QTRY_VERIFY(service.folderStatuses()[0].overflows > 0);
        QTRY_VERIFY_WITH_TIMEOUT(find(service, last) != kNoEntry && !service.isRefreshing(), 9000);
        QCOMPARE(service.folderStatuses()[1].lastVerified, otherVerified);
        QVERIFY(service.folderStatuses()[0].watching);
        service.shutdown();
    }

    void quota()
    {
        QTemporaryDir dir;
        const auto root = dir.filePath(u"tree"_s);
        QVERIFY(QDir().mkpath(root + u"/sub"_s));
        qputenv("LINUXSHUN_WATCH_LIMIT", "1");
        const auto restore = qScopeGuard([] { qunsetenv("LINUXSHUN_WATCH_LIMIT"); });
        IndexService::Options options;
        options.folders = std::vector {root.toStdWString()};
        options.content.extensions = {u"txt"_s};
        const auto steady = root + u"/kept.txt"_s;
        QVERIFY(writeFile(steady, "keepme"));
        IndexService service(dir.filePath(u"cache"_s), options);
        service.start();
        QTRY_VERIFY(!service.isRefreshing());
        const auto keptId = find(service, steady);
        QTRY_VERIFY(service.contentIndex()->knows(keptId));
        QVERIFY(!service.folderStatuses().front().watching);
        const auto child = root + u"/sub/late"_s;
        QVERIFY(writeFile(child));
        QTRY_VERIFY(find(service, child) != kNoEntry);
        QVERIFY(service.contentIndex()->knows(keptId));
    }


    void linksAndAncestors()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        auto base = tmp.filePath(u"base"_s);
        auto route = tmp.filePath(u"route"_s);
        auto external = tmp.filePath(u"external"_s);
        QVERIFY(QDir().mkpath(base + u"/dir/root"_s) && QDir().mkpath(external));
        QVERIFY(QFile::link(base, route));
        auto root = route + u"/dir/root"_s;
        const auto link = root + u"/alias"_s, link2 = root + u"/alias2"_s;
        const auto cleanup = qScopeGuard([&] {
            for (const auto& dir : {u"/dir/root/"_s,u"/moved/root/"_s}) {
                QFile::remove(base+dir+u"alias"_s);
                QFile::remove(base+dir+u"alias2"_s);
            }
            QFile::remove(route);
        });
        QVERIFY(QFile::link(external, link) && QFile::link(external, link2));
        QVERIFY(writeFile(external + u"/a.txt"_s));
        QVERIFY(writeFile(root + u"/local"_s));
        IndexService::Options options;
        options.folders = std::vector{root.toStdWString()};
        options.content.extensions = {u"txt"_s};
        IndexService service(route + u"/store"_s, options);
        service.start();
        QTRY_VERIFY(!service.isRefreshing());
        QCOMPARE(service.folderStatuses().front().path, root.toStdWString());
        QVERIFY(find(service, root + u"/local"_s) != kNoEntry);
        QVERIFY(find(service, link + u"/a.txt"_s) != kNoEntry);
        QVERIFY(find(service, link2 + u"/a.txt"_s) != kNoEntry);
        QTRY_COMPARE(service.contentIndex()->stats().documents, 2u);
        QVERIFY(writeFile(external + u"/added"_s));
        QTRY_VERIFY(find(service, link + u"/added"_s) != kNoEntry && find(service, link2 + u"/added"_s) != kNoEntry);
        QVERIFY(service.saveSnapshot());
        struct stat st {};
        QVERIFY(!::stat(QFile::encodeName(base + u"/store/index.bin"_s), &st));
        QCOMPARE(st.st_mode & 0777, 0600u);
        QVERIFY(QDir().rename(base+u"/dir"_s, base+u"/moved"_s));
        QTRY_VERIFY_WITH_TIMEOUT(find(service, root + u"/local"_s) == kNoEntry, 8000);
        QVERIFY(QDir().rename(base+u"/moved"_s, base+u"/dir"_s));
        QTRY_VERIFY_WITH_TIMEOUT(find(service, root + u"/local"_s) != kNoEntry, 8000);
    }

    void selectedLinkRoot()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto one = tmp.filePath(u"one"_s), two = tmp.filePath(u"two"_s);
        const auto link = tmp.filePath(u"资料"_s), next = tmp.filePath(u"next"_s);
        const auto before = qgetenv("HOME");
        const auto cleanup = qScopeGuard([&] {
            qputenv("HOME", before);
            QFile::remove(next);
            QFile::remove(link);
        });
        QVERIFY(QDir().mkdir(one) && QDir().mkdir(two));
        QVERIFY(writeFile(one + u"/first.txt"_s) && writeFile(two + u"/second.txt"_s));
        QVERIFY(QFile::link(one, link));
        QVERIFY(QDir().mkdir(one + u"/excluded"_s));
        qputenv("HOME", QFile::encodeName(link));
        QCOMPARE(QDir::homePath(), link);
        const std::vector roots{link.toStdWString()};
        for (int mode = 0; mode < 4; ++mode) {
            IndexService::Options options;
            options.rules.excludedPaths = {(one + u"/excluded"_s).toStdWString()};
            if (mode == 0) options.selectedDrives = roots;
            if (mode == 1) {
                options.folders.emplace();
                options.extraFolders = roots;
            }
            if (mode == 3) options.folders = roots;
            IndexService service(tmp.filePath(u"store%1"_s.arg(mode)), options);
            service.start();
            QTRY_VERIFY(!service.isRefreshing());
            QCOMPARE(service.folderStatuses().front().path, roots.front());
            QVERIFY(find(service, link + u"/first.txt"_s) != kNoEntry);
            QCOMPARE(find(service, link + u"/excluded"_s), kNoEntry);
            QCOMPARE(find(service, one + u"/first.txt"_s), kNoEntry);
            if (mode != 3) continue;
            QVERIFY(writeFile(one + u"/live.txt"_s));
            QTRY_VERIFY(find(service, link + u"/live.txt"_s) != kNoEntry);
            QVERIFY(!::symlink("two", QFile::encodeName(next)));
            QVERIFY(!::rename(QFile::encodeName(next), QFile::encodeName(link)));
            QTRY_VERIFY_WITH_TIMEOUT(find(service, link + u"/second.txt"_s) != kNoEntry, 8000);
            QCOMPARE(find(service, link + u"/first.txt"_s), kNoEntry);
            const auto moved = tmp.filePath(u"moved"_s);
            QVERIFY(QDir().rename(two, moved));
            QTRY_VERIFY_WITH_TIMEOUT(find(service, link + u"/second.txt"_s) == kNoEntry, 8000);
            QVERIFY(QDir().rename(moved, two));
            QTRY_VERIFY_WITH_TIMEOUT(find(service, link + u"/second.txt"_s) != kNoEntry, 8000);
            QVERIFY(writeFile(two + u"/after.txt"_s));
            QTRY_VERIFY(find(service, link + u"/after.txt"_s) != kNoEntry);
        }
    }

    void coverageSummary()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        IndexService::Options options;
        options.folders.emplace();
        QList<QByteArray> paths;
        const auto restore = qScopeGuard([&] { for (const auto& path : paths) chmod(path, 0700); });
        for (int count : {2, 3}) {
            const auto root = tmp.filePath(u"private-%1"_s.arg(count));
            options.folders->push_back(root.toStdWString());
            for (int i = 0; i < count; ++i) {
                auto name = root + u"/dir%1"_s.arg(i);
                QVERIFY(QDir().mkpath(name));
                paths.append(QFile::encodeName(name));
                QVERIFY(!chmod(paths.back(), 0000));
            }
        }
        QTest::ignoreMessage(QtWarningMsg, "Directory coverage incomplete: 2 directories (errno 13: 2)");
        QTest::ignoreMessage(QtWarningMsg, "Directory coverage incomplete: 3 directories (errno 13: 3)");
        QTest::failOnWarning(QRegularExpression(u"^Directory coverage incomplete"_s));
        IndexService service(tmp.filePath(u"store"_s), options);
        service.start();
        QTRY_VERIFY(!service.isRefreshing());
        QCOMPARE(service.folderStatuses()[0].failed, 2u);
        QCOMPARE(service.folderStatuses()[1].failed, 3u);
    }

    void extraLinkUnderHome()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto home = tmp.filePath(u"home"_s);
        const auto target = home + u"/real"_s, alias = home + u"/alias"_s;
        const auto before = qgetenv("HOME");
        const auto cleanup = qScopeGuard([&] {
            qputenv("HOME", before);
            QFile::remove(alias);
        });
        QVERIFY(QDir().mkpath(target) && QFile::link(target, alias));
        qputenv("HOME", QFile::encodeName(home));
        QCOMPARE(QDir::homePath(), home);
        IndexService::Options options;
        options.extraFolders = {alias.toStdWString()};
        options.content.enabled = false;
        IndexService service(tmp.filePath(u"store"_s), options);
        service.start();
        QTRY_VERIFY(!service.isRefreshing());
        QCOMPARE(service.folderStatuses().size(), 2u);
        QVERIFY(writeFile(target + u"/item"_s));
        QTRY_VERIFY(find(service, alias + u"/item"_s) != kNoEntry);
        QTRY_VERIFY(find(service, target + u"/item"_s) != kNoEntry);
        QCOMPARE(service.itemCount(), 5u);
    }

    void subtreeFailure()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto root = tmp.filePath(u"root"_s);
        const auto blocked = root + u"/locked"_s;
        QVERIFY(QDir().mkpath(blocked));
        QVERIFY(writeFile(blocked + u"/item"_s));
        const auto bytes = QFile::encodeName(blocked);
        QVERIFY(!chmod(bytes, 0));
        const auto restore = qScopeGuard([&] { chmod(bytes, 0700); });
        IndexService::Options options;
        options.folders = std::vector {root.toStdWString()};
        IndexService service(tmp.filePath(u"cache"_s), options);
        service.start();
        QTRY_VERIFY(!service.isRefreshing());
        const auto status = service.folderStatuses().front();
        QVERIFY(!status.watching && status.failed == 1);
        QVERIFY(writeFile(root + u"/ok"_s));
        QTRY_VERIFY(find(service, root + u"/ok"_s) != kNoEntry);
        QVERIFY(!service.folderStatuses().front().watching);
        QVERIFY(!chmod(bytes, 0700));
        QTRY_VERIFY_WITH_TIMEOUT(find(service, blocked + u"/item"_s) != kNoEntry, 7000);
        QCOMPARE(service.folderStatuses().front().lastVerified, status.lastVerified);
        QVERIFY(service.folderStatuses().front().watching);
    }

    void ancestorPermission()
    {
        QTemporaryDir tmp;
        const auto above = tmp.filePath(u"above"_s);
        const auto root = above + u"/root"_s;
        QVERIFY(QDir().mkpath(root) && writeFile(root + u"/item"_s));
        const auto bytes = QFile::encodeName(above);
        QVERIFY(!chmod(bytes, 0111));
        const auto restore = qScopeGuard([&] { chmod(bytes, 0700); });
        IndexService::Options options;
        options.folders = std::vector{root.toStdWString()};
        IndexService service(tmp.filePath(u"store"_s), options);
        service.start();
        QTRY_VERIFY(!service.isRefreshing());
        QVERIFY(find(service, root + u"/item"_s) != kNoEntry);
        QVERIFY(!service.folderStatuses().front().watching);
        QVERIFY(!chmod(bytes, 0700));
        QTRY_VERIFY_WITH_TIMEOUT(service.folderStatuses().front().watching, 7000);
    }

    void disableDuringRead()
    {
        QTemporaryDir tmp;
        const auto root = tmp.filePath(u"root"_s);
        QVERIFY(QDir().mkpath(root) && writeFile(root + u"/doc.txt"_s));
        IndexService::Options options;
        options.folders = std::vector{root.toStdWString()};
        options.content.extensions = {u"txt"_s};
        options.contentPaused = true;
        IndexService service(tmp.filePath(u"store"_s), options);
        service.start();
        QTRY_VERIFY(!service.isRefreshing());
        const auto release = std::make_shared<std::promise<void>>();
        const auto blocker = release->get_future().share();
        auto clear = qScopeGuard([&] { release->set_value(); });
        for (int i = 0; i < 8; ++i)
            QVERIFY(posix::enqueueIo([blocker] { blocker.wait_for(std::chrono::seconds(5)); }));
        options.contentPaused = false;
        service.setOptions(options);
        QTRY_VERIFY(service.readingContent());
        options.content.enabled = false;
        service.setOptions(options);
        clear.dismiss();
        release->set_value();
        QTRY_VERIFY(!service.readingContent());
        QCOMPARE(service.contentIndex()->stats().documents, 0u);
    }

    void replacementAndCooldown()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto root = tmp.filePath(u"root"_s);
        const auto path = root + u"/dir/data.txt"_s;
        QVERIFY(QDir().mkpath(root+u"/dir"_s) && QDir().mkpath(tmp.filePath(u"other"_s)));
        QVERIFY(writeFile(path, "oldword"));
        QVERIFY(writeFile(tmp.filePath(u"other/data.txt"_s), "newword"));
        IndexService::Options options;
        options.folders = std::vector {root.toStdWString()};
        options.content.extensions = {u"txt"_s};
        options.contentTiming.gather = options.contentTiming.settle = std::chrono::milliseconds(20);
        options.contentTiming.cooldown = std::chrono::milliseconds(650);
        IndexService service(tmp.filePath(u"cache"_s), options);
        service.start();
        auto matches = [&](QString text) {
            const auto found = service.contentIndex()->lookup(text);
            return std::ranges::find(found.known, find(service, path) | ContentIndex::Lookup::kMatch) != found.known.end();
        };
        QTRY_VERIFY(matches(u"oldword"_s));
        ContentIndexer::Intake old(service.contentIndexer());
        const auto since = old.since();
        QVERIFY(QDir().rename(root+u"/dir"_s, tmp.filePath(u"old"_s)));
        QVERIFY(QDir().rename(tmp.filePath(u"other"_s), root+u"/dir"_s));
        QTRY_VERIFY(matches(u"newword"_s) && !matches(u"oldword"_s));
        service.rebuild();
        QTRY_VERIFY(!service.isRefreshing());
        QVERIFY(!old.take(find(service,path), ContentIndexer::collectText(std::span("stale", 5), 3), since));
        QFile log(path);
        QVERIFY(log.open(QIODevice::Append));
        QVERIFY(log.write(" append") > 0 && log.flush());
        QTRY_VERIFY(matches(u"append"_s));
        QVERIFY(log.write(" second") > 0 && log.flush());
        const auto size = [&] {
            auto index = service.index();
            auto lock = index->readLock();
            return unpackSize(index->size(index->findPath(path.toStdWString())));
        };
        QTRY_COMPARE(size(), 21u);
        QVERIFY(!matches(u"second"_s));
        QTRY_VERIFY(matches(u"second"_s));
        options.content.enabled = false;
        service.setOptions(options);
        QCOMPARE(service.contentIndex()->stats().documents, 0u);
    }

    void boundedAndMounts()
    {
        const posix::Mounts mounts("1 0 8:1 / / rw - ext4 x rw\n2 1 8:1 /dir /user/bind rw - ext4 x rw\n"
            "3 1 8:2 /@docs /user/data rw - btrfs x rw\n4 1 0:3 / /user/ssh rw - fuse.sshfs x rw\n"
            "5 1 0:4 / /user/remote rw - nfs4 x rw\n6 1 0:5 / /user/p rw - proc x rw\n");
        QVERIFY(mounts.blocked(L"/user/bind") && !mounts.blocked(L"/user/data"));
        QVERIFY(mounts.blocked(L"/user/ssh/a") && mounts.blocked(L"/user/p"));
        const posix::Mounts local("7 1 8:3 / /user/ntfs rw - fuseblk /dev/sdb1 rw\n");
        QVERIFY(!local.blocked(L"/user/ntfs/music"));
        QVERIFY(mounts.blocked(L"/user/remote") && !mounts.blocked(L"/user/remote/a", L"/user/remote"));
        auto result = posix::bounded([] { QThread::msleep(300); return 9; }, {}, std::chrono::milliseconds(30));
        QVERIFY(!result);
    }

    void failedStorageAndRecovery()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto file = temp.filePath(u"blocked"_s);
        QVERIFY(writeFile(file, "user"));
        const auto text = ContentIndex::packText(doctext::DocText{"hello\n"});
        const auto keys = grams::ofPhrase(u"hello"_s);
        ContentIndex bad(file);
        QVERIFY(!bad.add(1, keys, false, 1, 0, text));
        QVERIFY(!bad.knows(1) && bad.storageError());
        for (int i = 0; i < 1000; ++i)
            QVERIFY(!bad.add(i, keys, false, 1, 0, text));
        QCOMPARE(bad.stats().documents, 0u);

        const auto path = temp.filePath(u"content"_s);
        std::vector<char> state;
        std::vector<std::uint64_t> saved;
        {
            ContentIndex initial(path);
            QVERIFY(initial.add(0, keys, false, 1, 0, text));
            QVERIFY(initial.merge());
            state = initial.serialize({0}, saved);
            initial.saved(saved);
        }
        {
            ContentIndex rebuilding(path);
            rebuilding.restore({}, 0);
            QVERIFY(rebuilding.add(1, keys, false, 2, 0, text));
        }
        ContentIndex previous(path);
        QVERIFY(previous.restore(state, 1));
        QVERIFY(previous.textOf(0) && previous.textOf(0)->text == "hello\n");
    }

    void migrationAndIdle()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto root = tmp.filePath(u"root"_s);
        QVERIFY(QDir().mkdir(root) && writeFile(root+u"/file.txt"_s));
        IndexService::Options options;
        options.folders = std::vector {root.toStdWString()};
        options.contentWhenIdle = true;
        options.content.extensions = {u"txt"_s};
        IndexService service(tmp.filePath(u"before"_s), options);
        QVERIFY(service.contentIndexer()->status().idleUnavailable);
        posix::setIdleProbe([](auto) { return true; });
        const auto reset = qScopeGuard([] { posix::setIdleProbe({}); });
        QVERIFY(!service.contentIndexer()->status().idleUnavailable);
        service.start();
        QTRY_VERIFY(!service.isRefreshing());
        QTRY_COMPARE(service.contentIndex()->stats().documents, 1u);
        QSignalSpy moved(&service, &IndexService::moveFinished);
        service.moveTo(tmp.filePath(u"after"_s));
        QTRY_COMPARE(moved.size(), 1);
        QCOMPARE(moved.front().front().toInt(), 0);
        QVERIFY(indexfolder::hasIndex(tmp.filePath(u"after"_s)));
        QVERIFY(!indexfolder::hasIndex(tmp.filePath(u"before"_s)));
        QVERIFY(service.heldVolumeRoots() == std::vector{root.toStdWString()});
        service.suspendVolume(root.toStdWString());
        service.resumeVolume(root.toStdWString());
        service.shutdown();
    }

    void documents()
    {
        QTemporaryDir dir;
        const auto root = dir.filePath(u"docs"_s);
        QVERIFY(QDir().mkpath(root));
        const auto rels = [](std::string type, std::string target) {
            return "<Relationships><Relationship Id=\"s\" Type=\"x/" + type + "\" Target=\"" + target + "\"/></Relationships>";
        };
        const QList<QPair<QString, QByteArray>> files {
            {u"code.cpp"_s, "int uniqueEvidence;"},
            {u"a.txt"_s, "uniqueEvidence\n"},
            {u"sample.pdf"_s, makePdf({{"uniqueEvidence"}})},
            {u"word.docx"_s, makeZip({{"[Content_Types].xml", "<Types/>"}, {"_rels/.rels", rels("officeDocument", "word/document.xml")},
                {"word/document.xml", "<w:document><w:body><w:p><w:r><w:t>uniqueEvidence</w:t></w:r></w:p></w:body></w:document>"}})},
            {u"sheet.xlsx"_s, makeZip({{"_rels/.rels", rels("officeDocument", "xl/workbook.xml")},
                {"xl/workbook.xml", R"(<workbook><sheets><sheet name="Data" r:id="s"/></sheets></workbook>)"},
                {"xl/_rels/workbook.xml.rels", rels("worksheet", "worksheets/sheet1.xml")},
                {"xl/worksheets/sheet1.xml", R"(<worksheet><sheetData><row r="1"><c r="A1" t="inlineStr"><is><t>uniqueEvidence</t></is></c></row></sheetData></worksheet>)"}})},
            {u"show.pptx"_s, makeZip({{"_rels/.rels", rels("officeDocument", "ppt/presentation.xml")},
                {"ppt/presentation.xml", R"(<p:presentation><p:sldIdLst><p:sldId r:id="s"/></p:sldIdLst></p:presentation>)"},
                {"ppt/_rels/presentation.xml.rels", rels("slide", "slides/slide1.xml")},
                {"ppt/slides/slide1.xml", "<p:sld><p:cSld><p:spTree><p:sp><p:txBody><a:p><a:r><a:t>uniqueEvidence</a:t></a:r></a:p></p:txBody></p:sp></p:spTree></p:cSld></p:sld>"}})}
        };
        DocExtractor extractor(2, DocExtractor::Priority::Normal);
        for (const auto& [name, bytes] : files) {
            const auto path = root + u'/' + name;
            QVERIFY(writeFile(path, bytes));
            if (name.endsWith(u".cpp") || name.endsWith(u".txt")) continue;
            auto read = extractor.extractFile(path.toStdWString(), 1 << 20, {});
            QVERIFY2(read.text.text.find("uniqueEvidence") != std::string::npos, qPrintable(name));
            QVERIFY(extractor.extractFile(path.toStdWString(), 1 << 20, [] { return true; }).retry);
        }
        IndexService::Options options;
        options.folders = std::vector {root.toStdWString()};
        options.content.extensions = {u"txt"_s, u"cpp"_s};
        options.contentTiming.gather = options.contentTiming.settle = std::chrono::milliseconds(20);
        IndexService service(dir.filePath(u"idx"_s), options);
        service.start();
        QTRY_COMPARE(service.contentIndex()->stats().documents, 6u);
        QCOMPARE(service.contentIndex()->stats().texts, 4u);
        SearchEngine engine(&service);
        SearchEngine::Request request;
        request.text = u"uniqueEvidence"_s;
        request.scope = Scope::Content;
        request.contentExtensions = options.content.extensions;
        request.contentIndexedOnly = true;
        SearchResults results;
        bool finished = false;
        connect(&engine, &SearchEngine::contentResults, this, [&](auto, const SearchResults& rows) { results += rows; });
        connect(&engine, &SearchEngine::contentProgress, this, [&](auto, int, int, bool done) { finished = done; });
        engine.submit(request);
        QTRY_VERIFY(finished);
        QCOMPARE(results.size(), files.size());
        QVERIFY(writeFile(root + u"/a.txt"_s, "testChangedKey\n"));
        const auto updated = [&] {
            const auto match = service.contentIndex()->lookup(u"testChangedKey"_s);
            return std::ranges::any_of(match.known, [](auto id) { return id & ContentIndex::Lookup::kMatch; });
        };
        QTRY_VERIFY(updated() && service.contentIndex()->stats().pending == 0 && !service.readingContent());
        auto text = filetext::read((root + u"/word.docx"_s).toStdWString(), {service.index(), service.contentIndex()}, 100000, {});
        QVERIFY(text.fromIndex && text.text.contains(u"uniqueEvidence"));
    }
    void watchPaths()
    {
        posix::WatchPaths watches;
        watches.add(L"/a", 1);
        watches.add(L"/a/b", 2);
        watches.add(L"/a/b/c", 3);
        watches.add(L"/a-b", 4);
        watches.add(L"/link", 2);
        QCOMPARE(watches.size(), 5);
        QCOMPARE(watches.paths(2), (std::vector<std::wstring> {L"/a/b", L"/link"}));
        std::vector<int> released;
        watches.erase(L"/a", [&](int wd) { released.push_back(wd); });
        std::ranges::sort(released);
        QCOMPARE(released, (std::vector<int> {1, 3})); // 2 还有 /link
        QCOMPARE(watches.find(L"/a-b"), 4);
        QCOMPARE(watches.find(L"/a/b"), -1);
        watches.add(L"/link/in", 2);
        watches.drop(2);
        QVERIFY(!watches.has(2));
        QCOMPARE(watches.size(), 1);
        watches.add(L"/", 5);
        QCOMPARE(watches.paths(5), std::vector<std::wstring> {L"/"});
        watches.erase(L"/", [](int) {});
        QCOMPARE(watches.size(), 0);
    }
    // 监视表按完整路径存、释放后的内存不归还时，这两个上限都会超。
    void memoryBudget()
    {
        // 名为 .cache 的目录里：正在运行的搜索程序不会收录这几万个文件。
        const auto cache = QDir::tempPath() + u"/.cache"_s;
        QVERIFY(QDir().mkpath(cache));
        QTemporaryDir temp(cache + u"/mem-XXXXXX"_s);
        const auto root = temp.filePath(u"tree"_s);
        constexpr int folders = 8000, files = 40000, churn = 40000;
        QVERIFY(QDir().mkdir(root));
        const auto dir = [&](int i) { return root + u"/a-folder-of-ordinary-length-%1"_s.arg(i); };
        for (int i = 0; i < folders; ++i)
            QVERIFY(QDir().mkdir(dir(i)));
        const auto seed = QFile::encodeName(temp.filePath(u"seed"_s));
        QVERIFY(writeFile(temp.filePath(u"seed"_s)));
        for (int i = 0; i < files; ++i)
            QCOMPARE(::link(seed, QFile::encodeName(dir(i % folders) + u"/some-source-file-%1.txt"_s.arg(i))), 0);
        malloc_trim(0);
        const auto before = heapUsed();
        IndexService::Options options;
        options.folders = std::vector {root.toStdWString()};
        options.content.enabled = false;
        IndexService service(temp.filePath(u"index"_s), options);
        service.start();
        QTRY_VERIFY(!service.isRefreshing() && service.state() == IndexService::State::Ready);
        const auto grown = heapUsed() - before;
        qInfo("heap grew %zu KiB, watching %d", grown >> 10, int(service.folderStatuses().front().watching));
        QVERIFY2(grown < 10u << 20, qPrintable(u"heap grew %1 KiB"_s.arg(grown >> 10)));
        QTest::qWait(1500);
        const auto idle = residentBytes();
        const auto count = service.itemCount();
        QList<QByteArray> names;
        for (int i = 0; i < churn; ++i) {
            names.append(QFile::encodeName(dir(i % folders) + u"/temporary-object-%1.o"_s.arg(i)));
            const int fd = ::open(names.back(), O_CREAT | O_EXCL | O_WRONLY, 0600);
            QVERIFY(fd >= 0);
            ::close(fd);
            if (i % 4000 == 3999) QTest::qWait(150); // 一口气建完会让内核队列溢出，等的就是退避后的重扫了
        }
        QTRY_COMPARE_WITH_TIMEOUT(service.itemCount(), count + churn, 20000);
        for (int i = 0; i < churn; ++i) {
            QCOMPARE(::unlink(names[i]), 0);
            if (i % 4000 == 3999) QTest::qWait(150);
        }
        names = {};
        QTRY_COMPARE_WITH_TIMEOUT(service.itemCount(), count, 20000);
        QTRY_VERIFY2_WITH_TIMEOUT(residentBytes() < idle + idle / 5,
            qPrintable(u"resident %1 MiB, idle before %2 MiB"_s.arg(residentBytes() >> 20).arg(idle >> 20)), 5000);
    }
};
int main(int argc, char** argv)
{
    qputenv("LINUXSHUN_TRIM_MS", "500");
    QCoreApplication app(argc, argv);
    IndexTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "IndexTest.moc"
