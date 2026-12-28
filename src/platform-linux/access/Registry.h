#pragma once
// 插件能请求的接口只登记在这一张表里：确认框、插件卡片、插件库、运行状况页和文档都从这里取。
// 新增接口：Manifest.h 加枚举，Manifest.cpp 加名称，这里加一行，宿主工具处按权限检查，再运行 check-access.py --write。
#include "Manifest.h"

#include <QString>
#include <QVariantMap>

#include <span>

namespace ws::access {
enum class Level : quint8 { Normal, Sensitive, Dangerous };

struct Access {
    plugin::Permission permission;
    Level level;
    bool hosted; // 只能经 LinuxShun 代办，拦得住；false：插件自己直接做，不在沙箱里时只是声明
    const char* capability; // desktop 的能力名，可空
    const char* name;
    const char* data; // 能拿到什么
    const char* action; // 能做什么
};

std::span<const Access> table();
const Access* find(plugin::Permission permission);
QString name(plugin::Permission permission);
QString levelName(Level level);
// 界面的一行：{name, title, data, action, text, level, enforced, note}。level 为 normal、sensitive、dangerous。
QVariantMap row(plugin::Permission permission, bool enforced, const QString& note = {});
}
