#include "Hdr.h"
#include "WindowSnapshot.h"
#include "PrintScreen.h"
#include <cmath>

using namespace Qt::StringLiterals;
namespace ws::capture {
#include "hdrMath.inc"
#include "ownWindows.inc"
}
namespace ws::printscreen {
#include "printSetting.inc"
}
