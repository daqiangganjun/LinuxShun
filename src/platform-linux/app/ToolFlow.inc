if (mode == "tools") {
    const auto releaseTools = qScopeGuard([]{observed.clear();});
    QTcpServer server;
    VERIFY(server.listen(QHostAddress::LocalHost));
    // 常驻插件在初始化时也会回写设置。测试的服务地址必须在宿主的设置快照里。
    auto& provider=app.m_settings.pluginConfig(u"linuxshun.translate"_s);
    provider.enabled=true;
    provider.settings={{u"provider"_s,u"openai"_s},{u"endpoint"_s,u"http://127.0.0.1:%1/v1"_s.arg(server.serverPort())},
                       {u"model"_s,u"example"_s}};
    VERIFY(app.m_settings.saveChecked());
    app.applyPlugins();
    using Result = mcp::ToolResult;
    auto results = std::make_shared<QHash<int,QList<Result>>>();
    auto call = [&](int tag,QStringView name,QJsonObject args,QString owner=u"linuxshun.capture"_s) {
        auto it=std::ranges::find(observed,name,&plugin::Host::AppTool::name);
        if (it==observed.end()) return false;
        it->run(owner,work,args,[results,tag](Result result) { (*results)[tag].append(std::move(result)); });
        return true;
    };
    auto done = [&](int tag,bool success) {
        if (results->contains(tag) && success && results->value(tag).first().isError) {
            static QSet<int> seen;
            if (!seen.contains(tag)) qWarning()<<"Tool failed"<<tag<<results->value(tag).first().errorText;
            seen.insert(tag);
        }
        return results->value(tag).size()==1 && results->value(tag).first().isError!=success;
    };
    auto count = [&]{return app.m_clipStore->clips().size();};
    const auto oldCount=count();
    app.m_clipWatcher->ignoreNext();
    VERIFY(call(8,u"clipboard_copy",{{u"text"_s,u"ignored"_s}}) && until([&]{return done(8,true);}));
    VERIFY(count()==oldCount);
    const auto file=work+u"/image.wimg"_s;
    QImage pixels(1500,1100,QImage::Format_ARGB32_Premultiplied);
    pixels.fill(Qt::green);
    const QJsonObject args{{u"file"_s,file},{u"copy"_s,true},{u"screenshot"_s,true}};
    app.m_clipWatcher->ignoreNext();
    VERIFY(capture::writeClipboardImageFile(file,pixels) && call(9,u"clipboard_add_image",args));
    VERIFY(until([&]{return done(9,true);}) && count()==oldCount && !results->value(9).first().structured.value(u"kept"_s).toBool());
    VERIFY(call(10,u"clipboard_copy",{{u"text"_s,u"remembered"_s}}) && until([&]{return done(10,true);}));
    VERIFY(count()==oldCount+1);
    VERIFY(capture::writeClipboardImageFile(file,pixels) && call(11,u"clipboard_add_image",args));
    bool replaced = false;
    app.m_clipWatcher->write({.text=u"new copy"_s},[&](auto n){replaced=n.has_value();});
    VERIFY(until([&]{return done(11,true);}) && results->value(11).first().structured.value(u"superseded"_s).toBool());
    VERIFY(replaced);
    bool correct=false;
    app.m_clipWatcher->readPlainText([&](auto text){correct=text==u"new copy"_s;});
    VERIFY(until([&]{return correct;}));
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
    const auto cloud=work+u"/cloud"_s;
    VERIFY(QDir().mkpath(cloud));
    const QJsonObject pack{{u"file"_s, cloud+u"/archive.zip"_s}};
    VERIFY(call(17,u"backup_export",pack) && until([&]{return done(17,false);}));
    VERIFY(!app.m_backup->walletProblem().isEmpty() && !QFileInfo::exists(pack.value(u"file"_s).toString()));
    VERIFY(app.m_backup->setProperty("ordinaryOnly",true));
    VERIFY(call(12,u"backup_export",pack) && until([&]{return done(12,true);}));
    VERIFY(call(13,u"backup_restore",pack) && until([&]{return done(13,true);}));
    VERIFY(!app.m_backup->pending().isEmpty());
    app.m_backup->cancelRestore();
    app.m_sync->configure(true,cloud,true);
    const auto ledger=cloud+u"/sync.json"_s;
    VERIFY(call(14,u"sync_export",{{u"file"_s,ledger}}) && until([&]{return done(14,true);}));
    VERIFY(QFileInfo(ledger).size()>0);
    VERIFY(call(15,u"sync_merge",{{u"files"_s,QJsonArray{ledger}}}) && until([&]{return done(15,true);}));
    VERIFY(results->value(15).first().structured.value(u"merged"_s).toInt()==1);
    VERIFY(call(16,u"backup_restore",{{u"file"_s,cloud+u"/../archive.zip"_s}}) && done(16,false));
    VERIFY(call(18,u"translate_text",request(u"gesture"_s),u"linuxshun.gestures"_s) && until([&]{return server.hasPendingConnections();}));
    auto* gesture=server.nextPendingConnection();
    VERIFY(until([&]{return gesture->bytesAvailable()>0;}));
    VERIFY(call(19,u"translate_text",{{u"cancel"_s,u"gesture"_s}}) && done(19,true));
    VERIFY(!results->value(19).first().structured.value(u"cancelled"_s).toBool());
    gesture->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
        + QByteArray::number(data.size()) + "\r\n\r\n" + data);
    gesture->disconnectFromHost();
    VERIFY(until([&]{return done(18,true);}) && results->value(18).first().structured.value(u"text"_s).toString()==u"translated");
    VERIFY(call(7,u"show_ocr_setup",{}) && done(7,true));
    VERIFY(until([&]{auto* win=app.m_settingsWindow.data(); return win && win->isVisible()
        && win->property("currentPage")==win->property("clipboardPage");}));
    const auto imported=work+u"/import-test.txt"_s;
    QFile sample(imported);
    VERIFY(sample.open(QIODevice::NewOnly|QIODevice::WriteOnly) && sample.write("Imported one\nImported two\n")>0);
    sample.close();
    VERIFY(app.m_settingsEditor->clipboardImportAsksSplit(imported));
    app.m_settingsEditor->importClipboard(imported,0);
    VERIFY(until([&]{return !app.m_settingsEditor->clipboardImporting();}));
    VERIFY(std::ranges::count_if(app.m_clipStore->clips(),[](const auto& item){return item.group && item.text.startsWith(u"Imported ");})==2);
    auto target=work+u"/paste-into"_s;
    VERIFY(QDir().mkpath(target));
    shell::copyFiles({imported});
    std::optional<QString> pasted;
    pasteLocalFiles(target,[&](const QString& why){pasted=why;});
    VERIFY(until([&]{return pasted.has_value();}) && pasted->isEmpty() && QFileInfo(target+u"/import-test.txt"_s).size()==sample.size());
    pasted.reset();
    shell::copyFiles({imported});
    pasteLocalFiles(target,[&](const QString& why){pasted=why;});
    VERIFY(until([&]{return pasted.has_value();}) && pasted->contains(u"import-test.txt"));
    qInfo("Confirmed history import and file paste");
    qInfo("Host tools confirmed clipboard failure, model state, OCR setup and independent translation cancellation");
    return true;
}
