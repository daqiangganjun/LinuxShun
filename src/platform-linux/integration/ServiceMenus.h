#pragma once
#include <QStringList>
namespace ws {
namespace plugin { class Host; }
namespace integration {
bool updatePluginMenus(plugin::Host* host);
bool archiveFile(const QString& path);
}
}
