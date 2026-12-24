#pragma once
#include "McpTools.h"
class QScreen;
namespace ws {
void takeConfirmedScreen(QScreen* screen,const QString& label,std::function<void(mcp::ScreenshotTaken)> done);
}
