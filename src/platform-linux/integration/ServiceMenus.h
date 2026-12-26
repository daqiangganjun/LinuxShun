#pragma once
#include "desktop/FileManager.h"
#include <QStringList>
namespace ws {
namespace plugin { class Host; }
namespace integration {
bool updatePluginMenus(plugin::Host* host, QList<desktop::MenuEntry> extra = {});
bool archiveFile(const QString& path);
}
}
