#pragma once
#include "WindowDecor.h"
#include "WindowFrame.h"
#include "SystemTheme.h"
#include "PhosphorGlyph.h"
#include "StyleHook.h"
#include <QApplication>
#include <QFileDialog>
#include <QQuickWindow>
#include <QQuickImageProvider>
#include <QJsonObject>
#include <QStyleHints>
#include <QTimer>
#include <QDir>
#include <QFile>
#include <QQmlEngine>
#include <malloc.h>
#include <sys/resource.h>
#include <csignal>

namespace ws {
namespace pluginwindow {
#include "appearance.inc"
inline QStringList arguments()
{
    std::signal(SIGPIPE,SIG_IGN);
    QStringList args;
    QFile file(QStringLiteral("/proc/self/cmdline"));
    if (file.open(QIODevice::ReadOnly))
        for (const auto& arg:file.readAll().split('\0')) args.append(QString::fromUtf8(arg));
    return args;
}
inline QString applicationDir(const QStringList& args)
{
    int at=args.indexOf(QStringLiteral("--app-dir"));
    if (at>=0 && args.size()>at+1) return args.at(at+1);
    return QDir::cleanPath(QFileInfo(QFile::symLinkTarget(QStringLiteral("/proc/self/exe"))).path()+QStringLiteral("/../../../../bin"));
}
template<class... T> void prepare()
{
    WindowFrame::setIcon(QStringLiteral("qrc:/branding/logo.svg"));
    qmlRegisterTypesAndRevisions<SystemTheme,StyleHook,PhosphorGlyph,WindowFrame,T...>("LinuxShun",1);
    QDir resources(QStringLiteral(":/qt/qml/LinuxShun"));
    for (const auto& file:resources.entryList({QStringLiteral("ModelToolbar.qml"),QStringLiteral("Ocr*Pane.qml"),
         QStringLiteral("Ocr*Row.qml"),QStringLiteral("OcrIssuesPopup.qml")},QDir::Files)) {
        const auto name=file.chopped(4).toLatin1();
        if (qmlTypeId("LinuxShun",1,0,name.constData())<0)
            qmlRegisterType(QUrl(QStringLiteral("qrc:/qt/qml/LinuxShun/")+file),"LinuxShun",1,0,name.constData());
    }
}
}
class IdleTrim {
    QTimer timer;
public:
    IdleTrim(std::function<const char*()> busy,std::function<bool()> visible)
    {
        timer.setSingleShot(true);
        QObject::connect(&timer,&QTimer::timeout,[busy,visible] {
            if (!visible() && !busy()) malloc_trim(0);
        });
    }
    void used(){ timer.stop(); }
    void setTrimAbove(std::size_t value){ mallopt(M_TRIM_THRESHOLD,int(value)); }
    void poke(){ timer.start(3000); }
    void freed(){ malloc_trim(0); }
};
}
