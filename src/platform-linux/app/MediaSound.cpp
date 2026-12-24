#include "CopySound.h"
#include "Desktop.h"
#include <QSoundEffect>
#include <QAudioDevice>
#include <QMediaDevices>

namespace ws {
std::chrono::milliseconds CopySound::userIdle()
{
    const auto since=qApp->property("desktopIdleSince").toULongLong();
    return std::chrono::milliseconds(since ? steadyMs()-since : 0);
}

void CopySound::play()
{
    if (isolatedTest() || QGuiApplication::platformName()!=QStringLiteral("wayland")) {
        qApp->setProperty("copyCueRequested",true);
        return;
    }
    static QPointer<QSoundEffect> cue;
    if (!cue) {
        cue=new QSoundEffect(qApp);
        QObject::connect(cue,&QSoundEffect::statusChanged,qApp,[]{
            if (cue && cue->status()==QSoundEffect::Error) {
                qWarning("Clipboard sound could not be played");
                showDesktopError(QCoreApplication::translate("ws::App","复制提示音播放失败，请检查音频输出设备。"));
            }
        });
        cue->setSource(QUrl(QStringLiteral("qrc:/sounds/copy.wav")));
    }
    cue->play();
}
}
