#include "Desktop.h"
#include "Unsupported.h"

namespace ws::plugins {
namespace {
quint64 last = 0;
}
ws::desktop::WindowList& windows()
{
    static ws::desktop::WindowList* list = nullptr;
    auto& current = ws::desktop::get<ws::desktop::WindowList>();
    if (list != &current) {
        list = &current;
        QObject::connect(list, &ws::desktop::WindowList::activeChanged, list, [] {
            const auto w = activeWindow();
            if (w && !(w->flags & WindowInfo::SkipTaskbar) && w->pid != QCoreApplication::applicationPid()) last = w->order;
        });
        list->sync();
        if (!list->support()) unsupported("KWin plasma window management (check the installed desktop file)");
    }
    return current;
}
std::optional<WindowInfo> activeWindow()
{
    for (auto& w : windows().windows())
        if (w.flags & WindowInfo::Active) return w;
    return {};
}
bool here(const WindowInfo& w)
{
    return !windows().showingDesktop() && !(w.flags & WindowInfo::Minimized) && (w.flags & WindowInfo::OnThisDesktop);
}
bool fullScreen()
{
    const auto w = activeWindow();
    return w && here(*w) && (w->flags & WindowInfo::FullScreen);
}
quint64 lastExternal() { windows(); return last; }
}
