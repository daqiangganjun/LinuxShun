#pragma once
// 插件清单的 linux 字段：适用的桌面与版本、需要的能力。桌面信息由主程序经 provider() 给出。
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVersionNumber>

#include <functional>
#include <optional>
#include <utility>

namespace ws::linuxfit {

inline const QStringList& capabilityIds()
{
    static const QStringList ids = QStringLiteral(
        "hotkeys modifiers windows pointer overlays grab cast clipboard input session secrets shell files").split(u' ');
    return ids;
}
inline const QStringList& desktopIds()
{
    static const QStringList ids = QStringLiteral("kde gnome xfce cinnamon mate lxqt sway labwc hyprland").split(u' ');
    return ids;
}

inline QString tr(const char* text) { return QCoreApplication::translate("DesktopFit", text); }

inline QString desktopName(const QString& id)
{
    if (id == u"kde") return QStringLiteral("KDE");
    if (id == u"gnome") return QStringLiteral("GNOME");
    if (id == u"xfce") return QStringLiteral("Xfce");
    if (id == u"lxqt") return QStringLiteral("LXQt");
    if (id == u"mate") return QStringLiteral("MATE");
    if (id == u"cinnamon") return QStringLiteral("Cinnamon");
    if (id == u"sway") return QStringLiteral("Sway");
    if (id == u"hyprland") return QStringLiteral("Hyprland");
    return id;
}
inline QString capabilityName(const QString& id)
{
    static const QList<std::pair<const char*, const char*>> names {
        {"hotkeys", QT_TRANSLATE_NOOP("DesktopFit", "全局快捷键")},
        {"modifiers", QT_TRANSLATE_NOOP("DesktopFit", "双击修饰键")},
        {"windows", QT_TRANSLATE_NOOP("DesktopFit", "窗口列表")},
        {"pointer", QT_TRANSLATE_NOOP("DesktopFit", "指针位置")},
        {"overlays", QT_TRANSLATE_NOOP("DesktopFit", "浮动窗口")},
        {"grab", QT_TRANSLATE_NOOP("DesktopFit", "截图")},
        {"cast", QT_TRANSLATE_NOOP("DesktopFit", "录屏")},
        {"clipboard", QT_TRANSLATE_NOOP("DesktopFit", "后台剪贴板")},
        {"input", QT_TRANSLATE_NOOP("DesktopFit", "模拟键鼠")},
        {"session", QT_TRANSLATE_NOOP("DesktopFit", "锁屏与空闲检测")},
        {"secrets", QT_TRANSLATE_NOOP("DesktopFit", "密码保管")},
        {"shell", QT_TRANSLATE_NOOP("DesktopFit", "系统操作")},
        {"files", QT_TRANSLATE_NOOP("DesktopFit", "文件管理器集成")},
    };
    for (const auto& entry : names)
        if (id == QLatin1StringView(entry.first)) return tr(entry.second);
    return id;
}

struct Fit {
    QStringList desktops; // 空：不限
    QList<std::pair<QString, QString>> minDesktop; // {桌面, 版本}
    QStringList needs; // 清单里的 requires
    friend bool operator==(const Fit&, const Fit&) = default;
};

// 格式错误时返回空并写明原因。不认识的键忽略。
inline std::optional<Fit> parse(const QJsonValue& value, QString* error)
{
    const auto fail = [&](const QString& why) -> std::optional<Fit> {
        if (error) *error = why;
        return std::nullopt;
    };
    if (!value.isObject()) return fail(QStringLiteral("linux 要是对象"));
    const QJsonObject object = value.toObject();
    Fit fit;
    const auto list = [&](const QString& key, const QStringList& allowed, QStringList& out) {
        const QJsonValue v = object.value(key);
        if (v.isUndefined()) return true;
        if (!v.isArray() || v.toArray().isEmpty()) return false;
        for (const QJsonValue item : v.toArray()) {
            if (!item.isString() || !allowed.contains(item.toString())) return false;
            if (!out.contains(item.toString())) out << item.toString();
        }
        return true;
    };
    if (!list(QStringLiteral("desktops"), desktopIds(), fit.desktops))
        return fail(QStringLiteral("linux.desktops 要是非空数组，可用值：%1").arg(desktopIds().join(u' ')));
    if (!list(QStringLiteral("requires"), capabilityIds(), fit.needs))
        return fail(QStringLiteral("linux.requires 要是非空数组，可用值：%1").arg(capabilityIds().join(u' ')));
    if (const QJsonValue v = object.value(QStringLiteral("minDesktop")); !v.isUndefined()) {
        const QJsonObject versions = v.toObject();
        if (!v.isObject() || versions.isEmpty()) return fail(QStringLiteral("linux.minDesktop 要是 {桌面: 版本}"));
        for (auto it = versions.begin(); it != versions.end(); ++it) {
            const QString version = it.value().toString();
            qsizetype suffix = 0;
            if (!desktopIds().contains(it.key()) || version.isEmpty()
                || QVersionNumber::fromString(version, &suffix).isNull() || suffix != version.size())
                return fail(QStringLiteral("linux.minDesktop.%1 要是像 6.6 这样的版本号").arg(it.key()));
            if (!fit.desktops.isEmpty() && !fit.desktops.contains(it.key()))
                return fail(QStringLiteral("linux.minDesktop.%1 不在 linux.desktops 里").arg(it.key()));
            fit.minDesktop.append({it.key(), version});
        }
    }
    return fit;
}

// 参数是要查的能力名；返回 desktop::info() 的结构。没有设置时（测试、别的程序）不限制插件。
inline std::function<QJsonObject(const QStringList&)>& provider()
{
    static std::function<QJsonObject(const QStringList&)> held;
    return held;
}
inline QJsonObject info()
{
    return provider() ? provider()(capabilityIds()) : QJsonObject {};
}

// 不满足时给用户看的一句原因，满足时为空。读不出当前桌面或版本时不拦。
inline QString problem(const Fit& fit, const QJsonObject& facts)
{
    const QJsonObject desktop = facts.value(QStringLiteral("desktop")).toObject();
    const QString id = desktop.value(QStringLiteral("id")).toString();
    const QString version = desktop.value(QStringLiteral("version")).toString();
    if (!id.isEmpty() && !fit.desktops.isEmpty() && !fit.desktops.contains(id)) {
        QStringList names;
        for (const QString& one : fit.desktops) names << desktopName(one);
        return tr("只支持 %1 桌面，当前是 %2").arg(names.join(tr("、")), desktopName(id));
    }
    for (const auto& [wanted, minimum] : fit.minDesktop) {
        if (wanted == id && !version.isEmpty()
            && QVersionNumber::compare(QVersionNumber::fromString(version), QVersionNumber::fromString(minimum)) < 0)
            return tr("需要 %1 %2 或更新，当前是 %3").arg(desktopName(id), minimum, version);
    }
    const QJsonObject capabilities = facts.value(QStringLiteral("capabilities")).toObject();
    QStringList missing;
    for (const QString& one : fit.needs) {
        const QString state = capabilities.value(one).toObject().value(QStringLiteral("state")).toString();
        if (state == u"unsupported" || state == u"failed") missing << capabilityName(one);
    }
    return missing.isEmpty() ? QString() : tr("当前桌面缺少需要的能力：%1").arg(missing.join(tr("、")));
}
inline QString problem(const std::optional<Fit>& fit)
{
    return fit && provider() ? problem(*fit, provider()(fit->needs)) : QString();
}

// 适用范围标签。只声明了能力的插件随能力走，仍算通用。
inline QString scope(const std::optional<Fit>& fit)
{
    if (!fit || fit->desktops.isEmpty()) return tr("通用");
    QStringList names;
    for (const QString& one : fit->desktops) names << desktopName(one);
    return names.join(u" / ");
}
}
