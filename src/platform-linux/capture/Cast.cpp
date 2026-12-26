#include "Cast.h"
#include "desktop/Select.h"
#include "desktop/ScreenCast.h"

namespace ws::capture::recording {
struct Cast::Impl {
    desktop::Stream stream;
    QRectF crop;
    std::atomic_bool lost=false;
    std::unique_ptr<QObject> session; // 先停监视线程
};
Cast::Cast() : d(std::make_unique<Impl>()) {}
Cast::~Cast() = default;
quint32 Cast::node() const { return d->stream.node; }
int Cast::remote() const { return d->stream.remote; }
QRectF Cast::crop() const { return d->crop; }
bool Cast::interrupted() const { return d->lost; }
bool Cast::open(const Options& options,Control& control,QString& error)
{
    const QRect region=options.logicalRegion.isEmpty() ? options.region : options.logicalRegion;
    d->stream.scale=options.pointerScale;
    d->stream.lost=[this,&control] {
        if (control.stop) return;
        d->lost=true;
        control.stop=true;
    };
    desktop::Support result;
    d->session=desktop::get<desktop::ScreenCast>().open(region,options.windowId.toUtf8(),
        options.cursor ? (options.cursorTrail ? 2 : 1) : 0, d->stream, result);
    error=d->session ? QString() : result.reason;
    if (d->session && options.windowId.isEmpty() && d->stream.covers!=region && !d->stream.covers.isEmpty()) {
        const QRect covers=d->stream.covers;
        d->crop={double(region.x()-covers.x())/covers.width(), double(region.y()-covers.y())/covers.height(),
                 double(region.width())/covers.width(), double(region.height())/covers.height()};
    }
    return bool(d->session);
}
}
