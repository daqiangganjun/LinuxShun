#include "Shadows.h"
#include <KWindowShadow>
#include <QHash>
#include <QVariant>
#include <QWindow>
#include <algorithm>
#include <cmath>

namespace ws::decor {
namespace {
// 到圆角矩形的有符号距离。
double distance(double x, double y, const QRectF& box, double radius)
{
    const double dx = std::abs(x - box.center().x()) - box.width() / 2 + radius;
    const double dy = std::abs(y - box.center().y()) - box.height() / 2 + radius;
    return std::hypot(std::max(dx, 0.), std::max(dy, 0.)) + std::min(std::max(dx, dy), 0.) - radius;
}

struct Tiles {
    std::array<KWindowShadowTile::Ptr, 8> parts; // 左上起顺时针
    QMargins padding;
};

Tiles make(Shadow level, int radius, int keep)
{
    const bool light = level == Shadow::Light;
    const int reach = light ? 12 : 24, offset = light ? 2 : 5;
    const double sigma = light ? 4.5 : 8.5, strength = light ? .22 : .34;
    const int side = 2 * (reach + keep) + 1;
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    const QRectF window(reach, reach - offset, 2 * keep + 1, side - 2 * reach);
    const QRectF cast = window.translated(0, offset);
    for (int y = 0; y < side; ++y) {
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < side; ++x) {
            const double d = distance(x + .5, y + .5, cast, radius);
            const double outside = std::clamp(distance(x + .5, y + .5, window, radius) + .5, 0., 1.);
            line[x] = qRgba(0, 0, 0, qRound(255 * strength * .5 * std::erfc(d / (sigma * std::sqrt(2.))) * outside));
        }
    }
    Tiles tiles;
    tiles.padding = {reach, reach - offset, reach, reach + offset};
    const int left = reach + keep, top = reach - offset + keep, bottom = reach + offset + keep;
    const int height = top + 1 + bottom;
    // 画布上下留白不等，按上下内边距各取一段。
    const QImage canvas = image.copy(0, 0, side, height);
    const QRect cuts[] {{0, 0, left, top}, {left, 0, 1, top}, {left + 1, 0, left, top}, {left + 1, top, left, 1},
                        {left + 1, top + 1, left, bottom}, {left, top + 1, 1, bottom}, {0, top + 1, left, bottom}, {0, top, left, 1}};
    for (int i = 0; i < 8; ++i) {
        tiles.parts[i] = KWindowShadowTile::Ptr::create();
        tiles.parts[i]->setImage(canvas.copy(cuts[i]));
    }
    return tiles;
}

class KWinShadows final : public Shadows {
public:
    bool apply(QWindow* window, Shadow level, int radius) override
    {
        auto* shadow = window->findChild<KWindowShadow*>(Qt::FindDirectChildrenOnly);
        // 角块伸进窗口的部分不超过半个窗口，胶囊形提示才不会叠在一起。
        const int keep = std::min(radius + (level == Shadow::Light ? 8 : 16), std::max(window->height() / 2, radius + 1));
        const int key = level == Shadow::None ? -1 : (int(level) * 100 + radius) * 100 + keep;
        if (shadow && shadow->isCreated() && shadow->property("key").toInt() == key) return true;
        if (shadow) delete shadow;
        if (level == Shadow::None || !window->handle()) return false;
        auto& tiles = m_tiles[key];
        if (tiles.padding.isNull()) tiles = make(level, radius, keep);
        shadow = new KWindowShadow(window);
        shadow->setProperty("key", key);
        const auto& t = tiles.parts;
        shadow->setTopLeftTile(t[0]);
        shadow->setTopTile(t[1]);
        shadow->setTopRightTile(t[2]);
        shadow->setRightTile(t[3]);
        shadow->setBottomRightTile(t[4]);
        shadow->setBottomTile(t[5]);
        shadow->setBottomLeftTile(t[6]);
        shadow->setLeftTile(t[7]);
        shadow->setPadding(tiles.padding);
        shadow->setWindow(window);
        if (shadow->create()) return true;
        delete shadow;
        return false;
    }
private:
    QHash<int, Tiles> m_tiles;
};
}
std::unique_ptr<Shadows> kwinShadows() { return std::make_unique<KWinShadows>(); }
}
