void ClipboardWatcher::selectedWords(std::function<void(QString)> done) { readSelection(false,std::move(done)); }
void ClipboardWatcher::selectedFiles(std::function<void(QStringList)> done)
{
    readSelection(true,[done](const QString& text) {
        QStringList paths;
        for (const auto& line : text.split(u'\n')) {
            if (line.trimmed().isEmpty() || line.startsWith(u'#')) continue;
            const auto uri=QUrl::fromEncoded(line.trimmed().toUtf8(),QUrl::StrictMode);
            const auto path=uri.toLocalFile();
            if (!uri.isLocalFile() || !uri.host().isEmpty() || !path.startsWith(u'/') || path.contains(QChar::Null)
                || path==u"/" || QDir::cleanPath(path)!=path || paths.size()>=256) return done({});
            paths.append(path);
        }
        done(paths);
    });
}
void ClipboardWatcher::readSelection(bool files,std::function<void(QString)> done,bool mayCopy)
{
    auto* s=m_state.get();
    const auto target=paste::foreground();
    if (!target || !s->transfer || !s->safeOffer(s->transfer->primaryTypes) || s->onCopy || s->copying)
        return done({});
    const auto number=s->serial;
    const auto primary=s->transfer->primaryNumber;
    const auto request=++s->request;
    auto valid=[s,request,target]{return request==s->request && paste::isForeground(target) && !paste::screenLocked();};
    auto primaryRead=[=](Formats data,ClipCapture,qint64 skipped) {
        if (!valid() || skipped || !s->transfer || primary!=s->transfer->primaryNumber || !s->safeOffer(s->transfer->primaryTypes))
            return done({});
        const auto text=textOf(data);
        if (!files && !text.isEmpty()) return done(text);
        if (!mayCopy || !paste::authorized() || !s->safe() || number!=s->serial || s->ack.isActive()) return done({});
        const auto original=s->transfer->types;
        auto copy=[=](Formats snapshot,ClipCapture,qint64 failed) {
            if (!valid() || failed || number!=s->serial || !s->safe() || original!=s->transfer->types)
                return done({});
            for (const auto& type : original)
                if (!snapshot.contains(type) && !s->markers.contains(type)) return done({});
            auto* timer=new QTimer(s);
            timer->setInterval(12);
            auto deadline=QDeadlineTimer(350);
            QObject::connect(timer,&QTimer::timeout,s,[=] {
                if (!deadline.hasExpired() && paste::modifiersDown()) return;
                timer->stop();
                timer->deleteLater();
                if (!valid() || number!=s->serial || !paste::copySelection(target)) return done({});
                s->copying=target;
                s->onCopy=[=] {
                    const auto copied=s->serial;
                    QTimer::singleShot(0,s,[=] {
                        if (!valid() || !s->safe() || s->serial!=copied) {
                            s->copying=nullptr;
                            return done({});
                        }
                        s->read(!files,false,QDeadlineTimer(450),[=](Formats data,ClipCapture,qint64 error) {
                            s->copying=nullptr;
                            if (s->serial!=copied || !valid() || !s->safe()) return done({});
                            const auto words=error ? QString() : files ? QString::fromUtf8(data.value("text/uri-list")) : textOf(data);
                            if (snapshot.isEmpty()) {
                                s->transfer->clear();
                                wl_display_flush(s->display);
                                return done(words);
                            }
                            s->publish(snapshot,0,[=](auto restored){done(restored ? words : QString());},false);
                        });
                    });
                };
                QTimer::singleShot(450,s,[=] {
                    if (request!=s->request || !s->onCopy) return;
                    s->onCopy={};
                    s->copying=nullptr;
                    done({});
                });
            });
            timer->start();
        };
        if (s->own) copy(s->current,{},0);
        else s->read(false,false,QDeadlineTimer(450),copy,State::Snapshot);
    };
    if (files) primaryRead({},{},0);
    else s->read(true,false,QDeadlineTimer(280),primaryRead,State::Primary);
}
