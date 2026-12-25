    if (group==u"storage") {
        VERIFY(begin(u"archive"_s));
        VERIFY(search(u"zip orbit-note"_s,u"orbit-note"_s,{},7500) && shot(u"archive"_s));
        VERIFY(stop(id));
        VERIFY(begin(u"semantic"_s));
        VERIFY(search(u"? orbit"_s,{},u"start"_s) && enter(row({},u"start"_s)));
        VERIFY(until([&]{return QFileInfo::exists(work+u"/embedded"_s);},7000));
        VERIFY(search(u"? orbit research"_s,u"notes.txt"_s,{},8000) && QFileInfo::exists(work+u"/embedded"_s) && shot(u"semantic"_s));
        VERIFY(stop(id));
        return true;
    }
    if (group==u"cloud") {
        VERIFY(app.m_backup->setProperty("ordinaryOnly",true));
        VERIFY(begin(u"cloudbackup"_s));
        VERIFY(search(u"cloud "_s,{},u"status:webdav"_s));
        VERIFY(enter(row({},u"status:webdav"_s)));
        if (!until([&]{return QFileInfo(work+u"/upload"_s).size()>0;},7000)) {
            shot(u"failure"_s);
            const int status=row({},u"status:webdav"_s);
            if (status>=0) qWarning()<<"Backup failure"<<results->at(status)->plugin->subtitle;
            return false;
        }
        VERIFY(read(work+u"/upload"_s).startsWith("PK"));
        VERIFY(shot(u"cloud"_s) && stop(id));
        return true;
    }
    if (group==u"media") {
        VERIFY(begin(u"mic-feedback"_s) && search(u"mic "_s,{},u"preview"_s));
        VERIFY(enter(row({},u"preview"_s)));
        waitMs(300);
        VERIFY(shot(u"mic"_s) && stop(id));
        VERIFY(begin(u"models"_s) && search(u"model "_s+work+u"/owned/cube.fbx"_s,{},u"path"_s));
        VERIFY(enter(row({},u"path"_s)));
        waitMs(680);
        VERIFY(shot(u"model"_s) && stop(id));
        const auto dir=work+u"/pictures"_s;
        VERIFY(QDir().mkpath(dir));
        QImage scan(640,180,QImage::Format_RGB32);
        scan.fill(Qt::white);
        {
            QPainter text(&scan);
            text.setFont(QFont(u"Sans"_s,42));
            text.drawText(scan.rect(),Qt::AlignCenter,u"SCREEN 2026"_s);
        }
        VERIFY(scan.save(dir+u"/letter.png"_s));
        const auto data=host.dataDir(u"linuxshun.ocr-search"_s);
        VERIFY(QDir().mkpath(data));
        QSettings options(data+u"/ocr-search.ini"_s,QSettings::IniFormat);
        options.setValue(u"folders"_s,QStringList{dir});
        options.setValue(u"autoUpdate"_s,true);
        options.sync();
        VERIFY(begin(u"ocr-search"_s) && search(u"ocr "_s));
        waitMs(1200);
        VERIFY(search(u"ocr 2026"_s,u"letter.png"_s,{},5500) && shot(u"ocr-result"_s));
        app.m_settingsEditor->plugins()->showSettings(id);
        waitMs(650);
        VERIFY(shot(u"ocr"_s) && stop(id));
        return true;
    }
    if (group==u"secrets") {
        // 密码服务一直锁着：后台没有弹过窗，由用户在插件页点解锁，同步随后自己启动。
        auto* secrets=credentials::Monitor::instance();
        VERIFY(begin(u"sync"_s) && until([&]{return secrets->locked();}) && search(u"sync "_s,{},u"problem"_s) && shot(u"sync-locked"_s));
        VERIFY(!read(work+u"/secrets.log"_s).contains("Prompt.Prompt"));
        app.hideLauncher();
        VERIFY(gallery());
        app.m_backup->probeWallet();
        VERIFY(until([&]{return !app.m_backup->walletProblem().isEmpty();}));
        auto place=[&](const QString& page,const QString& title,const QString& button) {
            return QMetaObject::invokeMethod(app.m_settingsWindow,"showSetting",Q_ARG(QVariant,page),Q_ARG(QVariant,0),Q_ARG(QVariant,title))
                && until([&]{auto* item=control(button); return item && item->isVisible() && item->isEnabled();});
        };
        VERIFY(place(u"general"_s,english ? u"Back up ordinary settings only for this session"_s : u"本次会话只备份普通设置"_s,u"backupUnlock"_s));
        waitMs(700);
        VERIFY(shot(u"backup-locked"_s));
        VERIFY(place(u"plugins"_s,english ? u"Saved passwords and keys"_s : u"保存的密码和密钥"_s,u"secretsUnlock"_s));
        waitMs(700);
        VERIFY(shot(u"plugins-locked"_s));
        VERIFY(QMetaObject::invokeMethod(control(u"secretsUnlock"_s),"clicked"));
        VERIFY(until([&]{return !secrets->busy() && secrets->problem().isEmpty() && app.m_backup->walletProblem().isEmpty();}));
        VERIFY(read(work+u"/secrets.log"_s).count("Prompt.Prompt")==1);
        app.m_settingsWindow->hide();
        VERIFY(search(u"sync "_s,{},u"invite"_s));
        VERIFY(shot(u"sync"_s) && stop(id));
        return true;
    }
    if (group==u"network") {
        VERIFY(begin(u"localmodel"_s) && search(u"llm "_s,{},u"status"_s));
        const int port=host.pluginSettings(id).value(u"port"_s).toInt();
        auto openPort=[&] {
            QTcpSocket socket;
            socket.connectToHost(QHostAddress::LocalHost,quint16(port));
            return socket.waitForConnected(50);
        };
        VERIFY(port>=1024 && until(openPort) && shot(u"localmodel"_s));
        VERIFY(stop(id) && !openPort());
        VERIFY(begin(u"localsend"_s) && search(u"ls "_s));
        VERIFY(shot(u"localsend"_s));
        app.hideLauncher();
        VERIFY(until(external) && send(u"sample transfer"_s)==u"ok" && until([&]{return !store->clips().empty();}));
        app.showClipboard();
        VERIFY(until(shown));
        clip->trigger(0,Clipboard::SendLan);
        VERIFY(until([&]{return visible() && row(u"sample transfer"_s)>=0;}) && shot(u"clipboard-send"_s) && stop(id));
        VERIFY(begin(u"sync"_s) && search(u"sync "_s,{},u"invite"_s));
        VERIFY(shot(u"sync"_s));
        const auto before=store->clips().size();
        VERIFY(enter(row({},u"invite"_s)) && until(hidden));
        VERIFY(until([&]{return send(u"read"_s).size()>32;}));
        waitMs(250);
        VERIFY(store->clips().size()==before);
        VERIFY(stop(id));
        return true;
    }
    if (group==u"capture") {
        VERIFY(begin(u"capture"_s));
        VERIFY(until([&]{return qApp->property("overlayReady").toBool();},6000));
        VERIFY(search(u"cap "_s,{},u"record"_s) && row({},u"present"_s)>=0 && shot(u"commands"_s));
        app.hideLauncher();
        VERIFY(until(external));
        VERIFY(input(u"capture"_s) && until([&]{return frame()>0;}));
        VERIFY(input(u"region"_s) && shot(u"capture"_s) && input(u"enter"_s));
        VERIFY(until([&]{return !store->clips().empty() && store->clips().front().screenshot;}));
        VERIFY(stop(id));
        return true;
    }
