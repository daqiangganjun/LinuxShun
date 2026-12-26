#include "Media.h"
#include "RecordingAudio.h"
#include <QPainter>
#include <QScopeGuard>
#include <deque>
#include <mutex>
#include <fcntl.h>
#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <spa/param/audio/format-utils.h>
#include <spa/buffer/meta.h>

namespace ws::capture::recording {
using namespace Qt::StringLiterals;
namespace {
thread_local QPoint cursor(-1,-1);
struct Feed {
    pw_thread_loop* loop = nullptr;
    pw_stream* stream = nullptr;
    std::atomic<bool> failed{false}, started{false}, closing{false};
    pw_context* context = nullptr; // 只在用别人给的描述符时自建
    pw_core* core = nullptr;
    spa_hook listener{};
    std::mutex mutex;
    virtual void frame(spa_buffer*)=0;
    virtual void format(const spa_pod*) {}
    void connect(pw_properties* props, uint32_t node, const spa_pod* param, bool automatic, int remote = -1)
    {
        static std::once_flag once;
        std::call_once(once,[]{ pw_init(nullptr,nullptr); });
        loop = pw_thread_loop_new("capture",nullptr);
        if (!loop) {
            pw_properties_free(props);
            throw Failure{u"PipeWire loop"_s,-ENOMEM};
        }
        static const pw_stream_events events=[] {
            pw_stream_events e{};
            e.version=PW_VERSION_STREAM_EVENTS;
            e.state_changed=[](void* data,pw_stream_state old,pw_stream_state state,const char* reason) {
                auto* self=static_cast<Feed*>(data);
                if (self->closing) return;
                if (state==PW_STREAM_STATE_ERROR || (state==PW_STREAM_STATE_UNCONNECTED && old!=PW_STREAM_STATE_UNCONNECTED)) {
                    self->failed=true;
                    qWarning("PipeWire disconnected: %s", reason ? reason : "node closed");
                }
                if (state==PW_STREAM_STATE_STREAMING) self->started=true;
            };
            e.param_changed=[](void* data,uint32_t id,const spa_pod* pod) {
                if (pod && id==SPA_PARAM_Format) static_cast<Feed*>(data)->format(pod);
            };
            e.process=[](void* data) {
                auto* self=static_cast<Feed*>(data);
                while (auto* b=pw_stream_dequeue_buffer(self->stream)) {
                    try { self->frame(b->buffer); }
                    catch (...) { self->failed=true; }
                    pw_stream_queue_buffer(self->stream,b);
                }
            };
            return e;
        }();
        if (remote<0) stream = pw_stream_new_simple(pw_thread_loop_get_loop(loop),"LinuxShun",props,&events,this);
        else {
            context = pw_context_new(pw_thread_loop_get_loop(loop),nullptr,0);
            // 连接会接管描述符，复制一份给它。
            if (context) core = pw_context_connect_fd(context,fcntl(remote,F_DUPFD_CLOEXEC,3),nullptr,0);
            if (core) stream = pw_stream_new(core,"LinuxShun",props);
            else pw_properties_free(props);
            if (stream) pw_stream_add_listener(stream,&listener,&events,this);
        }
        if (!stream) throw Failure{u"PipeWire connection"_s,-EIO};
        auto flags = pw_stream_flags(PW_STREAM_FLAG_MAP_BUFFERS|PW_STREAM_FLAG_AUTOCONNECT);
        if (!automatic) flags=pw_stream_flags(flags|PW_STREAM_FLAG_DONT_RECONNECT);
        check(pw_stream_connect(stream,PW_DIRECTION_INPUT,node,flags,&param,1),"PipeWire input");
        check(pw_thread_loop_start(loop),"PipeWire start");
        if (automatic) {
            for (int i=0; i<150 && !started && !failed; ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (!started || failed) throw Failure{u"PipeWire audio device"_s,-ENODEV};
        }
    }
    void close()
    {
        if (!loop) return;
        closing=true;
        pw_thread_loop_stop(loop);
        if (stream) pw_stream_destroy(stream);
        if (core) pw_core_disconnect(core);
        if (context) pw_context_destroy(context);
        stream=nullptr;
        core=nullptr;
        context=nullptr;
        pw_thread_loop_destroy(loop);
        loop=nullptr;
    }
    virtual ~Feed() { close(); }
};
}
QPoint cursorPosition() { return cursor; }

struct Source::Impl : Feed {
    spa_video_info_raw info{};
    QImage latest, cached, current, shape;
    QPoint at{-1,-1}, hotspot;
    QSize wanted;
    QString ink;
    bool metadata=false;
    std::function<void(const QImage&)> sink;
    QRectF crop;
    QPoint origin; // crop 左上角在流画面中的像素位置
    int remote=-1;
    explicit Impl(const Options& o) : wanted(o.region.size()), ink(o.overlayFile), metadata(o.cursor && o.cursorTrail) {}
    ~Impl() override { close(); }
    void open(const Options& o)
    {
        if (!o.node || o.node==PW_ID_ANY) throw Failure{u"KWin stream node"_s,-EINVAL};
        uint8_t storage[1024];
        spa_pod_builder b=SPA_POD_BUILDER_INIT(storage,sizeof storage);
        const spa_fraction fps{uint32_t(o.fps),1};
        auto* format=static_cast<spa_pod*>(spa_pod_builder_add_object(&b,
            SPA_TYPE_OBJECT_Format,SPA_PARAM_EnumFormat,
            SPA_FORMAT_mediaType,SPA_POD_Id(SPA_MEDIA_TYPE_video),
            SPA_FORMAT_mediaSubtype,SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
            SPA_FORMAT_VIDEO_format,SPA_POD_CHOICE_ENUM_Id(5,SPA_VIDEO_FORMAT_BGRx,SPA_VIDEO_FORMAT_BGRx,
                SPA_VIDEO_FORMAT_BGRA,SPA_VIDEO_FORMAT_RGBx,SPA_VIDEO_FORMAT_RGBA),
            SPA_FORMAT_VIDEO_maxFramerate,SPA_POD_Fraction(&fps)));
        connect(pw_properties_new(PW_KEY_MEDIA_TYPE,"Video",PW_KEY_MEDIA_CATEGORY,"Capture",
            PW_KEY_MEDIA_ROLE,"Screen",nullptr),o.node,format,false,remote);
    }
    void format(const spa_pod* pod) override
    {
        if (spa_format_video_raw_parse(pod,&info)<0 || !info.size.width || !info.size.height
            || info.size.width>16384 || info.size.height>16384) {
            failed=true;
            return;
        }
        uint8_t storage[1024];
        spa_pod_builder b=SPA_POD_BUILDER_INIT(storage,sizeof storage);
        const spa_pod* params[] {
            static_cast<spa_pod*>(spa_pod_builder_add_object(&b,SPA_TYPE_OBJECT_ParamBuffers,SPA_PARAM_Buffers,
                SPA_PARAM_BUFFERS_buffers,SPA_POD_CHOICE_RANGE_Int(sink ? 8 : 4,2,12),
                SPA_PARAM_BUFFERS_dataType,SPA_POD_CHOICE_FLAGS_Int(1<<SPA_DATA_MemFd))),
            static_cast<spa_pod*>(spa_pod_builder_add_object(&b,SPA_TYPE_OBJECT_ParamMeta,SPA_PARAM_Meta,
                SPA_PARAM_META_type,SPA_POD_Id(SPA_META_Cursor),
                SPA_PARAM_META_size,SPA_POD_Int(int(sizeof(spa_meta_cursor)+sizeof(spa_meta_bitmap)+256*256*4))))
        };
        if (pw_stream_update_params(stream,params,metadata ? 2 : 1)<0) failed=true;
    }
    void pointer(spa_buffer* buffer)
    {
        auto* meta=spa_buffer_find_meta(buffer,SPA_META_Cursor);
        if (!meta || meta->size<sizeof(spa_meta_cursor)) return;
        auto* p=static_cast<spa_meta_cursor*>(meta->data);
        if (!p->id) return;
        at={p->position.x,p->position.y};
        hotspot={p->hotspot.x,p->hotspot.y};
        if (!p->bitmap_offset || p->bitmap_offset>meta->size-sizeof(spa_meta_bitmap)) return;
        auto* bmp=SPA_MEMBER(p,p->bitmap_offset,spa_meta_bitmap);
        if (!bmp->offset) { shape={}; return; }
        if (!bmp->size.width || bmp->size.width>256 || bmp->size.height>256 || bmp->stride<int(bmp->size.width*4)
            || quint64(p->bitmap_offset)+bmp->offset+quint64(bmp->stride)*bmp->size.height>meta->size) return;
        const auto format=bmp->format==SPA_VIDEO_FORMAT_RGBA ? QImage::Format_RGBA8888_Premultiplied : QImage::Format_ARGB32_Premultiplied;
        shape=QImage(SPA_MEMBER(bmp,bmp->offset,uchar),bmp->size.width,bmp->size.height,bmp->stride,format).copy();
    }
    void frame(spa_buffer* buffer) override
    {
        const std::lock_guard guard(mutex);
        if (metadata) pointer(buffer);
        if (!buffer->n_datas) return;
        const auto& source=buffer->datas[0];
        auto* chunk=source.chunk;
        if (!chunk || !chunk->size || !source.data || (chunk->flags&SPA_CHUNK_FLAG_CORRUPTED)) return;
        const int width=info.size.width, height=info.size.height;
        if (width<=0 || height<=0 || chunk->stride<width*4 || quint64(chunk->offset)+quint64(chunk->stride)*height>source.maxsize) {
            failed=true;
            return;
        }
        const QRect keep=crop.isEmpty() ? QRect(0,0,width,height)
            : QRect(qRound(crop.x()*width),qRound(crop.y()*height),qRound(crop.width()*width),qRound(crop.height()*height))
                .intersected(QRect(0,0,width,height));
        if (keep.isEmpty()) return;
        origin=keep.topLeft();
        QImage image(static_cast<const uchar*>(source.data)+chunk->offset+qsizetype(keep.y())*chunk->stride+keep.x()*4,
            keep.width(),keep.height(),chunk->stride,QImage::Format_RGB32);
        const bool rgb=info.format==SPA_VIDEO_FORMAT_RGBx || info.format==SPA_VIDEO_FORMAT_RGBA;
        if (sink) {
            if (rgb) sink(image.rgbSwapped());
            else sink(image);
            return;
        }
        latest=rgb ? image.rgbSwapped() : image.copy();
    }
};
Source::Source(const Options& o, std::function<void(const QImage&)> sink, int remote, QRectF crop)
    : d(std::make_unique<Impl>(o))
{
    d->sink=std::move(sink);
    // 录屏子进程经 Options 拿到描述符和裁剪，长截图直接传参。
    d->remote=remote<0 ? o.remote : remote;
    d->crop=crop.isEmpty() ? o.crop : crop;
    d->open(o);
}
Source::~Source() = default;
bool Source::lost() const { return d->failed; }
QImage* Source::next()
{
    if (d->failed) throw Failure{u"PipeWire stream lost"_s,-EPIPE};
    QImage bitmap;
    QPoint pos;
    {
        const std::lock_guard guard(d->mutex);
        if (!d->latest.isNull()) d->cached=std::exchange(d->latest,{});
        if (d->cached.isNull()) return nullptr;
        bitmap=d->shape;
        cursor=d->at-d->origin;
        pos=cursor-d->hotspot;
    }
    d->current=d->cached;
    if (!bitmap.isNull() && cursor.x()>=0) QPainter(&d->current).drawImage(pos,bitmap);
    if (d->current.size()!=d->wanted) {
        if (std::abs(d->current.width()-d->wanted.width())<=2 && std::abs(d->current.height()-d->wanted.height())<=2)
            d->current=d->current.copy(QRect({},d->wanted));
        else d->current=d->current.scaled(d->wanted,Qt::IgnoreAspectRatio,Qt::FastTransformation);
    }
    if (!d->ink.isEmpty() && QFile::exists(d->ink)) {
        QImage overlay(d->ink,"PNG");
        if (!overlay.isNull()) QPainter(&d->current).drawImage(d->current.rect(),overlay);
    }
    if (d->current.isNull()) throw Failure{u"PipeWire video frame"_s,-ENOMEM};
    return &d->current;
}

struct Audio::Impl : Feed {
    struct Block { qint64 time; std::vector<qint16> pcm; };
    std::deque<Block> queue;
    AudioTrack track;
    bool monitor;
    explicit Impl(bool loopback) : monitor(loopback) {}
    ~Impl() override { close(); }
    void open()
    {
        uint8_t storage[1024];
        spa_pod_builder b=SPA_POD_BUILDER_INIT(storage,sizeof storage);
        spa_audio_info_raw raw{.format=SPA_AUDIO_FORMAT_S16_LE,.rate=48000,.channels=2,
            .position={SPA_AUDIO_CHANNEL_FL,SPA_AUDIO_CHANNEL_FR}};
        auto* format=spa_format_audio_raw_build(&b,SPA_PARAM_EnumFormat,&raw);
        auto* props=pw_properties_new(PW_KEY_MEDIA_TYPE,"Audio",PW_KEY_MEDIA_CATEGORY,"Capture",
            PW_KEY_MEDIA_ROLE,"Production",PW_KEY_NODE_LATENCY,"480/48000",nullptr);
        if (monitor) pw_properties_set(props,PW_KEY_STREAM_CAPTURE_SINK,"true");
        connect(props,PW_ID_ANY,format,true);
    }
    void frame(spa_buffer* buffer) override
    {
        if (!buffer->n_datas) return;
        const auto& source=buffer->datas[0];
        if (!source.chunk || !source.data) return;
        const auto& chunk=*source.chunk;
        if (!chunk.size || chunk.size%4 || quint64(chunk.offset)+chunk.size>source.maxsize) return;
        auto* bytes=static_cast<const uchar*>(source.data)+chunk.offset;
        Block block{nowTicks()-qint64(chunk.size/4)*10000000/48000,std::vector<qint16>(chunk.size/2)};
        memcpy(block.pcm.data(),bytes,chunk.size);
        const std::lock_guard guard(mutex);
        if (queue.size()>=64) queue.pop_front();
        queue.push_back(std::move(block));
    }
};
Audio::Audio(bool monitor) : d(std::make_unique<Impl>(monitor)) { d->open(); }
Audio::~Audio() = default;
void Audio::start() { const std::lock_guard guard(d->mutex); d->queue.clear(); }
void Audio::collect(const Timeline& timeline,qint64,bool paused)
{
    if (d->failed) throw Failure{u"PipeWire audio disconnected"_s,-ENODEV};
    std::deque<Impl::Block> blocks;
    { const std::lock_guard guard(d->mutex); blocks.swap(d->queue); }
    if (paused) { d->track.rest(); return; }
    for (auto& packet: blocks)
        d->track.add(timeline.elapsed(packet.time)*48000/10000000,packet.pcm.data(),packet.pcm.size()/2,false);
}
void Audio::mix(std::span<int> samples,qint64 first) { d->track.mix(samples,first); }
QString Audio::summary() const { return (d->monitor ? u"monitor "_s : u"mic "_s)+d->track.summary(); }
}
