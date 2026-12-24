#pragma once
#include "Unsupported.h"
namespace ws::captureplugin { class DesktopRuntime; class CaptureApp; class CaptureFlow; }

namespace ws::capture {
class WaylandOverlay;
class LongCapture {
public:
    enum class Output { Pin };
    bool running() const { return false; }
    void finish() { unsupported("scrolling capture"); }
    void exportTo(Output) { unsupported("scrolling capture"); }
    void setKeys(const CaptureKeys&) { unsupported("scrolling capture"); }
    void setSaveDirect(bool) { unsupported("scrolling capture"); }
};
class Recorder {
public:
    bool active() const { return false; }
    void finish() { unsupported("recording"); }
};
}
