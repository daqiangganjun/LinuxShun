#pragma once
#include "../brand/Brand.h"
#include "NativeWords.h"
#include <QCoreApplication>
#include <QDebug>
#include <QMutex>
#include <QHash>
#include <QPointer>
#include <QTranslator>

namespace ws::linuxtexts {
// 界面文字的统一出口，中文界面也装它：先问本语言的目录和 Linux 对照表，再按 brand 的规则改写名称和平台说法。
class Translator final : public QTranslator {
public:
    Translator(const QTranslator* catalog, QLatin1StringView language, QObject* parent)
        : QTranslator(parent), m_catalog(catalog), m_language(language) {}
    bool isEmpty() const override { return false; }
    QString translate(const char* context, const char* source, const char* disambiguation, int n) const override
    {
        const bool chinese = m_language == QLatin1StringView("zh");
        const bool russian = m_language == QLatin1StringView("ru");
        if (const auto* other = otherDesktop(source); other && !native(other->capability))
            return QString::fromUtf8(russian ? other->ru : chinese ? other->zh : other->en);
        if (const auto* fixed = brand::overrideFor(source)) {
            const char* own = russian ? russianText(source) : nullptr;
            return QString::fromUtf8(own ? own : chinese ? fixed->zh : fixed->en);
        }
        auto spoken = m_language;
        QString text = m_catalog ? m_catalog->translate(context, source, disambiguation, n) : QString();
        if (!chinese && text.isNull()) {
            // 上游目录里没有的文案问到这里。俄语缺条目时用英文，不回落到中文。
            if (const char* added = russian ? russianText(source) : nullptr) {
                text = QString::fromUtf8(added);
            } else if (const char* english = linuxText(source)) {
                text = QString::fromUtf8(english);
                spoken = QLatin1StringView("en");
            }
        }
        const bool untranslated = text.isNull();
        const QString base = untranslated ? QString::fromUtf8(source) : text;
        if (untranslated) spoken = QLatin1StringView("zh");
        const QMutexLocker lock(&m_lock);
        auto cached = m_rewritten.constFind(base);
        if (cached == m_rewritten.constEnd()) cached = m_rewritten.insert(base, brand::rewrite(base, spoken));
        // 没改动时交回原样：空结果让 Qt 继续问别的翻译器。
        return *cached == base ? text : *cached;
    }
private:
    struct Entry { const char *source, *text; };
    template<size_t N> static QHash<QByteArray, const char*> index(const Entry (&entries)[N])
    {
        QHash<QByteArray, const char*> found;
        for (const auto& entry : entries) found.insert(entry.source, entry.text);
        return found;
    }
    struct Other { const char *capability, *source, *zh, *en, *ru; };
    static const Other* otherDesktop(const char* source)
    {
        static constexpr Other entries[] {
#include "DesktopTexts.inc"
        };
        static const auto table = [] {
            QHash<QByteArray, const Other*> found;
            for (const auto& entry : entries) found.insert(entry.source, &entry);
            return found;
        }();
        return table.value(QByteArray::fromRawData(source, qstrlen(source)));
    }
    static const char* linuxText(const char* source)
    {
        static constexpr Entry entries[] {
#include "Texts.inc"
        };
        static const auto table = index(entries);
        return table.value(QByteArray::fromRawData(source, qstrlen(source)));
    }
    static const char* russianText(const char* source)
    {
        static constexpr Entry entries[] {
#include "TextsRu.inc"
        };
        static const auto table = index(entries);
        return table.value(QByteArray::fromRawData(source, qstrlen(source)));
    }
    QPointer<const QTranslator> m_catalog;
    QLatin1StringView m_language;
    mutable QMutex m_lock;
    mutable QHash<QString, QString> m_rewritten;
};

// catalog 由调用者持有，这里只向它查询，不单独安装。
inline void use(QTranslator& catalog, const QString& name, const QString& language)
{
    using namespace Qt::StringLiterals;
    static QPointer<Translator> current;
    delete current.data();
    const auto spoken = language == u"ru" ? "ru"_L1 : language == u"zh" ? "zh"_L1 : "en"_L1;
    const QTranslator* loaded = nullptr;
    if (language != u"zh") {
        const QString path = u":/i18n/"_s + name + u"_"_s + language + u".qm"_s;
        if (catalog.load(path)) loaded = &catalog;
        else qWarning() << "Missing translation" << path;
    }
    current = new Translator(loaded, spoken, QCoreApplication::instance());
    QCoreApplication::installTranslator(current);
}
}
