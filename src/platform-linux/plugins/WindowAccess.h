#pragma once
#include "Desktop.h"
#include "Matcher.h"
#include <memory>
namespace winfind {
std::string title(HWND);
bool matchesWindow(HWND, long long pid);
void setInitialQuery(const std::string&);
std::optional<ws::plugins::WindowInfo> windowOf(HWND);

struct Access {
    struct Impl;
    std::shared_ptr<Impl> impl;
    std::vector<Target> targets;
    QString problem;
    void scan(unsigned pid,const QString& title, bool zh);
    void prepare(size_t index);
    QRect bounds(size_t index, const QRect& client, const QString& appId);
    bool activate(size_t index, Action action);
};
}
