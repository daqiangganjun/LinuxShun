if (mode.startsWith("installed-pack-")) {
    const auto group=QString::fromUtf8(mode.mid(15));
    const bool english=app.m_language.startsWith(u"en");
    auto& host=*app.m_pluginHost;
    auto& catalog=host.catalog();
    auto* results=launcher->results();
    const auto endpoint=qEnvironmentVariable("LINUXSHUN_TEST_SERVICE");
    VERIFY(isolatedTest() && endpoint.startsWith(u"http://127.0.0.1:") && qgetenv("LINUXSHUN_NO_LAN")=="1");
    VERIFY(until([&]{return hidden() && w->property("prewarmed").toBool() && app.m_index->state()==IndexService::State::Ready;}));
    QObject lifetime;
    QHash<QString,QList<quint32>> pids;
    QObject::connect(&host,&plugin::Host::processStarted,&lifetime,[&](const QString& id,quint32 pid){
        pids[id].append(pid);
        qInfo()<<"Plugin started"<<id<<pid;
    });
    auto read=[](const QString& path){
        QFile f(path);
        return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};
    };
    for (auto scheme:{u"http"_s,u"https"_s}) QDesktopServices::setUrlHandler(scheme,watcher,"testLink");
    auto gallery=[&]() {
        app.hideLauncher();
        app.hideClipboard();
        app.showSettings();
        if (!until([&]{return app.m_settingsEditor && app.m_settingsWindow && app.m_settingsWindow->isExposed();})) return false;
        if (!QMetaObject::invokeMethod(app.m_settingsWindow,"showPlace",Q_ARG(QVariant,u"plugins,1"_s))) return false;
        auto* list=app.m_settingsEditor->plugins()->gallery();
        list->setActive(true);
        list->refresh();
        if (list->count()<21) {
            qWarning()<<"Gallery count"<<list->count();
            for (const auto& e:catalog.entries()) if (!e.manifest) qWarning()<<"Invalid plugin"<<e.id<<e.error;
            return false;
        }
        return true;
    };
    auto control=[&](const QString& name) {
        auto find=[&](auto&& self,QQuickItem* obj)->QQuickItem* {
            if (obj->objectName()==name) return obj;
            for(auto* child:obj->childItems()) if(auto* hit=self(self,child)) return hit;
            return nullptr;
        };
        return find(find,app.m_settingsWindow->contentItem());
    };
    auto toggle=[&](const QString& id,bool enabled) {
        if (!gallery()) return false;
        auto* win=app.m_settingsWindow.data();
        auto button=[&]{return control(u"installPlugin-"_s+id);};
        if (!until([&]{return button() && button()->isEnabled();},1500)) {
            qWarning()<<"No gallery control for"<<id;
            return false;
        }
        if (catalog.enabled(id)!=enabled && !QMetaObject::invokeMethod(button(),"clicked")) return false;
        // 打开时官方插件也先弹确认框。
        const auto accept=[&]{ auto* b=control(u"pluginDialogAccept"_s); return b && b->isVisible() ? b : nullptr; };
        if (enabled && until([&]{return catalog.enabled(id) || accept();},1500) && !catalog.enabled(id)
            && !QMetaObject::invokeMethod(accept(),"clicked")) return false;
        const bool ok=until([&]{return catalog.enabled(id)==enabled;},2200);
        win->hide();
        if (!ok) qWarning()<<"Enable state mismatch"<<id<<host.state(id).error;
        return ok;
    };
    auto stop=[&](const QString& id) {
        QSet<QString> children;
        auto track=[&](auto&& self,QString pid) -> void {
            if (children.contains(pid)) return;
            children.insert(pid);
            for (const auto& child : read(u"/proc/%1/task/%1/children"_s.arg(pid)).simplified().split(' '))
                if (child.toInt()>0) self(self,QString::fromLatin1(child));
        };
        for (auto pid:pids.value(id)) if (pid) track(track,QString::number(pid));
        QSet<QByteArray> sockets;
        auto liveSockets=[&]{
            QSet<QByteArray> live;
            for (const auto& proto:{u"tcp"_s,u"tcp6"_s,u"udp"_s,u"udp6"_s}) {
                for (const auto& line : read(u"/proc/self/net/"_s+proto).split('\n')) {
                    const auto fields=line.simplified().split(' ');
                    if (fields.size()>=10 && fields[9]!="0" && (fields[3]=="0A" || proto.startsWith(u"udp")))
                        live.insert("socket:["+fields[9]+']');
                }
            }
            return live;
        };
        for (const auto& pid:std::as_const(children)) {
            const auto base=u"/proc/%1/fd/"_s.arg(pid);
            for (const auto& name:QDir(base).entryList(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::System)) {
                char link[128];
                auto size=::readlink(QFile::encodeName(base+name),link,sizeof(link));
                if (size>0 && QByteArrayView(link,size).startsWith("socket:[")) sockets.insert(QByteArray(link,size));
            }
        }
        if (!sockets.isEmpty()) sockets.intersect(liveSockets());
        if (id==u"linuxshun.sync" && sockets.isEmpty()) return false;
        if (!toggle(id,false)) return false;
        const auto gone=[&]{
            for (auto pid:std::as_const(children)) if (QFileInfo::exists(u"/proc/"_s+pid)) return false;
            for (auto pid:pids.value(id))
                if (pid && QFileInfo::exists(u"/proc/%1"_s.arg(pid))) return false;
            bool other=false;
            for (const auto& e:catalog.entries()) if (e.id!=id && catalog.enabled(e.id)) other=true;
            if (!other) for (auto key : d.shortcuts.keys()) if (key>=400) return false;
            return sockets.isEmpty() || !sockets.intersects(liveSockets());
        };
        if (!until(gone,4000)) {qWarning()<<"Plugin cleanup failed"<<id<<pids.value(id)<<d.shortcuts.keys();return false;}
        qInfo()<<"Disabled and reaped"<<id<<"processes"<<children.size()<<"listeners"<<sockets.size();
        return true;
    };
    auto show=[&](const QString& query){
        if (!visible()) app.showLauncher();
        if (!until(visible)) return false;
        launcher->setScope(Launcher::All);
        launcher->setQuery(query);
        return true;
    };
    QString id;
    auto row=[&](const QString& match=QString(),const QString& item=QString()) {
        for (int i=0;i<results->count();++i) {
            const auto* r=results->at(i);
            if (!r->plugin || r->plugin->pluginId!=id || (!item.isEmpty() && r->plugin->itemId!=item)) continue;
            if (match.isEmpty() || (r->name+u' '+r->plugin->subtitle+u' '+r->plugin->copy).contains(match,Qt::CaseInsensitive)) return i;
        }
        return -1;
    };
    auto search=[&](QString query,QString label=QString(),QString item=QString(),int timeout=4200){
        if (!show(query)) return false;
        if (until([&]{return row(label,item)>=0;},timeout)) return true;
        qWarning()<<"Query failed"<<id<<query<<label<<item<<host.state(id).error;
        for(int i=0;i<qMin(results->count(),5);++i) {
            const auto* r=results->at(i);
            qWarning()<<"Row"<<r->name<<(r->plugin?r->plugin->subtitle:QString())<<(r->plugin?r->plugin->itemId:QString());
        }
        return false;
    };
    auto shot=[&](const QString& label){
        waitMs(220);
        return snapshot(group+u"-"_s+label);
    };
    auto setting=[&](const QString& field,const QVariant& value){
        app.m_settingsEditor->plugins()->setSettingValue(id,field,value);
    };
    auto begin=[&](const QString& name) {
        id=u"linuxshun."_s+name;
        if (!gallery() || !catalog.find(id) || !catalog.find(id)->manifest) return false;
        if (name==u"expander") setting(u"phrases"_s,u"btw = by the way"_s);
        if (name==u"mic-feedback") setting(u"displayMode"_s,u"always"_s);
        if (name==u"cloudbackup") {
            setting(u"webdavUrl"_s,endpoint+u"/dav"_s);
            setting(u"automatic"_s,false);
        }
        if (name==u"archive") setting(u"folders"_s,work+u"/owned"_s);
        if (name==u"semantic") {
            setting(u"types"_s,u"notes"_s);
            setting(u"provider"_s,u"custom"_s);
            setting(u"model"_s,u"sample"_s);
            setting(u"endpoint"_s,endpoint+u"/v1"_s);
        }
        if (name==u"translate") {
            setting(u"provider"_s,u"openai"_s);
            setting(u"endpoint"_s,endpoint+u"/v1"_s);
            setting(u"model"_s,u"example"_s);
            app.m_settingsEditor->plugins()->setCommandHotkey(id,u"tr"_s,u"Ctrl+Alt+U"_s);
        }
        if (name==u"localmodel") {
            QTcpServer port;
            if (!port.listen(QHostAddress::LocalHost)) return false;
            setting(u"port"_s,int(port.serverPort()));
        }
        qInfo()<<"Enabling"<<name;
        return toggle(id,true);
    };
    auto enter=[&](int i){
        if (i<0 || i>=results->count()) return false;
        launcher->setCurrentRow(i);
        launcher->trigger(i,Launcher::Open);
        return true;
    };
    VERIFY(gallery());
    if (group==u"base") {
        VERIFY(shot(u"gallery"_s));
        VERIFY(begin(u"tools"_s) && search(u"= 2+3*7"_s,u"23"_s) && shot(u"tools"_s));
        VERIFY(enter(row(u"23"_s)) && until([&]{return send(u"read"_s)==u"23";}));
        VERIFY(stop(id));
        VERIFY(begin(u"devtools"_s) && search(u"json {\"orbit\":42}"_s) && shot(u"json"_s));
        VERIFY(enter(row()));
        waitMs(420);
        VERIFY(shot(u"devtools"_s) && stop(id));
        VERIFY(begin(u"bookmarks"_s) && search(u"bm orbit"_s,u"Orbit bookmark"_s) && shot(u"bookmarks"_s));
        VERIFY(enter(row(u"Orbit bookmark"_s)) && until(hidden));
        VERIFY(until([&]{return watcher->intercepted.host()==u"example.invalid";}) && stop(id));
        // 从结果列表粘贴到文件夹：成功一次，再粘贴时同名不覆盖并说明原因。
        const auto folder=work+u"/owned/extra"_s;
        const auto note=work+u"/owned/notes.txt"_s;
        auto pasteHere=[&](const QString& words) {
            if (!show(u"extra"_s) || !until([&]{return results->indexOf(folder)>=0;})) return false;
            shell::copyFiles({note});
            launcher->trigger(results->indexOf(folder),Launcher::PasteInto);
            return until([&]{return launcher->property("statusText").toString().contains(words);});
        };
        VERIFY(pasteHere(english ? u"Pasted"_s : u"已粘贴"_s) && read(folder+u"/notes.txt"_s)==read(note) && !read(note).isEmpty());
        VERIFY(pasteHere(u"notes.txt"_s) && shot(u"paste-refused"_s));
        VERIFY(begin(u"go"_s) && search(u"np demo.txt"_s) && shot(u"go"_s));
        VERIFY(enter(row()) && until([&]{return read(work+u"/kate.received"_s).contains("demo.txt");}));
        VERIFY(stop(id));
        VERIFY(begin(u"web"_s));
        VERIFY(!app.activeWebShortcuts().isEmpty() && show(app.activeWebShortcuts().first().keyword+u" orbit"_s));
        VERIFY(until([&]{return results->count()>0 && results->at(0)->isWeb();}) && shot(u"web"_s));
        VERIFY(enter(0) && until(hidden));
        VERIFY(until([&]{return watcher->intercepted.toString().contains(u"orbit");}) && stop(id));
        return true;
    }
    if (group==u"desktop") {
        VERIFY(begin(u"break"_s) && search(u"break "_s,{},u"pause"_s));
        // 插件先写入暂停文件，再回复隐藏窗口。等宿主处理完回复再重新查询。
        const auto pauseFile=host.dataDir(id)+u"/pause.txt"_s;
        VERIFY(enter(row({},u"pause"_s)) && until([&]{return hidden() && read(pauseFile).trimmed()=="-1";}));
        VERIFY(search(u"break "_s,{},u"resume"_s) && shot(u"break"_s) && stop(id));
        VERIFY(begin(u"topmost"_s) && search(u"top Clipboard"_s,u"Clipboard integration"_s));
        VERIFY(shot(u"windows"_s));
        // 异步窗口列表替换“没有打开的窗口”时，启动器会保护刚换过的行 800 ms。
        waitMs(550);
        VERIFY(enter(row(u"Clipboard integration"_s)) && until(hidden));
        VERIFY(shot(u"topmost"_s) && stop(id));
        const auto pid=qEnvironmentVariable("TEST_CHILD");
        const auto proc=u"/proc/"_s+pid;
        VERIFY(QFileInfo(proc+u"/exe"_s).canonicalFilePath()==work+u"/tools/OwnedTarget"_s);
        VERIFY(begin(u"kill"_s) && search(u"kill "_s+pid,u"OwnedTarget"_s) && shot(u"kill"_s));
        VERIFY(enter(row(u"OwnedTarget"_s)) && until([&]{return !QFileInfo::exists(proc);}));
        VERIFY(stop(id));
        return true;
    }
    if (group==u"switches") {
        VERIFY(begin(u"switches"_s) && until([&]{return app.m_switches && host.state(id).pid;}));
        VERIFY(show(english ? u"Volume 72"_s : u"音量 72"_s));
        auto find=[&](const QString& target) {
            for (int i=0;i<results->count();++i)
                if (results->at(i)->target==target || results->at(i)->switchId==target) return i;
            return -1;
        };
        auto level=[&]{return app.m_switches->state(u"volume").level;};
        VERIFY(until([&]{return find(u"volume"_s)>=0 && level()==35;}) && enter(find(u"volume"_s)));
        VERIFY(until([&]{return level()==72;}) && shot(u"volume"_s));
        VERIFY(QFileInfo::exists(QDir::homePath()+u"/volume"_s));
        VERIFY(show(english ? u"Shut down"_s : u"关机"_s) && until([&]{return find(u"winshun:power/shutdown"_s)>=0;}));
        const auto events=QDir::homePath()+u"/events"_s;
        VERIFY(enter(find(u"winshun:power/shutdown"_s)) && shot(u"power"_s) && !read(events).contains("PowerOff"));
        VERIFY(enter(find(u"winshun:power/shutdown"_s)) && until([&]{return read(events).contains("PowerOff");}));
        VERIFY(read(events).count("PowerOff")==1);
        setting(u"powerCommands"_s,false);
        VERIFY(show(english ? u"Shut down"_s : u"关机"_s));
        waitMs(200);
        VERIFY(find(u"winshun:power/shutdown"_s)<0 && stop(id));
        // 缺少系统组件：行变灰，写明装什么，电源命令不执行。
        const auto path=qgetenv("PATH");
        const auto restore=qScopeGuard([&]{qputenv("PATH",path);});
        qputenv("PATH",(work+u"/tools"_s).toUtf8());
        setting(u"powerCommands"_s,true);
        VERIFY(begin(u"switches"_s) && until([&]{return app.m_switches && host.state(id).pid;}));
        auto refused=[&](const QString& query,const QString& target,const QString& package) {
            return show(query) && until([&]{
                const int i=find(target);
                return i>=0 && results->data(results->index(i),ResultModel::UnavailableRole).toBool()
                    && results->data(results->index(i),ResultModel::FolderRole).toString().contains(package);
            });
        };
        VERIFY(refused(english ? u"Volume"_s : u"音量"_s,u"volume"_s,u"pulseaudio-utils"_s) && shot(u"volume-missing"_s));
        VERIFY(stop(id));
        return true;
    }
#include "DataFlow.inc"
#include "TranslationFlow.inc"
    VERIFY(false);
}
