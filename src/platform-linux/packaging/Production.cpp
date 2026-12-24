#include "Host.h"
#include <QDebug>

int linuxPreviewMain(int, char**)
{
    qWarning("Preview probes are not included in the Debian package");
    return 2;
}

namespace ws {
class App;
void startTestTray() {}
void launchTest(App*) {}
void observeAppTools(const std::vector<plugin::Host::AppTool>&) {}
}
