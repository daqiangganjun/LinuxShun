#include "Report.h"
#include "FileManager.h"
#include "Hotkeys.h"
#include "ModifierKeys.h"
#include "Overlays.h"
#include "Pointer.h"
#include "ClipboardControl.h"
#include "InputInjector.h"
#include "ScreenCast.h"
#include "ScreenGrab.h"
#include "SecretStore.h"
#include "Select.h"
#include "Session.h"
#include "ShellControls.h"

#include <QEventLoop>
#include <QGuiApplication>
#include <QJsonObject>
#include <QTimer>
#include <QTextStream>

using namespace Qt::StringLiterals;
namespace ws::desktop {
namespace {
template<class T> QJsonObject row()
{
    const Backend& backend = get<T>();
    const auto support = backend.support();
    static constexpr const char* states[] {"ready", "needs-consent", "unsupported", "failed"};
    return {{u"capability"_s, QString::fromLatin1(T::kId)}, {u"backend"_s, QString::fromLatin1(backend.name())},
        {u"state"_s, QString::fromLatin1(states[int(support.state)])}, {u"code"_s, QString::fromLatin1(support.code)},
        {u"features"_s, qint64(backend.features())}, {u"reason"_s, support.reason}};
}
}

QJsonArray report()
{
    return {row<Hotkeys>(), row<ModifierKeys>(), row<WindowList>(), row<Pointer>(), row<Overlays>(), row<ScreenGrab>(),
        row<ScreenCast>(), row<ClipboardControl>(), row<InputInjector>(), row<Session>(), row<SecretStore>(),
        row<ShellControls>(), row<FileManager>()};
}

int printReport(int argc, char** argv)
{
    if (qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qEnvironmentVariableIsEmpty("DISPLAY")
        && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    // 异步探测的结果（空闲通知、锁屏服务）稍等才到。
    get<Session>();
    QEventLoop settle;
    QTimer::singleShot(200, &settle, &QEventLoop::quit);
    settle.exec();
    QTextStream out(stdout);
    out << "Desktop: " << qEnvironmentVariable("XDG_CURRENT_DESKTOP", u"unknown"_s)
        << ", platform: " << QGuiApplication::platformName() << "\n\n";
    const auto line = [&](const QString& capability, const QString& backend, const QString& state, const QString& code,
                          const QString& features, const QString& reason) {
        out << capability.leftJustified(11) << backend.leftJustified(16) << state.leftJustified(15)
            << code.leftJustified(17) << features.leftJustified(10) << reason << '\n';
    };
    line(u"capability"_s, u"backend"_s, u"state"_s, u"code"_s, u"features"_s, u"reason"_s);
    for (const auto& value : report()) {
        const auto item = value.toObject();
        line(item[u"capability"_s].toString(), item[u"backend"_s].toString(), item[u"state"_s].toString(),
            item[u"code"_s].toString(), QString::number(item[u"features"_s].toInteger()), item[u"reason"_s].toString());
    }
    return 0;
}
}
