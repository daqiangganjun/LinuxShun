#pragma once
// 运行状况 › 软件适配状况 的数据。页面在屏幕上时（watching）跟着各能力的 supportChanged 更新。
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QVariantList>

#include <functional>

namespace ws {
namespace plugin {
class Host;
}
class Adaptation : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool watching READ watching WRITE setWatching NOTIFY watchingChanged)
    Q_PROPERTY(QVariantList system READ system NOTIFY changed)            // {label, value}
    Q_PROPERTY(QString level READ level NOTIFY changed)                   // full basic none
    Q_PROPERTY(QString verdict READ verdict NOTIFY changed)
    Q_PROPERTY(QString summary READ summary NOTIFY changed)
    Q_PROPERTY(QVariantList capabilities READ capabilities NOTIFY changed) // {id,name,state,stateText,reason,backend}
    // 正在运行的插件：{id,name,official,pid,access,lastUsed,lastTitle}
    Q_PROPERTY(QVariantList plugins READ plugins NOTIFY changed)
public:
    // 测试和预览换掉数据来源。
    struct Source {
        std::function<QJsonObject()> basics;
        std::function<QJsonArray()> report;
        std::function<QVariantList()> plugins;
    };
    static Source source;
    static void attach(plugin::Host* host); // 主程序的插件宿主

    explicit Adaptation(QObject* parent = nullptr);
    ~Adaptation() override;
    bool watching() const { return m_watching; }
    void setWatching(bool on);
    QVariantList system() const { return m_system; }
    QString level() const { return m_level; }
    QString verdict() const;
    QString summary() const { return m_summary; }
    QVariantList capabilities() const { return m_capabilities; }
    QVariantList plugins() const { return m_plugins; }
    Q_INVOKABLE void refresh();
    Q_INVOKABLE QString text() const; // 复制出去的文字
    Q_INVOKABLE void copy();

    // 整体结论：level 为 full、basic 或 none，reason 一句话。
    struct Verdict {
        QString level;
        QString reason;
    };
    static Verdict judge(const QJsonArray& report);

signals:
    void watchingChanged();
    void changed();

private:
    bool m_watching = false;
    QVariantList m_system, m_capabilities, m_plugins;
    QString m_level, m_summary;
};
}
