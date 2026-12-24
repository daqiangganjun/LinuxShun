#include "Platform.h"
#include "Capture.h"
#include "Protocol.h"
#include "Unsupported.h"

namespace ws::captureplugin {
void CaptureApp::unavailable(const char* name)
{
    unsupported(name);
    const auto message = tr("Linux 版暂未实现此功能");
    if (m_editor && m_editor->isOpen())
        emit m_editor->model()->notice(message);
    else if (m_pins && m_pins->count())
        m_pins->all().back()->note(message);
    if (!standalone)
        notify(tr("截图"), message);
}
void CaptureApp::editOcrText(const QString&) { unavailable("OCR"); }
void CaptureApp::ocrPressed(const QImage&, double, const QRect&) { unavailable("OCR"); }
void CaptureApp::readScreenText(const QImage&, double, const QRect&) { unavailable("OCR"); }
void CaptureApp::readScreenTable(const QImage&, double, const QRect&) { unavailable("table recognition"); }
void CaptureApp::captureOcrThen(const QImage&, double, const QRect&, OcrThen) { unavailable("OCR"); }
void CaptureApp::showCaptureOcr(const QImage&, double, const QRect&, const QStringList*, bool, const QString&) { unavailable("OCR"); }
void CaptureApp::showFormula(const QImage&, const QRect&) { unavailable("formula recognition"); }
void CaptureApp::translateInPlace(const QImage&, double, const QRect&) { unavailable("translation"); }
void CaptureApp::translatePin(capture::PinWindow*, bool) { unavailable("translation"); }
void CaptureApp::hangByUser(const QImage&, const QByteArray&) { unavailable("clothesline"); }
void CaptureApp::hangPicture(const QString&) { unavailable("clothesline"); }
void CaptureApp::addToCollage(const QImage&, const QRect&) { unavailable("collage"); }
void CaptureApp::togglePresenter() { unavailable("presenter"); }
bool CaptureApp::presenterOpen() const { return false; }
bool CaptureApp::lineOn() const { return m_settings.options().line; }
capture::SmartHooks CaptureApp::smartHooks() { return {}; }
}
void ws::captureplugin::CaptureApp::syncOcrBubbleWatch() { unsupported("OCR bubble"); }
void ws::captureplugin::CaptureApp::keepOcrPictureChoice() { unsupported("OCR"); }
