#include "EditorDevices.h"
#include "Devices.h"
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
void GestureEditor::chooseMouse(const QString& id)
{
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
