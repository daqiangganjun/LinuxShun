if (mode == "tools") {
    const auto releaseTools = qScopeGuard([]{observed.clear();});
    QTcpServer server;
    VERIFY(server.listen(QHostAddress::LocalHost));
    // 常驻插件在初始化时也会回写设置。测试的服务地址必须在宿主的设置快照里。
    auto& provider=app.m_settings.pluginConfig(u"winshun.translate"_s);
    provider.enabled=true;
    provider.settings={{u"provider"_s,u"openai"_s},{u"endpoint"_s,u"http://127.0.0.1:%1/v1"_s.arg(server.serverPort())},
                       {u"model"_s,u"example"_s}};
    VERIFY(app.m_settings.saveChecked());
    using Result = mcp::ToolResult;
    auto results = std::make_shared<QHash<int,QList<Result>>>();
    auto call = [&](int tag,QStringView name,QJsonObject args,QString owner=u"winshun.capture"_s) {
        auto it=std::ranges::find(observed,name,&plugin::Host::AppTool::name);
        if (it==observed.end()) return false;
        it->run(owner,{},args,[results,tag](Result result) { (*results)[tag].append(std::move(result)); });
        return true;
    };
    auto done = [&](int tag,bool success) {
        return results->value(tag).size()==1 && results->value(tag).first().isError!=success;
    };
    VERIFY(call(1,u"formula_model",{}) && done(1,true) && !results->value(1).first().structured.isEmpty());
    VERIFY(call(2,u"formula_model",{{u"action"_s,u"other"_s}}) && done(2,false));
    VERIFY(call(3,u"clipboard_copy_entry",{{u"id"_s,-1}}) && done(3,false));
    const auto request = [](QString id){return QJsonObject{{u"requestId"_s,id},{u"text"_s,u"test"_s}};};
    VERIFY(call(4,u"translate_text",request(u"one"_s)) && until([&]{return server.hasPendingConnections();}));
    auto* first=server.nextPendingConnection();
    VERIFY(until([&]{return first->bytesAvailable()>0;}));
    VERIFY(call(5,u"translate_text",request(u"two"_s)) && until([&]{return server.hasPendingConnections();}));
    auto* second=server.nextPendingConnection();
    VERIFY(until([&]{return second->bytesAvailable()>0;}));
    VERIFY(call(6,u"translate_text",{{u"cancel"_s,u"one"_s}}) && done(6,true));
    VERIFY(until([&]{return first->state()==QTcpSocket::UnconnectedState && done(4,false);},900));
    VERIFY(second->state()==QTcpSocket::ConnectedState && !results->contains(5));
    const QByteArray data(R"({"choices":[{"message":{"content":"translated"}}]})");
    second->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
        + QByteArray::number(data.size()) + "\r\n\r\n" + data);
    second->disconnectFromHost();
    VERIFY(until([&]{return done(5,true);}) && results->value(5).first().structured.value(u"text"_s).toString()==u"translated");
    VERIFY(d.translations.isEmpty() && done(4,false));
    VERIFY(call(8,u"translate_text",request(u"gesture"_s),u"winshun.gestures"_s) && until([&]{return server.hasPendingConnections();}));
    auto* gesture=server.nextPendingConnection();
    VERIFY(until([&]{return gesture->bytesAvailable()>0;}));
    VERIFY(call(9,u"translate_text",{{u"cancel"_s,u"gesture"_s}}) && done(9,true));
    VERIFY(!results->value(9).first().structured.value(u"cancelled"_s).toBool());
    gesture->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
        + QByteArray::number(data.size()) + "\r\n\r\n" + data);
    gesture->disconnectFromHost();
    VERIFY(until([&]{return done(8,true);}) && results->value(8).first().structured.value(u"text"_s).toString()==u"translated");
    VERIFY(call(7,u"show_ocr_setup",{}) && done(7,true));
    VERIFY(until([&]{auto* win=app.m_settingsWindow.data(); return win && win->isVisible()
        && win->property("currentPage")==win->property("clipboardPage");}));
    qInfo("Host tools confirmed clipboard failure, model state, OCR setup and independent translation cancellation");
    return true;
}
