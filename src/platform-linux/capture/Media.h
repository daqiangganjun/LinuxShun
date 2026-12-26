#pragma once
#include "Recording.h"
#include "RecordingPointer.h"
#include <QFile>
#include <chrono>
#include <functional>
#include <thread>

namespace ws::capture::recording {
struct Failure {
    QString stage;
    int hr;
};
void check(int result, const char* stage);
void recoverFragments(QFile&);
inline qint64 nowTicks() { return monotonicTime(); }
class Pacer {
public:
    void wait(qint64 ticks) const { std::this_thread::sleep_for(std::chrono::nanoseconds(100 * ticks)); }
    const char* name() const { return "monotonic clock"; }
};

class Encoder {
    struct Impl;
    std::unique_ptr<Impl> d;
public:
    QString encoder, rate;
    bool actualHardware;
    Encoder(const Options&, QFile&, bool hardware, int scale);
    ~Encoder();
    Encoder& writer() { return *this; }
    void write(QImage*, qint64, qint64);
    void audio(const std::vector<qint16>&, qint64);
    int finish() noexcept;
};

class Decoder {
    struct Impl;
    std::unique_ptr<Impl> d;
public:
    explicit Decoder(const QString&);
    ~Decoder();
    QSize size() const;
    qint64 duration() const;
    bool next(qint64& timestamp, qint64& span);
    QImage image();
};

class GifWriter {
    struct Impl;
    std::unique_ptr<Impl> d;
public:
    GifWriter(const QString&, QSize);
    ~GifWriter();
    int write(const QImage&, QRect, int delay);
    int finish();
};
class Audio {
    struct Impl;
    std::unique_ptr<Impl> d;
public:
    explicit Audio(bool monitor);
    ~Audio();
    void start();
    void collect(const Timeline&, qint64 wall, bool paused);
    void mix(std::span<int>, qint64);
    QString summary() const;
};
class Source {
    struct Impl;
    std::unique_ptr<Impl> d;
public:
    // 给了 sink 时每帧在 PipeWire 线程交给它（画面只在回调期间有效），不再用 next()。
    // remote 是门户给的 PipeWire 描述符（不接管）；crop 是画面中要保留的部分（0 到 1）。
    explicit Source(const Options&, std::function<void(const QImage&)> sink = {}, int remote = -1, QRectF crop = {});
    bool lost() const;
    ~Source();
    QImage* next();
};
QPoint cursorPosition();
class FrameOverlay {
    QImage keys, composed;
    double scale;
public:
    explicit FrameOverlay(double ratio) : scale(ratio) {}
    void setKeycaps(const QImage& image) { keys = image; }
    QImage* draw(QImage*, std::span<const Click>, qint64, std::span<const KeycapDraw>, const TrailDraw&, const CursorDraw&);
};
}
