#pragma once
#include <QObject>
#include <QRect>
#include <functional>

namespace ws::capture::scrollportal {
void initialize(const QString& folder);
void begin(QObject* owner, const QRect& region);
void pause();
void release();
bool authorized();
void ask(QObject* owner, const QRect& region, std::function<void(bool)> done);
}
