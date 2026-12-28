#include <QBuffer>
#include "Desktop.h"
#include "desktop/Report.h"
#include "desktop/Info.h"
#include "HealthMonitor.h"
#include "ProfileSafety.h"
#include "Mounted.h"
#include "RemoteFs.h"
#include "ShareLister.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QtCore/private/qzipwriter_p.h>

using namespace Qt::StringLiterals;
namespace ws {
void Desktop::note(const char* name,int value)
{
    if (events.size()>=256) events.removeFirst();
    events.append(QJsonDocument(QJsonObject{{u"time"_s,QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {u"event"_s,QString::fromLatin1(name)},{u"value"_s,value}}).toJson(QJsonDocument::Compact));
}

void App::exportDiagnostics(std::function<void(const QString&)> done)
{
    const auto path=Settings::dataDir()+u"/LinuxShun-diagnostics.zip"_s;
    QJsonObject facts{{u"version"_s,qApp->applicationVersion()},{u"qt"_s,QString::fromLatin1(qVersion())},
        {u"renderer"_s,m_renderer},{u"platform"_s,QGuiApplication::platformName()},
        {u"clipboard"_s,m_clipWatcher->diagnosticStatus()},{u"shortcut_errors"_s,int(m_desktop->errors.size())},
        {u"index_state"_s,int(m_index->state())},{u"watch_limit"_s,m_index->watchLimitReached()},
        {u"storage_error"_s,m_index->property("storageError").toBool()}};
    // 网络共享只写状态和错误码，不写地址和账号。
    QJsonArray shares;
    for (const auto& s : m_index->shares().statuses())
        shares.append(QJsonObject{{u"dav"_s,!share::smbPath(s.path)},{u"state"_s,int(s.state)},{u"problem"_s,int(s.problem)},
            {u"error"_s,qint64(s.error)},{u"items"_s,qint64(s.items)},{u"watching"_s,s.watching}});
    facts.insert(u"shares"_s,shares);
    facts.insert(u"desktop"_s,desktop::report());
    facts.insert(u"system"_s,desktop::basics());
    facts.insert(u"smb_library"_s,net::available(net::Kind::Smb));
    facts.insert(u"mounted_away"_s,int(mounted::awayRoots().size()));
    // 只导出允许的结构化字段，不处理可能包含用户输入、路径或插件输出的原始日志。
    const auto timeline=m_desktop->events;
    QThreadPool::globalInstance()->start([self=QPointer(this),facts,timeline,path,done=std::move(done)]() mutable {
        auto memory=HealthMonitor::snapshot({},0,0,{});
        memory.remove(u"processes"_s);
        facts.insert(u"memory"_s,memory);
        QSaveFile output(path);
        bool ok=profile::safeFile(path) && output.open(QIODevice::WriteOnly);
        if (ok) {
            output.setPermissions(QFile::ReadOwner|QFile::WriteOwner);
            QByteArray bytes;
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::WriteOnly);
            QZipWriter zip(&buffer);
            zip.addFile(u"diagnostics.json"_s,QJsonDocument(facts).toJson());
            zip.addFile(u"events.jsonl"_s,timeline.join('\n'));
            zip.close();
            ok=zip.status()==QZipWriter::NoError && output.write(bytes)==bytes.size() && output.commit();
        }
        QMetaObject::invokeMethod(qApp,[self,ok,path,done]{
            if (!self) return;
            const auto error=ok ? QString() : tr("无法保存诊断包，请检查数据目录的权限、符号链接和可用空间。");
            if (done) done(error);
            if (self->m_settingsEditor) self->m_settingsEditor->finishDiagnosticsExport(error);
            if (!ok) qWarning("Diagnostic archive write failed");
            else if (!isolatedTest()) shell::reveal(path);
        },Qt::QueuedConnection);
    });
}
}
