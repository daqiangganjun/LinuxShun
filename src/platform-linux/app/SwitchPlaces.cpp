#include "Desktop.h"
#include "SwitchPlaces.h"
#include "desktop/Select.h"
#include "desktop/ShellControls.h"
#include <QCoreApplication>
#include <QFile>
using namespace Qt::StringLiterals;
namespace ws {
void appendSwitchPlaces(PlaceList& own,const QString& language,bool power)
{
    QFile file(u":/linuxshun/places.txt"_s);
    if (!file.open(QIODevice::ReadOnly)) {qWarning("Cannot read switch metadata");return;}
    PlaceList entries;
    auto words=QString::fromUtf8(file.readAll());
    words+=u"\n[power-screen-off]\nname = 关闭屏幕 | Turn screen off\nopen = winshun:power/screen-off\nkeywords = 息屏; 关屏; screen off\n"_s;
    applyPlaceExtras(entries,words,language.startsWith(u"zh"));
    static const QHash<QString,QString> pages{{u"theme"_s,u"kcm_lookandfeel"_s},{u"volume"_s,u"kcm_pulseaudio"_s},
        {u"bluetooth"_s,u"kcm_bluetooth"_s},{u"wlan"_s,u"kcm_networkmanagement"_s},{u"keep-awake"_s,u"kcm_powerdevilprofilesconfig"_s}};
    for (auto& entry : entries) {
        if (entry.switchId.isEmpty()) {
            if (!power || !isPowerCommand(entry.command)) continue;
            // 有说明的电源命令显示为不可用，见 ResultModel::UnavailableRole。
            if (powerCommandAction(entry.command)==u"screen-off"
                && !desktop::get<desktop::ShellControls>().can(desktop::ShellControls::Action::ScreenOff))
                entry.origin=QCoreApplication::translate("ws::Launcher","当前桌面无法关闭屏幕");
        } else {
            if (entry.switchId==u"file-extensions") continue;
            entry.command=pages.contains(entry.switchId) ? u"systemsettings "_s+pages.value(entry.switchId) : u"file:///"_s;
        }
        entry.icon=entry.switchId.isEmpty()?u"system-shutdown"_s:u"preferences-system"_s;
        entry.prepare();
        own.push_back(std::move(entry));
    }
}

}
