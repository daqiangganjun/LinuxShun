if (mode.startsWith(u"installed-")) {
    const auto prefix=root+u"/prefix"_s;
    const auto profile=root+u"/profile"_s;
    const auto exe=prefix+u"/bin/linuxshun"_s;
    const auto data=profile+u"/plugins/linuxshun.gestures.data"_s;
    const auto flow=mode.mid(10);
    const bool toolbar=flow==u"toolbar", capture=flow==u"capture";
    const auto words=toolbar ? u"Toolbar sample in orbit"_s : u"Gesture sample in orbit"_s;
    const auto endpoint=qEnvironmentVariable("LINUXSHUN_TEST_SERVICE");
    CHECK(endpoint.startsWith(u"http://127.0.0.1:") && qgetenv("LINUXSHUN_NO_LAN")=="1");
    auto read=[](QString path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    auto events=[&]{return read(profile+u"/plugins.log"_s);};
    auto picture=[&](const QString& name){
        QTest::qWait(220);
        QString why;
        auto outputs=ws::capture::currentOutputs();
        if (outputs.size()!=1 || !ws::capture::freeze(outputs,false,why)) return QImage();
        auto frame=outputs.front().image;
        if (!frame.save(root+u"/screens/gesture-"_s+flow+u'-'+name+u".png"_s)) return QImage();
        return frame;
    };
    auto rule=[](QString on,QString action) {return QJsonObject{{u"on"_s,on},{u"do"_s,action}};};
    QJsonArray rules{rule(u"R"_s,capture?u"screenshot"_s:u"translate"_s),rule(u"L"_s,capture?u"pin"_s:u"search"_s)};
    if (toolbar) {
        rules.append(rule(u"bar:1"_s,u"translate"_s));
        rules.append(rule(u"bar:2"_s,u"qrcode"_s));
    }
    QSettings ini(profile+u"/linuxshun/linuxshun.ini"_s,QSettings::IniFormat);
    ini.setValue(u"Launcher/ExplorerMenu"_s,false);
    ini.setValue(u"Launcher/UriProtocol"_s,false);
    ini.setValue(u"Appearance/Language"_s,QLocale().language()==QLocale::Chinese?u"zh"_s:u"en"_s);
    ini.setValue(u"Index/Scope"_s,u"folders"_s);
    ini.setValue(u"Index/Folders"_s,root+u"/owned"_s);
    ini.setValue(u"Update/Automatic"_s,false);
    ini.setValue(u"Clipboard/Enabled"_s,true);
    ini.setValue(u"Clipboard/Screenshots"_s,u"all"_s);
    for (auto id : {u"capture"_s,u"gestures"_s,u"translate"_s}) {
        auto manifest=QJsonDocument::fromJson(read(prefix+u"/share/linuxshun/plugins/linuxshun."_s+id+u"/plugin.json"_s)).object();
        QStringList permissions;
        for (auto v:manifest.value(u"permissions").toArray())
            permissions.append(v.isString()?v.toString():v.toObject().keys().value(0));
        ini.setValue(u"Plugin.linuxshun."_s+id+u"/Enabled"_s,true);
        ini.setValue(u"Plugin.linuxshun."_s+id+u"/Confirmed"_s,permissions);
    }
    ini.setValue(u"Plugin.linuxshun.translate/Setting.provider"_s,u"openai"_s);
    ini.setValue(u"Plugin.linuxshun.translate/Setting.model"_s,u"fixture"_s);
    ini.setValue(u"Plugin.linuxshun.translate/Setting.endpoint"_s,endpoint+u"/v1"_s);
    ini.setValue(u"Plugin.linuxshun.gestures/Setting.mouse"_s,u"fixture"_s);
    ini.setValue(u"Plugin.linuxshun.gestures/Setting.bar"_s,toolbar);
    ini.setValue(u"Plugin.linuxshun.gestures/Setting.keyboard"_s,true);
    ini.setValue(u"Plugin.linuxshun.gestures/Setting.rules"_s,QString::fromUtf8(QJsonDocument(
        QJsonObject{{u"version"_s,2},{u"rules"_s,rules}}).toJson(QJsonDocument::Compact)));
    ini.sync();
    CHECK(ini.status()==QSettings::NoError);
    if (capture) editor.setStyleSheet(u"background: #16706d; color: white; font-size: 22pt"_s);
    editor.setPlainText(words);
    devices.publish(true);
    const bool deny=flow==u"translate";
    portal.granted=!deny;
    portal.type=3; // 主程序的统一授权
    const auto token=profile+u"/input-token"_s;
    if (!deny) {
        QFile file(token);
        CHECK(QDir().mkpath(profile) && file.open(QIODevice::WriteOnly)
            && file.setPermissions(QFile::ReadOwner|QFile::WriteOwner) && file.write("synthetic-0")==11);
    }
    QProcess host;
    host.setProcessChannelMode(QProcess::ForwardedChannels);
    host.start(exe,{u"--profile"_s,profile,u"--background"_s});
    auto stop=qScopeGuard([&]{
        if (host.state()!=QProcess::NotRunning) {
            host.terminate();
            if (!host.waitForFinished(3000)) { host.kill();host.waitForFinished(1000); }
        }
        close(fd);close(out);
    });
    CHECK(host.waitForStarted() && wait([&]{return acquired && devices.checks>0 && editor.isActiveWindow();},7500));
    CHECK(wait([&]{return events().contains("Capture overlay prepared");},5000));
    CHECK(events().contains("linuxshun.gestures/LinuxShunGestures"));
    // 授权只由主程序持有：有凭据时静默恢复，没有时启动绝不弹授权窗口。
    if (deny) {
        QTest::qWait(800);
        CHECK(!portal.attempts && !portal.active && !QFile::exists(token));
    } else {
        CHECK(wait([&]{return portal.active && portal.resumed;}));
    }
    CHECK(portal.attempts<=1 && !QFile::exists(data+u"/gestures.restore"_s) && !QFile::exists(data+u"/pointer.restore"_s));
    constexpr input_event report{{},EV_SYN,SYN_REPORT,0};
    auto send=[&](int type,int code,int value,bool forwardedEvent=false) {
        auto n=forwarded.size();
        input_event batch[]={{{},uint16_t(type),uint16_t(code),value},report};
        if (write(fd,batch,sizeof batch)!=sizeof batch) return false;
        if (forwardedEvent && !wait([&]{return forwarded.size()>n && forwarded.last().code==code && forwarded.last().value==value;},600))
            return false;
        QTest::qWait(60);
        return true;
    };
    auto move=[&](int x,int y){driver.at(x,y);QTest::qWait(70);};
    auto draw=[&](bool right){
        if (!wait([&]{return editor.isActiveWindow() && acquired;})) return false;
        const int dx=right?1:-1;
        const int x=right?400:800;
        move(x,330);
        if (!send(EV_KEY,BTN_RIGHT,1)) return false;
        for(int i=1;i<=4;++i) {
            if (!send(EV_REL,REL_X,dx*42,true)) return false;
            move(x+i*100*dx,330);
        }
        return send(EV_KEY,BTN_RIGHT,0);
    };
    auto select=[&](QString text) {
        if (!wait([&]{return editor.isActiveWindow();})) return false;
        move(380,405);
        if (!send(EV_KEY,BTN_LEFT,1,true) || !send(EV_REL,REL_X,110,true)) return false;
        move(560,405);
        qApp->clipboard()->setText(text,QClipboard::Selection);
        QTest::qWait(100);
        return send(EV_KEY,BTN_LEFT,0,true);
    };
    auto pressAt=[&](int x,int y) {
        move(x,y);
        // 真实点击先经过手势助手再到 KWin。只发给 KWin 会被当作键盘活动，工具条随即收起。
        for (int down : {1,0}) {
            const auto n=forwarded.size();
            const input_event batch[]={{{},EV_KEY,BTN_LEFT,down},report};
            if (write(fd,batch,sizeof batch)!=sizeof batch || !wait([&]{return forwarded.size()>n;},600))
                qWarning()<<"Click was not forwarded"<<x<<y<<down;
            device.button(down);
            QTest::qWait(45);
        }
    };
    // 上边框画出来才算显示，此前的点击会落到下面的编辑窗口。
    auto barDrawn=[&](const QString& name) {
        return wait([&]{const auto shown=picture(name);return !shown.isNull() && shown.pixelColor(560,421).lightness()<230;},6000);
    };
    if (capture) {
        CHECK(draw(true) && wait([&]{return events().contains("Capture presented");}));
        device.move(315,275);device.button(true);device.move(552,390);device.move(815,555);device.button(false);
        CHECK(!picture(u"overlay"_s).isNull());
        device.key(KEY_ENTER);
        CHECK(wait([]{return qApp->clipboard()->mimeData()->hasImage();},4000));
        const auto copied=qApp->clipboard()->image();
        CHECK(copied.width()>=490 && copied.width()<=510 && copied.pixelColor(75,70).green()>80);
        int trail=0;
        for(int x=100;x<400;++x) for(int y=46;y<=64;++y) {
            const auto color=copied.pixelColor(x,y);
            if (color.blue()>150 && color.blue()-color.red()>100) ++trail;
        }
        if (trail) qWarning()<<"Captured gesture trail pixels"<<trail;
        CHECK(!trail);
        editor.setStyleSheet(u"background: #703015; color: white; font-size: 22pt"_s);
        CHECK(draw(false));
        int teal=0;
        // 贴图画出来再数，范围不变。
        CHECK(wait([&]{
            const auto pin=picture(u"pin"_s);
            teal=0;
            for (int y=0;y<pin.height();y+=4) for(int x=0;x<pin.width();x+=4) {
                const auto color=pin.pixelColor(x,y);
                if (color.green()-color.red()>60 && color.blue()-color.red()>60) ++teal;
            }
            return teal>7000 && teal<10500;
        }));
        device.key(KEY_ESC);
    } else {
        CHECK(select(words));
        if (toolbar) {
            CHECK(barDrawn(u"bar"_s));
            pressAt(509,442);
        } else CHECK(draw(true));
        CHECK(wait([&]{return read(root+u"/requested"_s).contains(words.toUtf8()) && events().contains("provider=openai");},4500));
        CHECK(events().contains("linuxshun.translate/LinuxShunTranslate"));
        CHECK(!picture(u"translation"_s).isNull());
        pressAt(toolbar?604:870,toolbar?485:375);
        CHECK(wait([]{return qApp->clipboard()->text()==u"Orbit translation";}));
        if (toolbar) {
            const auto payload=u"QR test 2026"_s;
            CHECK(select(payload));
            CHECK(barDrawn(u"bar-qr"_s));
            pressAt(606,442);
            // 窗口画出二维码后再点，负载高时固定等待会点到窗口出现之前。
            CHECK(wait([&]{const auto shown=picture(u"qr"_s);return !shown.isNull() && shown.pixelColor(628,495).lightness()<60;}));
            pressAt(681,556);
            CHECK(wait([]{return qApp->clipboard()->mimeData()->hasImage();}));
            const auto image=qApp->clipboard()->image();
            auto qr=gestures::qrCode(payload.toStdString());
            CHECK(qr && image.width()==image.height());
            const int step=image.width()/(qr->size+8);
            CHECK(step>0);
            for(int y=0;y<qr->size;++y) for(int x=0;x<qr->size;++x)
                CHECK((image.pixelColor((x+4)*step+step/2,(y+4)*step+step/2).lightness()<128)==qr->dark(x,y));
        } else {
            CHECK(draw(false) && wait([&]{return !editor.isActiveWindow();}));
            const auto search=picture(u"search"_s);
            CHECK(!search.isNull() && search.pixelColor(620,185).lightness()>100);
            device.key(KEY_ESC);
            CHECK(wait([&]{return editor.isActiveWindow();}));
        }
    }
    host.terminate();
    CHECK(wait([&]{return host.state()==QProcess::NotRunning && !acquired;},4000));
    CHECK(host.exitStatus()==QProcess::NormalExit && host.exitCode()==0);
    qInfo()<<"Verified installed gesture route"<<flow;
    return 0;
}
