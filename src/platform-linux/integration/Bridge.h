#pragma once
#include <QByteArray>
#include <QString>
#include <QList>
#include <functional>
class QQmlEngine;
class QObject;
class QTimer;
namespace ws {
namespace plugin { class Host; }
class App;
class AppCatalog;
class History;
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
bool chord(const Front&, unsigned code);
void attach(App*, QTimer*, Desktop*, Settings*, AppCatalog*, History*, Favorites*,
            std::function<QQmlEngine*()>, std::function<void(QString)>, plugin::Host*);
}
}
