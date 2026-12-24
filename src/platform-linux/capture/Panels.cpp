#include "Panels.h"
#include "Platform.h"
#include "Protocol.h"
#include "Capture.h"
#include "CaptureOcr.h"
#include "CaptureEditor.h"
#include "CaptureFormula.h"
#include "LineHost.h"
#include "platform/OcrPackage.h"
#include <LayerShellQt/Window>
#include <QQuickItem>
#include <QFileDialog>
#include <QKeyEvent>
#include <QDesktopServices>
#include <QQmlComponent>

namespace ws::captureplugin {
using namespace Qt::StringLiterals;
using Layer = LayerShellQt::Window;

void placePanel(QQuickWindow* window, const capture::Output& output, QPoint at, bool passive)
{
    auto* layer = Layer::get(window);
    if (!window->property("capturePanel").toBool()) {
        const auto keepVisible = [window, layer] {
            if (!window->screen())
                return;
            auto margins = layer->margins();
            const auto size = window->screen()->size();
            margins.setLeft(std::clamp(margins.left(), 0, std::max(0, size.width() - window->width())));
            margins.setTop(std::clamp(margins.top(), 0, std::max(0, size.height() - window->height())));
            if (margins != layer->margins())
                layer->setMargins(margins);
        };
        QObject::connect(window, &QWindow::widthChanged, window, keepVisible);
        QObject::connect(window, &QWindow::heightChanged, window, keepVisible);
    }
    if (window->isVisible() && layer->screen() != output.screen)
        window->hide();
    window->setScreen(output.screen);
    window->setProperty("capturePanel", true);
    layer->setScreen(output.screen);
    layer->setScope(u"linuxshun-panel"_s);
    layer->setExclusiveZone(-1);
    layer->setLayer(Layer::LayerOverlay);
    layer->setAnchors(Layer::Anchors(Layer::AnchorTop) | Layer::AnchorLeft);
    layer->setKeyboardInteractivity(passive ? Layer::KeyboardInteractivityNone : Layer::KeyboardInteractivityOnDemand);
    auto origin = (at - output.pixels.topLeft()) / output.scale;
    origin.setX(std::clamp(origin.x(), 0, std::max(0, output.logical.width() - window->width())));
    origin.setY(std::clamp(origin.y(), 0, std::max(0, output.logical.height() - window->height())));
    layer->setMargins({origin.x(), origin.y(), 0, 0});
}

QRect panelRect(QQuickWindow* window)
{
    for (const auto& output : capture::currentOutputs()) {
        if (window->screen() == output.screen) {
            auto margins = Layer::get(window)->margins();
            return output.fromLogical({output.logical.topLeft() + QPoint(margins.left(), margins.top()), window->size()});
        }
    }
    return {};
}

void lowerPanel(QQuickWindow* w) { Layer::get(w)->setLayer(Layer::LayerBottom); }
void raisePanel(QQuickWindow* w) { Layer::get(w)->setLayer(Layer::LayerOverlay); }

void watchBubble(QQuickWindow* window, std::function<void()> close)
{
    if (!window || !window->property("dismissOnOutside").toBool())
        return;
    QObject::connect(qGuiApp, &QGuiApplication::focusWindowChanged, window, [window, close](QWindow* focus) {
        if (window->isVisible() && focus != window && window->property("dismissOnOutside").toBool())
            close();
    }, Qt::SingleShotConnection);
}

void CaptureApp::openCodeLink(const QString& url)
{
    const QUrl target(url, QUrl::StrictMode);
    if (!target.isValid() || target.host().isEmpty() || (target.scheme() != u"https" && target.scheme() != u"http")
        || !QDesktopServices::openUrl(target))
        outputError(tr("无法打开此链接"));
}

bool CaptureApp::copySelection(QObject* watched, QEvent* event)
{
    if (watched == m_ocrWindow && event->type() == QEvent::KeyPress
        && static_cast<QKeyEvent*>(event)->matches(QKeySequence::Copy)) {
        auto* item = m_ocrWindow->activeFocusItem();
        if (item && (item->objectName() == u"ocrWords" || item->objectName() == u"ocrTranslationText")) {
            const auto chosen = item->property("selectedText").toString();
            if (!chosen.isEmpty()) {
                copyText(chosen);
                return true;
            }
        }
    }
    return false;
}

bool CaptureApp::protectEdit(const QImage& image, const QByteArray& project)
{
    if (!m_editor || !m_editor->isOpen())
        return false;
    if (auto* pin = project.isEmpty() ? pins().pinFitted(image, {}, {}, true) : pins().pin(image, {}, true, project))
        pin->note(tr("已保留当前编辑内容，新图片已贴到屏幕。"));
    else
        outputError(tr("无法贴图，原工程已保留。"));
    return true;
}

bool CaptureApp::panelBusy() const
{
    for (auto* window : {m_ocrWindow.data(), m_collageWindow.data(), m_bubbleWindow.data(), m_formulaWindow.data()})
        if (window && window->isVisible())
            return true;
    return (m_captureOcr && m_captureOcr->readingText()) || (m_line && (m_line->revealed() || m_line->busy() || (m_line->on() && m_line->count())))
        || (components && (components->busy() || components->preciseModel()->working()
            || components->formulaModel()->state().value(u"busy"_s).toBool()));
}

OcrPackage* CaptureApp::readerPackage()
{
    if (components)
        return components;
    components = new OcrPackage(this);
    auto* model = components->preciseModel();
    auto* formula = components->formulaModel();
    connect(components, &OcrPackage::localRequested, this, [this] {
        const auto file = QFileDialog::getOpenFileName(nullptr, tr("选择增强识别包或与模型放在同一目录的运行库"), {},
            u"ONNX Runtime (*.tgz *.zip)"_s, nullptr, QFileDialog::DontUseNativeDialog);
        if (!file.isEmpty())
            components->installFile(file);
    });
    const auto install = [model](bool own) {
        const auto file = QFileDialog::getOpenFileName(nullptr, tr("选择识别模型"), {}, u"ONNX (*.onnx)"_s,
            nullptr, QFileDialog::DontUseNativeDialog);
        if (!file.isEmpty()) {
            if (own)
                model->useOwnFile(file);
            else
                model->installFile(file);
        }
    };
    connect(model, &OcrModel::ownRequested, this, [install] { install(true); });
    connect(model, &OcrModel::localRequested, this, [install] { install(false); });
    connect(formula, &FormulaModel::localRequested, this, [formula] {
        const auto dir = QFileDialog::getExistingDirectory(nullptr, tr("选择公式识别模型文件夹"), {}, QFileDialog::DontUseNativeDialog);
        if (!dir.isEmpty())
            formula->installFolder(dir);
    });
    return components;
}

void CaptureApp::addReaderSettings(QQuickItem* card)
{
    if (!standalone || card->property("currentGroup").toInt())
        return;
    auto* hotkey = card->findChild<QQuickItem*>(u"captureOcrHotkey"_s);
    if (!hotkey || !hotkey->parentItem() || hotkey->property("models").toBool())
        return;
    hotkey->setProperty("models", true);
    auto* parent = hotkey->parentItem();
    auto* package = readerPackage();
    auto add = [&](const QString& type, const QString& key, QVariant value) {
        QQmlComponent component(&m_qml, u"WinShun"_s, type);
        auto* item = qobject_cast<QQuickItem*>(component.createWithInitialProperties(
            {{key, value}, {u"parent"_s, QVariant::fromValue(parent)}}));
        if (!item) {
            qWarning() << "OCR setup row not available" << component.errorString();
            return;
        }
        item->setParent(parent);
        if (key == u"ocrPackage") {
            auto describe = [item, package] {
                if (!package->available() && package->status().isEmpty())
                    item->setProperty("description", tr("下载 %1，安装后可离线识别文字和表格。本地安装时请将四个文件放在同一文件夹，再选择运行库压缩包。").arg(package->downloadSize()));
                else
                    item->setProperty("description", package->status());
            };
            connect(package, &OcrPackage::changed, item, describe);
            describe();
        }
        connect(item, SIGNAL(copyRequested(QString)), this, SLOT(copyReaderLink(QString)));
        if (key == u"ocrModel") {
            const auto ready = [item, package] { item->setProperty("ready", package->available()); };
            connect(package, &OcrPackage::changed, item, ready);
            ready();
        }
    };
    add(u"OcrPackageRow"_s, u"ocrPackage"_s, QVariant::fromValue(package));
    add(u"OcrModelRow"_s, u"ocrModel"_s, QVariant::fromValue(package->preciseModel()));
    add(u"OcrLanguageRow"_s, u"ocrModel"_s, QVariant::fromValue(package->preciseModel()));
    add(u"FormulaModelRow"_s, u"formulaModel"_s, QVariant::fromValue(package->formulaModel()));
}

void CaptureApp::readerSettings(bool language)
{
    showSettings();
    if (!m_settingsWindow)
        return;
    auto* card = m_settingsWindow->findChild<QQuickItem*>(u"captureOptions"_s);
    if (!card)
        return;
    card->setProperty("currentGroup", 0);
    m_resumeOcr = m_ocrWindow && m_ocrWindow->isVisible();
    if (m_resumeOcr)
        m_ocrWindow->hide();
    QTimer::singleShot(80, card, [this, card, language] {
        addReaderSettings(card);
        auto* target = card->findChild<QQuickItem*>(language ? u"preciseOcrRow"_s : u"enhancedOcrRow"_s);
        auto* flick = m_settingsWindow->findChild<QQuickItem*>(u"captureSettingsFlick"_s);
        if (target && flick) {
            const auto focus = [target, card, flick] {
                const qreal top = target->mapToItem(card, QPointF()).y();
                flick->setProperty("contentY", std::min(top, std::max(0.0, flick->property("contentHeight").toDouble() - flick->height())));
            };
            QTimer::singleShot(80, target, focus);
        } else {
            qWarning("Could not show OCR setup");
            if (m_ocrWindow)
                m_ocrWindow->show();
        }
    });
}

void CaptureApp::formulaTool(const QString& action, std::function<void(const QJsonObject&, const QString&)> answer)
{
    auto* model = readerPackage()->formulaModel();
    if (action == u"install")
        model->download();
    if (action == u"cancel")
        model->cancel();
    answer(model->state(), {});
}
}
