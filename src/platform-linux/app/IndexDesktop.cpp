#include "Desktop.h"
#include "IndexDesktop.h"
#include "IdleProbe.h"
#include "app/activity.h"
#include <QSocketNotifier>
#include <QStorageInfo>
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
            [](void* p, auto*) { *static_cast<IdleMonitor*>(p)->since = qint64(steadyMs()) - 1000; },
            [](void* p, auto*) { *static_cast<IdleMonitor*>(p)->since = 0; }};
        self.observer = ext_idle_notifier_v1_get_idle_notification(self.service,1000,self.seat);
        ext_idle_notification_v1_add_listener(self.observer, &listener, &self);
        posix::setIdleProbe([since=self.since](std::chrono::milliseconds quiet) {
            const auto t = since->load();
            return t && qint64(steadyMs()) - t >= quiet.count();
        });
    }
    void reset()
    {
        posix::setIdleProbe({});
        *since = 0;
        if (observer) ext_idle_notification_v1_destroy(std::exchange(observer,nullptr));
    }
public:
    explicit IdleMonitor(QObject* parent) : QObject(parent)
    {
        if (QGuiApplication::platformName() != u"wayland" || !(display = wl_display_connect(nullptr))) return;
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
            if (wl_display_dispatch(display)<0) { reset(); notifier->setEnabled(false); }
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

QList<LinuxVolume> selectableVolumes()
{
    QList<LinuxVolume> volumes;
    QSet<QString> visible;
    for (const auto& volume : QStorageInfo::mountedVolumes()) {
        const auto root = volume.rootPath();
        if (!volume.isReady() || visible.contains(root) || (!volume.isRoot() && !volume.device().startsWith("/dev/")
            && !root.startsWith(u"/media/") && !root.startsWith(u"/run/media/") && !root.startsWith(u"/mnt/"))) continue;
        visible.insert(root);
        const auto device = QFileInfo(QString::fromUtf8(volume.device())).canonicalFilePath();
        const auto sys = QFileInfo(u"/sys/class/block/"_s + QFileInfo(device).fileName()).canonicalFilePath();
        QFile removable(sys + u"/removable"_s);
        if (!sys.isEmpty() && !removable.exists()) removable.setFileName(sys + u"/../removable"_s);
        const bool external = !volume.isRoot() && (root.startsWith(u"/media/") || root.startsWith(u"/run/media/")
            || sys.contains(u"/usb") || (!sys.isEmpty() && removable.open(QIODevice::ReadOnly) && removable.read(1) == "1"));
        volumes.push_back({root, external});
    }
    return volumes;
}

void selectRoots(IndexService::Options& options, const Settings& settings, const QList<LinuxVolume>& volumes)
{
    const auto selected = [&](const auto& volume) {
        return (!volume.external || settings.includeRemovableDrives)
            && (!settings.selectedDrives || settings.selectedDrives->contains(volume.root));
    };
    options.extraFolders.clear();
    options.folders.emplace();
    if (settings.indexScope == u"drives") {
        for (const auto& volume : volumes) if (selected(volume)) options.folders->push_back(volume.root.toStdWString());
    } else {
        for (const auto& folder : settings.indexFolderPaths()) {
            const auto name = QString::fromStdWString(folder);
            const LinuxVolume* match = nullptr;
            for (const auto& volume : volumes) {
                if (name != volume.root && volume.root != u"/" && !name.startsWith(volume.root + u'/')) continue;
                if (!match || match->root.size() < volume.root.size()) match = &volume;
            }
            if (match && selected(*match)) options.folders->push_back(folder);
        }
    }
    options.selectedDrives.reset();
}

std::unique_ptr<IndexService> IndexDesktop::create(const Settings& settings, IndexService::Options options)
{
    directory = settings.indexDir();
    context = new QObject;
    context->moveToThread(&worker);
    QObject::connect(&worker, &QThread::finished, context, &QObject::deleteLater);
    worker.start();
    std::unique_ptr<IndexService> service;
    QMetaObject::invokeMethod(context, [&] {
        selectRoots(options, settings, selectableVolumes());
        service = std::make_unique<IndexService>(directory, std::move(options));
    }, Qt::BlockingQueuedConnection);
    return service;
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
    } else if (content.storageError) storage.problem = tr("内容索引保存失败，请检查磁盘空间和权限。");
    storage.note = tr("Linux 版暂不支持移动索引。");
    editor->setIndexFolderState(storage);
    const bool warning = content.idleUnavailable || content.storageError;
    const auto status = content.idleUnavailable ? tr("未收到桌面空闲信号") : content.storageError ? storage.problem
        : content.waitingForIdle ? tr("正在等待电脑空闲") : tr("内容索引 %1 / %2").arg(content.done).arg(content.total);
    editor->setContentIndexStatus(status, warning ? u"warn"_s : content.reading ? u"busy"_s : u"ok"_s,
        content.total ? double(content.done)/content.total : -1.);
}
}
