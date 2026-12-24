#include "platform/ClipboardWatcher.h"
#include "platform/Paster.h"
#include "Unsupported.h"
#include "Control.h"
#include "app/inhibit.h"
#include <qpa/qplatformwindow_p.h>
#include "GestureTransfer.h"
#include "CaptureRules.h"
#include "Holding.h"
#include "Exports.h"
#include <QSemaphore>
#include <QElapsedTimer>
#include "app/keystate.h"
#include <QDeadlineTimer>
#include <QClipboard>
#include <QFile>
#include <QDir>
#include <QGuiApplication>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QQueue>
#include <QScopeGuard>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws {
namespace {
// 失焦后 Qt 缓存的修饰键可能一直停在打开面板的 Meta 按下。
std::optional<unsigned> keyState;
quint64 gesture=0;
using namespace control;
using clipmime::textOf;
constexpr int MiB = 1024 * 1024;
constexpr int MaxText = 2 * MiB;

struct Pipes {
    QMap<QByteArray,int> fds;
    QSemaphore ready;
    QDeadlineTimer deadline;
    bool preserveEmpty=false;
    QSet<QByteArray> large;
    std::atomic_bool cancelled{false};
    std::shared_ptr<std::atomic<qsizetype>> total;
    qsizetype reserved = 0;
    ~Pipes() { if (total) *total -= reserved; for (int fd : fds) if (fd >= 0) ::close(fd); }
    Formats readAll(qint64& oversized)
    {
        Formats result, partial;
        ready.acquire();
        const auto types = fds.keys();
        QList<pollfd> active;
        for (int fd : fds) active.append(pollfd{fd,POLLIN,0});
        // 来源可以按任意顺序串行写几个格式，不能等一个管道 EOF 才排空另一个。
        int left = active.size();
        while (left && !cancelled && !deadline.hasExpired()) {
            const int ready = ::poll(active.data(), active.size(), qMin(25,int(deadline.remainingTime())));
            if (ready < 0 && errno == EINTR) continue;
            if (!ready) continue;
            if (ready < 0) break;
            for (int i = 0; i < active.size(); ++i) {
                auto& input = active[i];
                if (!input.revents) continue;
                const auto& type = types[i];
                const auto limit = type.startsWith("image/") ? kClipMaxImageBytes
                    : type.startsWith("text/plain") ? 4 * MaxText : 16 * MiB;
                auto& data = partial[type];
                char buffer[65536];
                const auto count = ::read(input.fd, buffer, sizeof buffer);
                if (count < 0 && errno == EINTR) continue;
                if (count > 0 && data.size()+count <= limit) {
                    if (total->fetch_add(count)+count <= 192*MiB) {
                        reserved += count;
                        data.append(buffer,count);
                        continue;
                    }
                    *total -= count;
                }
                if (count > 0) { oversized=data.size()+count; large.insert(type); }
                if (!count && (!data.isEmpty() || preserveEmpty)) result.insert(type,std::move(data));
                ::close(input.fd);
                fds[type] = input.fd = -1;
                --left;
            }
        }
        return result;
    }
};

Formats encode(ClipWrite write)
{
    Formats result;
    if (write.payload) {
        auto payload=write.payload();
        write.text=std::move(payload.text);
        if (!write.asPlain) {
            write.imagePath=std::move(payload.imagePath);
            write.rtf=std::move(payload.rtf);
            write.html=std::move(payload.html);
            write.formats=std::move(payload.formats);
        }
    }
    clipmime::restoreCustom(result,write.formats);
    if (!write.text.isEmpty()) {
        result["text/plain"] = write.text.toUtf8();
        result["text/plain;charset=utf-8"] = result["text/plain"];
    }
    if (!write.html.isEmpty()) result["text/html"] = write.html;
    if (!write.rtf.isEmpty()) result["text/rtf"] = write.rtf;
    if (write.exports && !write.exports->prepare(write.files)) return {};
    if (!write.files.isEmpty()) {
        QByteArray uris, gnome("copy");
        for (const auto& file : write.files) {
            const auto uri = QUrl::fromLocalFile(file).toEncoded();
            uris += uri + "\r\n";
            gnome += '\n' + uri;
        }
        result["text/uri-list"] = uris;
        result["application/x-kde-cutselection"] = "0";
        result["x-special/gnome-copied-files"] = gnome;
    }
    if (!write.imagePath.isEmpty()) {
        QFile f(write.imagePath);
        if (!f.open(QIODevice::ReadOnly) || f.size() > kClipMaxImageBytes) return {};
        write.imageData = f.readAll();
    }
    if (!write.imageData.isEmpty()) {
        const auto& bytes = write.imageData;
        const auto type = bytes.startsWith("GIF") ? "image/gif" : bytes.startsWith("\xff\xd8") ? "image/jpeg" : "image/png";
        result[type] = bytes;
    }
    return result;
}
}

struct ClipboardWatcher::State : QObject {
    ClipboardWatcher& watcher;
    Options options;
    Callbacks callbacks;
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    wl_seat* seat = nullptr;
    zwp_keyboard_shortcuts_inhibit_manager_v1* inhibit=nullptr;
    zwp_keyboard_shortcuts_inhibitor_v1* hold=nullptr;
    org_kde_kwin_keystate* keys = nullptr;
    uint32_t ext = 0, wlr = 0, version = 1;
    std::unique_ptr<Transfer> transfer;
    QThreadPool readers, writers, encoder;
    QByteArray marker;
    QQueue<QByteArray> markers;
    DWORD serial = 0, restoring = 0;
    HWND destination = nullptr;
    bool initial = true, skip = false, own = false, live = false;
    quint64 epoch = 0, revision = 0, writes = 0;
    QDeadlineTimer expires, deadline;
    QTimer restoreTimer;
    std::shared_ptr<std::atomic<qsizetype>> total = std::make_shared<std::atomic<qsizetype>>(0);
    QMap<quint64,std::shared_ptr<Pipes>> jobs;
    QSemaphore decoding{1};
    quint64 jobId=0;
    Formats current, previous, outgoing;
    std::shared_ptr<exports::Batch> publishedFiles, pendingFiles, previousFiles;
    clipmime::Recent recent;
    QElapsedTimer lastWrite;
    Formats echo;
    std::function<void(std::optional<DWORD>)> pending;
    qint64 pendingId = 0;
    QTimer ack;

    State(ClipboardWatcher& w, Options opts, Callbacks cb) : watcher(w), options(std::move(opts)), callbacks(std::move(cb))
    {
        readers.setMaxThreadCount(6);
        restoreTimer.setSingleShot(true);
        connect(&restoreTimer,&QTimer::timeout,this,[this] {
            if (owns(restoring) && paste::isForeground(destination) && paste::authorized() && !previous.isEmpty()) {
                pendingFiles=std::move(previousFiles);
                publish(std::exchange(previous,{}),0,{},false);
            } else {
                previous.clear();
                previousFiles.reset();
            }
        });
        writers.setMaxThreadCount(8);
        encoder.setMaxThreadCount(1);
        ack.setSingleShot(true);
        connect(&ack, &QTimer::timeout, this, [this]{ complete(false); });
        auto* wayland = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
        if (!wayland || !(display = wayland->display())) {
            unsupported("ClipboardWatcher: Wayland");
            return;
        }
        paste::watchWindows(this, display);
        registry = wl_display_get_registry(display);
        static const wl_registry_listener listener {
            [](void* ptr, wl_registry* r, uint32_t id, const char* name, uint32_t v) {
                auto* self = static_cast<State*>(ptr);
                if (!strcmp(name,zwp_keyboard_shortcuts_inhibit_manager_v1_interface.name))
                    self->inhibit=static_cast<zwp_keyboard_shortcuts_inhibit_manager_v1*>(
                        wl_registry_bind(r,id,&zwp_keyboard_shortcuts_inhibit_manager_v1_interface,1));
                if (!strcmp(name, Ext::interface->name)) self->ext = id;
                if (!strcmp(name, Wlr::interface->name)) { self->wlr = id; self->version = qMin(v, 2u); }
                if (!strcmp(name, wl_seat_interface.name) && !self->seat)
                    self->seat = static_cast<wl_seat*>(wl_registry_bind(r,id,&wl_seat_interface,1));
                if (!strcmp(name, org_kde_kwin_keystate_interface.name) && v >= 5) {
                    self->keys = static_cast<org_kde_kwin_keystate*>(wl_registry_bind(r,id,&org_kde_kwin_keystate_interface,5));
                    keyState = 0;
                    static const org_kde_kwin_keystate_listener states {
                        [](void* ptr, org_kde_kwin_keystate*, uint32_t key, uint32_t state) {
                            if (key < 3 || key >= 8) return;
                            auto& held = *keyState;
                            if (state == ORG_KDE_KWIN_KEYSTATE_STATE_PRESSED) {
                                if (!held) ++gesture;
                                held |= 1u << key;
                            }
                            else held &= ~(1u << key);
                        }};
                    org_kde_kwin_keystate_add_listener(self->keys, &states, self);
                    org_kde_kwin_keystate_fetchStates(self->keys);
                }
            }, [](void*, wl_registry*, uint32_t) {}};
        wl_registry_add_listener(registry, &listener, this);
        if (wl_display_roundtrip(display) >= 0 && seat) {
            if (ext) transfer = std::make_unique<Control<Ext,State>>(this, ext, 1);
            else if (wlr) transfer = std::make_unique<Control<Wlr,State>>(this, wlr, version);
        }
        if (!transfer) { unsupported("ClipboardWatcher: data-control"); return; }
        watcher.m_running = true;
        watcher.m_listening = options.record;
        wl_display_roundtrip(display);
        initial = false;
    }
    ~State() override
    {
        for (auto& job : jobs) job->cancelled=true;
        if (owns(serial) && !current.isEmpty() && !paste::screenLocked()) handOffSelection(marker,current,publishedFiles ? publishedFiles->folder : QString());
        writers.waitForDone();
        readers.clear();
        readers.waitForDone();
        encoder.clear();
        encoder.waitForDone();
        transfer.reset();
        if (keys) { org_kde_kwin_keystate_destroy(keys); keyState.reset(); }
        if (hold) zwp_keyboard_shortcuts_inhibitor_v1_destroy(hold);
        if (inhibit) zwp_keyboard_shortcuts_inhibit_manager_v1_destroy(inhibit);
        if (seat) wl_seat_destroy(seat);
        if (registry) wl_registry_destroy(registry);
    }
    bool owns(DWORD number) const { return number && serial==number && live && own; }
    bool safe() const { return transfer && safeOffer(transfer->types); }
    bool safeOffer(const QList<QByteArray>& types) const
    {
        if (!watcher.running() || !transfer || paste::screenLocked() || types.size()>512) return false;
        for (const auto& type : types) {
            if (type.compare("x-kde-passwordManagerHint",Qt::CaseInsensitive)==0
                || type.compare("application/x-kde-passwordManagerHint",Qt::CaseInsensitive)==0
                || type.compare("application/x-keepassxc-password",Qt::CaseInsensitive)==0) return false;
        }
        return true;
    }
    void finished()
    {
        watcher.m_running = watcher.m_listening = false;
        cancelled();
        unsupported("Wayland data-control device finished");
    }
    void cancelled()
    {
        live=own=false;
        ++serial;
        restoreTimer.stop();
        if (ack.isActive()) complete(false);
    }
    void send(QByteArray data,int fd,bool active)
    {
        const DWORD requested=active && owns(restoring) && !expires.hasExpired() && paste::isForeground(destination)
            ? serial : 0;
        if (data.isEmpty() || !writers.tryStart([this,data,fd,requested] {
            if (!transmit(fd,data,requested!=0) || !requested) return;
            QMetaObject::invokeMethod(this,[this,requested] {
                if (requested==restoring && owns(requested) && !expires.hasExpired() && !restoreTimer.isActive())
                    restoreTimer.start(400);
            },Qt::QueuedConnection);
        })) ::close(fd);
    }
    void complete(bool ok)
    {
        ack.stop();
        if (ok) {
            current=std::exchange(outgoing,{});
            publishedFiles=std::exchange(pendingFiles,{});
            echo=current;
            lastWrite.start();
            QTimer::singleShot(2100,this,[this,token=marker] { if (token==marker) echo.clear(); });
            if (!previous.isEmpty()) QTimer::singleShot(4000,this,[this,token=marker] {
                if (marker==token && !restoring) {
                    previous.clear();
                    previousFiles.reset();
                }
            });
            if (pendingId && callbacks.reused) callbacks.reused(pendingId);
        } else {
            pendingFiles.reset();
            previous.clear();
            previousFiles.reset();
            outgoing.clear();
        }
        pendingId=0;
        if (auto done=std::exchange(pending,{})) done(ok ? std::optional(serial) : std::nullopt);
    }
    void publish(Formats data,qint64 id,std::function<void(std::optional<DWORD>)> done,bool save)
    {
        if (paste::screenLocked() || data.isEmpty() || !watcher.running() || !transfer || ack.isActive()) {
            pendingFiles.reset();
            if (done) done(std::nullopt);
            return;
        }
        ++writes;
        restoreTimer.stop();
        if (!save) {
            previous.clear();
            previousFiles.reset();
        } else if (previous.isEmpty() || !owns(restoring) || expires.hasExpired()) {
            previous=current;
            previousFiles=publishedFiles;
        }
        restoring=0;
        outgoing=data;
        pending=std::move(done);
        pendingId=id;
        marker="application/x-linuxshun-"+QUuid::createUuid().toByteArray(QUuid::Id128);
        markers.enqueue(marker);
        if (markers.size()>32) markers.dequeue();
        data.insert(marker,"1");
        ack.start(1200);
        transfer->publish(std::move(data));
        live=true;
        wl_display_flush(display);
    }
    using Received=std::function<void(Formats,ClipCapture,qint64)>;
    enum Selection { Clipboard, Primary, Snapshot };
    void read(bool plain,bool capture,QDeadlineTimer until,Received done,Selection mode=Clipboard)
    {
        if (!transfer || until.hasExpired()) { done({},{},-1); return; }
        const auto& offered=mode==Primary ? transfer->primaryTypes : transfer->types;
        if (!safeOffer(offered) || (mode==Snapshot && offered.size()>64)) { done({},{},-1); return; }
        auto types=mode==Snapshot ? offered : clipmime::wanted(offered,plain,options.images);
        if (mode==Snapshot) types=QSet<QByteArray>(types.begin(),types.end()).values();
        if (types.isEmpty()) { done({},{},0); return; }
        auto job=std::make_shared<Pipes>();
        job->preserveEmpty=mode==Snapshot;
        job->deadline=until;
        job->total=total;
        auto id=++jobId;
        // 先确保有线程排空所有管道，再发 receive。截止时间从选择变化开始算。
        if (!readers.tryStart([this,job,id,done,capture,opts=options,app=paste::source()] {
            Formats data;
            ClipCapture clip;
            qint64 skipped=0;
            try {
                qint64 excess=0;
                data=job->readAll(excess);
                if (job->cancelled) skipped=-1;
                else if (capture) {
                    const bool picture=std::ranges::any_of(data.keys(),[](const auto& type){return type.startsWith("image/");});
                    if (!picture || decoding.tryAcquire(1,job->deadline)) {
                        auto release=qScopeGuard([&]{if (picture) decoding.release();});
                        clip=clipmime::capture(data,job->large,opts,app,skipped);
                    } else skipped=-1;
                } else if (excess) skipped=-1;
            } catch (...) { skipped=-1; qWarning("Clipboard receive aborted"); }
            QMetaObject::invokeMethod(this,[this,id,job,done,data,clip,skipped] {
                jobs.remove(id);
                done(data,clip,job->cancelled ? -1 : skipped);
            },Qt::QueuedConnection);
        })) {
            if (!jobs.isEmpty()) jobs.first()->cancelled=true;
            QTimer::singleShot(15,this,[this,plain,capture,until,done,mode,number=serial,generation=epoch] {
                if (number==serial && generation==epoch) read(plain,capture,until,done,mode);
                else done({},{},-1);
            });
            return;
        }
        jobs.insert(id,job);
        for (const auto& type : types) {
            int fd[2];
            if (pipe2(fd,O_CLOEXEC)) continue;
            if (mode==Primary) transfer->receivePrimary(type,fd[1]);
            else transfer->receive(type,fd[1]);
            ::close(fd[1]);
            job->fds.insert(type,fd[0]);
        }
        wl_display_flush(display);
        job->ready.release();
    }
    quint64 request=0;
    HWND copying=nullptr;
    std::function<void()> onCopy;
    QByteArray gestureRestore;
    bool gestureOffer()
    {
        if (transfer->types.isEmpty()) return false;
        // 只有紧跟临时写入且标记配对的还原才免记。下一次正常复制仍可被忽略。
        const auto expected=std::exchange(gestureRestore,{});
        for (const auto& type:transfer->types) {
            if (!expected.isEmpty() && type==expected) return true;
            if (gestureTransfer::matches(type,gestureTransfer::temporary)) {
                gestureRestore=gestureTransfer::restored+type.right(32);
                return true;
            }
        }
        return false;
    }
    bool ignored=false;
    bool privateOffer=false;
    QString source;
    quint64 emptyAt=0;
    void selection()
    {
        ++serial;
        ++revision;
        deadline=QDeadlineTimer(1900);
        privateOffer=false;
        own=live && transfer->types.contains(marker);
        if (own) {
            gestureRestore.clear();
            if (ack.isActive()) complete(true);
            return;
        }
        restoreTimer.stop();
        restoring=0;
        previous.clear();
        previousFiles.reset();
        publishedFiles.reset();
        current.clear();
        if (transfer->types.isEmpty()) emptyAt=revision;
        if (gestureOffer()) { ignored=true; return; }
        if (onCopy && !transfer->types.isEmpty() && paste::isForeground(copying)) {
            ignored=true;
            std::exchange(onCopy,{})();
            return;
        }
        ignored=initial || !options.record || QGuiApplication::clipboard()->ownsClipboard()
            || (!transfer->types.isEmpty() && watcher.consumeIgnore());
        source=paste::source();
        if (!ignored) lateFormat();
    }
    void lateFormat()
    {
        if (ignored || own || privateOffer) return;
        if (!safe()) { ++revision; privateOffer=true; return; }
        for (const auto& type : transfer->types) if (markers.contains(type)) return;
        const auto app=source;
        const auto leaf=app.section(u'.',-1);
        for (const auto& name : {app,leaf,app+u".exe"_s,leaf+u".exe"_s})
            if (options.excludedApps.contains(name,Qt::CaseInsensitive)) return;
        const auto stamp=++revision;
        QTimer::singleShot(0,this,[this,stamp,number=serial,generation=epoch] {
            if (stamp!=revision || generation!=epoch || !options.record || !safe()) return;
            read(false,true,deadline,[this,stamp,number,generation](Formats data,ClipCapture capture,qint64 skipped) {
                if (skipped<0 || generation!=epoch || !options.record || paste::screenLocked()) return;
                if (skipped && callbacks.skippedTooBig) callbacks.skippedTooBig(skipped);
                if (capture.text.isEmpty() && capture.imageData.isEmpty()) return;
                // 来源关闭管道后随即退出时，先处理同轮的 selection(NULL)。
                QTimer::singleShot(30,this,[this,stamp,number,generation,data,capture] {
                    if (generation!=epoch || emptyAt>stamp || paste::screenLocked()
                        || (number==serial && (revision!=stamp || !safe()))) return;
                    if (serial==number) current=data;
                    if (lastWrite.isValid() && lastWrite.elapsed()<2000 && !echo.isEmpty()) {
                        bool same=true;
                        for (auto it=data.cbegin();it!=data.cend();++it)
                            if (echo.value(it.key())!=it.value()) {same=false;break;}
                        if (same) return;
                    }
                    if (callbacks.captured && recent.accepts(capture)) callbacks.captured(capture);
                });
            });
        });
    }

};

ClipboardWatcher::ClipboardWatcher(Options opts, Callbacks callbacks)
{
    m_state = std::make_unique<State>(*this,std::move(opts),std::move(callbacks));
}
ClipboardWatcher::~ClipboardWatcher() { m_state.reset(); }
void ClipboardWatcher::setOptions(Options opts)
{
    if (opts.record != m_state->options.record || opts.images != m_state->options.images
        || opts.excludedApps != m_state->options.excludedApps) {
        ++m_state->epoch;
        for (auto& job : m_state->jobs) job->cancelled=true;
        if (!m_state->own) m_state->current.clear();
        m_state->previous.clear();
        m_state->previousFiles.reset();
    }
    m_state->options = std::move(opts);
    m_listening = m_state->options.record && running();
}
bool ClipboardWatcher::consumeIgnore() { return std::exchange(m_state->skip,false); }
void ClipboardWatcher::ignoreNext() { m_state->skip = true; }
void ClipboardWatcher::recordHeldNow()
{
    // Wayland 的读取收到即开始，没有 Windows 的延迟入库阶段。
    if (m_state->display) wl_display_flush(m_state->display);
}
DWORD ClipboardWatcher::sequence() const { return m_state->serial; }
quint64 clipboardGesture() { return gesture; }
Qt::KeyboardModifiers heldClipboardKeys()
{
    if (!keyState) return QGuiApplication::keyboardModifiers();
    Qt::KeyboardModifiers mods;
    if (*keyState & (1u << ORG_KDE_KWIN_KEYSTATE_KEY_ALT)) mods |= Qt::AltModifier;
    if (*keyState & (1u << ORG_KDE_KWIN_KEYSTATE_KEY_CONTROL)) mods |= Qt::ControlModifier;
    if (*keyState & (1u << ORG_KDE_KWIN_KEYSTATE_KEY_SHIFT)) mods |= Qt::ShiftModifier;
    if (*keyState & (1u << ORG_KDE_KWIN_KEYSTATE_KEY_META)) mods |= Qt::MetaModifier;
    return mods;
}
bool paste::modifiersDown()
{
    return keyState ? *keyState != 0 : QGuiApplication::keyboardModifiers() != Qt::NoModifier;
}
QJsonObject ClipboardWatcher::diagnosticStatus() const
{
    return {{u"running"_s,running()},{u"listening"_s,listening()},{u"ext"_s,m_state->ext != 0}};
}
void ClipboardWatcher::write(ClipWrite data,std::function<void(std::optional<DWORD>)> done)
{
    writeGuarded(std::move(data),sequence(),false,[]{return true;},std::move(done));
}

void ClipboardWatcher::writeGuarded(ClipWrite data,DWORD number,bool restore,std::function<bool()> valid,
                                    std::function<void(std::optional<DWORD>)> done)
{
    auto* s=m_state.get();
    const auto generation=++s->writes;
    s->restoreTimer.stop();
    auto start=[s,number,restore,generation,valid,done,data=std::move(data)]() mutable {
        if (number!=s->serial || generation!=s->writes || !valid()) { done(std::nullopt); return; }
        s->encoder.start([s,number,restore,generation,valid,done,data=std::move(data)]() mutable {
            const auto id=data.id;
            auto files=data.exports;
            Formats formats;
            try { formats=encode(std::move(data)); } catch (...) { qWarning("Clipboard encoding failed"); }
            QMetaObject::invokeMethod(s,[s,number,generation,valid,formats,id,restore,done,files] {
                if (s->serial!=number || generation!=s->writes || !valid()) {done(std::nullopt);return;}
                if (formats.isEmpty()) {done(std::nullopt);return;}
                s->pendingFiles=files;
                s->publish(formats,id,done,restore);
            },Qt::QueuedConnection);
        });
    };
    if (restore && !s->own && s->current.isEmpty() && s->safe() && s->options.record) {
        s->read(false,false,QDeadlineTimer(1900),[s,number,start](Formats snapshot,ClipCapture,qint64 skipped) mutable {
            if (s->serial==number && !skipped && s->safe()) s->current=std::move(snapshot);
            start();
        });
    } else start();
}

void ClipboardWatcher::restoreAfterPaste(DWORD number,HWND destination)
{
    auto* s=m_state.get();
    if (!s->owns(number) || s->previous.isEmpty()) return;
    s->restoring=number;
    s->destination=destination;
    s->expires=QDeadlineTimer(4000);
    QTimer::singleShot(4100,s,[s,number] {
        if (s->restoring==number && !s->restoreTimer.isActive()) {
            s->restoring=0;
            s->previous.clear();
            s->previousFiles.reset();
        }
    });
}
// 仅连选期间、仅本窗口有焦点时接收组合键，防止 Meta+Esc 被系统监视器先处理。
void ClipboardWatcher::holdShortcuts(QWindow* window)
{
    auto* s=m_state.get();
    if (!s->inhibit || !s->seat) return;
    if (s->hold) zwp_keyboard_shortcuts_inhibitor_v1_destroy(std::exchange(s->hold,nullptr));
    if (window) {
        auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
        if (!native || !native->surface()) return;
        s->hold=zwp_keyboard_shortcuts_inhibit_manager_v1_inhibit_shortcuts(s->inhibit,native->surface(),s->seat);
        static const zwp_keyboard_shortcuts_inhibitor_v1_listener listener{
            [](void*,auto*){}, [](void*,auto*){}
        };
        zwp_keyboard_shortcuts_inhibitor_v1_add_listener(s->hold,&listener,s);
    }
    wl_display_flush(s->display);
}
#include "SelectedWords.inc"
void ClipboardWatcher::readPlainText(std::function<void(std::optional<QString>)> done)
{
    auto* s=m_state.get();
    if (!s->safe()) { done(std::nullopt); return; }
    if (s->own) { done(textOf(s->current)); return; }
    s->read(true,false,QDeadlineTimer(1900),[s,number=s->serial,done](Formats data,ClipCapture,qint64 skipped) {
        if (skipped || number!=s->serial || !s->safe()) done(std::nullopt);
        else done(textOf(data));
    });
}

} // namespace ws
