#include "EditorDevices.h"
#include "Devices.h"
#include "Grant.h"
#include "GestureEditor.h"
#include <QFileDialog>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <QProcess>
#include <QGuiApplication>
#include "../plugins/Desktop.h"
#include <windows.h>

using namespace Qt::StringLiterals;
namespace desktop {
void watchPrograms(QObject*)
{
    if (qGuiApp->platformName()==u"wayland") ws::plugins::desktop();
}
QString programId(const QString& path)
{
    const QFileInfo info(path);
    if (info.suffix()==u"desktop" && info.isFile()) return info.completeBaseName().toLower();
    const QString executable=info.canonicalFilePath();
    if (!info.isExecutable() || executable.isEmpty() || !info.isFile()) return {};
    QSet<QString> ids;
    if (qGuiApp->platformName()==u"wayland") for (auto w:ws::plugins::desktop().windows()) {
        if (w->isValid() && w->pid() && !w->appId().isEmpty() &&
            QFileInfo(u"/proc/%1/exe"_s.arg(w->pid())).canonicalFilePath()==executable)
            ids.insert(w->appId().toLower());
    }
    if (!ids.isEmpty()) return ids.size()==1?*ids.begin():QString{};
    for (const auto& dir:QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation)) {
        for (const auto& entry:QDir(dir).entryInfoList({u"*.desktop"_s},QDir::Files)) {
            QSettings file(entry.absoluteFilePath(),QSettings::IniFormat);
            auto args=QProcess::splitCommand(file.value(u"Desktop Entry/Exec"_s).toString());
            if (!args.isEmpty() && QFileInfo(QStandardPaths::findExecutable(args.front())).canonicalFilePath()==executable)
                ids.insert(entry.completeBaseName().toLower());
        }
    }
    return ids.size()==1?*ids.begin():QString{};
}
QStringList programs()
{
    QStringList result;
    if (qGuiApp->platformName()==u"wayland") for (auto w:ws::plugins::desktop().windows()) {
        if (w->isValid() && w->pid()!=getpid() && !w->appId().isEmpty() && !w->skipTaskbar())
            result.append(w->appId().toLower());
    }
    result.removeDuplicates();
    return result;
}
}

namespace ws::gestureseditor {
QVariantList GestureEditor::devices() const
{
    QVariantList result;
    if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED") || qGuiApp->platformName()!=u"wayland") return result;
    for (auto& mouse:mouse::enumerate())
        result.append(QVariantMap{{u"id"_s,QString::fromStdString(mouse.id)},{u"name"_s,
            QString::fromStdString(mouse.name+" ("+mouse.node+")")}});
    return result;
}
// 当前所选鼠标对应的授权摘要。鼠标不在或助手未安装时为空。
QString GestureEditor::rememberToken() const
{
    if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED")) return {};
    const auto id=m_mouse.toStdString();
    const auto list=mouse::enumerate();
    if (std::ranges::count_if(list,[&](auto& d){return d.id==id;})!=1) return {};
    return QString::fromStdString(mouse::grant::token(getuid(),mouse::grant::fileDigest(mouse::grant::helperPath),id));
}
bool GestureEditor::remembered() const
{
    const auto record=mouse::grant::recorded({},getuid());
    return record && record->device==m_mouse.toStdString() && canRemember()
        && record->helper==mouse::grant::fileDigest(mouse::grant::helperPath);
}
bool GestureEditor::canRemember() const {return !rememberToken().isEmpty();}
bool GestureEditor::rememberStale() const
{
    return mouse::grant::recorded({},getuid()) && !remembered();
}
void GestureEditor::setRemember(bool on)
{
    if (m_rememberBusy) return;
    QStringList args{u"--disable-internal-agent"_s,QString::fromLatin1(mouse::grant::helperPath)};
    if (on) {
        const auto token=rememberToken();
        if (token.isEmpty()) return;
        args<<u"--grant"_s<<token;
    } else args<<u"--forget"_s;
    m_rememberNote.clear();
    m_rememberBusy=true;
    emit deviceChanged();
    auto* job=new QProcess(this);
    auto finish=[this,job,on](int code) {
        job->deleteLater();
        m_rememberBusy=false;
        if (code==126 || code==127) m_rememberNote=on
            ?tr("没有获得管理员授权，授权没有记住。请确认 KDE 授权代理正在运行后重试。")
            :tr("没能撤销记住的授权（系统拒绝）。请重试并在弹窗中授权。");
        else if (code) m_rememberNote=tr("记住授权的操作失败（%1）。请确认所选鼠标在线，且当前是本机的 Wayland 会话。").arg(code);
        emit deviceChanged();
    };
    connect(job,&QProcess::finished,this,[finish](int code,QProcess::ExitStatus status){finish(status==QProcess::NormalExit?code:-1);});
    connect(job,&QProcess::errorOccurred,this,[finish](QProcess::ProcessError e){if (e==QProcess::FailedToStart) finish(127);});
    job->start(u"/usr/bin/pkexec"_s,args);
}
void GestureEditor::chooseMouse(const QString& id)
{
    m_rememberNote.clear();
    m_mouse=id;
    emit deviceChanged();
    emit saveRequested({{u"mouse"_s,id}});
}
void GestureEditor::enableKeyboard(bool enabled)
{
    m_keyboard=enabled;
    emit deviceChanged();
    emit saveRequested({{u"keyboard"_s,enabled}});
}
void GestureEditor::enablePointer(bool enabled)
{
    m_pointer=enabled;
    emit deviceChanged();
    emit saveRequested({{u"pointer"_s,enabled}});
}
}
namespace ws::shell {
QString pickFile(HWND,const QString& title,const std::vector<std::pair<QString,QString>>&)
{
    return QFileDialog::getOpenFileName(nullptr,title);
}
QString pickFolder(HWND,const QString& title,const QString& start)
{
    return QFileDialog::getExistingDirectory(nullptr,title,start);
}
}
