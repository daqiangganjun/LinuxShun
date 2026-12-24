#pragma once
#include "McpTools.h"
class QScreen;
namespace ws {
void takeConfirmedScreen(QScreen* screen,const QString& label,std::weak_ptr<mcp::ScreenFiles> files,quint64 generation,
                         std::function<void(mcp::ScreenshotTaken)> done);
}
