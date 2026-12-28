#include "Platform.h"
#include "HotkeyRule.h"
#include "Presenter.h"
#include "LaserTrailItem.h"
#include "Recorder.h"
#include "CaptureOcr.h"
#include "platform/OcrPackage.h"
#include "CaptureFormula.h"
#include "CaptureCollage.h"
#include "FormulaView.h"
#include "LongCapture.h"
#include "Desktop.h"
#include "WindowFrame.h"
#include "Capture.h"
#include "WaylandOverlay.h"
#include "Protocol.h"
#include "SavedWindowSize.h"
#include "platform/IniStore.h"
#include "OpenUri.h"
#include <QProcess>
#include <QUuid>
#include "AnnotationCanvas.h"
#include "AnnotationFormat.h"
#include "CaptureImage.h"
#include "DiagnosticLog.h"
#include "CapturePointer.h"
#include "Clipboard.h"
#include "Phosphor.h"
#include "PhosphorGlyph.h"
#include "QrCode.h"
#include "RoundedCorners.h"
#include "StyleHook.h"
#include "SystemTheme.h"
#include "UiFont.h"
#include "Unsupported.h"
#include "desktop/Overlays.h"
#include "desktop/Select.h"
#include <QApplication>
#include <QJsonDocument>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QStyleHints>

using namespace Qt::StringLiterals;
namespace ws::captureplugin {
using namespace capture;
static desktop::Overlays& overlays() { return desktop::get<desktop::Overlays>(); }

void registerCaptureTypes()
{
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
    QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));
    observeClipboard();
    WindowFrame::setIcon(u"qrc:/branding/logo.png"_s);
    qmlRegisterUncreatableMetaObject(presenterQml::staticMetaObject, "LinuxShun", 1, 0, "PresenterState", u"Enums"_s);
    qmlRegisterTypesAndRevisions<Presenter, PresenterScreen, LaserTrailItem, Recorder, SystemTheme, StyleHook, PhosphorGlyph, WindowFrame,
        CaptureImage, CaptureLoupe, CapturePointer, CaptureScreen, CaptureSession, CaptureSettings,
        HotkeyRule, CaptureOcr, CaptureFormula, CaptureCollage, FormulaView, PictureView, LongCapture, OcrPackage, OcrModel, FormulaModel,
        AnnotationModel, AnnotationCanvas, CaptureEditor>("LinuxShun", 1);
}

void playShutter()
{
    if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED"))
        return;
    QFile wav(u":/sounds/shutter.wav"_s);
    if (!wav.open(QIODevice::ReadOnly)) {
        qWarning("Shutter sample not available");
        return;
    }
    auto* player = new QProcess(qApp);
    QObject::connect(player, &QProcess::errorOccurred, player, [player] {
        qWarning("Cannot play shutter sound. Check paplay and the audio service");
        player->deleteLater();
    });
    QObject::connect(player, &QProcess::finished, player, &QObject::deleteLater);
    player->start(u"/usr/bin/paplay"_s, QStringList());
    player->write(wav.readAll());
    player->closeWriteChannel();
}

QString nextTransfer(const QString& root, quint64 serial)
{
    return QDir(root).filePath(u"out/%1-%2-%3"_s.arg(QCoreApplication::applicationPid()).arg(serial)
        .arg(QUuid::createUuid().toString(QUuid::Id128)));
}

void removeHandoff(const QString& file, const QString& data)
{
    const QFileInfo info(file);
    const QString root = QDir(data).canonicalPath();
    if (!root.isEmpty() && !info.isSymLink() && info.suffix() == u"wsproj" &&
        info.canonicalPath() == root + u"/out"_s)
        QFile::remove(file);
}

void CaptureApp::outputError(const QString& reason)
{
    outputFailed = true;
    if (std::ranges::all_of(reason, [](QChar c) { return c.unicode() < 128; }))
        qWarning().noquote() << "Capture error:" << reason;
    else
        qWarning("Capture output unavailable");
    diagnostics::record(u"capture-linux"_s, {{u"stage"_s, u"output"_s}});
    if (!standalone)
        notify(tr("截图失败"), reason);
}

void CaptureApp::configureSettings(QQuickWindow* window)
{
    auto* card = window->findChild<QQuickItem*>(u"captureOptions"_s);
    if (!card)
        return;
    auto update = [this, card] {
        addReaderSettings(card);
        for (auto* row : card->findChildren<QQuickItem*>()) {
            if (row->metaObject()->indexOfProperty("description") < 0 || row->metaObject()->indexOfProperty("controlRoom") < 0)
                continue;
            const QString key = row->property("key").toString();
            const QString id = row->property("keyId").toString();
            const auto title = row->property("title").toString();
            const bool guarded = row->findChild<QQuickItem*>(u"captureGuardedKeysTabs"_s);
            const bool later = key == u"captureHdrFile" || id == u"Cursor";
            if (guarded || later) {
                row->setEnabled(false);
                row->setOpacity(0.55);
                row->setProperty("description", guarded ? tr("KDE 全局快捷键无法把第一次按键交还给游戏或全屏应用。")
                    : id == u"Cursor" ? tr("指针已合成到画面，取图后无法单独切换。")
                    : tr("KWin 截图接口没有提供保留 HDR 所需的原始数据。"));
            } else if (key == u"captureControlsUia") {
                row->setProperty("description", tr("从冻结画面识别元素。关闭后只框选窗口，不读取系统辅助功能树。"));
            } else if (key == u"captureCursor") {
                row->setProperty("description", tr("取图时包含鼠标指针，截图后不能切换"));
            }
        }
    };
    auto* timer = new QTimer(card);
    timer->setSingleShot(true);
    timer->setInterval(0);
    connect(timer, &QTimer::timeout, card, update);
    connect(card, SIGNAL(currentGroupChanged()), timer, SLOT(start()));
    connect(card, &QQuickItem::heightChanged, timer, qOverload<>(&QTimer::start));
    connect(window, &QWindow::visibleChanged, timer, qOverload<>(&QTimer::start));
    timer->start();
}

void configureWindowHooks(CaptureEditor::Hooks& hooks)
{
    hooks.window.pinMode = [](QQuickWindow* w, bool pin) {
        if (!pin && !w->property("pinLayer").toBool())
            return;
        w->setProperty("pinLayer", true);
        overlays().change(w, [pin](desktop::Role& role) {
            role.level = pin ? desktop::Role::Overlay : desktop::Role::Top;
            role.anchors = pin ? Qt::TopEdge | Qt::LeftEdge : Qt::Edges();
            role.reserve = -1;
            role.keys = desktop::Role::OnDemand;
            role.scope = u"linuxshun-editor"_s;
            if (!pin)
                role.offset = {};
        });
    };
    hooks.window.show = [](QQuickWindow* w) {
        if (w->property("pinLayer").toBool())
            overlays().change(w, [](desktop::Role&) {}, w->screen());
        w->show();
    };
    hooks.window.nativeRect = [](QQuickWindow* w) {
        for (const auto& o : currentOutputs()) {
            if (o.screen == w->screen()) {
                QPoint p = o.pixels.topLeft();
                if (w->property("pinLayer").toBool()) {
                    p += overlays().offset(w) * o.scale;
                }
                return QRect(p, w->size() * o.scale);
            }
        }
        return QRect();
    };
    hooks.window.moveTo = [](QQuickWindow* w, QPoint at) {
        const auto out = nearest(currentOutputs(), at);
        const auto pos = (at - out.pixels.topLeft()) / out.scale;
        overlays().change(w, [pos](desktop::Role& role) { role.offset = pos; });
    };
}

void CaptureApp::configureEditor(CaptureEditor* editor)
{
    connect(editor, &CaptureEditor::openChanged, this, [this, editor] {
        if (m_editFrame)
            m_editFrame->setFixedSize(editor->pinMode());
    });
}
}

namespace ws::capture {
std::function<void(bool)> CaptureEditor::pendingOutput(std::function<void()> onSuccess)
{
    const auto ticket = ++m_outputTicket;
    m_writing = true;
    if (m_window)
        m_window->contentItem()->setEnabled(false);
    auto finish = [self = QPointer<CaptureEditor>(this), ticket, onSuccess](bool ok) {
        if (!self || ticket != self->m_outputTicket || !self->m_writing)
            return;
        self->m_writing = false;
        if (self->m_window)
            self->m_window->contentItem()->setEnabled(true);
        auto commit = std::exchange(self->m_writeCommit, {});
        if (!ok) {
            self->showNotice(tr("输出失败，编辑内容已保留，请检查写入权限或宿主连接"));
            return;
        }
        if (commit)
            commit();
        if (onSuccess)
            onSuccess();
        self->m_owner = {};
        self->close();
    };
    QTimer::singleShot(15000, this, [finish] { finish(false); });
    return finish;
}
}

namespace ws {
static bool rememberSize = true;
SavedWindowSize::SavedWindowSize(QString file, QString group, QObject* parent)
    : QObject(parent), m_file(std::move(file)), m_group(std::move(group)) {}
SavedWindowSize::~SavedWindowSize() = default;
void SavedWindowSize::setRemembering(bool on) { rememberSize = on; }
bool SavedWindowSize::remembering() { return rememberSize; }
void SavedWindowSize::setWindow(QWindow* window)
{
    m_window = window;
    m_default = window->size();
    m_wanted = ini::Store::of(m_file).value(m_group + u"/Size"_s, m_default).toSize();
    window->installEventFilter(this);
}
void SavedWindowSize::placeOn(QScreen*, bool)
{
    if (rememberSize && m_window && m_wanted.isValid())
        m_window->resize(m_wanted.boundedTo(m_window->screen()->availableSize()));
}
bool SavedWindowSize::eventFilter(QObject* target, QEvent* event)
{
    if (target == m_window && event->type() == QEvent::Hide && rememberSize && m_window->windowState() == Qt::WindowNoState) {
        m_wanted = m_window->size();
        ini::Store::of(m_file).setValue(m_group + u"/Size"_s, m_wanted);
    }
    return false;
}
}

void ws::captureplugin::CaptureApp::encodeNextPin()
{
    while (!encodeQueue.isEmpty()) {
        const auto [id, generation] = encodeQueue.takeFirst();
        const auto* entry = m_pinHistory.find(id);
        if (entry && entry->generation == generation && !entry->image.isNull()) {
            encodeHistoryAsync(id, generation, entry->image);
            return;
        }
    }
}

// 播放录屏、显示所在文件夹等链接不依赖 xdg-open。
static void installLinks() { ws::opening::handleLinks(); }
Q_COREAPP_STARTUP_FUNCTION(installLinks)
