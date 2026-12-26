#include "Desktop.h"
#include "ScrollStream.h"
#include "WindowDecor.h"
#include "Grabber.h"
#include <mutex>
#include "Unsupported.h"

#include <QDBusConnection>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QEventLoop>
#include <QGuiApplication>
#include <QDeadlineTimer>
#include <sys/mman.h>
#include <sys/stat.h>
#include <QThread>
#include <thread>
#include <QScopeGuard>
#include <QtGui/qguiapplication_platform.h>
#include <algorithm>
#include <fcntl.h>
#include <numeric>
#include <unistd.h>

using namespace Qt::StringLiterals;
namespace ws::capture {
QPoint Output::local(QPointF position) const
{
    return {qRound((position.x() - logical.x()) * pixels.width() / logical.width()),
            qRound((position.y() - logical.y()) * pixels.height() / logical.height())};
}

QRect Output::fromLogical(const QRect& rect) const
{
    const QRect part = rect.intersected(logical);
    if (part.isEmpty())
        return {};
    const QPoint first = local(part.topLeft());
    const QPoint end = local(part.topLeft() + QPoint(part.width(), part.height()));
    return {pixels.topLeft() + first, QSize(end.x() - first.x(), end.y() - first.y())};
}

// 保持同边对齐、负坐标和相邻屏的接缝。每块屏内使用原图像素，跨屏图不重采样。
void arrange(std::vector<Output>& outputs)
{
    std::vector<int> order(outputs.size());
    std::iota(order.begin(), order.end(), 0);
    for (bool x : {true, false}) {
        auto start = [x](QRect r) { return x ? r.x() : r.y(); };
        auto end = [x](QRect r) { return (x ? r.right() : r.bottom()) + 1; };
        std::ranges::sort(order, {}, [&](int i) { return start(outputs[i].logical); });
        auto side = [x](QRect r) { return x ? r.y() : r.x(); };
        auto last = [x](QRect r) { return x ? r.bottom() : r.right(); };
        int origin = 0;
        std::vector<bool> placed(outputs.size());
        for (int i : order) {
            if (placed[i])
                continue;
            // 另一轴相邻且起点对齐的输出形成同一排，位置由这一排的实际邻屏决定。
            std::vector<int> row{i};
            placed[i] = true;
            for (size_t k = 0; k < row.size(); ++k) {
                const auto r = outputs[row[k]].logical;
                for (int j : order) {
                    const auto s = outputs[j].logical;
                    if (!placed[j] && start(s) == start(r) && side(r) <= last(s) + 1 && side(s) <= last(r) + 1) {
                        row.push_back(j);
                        placed[j] = true;
                    }
                }
            }
            int pos = start(outputs[i].logical);
            for (int index : row) {
                const auto b = outputs[index].logical;
                for (const auto& before : outputs) {
                    const auto a = before.logical;
                    // 分数缩放的逻辑尺寸取整后，相邻两屏之间会差 1（2194 宽的屏右邻从 2195 起）。
                    const int gap = start(b) - end(a);
                    if (last(a) >= side(b) && last(b) >= side(a) && (gap == 0 || gap == 1))
                        pos = std::max(pos, end(before.pixels));
                }
            }
            for (int index : row) {
                if (x)
                    outputs[index].pixels.moveLeft(pos);
                else
                    outputs[index].pixels.moveTop(pos);
            }
            if (start(outputs[i].logical) == 0)
                origin = pos;
        }
        for (auto& out : outputs)
            out.pixels.translate(x ? -origin : 0, x ? 0 : -origin);
    }
}

std::vector<Output> currentOutputs()
{
    std::vector<Output> outputs;
    for (auto* screen : QGuiApplication::screens()) {
        const auto rect = screen->geometry();
        const auto scale = decor::screenScale(screen);
        outputs.push_back({screen, screen->name(), rect, QRect({}, rect.size() * scale), scale, {}});
    }
    arrange(outputs);
    return outputs;
}

const Output& nearest(const std::vector<Output>& outputs, QPoint pixel)
{
    return *std::ranges::min_element(outputs, {}, [=](const Output& o) {
        const QRect r = o.pixels;
        return (pixel - QPoint(qBound(r.left(), pixel.x(), r.right()), qBound(r.top(), pixel.y(), r.bottom()))).manhattanLength();
    });
}

struct Grabber::Worker {
    std::mutex mutex;
    std::vector<Output> outputs;
};

Grabber::Grabber() : m_worker(std::make_unique<Worker>()) { refresh(); }
Grabber::~Grabber() = default;
void Grabber::refresh()
{
    const std::lock_guard lock(m_worker->mutex);
    m_worker->outputs = currentOutputs();
}

std::unique_ptr<Grabber::Stream> Grabber::stream(const QRect& region)
{
    struct MonitorStream : Stream {
        Output output;
        QRect crop;
        bool hdr() const override { return false; }
        Frame next(quint64 after, int) override
        {
            std::vector<Output> frames{output};
            QString error;
            if (!transferFrames(frames, false, error, true) || frames.front().pixels.size() != output.pixels.size()) {
                qWarning() << "Long screenshot: frame failed" << error;
                return {};
            }
            auto image = frames.front().image.copy(crop).convertToFormat(QImage::Format_RGB32);
            image.setDevicePixelRatio(1);
            return {std::move(image), after + 1};
        }
    };
    const std::lock_guard lock(m_worker->mutex);
    auto stream = std::make_unique<MonitorStream>();
    stream->output = nearest(m_worker->outputs, region.center());
    stream->crop = region.translated(-stream->output.pixels.topLeft());
    const auto output = stream->output;
    const auto crop = stream->crop;
    return continuousStream(output, crop, std::move(stream));
}
}
