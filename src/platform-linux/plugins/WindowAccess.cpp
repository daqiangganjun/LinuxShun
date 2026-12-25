#include "WindowAccess.h"
#include "FocusWatch.h"
#include <QElapsedTimer>
#include <QFileInfo>
#include <QSet>
#include <atspi/atspi.h>

using namespace Qt::StringLiterals;
using namespace ws::plugins;
namespace winfind {
namespace {
HWND handle(PlasmaWindow* w)
{
    static quint64 next=1;
    if (!w) return nullptr;
    if (!w->property("wf").isValid()) w->setProperty("wf",next++);
    return reinterpret_cast<HWND>(w->property("wf").toULongLong());
}
bool eligible(PlasmaWindow* w)
{
    if (!desktop().here(w) || !w->pid() || w->pid()==getpid() || w->pid()==getppid()) return false;
    if (w->appId()==u"org.kde.plasmashell" || w->appId()==u"org.linuxshun.LinuxShun"
        || w->appId()==u"org.kde.kscreenlocker") return false;
    return QFileInfo(u"/proc/%1"_s.arg(w->pid())).ownerId()==getuid();
}
LastWindow last(PlasmaWindow* w)
{
    if (!eligible(w)) return {};
    return {handle(w),nullptr,w->pid()};
}
using Ref = std::shared_ptr<AtspiAccessible>;
Ref own(AtspiAccessible* obj)
{
    return Ref(obj,[](AtspiAccessible* p){ if (p) g_object_unref(p); });
}
QString take(gchar* data)
{
    auto value = QString::fromUtf8(data);
    g_free(data);
    return value;
}
QString label(AtspiAccessible* node)
{
    return take(atspi_accessible_get_name(node,nullptr)).simplified().left(300);
}
Kind kind(AtspiRole role)
{
    switch (role) {
    case ATSPI_ROLE_BUTTON: case ATSPI_ROLE_PUSH_BUTTON_MENU: return Kind::Button;
    case ATSPI_ROLE_CHECK_BOX: case ATSPI_ROLE_SWITCH: case ATSPI_ROLE_TOGGLE_BUTTON:
    case ATSPI_ROLE_RADIO_BUTTON: return Kind::CheckBox;
    case ATSPI_ROLE_PAGE_TAB: return Kind::Tab;
    case ATSPI_ROLE_LIST_ITEM: case ATSPI_ROLE_TABLE_CELL: case ATSPI_ROLE_TABLE_ROW: return Kind::ListItem;
    case ATSPI_ROLE_TREE_ITEM: return Kind::TreeItem;
    case ATSPI_ROLE_MENU_ITEM: case ATSPI_ROLE_CHECK_MENU_ITEM: case ATSPI_ROLE_RADIO_MENU_ITEM: return Kind::MenuItem;
    case ATSPI_ROLE_LINK: return Kind::Link;
    case ATSPI_ROLE_COMBO_BOX: return Kind::ComboBox;
    case ATSPI_ROLE_ENTRY: case ATSPI_ROLE_TEXT: case ATSPI_ROLE_SPIN_BUTTON: return Kind::Input;
    default: return Kind::Other;
    }
}
bool has(AtspiAccessible* obj,AtspiStateType flag)
{
    auto* states=atspi_accessible_get_state_set(obj);
    if (!states) return false;
    const bool value=atspi_state_set_contains(states,flag);
    g_object_unref(states);
    return value;
}
bool focus(AtspiAccessible* node)
{
    auto* component=atspi_accessible_get_component_iface(node);
    if (!component) return false;
    const bool result=atspi_component_grab_focus(component,nullptr);
    g_object_unref(component);
    return result;
}
}

PlasmaWindow* windowOf(HWND h)
{
    if (h) for (auto* w : desktop().windows()) if (handle(w)==h && eligible(w)) return w;
    return nullptr;
}
bool matchesWindow(HWND h,long long pid) { auto* w=windowOf(h); return w && w->pid()==pid; }
std::string title(HWND h) { auto* w=windowOf(h); return w?w->title().toStdString():std::string(); }

struct FocusWatch::State : QObject {
    QPointer<PlasmaWindow> previous;
    State()
    {
        auto* wm=desktop().wm.data();
        if (!wm) return;
        auto changed=[this,wm] {
            if (eligible(wm->activeWindow())) previous=wm->activeWindow();
        };
        connect(wm,&PlasmaWindowManagement::activeWindowChanged,this,changed);
        changed();
    }
};
FocusWatch::FocusWatch(OnListTyped,OnBufferedKey): m_state(std::make_unique<State>()) {}
FocusWatch::~FocusWatch() = default;
LastWindow FocusWatch::lastExternal() const
{
    const auto current=currentTarget();
    return current.root ? current : last(m_state->previous);
}
LastWindow FocusWatch::currentTarget() const { return last(desktop().wm?desktop().wm->activeWindow():nullptr); }

struct Access::Impl {
    std::vector<Ref> refs;
    Ref root;
    unsigned pid=0;
};
void Access::scan(unsigned pid,const QString& title,bool zh)
{
    impl=std::make_shared<Impl>();
    impl->pid=pid;
    targets.clear();
    problem.clear();
    if (!pid || atspi_init()==2) {
        problem=zh?u"请检查 Plasma 窗口权限和辅助功能总线"_s:u"Check Plasma window access and the accessibility bus"_s;
        return;
    }
    atspi_set_timeout(480,1000);
    auto desk=own(atspi_get_desktop(0));
    if (!desk) {
        problem=zh?u"AT-SPI 服务不可用，请启用系统辅助功能"_s:u"Enable the AT-SPI accessibility service"_s;
        return;
    }
    QElapsedTimer timer;
    timer.start();
    const int applications=atspi_accessible_get_child_count(desk.get(),nullptr);
    for (int i=0;i<applications && !impl->root && timer.elapsed()<1000;++i) {
        auto app=own(atspi_accessible_get_child_at_index(desk.get(),i,nullptr));
        if (!app || atspi_accessible_get_process_id(app.get(),nullptr)!=pid) continue;
        const int count=atspi_accessible_get_child_count(app.get(),nullptr);
        for (int j=0;j<count && timer.elapsed()<1300;++j) {
            auto frame=own(atspi_accessible_get_child_at_index(app.get(),j,nullptr));
            if (!frame) continue;
            const auto caption=label(frame.get());
            if (!caption.isEmpty() && (caption==title.simplified() || title.simplified().startsWith(caption+u" — "))) {
                impl->root=frame;
                break;
            }
            if (count==1 && has(frame.get(),ATSPI_STATE_ACTIVE)) impl->root=frame;
        }
    }
    if (!impl->root) {
        problem=zh?u"窗口未提供辅助功能树。请启用应用的无障碍支持"_s:u"No matching AT-SPI window. Enable accessibility in this app"_s;
        return;
    }
    std::vector<Ref> queue{impl->root};
    QSet<AtspiAccessible*> seen;
    for (size_t i=0;i<queue.size() && timer.elapsed()<2200;++i) {
        auto* obj=queue[i].get();
        if (!obj || seen.contains(obj)) continue;
        seen.insert(obj);
        const auto role=atspi_accessible_get_role(obj,nullptr);
        if (role==ATSPI_ROLE_PASSWORD_TEXT || has(obj,ATSPI_STATE_DEFUNCT)) continue;
        // Qt 会将未展开的菜单及隐藏的停靠栏放进树中，先剪掉这些子树。
        const bool shown=has(obj,ATSPI_STATE_SHOWING);
        if (!shown && (role==ATSPI_ROLE_MENU || role==ATSPI_ROLE_POPUP_MENU
                       || role==ATSPI_ROLE_TOOL_BAR || role==ATSPI_ROLE_PANEL)) continue;
        auto type=kind(role);
        if (shown && type!=Kind::Other && (type!=Kind::Input || has(obj,ATSPI_STATE_EDITABLE))) {
            QString text=label(obj);
            if (text.isEmpty() && type==Kind::Input) text=zh?u"输入框"_s:u"Input"_s;
            if (!text.isEmpty()) {
                Target t;
                t.id=targets.size();
                t.kind=type;
                t.name=text.toStdWString();
                t.enabled=has(obj,ATSPI_STATE_ENABLED) || has(obj,ATSPI_STATE_SENSITIVE);
                t.checked=has(obj,ATSPI_STATE_CHECKED);
                t.selected=has(obj,ATSPI_STATE_SELECTED);
                t.hasToggle=type==Kind::CheckBox;
                targets.push_back(std::move(t));
                impl->refs.push_back(queue[i]);
            }
        }
        if (type==Kind::Input || queue.size()>=4000 || (type==Kind::MenuItem && !shown)) continue;
        const int count=atspi_accessible_get_child_count(obj,nullptr);
        for (int j=0;j<count && queue.size()<4000 && timer.elapsed()<2200;++j) {
            auto child=own(atspi_accessible_get_child_at_index(obj,j,nullptr));
            if (child) queue.push_back(std::move(child));
        }
    }
    // 同名的文档还可能列在侧栏，优先用标签页定位。
    std::stable_partition(targets.begin(),targets.end(),[](const Target& t){ return t.kind==Kind::Tab; });
    if (targets.empty()) problem=zh?u"应用未提供可操作控件，请检查无障碍支持"_s:u"No accessible controls. Check this application's accessibility support"_s;
    else if (seen.size()<qsizetype(queue.size()) || queue.size()>=4000)
        problem=zh?u"控件过多或响应较慢，仅显示部分结果"_s:u"Large or slow window. Showing partial results"_s;
}
void Access::prepare(size_t index)
{
    if (!impl || index>=targets.size()) return;
    // Firefox 首次请求只启动内容进程的动作缓存，稍后才会返回动作与位置。
    auto* obj=impl->refs[targets[index].id].get();
    if (auto* actions=atspi_accessible_get_action_iface(obj)) {
        atspi_action_get_n_actions(actions,nullptr);
        g_object_unref(actions);
    }
}
static QRect windowRect(AtspiAccessible* node)
{
    atspi_accessible_clear_cache(node);
    auto* component=atspi_accessible_get_component_iface(node);
    if (!component) return {};
    auto* ext=atspi_component_get_extents(component,ATSPI_COORD_TYPE_WINDOW,nullptr);
    QRect result;
    if (ext && ext->x>=0 && ext->y>=0 && ext->width>0 && ext->height>0 && ext->width<65536 && ext->height<65536)
        result={ext->x,ext->y,ext->width,ext->height};
    g_free(ext);
    g_object_unref(component);
    return result;
}
QRect Access::bounds(size_t index,const QRect& client,const QString& appId)
{
    if (!impl || index>=targets.size()) return {};
    auto box=windowRect(impl->refs[targets[index].id].get());
    if (box.isEmpty()) return {};
    auto origin=client.topLeft();
    // Chromium 的自绘边框把阴影算入 AT-SPI 外框。KWin 客户区不含阴影。
    // 左右等宽，下沿为两侧之和。只在符合该布局的窗口应用补偿。
    if (appId.contains(u"chrom",Qt::CaseInsensitive) || appId.contains(u"brave",Qt::CaseInsensitive)
        || appId.contains(u"microsoft-edge",Qt::CaseInsensitive)) {
        const QSize extra=windowRect(impl->root.get()).size()-client.size();
        const int top=extra.height()-extra.width();
        if (extra.width()>0 && extra.width()<=96 && top>=0 && top<=extra.width()/2)
            origin-=QPoint(extra.width()/2,top);
    }
    return box.translated(origin).intersected(client);
}
bool Access::activate(size_t index,Action action)
{
    if (!impl || index>=targets.size() || !targets[index].enabled) return false;
    auto* obj=impl->refs[targets[index].id].get();
    atspi_accessible_clear_cache(obj);
    if (has(obj,ATSPI_STATE_DEFUNCT) || kind(atspi_accessible_get_role(obj,nullptr))!=targets[index].kind
        || (targets[index].kind!=Kind::Input && label(obj).toStdWString()!=targets[index].name)) return false;
    if (action==Action::FocusControl) return focus(obj);
    if (action==Action::SelectAndClose || action==Action::SelectTab) {
        auto parent=own(atspi_accessible_get_parent(obj,nullptr));
        if (auto* selection=parent?atspi_accessible_get_selection_iface(parent.get()):nullptr) {
            auto position=atspi_accessible_get_index_in_parent(obj,nullptr);
            bool ok=position>=0 && atspi_selection_select_child(selection,position,nullptr);
            g_object_unref(selection);
            if (ok) return true;
        }
        if (action==Action::SelectAndClose) return focus(obj);
    }
    auto* actions=atspi_accessible_get_action_iface(obj);
    if (!actions) return false;
    const int count=atspi_action_get_n_actions(actions,nullptr);
    bool ok=false;
    for (int i=0;i<count;++i) {
        const auto name=take(atspi_action_get_action_name(actions,i,nullptr)).toLower();
        if (name==u"press" || name==u"click" || name==u"activate" || name==u"toggle" || name==u"open"
            || name==u"select" || name==u"jump" || name==u"check" || name==u"uncheck") {
            GError* error=nullptr;
            ok=atspi_action_do_action(actions,i,&error);
            if (error) {
                qWarning("AT-SPI action failed (%d): %s",error->code,error->message);
                g_error_free(error);
            }
            break;
        }
    }
    g_object_unref(actions);
    if (!ok) qWarning("AT-SPI did not activate control (%d actions)",count);
    return ok;
}
}
