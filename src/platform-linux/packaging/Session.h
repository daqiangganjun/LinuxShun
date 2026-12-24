#pragma once
#include <functional>
class QObject;
namespace ws { class IndexService; struct Settings; }
namespace ws::package {
bool installed();
void listen(QObject* app, Settings* settings, IndexService* index, std::function<bool()> release);
}
