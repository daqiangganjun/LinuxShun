#pragma once
// GSettings 的最小读写。模式或键不存在时返回空、写入失败，不让 glib 中止进程。
#include <QByteArray>
#include <QString>

// gio 的结构体里有叫 signals 的成员。
#pragma push_macro("signals")
#undef signals
#include <gio/gio.h>
#pragma pop_macro("signals")

#include <memory>
#include <optional>

namespace ws::desktop::gnome {
inline std::unique_ptr<GSettings, decltype(&g_object_unref)> settingsFor(const char* schema, const char* key)
{
    std::unique_ptr<GSettings, decltype(&g_object_unref)> none(nullptr, g_object_unref);
    auto* source = g_settings_schema_source_get_default();
    auto* found = source ? g_settings_schema_source_lookup(source, schema, TRUE) : nullptr;
    if (!found) return none;
    const bool known = g_settings_schema_has_key(found, key);
    g_settings_schema_unref(found);
    if (!known) return none;
    none.reset(g_settings_new(schema));
    return none;
}
inline std::optional<QString> readString(const char* schema, const char* key)
{
    const auto settings = settingsFor(schema, key);
    if (!settings) return {};
    char* value = g_settings_get_string(settings.get(), key);
    const auto text = QString::fromUtf8(value);
    g_free(value);
    return text;
}
inline bool writeString(const char* schema, const char* key, const char* value)
{
    const auto settings = settingsFor(schema, key);
    if (!settings || !g_settings_set_string(settings.get(), key, value)) return false;
    g_settings_sync();
    return true;
}
}
