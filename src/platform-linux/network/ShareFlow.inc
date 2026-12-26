// 在隔离会话里走一遍网络共享。shares：添加、登录、扫描、内容、打开。shares-away：离线、恢复、移除。
// shares-keep、shares-again：重启后的登录和下载打开。shares-missing：没有 libsmbclient。
// 由 share-session.sh 启动。SHARE_SMB、SHARE_DAV 为端口，SHARE_USER、SHARE_PASSWORD 为服务器上的账户。
if (mode.startsWith("shares")) {
    const auto smb=u"127.0.0.1:"_s+qEnvironmentVariable("SHARE_SMB"), dav=qEnvironmentVariable("SHARE_DAV");
    const auto docs=u"\\\\"_s+smb+u"\\docs"_s;
    const auto page=6;
    app.showSettings();
    auto* win=app.m_settingsWindow.data();
    VERIFY(win && until([&]{return win->isExposed();},10000));
    auto find=[&](const QString& name,const QString& text=QString())->QQuickItem* {
        auto walk=[&](auto&& self,QQuickItem* item)->QQuickItem* {
            if (!item->isVisible()) return nullptr;
            const bool named=name.isEmpty() ? QByteArrayView(item->metaObject()->className()).startsWith("FlatButton") : item->objectName()==name;
            if (named && (text.isEmpty() || item->property("text").toString()==text)) return item;
            const auto children=item->childItems();
            for (auto it=children.rbegin();it!=children.rend();++it) if (auto* found=self(self,*it)) return found; // 上层的在后面
            return nullptr;
        };
        return walk(walk,win->contentItem());
    };
    auto shot=[&](const QString& name){waitMs(350);return win->grabWindow().save(work+u"/screens/"_s+name+u".png"_s);};
    // 按坐标投递，被遮住或灰显的控件点不到。
    auto clickAt=[&](QPointF at){
        for (auto type : {QEvent::MouseMove,QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
            QMouseEvent event(type,at,win->mapToGlobal(at),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
            QCoreApplication::sendEvent(win,&event);
        }
        waitMs(60);
    };
    auto click=[&](const QString& name,const QString& text=QString()){
        if (!until([&]{auto* item=find(name,text);return item && item->isEnabled();},6000)) { qWarning()<<"No control"<<name<<text; return false; }
        // 按钮刚显示时还没排版，坐标要到下一帧才对：连续两次相同再点。
        QPointF at(-1,-1);
        if (!until([&]{
            auto* item=find(name,text);
            if (!item) return false;
            const auto now=item->mapToScene(QPointF(item->width()/2,item->height()/2));
            const bool settled=now==at;
            at=now;
            if (!settled) waitMs(80);
            return settled;
        },3000)) { qWarning()<<"Control keeps moving"<<name<<text; return false; }
        if (!QRectF(QPointF(),QSizeF(win->size())).contains(at)) { qWarning()<<"Control is outside the window"<<name<<text<<at; return false; }
        clickAt(at);
        return true;
    };
    auto type=[&](const QString& words){for (const auto c : words) key(win,0,{},QString(c)); waitMs(60);};
    auto input=[&]()->QQuickItem* {
        auto walk=[&](auto&& self,QQuickItem* item)->QQuickItem* {
            if (item->property("placeholder").toString().startsWith(u"粘贴 smb://")) return item;
            for (auto* child : item->childItems()) if (auto* found=self(self,child)) return found;
            return nullptr;
        };
        return walk(walk,win->contentItem());
    };
    auto enterAddress=[&](const QString& address){
        auto* box=input();
        if (!box) { qWarning("No address box"); return false; }
        clickAt(box->mapToScene(QPointF(box->width()/2,box->height()/2)));
        QMetaObject::invokeMethod(box,"clear");
        type(address);
        return box->property("text").toString()==address;
    };
    auto cards=[&]{return app.m_settingsEditor->shares();};
    auto card=[&](int i){return cards().value(i).toMap();};
    auto status=[&](int i){return card(i).value(u"status"_s).toString();};
    auto online=[&](int i){return status(i).startsWith(u"在线");};
    auto says=[&](QStringView words){
        bool found=false;
        auto walk=[&](auto&& self,QQuickItem* item)->void {
            if (!item->isVisible() || found) return;
            if (item->property("text").toString().contains(words)) { found=true; return; }
            for (auto* child : item->childItems()) self(self,child);
        };
        walk(walk,win->contentItem());
        return found;
    };
    auto control=[&](const QString& what){
        QFile file(work+u"/control/"_s+what);
        return file.open(QIODevice::WriteOnly) && (file.close(),true) && until([&]{return !file.exists();},15000);
    };
    auto scroll=[&](QQuickItem* item){ // 卡片在页面下方时滚到能看见
        for (auto* p=item;p;p=p->parentItem()) if (p->inherits("QQuickFlickable")) {
            const auto y=item->mapToItem(p->property("contentItem").value<QQuickItem*>(),QPointF()).y();
            const auto most=std::max(0.0,p->property("contentHeight").toDouble()-p->height());
            p->setProperty("contentY",std::clamp(y-90,0.0,most));
            break;
        }
        waitMs(80);
    };
    int scope=-1;
    VERIFY(QMetaObject::invokeMethod(win,"loadAllPages"));
    scope=win->property("scopePage").toInt();
    Q_UNUSED(page);
    auto open=[&]{return QMetaObject::invokeMethod(win,"showPage",Q_ARG(QVariant,scope),Q_ARG(QVariant,3)) && until([&]{return input() && input()->isVisible();});};
    VERIFY(open());

    // 登录窗口自己有事件循环，步骤由定时器推进，不能在里面再长时间等待。
    QStringList secrets;
    int loginStep=0;
    bool dialogs=true;
    auto fill=[&](const QString& password){
        for (auto [name,value] : {std::pair{u"shareLoginUser"_s,qEnvironmentVariable("SHARE_USER")},{u"shareLoginPassword"_s,password}}) {
            auto* box=find(name);
            clickAt(box->mapToScene(QPointF(box->width()/2,box->height()/2)));
            QMetaObject::invokeMethod(box,"clear");
            type(value);
            if (box->property("text").toString()!=value) { qWarning()<<"Field not filled"<<name; return false; }
        }
        return true;
    };
    QTimer steps;
    bool stepping=false;
    QObject::connect(&steps,&QTimer::timeout,&app,[&]{
        if (stepping || loginStep>=secrets.size() || !find(u"shareLoginUser"_s)) return;
        if (says(u"用户名或密码不正确")!=(loginStep>0)) return; // 还没有回答
        stepping=true;
        dialogs=dialogs && fill(secrets[loginStep]) && (secrets.size()==1 || shot(loginStep==0 ? u"06-login"_s : u"07-login-again"_s));
        ++loginStep;
        auto* button=find(u"shareLoginAccept"_s);
        clickAt(button->mapToScene(QPointF(button->width()/2,button->height()/2)));
        stepping=false;
    });
    auto signIn=[&](const QStringList& passwords){
        secrets=passwords;
        steps.start(60);
        const bool ok=until([&]{return card(0).value(u"signIn"_s).toBool();},10000) && click(QString(),u"登录"_s) && until([&]{return online(0);},25000);
        steps.stop();
        const bool done=ok && dialogs && loginStep==secrets.size();
        if (!done) {
            qWarning()<<"Sign-in stopped: offered"<<card(0).value(u"signIn"_s)<<"status"<<status(0)<<"steps"<<loginStep<<"filled"<<dialogs
                <<"dialog"<<bool(find(u"shareLoginUser"_s))<<"wrong password shown"<<says(u"用户名或密码不正确");
            shot(u"sign-in-stopped"_s);
        }
        return done;
    };
    auto* results=launcher->results();
    auto row=[&](const QString& name){
        for (int i=0;i<results->count();++i) if (results->at(i)->name==name) return i;
        return -1;
    };
    auto snapshot=[&](const QString& name){waitMs(350);return w->grabWindow().save(work+u"/screens/"_s+name+u".png"_s);};
    auto opened=[&](const QString& start){ // 默认程序收到的地址
        QFile file(work+u"/opened"_s);
        if (!until([&]{return file.exists() && file.size()>0;},10000) || !file.open(QIODevice::ReadOnly)) {
            qWarning()<<"Not opened"<<launcher->statusText();
            snapshot(u"open-failed"_s);
            return QString();
        }
        const auto address=QString::fromUtf8(file.readAll()).trimmed();
        qInfo()<<"Opened"<<address;
        file.remove();
        return address.startsWith(start) ? address : QString();
    };
    auto finish=[&]{
        bool exported=false;
        app.exportDiagnostics([&](const QString&){exported=true;});
        const bool ok=until([&]{return exported;},10000);
        win->hide();
        QCoreApplication::quit();
        return ok;
    };

    if (mode=="shares-keep") { // 登录一次，供重启后使用
        VERIFY(signIn({qEnvironmentVariable("SHARE_PASSWORD")}) && until([&]{return !says(u"已登录，但没有保存密码");}));
        VERIFY(finish());
        return true;
    }
    if (mode=="shares-again") { // 重启后：登录信息取自密钥环，不再询问
        VERIFY(cards().size()==1);
        VERIFY(until([&]{return online(0);},20000));
        VERIFY(shot(u"20-after-restart"_s));
        // 没有程序认识 smb 地址：先通知，点了才下载，打开的是只读副本。
        win->hide();
        app.showLauncher();
        VERIFY(until(visible));
        launcher->setScope(Launcher::Files);
        launcher->setQuery(u"季度合同"_s);
        VERIFY(until([&]{return row(u"季度合同.txt"_s)>=0;},8000));
        launcher->trigger(row(u"季度合同.txt"_s),Launcher::Open);
        auto* notices=watcher->findChild<TestNotifications*>();
        VERIFY(until([&]{return !notices->titles.isEmpty() && notices->titles.last().contains(u"没有能直接打开“季度合同.txt”的程序");},10000));
        waitMs(300);
        VERIFY(!QFileInfo::exists(work+u"/opened"_s) && QDir(Settings::dataDir()+u"/remote"_s).isEmpty());
        emit notices->ActionInvoked(uint(notices->count),u"default"_s);
        const QFileInfo copy(opened(u"/"_s)); // 本机文件，默认程序收到的是路径
        VERIFY(copy.filePath().startsWith(Settings::dataDir()+u"/remote/"_s) && copy.fileName()==u"季度合同.txt");
        QFile text(copy.filePath());
        VERIFY(!(copy.permissions()&QFile::WriteUser) && text.open(QIODevice::ReadOnly) && text.readAll().contains("乙方应当按期交付"_ba));
        VERIFY(finish());
        return true;
    }
    if (mode=="shares-missing") { // 没有 libsmbclient：说明装什么，WebDAV 照常
        VERIFY(cards().size()==1 && until([&]{return status(0).contains(u"没有安装 libsmbclient");},10000));
        VERIFY(enterAddress(u"smb://"_s+smb+u"/public"_s) && click(u"shareAddButton"_s) && until([&]{return says(u"libsmbclient0");}) && cards().size()==1);
        VERIFY(shot(u"21-no-libsmbclient"_s));
        VERIFY(enterAddress(u"http://127.0.0.1:"_s+dav+u"/"_s) && click(u"shareAddButton"_s) && until([&]{return cards().size()==2 && online(1);},15000));
        VERIFY(shot(u"22-dav-still-works"_s));
        VERIFY(finish());
        return true;
    }

    if (mode=="shares-away") {
        VERIFY(cards().size()==2 && signIn({qEnvironmentVariable("SHARE_PASSWORD")}));
        VERIFY(until([&]{return online(1) && card(0).value(u"contentStatus"_s).toString().startsWith(u"已读取全部");},30000));
        // 服务器停机：条目还在，标明离线，界面不卡。
        app.showSettings();
        VERIFY(until([&]{return win->isExposed();}) && open());
        waitMs(500);
        qint64 slowest=0;
        int beats=0;
        QElapsedTimer beat;
        beat.start();
        QTimer pulse;
        QObject::connect(&pulse,&QTimer::timeout,&app,[&]{slowest=std::max(slowest,beat.restart());++beats;});
        pulse.start(10);
        VERIFY(control(u"smb-stop"_s));
        app.m_index->shares().checkReach(docs.toStdWString());
        VERIFY(until([&]{return status(0).startsWith(u"离线");},25000));
        waitMs(1000);
        pulse.stop();
        qInfo()<<"Longest pause of the interface while the server is away (ms)"<<slowest<<"beats"<<beats;
        VERIFY(beats>20 && slowest<400);
        scroll(find(QString(),u"立即核对"_s));
        VERIFY(shot(u"14-offline"_s));
        win->hide();
        app.showLauncher();
        VERIFY(until(visible));
        launcher->setQuery(u"季度合同.txt"_s);
        VERIFY(until([&]{return row(u"季度合同.txt"_s)>=0 && results->at(row(u"季度合同.txt"_s))->offline;},8000));
        VERIFY(snapshot(u"15-offline-row"_s));
        launcher->setScope(Launcher::Content);
        launcher->setQuery(u"乙方应当"_s);
        VERIFY(until([&]{return row(u"季度合同.txt"_s)>=0;},10000)); // 内容也还能搜
        app.hideLauncher();

        VERIFY(control(u"smb-start"_s));
        app.showSettings();
        VERIFY(until([&]{return win->isExposed();}) && open());
        app.m_index->shares().networkChanged();
        VERIFY(until([&]{return online(0);},30000));
        VERIFY(shot(u"16-back"_s));

        // 移除第二个，条目随之离开索引。
        app.m_settingsEditor->removeShare(1);
        VERIFY(until([&]{return cards().size()==1;}));
        waitMs(400);
        const auto dropped=webdav::uncFromUrl((u"http://127.0.0.1:"_s+dav+u"/"_s).toStdWString());
        VERIFY(until([&]{const auto index=app.m_index->index();const auto lock=index->readLock();return index->findPath(dropped)==kNoEntry;},8000));
        VERIFY(shot(u"17-removed"_s));
        VERIFY(finish());
        return true;
    }

    VERIFY(says(u"网络文件夹") && !says(u"WSL") && !says(u"暂不支持"));
    VERIFY(shot(u"01-empty"_s));
    VERIFY(enterAddress(u"ftp://nas/x"_s) && click(u"shareAddButton"_s) && says(u"地址要以 smb://"));
    VERIFY(shot(u"02-bad-address"_s));
    VERIFY(enterAddress(u"smb://me:secret@"_s+smb+u"/docs"_s) && click(u"shareAddButton"_s) && says(u"地址里不要写密码") && cards().isEmpty());
    VERIFY(shot(u"03-password-in-address"_s));
    VERIFY(enterAddress(u"/mnt/nas"_s) && click(u"shareAddButton"_s) && says(u"请到“文件夹”页添加"));
    VERIFY(enterAddress(u"smb://"_s+smb) && click(u"shareListButton"_s) && until([&]{return find(QString(),u"docs"_s);},8000));
    VERIFY(shot(u"04-list-shares"_s));
    VERIFY(click(QString(),u"docs"_s) && until([&]{return cards().size()==1;}));
    VERIFY(until([&]{return card(0).value(u"signIn"_s).toBool();},10000));
    scroll(find(QString(),u"登录"_s));
    VERIFY(shot(u"05-needs-login"_s));

    VERIFY(signIn({u"wrong"_s,qEnvironmentVariable("SHARE_PASSWORD")}));
    VERIFY(until([&]{return status(0).contains(u"实时跟踪变化");},10000));
    VERIFY(!says(u"已登录，但没有保存密码"));
    VERIFY(shot(u"08-online"_s));

    app.m_settingsEditor->setShareContent(0,true);
    VERIFY(until([&]{return card(0).value(u"contentStatus"_s).toString().startsWith(u"已读取全部");},30000));
    VERIFY(shot(u"09-content"_s));

    // WebDAV，服务器每个请求慢一些，好看清正在扫描。
    VERIFY(enterAddress(u"http://127.0.0.1:"_s+dav+u"/"_s) && click(u"shareAddButton"_s) && until([&]{return cards().size()==2;}));
    VERIFY(until([&]{return status(1).startsWith(u"正在建立索引") && !status(1).endsWith(u" 0 项");},10000));
    auto lastCard=[&]{ // 第二张卡片的“移除”
        QQuickItem* last=nullptr;
        auto walk=[&](auto&& self,QQuickItem* item)->void {
            if (!item->isVisible()) return;
            if (QByteArrayView(item->metaObject()->className()).startsWith("ShareCard")) last=item;
            for (auto* child : item->childItems()) self(self,child);
        };
        walk(walk,win->contentItem());
        return last;
    };
    VERIFY(lastCard());
    scroll(lastCard());
    VERIFY(shot(u"10-scanning"_s));
    VERIFY(until([&]{return online(1);},30000));
    win->hide();

    app.showLauncher();
    VERIFY(until(visible));
    launcher->setScope(Launcher::Files);
    launcher->setQuery(u"季度合同"_s);
    VERIFY(until([&]{return row(u"季度合同.txt"_s)>=0;},6000));
    VERIFY(results->at(row(u"季度合同.txt"_s))->path==docs+u"\\项目\\季度合同.txt"_s);
    VERIFY(snapshot(u"11-search"_s));
    launcher->setCurrentRow(row(u"季度合同.txt"_s));
    app.m_preview->show({results->at(row(u"季度合同.txt"_s))->path,u"季度合同.txt"_s});
    VERIFY(until([&]{return app.m_preview->window() && app.m_preview->window()->isExposed() && !app.m_preview->summary().isEmpty();},10000));
    waitMs(400);
    VERIFY(app.m_preview->window()->grabWindow().save(work+u"/screens/12-preview.png"_s));
    app.m_preview->close();
    launcher->setScope(Launcher::Content);
    launcher->setQuery(u"乙方应当"_s);
    VERIFY(until([&]{return row(u"季度合同.txt"_s)>=0;},10000));
    VERIFY(snapshot(u"13-content-hit"_s));

    // 打开：没有挂载时交给处理 smb 地址的程序。内容命中和文件名各走一条路。
    const auto address=QUrl(u"smb://"_s+smb+u"/docs/项目/季度合同.txt"_s).toString(QUrl::FullyEncoded);
    auto opens=[&]{
        launcher->trigger(row(u"季度合同.txt"_s),Launcher::Open);
        return opened(u"smb://"_s)==address;
    };
    VERIFY(results->at(row(u"季度合同.txt"_s))->line>0 && opens());
    app.showLauncher();
    VERIFY(until(visible));
    launcher->setScope(Launcher::Files);
    launcher->setQuery(u"季度合"_s);
    VERIFY(until([&]{return row(u"季度合同.txt"_s)>=0 && !results->at(row(u"季度合同.txt"_s))->line;},6000) && opens());

    VERIFY(finish());
    return true;
}
