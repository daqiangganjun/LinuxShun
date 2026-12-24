#pragma once
#include "platform/IniStore.h"
#include <QSettings>
#include <QVariantMap>

namespace ws::ini {
class Migration : public QSettings {
public:
    explicit Migration(const QString& path) : QSettings(path, QSettings::IniFormat) { setFallbacksEnabled(false); }
    void setValue(const QString& key, const QVariant& value)
    {
        changes[absoluteKey(key)] = value;
    }
    void remove(const QString& key)
    {
        if (contains(key)) removals.append(absoluteKey(key));
    }
    void addDefault(const QString& key, const QVariant& value)
    {
        defaults.insert(absoluteKey(key), value);
    }
    void migratePlugins(std::function<void(QSettings&)> write) { plugins = std::move(write); }
    void submit()
    {
        if (status() != NoError || (changes.isEmpty() && defaults.isEmpty() && removals.isEmpty() && !plugins)) return;
        write(fileName(), [changes=changes, defaults=defaults, removals=removals, plugins=plugins](QSettings& s) {
            if (plugins) plugins(s);
            for (const auto& key : removals) s.remove(key);
            for (auto it = defaults.cbegin(); it != defaults.cend(); ++it)
                if (!s.contains(it.key())) s.setValue(it.key(), it.value());
            for (auto it = changes.cbegin(); it != changes.cend(); ++it) s.setValue(it.key(), it.value());
        });
    }
private:
    QString absoluteKey(const QString& key) const { return group().isEmpty() ? key : group() + u'/' + key; }
    QVariantMap changes, defaults;
    QStringList removals;
    std::function<void(QSettings&)> plugins;
};
}
