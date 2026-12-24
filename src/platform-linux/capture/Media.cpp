#include "Media.h"
#include <QPainter>
#include <QFileInfo>
#include <QtEndian>
#include <QScopeGuard>
#include <gif_lib.h>
#include <unistd.h>
#include <future>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

using namespace Qt::StringLiterals;
namespace ws::capture::recording {
// 磁盘写满时半个 moof 会令解码器拒绝整段。只处理本次独占打开的文件。
void recoverFragments(QFile& file)
{
    const qint64 size=file.size();
    qint64 at=0,complete=0;
    while (size-at>=8) {
        uchar bytes[8];
        if (pread(file.handle(),bytes,8,at)!=8) break;
        const qint64 length=qFromBigEndian<quint32>(bytes);
        if (length<8 || length>size-at) break;
        at+=length;
        if (!memcmp(bytes+4,"mdat",4)) complete=at;
    }
    if (complete && complete<size) {
        if (ftruncate(file.handle(),complete) || fdatasync(file.handle()))
            qWarning("MP4 fragment recovery failed: %s",strerror(errno));
        else
            qInfo()<<"Recovered complete MP4 fragments, bytes"<<complete;
    }
}

void check(int result, const char* stage)
{
    if (result < 0) {
        char error[AV_ERROR_MAX_STRING_SIZE]{};
        av_strerror(result, error, sizeof error);
        qWarning("Media: %s: %s", stage, error);
        throw Failure{QString::fromLatin1(stage), result};
    }
}
namespace {
constexpr AVRational ticks{1, 10000000};
template<class T> T* checked(T* p)
{
    if (!p) throw Failure{u"media allocation"_s,-ENOMEM};
    return p;
}
struct Frame {
    AVFrame* p = checked(av_frame_alloc());
    ~Frame() { av_frame_free(&p); }
    AVFrame* operator->() const { return p; }
};
struct Packet {
    AVPacket* p = checked(av_packet_alloc());
    ~Packet() { av_packet_free(&p); }
};
struct Track {
    AVCodecContext* codec = nullptr;
    AVStream* stream = nullptr;
    ~Track() { avcodec_free_context(&codec); }
    AVCodecContext* create(AVFormatContext* container, const AVCodec* type)
    {
        if (!type) throw Failure{u"encoder unavailable"_s,-ENOSYS};
        stream = checked(avformat_new_stream(container,nullptr));
        codec = checked(avcodec_alloc_context3(type));
        codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        return codec;
    }
    void open()
    {
        check(avcodec_open2(codec,codec->codec,nullptr),"open codec");
        stream->time_base = codec->time_base;
        check(avcodec_parameters_from_context(stream->codecpar,codec),"stream format");
    }
};
int writeOutput(void* context, const uint8_t* data, int size)
{
    auto& file = *static_cast<QFile*>(context);
    return file.write(reinterpret_cast<const char*>(data), size) == size && file.flush() ? size : AVERROR(ENOSPC);
}
}
struct Encoder::Impl {
    QFile& file;
    AVFormatContext* mux = nullptr;
    AVIOContext* io = nullptr;
    AVBufferRef* device = nullptr;
    Track video, sound;
    Frame pixels, samples;
    Packet packet;
    SwsContext* scale = nullptr;
    int filled = 0;
    int64_t audioPts = 0;
    bool finished = false;
    std::future<int> syncing;

    void syncFragment()
    {
        // 文件已交给内核。后台至多一个同步请求，不能让其他进程的磁盘拥塞拖过下一帧。
        if (syncing.valid()) {
            if (syncing.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            check(syncing.get(),"MP4 sync");
        }
        syncing=std::async(std::launch::async,[fd=file.handle()] {
            return fdatasync(fd)<0 ? -errno : 0;
        });
    }
    explicit Impl(QFile& out) : file(out) {}
    ~Impl()
    {
        sws_freeContext(scale);
        av_buffer_unref(&device);
        if (mux) avformat_free_context(mux);
        if (io) av_freep(&io->buffer);
        avio_context_free(&io);
    }
    void init(const Options& o, bool hardware, int multiplier)
    {
        check(avformat_alloc_output_context2(&mux,nullptr,"mp4",nullptr),"MP4 container");
        auto* v = video.create(mux,avcodec_find_encoder_by_name(hardware ? "h264_vaapi" : "libx264"));
        v->width = ((o.region.width()*multiplier+1)&~1);
        v->height = ((o.region.height()*multiplier+1)&~1);
        v->time_base = {1,o.fps};
        v->framerate = {o.fps,1};
        v->gop_size = std::max(1,o.fps/2);
        v->max_b_frames = 0;
        v->color_primaries = AVCOL_PRI_BT709;
        v->color_trc = AVCOL_TRC_BT709;
        v->colorspace = AVCOL_SPC_BT709;
        v->color_range = AVCOL_RANGE_MPEG;
        v->thread_count = 2;
        if (o.bitrateOnly) v->bit_rate = videoBitrate({v->width,v->height},o.fps,o.quality);
        if (hardware) {
            av_opt_set_int(v->priv_data,"async_depth",5,0);
            av_opt_set_int(v->priv_data,"quality",6,0);
            check(av_hwdevice_ctx_create(&device,AV_HWDEVICE_TYPE_VAAPI,nullptr,nullptr,0),"VAAPI device");
            v->pix_fmt = AV_PIX_FMT_VAAPI;
            v->hw_frames_ctx = checked(av_hwframe_ctx_alloc(device));
            auto* pool = reinterpret_cast<AVHWFramesContext*>(v->hw_frames_ctx->data);
            pool->format = v->pix_fmt;
            pool->sw_format = AV_PIX_FMT_NV12;
            pool->width = v->width;
            pool->height = v->height;
            pool->initial_pool_size = 10;
            check(av_hwframe_ctx_init(v->hw_frames_ctx),"VAAPI frames");
            if (!o.bitrateOnly) check(av_opt_set_int(v->priv_data,"qp",quantizer(o.quality),0),"VAAPI quality");
        } else {
            v->pix_fmt = AV_PIX_FMT_YUV420P;
            av_opt_set(v->priv_data,"preset","ultrafast",0);
            av_opt_set(v->priv_data,"tune","zerolatency",0);
            if (!o.bitrateOnly) check(av_opt_set_int(v->priv_data,"qp",quantizer(o.quality),0),"H264 quality");
        }
        video.open();
        pixels->width = v->width;
        pixels->height = v->height;
        pixels->format = hardware ? AV_PIX_FMT_NV12 : v->pix_fmt;
        check(av_frame_get_buffer(pixels.p,32),"pixel buffer");
        const auto input = o.region.size() + QSize(o.region.width()%2,o.region.height()%2) * (multiplier==1);
        scale = checked(sws_getContext(input.width(),input.height(),AV_PIX_FMT_BGRA,v->width,v->height,
            AVPixelFormat(pixels->format),SWS_POINT,nullptr,nullptr,nullptr));
        const int* matrix = sws_getCoefficients(SWS_CS_ITU709);
        check(sws_setColorspaceDetails(scale,matrix,1,matrix,0,0,65536,65536),"BT709");
        if (o.microphone || o.systemAudio) {
            auto* a = sound.create(mux,avcodec_find_encoder(AV_CODEC_ID_AAC));
            a->sample_rate = 48000;
            a->time_base = {1,48000};
            a->bit_rate = 160000;
            av_channel_layout_default(&a->ch_layout,2);
            a->sample_fmt = AV_SAMPLE_FMT_FLTP;
            sound.open();
            samples->format = a->sample_fmt;
            samples->sample_rate = a->sample_rate;
            samples->nb_samples = a->frame_size;
            av_channel_layout_default(&samples->ch_layout,2);
            check(av_frame_get_buffer(samples.p,0),"audio buffer");
        }
        if (!file.resize(0) || !file.seek(0)) throw Failure{u"MP4 staging"_s,-EIO};
        io = checked(avio_alloc_context(checked(static_cast<unsigned char*>(av_malloc(32768))),32768,1,&file,nullptr,writeOutput,nullptr));
        mux->pb = io;
        mux->flags |= AVFMT_FLAG_CUSTOM_IO;
        AVDictionary* flags = nullptr;
        av_dict_set(&flags,"movflags","empty_moov+frag_keyframe+default_base_moof",0);
        auto cleanup = qScopeGuard([&] { av_dict_free(&flags); });
        check(avformat_write_header(mux,&flags),"MP4 header");
        avio_flush(io);
        check(io->error,"MP4 header flush");
    }
    void encode(Track& track, AVFrame* frame)
    {
        check(avcodec_send_frame(track.codec,frame),"encode frame");
        for (;;) {
            const int r = avcodec_receive_packet(track.codec,packet.p);
            if (r==AVERROR_EOF || r==AVERROR(EAGAIN)) break;
            check(r,"encoder output");
            packet.p->stream_index = track.stream->index;
            if (!packet.p->duration) packet.p->duration = &track == &video ? 1 : track.codec->frame_size;
            av_packet_rescale_ts(packet.p,track.codec->time_base,track.stream->time_base);
            const bool sync = &track == &video && (packet.p->flags & AV_PKT_FLAG_KEY);
            check(av_interleaved_write_frame(mux,packet.p),"write MP4 fragment");
            if (sync) {
                avio_flush(io);
                syncFragment();
            }
            check(io->error,"MP4 write");
        }
    }
    void flushSamples()
    {
        samples->pts = audioPts;
        samples->nb_samples = filled;
        encode(sound,samples.p);
        audioPts += filled;
        filled = 0;
    }
};

Encoder::Encoder(const Options& o, QFile& file, bool hw, int multiplier)
    : d(std::make_unique<Impl>(file)), actualHardware(hw)
{
    av_log_set_level(AV_LOG_ERROR);
    d->init(o,hw,multiplier);
    encoder = QString::fromLatin1(d->video.codec->codec->name);
    rate = o.bitrateOnly ? u"bitrate %1 kbps"_s.arg(d->video.codec->bit_rate/1000) : u"quality %1"_s.arg(o.quality);
}
Encoder::~Encoder() = default;
void Encoder::write(QImage* image,qint64 time,qint64)
{
    auto* v = d->video.codec;
    QImage input = *image;
    if (input.width()+1==v->width || input.height()+1==v->height) {
        QImage even(v->width,v->height,QImage::Format_RGB32);
        QPainter p(&even);
        p.drawImage(0,0,input);
        if (input.width() < v->width) p.drawImage(input.width(),0,input,input.width()-1,0,1,input.height());
        p.end();
        if (input.height() < v->height) memcpy(even.scanLine(input.height()),even.constScanLine(input.height()-1),even.bytesPerLine());
        input = std::move(even);
    }
    check(av_frame_make_writable(d->pixels.p),"video frame");
    const uint8_t* src[]{input.constBits()};
    const int stride[]{int(input.bytesPerLine())};
    check(sws_scale(d->scale,src,stride,0,input.height(),d->pixels->data,d->pixels->linesize),"convert video");
    const auto pts = av_rescale_q(time,ticks,v->time_base);
    if (actualHardware) {
        Frame hw;
        check(av_hwframe_get_buffer(v->hw_frames_ctx,hw.p,0),"VAAPI surface");
        check(av_hwframe_transfer_data(hw.p,d->pixels.p,0),"VAAPI upload");
        hw->pts = pts;
        d->encode(d->video,hw.p);
    } else {
        d->pixels->pts = pts;
        d->encode(d->video,d->pixels.p);
    }
}
void Encoder::audio(const std::vector<qint16>& pcm,qint64)
{
    for (size_t i=0; i<pcm.size(); i+=2) {
        if (!d->filled) check(av_frame_make_writable(d->samples.p),"AAC buffer");
        for (int ch=0; ch<2; ++ch)
            reinterpret_cast<float*>(d->samples->data[ch])[d->filled] = pcm[i+ch]/32768.f;
        if (++d->filled == d->sound.codec->frame_size) d->flushSamples();
    }
}
int Encoder::finish() noexcept
{
    if (d->finished) return -EIO;
    d->finished=true;
    try {
        d->encode(d->video,nullptr);
        if (d->sound.codec) {
            if (d->filled) d->flushSamples();
            d->encode(d->sound,nullptr);
        }
        check(av_write_trailer(d->mux),"MP4 trailer");
        avio_flush(d->io);
        check(d->io->error,"MP4 flush");
        if (d->syncing.valid()) check(d->syncing.get(),"MP4 sync");
        return fdatasync(d->file.handle()) < 0 ? -errno : 0;
    } catch (const Failure& error) { return error.hr; }
    catch (...) { return -EIO; }
}

struct Decoder::Impl {
    AVFormatContext* container = nullptr;
    AVCodecContext* codec = nullptr;
    AVStream* stream = nullptr;
    SwsContext* scale = nullptr;
    bool eof = false;
    Frame frame;
    Packet packet;
    ~Impl()
    {
        sws_freeContext(scale);
        avcodec_free_context(&codec);
        avformat_close_input(&container);
    }
};
Decoder::Decoder(const QString& path) : d(std::make_unique<Impl>())
{
    if (!QFileInfo(path).isFile()) throw Failure{u"local video"_s,-ENOENT};
    check(avformat_open_input(&d->container,QFile::encodeName(QFileInfo(path).absoluteFilePath()).constData(),
        av_find_input_format("mov"),nullptr),"open MP4");
    check(avformat_find_stream_info(d->container,nullptr),"read MP4");
    const AVCodec* type = nullptr;
    const int index = av_find_best_stream(d->container,AVMEDIA_TYPE_VIDEO,-1,-1,&type,0);
    check(index,"find video");
    d->stream = d->container->streams[index];
    d->codec = checked(avcodec_alloc_context3(type));
    check(avcodec_parameters_to_context(d->codec,d->stream->codecpar),"video parameters");
    d->codec->thread_count = 2;
    check(avcodec_open2(d->codec,type,nullptr),"open decoder");
    if (size().isEmpty() || size().width()>7680 || size().height()>4320) throw Failure{u"video dimensions"_s,-EINVAL};
}
Decoder::~Decoder() = default;
QSize Decoder::size() const { return {d->codec->width,d->codec->height}; }
qint64 Decoder::duration() const { return std::max<qint64>(0,d->container->duration)*10; }
bool Decoder::next(qint64& timestamp,qint64& span)
{
    for (;;) {
        int r = avcodec_receive_frame(d->codec,d->frame.p);
        if (r == AVERROR_EOF) return false;
        if (r != AVERROR(EAGAIN)) {
            check(r,"decode video");
            timestamp = av_rescale_q(d->frame->best_effort_timestamp,d->stream->time_base,ticks);
            if (d->frame->duration>0) span = av_rescale_q(d->frame->duration,d->stream->time_base,ticks);
            return true;
        }
        if (d->eof) return false;
        r = av_read_frame(d->container,d->packet.p);
        if (r==AVERROR_EOF) {
            d->eof = true;
            check(avcodec_send_packet(d->codec,nullptr),"drain video");
        } else {
            check(r,"read packet");
            if (d->packet.p->stream_index==d->stream->index)
                check(avcodec_send_packet(d->codec,d->packet.p),"video packet");
            av_packet_unref(d->packet.p);
        }
    }
}
QImage Decoder::image()
{
    QImage image(size(),QImage::Format_RGB32);
    if (image.isNull() || image.size()!=QSize(d->frame->width,d->frame->height)) throw Failure{u"decode size"_s,-EINVAL};
    d->scale = sws_getCachedContext(d->scale,image.width(),image.height(),AVPixelFormat(d->frame->format),
        image.width(),image.height(),AV_PIX_FMT_BGRA,SWS_BILINEAR,nullptr,nullptr,nullptr);
    uint8_t* dst[]{image.bits()};
    const int stride[]{int(image.bytesPerLine())};
    if (d->frame->colorspace==AVCOL_SPC_BT709) {
        const auto* matrix=sws_getCoefficients(SWS_CS_ITU709);
        check(sws_setColorspaceDetails(checked(d->scale),matrix,0,matrix,1,0,65536,65536),"decode BT709");
    }
    check(sws_scale(checked(d->scale),d->frame->data,d->frame->linesize,0,image.height(),dst,stride),"decode pixels");
    return image;
}

struct GifWriter::Impl {
    GifFileType* file = nullptr;
    ~Impl() { if (file) EGifCloseFile(file,nullptr); }
};
GifWriter::GifWriter(const QString& path,QSize size) : d(std::make_unique<Impl>())
{
    int error = 0;
    auto* f = d->file = checked(EGifOpenFileName(QFile::encodeName(path).constData(),false,&error));
    EGifSetGifVersion(f,true);
    const char loop[]{1,0,0};
    if (!EGifPutScreenDesc(f,size.width(),size.height(),8,0,nullptr)
        || !EGifPutExtensionLeader(f,APPLICATION_EXT_FUNC_CODE)
        || !EGifPutExtensionBlock(f,11,"NETSCAPE2.0")
        || !EGifPutExtensionBlock(f,3,loop) || !EGifPutExtensionTrailer(f))
        throw Failure{u"GIF header"_s,-EIO};
}
GifWriter::~GifWriter() = default;
int GifWriter::write(const QImage& image,QRect area,int delay)
{
    if (area.isEmpty()) area = QRect(0,0,1,1);
    auto part = image.copy(area).convertToFormat(QImage::Format_Indexed8,Qt::ThresholdDither);
    if (part.isNull()) return -ENOMEM;
    auto* palette = checked(GifMakeMapObject(256,nullptr));
    auto release = qScopeGuard([&] { GifFreeMapObject(palette); });
    for (int i=0; i<part.colorCount(); ++i) {
        const auto c=part.color(i);
        palette->Colors[i]={uchar(qRed(c)),uchar(qGreen(c)),uchar(qBlue(c))};
    }
    const uchar meta[]{4,uchar(delay),uchar(delay>>8),0};
    if (!EGifPutExtension(d->file,GRAPHICS_EXT_FUNC_CODE,4,meta)
        || !EGifPutImageDesc(d->file,area.x(),area.y(),area.width(),area.height(),false,palette))
        return -EIO;
    for (int y=0;y<part.height();++y)
        if (!EGifPutLine(d->file,part.scanLine(y),part.width())) return -EIO;
    return 0;
}
int GifWriter::finish() { return EGifCloseFile(std::exchange(d->file,nullptr),nullptr) ? 0 : -EIO; }

QImage* FrameOverlay::draw(QImage* original,std::span<const Click> clicks,qint64 time,
    std::span<const KeycapDraw> rows,const TrailDraw& trail,const CursorDraw&)
{
    if (clicks.empty() && rows.empty() && trail.line.empty()) return original;
    composed = *original;
    QPainter p(&composed);
    p.setRenderHint(QPainter::Antialiasing);
    for (size_t i=1; i<trail.line.size() && !trail.colors.empty(); ++i) {
        const auto& node = trail.line[i];
        QColor color=QColor::fromRgb(trail.colors[i%trail.colors.size()]);
        color.setAlphaF(std::clamp(node.life,0.f,1.f));
        p.setPen(QPen(color,trail.width*node.life,Qt::SolidLine,Qt::RoundCap));
        p.drawLine(trail.line[i-1].at,node.at);
    }
    for (const auto& click: clicks) {
        const auto f=std::clamp(double(time-click.time)/ClickPulses::duration,0.,1.);
        QColor color=click.secondary ? QColor(60,150,255) : QColor(255,160,32);
        color.setAlphaF(0.85*(1-f));
        p.setPen(QPen(color,3*scale));
        color.setAlphaF(0.28*(1-f));
        p.setBrush(color);
        const double radius = (14+18*f)*scale;
        p.drawEllipse(QPointF(click.point),radius,radius);
    }
    for (const auto& row: rows) {
        p.setOpacity(row.opacity);
        p.drawImage(row.to,keys,row.from);
    }
    return &composed;
}
}
