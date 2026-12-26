// 窗口列表：吸附和录制窗口。
#include "Desktop.h"
#include "Unsupported.h"
#include "desktop/Select.h"
#include "desktop/WindowList.h"

#include <algorithm>

namespace ws::capture {
using desktop::WindowInfo;
namespace {
desktop::WindowList& list() { return desktop::get<desktop::WindowList>(); }
}

// 尽早连接，冻结画面时窗口状态已经到齐。
WindowList::WindowList() { list(); }

QString WindowList::recordingWindow(const QRect& region) const
{
    const auto outputs = currentOutputs();
    if (outputs.empty()) return {};
    const auto& screen = nearest(outputs, region.center());
    QString top;
    for (const auto& window : list().windows()) { // 顶层在前
        if ((window.flags & WindowInfo::Minimized) || !screen.logical.contains(window.frame)
            || screen.fromLogical(window.frame) != region) continue;
        if (window.flags & WindowInfo::Active) return QString::fromUtf8(window.id);
        if (top.isEmpty()) top = QString::fromUtf8(window.id);
    }
    return top;
}

std::vector<QRect> WindowList::snapshot(const std::vector<Output>& outputs, QRect* active) const
{
    std::vector<QRect> result;
    if (!list().support()) {
        unsupported("window snapping: check X-KDE-Wayland-Interfaces");
        return result;
    }
    for (const auto& window : list().windows()) {
        if ((window.flags & WindowInfo::Minimized) || window.frame.isEmpty() || !(window.flags & WindowInfo::OnThisDesktop))
            continue;
        for (const auto& output : outputs) {
            const QRect rect = output.fromLogical(window.frame);
            if (rect.isEmpty())
                continue;
            if (window.flags & WindowInfo::Active)
                *active |= rect;
            result.push_back(rect);
        }
    }
    return result;
}
}
