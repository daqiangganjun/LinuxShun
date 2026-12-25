        if (mode=="installed-audit-tray") {
            auto click = [&](QStringView name){
                app.showTrayMenu();
                auto* action=menu(name);
                if (!action) return false;
                record({u"tray-action"_s,action->text().section(u'\t',0,0)});
                action->trigger();
                waitMs(60);
                return true;
            };
            VERIFY(click(u"打开 LinuxShun") && until(visible));
            app.hideLauncher();
            VERIFY(click(u"剪贴板历史") && until(shown));
            app.hideClipboard();
            VERIFY(click(u"暂停记录剪贴板") && app.m_clipboardPaused);
            VERIFY(click(u"暂停记录剪贴板") && !app.m_clipboardPaused && click(u"忽略下一次复制"));
            VERIFY(click(u"重建索引") && click(u"开机自动启动") && click(u"开机自动启动"));
            for (auto name : {u"功能一览",u"设置…",u"检查更新"}) {
                VERIFY(click(name) && until([&]{return app.m_settingsWindow && app.m_settingsWindow->isVisible();}));
                key(app.m_settingsWindow,Qt::Key_Escape);
                app.m_settingsWindow->hide();
            }
            for (auto name : {u"开始截图",u"截图并复制",u"截图并贴图",u"长截图",u"识别屏幕文字",u"识别屏幕表格",u"截图翻译"}) {
                const auto before=frame();
                VERIFY(click(name) && until([&]{return frame()>before;}));
                VERIFY(input(u"esc"_s));
                waitMs(140);
            }
            for (auto name : {u"截当前窗口",u"截当前屏幕",u"3 秒后截图",u"5 秒后截图",u"10 秒后截图",
                    u"贴到屏幕",u"截图晾衣绳",u"新建分组",u"截图设置"}) {
                VERIFY(click(name));
                waitMs(400);
                VERIFY(input(u"esc"_s));
                waitMs(160);
            }
            QObject::connect(qApp,&QCoreApplication::aboutToQuit,qApp,[]{
                qApp->setProperty("restartObserved",qApp->property("restart").isValid());
                qApp->setProperty("restart",{});
            });
            app.showTrayMenu();
            VERIFY(menu(u"重新启动"));
            record({u"tray-action"_s,u"重新启动"_s});
            menu(u"重新启动")->trigger();
            VERIFY(qApp->property("restartObserved").toBool() || qApp->property("restart").isValid());
            qApp->setProperty("restart",{});
            return true;
        }
        if (mode=="installed-audit-menus") {
            QTimer reject;
            QObject::connect(&reject,&QTimer::timeout,&reject,[]{
                for (auto* widget : QApplication::topLevelWidgets())
                    if (auto* picker=qobject_cast<QFileDialog*>(widget);picker && picker->isVisible()) picker->reject();
            });
            reject.start(50);
            auto menuWindow = []() -> QQuickWindow* {
                for (auto* current : QGuiApplication::allWindows())
                    if (current->isVisible() && current->property("entries").isValid() && current->property("opened").toBool())
                        return qobject_cast<QQuickWindow*>(current);
                return nullptr;
            };
            auto activate = [&](const QString& section, const QVariantList& list, const auto& open) {
                bool first=true;
                for (const auto& row : list) {
                    const auto info=row.toMap();
                    if (!info.contains(u"action"_s)) continue;
                    const auto id=info.value(u"action"_s).toInt();
                    const bool enabled=info.value(u"enabled"_s,true).toBool();
                    QStringList fields{section,info.value(u"text"_s).toString(),info.value(u"shortcut"_s).toString()};
                    if (!enabled) {record(fields+QStringList{u"off"_s});continue;}
                    if (!open() || !until([&]{return bool(menuWindow());})) return false;
                    auto* popup=menuWindow();
                    if (first && !snapshot(section)) return false;
                    first=false;
                    const auto value=popup->property("entries");
                    const auto entries=value.canConvert<QJSValue>() ? value.value<QJSValue>().toVariant().toList() : value.toList();
                    auto found=std::ranges::find_if(entries,[&](const auto& entry){
                        return entry.toMap().value(u"action"_s,-1).toInt()==id;
                    });
                    if (found==entries.cend()) {record(fields+QStringList{u"changed"_s});popup->hide();continue;}
                    record(fields+QStringList{u"invoked"_s});
                    if (!QMetaObject::invokeMethod(popup,"activate",Q_ARG(QVariant,int(found-entries.cbegin())))) return false;
                    waitMs(135);
                    if (app.m_clipWindow && app.m_clipWindow->isVisible()) {
                        key(app.m_clipWindow,Qt::Key_Escape);
                        app.hideClipboard();
                    }
                    if (app.m_settingsWindow) app.m_settingsWindow->hide();
                    if (w->isVisible()) {key(w,Qt::Key_Escape);app.hideLauncher();}
                }
                return true;
            };
            const auto file=work+u"/owned/fixtureaction.txt"_s;
            QFile doc(file);
            VERIFY(doc.open(QIODevice::WriteOnly) && doc.write("test")==4);
            doc.close();
            auto search=[&]{
                app.showLauncher();
                launcher->setScope(Launcher::Files);
                launcher->setQuery(u"fixtureaction"_s);
                return until([&]{return visible() && launcher->results()->count() && launcher->results()->at(0)->path==file;});
            };
            VERIFY(search() && until([&]{return w->property("receivedFocus").toBool();}));
            key(w,Qt::Key_C,Qt::ControlModifier|Qt::ShiftModifier);
            VERIFY(until([&]{return qApp->clipboard()->text()==file;}));
            key(w,Qt::Key_C,Qt::ControlModifier);
            VERIFY(until([]{return qApp->clipboard()->mimeData()->hasUrls();}));
            key(w,Qt::Key_X,Qt::ControlModifier);
            VERIFY(until([]{return qApp->clipboard()->mimeData()->data(u"application/x-kde-cutselection"_s)=="1";}));
            key(w,Qt::Key_F2);
            waitMs(120);
            key(w,Qt::Key_Escape);
            VERIFY(QFile::exists(file));
            VERIFY(activate(u"27-search-menu"_s,launcher->menuItems(0),[&]{
                return search() && QMetaObject::invokeMethod(w,"openContextMenu",Q_ARG(QVariant,0),Q_ARG(QVariant,QVariant()));
            }));
            auto list=[&]{
                const auto serial=app.m_clipWatcher->sequence();
                const auto id=store->add({.text=u"Private issue "_s+QString::number(serial)+u" "_s+QString::number(steadyMs()),
                    .source=u"Test"_s},QDateTime::currentMSecsSinceEpoch());
                clip->historyChanged();
                app.showClipboard();
                return id && until(shown) && clip->items()->count();
            };
            VERIFY(list());
            auto items=clip->menuItems(0);
            app.hideClipboard();
            VERIFY(activate(u"28-clipboard-menu"_s,items,[&]{
                if (!list()) return false;
                emit clip->contextMenuKeyPressed();
                return true;
            }));
            return true;
        }
