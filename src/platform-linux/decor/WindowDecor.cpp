#include "Corners.h"
#include "SystemTheme.h"
#include "platform/WindowEffects.h"
#include <QCoreApplication>
#include <QtWaylandClient/private/qwaylandwindow_p.h>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGGeometryNode>
#include <QSGMaterial>
#include <QSGRectangleNode>
#include <QSGRenderNode>
#include <QSGRendererInterface>
#include <QSGVertexColorMaterial>
#include <QScreen>
#include <QStyleHints>
#include <cmath>
#include <cstring>

namespace ws::decor {
namespace {
bool s_round = true;
bool s_native = false;

// ---- 显卡渲染：用自定义混合把四角的像素擦成透明，不整窗离屏。----
class CornerShader final : public QSGMaterialShader {
public:
    CornerShader()
    {
        setShaderFileName(VertexStage, QStringLiteral(":/qt-project.org/scenegraph/shaders_ng/vertexcolor.vert.qsb"));
        setShaderFileName(FragmentStage, QStringLiteral(":/qt-project.org/scenegraph/shaders_ng/vertexcolor.frag.qsb"));
        setFlag(UpdatesGraphicsPipelineState);
    }
    bool updateUniformData(RenderState& state, QSGMaterial*, QSGMaterial*) override
    {
        char* data = state.uniformData()->data();
        if (state.isMatrixDirty()) {
            const auto matrix = state.combinedMatrix();
            std::memcpy(data, matrix.constData(), 64);
        }
        if (state.isOpacityDirty()) {
            const float opacity = state.opacity();
            std::memcpy(data + 64, &opacity, 4);
        }
        return state.isMatrixDirty() || state.isOpacityDirty();
    }
    bool updateGraphicsPipelineState(RenderState&, GraphicsPipelineState* ps, QSGMaterial*, QSGMaterial*) override
    {
        ps->blendEnable = true;
        ps->srcColor = GraphicsPipelineState::Zero;
        ps->dstColor = GraphicsPipelineState::OneMinusSrcAlpha;
        return true;
    }
};
class EraseMaterial final : public QSGMaterial {
public:
    EraseMaterial() { setFlag(Blending); }
    QSGMaterialType* type() const override
    {
        static QSGMaterialType type;
        return &type;
    }
    QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override { return new CornerShader; }
};

QSGGeometryNode* triangles(const QList<QSGGeometry::ColoredPoint2D>& points, QSGMaterial* material)
{
    auto* node = new QSGGeometryNode;
    auto* geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), points.size());
    geometry->setDrawingMode(QSGGeometry::DrawTriangles);
    std::copy(points.cbegin(), points.cend(), geometry->vertexDataAsColoredPoint2D());
    node->setGeometry(geometry);
    node->setMaterial(material);
    node->setFlags(QSGNode::OwnsGeometry | QSGNode::OwnsMaterial | QSGNode::OwnedByParent);
    return node;
}
QSGGeometry::ColoredPoint2D vertex(QPointF p, const QColor& c, double coverage)
{
    const double a = c.alphaF() * coverage;
    QSGGeometry::ColoredPoint2D v;
    v.set(float(p.x()), float(p.y()), uchar(qRound(c.red() * a)), uchar(qRound(c.green() * a)),
          uchar(qRound(c.blue() * a)), uchar(qRound(255 * a)));
    return v;
}
using Points = QList<QSGGeometry::ColoredPoint2D>;
void quad(Points& out, const QSGGeometry::ColoredPoint2D& a, const QSGGeometry::ColoredPoint2D& b,
          const QSGGeometry::ColoredPoint2D& c, const QSGGeometry::ColoredPoint2D& d)
{
    out << a << b << c << b << d << c;
}
constexpr int kSteps = 12;
Points erasing(const Arc& arc, double px)
{
    Points out;
    const QColor black(0, 0, 0);
    const QPointF outward = arc.corner - arc.centre;
    const QPointF far = arc.corner + QPointF(outward.x() > 0 ? px : -px, outward.y() > 0 ? px : -px);
    for (int i = 0; i < kSteps; ++i) {
        const auto in0 = vertex(arc.at(arc.radius - px / 2, i, kSteps), black, 0);
        const auto in1 = vertex(arc.at(arc.radius - px / 2, i + 1, kSteps), black, 0);
        const auto out0 = vertex(arc.at(arc.radius + px / 2, i, kSteps), black, 1);
        const auto out1 = vertex(arc.at(arc.radius + px / 2, i + 1, kSteps), black, 1);
        quad(out, in0, in1, out0, out1);
        out << out0 << out1 << vertex(far, black, 1);
    }
    return out;
}
Points outline(const Arc& arc, double px, const QColor& color)
{
    Points out;
    for (int i = 0; i < kSteps; ++i) {
        // 实心一像素，两侧各半像素过渡。
        const double radii[] {arc.radius - 1.5 * px, arc.radius - px, arc.radius - px / 4, arc.radius + px / 4};
        const double cover[] {0, 1, 1, 0};
        for (int band = 0; band < 3; ++band)
            quad(out, vertex(arc.at(radii[band], i, kSteps), color, cover[band]),
                 vertex(arc.at(radii[band], i + 1, kSteps), color, cover[band]),
                 vertex(arc.at(radii[band + 1], i, kSteps), color, cover[band + 1]),
                 vertex(arc.at(radii[band + 1], i + 1, kSteps), color, cover[band + 1]));
    }
    return out;
}

// ---- 软件渲染的退路 ----
class CornerNode final : public QSGRenderNode {
public:
    QQuickWindow* window = nullptr;
    Arc arc;
    double px = 1;
    QColor edge;
    void render(const RenderState* state) override
    {
        auto* p = static_cast<QPainter*>(window->rendererInterface()->getResource(window, QSGRendererInterface::PainterResource));
        if (!p) return;
        if (state->clipRegion()) p->setClipRegion(*state->clipRegion(), Qt::ReplaceClip);
        p->setTransform(matrix()->toTransform());
        p->setOpacity(1);
        paintCorner(*p, arc);
        if (edge.alpha()) paintOutline(*p, arc, px, edge);
    }
    RenderingFlags flags() const override { return BoundedRectRendering; }
    QRectF rect() const override { return QRectF(arc.corner, arc.centre).normalized(); }
};

class FrameItem final : public QQuickItem {
public:
    FrameItem()
    {
        setFlag(ItemHasContents);
        setZ(2e6); // 在 Popup 之上
    }
    void set(double radius, const QColor& edge)
    {
        m_radius = radius;
        m_edge = edge;
        update();
    }

protected:
    void geometryChange(const QRectF& now, const QRectF& before) override
    {
        QQuickItem::geometryChange(now, before);
        update();
    }
    void itemChange(ItemChange change, const ItemChangeData& data) override
    {
        QQuickItem::itemChange(change, data);
        if (change == ItemDevicePixelRatioHasChanged) update();
    }
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData*) override
    {
        delete old;
        const double px = 1 / window()->effectiveDevicePixelRatio();
        const double radius = std::min({m_radius, width() / 2, height() / 2});
        if (radius <= 0 && !m_edge.alpha()) return nullptr;
        auto* root = new QSGNode;
        const bool software = window()->rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
        for (int i = 0; radius > 0 && i < 4; ++i) {
            const Arc arc = arcOf(i, size(), radius);
            if (software) {
                auto* node = new CornerNode;
                node->window = window();
                node->arc = arc;
                node->px = px;
                node->edge = m_edge;
                node->setFlag(QSGNode::OwnedByParent);
                root->appendChildNode(node);
                continue;
            }
            root->appendChildNode(triangles(erasing(arc, px), new EraseMaterial));
            if (m_edge.alpha()) {
                auto* material = new QSGVertexColorMaterial;
                material->setFlag(QSGMaterial::Blending);
                root->appendChildNode(triangles(outline(arc, px, m_edge), material));
            }
        }
        if (m_edge.alpha()) {
            const double w = width(), h = height(), r = std::max(radius, 0.);
            for (const QRectF& line : {QRectF(r, 0, w - 2 * r, px), QRectF(r, h - px, w - 2 * r, px),
                                       QRectF(0, r ? r : px, px, h - 2 * (r ? r : px)), QRectF(w - px, r ? r : px, px, h - 2 * (r ? r : px))}) {
                auto* node = window()->createRectangleNode();
                node->setRect(line);
                node->setColor(m_edge);
                node->setFlag(QSGNode::OwnedByParent);
                root->appendChildNode(node);
            }
        }
        return root;
    }

private:
    double m_radius = 0;
    QColor m_edge;
};

QQuickItem* findType(QQuickItem* item, const char* prefix, int depth = 0)
{
    if (std::strncmp(item->metaObject()->className(), prefix, std::strlen(prefix)) == 0) return item;
    if (depth < 5)
        for (auto* child : item->childItems())
            if (auto* found = findType(child, prefix, depth + 1)) return found;
    return nullptr;
}

// 半屏、四分之一屏贴靠（xdg_toplevel 的 tiled 状态），按原版变直角。
bool tiled(const QWindow* window)
{
    auto* native = dynamic_cast<QtWaylandClient::QWaylandWindow*>(window->handle());
    return native && native->toplevelWindowTilingStates();
}

class Decoration final : public QObject {
    Q_OBJECT
public:
    static Decoration* of(QQuickWindow* window)
    {
        if (auto* known = window->findChild<Decoration*>(Qt::FindDirectChildrenOnly)) return known;
        auto* edge = findType(window->contentItem(), "WindowEdge_QMLTYPE");
        // 只认铺满窗口的那一个。
        // 显示那一刻内容项可能还没有尺寸，直接子项不量。
        if (edge && edge->parentItem() != window->contentItem() && (!edge->parentItem()
                || edge->parentItem()->width() + 1 < window->width()
                || edge->parentItem()->height() + 1 < window->height())) edge = nullptr;
        // 没有 WindowEdge 的提示小窗靠 styleFramelessWindow 标记。
        if (!edge && !window->property("framedWindow").toBool()) return nullptr;
        return new Decoration(window, edge);
    }
    static void all()
    {
        for (auto* window : QGuiApplication::allWindows())
            if (auto* known = window->findChild<Decoration*>(Qt::FindDirectChildrenOnly)) known->apply();
    }
    // 显示之前决定边框归谁：原生窗口只管带 TitleBar 的。
    void chooseFrame()
    {
        const bool native = s_native && m_bar;
        if (native == m_native) return;
        m_native = native;
        qInfo("Window frame: %s uses the %s frame", m_window->metaObject()->className(), native ? "system" : "own");
        m_window->setFlag(Qt::FramelessWindowHint, !native);
        trimTitleBar();
    }
    // 系统标题栏的关闭按钮也要走窗口自己的收尾（编辑器先清空内容）。
    bool closeByBar()
    {
        return m_native && m_bar && m_bar->property("closeIntercepted").toBool()
            && QMetaObject::invokeMethod(m_bar, "closeRequested");
    }
    void apply()
    {
        chooseFrameIfHidden();
        const bool filled = m_window->visibility() == QWindow::Maximized || m_window->visibility() == QWindow::FullScreen
            || (m_window->screen() && m_window->width() >= m_window->screen()->availableGeometry().width()
                && m_window->height() >= m_window->screen()->availableGeometry().height());
        Shadow level = Shadow::Standard;
        if (const QVariant panel = m_window->property("panel"); panel.isValid() && !panel.toBool()) // 搜索框阴影
            level = static_cast<Shadow>(SystemTheme::searchShadow());
        const bool framed = !m_native && !filled && (level == Shadow::Standard || (level == Shadow::Light && s_round));
        if (framed && level == Shadow::Standard && m_window->height() < 56) level = Shadow::Light; // 提示条
        const int radius = framed && s_round && !tiled(m_window) ? kRadius : 0;
        const double content = m_edge ? m_edge->property("contentHeight").toDouble() : 0;
        m_item->setSize({double(m_window->width()), content > 0 ? content : m_window->height()});
        m_item->set(radius, framed ? edgeColor() : QColor(0, 0, 0, 0));
        if (m_window->isExposed()) setShadow(m_window, framed ? level : Shadow::None, radius);
    }

private slots:
    void refresh() { apply(); }

private:
    Decoration(QQuickWindow* window, QQuickItem* edge) : QObject(window), m_window(window), m_edge(edge)
    {
        m_bar = findType(window->contentItem(), "TitleBar_QMLTYPE");
        m_item = new FrameItem;
        m_item->setParent(this);
        m_item->setParentItem(window->contentItem());
        connect(window, &QWindow::widthChanged, this, &Decoration::refresh);
        connect(window, &QWindow::heightChanged, this, &Decoration::refresh);
        connect(window, &QWindow::visibilityChanged, this, &Decoration::refresh);
        connect(window, &QWindow::screenChanged, this, &Decoration::refresh);
        connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &Decoration::refresh);
        if (edge && edge->metaObject()->indexOfSignal("contentHeightChanged()") >= 0)
            connect(edge, SIGNAL(contentHeightChanged()), this, SLOT(refresh()));
        if (window->metaObject()->indexOfSignal("panelChanged()") >= 0)
            connect(window, SIGNAL(panelChanged()), this, SLOT(refresh()), Qt::QueuedConnection);
        SystemTheme::onAppearanceChanged(this, [this] { apply(); });
    }
    void chooseFrameIfHidden()
    {
        if (!m_window->isVisible()) chooseFrame();
    }
    // 系统标题栏已有图标、标题和三个按钮，自绘栏里只留其余入口；一个都没有就整条收起。
    void trimTitleBar()
    {
        if (!m_bar) return;
        for (auto* child : m_bar->childItems()) {
            const char* type = child->metaObject()->className();
            if (std::strcmp(type, "QQuickText") == 0 || std::strcmp(type, "QQuickImage") == 0 || std::strncmp(type, "Glyph", 5) == 0)
                child->setOpacity(m_native ? 0 : 1);
        }
        auto* close = m_bar->findChild<QQuickItem*>(QStringLiteral("titleBarClose"));
        if (auto* buttons = close ? close->parentItem() : nullptr) {
            buttons->setVisible(!m_native);
            if (m_native) buttons->setWidth(0);
            else buttons->resetWidth();
        }
        bool used = m_bar->property("iconKey").value<QQuickItem*>();
        for (const char* row : {"tools", "leadingTools"}) {
            const auto items = QQmlListReference(m_bar, row);
            used = used || items.count() > 0;
        }
        m_bar->setHeight(m_native && !used ? 0 : 48);
        m_bar->setClip(m_native && !used);
    }

    QQuickWindow* m_window;
    QPointer<QQuickItem> m_edge, m_bar;
    FrameItem* m_item;
    bool m_native = false;
};

class Watcher final : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override
    {
        const auto type = event->type();
        if (type == QEvent::Close && event->spontaneous())
            if (auto* window = qobject_cast<QQuickWindow*>(object))
                if (auto* decoration = window->findChild<Decoration*>(Qt::FindDirectChildrenOnly); decoration && decoration->closeByBar()) {
                    event->ignore();
                    return true;
                }
        if (type != QEvent::Show && type != QEvent::Expose && type != QEvent::Hide) return false;
        auto* window = qobject_cast<QQuickWindow*>(object);
        if (!window || !active()) return false;
        if (auto* decoration = type == QEvent::Hide ? window->findChild<Decoration*>(Qt::FindDirectChildrenOnly)
                                                    : Decoration::of(window)) {
            if (type == QEvent::Show) {
                decoration->chooseFrame();
                decoration->apply();
            } else if (type == QEvent::Hide) {
                setShadow(window, Shadow::None, 0);
            } else if (window->isExposed()) {
                decoration->apply();
            }
        }
        return false;
    }
};

void install()
{
    registerScreenRatio();
    QQuickWindow::setDefaultAlphaBuffer(true); // 四角要真的透明
    qApp->installEventFilter(new Watcher(qApp));
}
Q_COREAPP_STARTUP_FUNCTION(install)
}

void setNativeWindows(bool on)
{
    if (s_native == on) return;
    s_native = on;
    Decoration::all(); // 开着的窗口下次打开时换边框
}
bool nativeWindows() { return s_native; }

}

namespace ws::win {
bool nativeWindowCorners() { return decor::active(); }
bool roundedCorners() { return decor::s_round; }
bool setRoundedCorners(bool on)
{
    if (decor::s_round == on) return false;
    decor::s_round = on;
    decor::Decoration::all();
    return true;
}
bool nativeBorder(WindowShadow shadow)
{
    return nativeWindowCorners() && (shadow == WindowShadow::Standard || (shadow == WindowShadow::Light && decor::s_round));
}
void styleFramelessWindow(QWindow* window, bool)
{
    window->setProperty("framedWindow", true);
    window->setFlag(Qt::FramelessWindowHint);
}
}

#include "WindowDecor.moc"
