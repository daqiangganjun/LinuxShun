#include "Platform.h"
#include "Capture.h"
#include "Protocol.h"
#include "Unsupported.h"

namespace ws::captureplugin {
void CaptureApp::unavailable(const char* name)
{
    unsupported(name);
    const auto message = tr("Linux 版暂未实现此功能");
    if (m_editor && m_editor->isOpen())
        emit m_editor->model()->notice(message);
    else if (m_pins && m_pins->count())
        m_pins->all().back()->note(message);
    if (!standalone)
        notify(tr("截图"), message);
}
void CaptureApp::togglePresenter() { unavailable("presenter"); }
bool CaptureApp::presenterOpen() const { return false; }
}
