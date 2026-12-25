if (mode == "review") {
    bool good = true;
    const auto check = [&](const char* id, bool ok) {
        good &= ok;
        qInfo("Review %s %s", id, ok ? "PASS" : "FAIL");
    };
    const auto put = [](const QString& path, QByteArray text) {
        QFile f(path);
        return f.open(QIODevice::WriteOnly | QIODevice::NewOnly) && f.write(text)==text.size();
    };
    const auto dir = work + u"/saves"_s;
    VERIFY(QDir().mkpath(dir));
    const auto saved = dir + u"/favorites.json"_s;
    Favorites book(saved);
    QStringList entries;
    for (auto name : {"a", "b", "c"}) {
        auto path = work + u'/' + QString::fromLatin1(name);
        entries << path;
        VERIFY(book.add({.kind=Favorite::Kind::File,.path=path,.name=QString::fromLatin1(name)}));
    }
    VERIFY(QDir(work).rename(u"saves"_s, u"paused"_s) && put(dir,"busy"));
    const auto path = book.items().front().path;
    int updates=0;
    QObject::connect(&book,&Favorites::changed,&book,[&] { ++updates; });
    app.showSettings();
    auto* editor=app.m_settingsEditor.data();
    VERIFY(editor);
    FavoritesSettings picker(editor);
    picker.setStore(&book);
    picker.removeStable(path);
    picker.removeStable(path);
    check("01-view", picker.visibleItems().size() == 2 && !picker.message().isEmpty());
    VERIFY(QFile::remove(dir) && QDir(work).rename(u"paused"_s, u"saves"_s));
    check("01", updates > 0 && book.items().size()==2 && until([&] {
        Favorites disk(saved);
        disk.load();
        return !disk.contains(path) && disk.contains(entries[1]) && disk.contains(entries[2]);
    },5500));
    const auto offline = work + u"/missing/Note.AppImage"_s;
    Favorite appItem{.kind=Favorite::Kind::App,.path=offline,.name=u"Notes"_s,.keyword=u"nn"_s};
    appItem.hotkey=u"Ctrl+Alt+N"_s;
    appItem.group=u"mobile"_s;
    auto read=readFavoritesFile(writeFavoritesFile({appItem},{},{{u"mobile"_s,u"Mobile"_s}}));
    const auto fileName=work+u"/offline.json"_s;
    VERIFY(put(fileName,writeFavoritesFile({appItem},{},{{u"mobile"_s,u"Mobile"_s}})));
    Favorites diskApps(fileName);
    diskApps.load();
    VERIFY(diskApps.add({.kind=Favorite::Kind::File,.path=entries.back(),.name=u"added"_s}));
    Favorites reloaded(fileName);
    reloaded.load();
    check("02",read && read->favorites==FavoriteList{appItem} && reloaded.items().contains(appItem) && reloaded.groups().size()==1);
    check("08", isListedProgram(offline) && isListedProgram(work + u"/unmounted/executable"_s));
    auto settings = app.m_settings;
    const auto disk=work + u"/nested"_s, excluded=disk + u"/home"_s, usb=disk + u"/usb"_s;
    VERIFY(QDir().mkpath(excluded) && QDir().mkpath(usb));
    const QList<LinuxVolume> volumes{{disk,false},{excluded,false},{usb,true}};
    settings.indexScope = u"drives"_s;
    settings.selectedDrives = QStringList{disk,usb};
    settings.includeRemovableDrives = false;
    IndexService::Options options;
    selectRoots(options,settings,volumes);
    Crawler crawler(options.rules);
    VERIFY(put(excluded+u"/outside.txt"_s,"outside") && put(usb+u"/blocked.txt"_s,"blocked") && put(disk+u"/ok.txt"_s,"ok"));
    IndexService tree(work+u"/nested-db"_s,options);
    tree.start();
    VERIFY(until([&]{return tree.state()==IndexService::State::Ready && !tree.isRefreshing();}));
    {
        const auto index=tree.index();
        auto lock=index->readLock();
        VERIFY(index->findPath((disk+u"/ok.txt"_s).toStdWString())!=kNoEntry);
        VERIFY(index->findPath((excluded+u"/outside.txt"_s).toStdWString())==kNoEntry);
        VERIFY(index->findPath((usb+u"/blocked.txt"_s).toStdWString())==kNoEntry);
    }
    tree.shutdown();
    check("03", crawler.isExcludedPath(excluded.toStdWString()) && crawler.isExcludedPath(usb.toStdWString()));
    auto defaults = Settings::defaults();
    auto home = QDir::homePath();
    Crawler rules(defaults.crawlRules());
    check("09", defaults.indexFolders == QStringList{home} && rules.isExcludedPath((home+u"/.cache"_s).toStdWString())
        && rules.isExcludedDir((home+u"/project/node_modules"_s).toStdWString(),L"node_modules")
        && !rules.isExcludedPath((home+u"/.config"_s).toStdWString()));
    const auto content=work+u"/owned/linefind.txt"_s;
    VERIFY(put(content,"first\nlinevalue\n"));
    auto done=std::make_shared<std::atomic<int>>(0);
    contentopen::open(content,2,[done](bool ok){ *done = ok ? 1 : -1; });
    check("04", until([&]{return done->load()!=0;}) && done->load()==1 && until([&]{return QFileInfo::exists(work+u"/opened"_s);}));
    const auto shortcut=work+u"/target.desktop"_s;
    VERIFY(put(shortcut,("[Desktop Entry]\nName=Test entry\nType=Application\nExec="+work.toUtf8()+"/tools/desktop-program \"argument with spaces\" %%\nPath="+work.toUtf8()+"/owned\n")));
    check("13", launchDesktop(shortcut) && until([&]{return QFileInfo::exists(work+u"/program-started"_s);}));
    const auto contents=[&](QString name){
        QFile output(work+u'/' + name + u".args"_s);
        return output.open(QIODevice::ReadOnly) ? output.readAll() : QByteArray{};
    };
    for (const auto& editorName : {u"kate"_s,u"code"_s}) {
        const auto source=work + (editorName==u"kate" ? u"/line number.c"_s : u"/line number.py"_s);
        VERIFY(put(source,"first\nsecond\n"));
        contentopen::open(source,2,[](bool){});
        const auto args=editorName==u"kate" ? "--line\n2\n"+source.toUtf8() : "--goto\n"+source.toUtf8()+":2";
        check(qPrintable(editorName),until([&]{return contents(editorName).contains(args);},1600));
    }
    ActivationTarget activation;
    auto session=QDBusConnection::sessionBus();
    VERIFY(session.registerObject(u"/org/linuxshun/TestActivation"_s,&activation,QDBusConnection::ExportAllSlots));
    VERIFY(session.registerService(u"org.linuxshun.TestActivation"_s));
    const auto service=work + u"/org.linuxshun.TestActivation.desktop"_s;
    VERIFY(put(service,"[Desktop Entry]\nName=Activation\nType=Application\nExec=/usr/bin/false\nDBusActivatable=true\n"));
    check("13-dbus",launchDesktop(service) && until([&]{return activation.activated;},2000));
    for (auto name : {u"flatpak"_s,u"snap"_s}) {
        const auto file=work+u'/' + name + u".desktop"_s;
        VERIFY(put(file,"[Desktop Entry]\nName=Desktop test\nType=Application\nExec="+name.toUtf8()+" run sample.app %U\n"));
        check(qPrintable(name),launchDesktop(file) && until([&]{return contents(name).contains("run\nsample.app");}));
    }
    const auto terminal=work+u"/term.desktop"_s;
    VERIFY(put(terminal,"[Desktop Entry]\nName=Terminal\nType=Application\nExec=/usr/bin/true --desktop-review\nTerminal=true\n"));
    check("13-terminal",launchDesktop(terminal) && until([&]{
        for (auto exe : {u"konsole"_s,u"gnome-terminal"_s,u"xdg-terminal-exec"_s,u"xterm"_s,u"x-terminal-emulator"_s})
            if (contents(exe).contains("--desktop-review")) return true;
        return false;
    },1800));
    VERIFY(launchDesktop(work+u"/tools/sample.AppImage"_s));
    const auto places=app.m_places->places();
    auto location=[&](QStringView k) {return std::ranges::any_of(*places,[&](auto& p){return p.key==k;});};
    check("20", location(u"linuxshun/this-pc") && location(u"winshun/recycle-bin")
        && std::ranges::any_of(*places,[](auto& p){return p.command.startsWith(u"kcmshell6 ");})
        && std::ranges::any_of(*places,[](auto& p){return isOwnPlace(p);}));
    const auto plugin=u"linuxshun.capture"_s;
    auto& keys = *app.m_pluginKeyRelay;
    const auto chord = u"Ctrl+Alt+F7"_s;
    VERIFY(keys.replace(plugin,{chord}).isEmpty());
    keys.setSuspended(true);
    QAction occupied;
    occupied.setObjectName(u"review-taken"_s);
    occupied.setProperty("componentName",u"review-foreign"_s);
    VERIFY(KGlobalAccel::self()->setShortcut(&occupied,{QKeySequence(chord)},KGlobalAccel::NoAutoloading));
    auto conflicts=keys.setSuspended(false);
    KGlobalAccel::self()->removeAllShortcuts(&occupied);
    check("14", !conflicts[plugin].isEmpty() && until([&]{return d.shortcuts.contains(400) && keys.errors().isEmpty();}));
    keys.remove(plugin);
    app.m_settingsWindow->hide();
    app.showLauncher();
    VERIFY(until(visible));
    launcher->setScope(Launcher::Files);
    launcher->setQuery(u"linefind"_s);
    VERIFY(until([&]{return launcher->results()->count() && launcher->results()->at(0)->path==content;}));
    const auto special=u"  CON:a\\b. "_s;
    VERIFY(launcher->beginRename(0));
    VERIFY(!launcher->finishRename(u".."_s) && !launcher->finishRename(u"a/b"_s)
        && !launcher->finishRename(QString(86,QChar(0x4e00))));
    launcher->cancelRename();
    check("19",launcher->beginRename(0) && launcher->finishRename(special)
        && until([&]{return QFileInfo::exists(work+u"/owned/"_s+special);}));
    app.hideLauncher();
    app.showSettings();
    VERIFY(until([&] {return app.m_index->state() == IndexService::State::Ready && !app.m_index->isRefreshing();}));
    const auto scopeFile = app.m_settings.indexDir() + u"/scope.json"_s;
    const auto held = scopeFile + u".old"_s;
    VERIFY(app.m_index->saveSnapshot() && QFile::rename(scopeFile,held) && QDir().mkdir(scopeFile));
    const bool failed = !app.m_index->saveSnapshot();
    waitMs(150);
    const auto reported = !editor->indexFolderProblem().isEmpty();
    VERIFY(QDir().rmdir(scopeFile) && QFile::rename(held,scopeFile));
    const auto recovered = app.m_index->saveSnapshot();
    check("18",failed && reported && recovered && until([&] {return editor->indexFolderProblem().isEmpty();}));
    const auto revision=[&]{return app.property("rootRevision").toInt();};
    auto rev=revision();
    QFile table(work+u"/mountinfo"_s);
    VERIFY(table.open(QIODevice::WriteOnly | QIODevice::Append));
    table.write("11 10 8:2 / "+work.toUtf8()+"/owned rw - ext4 /dev/example2 rw\n");
    table.close();
    VERIFY(until([&]{return revision()>rev && selectableVolumes().size()==2;}));
    rev=revision();
    auto wake=QDBusMessage::createSignal(u"/org/freedesktop/login1"_s,u"org.freedesktop.login1.Manager"_s,u"PrepareForSleep"_s);
    wake << false;
    VERIFY(QDBusConnection::sessionBus().send(wake));
    VERIFY(until([&]{return revision()>rev;}));
    editor->setAllDrives(false);
    editor->setDriveSelected(u"/"_s,false);
    auto blocked=work+u"/blocked"_s;
    VERIFY(QDir().mkpath(blocked));
    emit launcher->folderAddRequested(blocked);
    check("10", !app.m_settings.indexFolders.contains(blocked));
    check("07", !app.property("mountsOnGuiThread").toBool() && app.property("mountSnapshotReady").toBool());
    check("11", app.property("watchingMounts").toBool() && app.property("watchingResume").toBool());
    VERIFY(until([&]{return watcher && !watcher->service.isEmpty();}));
    auto bus=QDBusConnection::sessionBus();
    VERIFY(bus.unregisterService(u"org.kde.StatusNotifierWatcher"_s));
    waitMs(150);
    watcher->service.clear();
    VERIFY(bus.registerService(u"org.kde.StatusNotifierWatcher"_s));
    check("15-tray",until([]{return !watcher->service.isEmpty();}));
    check("A", phosphor::forSegoe(QString(QChar(0xe76b))).has_value());
    const auto pluginIcon=FileIconProvider::pluginIconUrl(plugin,u"glyph:U+E722"_s,false);
    check("B",pluginIcon != FileIconProvider::pluginIconUrl(plugin,u"glyph:U+EA86"_s,false));
    return good;
}
