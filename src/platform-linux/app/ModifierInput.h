#pragma once
#include <QObject>
#include <functional>
#include <deque>
#include <thread>

namespace ws {
class ModifierInput final : public QObject {
public:
    ModifierInput(const QString& key, std::function<void(quint64,quint64)> trigger);
    ~ModifierInput() override;
    void action();
    void release(quint64 time, quint64 first);
    bool matches(const QString& key) const { return key == m_key; }
private:
    void check();
    QString m_key;
    std::deque<quint64> m_actions;
    struct Release { quint64 time, first, received; };
    std::deque<Release> m_releases;
    quint64 m_firstAccepted = 0;
    std::function<void(quint64,quint64)> m_trigger;
    std::jthread m_reader;
};
}
