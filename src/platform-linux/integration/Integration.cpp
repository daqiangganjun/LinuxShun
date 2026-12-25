#include "Bridge.h"
#include "ServiceMenus.h"
#include "Accessibility.h"
#include "Probe.h"
#include "FocusShortcut.h"
#include "Desktop.h"
#include "DesktopSearch.h"
#include "Suggestions.h"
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
QString optionsFile() { return config() + u"/WinShun/integration.ini"_s; }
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
bool captureEnabled() { return menuHost && menuHost->catalog().enabled(u"winshun.capture"_s); }

class Options : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ocr READ ocr WRITE enable NOTIFY changed)
    Q_PROPERTY(bool previewMenu READ previewMenu WRITE enablePreviewMenu NOTIFY changed)
    Q_PROPERTY(bool access READ access WRITE allowAccess NOTIFY changed)
    Q_PROPERTY(QString accessProblem READ accessProblem NOTIFY changed)
public:
    Options() { connect(&accessibility(),&Accessibility::changed,this,&Options::changed); }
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
    qmlRegisterSingletonType<Options>("LinuxShun",1,0,"DesktopOptions",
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
            {u"launcher"_s,root()+u"/share/applications/org.linuxshun.WinShun.desktop"_s}}).toJson(QJsonDocument::Compact));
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
    bool visible() const { return window && window->isVisible(); }
    QVariantList rows() const { return entries; }
    void update()
    {
        if (desktop->stopping) return;
        const auto& s = *panel->settings;
        if (!s.unread && QFileInfo::exists(root()+u"/share/kio/servicemenus/linuxshun-search-in.desktop"_s)) {
            bool ok = menu(u"search-in"_s,s.explorerMenu);
            const bool pictures=captureEnabled();
            ok &= updatePluginMenus(menuHost);
            ok &= menu(u"pin"_s,pictures && s.explorerPinPicture);
            ok &= menu(u"hang"_s,pictures && s.explorerHangPicture);
            ok &= menu(u"read-text"_s,pictures && ocrEnabled());
            ok &= menu(u"show-preview"_s,previewMenuEnabled());
            ok &= overrideEntry(u"/applications/org.linuxshun.URL.desktop"_s,s.uriProtocol);
            if (!ok) showDesktopError(tr("Dolphin 或链接菜单写入失败，请检查用户配置和数据目录权限。"));
        }
        if (!desktop->bind(81,s.taskbarWinS ? u"Meta+S"_s : QString(),[this]{panel->Open({});}))
            showDesktopError(tr("Meta+S 已被占用，请先在 KDE 系统设置中解除冲突。"));
        if (jumpEnabled != s.dialogJump || previewEnabled != s.spacePreview) {
            jumpEnabled=s.dialogJump;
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
            if (alive && front()==target) return;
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
        if (allowed && (visible() || returning) && (!current.pid || current == target)
            && paste::authorized() && panel->settings->dialogJump) {
            if (!current.pid) jumpKey.release();
            else if (!visible() && jumpKey.state()==FocusShortcut::State::Free) discover(false);
            return;
        }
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
        if (!allowed || !target.pid || target.pid == QCoreApplication::applicationPid()
            || target.id.contains(u"kscreenlocker") || target.id == u"org.kde.plasmashell") return;
        const bool dolphin = !target.transient && (target.id == u"org.kde.dolphin" || target.id == u"dolphin");
        const bool portal = target.id == u"org.freedesktop.impl.portal.desktop.kde"
            || target.id == u"xdg-desktop-portal-kde" || target.id == u"org.kde.xdg-desktop-portal-kde";
        if (!dolphin && !portal && !target.transient) return;
        if (dolphin ? !panel->settings->spacePreview : !panel->settings->dialogJump || !paste::authorized()) return;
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
            } else if (!dolphin && paste::authorized() && panel->settings->dialogJump
                       && (result.value(u"kind"_s).toString() == u"kde" || result.value(u"kind"_s).toString() == u"gtk")) {
                jumpKey.take([this]{popup();},[]{showDesktopError(tr("文件对话框快捷键 Ctrl+G 已被占用。"));});
                watch();
            }
        });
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
                QQmlComponent component(qml,QUrl(u"qrc:/qt/qml/WinShun/LinuxFolderMenu.qml"_s));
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
        LayerShellQt::Window::get(menu)->setAnchors({});
        menu->show();
    }
    Q_INVOKABLE void hideColumn(QQuickWindow* menu) { menu->hide(); }
    Q_INVOKABLE void dismiss() { emit hideRequested(); }
    void failure(const char* stage)
    {
        moving=false;
        qWarning("File dialog navigation interrupted at %s",stage);
        if (!same()) focus();
        showDesktopError(tr("文件对话框焦点已变更或缺少辅助功能、键盘权限，已停止跳转。"));
    }
    Q_INVOKABLE void trigger(QString path,bool)
    {
        if (!visible() || moving) return;
        moving=returning=true;
        dismiss();
        QTimer::singleShot(160,this,[this,path,stamp=generation] {
            if (stamp!=generation) return;
            returning=false;
            if (!same() || !path.startsWith(u'/') || path.contains(u'\n') || path.contains(u'\r')) return failure("focus");
            ask({{u"directory"_s,path}},[this,path](QJsonObject result) {
                if (!matches(result) || !chord(target,KEY_L)) return failure("location shortcut");
                auto folder=QDir::cleanPath(path);
                if (!folder.endsWith(u'/')) folder+=u'/';
                enterFolder(folder,generation,QDeadlineTimer(800));
            });
        });
    }
    void enterFolder(const QString& folder,quint64 stamp,QDeadlineTimer until)
    {
        QTimer::singleShot(40,this,[this,folder,stamp,until] {
            if (stamp!=generation) return;
            if (!same() || !paste::authorized()) return failure("edit permission");
            if (paste::modifiersDown()) {
                if (until.hasExpired()) return failure("modifier release");
                return enterFolder(folder,stamp,until);
            }
            auto edit=dialog;
            edit.insert(u"text"_s,folder);
            inspect(edit,[this,folder,stamp,until](QJsonObject changed) {
                // 只有还没找到地址框、尚未写入时才等下一次，绝不重发按键或覆盖输入。
                if (changed.value(u"waiting"_s).toBool() && !until.hasExpired())
                    return enterFolder(folder,stamp,until);
                if (!matches(changed)) return failure("location confirmation");
                if (!chord(target,KEY_ENTER)) return failure("enter key");
                moving=changed.contains(u"field"_s);
                if (!moving) return;
                auto restore=dialog;
                restore.insert(u"text"_s,changed.value(u"filename"_s));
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
            std::function<QQmlEngine*()> engine, std::function<void(QString)> command, plugin::Host* host)
{
    auto* jump = new Jump(app);
    menuHost=host;
    jump->desktop=desktop;
    jump->engine=std::move(engine);
    auto* panel=jump->panel=new Panel(jump);
    panel->apps=apps; panel->history=history; panel->settings=settings; panel->favorites=favorites;
    panel->command=std::move(command);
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
