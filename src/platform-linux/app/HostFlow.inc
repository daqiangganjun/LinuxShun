if (mode=="host2") {
    const auto src=work+u"/owned/HotPieDocument.txt"_s;
    const auto dest=work+u"/owned/Destination"_s;
    QFile sample(src);
    VERIFY(sample.open(QIODevice::NewOnly|QIODevice::WriteOnly) && sample.write("Contents")==8);
    sample.close();
    VERIFY(QDir().mkpath(dest));
    VERIFY(app.m_favorites->add({.kind=Favorite::Kind::Folder,.path=dest,.name=u"Destination"_s}));
    VERIFY(inhibitDoubleTap(u"steam_app_101"_s,false,false,true,{}));
    VERIFY(!inhibitDoubleTap(u"steam_app_101"_s,false,false,false,{}));
    auto prefs=app.m_settings;
    prefs.dropPie=true;
    prefs.dropPieHotkey=u"Ctrl+Alt+F10"_s;
    prefs.save();
    app.settingsEdited(prefs);
    VERIFY(until(visible));
    launcher->setScope(Launcher::Files);
    launcher->setQuery(u"HotPieDocument"_s);
    VERIFY(until([&]{return launcher->results()->count()==1 && launcher->currentRow()==0;}));
    VERIFY(invoke(10));
    VERIFY(until([&]{return app.m_dropPie && app.m_dropPie->picking() && !app.m_dropPie->sectors().empty()
        && app.m_dropPieWindow->isActive();}));
    auto* pie=app.m_dropPie.data();
    waitMs(240);
    VERIFY(app.m_dropPieWindow->grabWindow().save(work+u"/pie.png"_s));
    const auto item=pie->sectors().front().toMap();
    const QPointF point=pie->centre()+QPointF(item.value(u"x"_s).toDouble()+item.value(u"width"_s).toDouble()/2,
        item.value(u"y"_s).toDouble()+pie->chipHeight()/2);
    pie->aim(point,Qt::ControlModifier);
    pie->choose(point,Qt::ControlModifier);
    QFile copy(dest+u"/HotPieDocument.txt"_s);
    VERIFY(until([&]{return copy.size()==8 && !pie->picking();}));
    VERIFY(sample.exists() && copy.open(QIODevice::ReadOnly) && copy.readAll()=="Contents");
    copy.close();
    bool refused=false;
    pieplatform::transfer({src.toStdWString()},dest,true,[&](bool ok){QMetaObject::invokeMethod(qApp,[&,ok]{ refused=!ok; });});
    VERIFY(until([&]{return refused;}) && sample.exists());
    const auto moved=work+u"/Moved"_s;
    VERIFY(QDir().mkpath(moved));
    bool movedOK=false;
    pieplatform::transfer({src.toStdWString()},moved,true,[&](bool ok){QMetaObject::invokeMethod(qApp,[&,ok]{movedOK=ok;});});
    VERIFY(until([&]{return movedOK;}) && !sample.exists() && QFileInfo::exists(moved+u"/HotPieDocument.txt"_s));
    QTcpServer web;
    VERIFY(web.listen(QHostAddress::LocalHost));
    const auto url=u"http://127.0.0.1:%1/index"_s.arg(web.serverPort());
    std::optional<linkpage::Page> answer;
    QThreadPool::globalInstance()->start([&,url]{
        const auto page=linkpage::fetch(url,"Local fixture");
        QMetaObject::invokeMethod(qApp,[&,page]{answer=page;});
    });
    VERIFY(until([&]{return web.hasPendingConnections();}));
    auto* request=web.nextPendingConnection();
    VERIFY(until([&]{return request->canReadLine();}) && !request->readAll().toLower().contains("cookie:"));
    request->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: text/html\r\n\r\n<head><title>Page Title</title></head>");
    request->disconnectFromHost();
    VERIFY(until([&]{return answer.has_value();}) && answer->title==u"Page Title");
    return true;
}
