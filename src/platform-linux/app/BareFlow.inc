if (mode == "bare") {
    // 底线：没有任何桌面后端时也能启动、呼出、搜索、打开设置页、退出。
    VERIFY(until([&]{ return hidden() && w->property("prewarmed").toBool(); },10000));
    for (const auto& value : desktop::report()) VERIFY(value.toObject().value(u"backend"_s).toString() == u"none"_s);
    VERIFY(second({u"--toggle"_s}) && until(visible));
    launcher->setQuery(u"bare-target"_s);
    const auto* rows = launcher->results();
    VERIFY(until([&]{ return rows->count()>0
        && rows->data(rows->index(0),rows->roleNames().key("path")).toString().endsWith(u"/owned/bare-target.txt"_s); },10000));
    waitMs(400); // 刚出现时的再次呼出按连按忽略
    VERIFY(second({u"--toggle"_s}) && until(hidden));
    app.showSettings();
    auto* settings = app.m_settingsWindow.data();
    VERIFY(settings && until([&]{ return settings->isVisible(); }));
    VERIFY(QMetaObject::invokeMethod(settings, "loadAllPages"));
    for (int i = 0; i < 13; ++i) {
        VERIFY(QMetaObject::invokeMethod(settings, "showPage", Q_ARG(QVariant, i), Q_ARG(QVariant, 0)));
        waitMs(55);
        VERIFY(settings->property("currentPage").toInt() == i);
    }
    settings->hide();
    return true;
}
