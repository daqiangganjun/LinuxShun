#pragma once
#include <QByteArray>
#include <QString>
#include <QList>
#include <QRect>
#include <functional>
class QQmlEngine;
class QObject;
class QTimer;
namespace ws {
namespace plugin { class Host; }
class App;
class AppCatalog;
class History;
class IndexService;
class SystemCatalog;
class Favorites;
struct Desktop;
struct Settings;
namespace integration {
struct Front {
    qint64 pid = 0;
    QByteArray uuid;
    QString id;
    bool transient = false;
    bool operator==(const Front&) const = default;
};
Front front();
QList<qint64> dolphinProcesses();
void observe(QObject*, std::function<void()>);
QByteArray parentProgram(); // 前台对话框的父窗口属于哪个程序
QRect frameOf(const QByteArray& uuid);
void follow(const QByteArray& uuid, QObject* context, std::function<void(QRect)> moved, std::function<void()> closed);
void activateDialog(const QByteArray& uuid);
void detachDialogs();
// 把焦点还给上一个外部窗口。KWin 不会因为窗口声明不再接收键盘就收回已给出的键盘。
void returnFocus();
bool chord(const Front&, unsigned code);
void attach(App*, QTimer*, Desktop*, Settings*, AppCatalog*, History*, Favorites*,
            std::function<QQmlEngine*()>, std::function<void(QString)>, plugin::Host*,
            IndexService*, SystemCatalog*, std::function<void(const std::function<void(Settings&)>&)>,
            std::function<void()> historyRecorded);
}
}
