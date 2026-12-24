#include "CursorArt.h"
#include <atomic>
namespace ws::capture::recording {
static std::atomic<quint64> g_pictures {0};
#include "cursorBits.inc"
}
