if (mode=="installed-community") {
    // 逐个安装、启用、查询真实的社区插件，把看到的记下来。包由调用者放进 library/，已校验过。
    shot(u"library"_s);
    QFile list(packages+u"/trials.json"_s), out(work+u"/community.jsonl"_s);
    VERIFY(list.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly));
    for (const auto& value:QJsonDocument::fromJson(list.readAll()).array()) {
        const auto trial=value.toObject();
        const auto id=trial.value(u"id"_s).toString();
        QJsonObject seen{{u"id"_s,id}};
        kind.clear();
        page->clearMessage();
        VERIFY(open(1) && row(id));
        gallery->installAndEnable(id);
        if (!question(u"permissions"_s)) {
            seen.insert(u"problem"_s,page->message()+row(id)->problem);
        } else {
            QJsonArray rights;
            for (const auto& right:asked.value(u"permissions"_s).toList()) rights.append(right.toMap().value(u"text"_s).toString()+u" | "_s+right.toMap().value(u"note"_s).toString());
            seen.insert(u"permissions"_s,rights);
            shot(id+u"-1-permissions"_s);
            for (const auto& field:trial.value(u"settings"_s).toObject().toVariantMap().asKeyValueRange()) page->setSettingValue(id,field.first,field.second.toString().replace(u"@WORK@"_s,work));
            click(u"pluginDialogAccept"_s);
            until([&]{return catalog.enabled(id) && page->message().indexOf(u"正在为"_s)<0;},90000);
            if (!page->message().isEmpty()) seen.insert(u"message"_s,page->message());
            waitMs(trial.value(u"settle"_s).toInt(600));
            QJsonArray asked_;
            for (const auto& q:trial.value(u"queries"_s).toArray()) {
                const auto query=q.toString();
                int at=ask(query,id,trial.value(u"wait"_s).toInt(7000));
                waitMs(trial.value(u"linger"_s).toInt(300));
                QJsonArray rows;
                for (int i=0;i<qMin(results->count(),12);++i)
                    if (results->at(i)->plugin && results->at(i)->plugin->pluginId==id) rows.append(results->at(i)->name+u" | "_s+results->at(i)->plugin->subtitle);
                asked_.append(QJsonObject{{u"query"_s,query},{u"rows"_s,rows},{u"footer"_s,launcher->statusText()}});
                snapshot(id+u"-2-query"_s+QString::number(asked_.size()));
                if (at>=0 && trial.value(u"enter"_s).toString()==query) {
                    const auto label=trial.value(u"pick"_s).toString();
                    for (int i=0;i<results->count();++i) if (!label.isEmpty() && results->at(i)->name.startsWith(label)) at=i;
                    launcher->setCurrentRow(at);
                    launcher->trigger(at,Launcher::Open);
                    waitMs(1500);
                    seen.insert(u"window"_s,app.m_pluginUi->hasVisibleWindow(id));
                    snapshot(id+u"-3-enter"_s);
                    // 直接发界面事件，相当于在宿主代画的窗口里操作。
                    int step=0;
                    for (const auto& event:trial.value(u"events"_s).toArray()) {
                        if (const auto press=event.toObject().value(u"press"_s).toString(); !press.isEmpty()) {
                            // 真实按键和点击：在当前窗口里打字，再点写着 press 的按钮。
                            until([]{return qApp->focusWindow()!=nullptr;});
                            auto* front=qobject_cast<QQuickWindow*>(qApp->focusWindow());
                            QQuickItem* button=nullptr;
                            auto find=[&](auto&& self,QQuickItem* from) -> void {
                                if (from->property("text").toString()==press && from->isVisible() && from->width()>0) button=from;
                                for (auto* child:from->childItems()) self(self,child);
                            };
                            if (front) find(find,front->contentItem());
                            if (!button) { qWarning()<<"No button"<<press<<front<<qApp->topLevelWindows(); continue; }
                            key(front,0,{},event.toObject().value(u"text"_s).toString());
                            const auto at=button->mapToScene(QPointF(button->width()/2,button->height()/2));
                            for (auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
                                QMouseEvent click(type,at,front->mapToGlobal(at),Qt::LeftButton,type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
                                QCoreApplication::sendEvent(front,&click);
                            }
                            waitMs(900);
                            snapshot(id+u"-4-event%1"_s.arg(++step));
                            continue;
                        }
                        const auto bytes=QJsonDocument(event.toObject()).toJson().replace("@WORK@",work.toUtf8());
                        host.notify(id,u"ui/event"_s,QJsonDocument::fromJson(bytes).object());
                        waitMs(1800);
                        snapshot(id+u"-4-event%1"_s.arg(++step));
                    }
                }
            }
            seen.insert(u"answers"_s,asked_);
            QJsonObject kept;
            QDirIterator files(host.dataDir(id),QDir::Files,QDirIterator::Subdirectories);
            while (files.hasNext()) {
                QFile file(files.next());
                if (file.open(QIODevice::ReadOnly)) kept.insert(file.fileName().mid(host.dataDir(id).size()+1),QString::fromUtf8(file.read(300)));
            }
            seen.insert(u"data"_s,kept);
            const auto state=host.state(id);
            seen.insert(u"status"_s,int(state.status));
            seen.insert(u"error"_s,state.error);
            if (state.pid) seen.insert(u"memoryMB"_s,double(plugin::sandbox::treeMemory(state.pid)>>20));
            app.showPluginSettings(id);
            shot(id+u"-5-card"_s);
            page->setEnabled(id,false);
            seen.insert(u"gone"_s,until([&]{return !state.pid || !QFileInfo::exists(u"/proc/%1"_s.arg(state.pid));},6000));
        }
        out.write(QJsonDocument(seen).toJson(QJsonDocument::Compact)+'\n');
        out.flush();
        app.m_pluginUi->closePluginWindows(id);
        if (catalog.find(id)) page->confirmUninstall(id,true);
        until([&]{return !catalog.find(id);},6000);
    }
    page->setDeveloperMode(true);
    VERIFY(open(2));
    shot(u"developer"_s);
    return true;
}
