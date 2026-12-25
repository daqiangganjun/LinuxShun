if (mode.startsWith("installed-")) {
    QDBusInterface source(u"org.linuxshun.Test"_s,u"/test"_s,u"org.linuxshun.Test"_s);
    auto send = [&](const QString& op) {
        QDBusReply<QString> reply = source.call(QDBus::BlockWithGui,u"action"_s,op);
        return reply.value();
    };
    const auto screens = work + u"/screens/"_s;
    auto snapshot = [&](const QString& name){
        waitMs(name.endsWith(u"-menu") ? 750 : 100);
        return checkLauncher(app) && input(u"snapshot"_s) && QFile::rename(work+u"/desktop.png"_s,screens+name+u".png"_s);
    };
    auto* clip = app.m_clipboard.get();
    auto* store = app.m_clipStore.get();
    auto external = [&]{return paste::isForeground(paste::foreground()) && send(u"focused"_s)==u"yes";};
    auto shown = [&]{return app.m_clipWindow && app.m_clipWindow->isActive() && app.m_clipRevealedAt;};
    auto menu = [&](QStringView label) -> QAction* {
        for (auto* a : d.menu->findChildren<QAction*>())
            if (a->text().startsWith(label) && a->isEnabled()) return a;
        return nullptr;
    };
    auto frame = [&]{return qApp->property("overlayFrame").toLongLong();};
    VERIFY(source.isValid() && app.m_pluginHost);
#include "PluginFlow.inc"
#include "LibraryFlow.inc"
    VERIFY(until([&]{return hidden() && w->property("prewarmed").toBool() && d.shortcuts.contains(400);},9000));
    if (mode=="installed-commands") {
        auto file=work+u"/alpha space.png"_s, next=work+u"/next.png"_s;
        QImage image(360,210,QImage::Format_RGB32);
        image.fill(Qt::white);
        {
            QPainter painter(&image);
            painter.setFont(QFont(u"Sans"_s,32));
            painter.drawText(image.rect(),Qt::AlignCenter,u"LinuxShun"_s);
        }
        VERIFY(image.save(file) && image.save(next));
        VERIFY(until([&]{app.prefetchTrayMenus();return menu(u"关闭全部贴图")!=nullptr;}));
        menu(u"关闭全部贴图")->trigger();
        VERIFY(until([&]{app.prefetchTrayMenus();return menu(u"关闭全部贴图")==nullptr;}));
        VERIFY(second({u"--pin"_s,file,next}));
        VERIFY(until([&]{app.prefetchTrayMenus();return menu(u"关闭全部贴图")!=nullptr;}));
        VERIFY(snapshot(u"pin"_s));
        menu(u"关闭全部贴图")->trigger();
        VERIFY(second({u"--hang"_s,file,next}));
        waitMs(400);
        VERIFY(snapshot(u"hang"_s));
        VERIFY(second({u"--read-text"_s,file}));
        QFile events(Settings::dataDir()+u"/plugins.log"_s);
        VERIFY(until([&]{
            if (!events.open(QIODevice::ReadOnly)) return false;
            const auto data=events.readAll();events.close();
            return data.contains("text read in") && data.contains("360x210");
        },8000));
        VERIFY(snapshot(u"read-text"_s));
        VERIFY(second({u"linuxshun://settings/health"_s}) && until([&]{return app.m_settingsWindow && app.m_settingsWindow->isActive();}));
        VERIFY(snapshot(u"uri-settings"_s));
        return true;
    }
    if (mode=="installed-clip" && !external()) {
        VERIFY(input(u"left"_s));
        if (!until(external)) {
            qWarning() << "Clipboard peer focus" << send(u"focused"_s) << paste::source();
            VERIFY(false);
        }
    }
#include "EntryAudit.inc"
    if (mode=="installed-clip") {
        VERIFY(send(u"grant"_s)==u"ok" && QMetaObject::invokeMethod(paste::settings(),"enable",Q_ARG(bool,true)));
        VERIFY(until([]{return paste::authorized();}));
        auto settings=app.m_settings;
        settings.clipboardWinV=true;
        // 同 SettingsEditor::commit 一样先保存，常驻插件的配置通知会触发重读。
        VERIFY(settings.saveChecked());
        app.settingsEdited(settings);
        app.reloadSettings();
        VERIFY(app.m_settings.clipboardWinV && app.m_winVState==u"on");
        VERIFY(send(u"merge-paste-2026"_s)==u"ok" && until([&]{return !store->clips().empty();}));
        VERIFY(send(u"consume-0"_s)==u"ok" && input(u"meta-v"_s) && until(shown));
        VERIFY(snapshot(u"14-clipboard"_s));
        VERIFY(input(u"enter"_s) && until(external) && until([&]{return send(u"inserted"_s)==u"merge-paste-2026";}));
        VERIFY(snapshot(u"15-pasted"_s));
        VERIFY(until([]{return qApp->property("overlayReady").toBool();}));
        QProcess hotkey;
        hotkey.start(qEnvironmentVariable("INPUT_TOOL"),{u"first-capture"_s});
        VERIFY(hotkey.waitForStarted() && until([&]{return frame()>0 && hotkey.state()==QProcess::NotRunning;}));
        const auto start=hotkey.readAllStandardOutput().trimmed().toLongLong();
        const auto latency=frame()-start;
        qInfo() << "First capture from hotkey to first frame (us)" << latency;
        VERIFY(start>0 && latency>0 && latency<=150000);
        VERIFY(input(u"region"_s) && snapshot(u"16-first-overlay"_s) && input(u"enter"_s));
        VERIFY(until([&]{return !store->clips().empty() && store->clips().front().screenshot && external();}));
        const auto id=store->clips().front().id;
        VERIFY(until([&]{return !store->imagePending(id) && app.m_clipWatcher->sequence()!=0;}));
        auto received = [&]{
            const auto* entry=store->clip(id);
            return entry && send(u"received-image"_s)==QStringLiteral("%1x%2").arg(entry->width).arg(entry->height)
                && QImage(work+u"/received.png"_s).convertToFormat(QImage::Format_RGB32)
                    == QImage(store->imagePath(id)).convertToFormat(QImage::Format_RGB32);
        };
        VERIFY(until(received));
        VERIFY(QFile::copy(work+u"/received.png"_s,screens+u"17-independent.png"_s));
        const auto previous=app.m_clipWatcher->sequence();
        VERIFY(send(u"sentinel"_s)==u"ok" && until([&]{return previous!=app.m_clipWatcher->sequence();}));
        auto reset=std::make_shared<bool>(false);
        app.m_clipWatcher->readPlainText([reset](auto text){*reset=text && *text==u"sentinel";});
        VERIFY(until([&]{return *reset;}));
        auto history = [&]{
            if (!input(u"move"_s) || !until(visible)) return false;
            launcher->setScope(Launcher::All);
            launcher->setQuery(u"jt "_s);
            return until([&]{return launcher->results()->count() && launcher->results()->at(0)->clipId==id;});
        };
        VERIFY(history() && snapshot(u"18-jt"_s));
        launcher->trigger(0,Launcher::CopyItem);
        app.hideLauncher();
        VERIFY(until(external) && until(received));
        VERIFY(send(u"clear"_s)==u"ok" && history() && input(u"enter"_s) && until(hidden));
        VERIFY(until([&]{return send(u"keys"_s)==u"29,47,-47,-29";}) && until(received));
        VERIFY(input(u"meta-v"_s) && until(shown));
        VERIFY(clip->items()->idAt(0)==id);
        clip->trigger(0,Clipboard::PinImage);
        app.hideClipboard();
        VERIFY(until([&]{app.prefetchTrayMenus(); return menu(u"关闭全部贴图")!=nullptr;}));
        VERIFY(snapshot(u"19-clipboard-pin"_s));
        menu(u"关闭全部贴图")->trigger();
        VERIFY(until(external) && history());
        launcher->trigger(0,Launcher::EditPicture);
        VERIFY(until(hidden));
        auto editAndCopy = [&](const QString& name) {
            if (!until([]{return qApp->property("editorShown").toBool();}) || !snapshot(name)) return false;
            const auto sequence=app.m_clipWatcher->sequence();
            return input(u"enter"_s) && until([&]{return app.m_clipWatcher->sequence()!=sequence
                && !qApp->property("editorShown").toBool() && external();}) && until(received);
        };
        VERIFY(editAndCopy(u"20-jt-edit"_s));
        VERIFY(input(u"meta-v"_s) && until(shown) && clip->items()->idAt(0)==id);
        clip->trigger(0,Clipboard::EditImage);
        VERIFY(editAndCopy(u"20-clipboard-edit"_s));
        app.showTrayMenu();
        VERIFY(menu(u"退出"));
        QTimer::singleShot(0,menu(u"退出"),&QAction::trigger);
        return true;
    }
    if (mode=="installed-readers" || mode=="installed-scroll") {
        QProcess page;
        page.start(qEnvironmentVariable("INPUT_TOOL"),{u"page"_s});
        VERIFY(page.waitForStarted());
        const auto stop=qScopeGuard([&]{page.terminate();page.waitForFinished(2000);});
        VERIFY(until([]{return qApp->property("overlayReady").toBool();}));
        waitMs(300);
        if (mode=="installed-scroll") {
            app.showTrayMenu();
            VERIFY(menu(u"长截图"));
            menu(u"长截图")->trigger();
            VERIFY(until([&]{return frame()>0;}) && input(u"page-region"_s));
            waitMs(500);
            VERIFY(snapshot(u"24-long-start"_s));
            VERIFY(input(u"wheel"_s) && snapshot(u"25-long-scrolled"_s));
            VERIFY(input(u"copy"_s));
            VERIFY(until([&]{return send(u"received-image"_s)==u"650x1060";}));
            const auto copied=QImage(work+u"/received.png"_s).convertToFormat(QImage::Format_RGB32);
            VERIFY(copied==QImage(work+u"/page.png"_s).convertToFormat(QImage::Format_RGB32).copy(15,20,650,1060));
            VERIFY(copied.save(screens+u"26-long-result.png"_s));
            return true;
        }
        VERIFY(input(u"read-text"_s) && until([&]{return frame()>0;}) && input(u"page-region"_s));
        VERIFY(until([&]{return send(u"read"_s).contains(u"长截图");},8000));
        VERIFY(snapshot(u"21-screen-ocr"_s));
        const auto before=frame();
        VERIFY(input(u"capture"_s) && until([&]{return frame()>before;}) && input(u"page-region"_s) && input(u"enter"_s));
        VERIFY(until([&]{return !store->clips().empty() && store->clips().front().screenshot && store->clips().front().ocr.contains(u"长截图");},8000));
        VERIFY(input(u"clipboard"_s) && until(shown) && snapshot(u"22-clipboard-ocr"_s));
        clip->trigger(0,Clipboard::ReadImage);
        VERIFY(until([&]{return !app.m_clipWindow->isVisible();}));
        waitMs(1200);
        VERIFY(snapshot(u"23-read-picture"_s));
        return true;
    }
}
