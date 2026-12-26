#pragma once
// 契约测试的公共部分：同一组断言对替身和真实后端各跑一遍。
#include "desktop/Backend.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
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

// 没有对应服务时：100 毫秒内返回 Unsupported 并带原因。
template<class Factory> int missing(Factory make)
{
    QElapsedTimer timer;
    timer.start();
    const auto backend = make();
    const auto support = backend->support();
    const auto ms = timer.elapsed();
    if (support.state == ws::desktop::State::Unsupported && !support.reason.isEmpty() && ms < 100) return 0;
    qWarning("Missing service check failed: state %d, %lld ms", int(support.state), static_cast<long long>(ms));
    return 1;
}

// 会话总线的默认连接换不了地址，缺少服务的情形另起一个进程查：总线不通，桌面名不是 KDE。
inline bool missingInChild()
{
    QProcess child;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), QStringLiteral("unix:path=/nonexistent"));
    env.insert(QStringLiteral("XDG_CURRENT_DESKTOP"), QStringLiteral("XFCE"));
    env.insert(QStringLiteral("PATH"), QStringLiteral("/nonexistent"));
    env.insert(QStringLiteral("CONTRACT_MISSING"), QStringLiteral("1"));
    child.setProcessEnvironment(env);
    child.setProcessChannelMode(QProcess::ForwardedChannels);
    child.start(QCoreApplication::applicationFilePath());
    return child.waitForFinished(10000) && child.exitStatus() == QProcess::NormalExit && !child.exitCode();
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
