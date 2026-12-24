if (mode == "focus" || mode == "stress") {
    const int rounds = mode == "stress" ? 200 : 5;
    VERIFY(until([&]{ return hidden() && w->property("prewarmed").toBool() && app.m_clipWindow; },10000));
    app.showSettings();
    VERIFY(until([&]{return app.m_settingsWindow && app.m_settingsWindow->isActive();}));
    auto* c = app.m_clipWindow.data();
    QProcess keys;
    keys.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    keys.start(QCoreApplication::applicationDirPath()+u"/../app/nested_input"_s,{u"focus"_s});
    VERIFY(keys.waitForStarted());
    const auto cleanup = qScopeGuard([&]{
        if (keys.state()!=QProcess::NotRunning) { keys.closeWriteChannel(); keys.waitForFinished(1500); }
    });
    int frames = 0;
    auto type = [&](bool clipboard, const QString& layout = {}) {
        QQuickWindow* target = clipboard ? c : w;
        if (!layout.isEmpty()) app.m_settingsEditor->setOpenMode(layout);
        if (!clipboard) launcher->setQuery({});
        const auto query = [&]{return clipboard ? app.m_clipboard->query() : launcher->query();};
        bool sent = false;
        QElapsedTimer timer;
        timer.start();
        const auto send = [&]{
            if (sent || !target->isVisible() || !target->isExposed()) return;
            sent = true;
            keys.write("z");
        };
        QObject activation;
        bool triggered = false;
        const auto trigger = QObject::connect(d.shortcuts.value(clipboard?5:1), &QAction::triggered, &activation, [&]{triggered=true;});
        // 合成器的首帧回执到达即打字，不等 Qt 报告焦点。
        const auto previous = target->property("firstFrameAck").toULongLong();
        keys.write(clipboard ? "c" : "s");
        QDeadlineTimer limit(4500);
        while (!limit.hasExpired() && (!sent || query()!=u"z" || !target->isActive())) {
            const auto frame = target->property("firstFrameAck").toULongLong();
            if (triggered && frame && frame!=previous) send();
            waitMs(1);
        }
        QObject::disconnect(trigger);
        if (!sent || !target->isActive() || qApp->focusWindow()!=target || query()!=u"z"
            || (!clipboard && (launcher->panel() != (layout==u"panel" || layout==u"fullscreen")
                || (layout==u"fullscreen" && w->size()!=w->screen()->availableSize())))) {
            qCritical() << "Input lost" << frames << clipboard << layout << target << target->isVisible()
                        << target->isExposed() << target->isActive() << qApp->focusWindow() << triggered << sent << query() << timer.elapsed() << target->activeFocusItem()
                        << (target->activeFocusItem()?target->activeFocusItem()->property("text"):QVariant());
            return false;
        }
        ++frames;
        return true;
    };
    for (int i=0; i<rounds; ++i) {
        VERIFY(type(false,u"box"_s));
        app.hideLauncher();
        VERIFY(type(true));
        app.hideClipboard();
        VERIFY(type(false) && type(true) && type(false));
        app.hideLauncher();
        VERIFY(type(false,u"panel"_s));
        app.hideLauncher();
        VERIFY(type(false,u"fullscreen"_s));
        app.hideLauncher();
        if (i%20 == 19) qInfo() << "Focus rounds" << i+1;
    }
    keys.closeWriteChannel();
    VERIFY(keys.waitForFinished(3000) && keys.exitCode()==0);
    qInfo() << "Focus rounds per scenario" << rounds << "verified first characters" << frames;
    return true;
}
