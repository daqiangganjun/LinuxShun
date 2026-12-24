    if (mode.startsWith("installed-audit")) {
        for (auto scheme : {u"http"_s,u"https"_s,u"mailto"_s}) QDesktopServices::setUrlHandler(scheme,watcher,"testLink");
        auto* menuRoot = d.menu;
        app.showTrayMenu();
        QFile report(work+u"/entries.tsv"_s);
        VERIFY(report.open(QIODevice::WriteOnly));
        auto record = [&](const QStringList& values) {
            report.write((values.join(u'\t')+u'\n').toUtf8());
            report.flush();
        };
        for (auto* item : menuRoot->findChildren<QAction*>()) {
            if (item->isSeparator() || item->menu() || item->text().isEmpty()) continue;
            record({u"tray"_s,item->text().section(u'\t',0,0),item->isEnabled()?u"on"_s:u"off"_s});
        }
#include "MenuAudit.inc"
        app.showSettings();
        auto* window=app.m_settingsWindow.data();
        VERIFY(window && until([&]{return window->isExposed();}));
        VERIFY(QMetaObject::invokeMethod(window,"loadAllPages"));
        struct Control { QPointer<QQuickItem> item; QStringList info; };
        QList<Control> controls;
        QTimer closePickers;
        QObject::connect(&closePickers,&QTimer::timeout,&closePickers,[]{
            for (auto* widget : QApplication::topLevelWidgets())
                if (auto* dialog=qobject_cast<QFileDialog*>(widget); dialog && dialog->isVisible()) dialog->reject();
        });
        closePickers.start(50);
        auto inspect = [&](auto&& self, QQuickItem* item, QString row, int page, int tab, bool unavailable) -> void {
            if (!item->isVisible()) return;
            const auto type = QString::fromLatin1(item->metaObject()->className()).section(u'_',0,0);
            if (!item->property("title").toString().isEmpty()) row=item->property("title").toString().simplified();
            unavailable |= item->property("linuxUnavailable").toBool();
            const auto prop = [&](const char* key){return item->property(key).toString().simplified();};
            if (page==12 && type==u"QQuickMouseArea") {
                bool card=false;
                for (auto* ancestor=item->parentItem();ancestor;ancestor=ancestor->parentItem()) {
                    const auto name=QByteArrayView(ancestor->metaObject()->className());
                    if (name.startsWith("GleaningPage")) { card=true; break; }
                    if (name.startsWith("Donate")) return;
                }
                if (!card || item->property("acceptedButtons").toInt()==0) return;
                controls.append(Control{item,{QString::number(page),QString::number(tab),type,u"拾穗计划"_s,
                    item->parentItem()->objectName(),QString::number(controls.size()),item->isEnabled()?u"on"_s:u"off"_s,{}}});
                return;
            }
            if (type==u"DonateButton" || type==u"DonateSideKey" || type==u"ToggleSwitch" || type==u"FlatButton" || type==u"HotkeyRecorder" || type==u"ChoiceBox"
                || type==u"ScopeTabs" || type==u"SettingsLinkRow" || type==u"CopyLinkButton") {
                controls.append(Control{item,{QString::number(page),QString::number(tab),type,row,prop("text"),item->objectName(),
                    item->isEnabled()?u"on"_s:unavailable?u"linux"_s:u"off"_s,prop("checked")}});
                return;
            }
            for (auto* child : item->childItems()) self(self,child,row,page,tab,unavailable);
        };
        const auto tabs=window->property("pageTabs").value<QJSValue>().toVariant().toList();
        VERIFY(tabs.size()==13);
        const int only=mode.mid(16).toInt();
        const bool click=mode.startsWith("installed-audit-");
        for (int page=0;page<13;++page) {
            if (click && page!=only) continue;
            for (int tab=0;tab<std::max(1,int(tabs[page].toList().size()));++tab) {
                VERIFY(QMetaObject::invokeMethod(window,"showPage",Q_ARG(QVariant,page),Q_ARG(QVariant,tab)));
                waitMs(90);
                VERIFY(window->property("currentPage").toInt()==page);
                controls.clear();
                inspect(inspect,window->contentItem(),{},page,tab,false);
                if (!tab) VERIFY(window->grabWindow().save(screens+u"page-%1.png"_s.arg(page)));
                for (auto& [item,info] : controls) {
                    if (!click || info[6]!=u"on") { record(info); continue; }
                    if (!item) { record(info+QStringList{u"recreated"_s}); continue; }
                    const auto type=info[2];
                    bool ok=false;
                    const bool checked=info[7]==u"true";
                    qInfo() << "Auditing page, tab and item" << page << tab << type;
                    if (type==u"QQuickMouseArea") {
                        void* event = nullptr;
                        ok=QMetaObject::invokeMethod(item,"clicked",QGenericArgument("QQuickMouseEvent*",&event));
                    } else if (type==u"ToggleSwitch") {
                        ok=QMetaObject::invokeMethod(item,"toggled",Q_ARG(bool,!checked));
                        waitMs(15);
                        if (item && item->property("checked").toBool()!=checked) {
                            info.append(u"changed"_s);
                            ok &= QMetaObject::invokeMethod(item,"toggled",Q_ARG(bool,checked));
                        }
                    } else if (type==u"ScopeTabs") {
                        if (!item->property("multiSelect").toBool())
                            ok=QMetaObject::invokeMethod(item,"activated",Q_ARG(int,item->property("current").toInt()));
                        else {
                            const auto was=item->property("checkedIndices").value<QJSValue>().toVariant().toList().contains(0);
                            ok=QMetaObject::invokeMethod(item,"toggled",Q_ARG(int,0),Q_ARG(bool,!was));
                            if (item) ok &= QMetaObject::invokeMethod(item,"toggled",Q_ARG(int,0),Q_ARG(bool,was));
                        }
                    } else if (type==u"ChoiceBox") {
                        ok=QMetaObject::invokeMethod(item,"activated",Q_ARG(int,item->property("currentIndex").toInt()));
                    } else if (type==u"HotkeyRecorder") {
                        item->forceActiveFocus();
                        ok=QMetaObject::invokeMethod(item,"stop");
                    } else if (type==u"SettingsLinkRow") {
                        ok=QMetaObject::invokeMethod(item,"trigger");
                    } else {
                        ok=QMetaObject::invokeMethod(item,"clicked");
                    }
                    waitMs(info[5]==u"addFavoriteApps" ? 450 : 35);
                    record(info+QStringList{ok?u"invoked"_s:u"failed"_s});
                    if (window->property("modalOpen").toBool()) key(window,Qt::Key_Escape);
                    if (app.m_clipWindow && app.m_clipWindow->isVisible()) app.hideClipboard();
                    if (w->isVisible()) app.hideLauncher();
                    if (!window->isVisible()) app.showSettings();
                    if (window->property("currentPage").toInt()!=page || window->property("currentTab").toInt()!=tab)
                        VERIFY(QMetaObject::invokeMethod(window,"showPage",Q_ARG(QVariant,page),Q_ARG(QVariant,tab)));
                }
            }
        }
        return true;
    }
