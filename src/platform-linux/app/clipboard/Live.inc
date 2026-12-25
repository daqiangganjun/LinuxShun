    static bool clipboard(App& app, const QByteArray& mode)
    {
        const auto work = qEnvironmentVariable("WORK");
        QDBusInterface source(u"org.linuxshun.Test"_s,u"/test"_s,u"org.linuxshun.Test"_s);
        auto send = [&](QString op) {
            QDBusReply<QString> reply = source.call(QDBus::BlockWithGui,u"action"_s,op);
            if (!reply.isValid()) qWarning() << "Test peer failed" << op << reply.error();
            return reply.value();
        };
        auto step = [&](const QString& stage) {
            qInfo() << "Clipboard step" << stage;
            waitMs(280);
            return send(u"shot-"_s+stage) == u"ok";
        };
        auto* store = app.m_clipStore.get();
        auto* clip = app.m_clipboard.get();
        auto* watcher = app.m_clipWatcher.get();
        auto count = [&]{return store->clips().size();};
        auto copy = [&](const QString& op) {
            const auto before = watcher->sequence();
            return send(op) == u"ok" && until([&]{ return watcher->sequence() != before; });
        };
        auto keys = []{return KGlobalAccel::self()->globalShortcut(u"plasmashell"_s,u"show-on-mouse-pos"_s);};
        const QList<QKeySequence> original{QKeySequence(Qt::META|Qt::Key_V),QKeySequence(Qt::META|Qt::Key_F8)};
        auto focus = [&]{return paste::isForeground(paste::foreground()) && send(u"focused"_s)==u"yes";};
        auto shown = [&]{return app.m_clipWindow && app.m_clipWindow->isActive() && app.m_clipWindow->isExposed();};
        auto hidden = [&]{return !app.m_clipWindow || !app.m_clipWindow->isVisible();};
        auto setShortcut = [&](bool on) {
            auto settings = app.m_settings;
            settings.clipboardWinV = on;
            settings.save();
            app.settingsEdited(settings);
        };
#define CHECK_CLIP(test) do { if (!(test)) { qCritical() << "Clipboard test failed" << __LINE__ << #test << count() << watcher->diagnosticStatus() << keys() << app.m_winVState << paste::source() << qApp->focusWindow() << paste::authorized() << paste::modifiersDown() << QGuiApplication::keyboardModifiers() << send(u"keys"_s); return false; } } while (false)
        CHECK_CLIP(source.isValid() && watcher->listening() && store->isOpen());
        if (mode=="clipboard-after") {
            CHECK_CLIP(until([&]{return app.m_winVState==u"on" && !keys().contains(original.front());}));
            CHECK_CLIP(app.m_settings.clipboardWinV && count()==4);
            CHECK_CLIP(until([]{return paste::authorized();}));
            return true;
        }
        CHECK_CLIP(until([&]{return keys() == original && focus();}));
        if (mode=="clipboard-triage") {
            auto* w=app.m_window.data();
            CHECK_CLIP(send(u"consume-0"_s)==u"ok");
            for (auto failure : {"frame","surface","retry","timeout"}) {
                w->setProperty("focusFault",QByteArray(failure));
                QElapsedTimer limit;
                limit.start();
                app.showLauncher();
                CHECK_CLIP(until([&]{ return w->property("focusFailed").toBool(); },1900) && limit.elapsed()<2000);
                // 程序已放开键盘，原窗口何时重新激活由 KWin 决定。
                CHECK_CLIP(until(focus) && input(u"letter"_s));
                CHECK_CLIP(w->isVisible() && !w->isActive() && app.m_launcher->query().isEmpty());
                app.hideLauncher();
            }
            CHECK_CLIP(until([&]{ return send(u"inserted"_s)==u"zzzz"; }));
            // 没取到焦点的窗口留在原处。点一下就能打字，之后点别处照常收起。
            auto lost=[&]{
                w->setProperty("focusFault",QByteArray("timeout"));
                app.showLauncher();
                const bool ok=until([&]{return w->property("focusFailed").toBool();},1900) && until([&]{return focus() && w->isVisible();});
                w->setProperty("focusFault",{});
                return ok;
            };
            CHECK_CLIP(lost() && step(u"30-unfocused"_s));
            app.hideLauncher();
            const auto field=[&]{
                const auto at=LayerShellQt::Window::get(w)->margins();
                return u"click-%1-%2"_s.arg(at.left()+w->width()/3).arg(at.top()+32);
            };
            CHECK_CLIP(lost() && input(field()));
            CHECK_CLIP(until([&]{return w->isActive() && w->property("receivedFocus").toBool();}));
            CHECK_CLIP(input(u"letter"_s) && until([&]{return app.m_launcher->query()==u"z";}));
            CHECK_CLIP(send(u"inserted"_s)==u"zzzz");
            // 测试窗口在搜索框下方露出的部分。
            CHECK_CLIP(input(u"click-%1-%2"_s.arg(w->screen()->size().width()/2).arg(LayerShellQt::Window::get(w)->margins().top()+w->height()+40)));
            CHECK_CLIP(until([&]{return !w->isVisible() && focus();}));
            app.m_launcher->setQuery({});
            // 再按一次快捷键也能取焦。
            CHECK_CLIP(lost());
            app.toggleLauncher(true);
            CHECK_CLIP(until([&]{return w->isVisible() && w->isActive() && w->property("receivedFocus").toBool();}));
            app.hideLauncher();
            CHECK_CLIP(until(focus));
            // 一直没有取焦，换到别的窗口时收起。
            CHECK_CLIP(lost());
            waitMs(400);
            CHECK_CLIP(w->isVisible());
            QProcess other;
            other.start(u"/usr/bin/kdialog"_s,{u"--msgbox"_s,u"Another window"_s});
            CHECK_CLIP(other.waitForStarted() && until([&]{return !w->isVisible();},6000));
            other.kill();
            other.waitForFinished(1500);
            CHECK_CLIP(until(focus));
            CHECK_CLIP(send(u"fullscreen"_s)==u"ok" && until([]{return paste::fullscreen();}));
            app.showLauncher();
            CHECK_CLIP(until([&]{return w->isActive() && w->property("receivedFocus").toBool();}));
            app.showClipboard();
            CHECK_CLIP(until([&]{return shown() && app.m_clipWindow->property("receivedFocus").toBool();}));
            CHECK_CLIP(step(u"handoff"_s));
            CHECK_CLIP(input(u"outside"_s) && until([&]{return hidden() && !w->isVisible();}));
            for (bool keepLauncher : {true,false}) {
                app.showLauncher();
                CHECK_CLIP(until([&]{return w->isActive() && w->property("receivedFocus").toBool();}));
                app.m_launcher->setPinned(keepLauncher);
                app.showClipboard();
                CHECK_CLIP(until([&]{return shown() && app.m_clipWindow->property("receivedFocus").toBool();}));
                clip->setPinned(!keepLauncher);
                CHECK_CLIP(input(u"outside"_s) && until([&]{return focus() && hidden()==keepLauncher && w->isVisible()==keepLauncher;}));
                app.m_launcher->setPinned(false);
                clip->setPinned(false);
                app.hideLauncher();
                app.hideClipboard();
                CHECK_CLIP(until(focus));
            }
            return true;
        }
#include "HostTest.inc"
#include "Faults.inc"
#include "Lifecycle.inc"
        if (mode == "clipboard-exit") {
            app.showClipboardSettings();
            CHECK_CLIP(until([&] {return app.m_settingsEditor && app.m_settingsWindow && app.m_settingsWindow->isExposed();}));
            CHECK_CLIP(!app.m_settingsEditor->clipboardWinV());
            app.m_settingsEditor->setClipboardWinV(true);
            CHECK_CLIP(until([&]{return app.m_winVState==u"on";}));
            CHECK_CLIP(QMetaObject::invokeMethod(app.m_settingsWindow,"showPlace",Q_ARG(QVariant,u"clipboard,1"_s)));
            CHECK_CLIP(step(u"00-settings"_s));
            return true;
        }
        if (mode == "clipboard-recovery") {
            CHECK_CLIP(!app.m_settings.clipboardWinV && count()==4);
            CHECK_CLIP(until([]{return paste::authorized();}) && send(u"restore"_s) == u"ok");
            CHECK_CLIP(step(u"17-recovered"_s));
            auto root = work+u"/restore"_s;
            CHECK_CLIP(QDir().mkpath(root));
            ClipStore old(root+u"/clipboard"_s);
            CHECK_CLIP(old.open(QDateTime::currentMSecsSinceEpoch()));
            CHECK_CLIP(old.add({.text=u"old"_s},QDateTime::currentMSecsSinceEpoch()));
            old.close();
            auto zip = work+u"/clips.zip"_s;
            CHECK_CLIP(clipbackup::pack(store->folder(),zip,u"test"_s,QDateTime::currentDateTime()).problem.isEmpty());
            CHECK_CLIP(cliprestore::prepare(zip,root).problem.isEmpty());
            CHECK_CLIP(cliprestore::apply(root).what == clipbackup::Start::Restored);
            CHECK_CLIP(old.open(QDateTime::currentMSecsSinceEpoch()) && old.clips().size()==4);
            old.close();
            CHECK_CLIP(cliprestore::prepare(zip,root).problem.isEmpty());
            CHECK_CLIP(QFile::link(zip,root+u"/.clipboard-ready/history/images/invalid"_s));
            CHECK_CLIP(cliprestore::apply(root).what == clipbackup::Start::Failed);
            CHECK_CLIP(old.open(QDateTime::currentMSecsSinceEpoch()) && old.clips().size()==4);
            CHECK_CLIP(step(u"18-restored"_s));
            const auto before = watcher->sequence();
            CHECK_CLIP(send(u"exit"_s) == u"ok");
            CHECK_CLIP(until([&]{return watcher->sequence() != before && !paste::foreground();}));
            waitMs(250);
            CHECK_CLIP(count()==4);
            return true;
        }
        CHECK_CLIP(count()==0 && !app.m_settings.clipboardWinV);
        const bool first=mode=="clipboard-main";
        const bool interactions=mode=="clipboard-interact";
        if (first) CHECK_CLIP(step(u"01-disabled"_s));
        CHECK_CLIP(copy(u"alpha"_s) && until([&]{return count()==1;}));
        const auto localized = QLocale().language()==QLocale::Chinese ? u"剪贴板来源"_s : u"Clipboard source"_s;
        CHECK_CLIP(store->clips().front().source == localized && store->clips().front().sourcePath == u"desktop-icon:edit-copy");
        CHECK_CLIP(ClipMatcher(clipSourceWord(localized),store->clips()).matches(store->clips().front()));
        const auto alpha=store->clips().front().id;
        if (first) {
        CHECK_CLIP(step(u"02-text"_s));
        CHECK_CLIP(copy(u"alpha"_s));
        waitMs(150);
        CHECK_CLIP(copy(u"secret"_s));
        waitMs(100);
        CHECK_CLIP(count()==1);
        app.setClipboardPaused(true);
        CHECK_CLIP(copy(u"paused"_s));
        waitMs(160);
        CHECK_CLIP(count()==1);
        app.setClipboardPaused(false);
        clip->ignoreNext();
        CHECK_CLIP(copy(u"skip"_s));
        waitMs(160);
        CHECK_CLIP(count()==1);
        auto options = app.clipboardOptions();
        options.excludedApps.append(paste::source());
        watcher->setOptions(options);
        CHECK_CLIP(copy(u"excluded"_s));
        waitMs(160);
        CHECK_CLIP(count()==1);
        watcher->setOptions(app.clipboardOptions());
        CHECK_CLIP(copy(u"huge"_s));
        waitMs(200);
        CHECK_CLIP(count()==1 && step(u"03-private"_s));
        CHECK_CLIP(copy(u"rtf"_s) && until([&]{return count()==2 && store->clips().front().rtf;}));
        CHECK_CLIP(store->clips().front().text == u"Zebra");
        CHECK_CLIP(step(u"03a-rtf"_s));
        }
        CHECK_CLIP(copy(u"html"_s) && until([&]{return count()==2;}));
        const auto rich = store->clips().front().id;
        CHECK_CLIP(until([&]{return store->clip(rich)->html && store->clip(rich)->rtf;}));
        if (first) CHECK_CLIP(step(u"04-html"_s));
        CHECK_CLIP(copy(u"image"_s) && until([&]{return count()==3;}));
        const auto picture = store->clips().front().id;
        CHECK_CLIP(store->clip(picture)->width==1500);
        if (first) CHECK_CLIP(step(u"05-image"_s));
        CHECK_CLIP(copy(u"files"_s) && until([&]{return count()==4;}));
        const auto files = store->clips().front().id;
        CHECK_CLIP(store->clip(files)->files().size()==2);
        if (first) CHECK_CLIP(step(u"06-files"_s));
        setShortcut(true);
        CHECK_CLIP(app.m_winVState == u"on" && keys().contains(original.back()) && !keys().contains(original.front()));
        if (first) {
        CHECK_CLIP(copy(u"slow"_s));
        QElapsedTimer opening;
        opening.start();
        CHECK_CLIP(input(u"rapid-v"_s) && until(shown));
        qInfo() << "Opening with delayed source (ms)" << opening.elapsed();
        CHECK_CLIP(opening.elapsed()<1900);
        CHECK_CLIP(step(u"07-window"_s));
        CHECK_CLIP(count()==4 && input(u"zebra"_s));
        waitMs(120);
        CHECK_CLIP(until([&]{return clip->items()->count()==1 && clip->items()->idAt(0)==rich;}));
        CHECK_CLIP(input(u"clip-preview"_s) && until([&]{return app.m_clipWindow->width()>clip->listWidth();}));
        CHECK_CLIP(step(u"08-search"_s));
        CHECK_CLIP(app.m_clipPlacement->roomRight() >= app.m_clipWindow->width() - clip->listWidth());
        CHECK_CLIP(input(u"clip-preview"_s) && until([&]{return app.m_clipWindow->width()==clip->listWidth();}));
        bool notified = false;
        QObject::connect(clip,&Clipboard::quickPasteFailed,&source,[&](const QString& msg){notified = msg.contains(u"Ctrl+V");});
        CHECK_CLIP(input(u"enter"_s) && until(hidden) && until(focus) && until([&]{return notified;}));
        CHECK_CLIP(send(u"read"_s)==u"Zebra" && send(u"rich"_s)==u"yes" && send(u"custom"_s)==u"yes" && send(u"keys"_s).isEmpty());
        CHECK_CLIP(step(u"09-copy-only"_s));
        return true;
        }
        auto enable = []{return QMetaObject::invokeMethod(paste::settings(),"enable",Q_ARG(bool,true));};
        CHECK_CLIP(enable() && until([]{return !paste::settings()->property("busy").toBool();}) && !paste::authorized());
        CHECK_CLIP(send(u"grant"_s)==u"ok" && enable() && until([]{return paste::authorized();}));
        if (mode=="clipboard-crash") {
            CHECK_CLIP(app.m_settings.saveChecked());
            ::_exit(37);
        }
        const auto ctrlV = u"29,47,-47,-29"_s;
        auto open = [&] { return input(u"meta-v"_s) && until(shown); };
        if (!interactions) {
        CHECK_CLIP(step(u"10-authorization"_s));
        CHECK_CLIP(open());
        CHECK_CLIP(input(u"clip-preview"_s) && until([&]{return app.m_clipWindow->width()>clip->listWidth();}));
        CHECK_CLIP(step(u"11-preview"_s));
        CHECK_CLIP(input(u"clip-preview"_s) && until([&]{return app.m_clipWindow->width()==clip->listWidth();}));
        clip->paste(clip->items()->rowOf(rich),true);
        CHECK_CLIP(clip->target()!=nullptr);
        CHECK_CLIP(until(hidden) && until(focus) && until([&]{return send(u"keys"_s)==ctrlV;}));
        CHECK_CLIP(send(u"read"_s)==u"Zebra" && send(u"rich"_s)==u"no" && send(u"custom"_s)==u"no" && count()==4);
        CHECK_CLIP(step(u"12-plain"_s));
        CHECK_CLIP(open());
        clip->setShiftInsertApps({u"org.linuxshun.source"_s});
        clip->setRestoresAfterPaste(true);
        clip->paste(clip->items()->rowOf(files),false);
        CHECK_CLIP(until(hidden) && until(focus) && until([&]{return send(u"keys"_s)==ctrlV+u",42,110,-110,-42"_s;}));
        CHECK_CLIP(send(u"uris"_s)==u"2");
        CHECK_CLIP(until([&]{return send(u"read"_s)==u"Zebra";}));
        CHECK_CLIP(step(u"13-restored-value"_s));
        clip->setRestoresAfterPaste(false);
        clip->setShiftInsertApps({});
        CHECK_CLIP(open());
        clip->paste(clip->items()->rowOf(picture),false);
        CHECK_CLIP(until(hidden) && until(focus) && until([&]{return send(u"keys"_s).endsWith(ctrlV);}));
        CHECK_CLIP(send(u"pixels"_s)==u"yes" && count()==4);
        CHECK_CLIP(step(u"14-pixels"_s));
        return true;
        }
        CHECK_CLIP(open());
        CHECK_CLIP(clip->items()->rowOf(alpha)>=0);
        CHECK_CLIP(clip->setText(alpha,u"edited"_s));
        clip->togglePin(clip->items()->rowOf(alpha));
        clip->toggleSelected(clip->items()->rowOf(rich));
        clip->toggleSelected(clip->items()->rowOf(alpha));
        CHECK_CLIP(step(u"15-selected"_s));
        CHECK_CLIP(send(u"clear"_s)==u"ok");
        clip->paste(-1,false);
        CHECK_CLIP(until(hidden) && until(focus) && until([&]{return send(u"read"_s).remove(u'\r')==u"Zebra\nedited";}));
        CHECK_CLIP(until([&]{return send(u"keys"_s)==ctrlV;}));
        CHECK_CLIP(open());
        clip->setQuery(u"first.txt"_s);
        CHECK_CLIP(until([&]{return clip->items()->count()==1 && clip->items()->idAt(0)==files;}));
        CHECK_CLIP(step(u"15a-file-drag"_s));
        CHECK_CLIP(input(u"clip-drag"_s));
        CHECK_CLIP(until([&]{return send(u"dropped"_s)==u"2";}));
        CHECK_CLIP(until(hidden) && until(focus));
        CHECK_CLIP(send(u"clear"_s)==u"ok");
        clip->setHoldToStep(true);
        CHECK_CLIP(input(u"hold-v"_s) && until(hidden) && until(focus) && until([&]{return send(u"keys"_s)==ctrlV;}));
        clip->setHoldToStep(false);
        CHECK_CLIP(step(u"15b-held"_s));
        CHECK_CLIP(send(u"clear"_s)==u"ok" && open());
        clip->setPinned(true);
        clip->paste(clip->items()->rowOf(alpha),false);
        CHECK_CLIP(until(focus) && !hidden() && until([&]{return send(u"keys"_s)==ctrlV;}));
        clip->paste(clip->items()->rowOf(rich),false);
        CHECK_CLIP(until([&]{return send(u"keys"_s)==ctrlV+u','+ctrlV;}) && !hidden());
        CHECK_CLIP(step(u"15b-pinned"_s));
        clip->close();
        CHECK_CLIP(until(hidden) && until(focus));
        CHECK_CLIP(send(u"clear"_s)==u"ok" && send(u"terminal"_s)==u"ok");
        CHECK_CLIP(until([&]{return paste::source()==u"org.kde.konsole" && focus();}));
        CHECK_CLIP(open());
        clip->paste(clip->items()->rowOf(rich),false);
        CHECK_CLIP(until(hidden) && until(focus) && until([&]{return send(u"keys"_s)==u"29,42,47,-47,-42,-29";}));
        CHECK_CLIP(step(u"15c-terminal"_s));
        CHECK_CLIP(send(u"source"_s)==u"ok" && until([&]{return paste::source()==u"org.linuxshun.source";}));
        setShortcut(false);
        CHECK_CLIP(until([&]{return keys()==original;}));
        CHECK_CLIP(step(u"16-returned"_s));
        return true;
#undef CHECK_CLIP
    }
