#pragma once
#include <QObject>
#include <functional>
#include <deque>
#include <memory>

namespace ws {
class ModifierInput final : public QObject {
public:
    ModifierInput(const QString& key, std::function<void(quint64,quint64)> trigger);
    ~ModifierInput() override;
    void action();
    void release(quint64 time, quint64 first);
    bool matches(const QString& key) const { return key == m_key; }
private:
    struct Detector;
    void edge(Qt::Key target, Qt::Key key, bool down, quint64 now);
    void check();
    std::unique_ptr<Detector> m_detector;
    QString m_key;
    std::deque<quint64> m_actions;
    struct Release { quint64 time, first, received; };
    std::deque<Release> m_releases;
    quint64 m_firstAccepted = 0;
    std::function<void(quint64,quint64)> m_trigger;
};
}
