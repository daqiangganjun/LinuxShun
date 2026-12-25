#include "Desktop.h"
#include "IndexDesktop.h"
#include "IdleProbe.h"
#include "app/activity.h"
#include <QSocketNotifier>
#include <QDBusConnection>
#include <QFileSystemWatcher>
#include <QScopedValueRollback>
#include "../WatchLimits.h"
#include "PosixPath.h"
#include "BoundedIo.h"
#include "../network/Mounted.h"
#include "RemoteCopy.h"
#include "ShareLogin.h"
#include <QFile>
#include <QDateTime>
#include <unistd.h>
#include <sys/resource.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
class IdleMonitor final : public QObject {
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    wl_seat* seat = nullptr;
    ext_idle_notifier_v1* service = nullptr;
    ext_idle_notification_v1* observer = nullptr;
    uint32_t seatId = 0, serviceId = 0;
    std::shared_ptr<std::atomic<qint64>> since = std::make_shared<std::atomic<qint64>>(0);
    static void global(void* data, wl_registry* registry, uint32_t id, const char* name, uint32_t version)
    {
        auto& self = *static_cast<IdleMonitor*>(data);
        if (!strcmp(name,"wl_seat") && !self.seat) {
            self.seatId = id;
            self.seat = static_cast<wl_seat*>(wl_registry_bind(registry,id,&wl_seat_interface,1));
        }
        if (!strcmp(name,"ext_idle_notifier_v1") && !self.service) {
            self.serviceId = id;
            self.service = static_cast<ext_idle_notifier_v1*>(wl_registry_bind(registry,id,&ext_idle_notifier_v1_interface,qMin(2u,version)));
        }
        if (!self.seat || !self.service || self.observer) return;
        static constexpr ext_idle_notification_v1_listener listener {
            [](void* p, auto*) { *static_cast<IdleMonitor*>(p)->since = qint64(steadyMs()) - 1000; qApp->setProperty("desktopIdleSince",qulonglong(steadyMs()-1000)); },
            [](void* p, auto*) { *static_cast<IdleMonitor*>(p)->since = 0; qApp->setProperty("desktopIdleSince",{}); }};
        self.observer = ext_idle_notifier_v1_get_idle_notification(self.service,1000,self.seat);
        ext_idle_notification_v1_add_listener(self.observer, &listener, &self);
        qApp->setProperty("idleConnected",true);
        if (isolatedTest()) qInfo("KWin idle monitor ready");
        posix::setIdleProbe([since=self.since](std::chrono::milliseconds quiet) {
            const auto t = since->load();
            return t && qint64(steadyMs()) - t >= quiet.count();
        });
    }
    void reset()
    {
        qApp->setProperty("idleConnected",false);
        *since = 0;
        if (observer) ext_idle_notification_v1_destroy(std::exchange(observer,nullptr));
    }
public:
    explicit IdleMonitor(QObject* parent) : QObject(parent)
    {
        if (QGuiApplication::platformName() != u"wayland") return;
        posix::setIdleProbe([](auto) {return false;});
        if (!(display = wl_display_connect(nullptr))) {
            qWarning("Cannot connect to the Wayland idle notifier");
            QTimer::singleShot(1000,parent,[parent]{installIdleProbe(parent);});
            deleteLater();
            return;
        }
        registry = wl_display_get_registry(display);
        static constexpr wl_registry_listener globals {global, [](void* ptr, wl_registry*, uint32_t id) {
            auto& self = *static_cast<IdleMonitor*>(ptr);
            if (id == self.seatId || id == self.serviceId) self.reset();
            if (id == self.seatId && self.seat) wl_seat_destroy(std::exchange(self.seat,nullptr));
            if (id == self.serviceId && self.service) ext_idle_notifier_v1_destroy(std::exchange(self.service,nullptr));
        }};
        wl_registry_add_listener(registry,&globals,this);
        auto* notifier = new QSocketNotifier(wl_display_get_fd(display), QSocketNotifier::Read, this);
        connect(notifier,&QSocketNotifier::activated,this,[this,notifier] {
            if (wl_display_dispatch(display)<0) {
                reset();
                notifier->setEnabled(false);
                auto* owner = this->parent();
                QTimer::singleShot(500,owner,[owner]{ installIdleProbe(owner); });
                deleteLater();
            }
            else wl_display_flush(display);
        });
        wl_display_flush(display);
    }
    ~IdleMonitor() override
    {
        reset();
        if (seat) wl_seat_destroy(seat);
        if (service) ext_idle_notifier_v1_destroy(service);
        if (registry) wl_registry_destroy(registry);
        if (display) wl_display_disconnect(display);
    }
};
}
void installIdleProbe(QObject* parent) { new IdleMonitor(parent); }

namespace {
QList<LinuxVolume> snapshot;
RootPlan currentPlan;
QString mountFile()
{
    if (isolatedTest() && qgetenv("LINUXSHUN_APP_TEST") == "review") return qEnvironmentVariable("WORK")+u"/mountinfo"_s;
    return u"/proc/self/mountinfo"_s;
}
QList<LinuxVolume> readVolumes(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) { qWarning("Cannot read mount table"); return {}; }
    QList<LinuxVolume> volumes;
    for (auto line : file.readAll().split('\n')) {
        const auto words = line.split(' ');
        const auto sep = words.indexOf("-");
        if (sep<6 || sep+2>=words.size()) continue;
        auto data = words.at(4);
        data.replace("\\040"," ").replace("\\011","\t").replace("\\012","\n").replace("\\134","\\");
        const auto root = posix::text(data.toStdString());
        const auto type = words.at(sep+1);
        const bool network = mounted::networkType(type);
        const bool local = root==u"/" || ((words.at(sep+2).startsWith("/dev/") || type=="fuseblk")
            && (!type.startsWith("fuse") || type=="fuseblk") && type!="cifs" && !type.startsWith("nfs"));
        if (!local && !(root.startsWith(u"/media/") || root.startsWith(u"/run/media/") || root.startsWith(u"/mnt/")
            || type.startsWith("nfs") || type=="cifs" || type.startsWith("fuse"))) continue;
        const auto device = QString::fromLatin1(words.at(2));
        const auto sys = local ? QFileInfo(u"/sys/dev/block/"_s + device).canonicalFilePath() : QString{};
        QFile removable(sys+u"/removable"_s);
        if (!sys.isEmpty() && !removable.exists()) removable.setFileName(sys+u"/../removable"_s);
        const bool external = root!=u"/" && (root.startsWith(u"/media/") || root.startsWith(u"/run/media/")
            || sys.contains(u"/usb") || (!sys.isEmpty() && removable.open(QIODevice::ReadOnly) && removable.read(1)=="1"));
        volumes.removeIf([&](const auto& previous){ return previous.root == root; });
        volumes.push_back({root,external,local,device+u':' + QString::fromLatin1(words.front()),network});
    }
    return volumes;
}

class MountObserver final : public QObject {
    Q_OBJECT
    QFile mounts;
    IndexDesktop* owner;
public:
    MountObserver(IndexDesktop* index, QObject* app) : QObject(app), mounts(mountFile()), owner(index)
    {
        if (mounts.fileName() == u"/proc/self/mountinfo" && mounts.open(QIODevice::ReadOnly)) {
            auto* events = new QSocketNotifier(mounts.handle(),QSocketNotifier::Exception,this);
            connect(events,&QSocketNotifier::activated,this,[this] {
                // 只读取内核的挂载表，不访问挂载目录。
                mounts.seek(0);
                mounts.read(1);
                owner->debounce.start();
            });
            app->setProperty("watchingMounts", true);
        } else {
            auto* watch = new QFileSystemWatcher({mounts.fileName()},this);
            connect(watch,&QFileSystemWatcher::fileChanged,this,[this]{owner->debounce.start();});
            app->setProperty("watchingMounts",!watch->files().empty());
        }
        auto bus=isolatedTest()?QDBusConnection::sessionBus():QDBusConnection::systemBus();
        const bool listening=bus.connect(isolatedTest()?QString():u"org.freedesktop.login1"_s,u"/org/freedesktop/login1"_s,
            u"org.freedesktop.login1.Manager"_s,u"PrepareForSleep"_s,this,SLOT(sleepChanged(bool)));
        app->setProperty("watchingResume",listening);
        bus.connect(isolatedTest()?QString():u"org.freedesktop.login1"_s,u"/org/freedesktop/login1"_s,
            u"org.freedesktop.login1.Manager"_s,u"PrepareForShutdown"_s,this,SLOT(shutdownChanged(bool)));
    }
private slots:
    void shutdownChanged(bool active) { if (active) QCoreApplication::quit(); }
    void sleepChanged(bool sleeping)
    {
        if (!sleeping) { owner->resume=true; owner->debounce.start(); }
    }
};
}

QList<LinuxVolume> selectableVolumes() { return snapshot; }

QString RootPlan::problem(QStringView path) const
{
    QString longest;
    for (const auto& root : reasons.keys()) {
        if (root.size() > longest.size() && (root==u"/" || path==root || path.startsWith(root+u'/'))) longest=root;
    }
    return longest.isEmpty() ? QCoreApplication::translate("ws::App","正在读取磁盘范围，请稍后重试。") : reasons.value(longest);
}

RootPlan selectRoots(IndexService::Options& options, const Settings& settings, const QList<LinuxVolume>& volumes)
{
    RootPlan plan;
    options.extraFolders.clear();
    options.folders.emplace();
    for (const auto& volume : volumes) {
        QString reason;
        // 网络挂载不随整盘收录，用户单独添加的文件夹才收录。
        if (volume.network) {
            plan.reasons.insert(volume.root,QString());
            if (std::ranges::any_of(settings.indexFolderPaths(),[&](const auto& f){return f==volume.root.toStdWString();})) continue;
            plan.blocked.append(volume.root);
            options.rules.excludedPaths.push_back(volume.root.toStdWString());
            options.hidden.excludedPaths.push_back(volume.root.toStdWString());
            continue;
        }
        if (!volume.local) reason = QCoreApplication::translate("ws::App","此挂载点不支持本地扫描。");
        else if (volume.external && !settings.includeRemovableDrives)
            reason = QCoreApplication::translate("ws::App","移动磁盘已停用，请在搜索范围中开启。");
        else if (settings.selectedDrives && !settings.selectedDrives->contains(volume.root))
            reason = QCoreApplication::translate("ws::App","所在磁盘未勾选，请在搜索范围中选择它。");
        plan.reasons.insert(volume.root,reason);
        if (reason.isEmpty()) plan.enabled.append(volume.root);
        else {
            plan.blocked.append(volume.root);
            options.rules.excludedPaths.push_back(volume.root.toStdWString());
            options.hidden.excludedPaths.push_back(volume.root.toStdWString());
        }
    }
    if (settings.indexScope == u"drives") {
        plan.roots=plan.enabled;
        for (const auto& folder : settings.indexFolderPaths())
            if (mounted::network(folder)) plan.roots.append(QString::fromStdWString(folder));
    } else for (const auto& folder : settings.indexFolderPaths()) {
        const auto name=QString::fromStdWString(folder);
        if (plan.problem(name).isEmpty()) plan.roots.append(name);
    }
    for (const auto& path : plan.roots) {
        options.folders->push_back(path.toStdWString());
        for (const auto& blocked : plan.blocked) {
            if (path.startsWith(blocked==u"/" ? blocked : blocked+u'/')) {
                options.rules.keptPaths.push_back(path.toStdWString());
                options.hidden.keptPaths.push_back(path.toStdWString());
                break;
            }
        }
    }
    options.selectedDrives.reset();
    return plan;
}

QString rootProblem(const Settings& settings, const QString& path)
{
    IndexService::Options options;
    return selectRoots(options,settings,snapshot).problem(path);
}
QString rootProblem(const QString& path) { return currentPlan.problem(path); }

std::unique_ptr<IndexService> IndexDesktop::create(const Settings& settings, IndexService::Options options)
{
    credentials::installNetwork(); // 索引线程启动前
    net::setCopyFolder(Settings::dataDir() + u"/remote"_s);
    directory = settings.indexDir();
    context = new QObject;
    context->moveToThread(&worker);
    QObject::connect(&worker,&QThread::finished,context,&QObject::deleteLater);
    options.folders.emplace();
    options.extraFolders.clear();
    options.deferStorage=true;
    const QScopedValueRollback skip(deferMountRead,true);
    auto service=std::make_unique<IndexService>(directory,std::move(options));
    service->moveToThread(&worker);
    worker.start();
    return service;
}
void IndexDesktop::monitor(QObject* app) { new MountObserver(this,app); }

void IndexDesktop::update(QObject* app, IndexService* service, const Settings& settings, IndexService::Options options,
    std::function<void()> updated)
{
    if (refreshing) { again=true; return; }
    refreshing=true;
    const auto path=mountFile();
    QMetaObject::invokeMethod(context,[this,app,service,path,settings,options=std::move(options),updated]() mutable {
        const bool gui=QThread::isMainThread();
        if (!gui && ::getpriority(PRIO_PROCESS,0)<8 && ::setpriority(PRIO_PROCESS,0,8))
            qWarning("Cannot lower scanner priority (errno %d)",errno);
        auto mounts=readVolumes(path);
        auto next=selectRoots(options,settings,mounts);
        QMetaObject::invokeMethod(app,[this,app,service,gui,settings,options=std::move(options),mounts=std::move(mounts),next=std::move(next),updated]() mutable {
            if (!context) return;
            debounce.setInterval(220);
            refreshing=false;
            if (std::exchange(again,false)) { debounce.start(0); return; }
            const bool refresh = std::exchange(resume,false) || snapshot!=mounts;
            if (refresh && started && isolatedTest()) qInfo("Refreshing mount snapshot");
            if (isolatedTest() && qgetenv("LINUXSHUN_APP_TEST")=="indexing") qInfo() << "Submitting scan at" << steadyMs();
            snapshot=std::move(mounts);
            currentPlan=plan=std::move(next);
            if (isolatedTest()) {
                app->setProperty("mountsOnGuiThread",gui);
                app->setProperty("mountSnapshotReady",true);
                app->setProperty("rootRevision",app->property("rootRevision").toInt()+1);
            }
            const bool first=!std::exchange(started,true);
            QMetaObject::invokeMethod(service,[service,first,refresh,settings,options=std::move(options)]() mutable {
                service->setProperty("scanFrom",settings.networkScanFrom);
                service->setProperty("scanUntil",settings.networkScanUntil);
                service->setProperty("scheduled",settings.networkScanScheduled);
                if (first) service->startWithRoots(std::move(options));
                else {
                    service->setOptions(std::move(options));
                    if (refresh) {
                        service->shares().networkChanged(); // 休眠期间服务器可能离开或回来
                        service->recheckUnreadyVolumes();
                        service->refreshVolumes();
                    }
                }
            },Qt::QueuedConnection);
            updated();
        },Qt::QueuedConnection);
    },Qt::QueuedConnection);
}

void IndexDesktop::close(std::unique_ptr<IndexService> service)
{
    debounce.stop();
    if (!context) return;
    QMetaObject::invokeMethod(context, [index=service.release()] {
        if (index) { index->shutdown(); delete index; }
    }, Qt::BlockingQueuedConnection);
    worker.quit();
    worker.wait();
    context = nullptr;
}

void App::refreshIndexStatus()
{
    if (!m_settingsEditor || !m_index || m_desktop->stopping) return;
    auto statuses = m_index->folderStatuses();
    const auto content = m_index->contentIndexer()->status();
    QStringList details;
    if (m_index->watchLimitReached())
        details << tr("文件监听配额不足，部分目录无法自动更新。请提高 fs.inotify.max_user_watches 后重新核对。");
    for (const auto& folder : statuses) {
        if (folder.state == IndexService::FolderStatus::State::Unreadable)
            details << tr("无法读取 %1").arg(QString::fromStdWString(folder.path));
        for (const auto& path : folder.unreadablePaths)
            details << tr("无法读取 %1").arg(QString::fromStdWString(path));
        for (const auto& path : folder.skippedMounts)
            details << tr("已跳过挂载点 %1").arg(QString::fromStdWString(path));
    }
    auto* editor = m_settingsEditor.data();
    editor->setFolderStatuses(std::move(statuses));
    SettingsEditor::IndexAccessState access;
    access.effective = u"walk"_s;
    access.foldersInEffect = m_settings.indexScope != u"drives";
    access.status = tr("Linux 文件夹扫描与变更监听");
    access.scopeStatus = m_index->state()==IndexService::State::Ready
        ? tr("已索引 %Ln 项", nullptr, int(m_index->itemCount())) : tr("正在建立索引…");
    if (!details.isEmpty()) access.scopeStatus += u'\n' + details.mid(0,8).join(u'\n');
    editor->setIndexAccessState(access);
    SettingsEditor::IndexFolderState storage;
    storage.folder = m_desktop->index.directory;
    storage.isDefault = m_settings.indexFolder.isEmpty();
    if (m_index->property("storageError").toBool()) {
        storage.problem = tr("索引目录不可写或被占用，已改用临时目录。请检查权限和其他实例。");
        storage.folder = tr("本次会话的临时目录");
    } else if (m_index->storageFailed()) storage.problem = tr("文件索引未保存，请检查磁盘空间和目录权限。");
    else if (content.storageError) storage.problem = tr("内容索引保存失败，请检查磁盘空间和权限。");
    storage.moveProgress=m_validatingIndex ? m_indexMoveProgress : -1;
    if (!m_indexFolderProblem.isEmpty()) storage.problem=m_indexFolderProblem;
    if (const auto last = m_index->lastSavedMs())
        storage.note += tr(" 上次成功保存：%1").arg(QDateTime::fromMSecsSinceEpoch(last).toString(Qt::ISODate));
    editor->setIndexFolderState(storage);
    const bool idleMissing = content.idleUnavailable || (m_settings.contentIndexWhenIdle && !qApp->property("idleConnected").toBool());
    const bool warning = idleMissing || content.storageError;
    const auto status = idleMissing ? tr("未收到桌面空闲信号") : content.storageError ? storage.problem
        : content.waitingForIdle ? tr("正在等待电脑空闲") : tr("内容索引 %1 / %2").arg(content.done).arg(content.total);
    editor->setContentIndexStatus(status, warning ? u"warn"_s : content.reading ? u"busy"_s : u"ok"_s,
        content.total ? double(content.done)/content.total : -1.);
}
}

#include "IndexDesktop.moc"
