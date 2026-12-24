#pragma once
#ifdef __linux__
#include "StableFile.h"
#endif

#include <QStringList>
#include <optional>

namespace ws {
// Exact, completed queries; separate from the normalized ranking history.
class QueryHistory {
public:
    explicit QueryHistory(QString fileName, int capacity = 100);
    void load();
    bool record(const QString& query);
    bool remove(int index);
    bool clear();
    const QStringList& items() const { return m_items; }
    std::optional<QString> step(const QString& draft, int direction);
    void resetNavigation();

private:
#ifdef _WIN32
    bool save() const;
#else
    bool save();
    posix::Persistence m_store;
#endif
    QString m_fileName;
    bool m_held = false; // load() found the file held by another program (HeldFile.h): not written over
    QStringList m_items;
    QString m_draft;
    int m_capacity;
    int m_position = -1;
};
}
