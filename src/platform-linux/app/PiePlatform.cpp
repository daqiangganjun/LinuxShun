#include "PiePlatform.h"
#include "Desktop.h"
#include "desktop/Overlays.h"
#include "desktop/Select.h"
#include "DropPie.h"
#include <QDirIterator>
#include <QCursor>
#include <QShortcut>
#include <QStorageInfo>

using namespace Qt::StringLiterals;
namespace ws {
namespace pieplatform {
QScreen* screen() { return activeOutput(); }
void setup(QQuickWindow* window)
{
    auto& overlays=desktop::get<desktop::Overlays>();
    auto role=overlays.role(window);
    role.scope=u"linuxshun-pie"_s;
    role.level=desktop::Role::Overlay;
    role.reserve=-1;
    role.keys=desktop::Role::Exclusive;
    role.activate=true;
    overlays.apply(window,nullptr,role);
    QObject::connect(window,&QWindow::activeChanged,window,[window] {
        if (window->isActive()) {
            auto& overlays=desktop::get<desktop::Overlays>();
            auto role=overlays.role(window);
            role.keys=desktop::Role::OnDemand;
            overlays.apply(window,nullptr,role);
            window->update();
        }
    });
}
QString volume(const QString& name)
{
    QString volume;
    for (const auto& mount : selectableVolumes()) {
        if ((mount.root==u"/" || name==mount.root || name.startsWith(mount.root+u'/')) && mount.root.size()>volume.size())
            volume=mount.root;
    }
    return volume;
}
bool remote(const QString& name)
{
    const auto type=QStorageInfo(name).fileSystemType();
    return type=="nfs" || type=="nfs4" || type=="cifs" || type.startsWith("fuse.");
}
QStringList children(const QString& folder,qsizetype limit)
{
    QStringList names;
    QDirIterator it(folder,QDir::Dirs|QDir::NoDotAndDotDot);
    while (it.hasNext() && names.size()<limit) { it.next(); names.append(it.fileName()); }
    names.sort();
    return names;
}
}

void App::showDropPie()
{
    if (m_dropPie && m_dropPie->picking()) { m_dropPie->cancel(); return; }
    auto open=[this](const QStringList& paths) {
        if (paths.empty()) {
            showDesktopError(tr("请在搜索结果中选择本机文件，或授权模拟键盘后在文件管理器中选中文件。"));
            return;
        }
        if (!m_dropPie) {
            auto notify=[](const QString& title,const QString& message) {
                QMetaObject::invokeMethod(qApp,[=]{showDesktopError(title+u' '+message);},Qt::QueuedConnection);
            };
            auto* pie=new DropPie(m_favorites.get(),m_places.get(),nullptr,notify,this);
            QQmlComponent component(m_qml.get(),u"LinuxShun"_s,u"DropPieWindow"_s);
            auto* window=qobject_cast<QQuickWindow*>(component.createWithInitialProperties({{u"dropPie"_s,QVariant::fromValue(pie)}}));
            if (!window) {
                qWarning() << "Cannot create pie" << component.errorString();
                delete pie;
                showDesktopError(tr("收藏圆盘无法加载，请检查安装文件。"));
                return;
            }
            window->QObject::setParent(pie);
            m_dropPie=pie;
            m_dropPieWindow=window;
            pie->setWindow(window);
            for (const bool back : {false,true}) {
                auto* shortcut=new QShortcut(QKeySequence(back ? Qt::Key_Backtab : Qt::Key_Tab),window);
                connect(shortcut,&QShortcut::activated,pie,[pie,back]{pie->pageKey(back);});
            }
        }
        auto* window=m_dropPieWindow.data();
        auto* screen=activeOutput();
        if (!screen) return showDesktopError(tr("无法取得当前屏幕。"));
        auto& overlays=desktop::get<desktop::Overlays>();
        auto role=overlays.role(window);
        role.keys=desktop::Role::Exclusive;
        overlays.apply(window,screen,role);
        window->setScreen(screen);
        auto pt=QCursor::pos(screen);
        if (pt.isNull() || !screen->availableGeometry().contains(pt)) pt=screen->availableGeometry().center();
        std::vector<std::wstring> items;
        for (const auto& path : paths) items.push_back(path.toStdWString());
        m_dropPie->openFor({pt.x(),pt.y()},items);
    };
    if (m_window && m_window->isActive()) {
        auto rows=m_launcher->results()->selection();
        if (rows.empty()) {
            if (auto* current=m_launcher->results()->at(m_launcher->currentRow())) rows.append(*current);
        }
        QStringList paths;
        for (const auto& row : rows) if (row.path.startsWith(u'/')) paths.append(row.path);
        open(paths);
    } else if (m_clipWatcher) {
        m_clipWatcher->selectedFiles(open);
    } else open({});
}
}
