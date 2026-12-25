#include "DialogHost.h"
#include "Bridge.h"
#include "AppCatalog.h"
#include "Desktop.h"
#include "DialogBar.h"
#include "Favorites.h"
#include "History.h"
#include "LayerFocus.h"
#include "SearchEngine.h"
#include "WorkArea.h"
#include <LayerShellQt/Window>
#include <QQmlComponent>
#include <QQmlEngine>
#include <private/qhighdpiscaling_p.h>
#include <qpa/qplatformwindow_p.h>
#include <wayland-client.h>

using namespace Qt::StringLiterals;
namespace ws::integration {
namespace {
QPointer<DialogHost> current;
using Layer = LayerShellQt::Window;

void commit(QWindow* window)
{
    auto* native=window->nativeInterface<QNativeInterface::Private::QWaylandWindow>();
    if (native && native->surface()) wl_surface_commit(native->surface());
}
}

QRect workAreaOf(QScreen* screen) { return workarea::relative(screen); }

void placeDialogBar(QQuickWindow* window,QScreen* screen,const QRect& rect)
{
    // layer 表面映射后换不了屏幕，跨屏时重新映射。
    if (window->property("outputName").toString()!=screen->name()) {
        const bool visible=window->isVisible();
        if (visible) window->hide();
        window->setProperty("outputName",screen->name());
        Layer::get(window)->setScreen(screen);
        window->setScreen(screen);
        if (visible) window->show();
    }
    auto* layer=Layer::get(window);
    const auto offset=QHighDpi::toNativeLocalPosition(rect.topLeft()-screen->geometry().topLeft(),window);
    layer->setMargins({offset.x(),offset.y(),0,0});
    if (window->size()!=rect.size()) window->resize(rect.size());
    layer->setDesiredSize(QHighDpi::toNativePixels(rect.size(),window));
    commit(window);
    window->requestUpdate();
}

bool toggleDialogBar() { return current && current->toggle(); }

DialogHost::DialogHost(DialogContext context,Mover mover,QObject* parent)
    : QObject(parent), m_context(std::move(context)), m_mover(std::move(mover))
{
    current=this;
    // Esc 等回到对话框的路径：先交出 layer 表面的键盘，再激活对话框。
    setDialogReturn([](const QByteArray& uuid) {
        if (current) current->release();
        activateDialog(uuid);
    });
    m_acquiring.setSingleShot(true);
    m_acquiring.setInterval(1500);
}

DialogHost::~DialogHost() { shutdown(); }

void DialogHost::shutdown()
{
    delete m_window;
    m_bar.reset();
    m_engine.reset();
}

void detachDialogs() { if (current) current->shutdown(); }

void DialogHost::apply()
{
    const auto& s=*m_context.settings;
    if (!s.dialogBar) {
        delete m_window;
        m_bar.reset();
        return;
    }
    if (!m_bar) {
        if (!m_engine) m_engine=std::make_unique<SearchEngine>(m_context.index,m_context.apps,m_context.places);
        m_bar=std::make_unique<DialogBar>(m_engine.get(),m_context.history,m_context.favorites,
            [this](HWND dialog,std::wstring path,filedialog::Destination destination) {
                release();
                m_mover(dialog,QString::fromStdWString(path),destination);
            });
        m_bar->setStateFile(Settings::dataDir()+u"/state.ini"_s);
        const auto keep=[this](bool Settings::*member) {
            return [this,member](bool on) {
                if (m_context.settings->*member!=on) m_context.change([member,on](Settings& next){ next.*member=on; });
            };
        };
        connect(m_bar.get(),&DialogBar::hoverRequested,this,keep(&Settings::dialogBarHover));
        connect(m_bar.get(),&DialogBar::folderOnlyRequested,this,keep(&Settings::dialogBarFolderOnly));
        connect(m_bar.get(),&DialogBar::suggestionsRequested,this,keep(&Settings::dialogBarSuggestions));
        connect(m_bar.get(),&DialogBar::excludeAppRequested,this,[this](const QString& app) {
            if (app.isEmpty() || m_context.settings->dialogBarExcludedApps.contains(app,Qt::CaseInsensitive)) return;
            m_context.change([app](Settings& next){ next.dialogBarExcludedApps.append(app); });
        });
        connect(m_bar.get(),&DialogBar::autoJumpAnswered,this,[this](const QString& when) {
            m_context.change([when](Settings& next) {
                next.dialogAutoJumpAsked=true;
                next.dialogAutoJump=when==u"open" || when==u"back";
                if (next.dialogAutoJump) next.dialogAutoJumpWhen=when;
            });
        });
        connect(m_bar.get(),&DialogBar::settingsRequested,this,[this]{ m_context.openSettings(); });
        connect(m_bar.get(),&DialogBar::historyRecorded,this,[this]{ m_context.historyRecorded(); });
    }
    DialogBar::setUiSize(s.uiSize);
    m_bar->setRecordHistory(s.recordHistory);
    m_bar->setFuzzyMode(s.fuzzyMode);
    m_bar->setPreferredFolders(s.preferredFolders);
    m_bar->setApps(m_context.apps);
    m_bar->setExcludedFiles(s.excludedTypes,s.excludedFileNames);
    m_bar->setKinds(s.namedFileTypes(),s.folderKeyword,s.quickFilters);
    m_bar->setExcludedApps(s.dialogBarExcludedApps);
    m_bar->setPlace(s.dialogBarPlace);
    m_bar->setScope(s.dialogBarFolderOnly,s.dialogBarFolderFirst);
    m_bar->setSuggestOnFocus(s.dialogBarSuggestions);
    m_bar->setHover(s.dialogBarHover);
    m_bar->setSuggestionSources({s.dialogBarSuggestOpen,false,s.dialogBarSuggestFavorites,s.dialogBarSuggestRecent});
    m_bar->setResultOptions(s.showModified,s.thumbnails,s.numberKeys);
    m_bar->setSearchLogo(s.searchLogo);
    m_bar->setNumberHints(s.numberHints);
    m_bar->setLetterJump(s.letterJump,s.letterJumpKey,s.letterJumpKeys);
    m_bar->setLetterJumpOnOpen(s.letterJumpDialogBarOnOpen);
    m_bar->setLetterJumpOnOpenDelayMs(s.letterJumpOnOpenDelayMs);
    m_bar->results()->setShowModifiedTime(s.showModifiedTime);
    m_bar->setAskAutoJump(!s.dialogAutoJump && !s.dialogAutoJumpAsked);
}

bool DialogHost::createWindow()
{
    if (m_window) return true;
    auto* qml=m_context.engine();
    if (!qml) return false;
    QQmlComponent component(qml,u"LinuxShun"_s,u"DialogBarWindow"_s);
    auto* object=component.createWithInitialProperties({{u"bar"_s,QVariant::fromValue(m_bar.get())}});
    auto* window=qobject_cast<QQuickWindow*>(object);
    if (!window) {
        qWarning().noquote() << component.errorString();
        delete object;
        return false;
    }
    m_window=window;
    window->setProperty("outputName",window->screen()->name());
    applyLayer(window,false);
    auto* layer=Layer::get(window);
    // 平时不接键盘，映射和换屏都不会抢走对话框的焦点；点到它或双击 Ctrl 时才取。
    layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
    layer->setActivateOnShow(false);
    window->installEventFilter(this);
    connect(window,&QWindow::activeChanged,this,[this] {
        if (!m_window) return;
        if (m_window->isActive()) return m_acquiring.stop();
        if (m_window->property("receivedFocus").toBool() && !holds()) release();
    },Qt::QueuedConnection);
    // 改缩放或排列屏幕时对话框自己可能不动。
    for (auto* screen : QGuiApplication::screens())
        connect(screen,&QScreen::geometryChanged,window,[this]{ moved(); },Qt::QueuedConnection);
    m_bar->setWindow(window);
    return true;
}

bool DialogHost::eventFilter(QObject* watched,QEvent* event)
{
    if (watched==m_window && event->type()==QEvent::MouseButtonPress && !m_window->isActive()) acquire();
    return false;
}

void DialogHost::acquire()
{
    m_acquiring.start();
    layerfocus::acquire(m_window);
}

void DialogHost::release()
{
    m_acquiring.stop();
    if (!m_window) return;
    layerfocus::yield(m_window);
    auto* layer=Layer::get(m_window);
    layer->setActivateOnShow(false);
    layer->setKeyboardInteractivity(Layer::KeyboardInteractivityNone);
    m_window->setProperty("receivedFocus",false);
    commit(m_window);
    m_window->requestUpdate();
}

void DialogHost::show(HWND dialog)
{
    if (!m_bar || !createWindow()) return;
    m_dialog=dialog;
    m_bar->setDialog(dialog);
}

void DialogHost::hide()
{
    if (!m_bar || !m_window) return;
    if (m_window->isVisible()) release();
    m_bar->setDialog(nullptr);
}

void DialogHost::moved() { if (m_bar) m_bar->dialogMoved(); }
void DialogHost::refresh() { if (m_bar && m_window && m_window->isVisible()) m_bar->refreshSuggestions(); }
void DialogHost::origin(HWND dialog,const QString& from) { if (m_bar) m_bar->setOrigin(dialog,from); }
void DialogHost::copyPath(HWND dialog,const QString& path) { if (m_bar) m_bar->copyPathFallback(dialog,path); }

bool DialogHost::holds() const
{
    if (!m_window || !m_window->isVisible()) return false;
    if (m_window->isActive() || m_acquiring.isActive()) return true;
    for (auto* focus=QGuiApplication::focusWindow(); focus; focus=focus->transientParent())
        if (focus==m_window) return true;
    return false;
}

bool DialogHost::toggle()
{
    if (!m_bar || !m_bar->isShown()) return false;
    if (!m_window->isActive()) acquire();
    m_bar->toggleFocus();
    return true;
}
}
