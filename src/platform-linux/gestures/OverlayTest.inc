// 桌面起笔、轨迹与指针重合、屏幕边标记淡入淡出。两块屏按真机布局（缩放 1.75 与 1.25），动画放慢。
if (mode==u"overlay") {
    struct Backdrop : QRasterWindow {
        void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(QRect({},size()),QColor(40,40,40)); }
    };
    std::vector<std::unique_ptr<Backdrop>> desktops;
    for (auto* screen:QGuiApplication::screens()) {
        auto& window=desktops.emplace_back(std::make_unique<Backdrop>());
        using Shell=LayerShellQt::Window;
        auto* shell=Shell::get(window.get());
        window->setScreen(screen);
        shell->setScreen(screen);
        shell->setScope(u"desktop"_s);
        shell->setLayer(Shell::LayerBackground);
        shell->setAnchors(Shell::Anchors(Shell::AnchorLeft)|Shell::AnchorRight|Shell::AnchorTop|Shell::AnchorBottom);
        shell->setExclusiveZone(-1);
        shell->setKeyboardInteractivity(Shell::KeyboardInteractivityNone);
        window->show();
    }
    // 轨迹必须盖在面板层之上：两块屏的轨迹中段各压一块面板。
    for (auto* screen:QGuiApplication::screens()) {
        auto& window=desktops.emplace_back(std::make_unique<Backdrop>());
        using Shell=LayerShellQt::Window;
        auto* shell=Shell::get(window.get());
        window->setScreen(screen);
        shell->setScreen(screen);
        shell->setScope(u"dock"_s);
        shell->setLayer(Shell::LayerTop);
        shell->setAnchors(Shell::Anchors(Shell::AnchorLeft)|Shell::AnchorRight|Shell::AnchorTop);
        shell->setMargins({0,screen->size().height()/2,0,0});
        shell->setExclusiveZone(-1);
        shell->setDesiredSize({0,80});
        shell->setKeyboardInteractivity(Shell::KeyboardInteractivityNone);
        window->resize(screen->size().width(),80);
        window->show();
    }
    QList<QRect> screens;
    for (auto* screen:QGuiApplication::screens()) screens<<screen->geometry();
    std::ranges::sort(screens,{},&QRect::x);
    CHECK(screens.size()==2);
    qInfo()<<"Screens"<<screens;
    editor.showMinimized();
    settings.insert(u"hints"_s,false);
    settings.insert(u"volumeStep"_s,7);
    settings.insert(u"rules"_s,QString::fromUtf8(QJsonDocument(QJsonObject{{u"version"_s,2},{u"rules"_s,QJsonArray{
        QJsonObject{{u"on"_s,u"U"_s},{u"do"_s,u"screenshot"_s}},
        QJsonObject{{u"on"_s,u"edgewheel:left:up"_s},{u"do"_s,u"volumeup"_s}}}}}).toJson(QJsonDocument::Compact)));
    update();
    QTest::qWait(400);
    auto grabScreens=[&] {
        QString why;
        auto outputs=ws::capture::currentOutputs();
        if (!ws::capture::freeze(outputs,false,why)) { qWarning()<<why; outputs.clear(); }
        std::ranges::sort(outputs,{},[](const auto& o){return o.logical.x();});
        return outputs;
    };
    auto accent=[](QColor c){return c.blue()>110 && c.blue()-c.red()>60;};
    // 原地松开：按下先扣住，松开后按下和松开各补发一次，桌面菜单只弹一次。
    const QPoint spot=screens[0].topLeft()+QPoint(300,300);
    CHECK(move(spot.x(),spot.y()));
    int n=forwarded.size();
    CHECK(right(true));
    QTest::qWait(150);
    CHECK(forwarded.size()==n);
    CHECK(right(false) && wait([&]{return matches(n,down) && matches(n+1,up);}));
    QTest::qWait(100);
    CHECK(forwarded.size()==n+2);
    for (int index=0;index<2;++index) {
        const QRect screen=screens[index];
        // 偏离屏幕中心起笔：缩放类的偏差在横向也看得出。
        const int x=screen.center().x()+200,from=screen.center().y()+220;
        CHECK(move(x,from));
        n=forwarded.size();
        CHECK(right(true));
        QTest::qWait(40);
        int y=from;
        for (int i=0;i<10;++i) {
            y-=40;
            CHECK(put({input_event{{},EV_REL,REL_Y,-40},report}) && move(x,y));
        }
        // 覆盖层映射后等它画出来；动画放慢四倍，这时仍在入场动画的时长之内。
        CHECK(wait([&]{
            const auto outputs=grabScreens();
            if (outputs.size()!=2) return false;
            const auto& o=outputs[index];
            const int about=qRound((x-o.logical.x())*o.scale),row=qRound((from-60-o.logical.y())*o.scale);
            for (int px=about-qRound(150*o.scale);px<about+qRound(150*o.scale);++px)
                if (accent(o.image.pixelColor(px,row))) return true;
            return false;
        },2500));
        bool aligned=true;
        for (const auto* moment:{"early","late"}) {
            auto outputs=grabScreens();
            CHECK(outputs.size()==2);
            const auto& o=outputs[index];
            o.image.save(root+u"/screens/overlay%1-%2.png"_s.arg(index).arg(QString::fromLatin1(moment)));
            double worst=0;
            int top=o.image.height(),bottom=0,rows=0;
            for (int py=0;py<o.image.height();++py) {
                double sum=0;
                int count=0;
                const int about=qRound((x-o.logical.x())*o.scale);
                for (int px=about-qRound(150*o.scale);px<about+qRound(150*o.scale);++px)
                    if (accent(o.image.pixelColor(px,py))) { sum+=px; ++count; }
                if (!count) continue;
                top=std::min(top,py);
                bottom=py;
                ++rows;
                worst=std::max(worst,std::abs(o.logical.x()+(sum/count+.5)/o.scale-(x+.5)));
            }
            const double first=o.logical.y()+top/o.scale,last=o.logical.y()+(bottom+1)/o.scale;
            qInfo()<<"Trail"<<index<<moment<<"scale"<<o.scale<<"rows"<<rows<<"sideways"<<worst
                   <<"ends"<<first<<last<<"expected"<<y<<from;
            aligned&=rows>200 && worst<=1.0 && std::abs(first-(y-2))<=1.5 && std::abs(last-(from+2))<=1.5;
            QTest::qWait(900);
        }
        CHECK(aligned);
        const auto before=calls.count(u"screenshot"_s);
        CHECK(right(false) && wait([&]{return calls.count(u"screenshot"_s)==before+1;}));
        // 画过手势的按下和松开都不补发。
        CHECK(std::ranges::none_of(forwarded.mid(n),[](const input_event& e){return e.type==EV_KEY;}));
        QTest::qWait(150);
    }
    // 屏幕边标记：原地淡入淡出。快速离开再顶上时从当前透明度接着走。
    const QRect screen=screens[0];
    const int side=screen.center().y();
    auto levels=[&] {
        QList<int> seen;
        for (const auto& line : errors.split('\n'))
            if (const int at=line.indexOf("Mark opacity "); at>=0) seen<<line.mid(at+13).trimmed().toInt();
        return seen;
    };
    auto blue=[&] {
        const auto outputs=grabScreens();
        if (outputs.empty()) return -1;
        const QColor c=outputs.front().image.pixelColor(1,qRound(side*outputs.front().scale));
        return c.blue()-c.red();
    };
    // 移动量要经过替身鼠标，插件才会收到。顶住边缘继续推，和手一样。
    auto push=[&] { return move(screen.x()+40,side) && motion(-40,screen.x(),side) && motion(-9,screen.x(),side); };
    CHECK(push());
    CHECK(wait([&]{return !levels().isEmpty() && levels().last()==204;},1500));
    CHECK(wait([&]{return blue()>60;},5000)); // 合成器自己的淡入也随动画放慢
    // 顶着边滚一格：按设定的步长调默认输出（替身 pactl 从 40% 起）。
    auto pactl=[&] {
        QFile log(root+u"/pactl.log"_s);
        return log.open(QIODevice::ReadOnly) ? log.readAll() : QByteArray();
    };
    CHECK(put({input_event{{},EV_REL,REL_WHEEL,1},report}));
    CHECK(wait([&]{return pactl().contains("set-sink-volume @DEFAULT_SINK@ 47%\n");},1500));
    CHECK(pactl().contains("set-sink-mute @DEFAULT_SINK@ 0\n"));
    const auto rising=levels();
    CHECK(rising.size()>=4 && rising.first()<100 && std::ranges::is_sorted(rising));
    CHECK(motion(200,screen.x()+200,side));
    CHECK(wait([&]{return levels().last()<170;},400));
    CHECK(motion(-200,screen.x(),side) && motion(-9,screen.x(),side));
    CHECK(wait([&]{return levels().last()==204;},1500));
    CHECK(motion(200,screen.x()+200,side));
    CHECK(wait([&]{return levels().last()==0;},1500));
    CHECK(wait([&]{return blue()<20;},5000));
    const auto all=levels();
    int jump=0;
    for (int i=1;i<all.size();++i) jump=std::max(jump,std::abs(all[i]-all[i-1]));
    qInfo()<<"Edge mark opacity"<<all<<"largest step"<<jump;
    CHECK(jump<=80);
    qInfo()<<"Verified desktop strokes, trail position and the edge mark";
    return 0;
}
