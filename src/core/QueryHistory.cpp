#include "QueryHistory.h"
#ifdef __linux__
#include <QScopeGuard>
#endif

#include "HeldFile.h"

#include <QDir>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <algorithm>

namespace ws {
namespace {
QString clean(QString query)
{
    query.replace(u'\r', u' ').replace(u'\n', u' ').replace(u'\t', u' ');
    return query.trimmed();
}
bool usable(const QString& query) { return !query.isEmpty() && query.size() <= 2048 && !query.contains(QChar::Null); }
}

QueryHistory::QueryHistory(QString fileName, int capacity)
    : m_fileName(std::move(fileName)), m_capacity(std::clamp(capacity, 1, 100)) {}

void QueryHistory::load()
{
#ifdef __linux__
    if (m_store.pending) { save(); return; }
#endif
    m_items.clear();
    resetNavigation();
#ifdef _WIN32
    m_held = fileHeld(QDir::toNativeSeparators(m_fileName).toStdWString(), std::chrono::milliseconds(500));
    QFile file(m_fileName);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) return;
    const auto document = QJsonDocument::fromJson(file.readAll());
#else
    QFile file(m_fileName);
    const auto state = posix::openForLoad(file);
    m_held = state == posix::Read::Unknown;
    m_store.loaded(file, state);
    if (m_held)
        m_store.retry([this] { if (m_store.pending) save(); else if (m_held) load(); });
    if (state != posix::Read::Opened) return;
    if (file.size() > 1024 * 1024) return;
    const auto bytes = file.readAll();
    if (file.error() || bytes.size() != file.size()) {
        m_held = true;
        return;
    }
    const auto document = QJsonDocument::fromJson(bytes);
#endif
    if (!document.isArray()) return;
    for (const auto& value : document.array()) {
        const QString query = clean(value.toString());
        if (usable(query) && !m_items.contains(query)) m_items.append(query);
        if (m_items.size() == m_capacity) break;
    }
}

bool QueryHistory::record(const QString& text)
{
    const QString query = clean(text);
    if (!usable(query) || (!m_items.isEmpty() && m_items.first() == query)) return false;
    m_items.removeAll(query);
    m_items.prepend(query);
    if (m_items.size() > m_capacity) m_items.removeLast();
    resetNavigation();
#ifdef _WIN32
    if (!save()) qWarning("Could not save query history");
    return true;
#else
    return save();
#endif
}

bool QueryHistory::remove(int index)
{
    if (index < 0 || index >= m_items.size()) return false;
#ifdef __linux__
    m_store.removed.insert(m_items.at(index));
#endif
    m_items.removeAt(index);
    resetNavigation();
#ifdef _WIN32
    if (!save()) qWarning("Could not save query history");
    return true;
#else
    return save();
#endif
}

bool QueryHistory::clear()
{
    if (m_items.isEmpty()) return false;
#ifdef __linux__
    for (const auto& item : m_items) m_store.removed.insert(item);
#endif
    m_items.clear();
    resetNavigation();
#ifdef _WIN32
    if (!save()) qWarning("Could not clear query history");
    return true;
#else
    return save();
#endif
}

void QueryHistory::resetNavigation() { m_position = -1; m_draft.clear(); }

std::optional<QString> QueryHistory::step(const QString& draft, int direction)
{
    if (m_items.isEmpty() || direction == 0 || (m_position < 0 && direction < 0)) return std::nullopt;
    if (m_position < 0) m_draft = draft;
    m_position = std::clamp(m_position + (direction > 0 ? 1 : -1), -1, int(m_items.size()) - 1);
    return m_position < 0 ? m_draft : m_items[m_position];
}

#ifdef _WIN32
bool QueryHistory::save() const
#else
bool QueryHistory::save()
#endif
{
#ifdef _WIN32
    if (m_held) return false;
    if (!QDir().mkpath(QFileInfo(m_fileName).absolutePath())) return false;
    QSaveFile file(m_fileName);
    if (!file.open(QIODevice::WriteOnly)) return false;
#else
    m_store.pending = true;
    const auto retry = qScopeGuard([&] {
        if (!m_store.pending) return;
        qWarning("History update not committed, retrying");
        m_store.retry([this] { if (m_store.pending) save(); else if (m_held) load(); });
    });
    if (m_held || m_store.baseline != posix::identity(m_fileName)) {
        QueryHistory disk(m_fileName, m_capacity);
        disk.load();
        if (disk.m_held) return false;
        for (const auto& item : disk.m_items) {
            if (m_items.size() >= m_capacity) break;
            if (!m_store.removed.contains(item) && !m_items.contains(item)) m_items.append(item);
        }
        m_store.baseline = disk.m_store.baseline;
        m_held = false;
    }
    const auto target = posix::dataPath(m_fileName);
    posix::Output file(target, false);
    if (!QDir().mkpath(QFileInfo(target).absolutePath()) || file.previous != m_store.baseline || !file.open(QIODevice::WriteOnly))
        return false;
#endif
    const auto bytes = QJsonDocument(QJsonArray::fromStringList(m_items)).toJson(QJsonDocument::Compact);
#ifdef _WIN32
    return file.write(bytes) == bytes.size() && file.commit();
#else
    if (file.write(bytes) != bytes.size() || !file.commit()) return false;
    m_store.pending = false;
    m_store.removed.clear();
    m_store.baseline = posix::identity(m_fileName);
    return true;
#endif
}
}
