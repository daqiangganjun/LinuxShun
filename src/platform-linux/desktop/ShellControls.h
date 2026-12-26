#pragma once
#include "Backend.h"

#include <QStringList>

#include <optional>
#include <stop_token>
#include <vector>

namespace ws {
struct PlaceInfo; // core/SystemCatalog.h
}

namespace ws::desktop {

// 桌面外壳的系统动作与设置项。
struct ShellControls : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "shell";
    static std::vector<Candidate<ShellControls>> candidates();
    static std::unique_ptr<ShellControls> none(Support why);
    enum class Action { ScreenOff, LogOut, Overview, NextWindow, PreviousDesktop, NextDesktop };
    // 除 settings 外任意线程可调。
    virtual Support can(Action action) const = 0;
    virtual bool run(Action action) = 0;
    virtual std::optional<bool> dark() const = 0;
    virtual bool setDark(bool on) = 0;
    virtual Support changeBrightness(int percent) = 0; // 相对增减
    virtual void settings(std::vector<PlaceInfo>& places, const std::stop_token& stop) = 0; // 追加可搜索的系统设置项，不调 prepare
    virtual QStringList settingsCommand(const QString& id) const = 0; // 打开设置页的程序与参数，不认识返回空
signals:
    void darkChanged();
};

}
