#pragma once
// 各插件最近一次经主程序用到某个接口的时间。只记权限名和时间，不记内容。
#include <QDateTime>
#include <QHash>
#include <QString>

#include <functional>

namespace ws::access {
struct Use {
    QString permission;
    QDateTime at;
};
struct Usage {
    QHash<QString, Use> last; // 插件编号
    std::function<void()> changed;

    void record(const QString& plugin, const QString& permission)
    {
        last.insert(plugin, {permission, QDateTime::currentDateTime()});
        if (changed) changed();
    }
};
inline Usage& usage()
{
    static Usage held;
    return held;
}
}
