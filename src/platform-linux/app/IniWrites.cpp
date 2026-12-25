#include "platform/IniStore.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QLockFile>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QDebug>
#include <deque>
#include <condition_variable>
#include <thread>
#include <future>
#include <map>
#include <cstdlib>

namespace ws::ini {
namespace {
struct Job {
    QString file;
    std::function<void(QSettings&)> change;
    std::function<void(QSettings::Status)> done;
};

QSettings::Status commit(const Job& job)
{
    const auto dir = QFileInfo(job.file).absolutePath();
    if (!QDir().mkpath(dir) || QFileInfo(dir).canonicalFilePath() != dir) return QSettings::AccessError;
    QLockFile lock(job.file + QStringLiteral(".lock"));
    if (!lock.tryLock(1200) || QFileInfo(job.file).isSymLink()) return QSettings::AccessError;
    QTemporaryFile stage(dir + QStringLiteral("/.settings-XXXXXX"));
    if (!stage.open()) return QSettings::AccessError;
    QFile source(job.file);
    if (source.exists()) {
        if (!QFileInfo(source).isFile() || !source.open(QIODevice::ReadOnly)) return QSettings::AccessError;
        const auto bytes = source.readAll();
        if (source.error() != QFile::NoError || stage.write(bytes) != bytes.size()) return QSettings::AccessError;
    }
    stage.close();
    {
        QSettings settings(stage.fileName(), QSettings::IniFormat);
        if (settings.status() != QSettings::NoError) return settings.status();
        job.change(settings);
        settings.sync();
        if (settings.status() != QSettings::NoError) return settings.status();
    }
    QFile file(stage.fileName());
    if (!file.open(QIODevice::ReadOnly)) return QSettings::AccessError;
    const auto bytes = file.readAll();
    QSaveFile target(job.file);
    if (file.error() != QFile::NoError || !target.open(QIODevice::WriteOnly)
        || !target.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
        || target.write(bytes) != bytes.size() || !target.commit()) return QSettings::AccessError;
    return QSettings::NoError;
}

struct Writer {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Job> queue;
    QHash<QString, int> count;
    QSet<QString> failed;
    using Change = std::function<void(QSettings&)>;
    std::map<QString, std::vector<Change>> dirty;
    bool stopped = false;
    std::function<void(const QString&)> report;
    std::function<void(const QString&)> recovered;
    std::jthread worker;

    void loop(std::stop_token stop)
    {
        for (;;) {
            std::unique_lock hold(mutex);
            cv.wait(hold, [&] { return stop.stop_requested() || !queue.empty(); });
            if (queue.empty()) { stopped = true; cv.notify_all(); return; }
            const auto path = queue.front().file;
            auto changes = std::move(dirty[path]);
            dirty.erase(path);
            std::vector<std::function<void(QSettings::Status)>> callbacks;
            while (!queue.empty() && queue.front().file == path) {
                auto job = std::move(queue.front());
                queue.pop_front();
                changes.push_back(std::move(job.change));
                callbacks.push_back(std::move(job.done));
            }
            hold.unlock();
            auto status = QSettings::AccessError;
            try {
                status = commit({path, [&changes](QSettings& s) {
                    for (const auto& change : changes) change(s);
                }, {}});
            } catch (...) { qWarning("Settings commit threw an exception"); }
            hold.lock();
            if (status != QSettings::NoError) {
                dirty[path] = std::move(changes);
                if (!failed.contains(path)) {
                    qWarning("INI commit failed (%d)", int(status));
                    failed.insert(path);
                    if (report) report(path);
                }
            } else if (failed.remove(path) && failed.isEmpty() && recovered) recovered(path);
            hold.unlock();
            for (auto& callback : callbacks) {
                try { if (callback) callback(status); }
                catch (...) { qWarning("Settings callback threw an exception"); }
            }
            hold.lock();
            count[path] -= int(callbacks.size());
            if (!count[path]) count.remove(path);
            cv.notify_all();
        }
    }
    ~Writer()
    {
        { std::lock_guard lock(mutex); worker.request_stop(); }
        cv.notify_all();
    }
};
Writer writer;
}

void write(const QString& file, std::function<void(QSettings&)> change, std::function<void(QSettings::Status)> done)
{
    Job job {QDir::cleanPath(file), std::move(change), std::move(done)};
    std::unique_lock hold(writer.mutex);
    if (!writer.worker.joinable()) {
        hold.unlock();
        const auto result = commit(job);
        if (job.done) job.done(result);
        if (result != QSettings::NoError) qWarning("INI commit failed (%d)", int(result));
        return;
    }
    ++writer.count[job.file];
    writer.queue.push_back(std::move(job));
    writer.cv.notify_one();
}
bool flush(const QString& file, std::chrono::milliseconds timeout)
{
    const auto path = QDir::cleanPath(file);
    std::unique_lock hold(writer.mutex);
    return writer.cv.wait_for(hold, timeout, [&] { return !writer.count.contains(path); }) && !writer.failed.contains(path);
}
bool flush(std::chrono::milliseconds timeout)
{
    std::unique_lock hold(writer.mutex);
    return writer.cv.wait_for(hold, timeout, [] { return writer.count.isEmpty(); }) && writer.failed.isEmpty();
}
bool pending(const QString& file)
{
    std::lock_guard hold(writer.mutex);
    return writer.count.contains(QDir::cleanPath(file));
}
bool writeAndWait(const QString& file, std::function<void(QSettings&)> change, std::chrono::milliseconds timeout)
{
    auto promise = std::make_shared<std::promise<bool>>();
    auto future = promise->get_future();
    write(file, std::move(change), [promise](auto status) { promise->set_value(status == QSettings::NoError); });
    return future.wait_for(timeout) == std::future_status::ready && future.get();
}

Store::Store(QString file) : m_file(std::move(file))
{
    QSettings settings(m_file, QSettings::IniFormat);
    for (const auto& key : settings.allKeys()) m_values.insert(key.toCaseFolded(), {key, settings.value(key)});
}
Store& Store::of(const QString& file)
{
    static QMutex mutex;
    static std::map<QString, std::unique_ptr<Store>> stores;
    QMutexLocker lock(&mutex);
    auto& store = stores[QDir::cleanPath(file)];
    if (!store) store.reset(new Store(file));
    return *store;
}
void Store::setValue(const QString& key, const QVariant& value)
{
    QMutexLocker lock(&m_mutex);
    m_values.insert(key.toCaseFolded(), {key, value});
    write(m_file, [key, value](QSettings& settings) { settings.setValue(key, value); });
}
bool Store::contains(const QString& key) const
{
    QMutexLocker lock(&m_mutex);
    return m_values.contains(key.toCaseFolded());
}
void Store::remove(const QString& key)
{
    QMutexLocker lock(&m_mutex);
    const auto path = key.toCaseFolded();
    m_values.removeIf([&](auto item) { return item.key() == path || item.key().startsWith(path + u'/'); });
    write(m_file, [key](QSettings& settings) { settings.remove(key); });
}
QStringList Store::childKeys(const QString& group) const
{
    QMutexLocker lock(&m_mutex);
    const auto prefix = group.toCaseFolded() + u'/';
    QStringList keys;
    for (auto entry = m_values.lowerBound(prefix); entry != m_values.cend() && entry.key().startsWith(prefix); ++entry)
        if (!entry.key().sliced(prefix.size()).contains(u'/')) keys.append(entry->key.section(u'/', -1));
    return keys;
}
QVariant Store::value(const QString& key, const QVariant& fallback) const
{
    QMutexLocker lock(&m_mutex);
    auto entry = m_values.constFind(key.toCaseFolded());
    return entry == m_values.cend() ? fallback : entry->value;
}
}
namespace ws {
void beginSettingsWrites(QObject* owner, std::function<void(QString)> failed)
{
    ini::writer.report = [guard = QPointer(owner), failed](const QString& path) {
        QMetaObject::invokeMethod(qApp, [guard, failed, path] { if (guard) failed(path); }, Qt::QueuedConnection);
    };
    ini::writer.recovered = [guard = QPointer(owner), failed](const QString&) {
        QMetaObject::invokeMethod(qApp, [guard, failed] { if (guard) failed({}); }, Qt::QueuedConnection);
    };
    ini::writer.stopped = false;
    ini::writer.worker = std::jthread([](std::stop_token stop) { ini::writer.loop(stop); });
}
void finishSettingsWrites()
{
    auto& writer = ini::writer;
    std::unique_lock lock(writer.mutex);
    if (!writer.worker.joinable()) return;
    for (const auto& path : std::as_const(writer.failed)) if (!writer.count.contains(path)) {
        ++writer.count[path];
        writer.queue.push_back({path, [](QSettings&) {}, {}});
    }
    writer.worker.request_stop();
    writer.cv.notify_all();
    if (!writer.cv.wait_for(lock, std::chrono::seconds(8), [&] { return writer.stopped; })) {
        qCritical("Settings shutdown deadline exceeded. Unsaved changes remain.");
        std::_Exit(2);
    }
    lock.unlock();
    writer.worker.join();
}
}
