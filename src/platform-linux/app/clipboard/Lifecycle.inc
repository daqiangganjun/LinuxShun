        if (mode=="clipboard-timeout") {
            CHECK_CLIP(send(u"grant"_s)==u"ok" && QMetaObject::invokeMethod(paste::settings(),"enable",Q_ARG(bool,true)));
            CHECK_CLIP(until([]{return paste::authorized();}));
            CHECK_CLIP(copy(u"before"_s) && until([&]{return count()==1;}));
            clip->setTarget(paste::foreground());
            clip->setRestoresAfterPaste(true);
            clip->pasteText(u"unread"_s);
            CHECK_CLIP(until([&]{return send(u"keys"_s)==u"29,47,-47,-29";}));
            waitMs(4250);
            CHECK_CLIP(send(u"read"_s)==u"unread");
            waitMs(550);
            CHECK_CLIP(send(u"read"_s)==u"unread");
            CHECK_CLIP(step(u"21-no-read"_s));
            return true;
        }
        if (mode=="clipboard-holder") {
            clip->copyText(u"handoff"_s,false);
            CHECK_CLIP(until([&]{return send(u"read"_s)==u"handoff";}));
            clipfiles::Plan plan;
            plan.files.push_back({u"shared"_s,u".txt"_s,"temporary",{}});
            auto files=std::make_shared<exports::Batch>(store->folder()+u"/dragged"_s,std::move(plan));
            bool published=false;
            watcher->write({.exports=files,.text=u"handoff"_s},[&](auto result){published=bool(result);});
            CHECK_CLIP(until([&]{return published && send(u"exported"_s)==u"temporary";}));
            exports::recover(store->folder()+u"/dragged"_s);
            CHECK_CLIP(send(u"exported"_s)==u"temporary");
            return true;
        }
        if (mode=="clipboard-echo") {
            store->setKeepsDuplicates(true);
            clip->copyText(u"first"_s,false);
            CHECK_CLIP(until([&]{return send(u"read"_s)==u"first";}));
            CHECK_CLIP(send(u"remember"_s)==u"ok");
            clip->copyText(u"second"_s,false);
            CHECK_CLIP(until([&]{return send(u"read"_s)==u"second";}));
            CHECK_CLIP(copy(u"replay"_s));
            waitMs(160);
            CHECK_CLIP(count()==0);
            auto before=watcher->sequence();
            clip->copyText(u"third"_s,false);
            CHECK_CLIP(until([&]{return watcher->sequence()!=before;}));
            CHECK_CLIP(until([&]{return send(u"read"_s)==u"third";}));
            CHECK_CLIP(send(u"remember"_s)==u"ok");
            CHECK_CLIP(copy(u"stripped"_s));
            waitMs(180);
            CHECK_CLIP(count()==0);
            for (int i=0;i<9;++i) CHECK_CLIP(copy(u"slow"_s));
            QElapsedTimer clock;
            clock.start();
            CHECK_CLIP(copy(u"sentinel"_s));
            CHECK_CLIP(until([&]{return count()==1 && store->clips().front().text==u"sentinel";},1200));
            CHECK_CLIP(clock.elapsed()<1900);
            return true;
        }
        if (mode=="clipboard-hotkeys") {
            CHECK_CLIP(copy(u"one"_s) && until([&]{return count()==1;}));
            CHECK_CLIP(copy(u"two"_s) && until([&]{return count()==2;}));
            CHECK_CLIP(send(u"grant"_s)==u"ok" && QMetaObject::invokeMethod(paste::settings(),"enable",Q_ARG(bool,true)));
            CHECK_CLIP(until([]{return paste::authorized();}));
            for (const auto& key : {u"Ctrl+V"_s,u"Ctrl+Shift+V"_s,u"Shift+Insert"_s})
                CHECK_CLIP(!app.m_desktop->bind(5,key,[]{}));
            auto settings=app.m_settings;
            settings.clipboardPauseInFullScreen=true;
            settings.clipboardWinV=true;
            settings.clipboardHoldToStep=true;
            settings.clipboardHotkey=u"Ctrl+Shift+F8"_s;
            settings.save();
            app.settingsEdited(settings);
            CHECK_CLIP(app.m_desktop->shortcuts.contains(5) && app.m_desktop->shortcuts.contains(6));
            CHECK_CLIP(send(u"fullscreen"_s)==u"ok" && until([]{return paste::fullscreen();}));
            CHECK_CLIP(input(u"meta-v"_s) && invoke(5));
            waitMs(150);
            CHECK_CLIP(hidden() && send(u"keys"_s).isEmpty());
            CHECK_CLIP(send(u"normal"_s)==u"ok" && until([]{return !paste::fullscreen();}));
            CHECK_CLIP(clip->holdToStep());
            CHECK_CLIP(send(u"consume-0"_s)==u"ok" && input(u"cancel-v"_s));
            waitMs(450);
            CHECK_CLIP(send(u"inserted"_s).isEmpty() && send(u"keys"_s).isEmpty());
            app.hideClipboard();
            CHECK_CLIP(until(focus));
            QFile marker(work+u"/monitor-called"_s);
            const auto before=QFileInfo(marker).lastModified();
            QTimer armed;
            armed.setInterval(4);
            QObject::connect(&armed,&QTimer::timeout,&armed,[&] {
                if (!shown() || !clip->holding() || !app.m_clipWindow->property("receivedFocus").toBool()) return;
                if (QFile(work+u"/step-armed"_s).open(QIODevice::WriteOnly|QIODevice::NewOnly)) armed.stop();
            });
            armed.start();
            CHECK_CLIP(input(u"cancel-mapped"_s));
            waitMs(300);
            CHECK_CLIP(!clip->holding() && QFileInfo(marker).lastModified()==before);
            CHECK_CLIP(send(u"inserted"_s).isEmpty() && send(u"keys"_s).isEmpty());
            app.hideClipboard();
            CHECK_CLIP(until(focus));
            CHECK_CLIP(send(u"consume-0"_s)==u"ok" && input(u"custom-hold"_s));
            CHECK_CLIP(until([&]{return hidden() && send(u"inserted"_s)==u"one";}));
            return true;
        }
        if (mode=="clipboard-service" || mode=="clipboard-quit") {
            auto touch=[&](const QString& name) { return QFile(work+u'/'+name).open(QIODevice::WriteOnly|QIODevice::NewOnly); };
            setShortcut(true);
            CHECK_CLIP(app.m_winVState==u"on" && touch(u"bound"_s));
            if (mode=="clipboard-service") {
                CHECK_CLIP(until([&]{return QFileInfo::exists(work+u"/restart"_s);},9000));
                CHECK_CLIP(until([&]{return app.m_winVState==u"on" && KGlobalAccel::self()->globalShortcut(instanceId(),u"open6"_s).contains(original.first());}));
                CHECK_CLIP(send(u"plasma-stop"_s)==u"ok");
                setShortcut(false);
                CHECK_CLIP(app.m_winVState==u"failed");
                CHECK_CLIP(send(u"plasma-start"_s)==u"ok");
                CHECK_CLIP(until([&]{return app.m_winVState==u"off" && keys()==original;}));
                setShortcut(true);
                CHECK_CLIP(app.m_winVState==u"on");
                CHECK_CLIP(touch(u"rebound"_s));
            }
            return true;
        }
