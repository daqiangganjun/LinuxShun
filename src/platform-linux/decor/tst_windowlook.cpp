// 真机反馈：控件与窗口不圆角、没有阴影、手势提示在分数缩放下发虚。在虚拟 KWin 里跑（windowlook-test.sh）。
#include "Cards.h"
#include "Drawing.h"
#include "Input.h"
#include "SystemTheme.h"
#include "WindowDecor.h"
#include "UiFont.h"
#include "platform/WindowEffects.h"
#include "../plugins/Desktop.h"
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QStyleHints>
#include <QDBusReply>
#include <QPaintEngine>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QTemporaryDir>
#include <QtTest>

using namespace Qt::StringLiterals;

// 手势运行时里与卡片无关的部分。
namespace desktop {
std::shared_ptr<const View> view()
{
    auto state = std::make_shared<View>();
    for (auto* screen : QGuiApplication::screens()) state->screens << screen->geometry();
    return state;
}
std::optional<UINT_PTR> hookTimer(UINT_PTR, UINT) { return {}; }
unsigned epoch() { return 0; }
}
namespace gestures { void discardMessage(UINT, LPARAM) {} }
bool RegisterHotKey(HWND, int, UINT, UINT) { return true; }
void UnregisterHotKey(HWND, int) {}

namespace {
// 记下画进窗口的每幅位图相对目标矩形的像素密度。
class Density final : public QPaintEngine, public QPaintDevice {
public:
    Density() : QPaintEngine(AllFeatures) {}
    double lowest = 0;
    bool begin(QPaintDevice*) override { return true; }
    bool end() override { return true; }
    void updateState(const QPaintEngineState&) override {}
    void drawImage(const QRectF& r, const QImage&, const QRectF& source, Qt::ImageConversionFlags) override
    {
        const double density = source.width() / r.width();
        lowest = lowest ? std::min(lowest, density) : density;
    }
    void drawPixmap(const QRectF& r, const QPixmap& p, const QRectF& source) override { drawImage(r, p.toImage(), source, {}); }
    Type type() const override { return User; }
    QPaintEngine* paintEngine() const override { return const_cast<Density*>(this); }
    int metric(PaintDeviceMetric m) const override
    {
        if (m == PdmWidth || m == PdmHeight) return 4000;
        if (m == PdmDevicePixelRatio) return 1;
        if (m == PdmDevicePixelRatioScaled) return int(devicePixelRatioFScale());
        if (m == PdmDpiX || m == PdmDpiY || m == PdmPhysicalDpiX || m == PdmPhysicalDpiY) return 96;
        if (m == PdmDepth) return 32;
        return QPaintDevice::metric(m);
    }
};
QQuickWindow* load(QQmlEngine& engine, const QString& folder, const QByteArray& body)
{
    QQmlComponent component(&engine);
    component.setData("import QtQuick\nimport QtQuick.Window\n" + body, QUrl::fromLocalFile(folder + u"/Main.qml"));
    auto* window = qobject_cast<QQuickWindow*>(component.create());
    if (!window) qCritical() << component.errorString();
    return window;
}
void write(const QString& path, const char* text)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(text);
}
}

class WindowLook : public QObject {
    Q_OBJECT
    QTemporaryDir m_folder;
    QQmlEngine m_engine;
private slots:
    void initTestCase()
    {
        QVERIFY(m_folder.isValid());
        write(m_folder.filePath(u"WindowEdge.qml"_s), "import QtQuick\nItem { anchors.fill: parent }\n");
        write(m_folder.filePath(u"TitleBar.qml"_s),
              "import QtQuick\nItem { width: 300; height: 48; property bool maximizable: true; property bool closeIntercepted: false\n"
              "property alias tools: row.data; property alias leadingTools: row.data; property Item iconKey: null\n"
              "Row { id: row } Row { objectName: 'buttons'; anchors.right: parent.right\n"
              "Item { width: 46; height: 4 } Item { width: 46; height: 4 } Item { objectName: 'titleBarClose'; width: 46; height: 4 } } }\n");
    }
    void emptyFontSettingIsTheBundledFont() // “此电脑未安装“””
    {
        const auto family = ws::uifont::initialize(false).value(u"family"_s).toString();
        QVERIFY(!family.isEmpty());
        QVERIFY(ws::uifont::available({}));
        QCOMPARE(ws::uifont::resolvedFamily({}), family);
    }
    void qmlReadsTheRealScale() // Screen.devicePixelRatio 在两块屏上都报 2
    {
        for (auto* screen : QGuiApplication::screens()) {
            std::unique_ptr<QQuickWindow> window(load(m_engine, m_folder.path(),
                "import LinuxShun.Screen\nWindow { width: 100; height: 90; property real ratio: probe.WinScreen.devicePixelRatio; Item { id: probe } }"));
            QVERIFY(window);
            window->setScreen(screen);
            window->setGeometry({screen->geometry().topLeft() + QPoint(20, 20), QSize(100, 90)});
            window->show();
            const double real = ws::decor::screenScale(screen);
            QVERIFY(real == 1.75 || real == 1.25);
            QTRY_COMPARE(window->property("ratio").toDouble(), real);
        }
    }
    void themeSettingWins() // 浅色、深色两档此前不起作用
    {
        auto* hints = QGuiApplication::styleHints();
        const auto lightness = [] { return QGuiApplication::palette().window().color().lightness(); };
        ws::decor::setColorScheme(Qt::ColorScheme::Dark);
        QCOMPARE(hints->colorScheme(), Qt::ColorScheme::Dark);
        QVERIFY(lightness() < 128);
        ws::decor::setColorScheme(Qt::ColorScheme::Light);
        QCOMPARE(hints->colorScheme(), Qt::ColorScheme::Light);
        QVERIFY(lightness() > 128);
        // 系统换了配色：固定的那一档不动，跟随系统则即时更新。
        const auto system = [](const char* name) {
            const QString target = qEnvironmentVariable("XDG_CONFIG_HOME") + u"/kdeglobals"_s;
            QFile::remove(target);
            QVERIFY(QFile::copy(u"/usr/share/color-schemes/"_s + QString::fromLatin1(name), target));
            auto signal = QDBusMessage::createSignal(u"/KGlobalSettings"_s, u"org.kde.KGlobalSettings"_s, u"notifyChange"_s);
            signal << 0 << 0;
            QDBusConnection::sessionBus().send(signal);
        };
        system("BreezeDark.colors");
        QTest::qWait(400);
        QCOMPARE(hints->colorScheme(), Qt::ColorScheme::Light);
        ws::decor::setColorScheme(Qt::ColorScheme::Unknown);
        if (qgetenv("QT_QPA_PLATFORMTHEME") == "kde") {
            QTRY_COMPARE(hints->colorScheme(), Qt::ColorScheme::Dark);
            system("BreezeLight.colors");
            QTRY_COMPARE(hints->colorScheme(), Qt::ColorScheme::Light);
        }
    }
    void cornersAreCutAndSwitchAtOnce()
    {
        QVERIFY(ws::win::roundedCorners()); // 默认圆角
        std::unique_ptr<QQuickWindow> window(load(m_engine, m_folder.path(),
            "Window { flags: Qt.FramelessWindowHint; visible: true; width: 300; height: 200; color: 'red'; WindowEdge {} }"));
        QVERIFY(window && QTest::qWaitForWindowExposed(window.get()));
        const auto corner = [&] { return window->grabWindow().pixelColor(0, 0).alpha(); };
        QTRY_COMPARE(corner(), 0);
        const auto frame = window->grabWindow();
        QCOMPARE(frame.pixelColor(frame.width() / 2, frame.height() / 2), QColor(Qt::red));
        QCOMPARE(frame.pixelColor(frame.width() - 1, frame.height() - 1).alpha(), 0);
        QTRY_VERIFY(std::ranges::any_of(window->children(), [](QObject* c) { return c->inherits("KWindowShadow"); }));
        QVERIFY(ws::win::setRoundedCorners(false));
        QTRY_COMPARE(corner(), 255);
        QVERIFY(ws::win::setRoundedCorners(true));
        QTRY_COMPARE(corner(), 0);
    }
    void tiledWindowsAreSquare()
    {
        std::unique_ptr<QQuickWindow> window(load(m_engine, m_folder.path(),
            "Window { flags: Qt.Window | Qt.FramelessWindowHint; visible: true; width: 300; height: 200; color: 'red'; WindowEdge {} }"));
        QVERIFY(window && QTest::qWaitForWindowExposed(window.get()));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window.get()));
        const auto corner = [&] { return window->grabWindow().pixelColor(0, 0).alpha(); };
        QTRY_COMPARE(corner(), 0);
        write(m_folder.filePath(u"tile.js"_s), "workspace.slotWindowQuickTileLeft();\n");
        QDBusInterface scripting(u"org.kde.KWin"_s, u"/Scripting"_s, u"org.kde.kwin.Scripting"_s);
        const QDBusReply<int> id = scripting.call(u"loadScript"_s, m_folder.filePath(u"tile.js"_s), u"look-tile-%1"_s.arg(QCoreApplication::applicationPid()));
        QVERIFY2(id.isValid(), qPrintable(id.error().message()));
        QDBusInterface(u"org.kde.KWin"_s, u"/Scripting/Script%1"_s.arg(id.value()), u"org.kde.kwin.Script"_s).call(u"run"_s);
        QTRY_VERIFY(window->height() > 400);
        QTRY_COMPARE(corner(), 255);
    }
    void nativeWindowsUseTheSystemFrame()
    {
        ws::decor::setNativeWindows(true);
        std::unique_ptr<QQuickWindow> window(load(m_engine, m_folder.path(),
            "Window { flags: Qt.Window | Qt.FramelessWindowHint; visible: true; width: 300; height: 200; TitleBar {} WindowEdge {} }"));
        std::unique_ptr<QQuickWindow> popup(load(m_engine, m_folder.path(),
            "Window { flags: Qt.Tool | Qt.FramelessWindowHint; visible: true; width: 100; height: 90; WindowEdge {} }"));
        QVERIFY(window && popup && QTest::qWaitForWindowExposed(window.get()));
        QVERIFY(!window->flags().testFlag(Qt::FramelessWindowHint));
        QVERIFY(popup->flags().testFlag(Qt::FramelessWindowHint)); // 菜单等仍自绘
        auto* buttons = window->findChild<QQuickItem*>(u"buttons"_s);
        QVERIFY(buttons && !buttons->isVisible());
        ws::decor::setNativeWindows(false);
        window->hide();
        window->show();
        QVERIFY(window->flags().testFlag(Qt::FramelessWindowHint));
        QVERIFY(buttons->isVisible());
    }
    void gestureCardsAreDrawnInRealPixels()
    {
        gestures::Cards cards;
        QVERIFY(cards.create());
        for (auto* screen : QGuiApplication::screens()) {
            const QPoint at = screen->geometry().center();
            cards.flash({at.x(), at.y()}, gestures::NoteIcon::Info, L"", L"未能发送按键", 5000);
            ws::plugins::Layer* layer = nullptr;
            QTRY_VERIFY([&] {
                for (auto* window : QGuiApplication::topLevelWindows())
                    if (auto* found = dynamic_cast<ws::plugins::Layer*>(window); found && found->isVisible() && found->screen() == screen)
                        layer = found;
                return layer != nullptr;
            }());
            const double real = ws::decor::screenScale(screen);
            QCOMPARE(real, screen == QGuiApplication::screens().at(0) ? 1.75 : 1.25); // Qt 自己两块屏都报 2
            Density density;
            QPainter painter(&density);
            layer->draw(painter);
            painter.end();
            QVERIFY2(qAbs(density.lowest - real) < .02,
                     qPrintable(u"%1 image pixels per point on a %2x screen"_s.arg(density.lowest).arg(real)));
            // 图标：胶囊左内边距 12 之后的 16x16，里面要有笔画。
            QImage shot((QSizeF(layer->size()) * real).toSize(), QImage::Format_ARGB32_Premultiplied);
            shot.setDevicePixelRatio(real);
            shot.fill(Qt::transparent);
            QPainter drawing(&shot);
            layer->draw(drawing);
            drawing.end();
            QRect body; // 不透明处是胶囊本体，阴影很淡
            for (int y = 0; y < shot.height(); ++y)
                for (int x = 0; x < shot.width(); ++x)
                    if (qAlpha(shot.pixel(x, y)) > 200) body |= QRect(x, y, 1, 1);
            const QRect icon(body.left() + qRound(12 * real), body.top() + qRound(8 * real), qRound(16 * real), qRound(16 * real));
            const QColor background = shot.pixelColor(body.center().x(), body.top() + 3);
            QRect ink;
            for (int y = icon.top(); y <= icon.bottom(); ++y)
                for (int x = icon.left(); x <= icon.right(); ++x)
                    if (std::abs(shot.pixelColor(x, y).red() - background.red()) > 40) ink |= QRect(x, y, 1, 1);
            // 缺字体时这里是竖长的缺字方框，图标是正方形的。
            QVERIFY2(ink.width() > icon.width() / 2 && ink.width() * 10 >= ink.height() * 9,
                     qPrintable(u"icon ink %1x%2"_s.arg(ink.width()).arg(ink.height())));
            cards.hideNote();
        }
        cards.destroy();
    }
};

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    if (QGuiApplication::platformName() != u"wayland" || qgetenv("LINUXSHUN_NESTED") != "1") {
        qWarning("tst_windowlook only runs inside the nested KWin session");
        return 2;
    }
    WindowLook test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_windowlook.moc"
