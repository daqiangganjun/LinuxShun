    if (group==u"translate" || group==u"errors") {
        VERIFY(begin(u"translate"_s));
        if (group==u"errors") {
            setting(u"provider"_s,u"zhipu"_s);
            VERIFY(search(u"tr first"_s,{},u"setup"_s) && shot(u"key"_s));
            setting(u"endpoint"_s,u"http://127.0.0.1:1/v1"_s);
            setting(u"provider"_s,u"openai"_s);
            VERIFY(search(u"tr unreachable"_s,u"127.0.0.1"_s,u"setup"_s,6000) && shot(u"unreachable"_s));
            setting(u"endpoint"_s,endpoint+u"/v1"_s);
            VERIFY(show(u"tr stall-request"_s) && until([&]{return QFileInfo::exists(work+u"/blocked"_s);}));
            VERIFY(until([&]{return row({},u"error"_s)>=0;},14000) && shot(u"timeout"_s));
            return stop(id);
        }
        VERIFY(show(u"tr sample text"_s));
        VERIFY(until([&]{return row(u"Orbit"_s)>=0 && row(u"Orbit translation"_s)<0;}) && shot(u"stream"_s));
        QFile resume(work+u"/stream-read"_s);
        VERIFY(resume.open(QIODevice::WriteOnly));
        resume.close();
        VERIFY(until([&]{return row(u"Orbit translation"_s)>=0;}) && shot(u"tr"_s));
        if (QFileInfo::exists(host.dataDir(id)+u"/ecdict.sqlite"_s)) {
            VERIFY(search(u"dict apple"_s,u"苹果"_s) && shot(u"dict"_s));
            VERIFY(search(u"dict ありがとう"_s,u"thank"_s) && shot(u"japanese"_s));
            VERIFY(search(u"dict 中国"_s,u"China"_s) && shot(u"chinese"_s));
        } else VERIFY(search(u"dict apple"_s) && shot(u"dict"_s));
        VERIFY(search(u"aidict orbit"_s,u"Orbit translation"_s) && shot(u"aidict"_s));
        VERIFY(search(u"dictol apple"_s,u"Orbital dictionary fruit"_s) && shot(u"dictol"_s));
        VERIFY(show(u"tr cancel-request"_s) && until([&]{return QFileInfo::exists(work+u"/canceling"_s);}));
        VERIFY(search(u"tr replacement"_s,u"Orbit translation"_s));
        VERIFY(until([&]{return QFileInfo::exists(work+u"/disconnected"_s);}));
        app.hideLauncher();
        VERIFY(until(external) && send(u"primary"_s)==u"ok");
        waitMs(75);
        VERIFY(input(u"command-translate"_s));
        VERIFY(until([&]{return visible() && launcher->query()==u"tr selected words" && row(u"Orbit translation"_s)>=0;}));
        VERIFY(shot(u"selected"_s) && stop(id));
        return true;
    }
    if (group==u"paste") {
        VERIFY(begin(u"expander"_s));
        app.showPluginSettings(id);
        VERIFY(until([&]{
            auto* box=control(u"pluginControl-linuxshun.expander/instant"_s);
            auto* hint=control(u"pluginSettingHint-linuxshun.expander/instant"_s);
            return box && box->isVisible() && !box->isEnabled() && hint && hint->property("text").toString().contains(u"Wayland");
        }));
        setting(u"instant"_s,true);
        VERIFY(!host.pluginSettings(id).value(u"instant"_s).toBool() && shot(u"disabled"_s));
        app.m_settingsWindow->hide();
        VERIFY(send(u"grant"_s)==u"ok" && QMetaObject::invokeMethod(paste::settings(),"enable",Q_ARG(bool,true)));
        VERIFY(until([]{return paste::authorized();}) && until(external) && send(u"consume-0"_s)==u"ok");
        VERIFY(search(u"expander btw"_s,u"by the way"_s) && shot(u"expander"_s));
        VERIFY(enter(row(u"by the way"_s)) && until([&]{return send(u"inserted"_s)==u"by the way";}));
        VERIFY(shot(u"inserted"_s));
        setting(u"exclude"_s,u"org.linuxshun.source"_s);
        VERIFY(send(u"consume-0"_s)==u"ok" && search(u"expander btw"_s,u"by the way"_s));
        VERIFY(enter(row(u"by the way"_s)) && until(hidden));
        waitMs(350);
        VERIFY(send(u"inserted"_s).isEmpty() && stop(id));
        return true;
    }
    if (group==u"visual" || group==u"reader") {
        VERIFY(begin(u"translate"_s) && begin(u"capture"_s));
        VERIFY(until([&]{return qApp->property("overlayReady").toBool();},6000));
        const auto image=work+u"/host-words.png"_s;
        QImage paper(480,210,QImage::Format_RGB32);
        paper.fill(Qt::white);
        {
            QPainter painter(&paper);
            painter.setFont(QFont(u"Sans"_s,32));
            painter.drawText(paper.rect(),Qt::AlignCenter,u"LinuxShun 2026"_s);
        }
        VERIFY(paper.save(image));
        auto translated=[&]{return read(work+u"/translated"_s).count("screen");};
        auto log=[&]{return read(Settings::dataDir()+u"/plugins.log"_s);};
        auto finished=[&](int count){
            return until([&]{return translated()>=count && log().count("provider=openai")>=count && d.translatorCalls.isEmpty();},7500);
        };
        if (group==u"reader") {
            VERIFY(second({u"--read-text"_s,image}));
            VERIFY(until([&]{return log().contains("text read in");},7500));
            VERIFY(shot(u"words"_s));
            QProcess locate;
            locate.setProcessChannelMode(QProcess::ForwardedErrorChannel);
            locate.start(u"/usr/bin/python3"_s,{u"-B"_s,qEnvironmentVariable("GEOMETRY")+u"/geometry.py"_s,
                work+u"/kwin.log"_s,u"translate"_s});
            VERIFY(locate.waitForFinished(2000) && locate.exitCode()==0);
            const auto click=QString::fromUtf8(locate.readAllStandardOutput()).trimmed().section(u'\n',-1);
            VERIFY(click.startsWith(u"click-") && input(click));
            VERIFY(finished(1) && shot(u"translated"_s));
        } else {
            VERIFY(second({u"--pin"_s,image}));
            VERIFY(until([&]{app.prefetchTrayMenus();return menu(english ? u"Close all pins" : u"关闭全部贴图")!=nullptr;}));
            VERIFY(shot(u"pin"_s));
            VERIFY(input(u"context-720-450"_s) && shot(u"menu"_s));
            VERIFY(input(u"click-790-599"_s));
            VERIFY(finished(1) && shot(u"translated"_s));
            menu(english ? u"Close all pins" : u"关闭全部贴图")->trigger();
            VERIFY(until([&]{app.prefetchTrayMenus();return menu(english ? u"Close all pins" : u"关闭全部贴图")==nullptr;}));
            paper.fill(Qt::white);
            {
                QPainter painter(&paper);
                painter.setFont(QFont(u"Sans"_s,32));
                painter.drawText(paper.rect(),Qt::AlignCenter,u"Screen text 2026"_s);
            }
            VERIFY(paper.save(image) && second({u"--pin"_s,image}));
            VERIFY(until([&]{app.prefetchTrayMenus();return menu(english ? u"Close all pins" : u"关闭全部贴图")!=nullptr;}));
            VERIFY(shot(u"source"_s));
            host.notify(id,u"menu"_s,{{u"id"_s,u"translate"_s}},true);
            VERIFY(until([&]{return frame()>0;}) && input(u"text-region"_s));
            VERIFY(finished(2) && shot(u"screen"_s));
        }
        VERIFY(stop(id) && stop(u"linuxshun.translate"_s));
        return true;
    }
