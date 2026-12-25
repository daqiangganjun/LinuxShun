#pragma once
// 产品名称、作者、主页和界面文字改写。上游文案原样编译，显示前在这里换名称和平台说法。
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QRegularExpression>
#include <array>
#include <QString>

namespace ws::brand {

inline constexpr auto kName = "LinuxShun";
inline constexpr auto kAuthor = "daqiangganjun";
inline constexpr auto kRepository = "https://github.com/daqiangganjun/LinuxShun";
inline constexpr auto kUpstream = "https://github.com/LingCore/WinShun";

struct Override {
    const char *source, *zh, *en;
};

inline const Override* overrideFor(const char* source)
{
    static constexpr Override entries[] {
#include "Overrides.inc"
    };
    static const auto table = [] {
        QHash<QByteArray, const Override*> found;
        for (const auto& entry : entries) found.insert(entry.source, &entry);
        return found;
    }();
    return table.value(QByteArray::fromRawData(source, qstrlen(source)));
}

// language 是 zh、en 或 ru，指 text 本身的语言。
inline QString rewrite(QString text, QLatin1StringView language)
{
    struct Term {
        const char *language, *pattern, *replacement;
    };
    static constexpr Term entries[] {
#include "Terms.inc"
    };
    static const auto terms = [] {
        QList<std::pair<QRegularExpression, QString>> built[3];
        for (const auto& t : entries)
            built[t.language[0] == 'z' ? 0 : t.language[0] == 'e' ? 1 : 2].append(
                {QRegularExpression(QString::fromUtf8(t.pattern)), QString::fromUtf8(t.replacement)});
        return std::array {built[0], built[1], built[2]};
    }();
    for (const auto& [pattern, replacement] : terms[language.startsWith(u'z') ? 0 : language.startsWith(u'e') ? 1 : 2])
        text.replace(pattern, replacement);
    return text;
}

// 不经过翻译的文字（清单、协议说明、中英混排）用它：两套规则都过一遍。
inline QString rewrite(const QString& text)
{
    using namespace Qt::StringLiterals;
    return rewrite(rewrite(text, "zh"_L1), "en"_L1);
}

// 协议元数据里给人和 AI 读的字段。键名、枚举值和用户数据不动。
inline QJsonValue metadata(const QJsonValue& value, bool readable = false)
{
    using namespace Qt::StringLiterals;
    if (value.isString()) return readable ? QJsonValue(rewrite(value.toString())) : value;
    if (value.isArray()) {
        QJsonArray array;
        for (const auto& item : value.toArray()) array.append(metadata(item, readable));
        return array;
    }
    if (!value.isObject()) return value;
    QJsonObject object = value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it)
        *it = metadata(*it, it.key() == u"title" || it.key() == u"description" || it.key() == u"instructions" || it.key() == u"text");
    return object;
}

inline QJsonObject metadata(const QJsonObject& object) { return metadata(QJsonValue(object)).toObject(); }

} // namespace ws::brand
