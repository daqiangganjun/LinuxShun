#pragma once
// 契约测试的公共部分：同一组断言对替身和真实后端各跑一遍。
#include "desktop/Backend.h"

#include <QTest>

namespace contract {
// 任何后端：有名字；不可用时必须给出短码和可读原因。
inline void backend(const ws::desktop::Backend& backend)
{
    using ws::desktop::State;
    QVERIFY(backend.name() && *backend.name());
    const auto support = backend.support();
    QVERIFY(support.code && *support.code);
    if (support.state == State::Unsupported || support.state == State::Failed) QVERIFY(!support.reason.isEmpty());
}
}
