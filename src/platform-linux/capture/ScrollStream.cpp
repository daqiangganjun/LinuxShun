#include "ScrollStream.h"
#include "Cast.h"
#include "Media.h"

#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <numeric>

using namespace Qt::StringLiterals;
namespace ws::capture {
namespace {
// 拼接暂时跟不上时排队的帧，按内存设上限。
constexpr qsizetype kQueueBytes = 160 << 20;
constexpr auto kFirstFrame = std::chrono::milliseconds(1500);

struct Continuous : Grabber::Stream {
    std::unique_ptr<Grabber::Stream> single;
    QRect crop; // 流画面内的像素区域
    QSize streamSize;
    std::mutex mutex;
    std::condition_variable arrived;
    std::deque<QImage> queue;
    QImage newest;
    bool mismatch = false;
    recording::Control control;
    std::unique_ptr<recording::Cast> cast;
    std::unique_ptr<recording::Source> source; // 先于 cast 和队列销毁

    ~Continuous() override { close(); }
    bool hdr() const override { return false; }

    void close()
    {
        source.reset();
        cast.reset();
        const std::lock_guard lock(mutex);
        queue.clear();
        newest = {};
    }

    // PipeWire 线程。
    void push(const QImage& frame)
    {
        const std::lock_guard lock(mutex);
        if (frame.size() != streamSize) {
            mismatch = true;
            arrived.notify_all();
            return;
        }
        const size_t bytes = size_t(crop.width()) * 4;
        bool same = !newest.isNull();
        for (int y = 0; same && y < crop.height(); ++y) {
            const auto* from = reinterpret_cast<const QRgb*>(frame.constScanLine(crop.y() + y)) + crop.x();
            const auto* last = reinterpret_cast<const QRgb*>(newest.constScanLine(y));
            for (int x = 0; same && x < crop.width(); ++x)
                same = (from[x] | 0xff000000u) == last[x];
        }
        if (same)
            return;
        QImage image(crop.size(), QImage::Format_RGB32);
        if (image.isNull())
            return;
        for (int y = 0; y < crop.height(); ++y) {
            auto* to = reinterpret_cast<QRgb*>(image.scanLine(y));
            std::memcpy(to, frame.constScanLine(crop.y() + y) + crop.x() * 4, bytes);
            for (int x = 0; x < crop.width(); ++x)
                to[x] |= 0xff000000u;
        }
        newest = image;
        queue.push_back(std::move(image));
        // 超限时隔帧抽掉，首尾保留，相邻两帧仍尽量有重叠。
        const qsizetype limit = std::max<qsizetype>(3, kQueueBytes / newest.sizeInBytes());
        if (qsizetype(queue.size()) > limit) {
            for (size_t i = 1; i + 1 < queue.size(); ++i)
                queue.erase(queue.begin() + i);
        }
        arrived.notify_all();
    }

    bool open(const Output& output, const QRect& region, QString& error)
    {
        // 流的像素格点要与屏幕重合：逻辑起点和尺寸取 k 的整数倍，使乘缩放后为整数。
        const int k = 120 / std::gcd(std::max(1, qRound(output.scale * 120)), 120);
        const auto down = [&](int pixel) { return int(std::floor(pixel / output.scale / k + 1e-6)) * k; };
        const auto up = [&](int pixel) { return int(std::ceil(pixel / output.scale / k - 1e-6)) * k; };
        const QPoint first(down(region.x()), down(region.y()));
        const QSize size(up(region.x() + region.width()) - first.x(), up(region.y() + region.height()) - first.y());
        crop = QRect(region.topLeft() - first * output.scale, region.size());
        streamSize = size * output.scale;
        recording::Options options;
        options.logicalRegion = QRect(output.logical.topLeft() + first, size);
        options.region = region.translated(output.pixels.topLeft());
        options.pointerScale = output.scale;
        options.cursor = false;
        options.fps = 60; // 只是上限，没有变化就不出帧
        cast = std::make_unique<recording::Cast>();
        if (!cast->open(options, control, error))
            return false;
        options.node = cast->node();
        try {
            source = std::make_unique<recording::Source>(options, [this](const QImage& frame) { push(frame); },
                cast->remote(), cast->crop());
        } catch (const recording::Failure& failure) {
            error = failure.stage;
            return false;
        }
        std::unique_lock lock(mutex);
        arrived.wait_for(lock, kFirstFrame, [this] { return !queue.empty() || mismatch; });
        if (queue.empty())
            error = mismatch ? u"unexpected stream size"_s : u"no first frame"_s;
        return !queue.empty();
    }

    Frame next(quint64 after, int timeoutMs) override
    {
        if (source) {
            std::unique_lock lock(mutex);
            const auto broken = [this] { return mismatch || source->lost() || cast->interrupted(); };
            const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(0, timeoutMs));
            // 断流不会唤醒条件变量，分段等。
            while (queue.empty() && !broken() && std::chrono::steady_clock::now() < until)
                arrived.wait_until(lock, std::min(until, std::chrono::steady_clock::now() + std::chrono::milliseconds(40)));
            if (!queue.empty()) {
                Frame frame{std::move(queue.front()), after + 1};
                queue.pop_front();
                return frame;
            }
            if (!broken())
                return {{}, after};
            lock.unlock();
            qWarning("Long screenshot: stream lost, using single frames");
            close();
        }
        return single->next(after, timeoutMs);
    }
};
}

std::unique_ptr<Grabber::Stream> continuousStream(const Output& output, const QRect& crop,
                                                  std::unique_ptr<Grabber::Stream> single)
{
    auto stream = std::make_unique<Continuous>();
    stream->single = std::move(single);
    QString error;
    if (stream->open(output, crop, error)) {
        qInfo("Long screenshot: continuous PipeWire frames");
    } else {
        qWarning().noquote() << "Long screenshot: no stream, using single frames:" << error;
        stream->close();
    }
    return stream;
}
}
