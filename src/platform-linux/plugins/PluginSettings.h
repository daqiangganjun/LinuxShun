#pragma once
#include "winshun.h"

namespace ws::plugins {
winshun::Json pluginSettings(const winshun::Json& input, const winshun::Json& manifest);
bool readKey(const QString& ini, const QString& plugin, const QString& field, winshun::Json::Object& values);
}
