#pragma once
#include "Desktop.h"
#include "Grabber.h"

namespace ws::capture {
// 长截图取帧：KWin 区域投放经 PipeWire 连续送帧；开不了流或中途断开时改用 single 逐张截取。
// crop 是相对 output 左上角的像素区域。
std::unique_ptr<Grabber::Stream> continuousStream(const Output& output, const QRect& crop,
                                                  std::unique_ptr<Grabber::Stream> single);
}
