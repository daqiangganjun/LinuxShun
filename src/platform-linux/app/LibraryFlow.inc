if (mode == "installed-library" || mode == "installed-consent" || mode == "installed-community") {
    const auto packages = work + u"/library"_s;
    auto& host = *app.m_pluginHost;
    auto& catalog = host.catalog();
    auto* results = launcher->results();
    VERIFY(until([&]{return hidden() && w->property("prewarmed").toBool() && app.m_index->state()==IndexService::State::Ready;},9000));
    const auto open = [&](int page) {
        app.hideLauncher();
        app.showSettings();
        if (!until([&]{return app.m_settingsEditor && app.m_settingsWindow && app.m_settingsWindow->isExposed();})) return false;
        return QMetaObject::invokeMethod(app.m_settingsWindow,"showPlace",Q_ARG(QVariant,u"plugins,%1"_s.arg(page)));
    };
    const auto items = [&](const QString& name) {
        QList<QQuickItem*> found;
        auto find=[&](auto&& self,QQuickItem* item) -> void {
            if (item->objectName()==name && item->isVisible()) found.append(item);
            for (auto* child:item->childItems()) self(self,child);
        };
        find(find,app.m_settingsWindow->contentItem());
        return found;
    };
    const auto item = [&](const QString& name) { return items(name).value(0); };
    // 先滚到能看见的位置，再发真实的鼠标事件，被遮住或停用的按钮点不到。
    const auto click = [&](const QString& name) {
        auto* window=app.m_settingsWindow.data();
        if (!until([&]{return item(name) && item(name)->isEnabled();},4000)) {
            qWarning()<<"No control"<<name;
            return false;
        }
        // 换页后列表还会重新排版，滚到位并停稳了才点。
        QQuickItem* target=nullptr;
        for (qreal last=-1,tries=0;tries<12;++tries) {
            target=item(name);
            if (!target) return false;
            auto* up=target->parentItem();
            while (up && !up->inherits("QQuickFlickable")) up=up->parentItem();
            const auto top=target->mapToItem(up?up:window->contentItem(),QPointF()).y();
            const auto now=up?up->property("contentY").toReal():0;
            const auto wanted=!up || (top>=60 && top+target->height()<=up->height()-20) ? now
                : qBound(0.0,now+top-up->height()/2,qMax(0.0,up->property("contentHeight").toReal()-up->height()));
            if (wanted==now && top==last) break;
            if (wanted!=now) up->setProperty("contentY",wanted);
            last=top;
            waitMs(70);
        }
        bool clicked=false;
        const auto at=target->mapToScene(QPointF(target->width()/2,target->height()/2));
        for (auto type:{QEvent::MouseMove,QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
            QMouseEvent event(type,at,window->mapToGlobal(at),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
            QCoreApplication::sendEvent(window,&event);
            clicked=event.isAccepted();
        }
        waitMs(60);
        if (!clicked) qWarning()<<"Click not taken"<<name<<at;
        return clicked;
    };
    const auto cancel = [&] { key(app.m_settingsWindow,Qt::Key_Escape); waitMs(220); };
    const auto shot = [&](const QString& name) {
        qInfo()<<"Library step"<<name<<steadyMs();
        waitMs(260);
        return snapshot(name);
    };
    auto* page = [&]{ open(1); return app.m_settingsEditor->plugins(); }();
    auto* gallery = page->gallery();
    QVariantMap asked;
    QString kind;
    QObject lifetime;
    QObject::connect(page,&PluginSettings::confirmationNeeded,&lifetime,[&](const QVariantMap& info){asked=info;kind=u"permissions"_s;});
    QObject::connect(page,&PluginSettings::installQuestion,&lifetime,[&](const QVariantMap& info){asked=info;kind=u"install"_s;});
    QObject::connect(page,&PluginSettings::uninstallQuestion,&lifetime,[&](const QVariantMap& info){asked=info;kind=u"uninstall"_s;});
    const auto question = [&](const QString& expected) {
        const bool came = until([&]{return kind==expected;},8000);
        if (!came) qWarning()<<"No question"<<expected<<page->message();
        kind.clear();
        return came;
    };
    const auto row = [&](const QString& id) -> const PluginGalleryModel::Row* {
        for (const auto& r:gallery->list()->rows()) if (r.id==id) return &r;
        return nullptr;
    };
    const auto ask = [&](const QString& query,const QString& id,int timeout) {
        app.m_settingsWindow->hide();
        app.showLauncher();
        if (!until(visible)) return -2;
        launcher->setScope(Launcher::All);
        int at=-1;
        const auto answered=[&]{
            for (at=0;at<results->count();++at)
                if (results->at(at)->plugin && results->at(at)->plugin->pluginId==id && results->at(at)->plugin->itemId!=u"@hint") return true;
            at=-1;
            return false;
        };
        launcher->setQuery({}); // 上一次的结果会留到新结果到来，先等它们离开
        until([&]{return !answered();});
        launcher->setQuery(query);
        until(answered,timeout);
        return at;
    };
    gallery->setActive(true);
    gallery->refresh();
    VERIFY(until([&]{return !gallery->fetching() && gallery->count()>0;}));
#include "CommunityFlow.inc"
    if (mode=="installed-consent") {
        // 列表的签名不对时只能看。
        const auto signature=packages+u"/index.json.sig"_s;
        {
            QFile bad(signature);
            VERIFY(bad.open(QIODevice::WriteOnly) && bad.write(R"({"schema":1,"file":"index.json","signatures":[{"key":"ws-index-2026a","algorithm":"ecdsa-p256-sha256","signature":")"
                + QByteArray(64,'x').toBase64() + R"("}]})")>0);
        }
        gallery->refresh();
        VERIFY(until([&]{return !gallery->fetching();}) && click(u"installPlugin-demo.window"_s));
        VERIFY(until([&]{return row(u"demo.window"_s)->problem.contains(QRegularExpression(u"签名|signature"_s));}) && !catalog.find(u"demo.window"_s) && shot(u"16-unsigned"_s));
        VERIFY(QFile::remove(signature));
        gallery->refresh();
        VERIFY(until([&]{return !gallery->fetching();}) && row(u"demo.window"_s)->problem.isEmpty() && gallery->problem().isEmpty());
        // 打勾只给沙箱管得住的：只监听的打勾，联网的不打。
        const auto enforced=[&](const QString& name) {
            for (const auto& right:asked.value(u"permissions"_s).toList())
                if (right.toMap().value(u"name"_s)==name) return int(right.toMap().value(u"enforced"_s).toBool());
            return -1;
        };
        VERIFY(click(u"installPlugin-demo.server"_s) && question(u"permissions"_s) && enforced(u"network:listen"_s)==1 && shot(u"21-listen"_s));
        cancel();
        VERIFY(click(u"installPlugin-demo.echo"_s) && question(u"permissions"_s) && enforced(u"network"_s)==0 && shot(u"22-network"_s));
        cancel();
        // 清单点名的个人文件夹：默认不勾，不勾就读不到。
        const auto home=QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
        VERIFY(QDir().mkpath(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
            && QDir().mkpath(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)));
        const auto id=u"demo.folders"_s;
        const auto sees=[&](const QString& expected) {
            const int at=ask(u"folders "_s+home,id,8000);
            if (at>=0 && results->at(at)->name==expected) return true;
            qWarning()<<"Folders"<<(at>=0?results->at(at)->name:QString())<<"expected"<<expected;
            return false;
        };
        VERIFY(click(u"installPlugin-demo.folders"_s) && question(u"permissions"_s));
        auto folders=asked.value(u"folders"_s).toList();
        VERIFY(folders.size()==1 && !folders[0].toMap().value(u"chosen"_s).toBool());
        VERIFY(shot(u"17-folders"_s) && click(u"pluginFolder-documents"_s) && shot(u"18-folder-chosen"_s) && click(u"pluginFolder-documents"_s));
        VERIFY(click(u"pluginDialogAccept"_s) && until([&]{return catalog.enabled(id);}));
        VERIFY(sees(u"Documents FileNotFoundError, Pictures FileNotFoundError"_s));
        // 之后可以在卡片上改。
        app.showSettings();
        app.showPluginSettings(id);
        VERIFY(shot(u"19-folder-card"_s));
        page->setSettingValue(id,u"files:read/documents"_s,true);
        VERIFY(sees(u"Documents open, Pictures FileNotFoundError"_s));
        // 新版本多点名一个，要重新问，原来的选择保留。
        QFile::remove(packages+u"/index.json"_s);
        VERIFY(QFile::rename(packages+u"/newer.json"_s,packages+u"/index.json"_s) && open(1));
        gallery->refresh();
        VERIFY(until([&]{return !gallery->fetching() && row(id)->stage==u"update";}));
        VERIFY(click(u"installPlugin-demo.folders"_s) && question(u"install"_s) && asked.value(u"allow"_s).toBool());
        folders=asked.value(u"folders"_s).toList();
        VERIFY(folders.size()==2 && folders[0].toMap().value(u"chosen"_s).toBool() && !folders[1].toMap().value(u"chosen"_s).toBool()
            && folders[1].toMap().value(u"isNew"_s).toBool() && shot(u"20-new-folder"_s));
        VERIFY(click(u"pluginDialogAccept"_s) && until([&]{return catalog.find(id)->manifest->version==u"1.1.0" && catalog.awaitingConsent(id).isEmpty();},9000));
        VERIFY(sees(u"Documents open, Pictures FileNotFoundError"_s));
        qInfo("Plugin consent flow passed");
        return true;
    }
    // 列表：能用的在前，Windows 程序在后，没有安装按钮。
    VERIFY(row(u"demo.echo"_s) && row(u"demo.windows"_s) && row(u"demo.shell"_s));
    VERIFY(row(u"demo.windows"_s)->stage==u"unsupported" && row(u"demo.shell"_s)->stage==u"unsupported" && row(u"demo.echo"_s)->stage==u"install");
    VERIFY(gallery->list()->rows().back().stage==u"unsupported");
    VERIFY(shot(u"01-library"_s) && !item(u"installPlugin-demo.windows"_s));
    VERIFY(click(u"galleryCategory-linux"_s) && gallery->runnableOnly() && !row(u"demo.windows"_s)->shown && shot(u"02-runnable"_s));
    VERIFY(click(u"galleryCategory-linux"_s) && !gallery->runnableOnly());
    gallery->setFilter(u"demo"_s);
    VERIFY(shot(u"03-search"_s));
    // 校验不对的包不会落地。
    VERIFY(click(u"installPlugin-demo.damaged"_s) && until([&]{return !row(u"demo.damaged"_s)->problem.isEmpty();}));
    VERIFY(!catalog.find(u"demo.damaged"_s) && shot(u"04-damaged"_s));
    // 清单说是一回事，包里是 Windows 程序：装之前拦下。
    VERIFY(click(u"installPlugin-demo.disguised"_s) && until([&]{return row(u"demo.disguised"_s)->problem.contains(u"Windows");}));
    VERIFY(!catalog.find(u"demo.disguised"_s) && shot(u"05-disguised"_s));
    page->clearMessage();
    // 安装、看权限、拒绝、再同意。
    VERIFY(click(u"installPlugin-demo.echo"_s) && question(u"permissions"_s));
    VERIFY(asked.value(u"permissions"_s).toList().size()==3 && !catalog.enabled(u"demo.echo"_s) && shot(u"06-permissions"_s));
    cancel();
    VERIFY(!catalog.enabled(u"demo.echo"_s) && catalog.find(u"demo.echo"_s) && shot(u"07-installed"_s));
    page->setEnabled(u"demo.echo"_s,true);
    VERIFY(question(u"permissions"_s) && click(u"pluginDialogAccept"_s) && until([&]{return catalog.enabled(u"demo.echo"_s);}));
    int at=ask(u"echo hello"_s,u"demo.echo"_s,8000);
    VERIFY(at>=0 && results->at(at)->name==u"1.0.0 hello" && snapshot(u"08-query"_s));
    const auto pid=host.state(u"demo.echo"_s).pid;
    VERIFY(pid>0);
    // 更新要更多权限：拒绝时旧版本照常，同意后换上。
    QFile::remove(packages+u"/index.json"_s);
    VERIFY(QFile::rename(packages+u"/newer.json"_s,packages+u"/index.json"_s));
    VERIFY(open(1));
    gallery->refresh();
    VERIFY(until([&]{return !gallery->fetching() && row(u"demo.echo"_s)->stage==u"update";}));
    VERIFY(shot(u"09-update"_s) && click(u"installPlugin-demo.echo"_s) && question(u"install"_s));
    VERIFY(asked.value(u"allow"_s).toBool() && shot(u"10-more-permissions"_s));
    cancel();
    VERIFY(catalog.enabled(u"demo.echo"_s) && host.state(u"demo.echo"_s).pid==pid);
    gallery->install(u"demo.echo"_s);
    VERIFY(question(u"install"_s) && click(u"pluginDialogAccept"_s));
    VERIFY(until([&]{return catalog.find(u"demo.echo"_s)->manifest->version==u"1.1.0" && !QFileInfo::exists(u"/proc/%1"_s.arg(pid));},9000));
    at=ask(u"echo again"_s,u"demo.echo"_s,8000);
    VERIFY(at>=0 && results->at(at)->name==u"1.1.0 again");
    // 换不上时旧版本原样放回。
    VERIFY(open(1));
    const auto installed=host.options().userPluginDir;
    auto broken=plugin::install::inspect(packages+u"/demo.echo-1.0.0.wsplugin"_s,Settings::dataDir());
    VERIFY(broken && broken->manifest);
    QFile(broken->dir+u"/main.py"_s).setPermissions({});
    broken->archive=false;
    QString why;
    VERIFY(plugin::install::place(*broken,installed,&why).isEmpty() && !why.isEmpty());
    VERIFY(plugin::Manifest::load(installed+u"/demo.echo/plugin.json"_s,nullptr)->version==u"1.1.0");
    QFile(broken->dir+u"/main.py"_s).setPermissions(QFile::ReadOwner|QFile::WriteOwner);
    broken->archive=true;
    plugin::install::discard(*broken);
    // 由宿主代画的窗口。
    VERIFY(click(u"installPlugin-demo.window"_s) && question(u"permissions"_s) && shot(u"11-window-permissions"_s) && click(u"pluginDialogAccept"_s));
    at=ask(u"window"_s+u" x"_s,u"demo.window"_s,8000);
    VERIFY(at>=0);
    launcher->trigger(at,Launcher::Open);
    VERIFY(until([&]{return app.m_pluginUi->hasVisibleWindow(u"demo.window"_s);}) && shot(u"12-host-window"_s));
    VERIFY(host.hasWindow(u"demo.window"_s));
    // Windows 专用模块：说清楚，不反复重启。
    VERIFY(open(1) && click(u"installPlugin-demo.registry"_s) && question(u"permissions"_s) && shot(u"13-windows-traces"_s) && click(u"pluginDialogAccept"_s));
    VERIFY(ask(u"registry x"_s,u"demo.registry"_s,1200)<0);
    VERIFY(until([&]{return host.state(u"demo.registry"_s).status==plugin::Host::State::Status::Crashed;}));
    VERIFY(host.state(u"demo.registry"_s).error.contains(u"winreg"));
    app.showPluginSettings(u"demo.registry"_s);
    VERIFY(shot(u"14-failed-card"_s));
    // 停用关掉进程和窗口，卸载连数据一起删。
    const auto live=host.state(u"demo.echo"_s).pid, second_=host.state(u"demo.window"_s).pid;
    page->setEnabled(u"demo.echo"_s,false);
    page->setEnabled(u"demo.window"_s,false);
    VERIFY(until([&]{return !QFileInfo::exists(u"/proc/%1"_s.arg(live)) && !QFileInfo::exists(u"/proc/%1"_s.arg(second_));},6000));
    VERIFY(!app.m_pluginUi->hasVisibleWindow(u"demo.window"_s));
    VERIFY(QFileInfo::exists(installed+u"/demo.echo.data"_s));
    page->uninstall(u"demo.echo"_s);
    VERIFY(question(u"uninstall"_s) && shot(u"15-uninstall"_s) && click(u"pluginDialogAccept"_s));
    VERIFY(until([&]{return !catalog.find(u"demo.echo"_s) && !QFileInfo::exists(installed+u"/demo.echo"_s) && !QFileInfo::exists(installed+u"/demo.echo.data"_s);}));
    VERIFY(!app.m_settings.plugin(u"demo.echo"_s) && open(1) && row(u"demo.echo"_s)->stage==u"install");
    qInfo("Plugin library flow passed");
    return true;
}
