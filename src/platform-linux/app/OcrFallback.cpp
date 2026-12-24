#include "platform/TextRecognizer.h"
#include "platform/PaddleOcr.h"
#include "Unsupported.h"
namespace ws {
auto takeCrashedReading(const QString &, const QString &) -> CrashedReading
{
    unsupported("takeCrashedReading");
    return {};
}

auto PaddleOcr::tryReadingModel(const QString &, const QString &, const QString &, QString *problem) -> bool
{
    unsupported("PaddleOcr::tryReadingModel");
    if (problem) *problem = QStringLiteral("not implemented on Linux: PaddleOcr::tryReadingModel");
    return false;
}

TextRecognizer::TextRecognizer(QObject* parent) : QObject(parent), m_paddle(false)
{
    unsupported("TextRecognizer::TextRecognizer");
}
TextRecognizer::~TextRecognizer() = default;
void TextRecognizer::cancel() { unsupported("TextRecognizer::cancel"); }
void TextRecognizer::setGuardFile(const QString& file) { m_guardFile = file; }
QString TextRecognizer::engine() const { unsupported("TextRecognizer::engine"); return {}; }
void TextRecognizer::read(qint64 id, const QString&, bool)
{
    unsupported("TextRecognizer::read");
    emit done(id, {}, false);
}
bool TextRecognizer::refreshEngine() { unsupported("TextRecognizer::refreshEngine"); return false; }

} // namespace ws
