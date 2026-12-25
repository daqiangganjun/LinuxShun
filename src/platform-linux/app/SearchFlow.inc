if (mode == "search") {
    VERIFY(until([&]{ return hidden() && w->property("prewarmed").toBool(); },10000));
    app.toggleLauncher(false);
    VERIFY(until(visible));
    // 文件行的第二行是所在文件夹。
    launcher->setQuery(u"hello-nested"_s);
    const auto* rows = launcher->results();
    const auto role = [&](int row, const QByteArray& name) {
        return rows->data(rows->index(row), rows->roleNames().key(name)).toString();
    };
    VERIFY(until([&]{ return rows->count()>0 && role(0,"path").endsWith(u"/sub/hello-nested.txt"_s); },10000));
    VERIFY(role(0,"folder") == work+u"/owned/sub"_s);
    VERIFY(role(0,"folderName") == u"sub"_s);
    // 开着“每次打开时清空搜索”，连续两次点图标都要能进设置；收起后不残留悬停。
    for (int round=0; round<2; ++round) {
        VERIFY(until(visible));
        waitMs(300);
        auto* logo = w->findChild<QQuickItem*>(u"searchLogo"_s);
        VERIFY(logo && logo->isVisible());
        const auto margins = LayerShellQt::Window::get(w)->margins();
        const auto at = w->screen()->geometry().topLeft() + QPoint(margins.left(),margins.top())
            + logo->mapToScene(QPointF(logo->width()/2,logo->height()/2)).toPoint();
        VERIFY(input(u"click-%1-%2"_s.arg(at.x()).arg(at.y())));
        VERIFY(until([&]{ return app.m_settingsWindow && app.m_settingsWindow->isVisible() && hidden(); }));
        VERIFY(app.m_frame->pointer() == QPointF(-1,-1));
        VERIFY(!logo->property("pointed").toBool());
        app.m_settingsWindow->hide();
        app.toggleLauncher(false);
        VERIFY(until(visible));
        VERIFY(launcher->query().isEmpty());
        VERIFY(app.m_frame->pointer() == QPointF(-1,-1) || logo->property("pointed").toBool());
    }
    app.hideLauncher();
    return true;
}
