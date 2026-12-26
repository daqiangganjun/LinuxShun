// 经 ScreenGrab 后端取屏幕画面。
#include "Desktop.h"
#include "desktop/Select.h"
#include "desktop/kde/ScreenShot2.h"

#include <QEventLoop>
#include <QGuiApplication>

using namespace Qt::StringLiterals;
namespace ws::capture {
QImage Output::allocateRaw(const QVariantMap& metadata)
{
    auto buffer = desktop::kde::rawFrame(metadata, name, logical.size(), scale);
    if (!buffer.isNull()) pixels.setSize(buffer.size());
    return buffer;
}

bool transferFrames(std::vector<Output>& outputs, bool cursor, QString& error, bool hideWindows)
{
    error.clear();
    if (outputs.empty()) {
        error = u"No Wayland outputs"_s;
        return false;
    }
    QList<QScreen*> screens;
    for (const auto& out : outputs) screens << out.screen.data();
    struct Result {
        QEventLoop loop;
        QList<desktop::Shot> shots;
        desktop::Support support;
        bool done = false;
    };
    const auto result = std::make_shared<Result>();
    desktop::get<desktop::ScreenGrab>().grab(screens, cursor, hideWindows,
        [result](QList<desktop::Shot> shots, desktop::Support support) {
            result->shots = std::move(shots);
            result->support = std::move(support);
            result->done = true;
            result->loop.quit();
        });
    // 门户后端第一次会弹授权小窗口，等待时不能挡掉点击。
    const bool consent = desktop::get<desktop::ScreenGrab>().support().state == desktop::State::NeedsConsent;
    if (!result->done) result->loop.exec(consent ? QEventLoop::AllEvents : QEventLoop::ExcludeUserInputEvents);
    if (!result->done || result->shots.size() != qsizetype(outputs.size())) {
        error = result->support.reason.isEmpty() ? u"ScreenShot2 interrupted"_s : result->support.reason;
        return false;
    }
    for (size_t i = 0; i < outputs.size(); ++i) {
        outputs[i].scale = result->shots[i].scale;
        outputs[i].pixels.setSize(result->shots[i].image.size());
        outputs[i].image = std::move(result->shots[i].image);
    }
    return true;
}

bool freeze(std::vector<Output>& outputs, bool cursor, QString& error, bool hideWindows)
{
    outputs = currentOutputs();
    if (!transferFrames(outputs, cursor, error, hideWindows))
        return false;
    for (const auto& out : outputs) {
        if (!out.screen || out.screen->geometry() != out.logical || out.name != out.screen->name()
            || QGuiApplication::screens().size() != qsizetype(outputs.size()) || out.image.isNull()) {
            error = u"Output layout changed during CaptureScreen"_s;
            return false;
        }
    }
    arrange(outputs);
    return true;
}
}
