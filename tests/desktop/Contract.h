#pragma once
// 契约测试的公共部分：同一组断言对替身和真实后端各跑一遍。
#include "desktop/Backend.h"

#include <QElapsedTimer>
#include <QTest>

#include <algorithm>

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

// 没有对应服务时：100 毫秒内给出 Unsupported 和中文原因。由 contract_<能力>_bare 调用。
template<class T> void bare()
{
    if (!qEnvironmentVariableIsSet("CONTRACT_BARE")) QSKIP("Runs in the bare environment only");
    QElapsedTimer timer;
    timer.start();
    const auto made = T::candidates().front().make();
    QVERIFY2(timer.elapsed() < 100, qPrintable(QString::number(timer.elapsed())));
    backend(*made);
    QCOMPARE(made->support().state, ws::desktop::State::Unsupported);
    const auto reason = made->support().reason;
    QVERIFY2(std::ranges::any_of(reason, [](QChar c) { return c.script() == QChar::Script_Han; }), qPrintable(reason));
}
#define CONTRACT_SERVICE_ONLY() if (qEnvironmentVariableIsSet("CONTRACT_BARE")) QSKIP("Needs the desktop service")
}
