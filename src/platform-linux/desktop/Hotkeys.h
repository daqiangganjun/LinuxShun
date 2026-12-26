#pragma once
#include "Backend.h"

#include <QKeySequence>

namespace ws::desktop {

// 全局快捷键。
struct Hotkeys : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "hotkeys";
    static std::vector<Candidate<Hotkeys>> candidates();
    static std::unique_ptr<Hotkeys> none(Support why);
    enum Feature { AnyKey = 1, BareModifier = 2, Transient = 4, TakeOver = 8 };
    enum class Bound { Yes, Taken, Pending, Unsupported }; // Pending：键位等用户在系统里确认
    // id 在本程序内唯一；同一 id 再次绑定即改键。查询失败返回 Unsupported，不说成已占用。
    virtual Bound bind(const QString& id, const QString& title, const QKeySequence& key) = 0;
    virtual void unbind(const QString& id) = 0;
    virtual Bound probe(const QKeySequence& key) const = 0;
signals:
    void activated(const QString& id, const QString& activationToken); // KDE、X11 的 token 为空
    void assigned(const QString& id, const QString& shown); // 用户改了键，或 Pending 有了结果
};

}
