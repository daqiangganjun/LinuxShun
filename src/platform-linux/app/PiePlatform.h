#pragma once
#include <QStringList>
#include <functional>
#include <vector>

class QScreen;
class QQuickWindow;
namespace ws::pieplatform {
QScreen* screen();
void setup(QQuickWindow*);
QString volume(const QString&);
bool remote(const QString&);
QStringList children(const QString&,qsizetype);
void transfer(const std::vector<std::wstring>&,const QString&,bool,std::function<void(bool)>);
}
