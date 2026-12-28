#pragma once
#include <QJsonObject>
#include <QObject>
#include <QRect>
#include <functional>

namespace ws::capture::scrollportal {
// 主程序代发滚轮：给出参数，应答回 input 工具的结果或错误。界面线程调用与回调。
using Host = std::function<void(const QJsonObject& arguments, std::function<void(const QJsonObject&, const QString& error)>)>;
void host(Host call);
void initialize(const QString& folder);
void begin(QObject* owner, const QRect& region);
void pause();
void release();
bool authorized();
void ask(QObject* owner, const QRect& region, std::function<void(bool)> done);
}
