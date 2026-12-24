#pragma once
#include "LongCapture.h"
#include "Unsupported.h"
namespace ws::captureplugin { class DesktopRuntime; class CaptureApp; class CaptureFlow; }

namespace ws::capture {
class WaylandOverlay;
class Recorder {
public:
    bool active() const { return false; }
    void finish() { unsupported("recording"); }
};
}
