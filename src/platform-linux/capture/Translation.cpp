#include "Platform.h"
#include "CaptureOcr.h"
#include "Protocol.h"
#include "Jobs.h"
#include "TranslationService.h"
#include <QSettings>
#include <QUuid>

namespace ws::captureplugin {
using namespace Qt::StringLiterals;
void CaptureApp::translateTool(const QJsonObject& args, Protocol::Reply reply, bool pinRequest)
{
    const auto cancel = pinRequest ? m_translateCancel : std::make_shared<std::atomic<bool>>(false);
    if (!pinRequest && m_captureOcr) {
        auto* reader=m_captureOcr.get();
        connect(reader,&capture::CaptureOcr::translationChanged,reader,[cancel]{ *cancel=true; },Qt::SingleShotConnection);
    }
    if (!cancel || cancel->load())
        return;
    auto checked = [cancel, reply](const QJsonValue& value, const QString& error) {
        if (reply)
            reply(cancel->load() ? QJsonValue() : value, cancel->load() ? u"Cancelled"_s : error);
    };
    if (!standalone) {
        auto request = args;
        const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        request.insert(u"requestId"_s, id);
        auto* watch = new QTimer(this);
        connect(watch, &QTimer::timeout, this, [this, watch, id, cancel] {
            if (!cancel->load()) return;
            watch->stop();
            watch->deleteLater();
            m_protocol.tool(u"translate_text"_s, {{u"cancel"_s, id}});
        });
        watch->start(15);
        m_protocol.tool(u"translate_text"_s, request, [watch=QPointer(watch), checked](const QJsonValue& value, const QString& error) {
            if (!watch) return;
            watch->stop();
            watch->deleteLater();
            checked(value, error);
        });
        return;
    }
    QString ini = QDir(m_dataDir).filePath(u"linuxshun.ini"_s);
    if (QFileInfo(m_dataDir).fileName() == u"linuxshun.capture.data")
        ini = QDir(m_dataDir).absoluteFilePath(u"../../linuxshun/linuxshun.ini"_s);
    if (!QFileInfo::exists(ini))
        ini = QSettings(QSettings::IniFormat, QSettings::UserScope, u"linuxshun"_s, u"linuxshun"_s).fileName();
    capture::dispatch(this, [ini, args, cancel] { return translateWords(ini, args.value(u"text"_s).toString(), cancel); },
        [checked](const QJsonObject& value) { checked(value, {}); });
}
}
