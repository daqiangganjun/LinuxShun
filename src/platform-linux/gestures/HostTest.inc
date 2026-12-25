if (mode=="gestures-history") {
    auto* watcher=app.m_clipWatcher.get();
    auto* store=app.m_clipStore.get();
    VERIFY(watcher && watcher->listening() && store && store->isOpen() && store->clips().empty());
    auto stage=[&](const QString& name,int changes) {
        auto before=watcher->sequence();
        QFile marker(work+u'/' +name);
        if (!marker.open(QIODevice::NewOnly|QIODevice::WriteOnly)) return false;
        marker.close();
        return until([&]{return watcher->sequence()-before>=unsigned(changes);});
    };
    auto clean=[&]{waitMs(200);return store->clips().empty();};
    app.m_clipboard->ignoreNext();
    VERIFY(stage(u"seed"_s,1) && clean());
    VERIFY(stage(u"type-first"_s,2) && clean());
    app.m_clipboard->ignoreNext();
    VERIFY(stage(u"type-second"_s,2) && clean());
    VERIFY(stage(u"skip-next"_s,1) && clean());
    VERIFY(stage(u"record-next"_s,1));
    VERIFY(until([&]{return store->clips().size()==1 && store->clips().front().text==u"recorded";}));
    return true;
}
if (mode=="gestures-save" || mode=="gestures-restart") {
    const auto id=u"linuxshun.gestures"_s;
    auto host=app.m_pluginHost.get();
    VERIFY(host && !app.m_settingsEditor);
    VERIFY(until([&]{return host->state(id).status==plugin::Host::State::Status::Running;}));
    const auto capture=u"linuxshun.capture"_s;
    VERIFY(QFileInfo(host->dataDir(capture)).isSymLink());
    VERIFY(!host->catalog().enabled(capture) && !host->state(capture).pid);
    VERIFY(!QFileInfo::exists(work+u"/owned/capture.ini"_s));
    VERIFY(host->state(capture).status!=plugin::Host::State::Status::Running);
    QJsonObject expected{{u"mouse"_s,u"synthetic|device"_s},{u"keyboard"_s,true},{u"pointer"_s,true},
        {u"altDrag"_s,true},{u"exclude"_s,u"org.kde.konsole"_s}};
    if (mode=="gestures-save") host->settingsUpdateRequested(id,expected);
    for (auto key:expected.keys()) VERIFY(host->pluginSettings(id).value(key)==expected.value(key));
    if (mode=="gestures-restart") {
        host->settingsUpdateRequested(id,{{u"keyboard"_s,false}});
        VERIFY(!host->pluginSettings(id).value(u"keyboard").toBool());
    }
    VERIFY(!app.m_settingsEditor);
    return true;
}
if (mode=="gestures") {
    const auto id=u"linuxshun.gestures"_s;
    auto host=app.m_pluginHost.get();
    VERIFY(host && host->catalog().find(id));
    auto running=[&](QString id) {return host->state(id).status==plugin::Host::State::Status::Running;};
    VERIFY(until([&]{return running(id) && running(u"linuxshun.capture"_s);}));
    bool replied=false;
    VERIFY(host->request(id,u"query"_s,{{u"command"_s,u"gestures"_s},{u"queryId"_s,1}},
        [&](bool ok,const QJsonValue& data){replied=ok && data.toObject().value(u"items"_s).toArray().size()>1;}));
    VERIFY(until([&]{return replied;}));
    app.showPluginSettings(id);
    VERIFY(until([&]{return app.m_settingsEditor && app.m_settingsWindow && app.m_settingsWindow->isExposed();}));
    auto shot=[&](QString name){
        waitMs(620);
        return input(u"snapshot"_s) && QFile::rename(work+u"/desktop.png"_s,work+u"/screens/"_s+name+u".png"_s);
    };
    VERIFY(until([&]{return app.m_settingsWindow->isActive();}));
    VERIFY(shot(u"plugins"_s));
    app.m_settingsEditor->plugins()->showSettings(id);
    VERIFY(until([&]{return !app.m_settingsWindow->isActive();}));
    VERIFY(shot(u"editor"_s));
    const QImage before(work+u"/screens/plugins.png"_s),after(work+u"/screens/editor.png"_s);
    VERIFY(before.size()==after.size() && !after.isNull());
    int changed=0;
    for (int y=0;y<after.height();y+=4)
        for (int x=0;x<after.width();x+=4)
            if (after.pixel(x,y)!=before.pixel(x,y)) ++changed;
    VERIFY(changed>1500);
    VERIFY(running(id) && running(u"linuxshun.capture"_s));
    return true;
}
