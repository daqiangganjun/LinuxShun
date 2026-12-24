#include "WebCodec.h"
#include <QDebug>
#include <QHash>
#include <QStringDecoder>

namespace ws::webcodec {
std::optional<QString> decode(QByteArrayView bytes, unsigned page, bool strict)
{
    static const QHash<unsigned, QByteArray> codecs {
        {936, "GBK"}, {65001, "UTF-8"}, {54936, "GB18030"}, {950, "Big5"}, {932, "Shift_JIS"}, {949, "CP949"},
        {20932, "EUC-JP"}, {28592, "ISO-8859-2"}, {28595, "ISO-8859-5"}, {28605, "ISO-8859-15"},
        {20866, "KOI8-R"}, {21866, "KOI8-U"}, {874, "windows-874"}
    };
    const auto name = page >= 1250 && page <= 1258 ? "windows-" + QByteArray::number(page) : codecs.value(page);
    QStringDecoder decoder(name.constData(), QStringConverter::Flag::Stateless);
    if (name.isEmpty() || !decoder.isValid()) {
        qWarning("Unsupported web code page: %u", page);
        return std::nullopt;
    }
    const QString text = decoder(bytes);
    if (!strict) return text;
    if (decoder.hasError() || (!bytes.isEmpty() && text.isEmpty())) {
        qWarning("Invalid or incomplete bytes for code page: %u", page);
        return std::nullopt;
    }
    return text;
}
}
