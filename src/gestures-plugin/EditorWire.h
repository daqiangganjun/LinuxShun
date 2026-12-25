// What the settings window may save, read by the plugin (EditorHost) from the
// window's "save" lines: the plugin's declared settings the window edits, by
// their keys in package/plugin.json. One list for both sides, so that a
// setting the window gains is not dropped on its way to Win顺 (GitHub #604:
// the trigger buttons chosen there were never kept).
#pragma once

#include "winshun.h"

#include <array>

namespace gestures {

// Text settings: the rules' JSON, the trigger buttons ("right,middle"), the programs left alone ("a.exe;b.exe").
inline constexpr std::array kSavedTexts {"rules", "buttons", "exclude"};
inline constexpr std::array kSavedFlags {"trail", "hints", "fullScreen", "bar", "barOnly", "cornersInExcluded", "altDrag"};
#ifdef __linux__
inline constexpr std::array kSavedNumbers {"brightnessStep", "cornerDelay", "volumeStep"};
#else
inline constexpr std::array kSavedNumbers {"brightnessStep", "cornerDelay"};
#endif

// The settings in a "save" line, each of its own type; anything else in the
// line is left out. An empty object when it holds none.
inline winshun::Json savedValues(const winshun::Json& message)
{
    winshun::Json values = winshun::Json::Object {};
#ifdef __linux__
    if (message["mouse"].isString() && message["mouse"].toString().size()<=1500)
        values.set("mouse",message["mouse"].toString());
    if (message["pointer"].isBool()) values.set("pointer",message["pointer"].toBool());
    if (message["keyboard"].isBool()) values.set("keyboard",message["keyboard"].toBool());
#endif
    for (const char* key : kSavedTexts) {
        if (message[key].isString())
            values.set(key, message[key].toString());
    }
    for (const char* key : kSavedFlags) {
        if (message[key].isBool())
            values.set(key, message[key].toBool());
    }
    for (const char* key : kSavedNumbers) {
        if (message[key].isNumber())
            values.set(key, static_cast<long long>(message[key].toInt()));
    }
    return values;
}

} // namespace gestures
