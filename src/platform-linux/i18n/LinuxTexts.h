#pragma once
#include <QCoreApplication>
#include <QHash>
#include <QPointer>
#include <QTranslator>

namespace ws::linuxtexts {
// 上游目录里没有的文案问到这里。俄语界面也用英文，不回落到中文。
class Fallback final : public QTranslator {
public:
    using QTranslator::QTranslator;
    bool isEmpty() const override { return false; }
    QString translate(const char*,const char* source,const char*,int) const override
    {
        static constexpr struct { const char *source, *text; } entries[] {
#include "Texts.inc"
        };
        static const auto table=[] {
            QHash<QByteArray,const char*> found;
            for (const auto& entry : entries) found.insert(entry.source,entry.text);
            return found;
        }();
        const auto text=table.value(QByteArray::fromRawData(source,qstrlen(source)));
        return text ? QString::fromUtf8(text) : QString();
    }
};
// 后装的翻译先查，所以要在主目录之前安装。
inline void use(bool on)
{
    static QPointer<Fallback> current;
    if (!on) delete current.data();
    else if (!current) {
        current=new Fallback(QCoreApplication::instance());
        QCoreApplication::installTranslator(current);
    }
}
}
