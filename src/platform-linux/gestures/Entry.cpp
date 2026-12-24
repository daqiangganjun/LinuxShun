#include "Entry.h"
#include "Input.h"
#include <QRegularExpression>
#include <QDBusInterface>
#include <QDBusReply>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>
#include <QClipboard>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <thread>
#include <QThread>

using namespace Qt::StringLiterals;
namespace desktop {
int run(int argc,char** argv,std::function<int()> task)
{
    const bool paste=argc==3 && std::string_view(argv[1])=="--hold-paste";
    if (!paste && (argc!=2 || std::string_view(argv[1])!="--plugin")) return 2;
    signal(SIGPIPE,SIG_IGN);
    QGuiApplication app(argc,argv);
    app.setApplicationName(u"WinShunGestures"_s);
    app.setDesktopFileName(u"org.linuxshun.gestures"_s);
    app.setQuitOnLastWindowClosed(false);
    if (paste) return holdPaste(QString::fromLocal8Bit(argv[2]));
    std::thread sdk;
    QTimer::singleShot(0,&app,[&] {
        sdk=std::thread([&]{
            int status=1;
            try {status=task();}
            catch (...) {qWarning("Gesture plugin protocol failed");}
            QMetaObject::invokeMethod(&app,[status]{QCoreApplication::exit(status);});
        });
    });
    int result=app.exec();
    if (sdk.joinable()) sdk.join();
    return result;
}
void sync(std::function<void()> fn)
{
    if (QThread::currentThread()==qGuiApp->thread()) fn();
    else QMetaObject::invokeMethod(qGuiApp,std::move(fn),Qt::BlockingQueuedConnection);
}
bool paused(const std::wstring& path)
{
    struct stat st{};
    return !lstat(QFile::encodeName(QString::fromStdWString(path)),&st);
}
void pauseFile(const std::wstring& path,bool enabled)
{
    auto name=QFile::encodeName(QString::fromStdWString(path));
    if (!enabled) {
        if (unlink(name) && errno!=ENOENT) qWarning("Cannot clear gesture pause");
        return;
    }
    int fd=::open(name,O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC|O_WRONLY,0600);
    if (fd>=0) close(fd);
    else if (errno!=EEXIST) qWarning("Cannot persist gesture pause");
}
std::wstring expand(const std::wstring& source)
{
    QString text=QString::fromStdWString(source);
    if (text==u"~" || text.startsWith(u"~/")) text.replace(0,1,QDir::homePath());
    static const QRegularExpression var(QStringLiteral(R"(%([a-zA-Z_][a-zA-Z_0-9]*)%|\$\{([a-zA-Z_][a-zA-Z_0-9]*)\}|\$([a-zA-Z_][a-zA-Z_0-9]*))"));
    QString result;
    qsizetype offset=0;
    for (auto match:var.globalMatch(text)) {
        result+=text.mid(offset,match.capturedStart()-offset);
        const auto name=match.captured(match.lastCapturedIndex()).toUtf8();
        result+=qEnvironmentVariableIsSet(name)?qEnvironmentVariable(name):match.captured();
        offset=match.capturedEnd();
    }
    return (result+text.mid(offset)).toStdWString();
}
bool launch(const QString& exe,const QStringList& args)
{
    QProcess p;
    p.setProgram(exe);
    p.setArguments(args);
    p.setStandardInputFile(QProcess::nullDevice());
    p.setStandardOutputFile(QProcess::nullDevice());
    p.setStandardErrorFile(QProcess::nullDevice());
    return p.startDetached();
}
void command(const std::wstring& line,const std::wstring& words,bool,bool)
{
    runAction([line,words]{
        auto args=QProcess::splitCommand(QString::fromStdWString(line));
        if (args.isEmpty() || args.front().contains(u"{query}")) return actionFailed(u"command"_s,u"请填写固定的程序名，并把 {query} 单独放在参数位置。"_s);
        auto exe=QString::fromStdWString(expand(args.takeFirst().toStdWString()));
        if (QFileInfo(exe).isRelative()) exe=QStandardPaths::findExecutable(exe);
        for (auto& arg:args) {
            if (arg==u"{query}" && !args.contains(u"-c"_s) && !args.contains(u"--command"_s))
                arg=QString::fromStdWString(words);
            else if (arg.contains(u"{query}"))
                return actionFailed(u"argument"_s,u"请将 {query} 作为单独参数，不能放进解释器命令。"_s);
        }
        if (exe.isEmpty() || !launch(exe,args))
            actionFailed(u"launch"_s,u"命令启动失败，请确认程序路径与执行权限。"_s);
    });
}
void open(const std::wstring& target)
{
    runAction([target]{
        auto s=QString::fromStdWString(target);
        using Paths=QStandardPaths;
        if (s==u"shell:Downloads") s=Paths::writableLocation(Paths::DownloadLocation);
        if (s==u"shell:Personal") s=Paths::writableLocation(Paths::DocumentsLocation);
        if (s==u"shell:Desktop") s=Paths::writableLocation(Paths::DesktopLocation);
        if (s==u"shell:MyComputerFolder") s=u"/"_s;
        QUrl url;
        if (s==u"shell:RecycleBinFolder") url=QUrl(u"trash:/"_s);
        else if (gestures::isWebAddress(target)) {
            url=QUrl(s,QUrl::StrictMode);
            if (!url.isValid() || (url.scheme()!=u"https" && url.scheme()!=u"http"))
                return actionFailed(u"url"_s,u"地址格式无效，请使用 HTTP 或 HTTPS 网址。"_s);
        } else {
            if (!s.contains(u'/')) {
                auto desktop=Paths::locate(Paths::ApplicationsLocation,s.endsWith(u".desktop")?s:s+u".desktop"_s);
                s=desktop.isEmpty()?Paths::findExecutable(s):desktop;
            }
            QFileInfo file(s);
            if (!file.isAbsolute() || !file.exists())
                return actionFailed(u"path"_s,u"找不到文件或程序，请检查路径和环境变量。"_s);
            if (file.isFile() && file.suffix()==u"desktop") {
                QProcess gio;
                gio.start(u"/usr/bin/gio"_s,{u"launch"_s,file.absoluteFilePath()});
                if (!gio.waitForFinished(3000) || gio.exitCode()!=0)
                    actionFailed(u"desktop"_s,u"无法启动桌面应用，请检查 .desktop 的 Exec 和程序路径。"_s);
                return;
            }
            if (file.isFile() && file.isExecutable()) {
                if (!launch(file.absoluteFilePath(),QStringList()))
                    actionFailed(u"executable"_s,u"启动程序失败，请确认文件有执行权限。"_s);
                return;
            }
            url=QUrl::fromLocalFile(s);
        }
        if (!launch(u"/usr/bin/xdg-open"_s,{url.toString(QUrl::FullyEncoded)}))
            actionFailed(u"opener"_s,u"无法调用桌面打开方式，请检查 xdg-utils 和默认程序。"_s);
    });
}
void switchWindow(QString name)
{
    runAction([name] {
        QDBusInterface keys(u"org.kde.kglobalaccel"_s,u"/component/kwin"_s,u"org.kde.kglobalaccel.Component"_s);
        keys.setTimeout(400);
        if (keys.call(u"invokeShortcut"_s,name).type()==QDBusMessage::ErrorMessage)
            actionFailed(u"kwin"_s,u"切换失败，请在 KDE 快捷键中确认 KWin 动作存在。"_s);
    });
}
void brightness(int delta)
{
    runAction([delta]{
        QDBusInterface control(u"org.kde.Solid.PowerManagement"_s,u"/org/kde/Solid/PowerManagement/Actions/BrightnessControl"_s,
                               u"org.kde.Solid.PowerManagement.Actions.BrightnessControl"_s);
        control.setTimeout(300);
        QDBusReply<int> level=control.call(u"brightness"_s),max=control.call(u"brightnessMax"_s);
        if (!level.isValid() || !max.isValid() || max.value()<=0)
            return actionFailed(u"brightness read"_s,u"读不到亮度，请检查 PowerDevil 和显示器 DDC/CI 设置。"_s);
        auto n=std::clamp(level.value()+qRound(max.value()*delta/100.),0,max.value());
        if (control.call(u"setBrightness"_s,n).type()==QDBusMessage::ErrorMessage)
            actionFailed(u"brightness write"_s,u"亮度设置失败，请检查 KDE 电源管理服务。"_s);
    });
}
void lock(){powerCall(u"Lock"_s);}
bool copyCode(const gestures::QrCode& code)
{
    int scale=std::max(1,512/(code.size+8));
    int w=(code.size+8)*scale;
    QImage image(w,w,QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter p(&image);
    for (int y=0;y<code.size;++y) for (int x=0;x<code.size;++x)
        if (code.dark(x,y)) p.fillRect((x+4)*scale,(y+4)*scale,scale,scale,Qt::black);
    p.end();
    return publishCode(image);
}
}
