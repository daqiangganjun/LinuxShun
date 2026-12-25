if (mode == "installed") {
    const auto root = work + u"/owned"_s;
    const auto plugin = u"linuxshun.capture"_s;
    VERIFY(app.m_pluginHost);
    auto state = [&]{ return app.m_pluginHost->state(plugin); };
    auto image = [&](QString name) {
        waitMs(180);
        if (!checkLauncher(app) || !input(u"snapshot"_s)) return false;
        qInfo() << "Installed session" << name;
        return QFile::rename(work + u"/desktop.png"_s, work + u"/screens/"_s + name + u".png"_s);
    };
    auto put = [](const QString& path, QByteArray bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly|QIODevice::NewOnly) && file.write(bytes) == bytes.size();
    };
    auto opened = [&](const QString& file, const QString& expected) {
        QFile got(work + u'/' + file + u".result"_s);
        return got.open(QIODevice::ReadOnly) && got.readAll() == expected.toUtf8();
    };
    auto hasRoot = [&](const QString& path) {
        const auto roots = app.m_index->volumeRoots();
        return std::ranges::find(roots,path.toStdWString()) != roots.end();
    };
    auto* rows = launcher->results();
    auto row = [&](const QString& path) {
        for (int i=0; i<rows->count(); ++i) if (rows->at(i)->path == path) return i;
        return -1;
    };
    auto visibleFile = [&](const QString& path) { return row(path)>=0; };
    VERIFY(until([&]{return hidden() && w->property("prewarmed").toBool();}, 10000));
    qInfo() << "Capture state" << int(state().status) << state().error << state().pid << d.shortcuts.keys();
    VERIFY(posix::idleAvailable() && app.m_index->thread() != qApp->thread());
    VERIFY(until([&]{return app.m_index->state()==IndexService::State::Ready;}));
    for (const auto& folder : app.m_index->volumeRoots()) qInfo() << "Index root" << QString::fromStdWString(folder);
    VERIFY(hasRoot(root) && app.m_index->volumeRoots().size()==1);
    VERIFY(input(u"move"_s) && until(visible));
    VERIFY(until([&]{return !d.latency.empty();}));
    qInfo() << "Warmed moving Ctrl frame (ms)" << d.latency.front();
    VERIFY(d.latency.front() <= 150);
    VERIFY(image(u"01-ctrl"_s));
    VERIFY(input(u"away"_s));
    const auto file = root + u"/orbitquartz.txt"_s;
    const auto renamed = root + u"/orbitcopper.txt"_s;
    const auto sibling = root + u"/extra/orbitsecond.txt"_s;
    const auto added = work + u"/added"_s;
    const auto outside = added + u"/orbitmore.txt"_s;
    VERIFY(put(file,"sundialviolet text") && put(sibling,"short") && put(outside,"out"));
    launcher->setScope(Launcher::Files);
    launcher->setQuery(u"orbit"_s);
    VERIFY(until([&]{return visibleFile(file) && visibleFile(sibling);}, 7000));
    VERIFY(!visibleFile(outside));
    launcher->setSort(Launcher::LargestFirst);
    VERIFY(until([&]{ return visibleFile(file) && row(file)<row(sibling); }));
    VERIFY(image(u"02-files"_s));
    launcher->setSort(Launcher::SmallestFirst);
    VERIFY(until([&]{ return visibleFile(sibling) && row(sibling)<row(file); }));
    app.setPanel(true);
    VERIFY(launcher->panel());
    launcher->setFolderFilter(root + u"/extra"_s);
    VERIFY(until([&]{return visibleFile(sibling) && !visibleFile(file);}));
    VERIFY(image(u"03-filter"_s));
    launcher->setFolderFilter({});
    app.setPanel(false);
    launcher->setScope(Launcher::Content);
    launcher->setQuery(u"sundialviolet"_s);
    VERIFY(until([&]{return visibleFile(file);}, 8000));
    VERIFY(image(u"04-content"_s));
    VERIFY(row(file)==0 && rows->at(0)->line > 0);
    VERIFY(input(u"enter"_s) && until(hidden));
    VERIFY(until([&]{return opened(u"open"_s,file);}));
    VERIFY(QFile::remove(work + u"/open.result"_s));
    waitMs(500);
    VERIFY(input(u"esc"_s));
    VERIFY(input(u"move"_s) && until(visible));
    launcher->setScope(Launcher::Files);
    launcher->setQuery(u"orbitquartz"_s);
    VERIFY(until([&]{return row(file)==0;}));
    VERIFY(input(u"enter"_s) && until(hidden));
    VERIFY(until([&]{return opened(u"open"_s,file);}));
    waitMs(600);
    VERIFY(image(u"05-open"_s));
    VERIFY(input(u"move"_s) && until(visible));
    launcher->setScope(Launcher::Files);
    launcher->setQuery(u"orbit"_s);
    VERIFY(until([&]{return visibleFile(file);}));
    VERIFY(input(u"away"_s) && until([&]{return !launcher->pointerOnRows();}));
    VERIFY(QFile::rename(file,renamed));
    VERIFY(until([&]{return !visibleFile(file) && visibleFile(renamed);}));
    VERIFY(image(u"06-renamed"_s));
    VERIFY(QFile::remove(renamed));
    VERIFY(until([&]{return !visibleFile(renamed) && visibleFile(sibling);}));
    launcher->trigger(row(sibling), Launcher::ExcludeFolder);
    VERIFY(until([&]{return !visibleFile(sibling) && app.m_settings.excludedPaths.contains(root + u"/extra"_s);}));
    emit launcher->folderAddRequested(added);
    VERIFY(until([&]{return hasRoot(added) && visibleFile(outside) && !visibleFile(sibling);}, 8000));
    VERIFY(image(u"07-index-scope"_s));
    launcher->setScope(Launcher::All);
    launcher->setQuery(u"zisefeichuan"_s);
    VERIFY(until([&]{return rows->count() && rows->at(0)->name == u"紫色飞船";}));
    VERIFY(image(u"08-app"_s));
    VERIFY(input(u"enter"_s) && until([&]{return hidden() && QFileInfo::exists(work + u"/app-started"_s);}));
    VERIFY(input(u"move"_s) && until(visible));
    launcher->setQuery(u"lanya"_s);
    VERIFY(until([&]{return rows->count() && rows->at(0)->isPlace() && rows->at(0)->name == u"蓝牙";}));
    VERIFY(image(u"09-kcm"_s));
    VERIFY(input(u"enter"_s) && until([&]{return hidden() && opened(u"systemsettings"_s,u"kcm_bluetooth"_s);}));
    VERIFY(state().status == plugin::Host::State::Status::Running && d.shortcuts.contains(400));
    app.showTrayMenu();
    VERIFY(std::ranges::any_of(d.menu->actions(), [](auto* a){return a->menu() && !a->menu()->actions().empty();}));
    VERIFY(input(u"move"_s) && until(visible));
    launcher->setQuery(u"截图"_s);
    VERIFY(until([&]{return rows->count() && rows->at(0)->isPlugin();}));
    VERIFY(image(u"10-capture-command"_s));
    QElapsedTimer captureStart;
    captureStart.start();
    VERIFY(input(u"enter"_s) && until(hidden));
    qInfo() << "Launcher hidden after Enter (ms)" << captureStart.elapsed();
    waitMs(900);
    VERIFY(input(u"region"_s) && image(u"10-search-capture"_s));
    VERIFY(input(u"esc"_s));
    waitMs(180);
    VERIFY(input(u"esc"_s));
    waitMs(260);
    app.showPluginSettings(plugin);
    VERIFY(until([&]{return app.m_settingsWindow && app.m_settingsWindow->isExposed();}));
    waitMs(700);
    VERIFY(image(u"11-plugin"_s));
    VERIFY(app.m_settingsEditor);
    VERIFY(!app.m_settingsEditor->indexScopeStatus().isEmpty());
    VERIFY(app.m_settingsEditor->indexFolder() == Settings::dataDir() + u"/index"_s);
    VERIFY(!app.m_index->property("storageError").toBool() && app.m_settingsEditor->indexFolderProblem().isEmpty());
    VERIFY(app.m_settingsEditor->plugins()->count() >= 1 && app.m_settingsEditor->plugins()->hasPlugin(plugin));
    VERIFY(app.m_pluginHost->catalog().find(u"linuxshun.gestures"_s));
    app.m_settingsEditor->plugins()->showSettings(plugin);
    waitMs(900);
    VERIFY(image(u"11-settings"_s));
    VERIFY(input(u"esc"_s));
    waitMs(200);
    // 高负载时取帧要大半秒，遮罩画出来之前的拖选会落在下面的窗口上。
    // 程序提交了首帧，KWin 也未必已经映射，所以再等 KWin 报告遮罩出现并成为活动窗口。
    const auto overlay = [&]{
        const auto mapped = [&]{
            QFile log(work + u"/kwin.log"_s);
            const auto text = log.open(QIODevice::ReadOnly) ? log.readAll() : QByteArray();
            return std::pair(text.count("\"name\":\"LinuxShunCapture\",\"layer\":9"), text.count("LSACTIVE " + QByteArray::number(state().pid)));
        };
        const auto frame = qApp->property("overlayFrame").toLongLong();
        const auto [shown, activated] = mapped();
        return input(u"capture"_s) && until([&]{
            const auto now = mapped();
            return qApp->property("overlayFrame").toLongLong() > frame && now.first > shown && now.second > activated;
        }, 8000);
    };
    VERIFY(overlay());
    VERIFY(input(u"region"_s) && image(u"12-region"_s));
    VERIFY(input(u"enter"_s));
    VERIFY(until([&]{return std::ranges::any_of(app.m_clipStore->clips(), [](const auto& clip){
        return clip.screenshot && clip.width >= 630 && clip.height >= 390;
    });}));
    VERIFY(image(u"12-copied"_s));
    VERIFY(overlay());
    VERIFY(input(u"region"_s) && input(u"pin"_s));
    const bool freshPin = until([&]{
        QMetaObject::invokeMethod(d.menu, "aboutToShow");
        return std::ranges::any_of(d.menu->findChildren<QAction*>(), [](const auto* action) {
            return action->text().contains(u"关闭全部贴图") && action->isEnabled();
        });
    }, 6000);
    qInfo("Review 17 %s", freshPin ? "PASS" : "FAIL");
    VERIFY(freshPin);
    app.m_settingsWindow->hide();
    VERIFY(until([&]{
        const auto file = work + u"/screens/12-pin.png"_s;
        QFile::remove(file); // image() 不覆盖已有的图
        if (!image(u"12-pin"_s)) return false;
        const QImage pin(file);
        return !pin.isNull() && pin.pixelColor(550,360) != pin.pixelColor(5,5);
    }, 6000));
    const auto pid = state().pid;
    QElapsedTimer timer;
    timer.start();
    VERIFY(pid && put(work + u"/restart"_s, QByteArray::number(pid)));
    VERIFY(until([&]{return state().status == plugin::Host::State::Status::Backoff;}));
    VERIFY(until([&]{return state().pid && state().pid != pid && d.shortcuts.contains(400);}, 8000));
    VERIFY(timer.elapsed() >= 900);
    qInfo() << "Capture restarted (ms)" << timer.elapsed();
    app.showTrayMenu();
    d.menu->adjustSize();
    VERIFY(d.menu->grab().save(work + u"/screens/13-tray.png"_s));
    for (auto* item : d.menu->actions()) {
        if (item->text() != App::tr("退出")) continue;
        VERIFY(put(work + u"/tray-quit"_s, "ok"));
        // 插件的托盘应答会重建菜单，下一轮事件循环时这一项可能已经销毁。
        item->trigger();
        return true;
    }
    VERIFY(false);
}
