#pragma once
#include "Backend.h"

#include <QImage>
#include <QList>
#include <QPointer>
#include <QRect>
#include <QScreen>

#include <functional>

namespace ws::desktop {

struct Shot {
    QPointer<QScreen> screen;
    QRect logical;
    qreal scale = 1;
    QImage image; // 物理像素
};

// 静态取屏。
struct ScreenGrab : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "grab";
    static std::vector<Candidate<ScreenGrab>> candidates();
    static std::unique_ptr<ScreenGrab> none(Support why);
    enum Feature { Silent = 1, PerScreen = 2, ChooseCursor = 4, HideOwnWindows = 8 };
    // done 恰好一次，在调用线程（界面线程或自带事件循环的线程）；返回前就可能已经调用。
    virtual void grab(const QList<QScreen*>& screens, bool cursor, bool hideOwn,
                      std::function<void(QList<Shot>, Support)> done) = 0;
};

}
