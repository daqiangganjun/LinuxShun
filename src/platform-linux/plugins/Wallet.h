#pragma once
#include "PluginSettings.h"
#include "Proxy.h"
#include <QFile>
namespace ws::captureplugin {
inline bool readKey(const QString& ini,const QString& field,winshun::Json::Object& values)
{
    const auto plugin=QStringLiteral("linuxshun.translate");
    if (plugins::readKey(ini,plugin,field,values)) return true;
    if (field==u"zhipuKey" || field==u"siliconflowKey") return false;
    return plugins::readKey(ini,plugin,QStringLiteral("apiKey"),values);
}
}
