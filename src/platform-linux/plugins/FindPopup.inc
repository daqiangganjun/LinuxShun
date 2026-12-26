using namespace ws::plugins;
namespace {
std::wstring initial;
QRect box(RECT r) { return {int(r.left),int(r.top),int(r.right-r.left),int(r.bottom-r.top)}; }
RECT edges(QRect r) { return {r.x(),r.y(),r.x()+r.width(),r.y()+r.height()}; }
PopupLayout layout(const PopupSnapshot& s)
{
    return computePopupLayout(s.look,s.dpi,s.mode,s.scanning,s.query,s.targets,s.matches,s.selectedRow);
}
void paint(QPainter& p,const PopupSnapshot& state,const PopupLayout& l,const QString& problem={})
{
    const auto lang=state.look.lang;
    const auto c=resolveColors(state.look);
    const auto color=[](auto argb){return QColor::fromRgba(argb);};
    const auto unit=[&](int v){return qRound(v*state.look.uiScale*state.dpi/96.);};
    auto fill=[&](QRect r,auto brush,int round) {
        p.setPen(Qt::NoPen);
        p.setBrush(brush);
        int radius=state.look.rounded ? unit(round) : 0;
        p.drawRoundedRect(r,radius,radius);
    };
    auto label=[&](QRect rect,QString text,auto ink,int size,Qt::Alignment alignment=Qt::AlignCenter) {
        auto font=fontAt(unit(size));
        if (!state.look.fontFamily.empty()) font.setFamily(QString::fromStdWString(state.look.fontFamily));
        p.setFont(font);
        p.setPen(ink);
        p.drawText(rect,alignment,p.fontMetrics().elidedText(text,Qt::ElideRight,rect.width()));
    };
    p.setRenderHint(QPainter::Antialiasing);
    // 与主程序窗口相同的 8 像素圆角和 1 像素细边。
    fill({0,0,l.width,l.height},color(c.edge),8);
    fill({1,1,l.width-2,l.height-2},color(c.bg),7);
    fill(box(l.modePillRect),color(c.accentFill),6);
    label(box(l.modePillRect),QString::fromWCharArray(modePillLabel(state.mode,lang)),color(c.accentText),12);
    const auto query=QString::fromStdWString(state.query);
    auto edit=box(l.editRect);
    label(edit,query.isEmpty()?QString::fromWCharArray(searchBannerHint(state.mode,lang)):query,
          color(query.isEmpty()?c.faint:c.text),14,Qt::AlignLeft|Qt::AlignVCenter);
    if (!query.isEmpty()) label(box(l.clearBtnRect),QStringLiteral("×"),color(c.subtext),17);
    label(box(l.countRect),QString::fromStdWString(l.countText),color(c.subtext),12);
    p.fillRect(1,l.headerH,l.width-2,1,color(c.divider));
    for (auto& chip:l.chips) {
        bool active=chip.filter==state.filter;
        fill(box(chip.rect),color(active?c.accentFill:c.tagFill),10);
        label(box(chip.rect),QString::fromStdWString(chip.text),color(active?c.accentText:c.text),12);
    }
    const int last=std::min<int>(state.matches.size(),state.scrollTop+kMaxVisibleRows);
    for (int i=state.scrollTop;i<last;++i) {
        auto& m=state.matches[i];
        auto& t=state.targets[m.targetIndex];
        QRect row(unit(6),l.listAreaRect.top+l.listPadV+(i-state.scrollTop)*l.rowH,l.width-unit(12),l.rowH);
        if (i==state.selectedRow || i==state.hoverRow) fill(row,color(c.hover),6);
        if (i==state.selectedRow) fill(row.adjusted(0,unit(7),-row.width()+unit(3),-unit(7)),color(c.accent),2);
        const auto ink=color(t.enabled?c.text:c.faint);
        auto type=QString::fromWCharArray(kindLabel(t.kind,lang));
        if (t.hasToggle) type+=t.checked?QStringLiteral(" · On"):QStringLiteral(" · Off");
        label(row.adjusted(0,0,-unit(38),0),type,color(c.subtext),12,Qt::AlignRight|Qt::AlignVCenter);
        QRect number(row.right()-unit(28),row.center().y()-unit(10),unit(21),unit(20));
        fill(number,color(c.tagFill),5);
        label(number,QString::number(i-state.scrollTop+1),color(c.subtext),11);
        QRect text=row.adjusted(unit(14),0,-unit(150),0);
        label(text,QString::fromStdWString(t.name),ink,14,Qt::AlignLeft|Qt::AlignVCenter);
        p.save();
        p.setClipRect(text);
        for (auto span:m.nameSpans) {
            auto left=p.fontMetrics().horizontalAdvance(QString::fromStdWString(t.name.substr(0,span.start)));
            label(text.adjusted(left,0,0,0),QString::fromStdWString(t.name.substr(span.start,span.length)),color(c.accent),14,Qt::AlignLeft|Qt::AlignVCenter);
        }
        p.restore();
    }
    if (state.matches.empty())
        label(box(l.listAreaRect).adjusted(8,0,-8,0),!problem.isEmpty()?problem:state.scanning ?
              QString::fromStdWString(l.countText):lang==Lang::Zh?QStringLiteral("没有匹配的控件"):QStringLiteral("No matching controls"),color(c.subtext),13);
    p.fillRect(1,l.footerRect.top,l.width-2,1,color(c.divider));
    auto hint=problem.isEmpty()?QString::fromWCharArray(footerHintFor(lang,state.mode,state.targets,state.matches,state.selectedRow)):problem;
    label(box(l.footerRect).adjusted(6,0,-6,0),hint,color(c.subtext),12);
}
}
void setInitialQuery(const std::string& text) { initial=QString::fromStdString(text).toStdWString(); }
RenderedImage renderPopupSnapshot(const PopupSnapshot& snap)
{
    auto l=layout(snap);
    QImage image(l.width,l.height,QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    paint(p,snap,l);
    p.end();
    RenderedImage result;
    result.width=l.width;
    result.height=l.height;
    result.bgra.assign(image.constBits(),image.constBits()+image.sizeInBytes());
    result.modePillRect=l.modePillRect;
    result.editRect=l.editRect;
    for (auto& chip:l.chips) result.chipRects.push_back(chip.rect);
    return result;
}

struct PopupController::Impl : QObject {
    PopupSnapshot view;
    Access scan;
    PopupLayout metrics;
    std::unique_ptr<Layer> panel, mark;
    std::optional<WindowInfo> target; // 打开时及最近一次变化后的状态
    QTimer preview;
    QString issue;
    QRect position;
    quint64 generation=0;
    int attempts=0;
    Impl()
    {
        preview.setSingleShot(true);
        connect(&preview,&QTimer::timeout,this,&Impl::highlight);
    }
    bool zh() const { return view.look.lang==Lang::Zh; }
    void dismiss()
    {
        ++generation;
        preview.stop();
        mark.reset();
        if (panel) panel.release()->deleteLater();
        scan={};
        view.targets.clear();
        view.matches.clear();
        disconnect(&windows(),nullptr,this,nullptr);
        target.reset();
    }
    void refresh(bool rematch)
    {
        if (!panel) return;
        if (rematch) {
            view.matches=filterTargets(view.targets,view.query,view.filter);
            view.selectedRow=0;
            view.scrollTop=0;
        }
        view.selectedRow=std::clamp(view.selectedRow,0,std::max(0,int(view.matches.size())-1));
        view.scrollTop=std::clamp(view.scrollTop,std::max(0,view.selectedRow-7),view.selectedRow);
        metrics=layout(view);
        auto work=panel->screen()->availableGeometry();
        auto frame=target?target->frame:work;
        const auto rect=computePopupRect(Mode::Window,{},edges(frame),edges(work),metrics.width,metrics.height);
        position=box(rect);
        panel->place(position);
        issue=scan.problem;
        mark.reset();
        preview.stop();
        attempts=0;
        if (!view.matches.empty()) preview.start(45);
    }
    void highlight()
    {
        if (!panel || !target || view.matches.empty() || !here(*target)) return;
        auto selected=view.matches[view.selectedRow].targetIndex;
        if (attempts++==0) scan.prepare(selected);
        if (!view.look.highlight) return;
        QRect client=target->client;
        if (client.isEmpty()) client=target->frame;
        auto bounds=scan.bounds(selected,client,target->app);
        auto* screen=panel->screen();
        bounds=bounds.intersected(screen->geometry());
        if (bounds.isEmpty()) {
            if (attempts<4) { preview.start(140); return; }
            issue=zh()?QStringLiteral("应用未提供有效坐标，无法高亮"):QStringLiteral("No valid coordinates for highlighting");
            panel->update();
            return;
        }
        if (position.intersects(bounds)) {
            auto below=position, above=position;
            below.moveTop(bounds.bottom()+8);
            above.moveBottom(bounds.top()-8);
            const auto work=screen->availableGeometry();
            if (work.contains(below)) panel->place(below);
            else if (work.contains(above)) panel->place(above);
        }
        auto tint=QColor::fromRgba(resolveColors(view.look).accent);
        mark=std::make_unique<Layer>(screen,false);
        mark->draw=[tint,bounds](QPainter& p){
            p.setPen(QPen(tint,2));
            p.drawRoundedRect(QRect(QPoint(),bounds.size()).adjusted(1,1,-1,-1),4,4);
        };
        mark->place(bounds);
    }
    void activate(bool secondary=false)
    {
        if (view.matches.empty() || !target) return;
        auto index=view.matches[view.selectedRow].targetIndex;
        if (!here(*target) || !scan.activate(index,actionFor(view.targets[index].kind,secondary))) {
            issue=zh()?QStringLiteral("控件不可用或拒绝了辅助功能操作，请重新定位"):QStringLiteral("Control unavailable or action refused. Scan again");
            panel->update();
            return;
        }
        if (target) windows().request(target->id,ws::desktop::WindowList::Action::Activate);
        dismiss();
    }
    void open(HWND root)
    {
        dismiss();
        view.query=std::exchange(initial,{});
        view.filter=Filter::All;
        target=windowOf(root);
        auto* s=target?qGuiApp->screenAt(target->frame.center()):nullptr;
        panel=std::make_unique<Layer>(s?s:qGuiApp->primaryScreen(),true,true);
        panel->installEventFilter(this);
        panel->shadowRadius=view.look.rounded?8:0;
        panel->draw=[this](QPainter& p) { paint(p,view,metrics,issue); };
        view.scanning=true;
        refresh(true);
        if (target) connect(&windows(),&ws::desktop::WindowList::changed,this,&Impl::follow);
        QTimer::singleShot(0,this,[this,round=generation] {
            if (generation!=round) return;
            scan.scan(target?target->pid:0,target?target->title:QString(),zh());
            view.scanning=false;
            view.targets=scan.targets;
            refresh(true);
        });
    }
    void follow()
    {
        if (!target) return;
        const auto now=windows().window(target->id);
        if (!now || (now->flags & WindowInfo::Minimized)!=(target->flags & WindowInfo::Minimized)) return dismiss();
        const bool moved=now->frame!=target->frame || now->client!=target->client;
        target=now;
        if (moved) refresh(false);
    }
    bool eventFilter(QObject* watched,QEvent* ev) override
    {
        if (watched!=panel.get()) return false;
        if (ev->type()==QEvent::KeyPress) {
            auto* key=static_cast<QKeyEvent*>(ev);
            const bool ctrl=key->modifiers().testFlag(Qt::ControlModifier);
            const int k=key->key();
            if (k==Qt::Key_Escape) dismiss();
            else if (k==Qt::Key_Return || k==Qt::Key_Enter) activate(ctrl);
            else if (k==Qt::Key_Down || k==Qt::Key_Up || k==Qt::Key_PageDown || k==Qt::Key_PageUp) {
                view.selectedRow+=k==Qt::Key_Down?1:k==Qt::Key_Up?-1:k==Qt::Key_PageDown?8:-8;
                refresh(false);
            } else if (k==Qt::Key_Tab || k==Qt::Key_Backtab) {
                auto& chips=metrics.chips;
                if (chips.empty()) return true;
                const auto current=std::ranges::find(chips,view.filter,&ChipHit::filter)-chips.begin();
                view.filter=chips[(current+(k==Qt::Key_Tab?1:chips.size()-1))%chips.size()].filter;
                refresh(true);
            } else if (key->modifiers().testFlag(Qt::AltModifier) && k>=Qt::Key_1 && k<=Qt::Key_8) {
                const auto row=view.scrollTop+k-Qt::Key_1;
                if (row<int(view.matches.size())) { view.selectedRow=row; activate(); }
            } else {
                if (k==Qt::Key_Backspace && !view.query.empty()) view.query.pop_back();
                else if (ctrl && k==Qt::Key_V) view.query+=qGuiApp->clipboard()->text().left(200).toStdWString();
                else if (!ctrl && !key->text().isEmpty() && key->text()[0].isPrint()) view.query+=key->text().toStdWString();
                refresh(true);
            }
            return true;
        }
        if (ev->type()==QEvent::InputMethod) {
            view.query+=static_cast<QInputMethodEvent*>(ev)->commitString().toStdWString();
            refresh(true);
            return true;
        }
        if (ev->type()==QEvent::InputMethodQuery) {
            auto* query=static_cast<QInputMethodQueryEvent*>(ev);
            query->setValue(Qt::ImEnabled,true);
            query->setValue(Qt::ImCursorRectangle,box(metrics.editRect));
            return true;
        }
        if (ev->type()==QEvent::Wheel) {
            view.selectedRow+=static_cast<QWheelEvent*>(ev)->angleDelta().y()<0?1:-1;
            refresh(false);
            return true;
        }
        if (ev->type()==QEvent::MouseButtonRelease || ev->type()==QEvent::MouseMove) {
            const auto pos=static_cast<QMouseEvent*>(ev)->position().toPoint();
            bool click=ev->type()==QEvent::MouseButtonRelease;
            if (click && box(metrics.clearBtnRect).contains(pos)) { view.query.clear(); refresh(true); return true; }
            for (const auto& chip:metrics.chips) if (click && box(chip.rect).contains(pos)) {
                view.filter=chip.filter; refresh(true); return true;
            }
            const int y=pos.y()-metrics.listAreaRect.top-metrics.listPadV;
            const auto row=view.scrollTop+y/metrics.rowH;
            if (y>=0 && row<int(view.matches.size()) && box(metrics.listAreaRect).contains(pos)) {
                if (row!=view.selectedRow) { view.selectedRow=row; refresh(false); }
                if (click) activate();
            }
        }
        return false;
    }
};

PopupController::PopupController(Callbacks):m_impl(std::make_unique<Impl>()) {}
PopupController::~PopupController()=default;
void PopupController::setLook(Look look) { m_impl->view.look=std::move(look); m_impl->refresh(false); }
void PopupController::openForWindow(HWND root,HWND) { m_impl->open(root); }
void PopupController::dismiss() { m_impl->dismiss(); }
