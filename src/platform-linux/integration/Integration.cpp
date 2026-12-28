#include "Bridge.h"
#include "app/Adaptation.h"
#include "ServiceMenus.h"
#include "desktop/FileManager.h"
#include "desktop/Hotkeys.h"
#include "desktop/ModifierKeys.h"
#include "desktop/ClipboardControl.h"
#include "i18n/NativeWords.h"
#include "desktop/Select.h"
#include "Accessibility.h"
#include "Probe.h"
#include "DialogHost.h"
#include "IndexService.h"
#include "FocusShortcut.h"
#include "desktop/Overlays.h"
#include "desktop/Select.h"
#include "Desktop.h"
#include "DesktopSearch.h"
#include "DialogBarSuggestions.h"
#include "platform/Paster.h"
#include <QDBusConnection>
#include <QBuffer>
#include <QDeadlineTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QStandardPaths>
#include <linux/input-event-codes.h>

using namespace Qt::StringLiterals;
namespace ws::monologo { QImage image(int,const QColor&); }
namespace ws::integration {
namespace {
QString config() { return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation); }
QString data() { return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation); }
QString root() { return QDir::cleanPath(QCoreApplication::applicationDirPath() + u"/.."_s); }
QString optionsFile() { return config() + u"/linuxshun/integration.ini"_s; }
bool ocrEnabled() { return QSettings(optionsFile(), QSettings::IniFormat).value(u"ocr"_s,true).toBool(); }
bool overrideEntry(const QString& relative, bool enabled)
{
    const auto file = data() + relative;
    const bool service = relative.startsWith(u"/kio/");
    const QByteArray block = service
        ? "[Desktop Entry]\nType=Service\nHidden=true\nX-LinuxShun-Override=true\n"
        : "[Desktop Entry]\nType=Application\nName=LinuxShun URL Handler\nHidden=true\nX-LinuxShun-Override=true\n";
    QFile current(file);
    if (QFileInfo(file).isSymLink()) return false;
    if (current.exists()) {
        if (current.size()!=block.size() || !current.open(QIODevice::ReadOnly) || current.readAll() != block) return false;
        return !enabled || current.remove();
    }
    if (enabled) return true;
    if (!QDir().mkpath(QFileInfo(file).path()) || !current.open(QIODevice::WriteOnly|QIODevice::NewOnly)) return false;
    return current.write(block) == block.size() && current.flush();
}

bool menu(const QString& command, bool enabled)
{
    return overrideEntry(u"/kio/servicemenus/linuxshun-"_s + command + u".desktop"_s,enabled);
}

bool previewMenuEnabled() { return QSettings(optionsFile(),QSettings::IniFormat).value(u"previewMenu"_s,true).toBool(); }

QPointer<plugin::Host> menuHost;
bool captureEnabled() { return menuHost && menuHost->catalog().enabled(u"linuxshun.capture"_s); }

class Options : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ocr READ ocr WRITE enable NOTIFY changed)
    Q_PROPERTY(bool previewMenu READ previewMenu WRITE enablePreviewMenu NOTIFY changed)
    Q_PROPERTY(bool access READ access WRITE allowAccess NOTIFY changed)
    Q_PROPERTY(QString accessProblem READ accessProblem NOTIFY changed)
public:
    Options() { connect(&accessibility(),&Accessibility::changed,this,&Options::changed); }
    Q_INVOKABLE bool supports(const QString& capability) const
    {
        using namespace ws::desktop;
        if (capability == u"modifiers") return bool(get<ModifierKeys>().support());
        if (capability == u"hotkeys") return bool(get<Hotkeys>().support());
        if (capability == u"clipboard") return bool(get<ClipboardControl>().support());
        if (capability == u"files") return bool(get<FileManager>().support());
        return ws::linuxtexts::native("windows"); // plasma：面板部件
    }
    bool access() const { return accessibility().enabled(); }
    QString accessProblem() const { return accessibility().problem(); }
    void allowAccess(bool on) { accessibility().setEnabled(on); }
    bool previewMenu() const { return previewMenuEnabled(); }
    void enablePreviewMenu(bool on) { apply(u"previewMenu"_s,u"show-preview"_s,on); }
    bool ocr() const { return ocrEnabled(); }
    void enable(bool on) { apply(u"ocr"_s,u"read-text"_s,on); }
    void apply(const QString& option,const QString& action,bool on)
    {
        QSettings file(optionsFile(), QSettings::IniFormat);
        file.setValue(option,on);
        file.sync();
        if (file.status() != QSettings::NoError || !menu(action,on && (action!=u"read-text" || captureEnabled())))
            showDesktopError(tr("Dolphin 菜单设置无法保存，请检查配置目录权限。"));
        emit changed();
    }
signals:
    void changed();
};
void registerOptions()
{
    qmlRegisterSingletonType<Options>("LinuxShun.Desktop",1,0,"DesktopOptions",
        [](QQmlEngine*,QJSEngine*) -> QObject* { return new Options; });
}
Q_COREAPP_STARTUP_FUNCTION(registerOptions)

class Panel : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.linuxshun.Search")
public:
    using QObject::QObject;
    Settings* settings;
    History* history;
    AppCatalog* apps;
    Favorites* favorites;
    std::function<void(QString)> command;
    QHash<QString,QString> programs;
signals:
    void AccessibilityChanged(bool enabled);
public slots:
    bool AccessibilityEnabled() const { return accessibility().enabled(); }
    void RequestAccessibility()
    {
        QTimer::singleShot(0,this,[this] {
            if (!paste::screenLocked() && !AccessibilityEnabled()) command(u"settings:integration,3"_s);
        });
    }
    void Open(const QString& text)
    {
        if (!paste::screenLocked()) command(text.isEmpty() ? u"show"_s : u"query:"_s + text.left(1024));
    }
    QString PanelData()
    {
        programs.clear();
        QJsonArray list;
        const auto catalog = apps->apps();
        const auto append = [&](const AppInfo& app) {
            if (list.size() == 5 || app.id.isEmpty() || programs.contains(app.id)) return;
            programs.insert(app.id,app.launchPath());
            list.append(QJsonObject{{u"name"_s,app.name},{u"id"_s,app.id},{u"icon"_s,desktopIcon(app.id)}});
        };
        if (catalog && !paste::screenLocked()) {
            if (settings->homeApps == u"favorites") {
                for (const auto& f : favorites->items())
                    if (f.kind == Favorite::Kind::App)
                        if (const auto* app = findApp(*catalog,f.path)) append(*app);
            } else if (settings->homeApps == u"frequent") {
                for (auto i : frequentApps(*catalog,*history,{},QDateTime::currentMSecsSinceEpoch(),5,settings->homeAppsHidden))
                    append(catalog->at(i));
            }
        }
        QString logo;
        if (settings->taskbarIcon==u"mono") {
            QBuffer bytes;
            bytes.open(QIODevice::WriteOnly);
            if (monologo::image(96,qApp->palette().color(QPalette::WindowText)).save(&bytes,"PNG"))
                logo=u"data:image/png;base64,"_s+QString::fromLatin1(bytes.data().toBase64());
        }
        return QString::fromUtf8(QJsonDocument(QJsonObject{{u"logo"_s,logo},{u"apps"_s,list},{u"style"_s,settings->taskbarSearchBoxStyle},
            {u"launcher"_s,root()+u"/share/applications/org.linuxshun.LinuxShun.desktop"_s}}).toJson(QJsonDocument::Compact));
    }
    void Launch(const QString& id)
    {
        if (paste::screenLocked() || !programs.contains(id)) return;
        if (launchDesktop(programs.value(id))) {
            if (settings->recordHistory) history->record(programs.value(id),QDateTime::currentMSecsSinceEpoch());
        } else showDesktopError(tr("常用应用未能启动，请检查应用是否已卸载。"));
    }
};

class Jump : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ rows NOTIFY entriesChanged)
public:
    using QObject::QObject;
    Desktop* desktop;
    Panel* panel;
    std::function<QQmlEngine*()> engine;
    QPointer<QQuickWindow> window;
    QVariantList entries;
    Probe probe{this};
    QTimer guard;
    FocusShortcut jumpKey{u"open82"_s,u"文件对话框跳转"_s,QKeySequence(Qt::CTRL|Qt::Key_G),this};
    FocusShortcut previewKey{u"open83"_s,u"预览选中的文件"_s,QKeySequence(Qt::CTRL|Qt::ALT|Qt::Key_Space),this};
    Front target;
    QJsonObject dialog;
    quint64 generation = 0;
    bool jumpEnabled = false, previewEnabled = false;
    bool copying = false, moving = false, returning = false;
    DialogHost* bar = nullptr;
    HWND handle = nullptr;                  // 前台对话框在搜索条里的句柄
    std::unique_ptr<QObject> following;     // 盯着它的位置和关闭
    qint64 lastDolphin = 0;
    QHash<QByteArray,QString> seen;         // 对话框上次自动转到的文件夹
    bool fromManager = false;
    bool warnedPermission = false;
    bool visible() const { return window && window->isVisible(); }
    QVariantList rows() const { return entries; }
    void update()
    {
        if (desktop->stopping) return;
        const auto& s = *panel->settings;
        if (!s.unread && QFileInfo::exists(root()+u"/share/kio/servicemenus/linuxshun-search-in.desktop"_s)) {
            const bool scripts=!qstrcmp(desktop::get<desktop::FileManager>().name(),"nautilus");
            bool ok = menu(u"search-in"_s,s.explorerMenu);
            const bool pictures=captureEnabled();
            QList<desktop::MenuEntry> builtin;
            if (scripts) {
                // Nautilus 没有随包安装的服务菜单，内置项和插件项一起写进脚本目录。
                const auto add=[&](bool on,const QString& command,const QString& title,const QString& english,
                                   const QString& mime,int limit) {
                    if (on) builtin.append({command,title,{},{QCoreApplication::applicationFilePath(),u"--"_s+command},
                                            {mime},english,limit});
                };
                add(s.explorerMenu,u"search-in"_s,u"用 LinuxShun 搜索此处"_s,u"Search here with LinuxShun"_s,u"inode/directory"_s,1);
                add(pictures && s.explorerPinPicture,u"pin"_s,u"贴到屏幕（LinuxShun）"_s,u"Pin to screen (LinuxShun)"_s,u"image/*"_s,100);
                add(pictures && ocrEnabled(),u"read-text"_s,u"识别文字（LinuxShun）"_s,u"Read text (LinuxShun)"_s,u"image/*"_s,1);
                add(previewMenuEnabled(),u"show-preview"_s,u"预览（LinuxShun）"_s,u"Preview (LinuxShun)"_s,u"application/octet-stream"_s,1);
            }
            ok &= updatePluginMenus(menuHost,std::move(builtin));
            ok &= menu(u"pin"_s,pictures && s.explorerPinPicture);
            ok &= menu(u"hang"_s,pictures && s.explorerHangPicture);
            ok &= menu(u"read-text"_s,pictures && ocrEnabled());
            ok &= menu(u"show-preview"_s,previewMenuEnabled());
            ok &= overrideEntry(u"/applications/org.linuxshun.URL.desktop"_s,s.uriProtocol);
            if (!ok) showDesktopError(tr("Dolphin 或链接菜单写入失败，请检查用户配置和数据目录权限。"));
        }
        if (!desktop->bind(81,s.taskbarWinS ? u"Meta+S"_s : QString(),[this]{panel->Open({});}))
            showDesktopError(tr("Meta+S 已被占用，请先在 KDE 系统设置中解除冲突。"));
        bar->apply();
        if (handle && s.dialogBar) bar->show(handle);
        const bool dialogs=s.dialogJump || s.dialogBar || s.dialogAutoJump;
        if (jumpEnabled != dialogs || previewEnabled != s.spacePreview) {
            jumpEnabled=dialogs;
            previewEnabled=s.spacePreview;
            focus();
        }
    }
    // 不依赖窗口通知一定会到。按键登记期间每秒核对一次，窗口不在前台或程序已退出就归还。
    void watch()
    {
        if (!guard.interval()) guard.callOnTimeout(this,[this] {
            const auto free=FocusShortcut::State::Free;
            if (jumpKey.state()==free && previewKey.state()==free) return guard.stop();
            const bool alive=QFileInfo::exists(u"/proc/%1"_s.arg(target.pid));
            if (alive && (front()==target || bar->holds())) return;
            // 十进制各位依次为：程序仍在、列表显示中、正在返回对话框、当前有活动窗口。
            desktop->note("focus-shortcut-left-behind",1000*alive+100*visible()+10*returning+(front().pid>0));
            qWarning("Focus shortcut was still held after its window lost focus");
            if (visible()) dismiss();
            returning=false;
            jumpKey.release();
            previewKey.release();
            focus();
        });
        guard.start(1000);
    }
    bool same() const { return accessibility().enabled() && !desktop->stopping && target.pid > 0 && front() == target && !paste::screenLocked(); }
    bool matches(const QJsonObject& result) const
    {
        return !result.isEmpty() && dialog.value(u"window"_s) == result.value(u"window"_s)
            && dialog.value(u"kind"_s) == result.value(u"kind"_s);
    }
    void inspect(QJsonObject args, std::function<void(QJsonObject)> done)
    {
        if (!same()) return;
        const auto stamp=generation;
        args.insert(u"pid"_s,target.pid);
        probe.request(std::move(args),[this,stamp,done=std::move(done)](QJsonObject result) {
            if (stamp==generation && same()) done(std::move(result));
        });
    }
    // 目标程序繁忙时，只读查询会超时返回空，在时限内重试。带写入的请求只发一次。
    void ask(const QJsonObject& args, std::function<void(QJsonObject)> done, QDeadlineTimer until = QDeadlineTimer(2000))
    {
        inspect(args,[this,args,done=std::move(done),until](QJsonObject result) mutable {
            if (!result.isEmpty() || until.hasExpired()) return done(std::move(result));
            QTimer::singleShot(20,this,[this,args,done=std::move(done),until,stamp=generation]() mutable {
                if (stamp==generation && same()) ask(args,std::move(done),until);
            });
        });
    }
    void focus()
    {
        const auto current = front();
        // layer-shell 独占键盘期间，KWin 仍可能报告原对话框或暂时没有活动窗口。
        const bool allowed=accessibility().enabled() && !paste::screenLocked() && !desktop->stopping;
        // 已经认出的对话框只补登记按键：再查一次会顶掉正在进行的跳转请求。
        if (allowed && handle && current == target) {
            if (!visible()) holdJumpKey();
            return;
        }
        // 搜索条拿着键盘时，对话框仍是正在处理的那个。
        if (allowed && (visible() || returning || bar->holds()) && (!current.pid || current == target)) {
            if (!current.pid) jumpKey.release();
            else if (!visible() && !bar->holds() && jumpKey.state()==FocusShortcut::State::Free) discover(false);
            return;
        }
        if (target.pid) fromManager = isDolphin(target.id);
        if (isDolphin(current.id)) lastDolphin=current.pid;
        dropDialog();
        ++generation;
        returning=false;
        probe.cancel(!allowed);
        copying = false;
        jumpKey.release();
        previewKey.release();
        moving = false;
        if (visible()) dismiss();
        target = current;
        dialog = {};
        if (!allowed && !paste::screenLocked() && !desktop->stopping && isPortal(target.id)) hintAccess();
        if (!allowed || !target.pid || target.pid == QCoreApplication::applicationPid()
            || target.id.contains(u"kscreenlocker") || target.id == u"org.kde.plasmashell") return;
        const bool dolphin = !target.transient && isDolphin(target.id);
        const bool portal = isPortal(target.id);
        if (!dolphin && !portal && !target.transient) return;
        const auto& s=*panel->settings;
        if (dolphin ? !s.spacePreview : !s.dialogJump && !s.dialogBar && !s.dialogAutoJump) return;
        QTimer::singleShot(0,this,[this,stamp=generation,dolphin] {
            if (stamp == generation && same()) discover(dolphin);
        });
    }
    void discover(bool dolphin)
    {
        QElapsedTimer opened;
        opened.start();
        discover(dolphin,opened);
    }
    // KWin 激活和 AT-SPI 注册并不同步。第一秒密集重试，之后放慢，
    // 只要窗口还在前台就再等十秒，程序忙过之后仍能登记。
    // 刚切换时父窗口可能还显示为活动窗口，查到不相关的窗口也要再看几次。
    void discover(bool dolphin,QElapsedTimer opened)
    {
        inspect({},[this,dolphin,opened](QJsonObject result) {
            if (!result.contains(u"kind"_s)) {
                const auto waited=opened.elapsed();
                if (waited<(result.isEmpty() ? 10000 : 3000)) QTimer::singleShot(waited<1000 ? 20 : 400,this,[this,dolphin,opened,stamp=generation] {
                    if (stamp == generation && same()) discover(dolphin,opened);
                });
                // 只影响本功能。普通对话框也会走到这里，不提示用户。
                else desktop->note(result.isEmpty() ? "dialog-no-accessibility-reply-ms" : "dialog-not-a-file-chooser-ms",int(waited));
                return;
            }
            dialog = result;
            if (dolphin && result.value(u"kind"_s).toString() == u"dolphin") {
                previewKey.take([this]{preview();},[]{showDesktopError(tr("Dolphin 预览快捷键 Ctrl+Alt+Space 已被占用。"));});
                watch();
            } else if (!dolphin && isDialog(result.value(u"kind"_s).toString())) {
                holdJumpKey();
            }
            // 放在登记快捷键之后：建搜索条的界面不拖慢 Ctrl+G。
            if (!dolphin) dialogFound();
        });
    }
    static bool isDolphin(const QString& id)
    {
        desktop::WindowInfo window;
        window.app = id;
        return desktop::get<desktop::FileManager>().owns(window);
    }
    static bool isPortal(const QString& id)
    {
        return id == u"org.freedesktop.impl.portal.desktop.kde"
            || id == u"xdg-desktop-portal-kde" || id == u"org.kde.xdg-desktop-portal-kde";
    }
    static bool isDialog(const QString& kind) { return kind == u"kde" || kind == u"kdedir" || kind == u"gtk"; }
    // 辅助功能没开就认不出对话框，只说一次。
    void hintAccess()
    {
        const auto& s=*panel->settings;
        if (accessibility().enabled() || (!s.dialogBar && !s.dialogJump)) return;
        QSettings file(optionsFile(),QSettings::IniFormat);
        if (file.value(u"accessHint"_s).toBool()) return;
        file.setValue(u"accessHint"_s,true);
        showDesktopError(tr("要在“打开”“另存为”对话框旁显示搜索框，请到设置 › 系统整合 › 对话框联动，打开“允许读取 Dolphin 选中项和文件对话框”。已经打开的程序不用重启。"));
    }
    void dropDialog()
    {
        following.reset();
        if (!handle) return;
        bar->hide();
        forgetDialog(handle);
        handle=nullptr;
    }
    void dialogFound()
    {
        const auto kind=dialog.value(u"kind"_s).toString();
        if (!isDialog(kind)) return;
        if (!paste::authorized() && !warnedPermission) {
            warnedPermission=true;
            showDesktopError(tr("还没有模拟键盘的授权，选中后只能复制路径。请到设置 › 剪贴板授权自动粘贴。"));
        }
        DialogInfo info;
        info.uuid=target.uuid;
        info.kind=kind==u"kdedir" ? filedialog::Kind::Folder
            : dialog.value(u"save"_s).toBool() ? filedialog::Kind::Save : filedialog::Kind::Open;
        info.folder=dialog.value(u"current"_s).toString();
        info.program=QString::fromUtf8(parentProgram());
        info.frame=frameOf(target.uuid);
        handle=rememberDialog(info);
        following=std::make_unique<QObject>();
        follow(target.uuid,following.get(),[this](QRect frame) {
            moveDialog(handle,frame);
            bar->moved();
        },[this] {
            if (!handle) return;
            seen.remove(target.uuid);
            QMetaObject::invokeMethod(this,[this]{ dropDialog(); focus(); },Qt::QueuedConnection);
        });
        if (panel->settings->dialogBar) bar->show(handle);
        listFolders();
    }
    // Dolphin 打开着的文件夹：搜索条的建议、“跳到”按钮和自动跳转都用它。
    void listFolders()
    {
        QJsonArray managers;
        auto processes=dolphinProcesses();
        if (processes.removeOne(lastDolphin)) processes.prepend(lastDolphin);
        for (auto pid : std::as_const(processes)) managers.append(pid);
        setOpenFolders({});
        if (managers.isEmpty()) return bar->refresh();
        inspect({{u"folders"_s,managers}},[this](QJsonObject result) {
            if (!matches(result) || !handle) return;
            QStringList folders;
            for (const auto& value : result.value(u"folders"_s).toArray())
                if (value.toString().startsWith(u'/')) folders.append(value.toString());
            setOpenFolders(folders);
            bar->refresh();
            autoJump(folders.value(0));
        });
    }
    void autoJump(const QString& folder)
    {
        const auto& s=*panel->settings;
        if (!s.dialogAutoJump || folder.isEmpty() || moving || !paste::authorized()) return;
        const auto info=dialogInfo(handle);
        if (!info || s.dialogBarExcludedApps.contains(info->program,Qt::CaseInsensitive)) return;
        const bool first=!seen.contains(target.uuid);
        // 只是看了一眼文件管理器：对话框留在用户后来走到的地方。
        const bool again=!first && seen.value(target.uuid)==folder;
        seen.insert(target.uuid,folder);
        if (again) return;
        // 与上游 jumptargets::goesByItself 同义（那个头文件依赖 Windows 头）。
        if (!(fromManager || (first && s.dialogAutoJumpWhen != u"back")) || folder==info->folder) return;
        bar->origin(handle,info->folder);
        go(handle,folder,filedialog::Destination::Folder);
    }
    // 搜索条、Ctrl+G 菜单和自动跳转共用：先回到对话框，再按种类填路径。
    void go(HWND to,const QString& path,filedialog::Destination destination)
    {
        if (to!=handle || moving) return;
        if (!paste::authorized()) return bar->copyPath(to,path);
        moving=returning=true;
        activateDialog(target.uuid);
        QTimer::singleShot(160,this,[this,path,destination,stamp=generation] {
            if (stamp!=generation) return;
            returning=false;
            if (!same() || !path.startsWith(u'/') || path.contains(u'\n') || path.contains(u'\r')) return failure("focus");
            Move move;
            move.directory=QDir::cleanPath(path);
            if (destination!=filedialog::Destination::Folder) {
                const QFileInfo info(move.directory);
                move.name=info.fileName();
                move.directory=info.absolutePath();
                move.open=destination==filedialog::Destination::OpenFile
                    && dialogInfo(handle).value_or(DialogInfo{}).kind==filedialog::Kind::Open;
            }
            ask({{u"directory"_s,move.directory}},[this,move](QJsonObject result) {
                if (!matches(result)) return failure("location shortcut");
                const auto kind=dialog.value(u"kind"_s).toString();
                if (kind==u"kdedir") return putField(u"directory"_s,move.directory,true,generation,QDeadlineTimer(1500));
                if (!chord(target,KEY_L)) return failure("location shortcut");
                auto folder=move.directory.endsWith(u'/') ? move.directory : move.directory+u'/';
                // GTK 的选文件夹窗口在辅助功能里和打开窗口一样，而在那里回车就等于按确定。
                // 不是另存为的 GTK 窗口只填路径，回车由用户自己按；点名要打开的文件除外。
                const bool picker=kind==u"gtk" && !dialog.value(u"save"_s).toBool();
                const bool whole=picker && !move.name.isEmpty();
                if (whole) folder+=move.name;
                Move next=move;
                if (whole) next.name.clear();
                enterFolder(folder,next,!picker || (whole && move.open),generation,QDeadlineTimer(800));
            });
        });
    }
    // 不经地址快捷键，直接写进辅助进程找到的输入框；enter 表示写好后按回车。
    void putField(const QString& field,const QString& value,bool enter,quint64 stamp,QDeadlineTimer until)
    {
        QTimer::singleShot(40,this,[this,field,value,enter,stamp,until] {
            if (stamp!=generation) return;
            if (!same() || !paste::authorized()) return failure("edit permission");
            if (paste::modifiersDown()) {
                if (until.hasExpired()) return failure("modifier release");
                return putField(field,value,enter,stamp,until);
            }
            auto edit=dialog;
            edit.insert(u"text"_s,value);
            edit.insert(u"into"_s,field);
            edit.insert(u"focus"_s,enter);
            inspect(edit,[this,field,value,enter,stamp,until](QJsonObject changed) {
                if (changed.value(u"waiting"_s).toBool() && !until.hasExpired())
                    return putField(field,value,enter,stamp,until);
                if (!matches(changed)) return failure("location confirmation");
                if (enter && !chord(target,KEY_ENTER)) return failure("enter key");
                moving=false;
                if (handle && field==u"directory") if (auto info=dialogInfo(handle)) {
                    info->folder=value;
                    rememberDialog(*info);
                }
            });
        });
    }
    void holdJumpKey()
    {
        if (jumpKey.state()!=FocusShortcut::State::Free || !paste::authorized() || !panel->settings->dialogJump) return;
        jumpKey.take([this]{popup();},[]{showDesktopError(tr("文件对话框快捷键 Ctrl+G 已被占用。"));});
        watch();
    }
    void preview()
    {
        if (!same() || copying || !panel->settings->spacePreview) return;
        copying = true;
        ask({{u"selection"_s,true}},[this](QJsonObject result) {
            copying=false;
            const auto path=result.value(u"path"_s).toString();
            if (!matches(result) || !path.startsWith(u'/'))
                return showDesktopError(tr("未能确认 Dolphin 的本地文件选区，请使用右键菜单预览。"));
            if ((!panel->settings->spacePreviewFolders && QFileInfo(path).isDir())
                || panel->settings->spacePreviewSkipTypes.contains(QFileInfo(path).suffix(),Qt::CaseInsensitive)) return;
            panel->command(u"desktop:"_s+QString::fromUtf8(QJsonDocument(QJsonObject{
                {u"verb"_s,u"show-preview"_s},{u"paths"_s,QJsonArray{path}}}).toJson(QJsonDocument::Compact)));
        });
    }
    void popup()
    {
        if (visible() || moving || !same() || !paste::authorized() || !panel->settings->dialogJump) return;
        moving = true;
        const auto& settings=*panel->settings;
        QJsonObject request;
        if (settings.dialogBarSuggestOpen) {
            QJsonArray managers;
            for (auto pid : dolphinProcesses()) managers.append(pid);
            request.insert(u"folders"_s,managers);
        }
        if (settings.dialogBarSuggestRecent && settings.recordHistory)
            request.insert(u"recent"_s,QJsonArray::fromStringList(panel->history->items().mid(0,40)));
        ask(request,[this](QJsonObject result) {
            moving = false;
            if (!matches(result)) return focus();
            dialogbar::SuggestionInputs input;
            for (const auto& value : result.value(u"folders"_s).toArray()) {
                if (value.toString().startsWith(u'/')) {
                    input.explorer << value.toString();
                    input.explorerTags << u"Dolphin"_s;
                }
            }
            for (const auto& f : panel->favorites->items()) {
                if (f.kind != Favorite::Kind::Folder || !f.path.startsWith(u'/')) continue;
                SearchResult row;
                row.path=f.path; row.name=f.name; row.isDir=true;
                input.favorites.append(row);
                input.favoriteTags << tr("收藏");
            }
            for (const auto& path : result.value(u"recent"_s).toArray()) input.recent << path.toString();
            input.recentTag=tr("最近");
            input.foldersOnly=true;
            const auto& s=*panel->settings;
            auto options=dialogbar::buildSuggestions(input,{s.dialogBarSuggestOpen,false,s.dialogBarSuggestFavorites,s.dialogBarSuggestRecent && s.recordHistory},{});
            entries.clear();
            for (qsizetype i=0; i<options.rows.size(); ++i) {
                const auto& item=options.rows[i];
                const auto label = QFontMetrics(qApp->font()).elidedText(
                    item.name.isEmpty() ? item.path : item.name,Qt::ElideMiddle,260);
                entries << QVariantMap{{u"text"_s,label},{u"tooltip"_s,item.path},{u"detail"_s,options.tags[i]},
                    {u"glyph"_s,u"ph:folder"_s},{u"action"_s,item.path}};
            }
            if (entries.isEmpty()) return showDesktopError(tr("没有可跳转的文件夹，请检查收藏和建议来源。"));
            emit entriesChanged();
            if (!window) {
                auto* qml=engine();
                if (!qml) return;
                QQmlComponent component(qml,QUrl(u"qrc:/qt/qml/LinuxShun/LinuxFolderMenu.qml"_s));
                window=qobject_cast<QQuickWindow*>(component.createWithInitialProperties({{u"folderMenu"_s,QVariant::fromValue(this)}}));
                if (!window) { qWarning() << component.errors(); return showDesktopError(tr("无法加载文件夹快捷菜单。")); }
                window->QObject::setParent(this);
                window->installEventFilter(this);
            }
            if (same()) emit popupRequested(cursorPos());
        });
    }
    bool eventFilter(QObject*,QEvent* event) override
    {
        if (event->type()==QEvent::KeyPress && visible()) {
            auto* key=static_cast<QKeyEvent*>(event);
            emit keyPressed(key->key(),key->text());
            return true;
        }
        if (event->type()==QEvent::FocusOut && visible()) dismiss();
        return false;
    }
    Q_INVOKABLE QPoint cursorPos() const { return QCursor::pos(); }
    Q_INVOKABLE QRect screenArea(QPoint) const { return activeOutput()->availableGeometry(); }
    Q_INVOKABLE bool administratorKeysHeld() const { return false; }
    Q_INVOKABLE void showColumn(QQuickWindow* menu)
    {
        menu->setFlag(Qt::WindowDoesNotAcceptFocus,false);
        applyLayer(menu,true);
        // 不锚定任何边即居中。
        desktop::get<desktop::Overlays>().change(menu,[](desktop::Role& role){ role.anchors={}; });
        menu->show();
    }
    Q_INVOKABLE void hideColumn(QQuickWindow* menu) { menu->hide(); }
    Q_INVOKABLE void dismiss() { emit hideRequested(); }
    void failure(const char* stage)
    {
        moving=returning=false;
        qWarning("File dialog navigation interrupted at %s",stage);
        if (!same()) focus();
        showDesktopError(tr("文件对话框焦点已变更或缺少辅助功能、键盘权限，已停止跳转。"));
    }
    Q_INVOKABLE void trigger(QString path,bool)
    {
        if (!visible() || moving) return;
        returning=true;
        dismiss();
        go(handle,path,filedialog::Destination::Folder);
    }
    struct Move {
        QString directory, name; // name 非空：到了文件夹之后再填文件名
        bool open = false;
    };
    void enterFolder(const QString& folder,const Move& move,bool enter,quint64 stamp,QDeadlineTimer until)
    {
        QTimer::singleShot(40,this,[this,folder,move,enter,stamp,until] {
            if (stamp!=generation) return;
            if (!same() || !paste::authorized()) return failure("edit permission");
            if (paste::modifiersDown()) {
                if (until.hasExpired()) return failure("modifier release");
                return enterFolder(folder,move,enter,stamp,until);
            }
            auto edit=dialog;
            edit.insert(u"text"_s,folder);
            inspect(edit,[this,folder,move,enter,stamp,until](QJsonObject changed) {
                // 只有还没找到地址框、尚未写入时才等下一次，绝不重发按键或覆盖输入。
                if (changed.value(u"waiting"_s).toBool() && !until.hasExpired())
                    return enterFolder(folder,move,enter,stamp,until);
                if (!matches(changed)) return failure("location confirmation");
                if (enter && !chord(target,KEY_ENTER)) return failure("enter key");
                // “当前位置”标记和“只搜当前文件夹”跟着换过去的文件夹走。
                if (enter && handle) if (auto info=dialogInfo(handle)) {
                    info->folder=move.directory;
                    rememberDialog(*info);
                }
                if (!changed.contains(u"field"_s)) {
                    moving=false;
                    // KDE 的文件名框在下面，换完文件夹再填。
                    if (!move.name.isEmpty()) {
                        moving=true;
                        QTimer::singleShot(300,this,[this,move,stamp] {
                            if (stamp==generation) putField(u"name"_s,move.name,move.open,stamp,QDeadlineTimer(1500));
                        });
                    }
                    return;
                }
                auto restore=dialog;
                restore.insert(u"text"_s,move.name.isEmpty() ? changed.value(u"filename"_s) : QJsonValue(move.name));
                restore.insert(u"restore"_s,changed.value(u"field"_s));
                restore.insert(u"entered"_s,folder);
                restoreName(restore,stamp,QDeadlineTimer(2000));
            });
        });
    }
    void restoreName(const QJsonObject& query,quint64 stamp,QDeadlineTimer until)
    {
        QTimer::singleShot(300,this,[this,query,stamp,until] {
            if (stamp!=generation) return;
            if (!same() || !paste::authorized()) return failure("filename focus");
            inspect(query,[this,query,stamp,until](QJsonObject reply) {
                if (reply.value(u"waiting"_s).toBool() && !until.hasExpired()) return restoreName(query,stamp,until);
                moving=false;
                if (!matches(reply)) showDesktopError(tr("原文件名未能还原，请检查另存为文件名。"));
            });
        });
    }
signals:
    void entriesChanged();
    void popupRequested(QPoint pos);
    void hideRequested();
    void keyPressed(int key, QString text);
    void folderListed(QString folder, QVariantList entries);
};

}

void attach(App* app, QTimer* reload, Desktop* desktop, Settings* settings, AppCatalog* apps, History* history, Favorites* favorites,
            std::function<QQmlEngine*()> engine, std::function<void(QString)> command, plugin::Host* host,
            IndexService* index, SystemCatalog* places, std::function<void(const std::function<void(Settings&)>&)> change,
            std::function<void()> historyRecorded)
{
    auto* jump = new Jump(app);
    menuHost=host;
    Adaptation::attach(host);
    jump->desktop=desktop;
    jump->engine=std::move(engine);
    auto* panel=jump->panel=new Panel(jump);
    panel->apps=apps; panel->history=history; panel->settings=settings; panel->favorites=favorites;
    panel->command=std::move(command);
    jump->bar=new DialogHost({settings,index,apps,places,history,favorites,[jump]{ return jump->engine(); },std::move(change),
        [panel]{ panel->command(u"settings:integration,3"_s); },std::move(historyRecorded)},
        [jump](HWND to,const QString& path,filedialog::Destination destination) { jump->go(to,path,destination); },jump);
    auto bus=QDBusConnection::sessionBus();
    if (bus.registerService(u"org.linuxshun.Search"_s))
        bus.registerObject(u"/Search"_s,panel,QDBusConnection::ExportAllSlots|QDBusConnection::ExportAllSignals);
    QObject::connect(&accessibility(),&Accessibility::changed,panel,[panel] {
        emit panel->AccessibilityChanged(accessibility().enabled());
    });
    QObject::connect(&accessibility(),&Accessibility::changed,jump,&Jump::focus);
    if (host) QObject::connect(&host->catalog(),&plugin::Catalog::changed,jump,&Jump::update,Qt::QueuedConnection);
    QObject::connect(reload,&QTimer::timeout,jump,&Jump::update,Qt::QueuedConnection);
    QTimer::singleShot(0,jump,[jump] {
        jump->update();
        observe(jump,[jump] {
            // 只在隔离测试中模拟通知丢失。
            if (isolatedTest() && QFileInfo::exists(qEnvironmentVariable("WORK")+u"/deaf"_s)) return;
            jump->focus();
        });
    });
}
}
#include "Integration.moc"
