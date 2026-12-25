        if (mode == "clipboard-formats") {
            auto check = [&](const QString& op,ClipKind kind,QString text = {}) {
                auto n = count();
                if (!copy(op) || !until([&]{return count()>n;},1800)) return false;
                const auto& row = store->clips().front();
                return row.kind==kind && (text.isEmpty() || row.text == text);
            };
            CHECK_CLIP(check(u"web-image"_s,ClipKind::Image));
            CHECK_CLIP(check(u"empty-image"_s,ClipKind::Image));
            CHECK_CLIP(check(u"oversized-html"_s,ClipKind::Text,u"keep these words"_s));
            CHECK_CLIP(check(u"table"_s,ClipKind::Text,u"A\tB\nC\tD"_s));
            CHECK_CLIP(store->clips().front().html);
            CHECK_CLIP(check(u"uri-image"_s,ClipKind::Files));
            CHECK_CLIP(check(u"remote-uri"_s,ClipKind::Text,u"smb://example.invalid/share/file.txt"_s));
            return true;
        }
        if (mode == "clipboard-consume") {
            CHECK_CLIP(send(u"grant"_s)==u"ok" && QMetaObject::invokeMethod(paste::settings(),"enable",Q_ARG(bool,true)));
            CHECK_CLIP(until([]{return paste::authorized();}));
            CHECK_CLIP(copy(u"initial"_s) && until([&]{return count()==1;}));
            clip->setTarget(paste::foreground());
            clip->setRestoresAfterPaste(true);
            CHECK_CLIP(send(u"consume-750"_s)==u"ok");
            clip->pasteText(u"delayed"_s);
            CHECK_CLIP(until([&]{return send(u"inserted"_s)==u"delayed";}));
            CHECK_CLIP(send(u"consume-0"_s)==u"ok");
            clip->pasteText(u"second"_s);
            CHECK_CLIP(until([&]{return send(u"inserted"_s)==u"second";}));
            CHECK_CLIP(until([&]{return send(u"read"_s)==u"initial";}));
            CHECK_CLIP(step(u"19-consumed"_s));
            clip->setRestoresAfterPaste(false);
            CHECK_CLIP(send(u"disconnect"_s)==u"ok" && until([]{return !paste::authorized();}));
            CHECK_CLIP(until([]{return paste::authorized();}) && send(u"restore"_s)==u"ok");
            CHECK_CLIP(send(u"consume-0"_s)==u"ok");
            clip->pasteText(u"connected"_s);
            CHECK_CLIP(until([&]{return send(u"inserted"_s)==u"connected";}));
            CHECK_CLIP(send(u"revoke"_s)==u"ok" && until([]{return !paste::authorized();}));
            const auto attempts=send(u"attempts"_s);
            clip->pasteText(u"manual"_s);
            CHECK_CLIP(until([&]{return send(u"read"_s)==u"manual";}));
            waitMs(850);
            CHECK_CLIP(send(u"inserted"_s)==u"connected" && send(u"attempts"_s)==attempts);
            CHECK_CLIP(!QFileInfo::exists(work+u"/profile/paste.restore"_s));
            CHECK_CLIP(step(u"20-revoked"_s));
            CHECK_CLIP(send(u"grant"_s)==u"ok" && QMetaObject::invokeMethod(paste::settings(),"enable",Q_ARG(bool,true)));
            CHECK_CLIP(until([]{return paste::authorized();}));
            CHECK_CLIP(send(u"disconnect-revoke"_s)==u"ok" && until([]{return !paste::authorized();}));
            waitMs(850);
            const bool revoked=send(u"attempts"_s).toInt()==attempts.toInt()+1 && !QFileInfo::exists(work+u"/profile/paste.restore"_s);
            auto before=send(u"attempts"_s).toInt();
            CHECK_CLIP(send(u"deny-eis"_s)==u"ok" && QMetaObject::invokeMethod(paste::settings(),"enable",Q_ARG(bool,true)));
            CHECK_CLIP(until([]{return !paste::settings()->property("busy").toBool();}));
            waitMs(850);
            CHECK_CLIP(send(u"attempts"_s).toInt()==before+1 && !paste::authorized() && !QFileInfo::exists(work+u"/profile/paste.restore"_s));
            CHECK_CLIP(revoked);
            return true;
        }
        if (mode == "clipboard-faults") {
            int failures = 0;
            auto verify = [&](int issue, bool ok) {
                if (!ok) { ++failures; qWarning("Regression #%d",issue); }
            };
            verify(10,!QFileInfo::exists(work+u"/profile/clipboard/dragged/drag 1/entry.txt"_s));
            for (auto sensitive : {u"keepass"_s,u"many"_s}) {
                CHECK_CLIP(copy(sensitive));
                bool read=false;
                std::optional<QString> value;
                watcher->readPlainText([&](auto result){read=true;value=result;});
                CHECK_CLIP(until([&]{return read;}));
                waitMs(100);
                verify(2,!value && !count());
            }
            CHECK_CLIP(send(u"grant"_s)==u"ok" && QMetaObject::invokeMethod(paste::settings(),"enable",Q_ARG(bool,true)));
            CHECK_CLIP(until([]{return paste::authorized();}));
            CHECK_CLIP(copy(u"original"_s) && until([&]{return count() && store->clips().front().text==u"original";}));
            const auto hold = [&] {
                auto* process=new QProcess(&source);
                process->start(QCoreApplication::applicationDirPath()+u"/../app/nested_input"_s,{u"clip-modifier"_s});
                return process->waitForStarted() && until([]{return paste::modifiersDown();});
            };
            CHECK_CLIP(hold());
            clip->setTarget(paste::foreground());
            clip->pasteText(u"wrong"_s);
            clip->handleShown();
            CHECK_CLIP(send(u"terminal"_s)==u"ok" && until([]{return paste::source()==u"org.kde.konsole";}));
            clip->setTarget(paste::foreground());
            waitMs(1000);
            verify(1,send(u"keys"_s).isEmpty() && send(u"read"_s)==u"original");
            CHECK_CLIP(send(u"source"_s)==u"ok" && until([]{return paste::source()==u"org.linuxshun.source";}));
            CHECK_CLIP(send(u"clear"_s)==u"ok" && hold());
            clip->setTarget(paste::foreground());
            clip->pasteText(u"stale"_s);
            CHECK_CLIP(copy(u"newer"_s));
            waitMs(1000);
            verify(8,send(u"keys"_s).isEmpty() && send(u"read"_s)==u"newer");
            bool based=false;
            watcher->write({.text=u"base"_s},[&](auto result){based=bool(result);});
            CHECK_CLIP(until([&]{return based;}));
            waitMs(150);
            clip->setRestoresAfterPaste(true);
            clip->pasteText(u"delayed"_s);
            waitMs(850);
            verify(9,send(u"read"_s)==u"delayed");
            verify(9,until([&]{return send(u"read"_s)==u"base";},1500));
            setShortcut(true);
            CHECK_CLIP(app.m_winVState==u"on");
            auto edit = QDBusMessage::createMethodCall(u"org.kde.kglobalaccel"_s,u"/kglobalaccel"_s,u"org.kde.KGlobalAccel"_s,u"setForeignShortcutKeys"_s);
            const auto extra = QKeySequence(Qt::CTRL|Qt::SHIFT|Qt::ALT|Qt::Key_F10);
            edit << QStringList{instanceId(),u"open6"_s,u"LinuxShun"_s,u"Clipboard"_s} << QVariant::fromValue(QList<QKeySequence>{original.first(),extra});
            CHECK_CLIP(QDBusConnection::sessionBus().call(edit).type()==QDBusMessage::ReplyMessage);
            CHECK_CLIP(KGlobalAccel::self()->globalShortcut(instanceId(),u"open6"_s).contains(extra));
            setShortcut(false);
            app.m_desktop->unbind(6);
            verify(7,KGlobalAccel::self()->globalShortcut(instanceId(),u"open6"_s).contains(extra) && keys()==original);
            return !failures;
        }
