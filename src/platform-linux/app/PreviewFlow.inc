if (mode=="preview2") {
    const auto folder=work+u"/owned/"_s;
    auto file=[&](QString name,QByteArray bytes) {
        QFile f(folder+name);
        return f.open(QIODevice::NewOnly|QIODevice::WriteOnly) && f.write(bytes)==bytes.size();
    };
    VERIFY(file(u"probe1.cpp"_s,"int main() { return 42; }\n"));
    VERIFY(file(u"probe2.md"_s,"# LinuxShun\n\n**Preview** 2026\n"));
    VERIFY(file(u"probe3.pdf"_s,makePdf({{"document 2026"}})));
    VERIFY(file(u"probe4.zip"_s,makeZip({{"folder/report.txt","contents"},{"demo","ok"}})));
    VERIFY(file(u"probe5.docx"_s,makeZip({{"[Content_Types].xml","<Types/>"},
        {"_rels/.rels",R"(<Relationships><Relationship Id="s" Type="x/officeDocument" Target="word/document.xml"/></Relationships>)"},
        {"word/document.xml","<w:document><w:body><w:p><w:r><w:t>OfficePreview</w:t></w:r></w:p></w:body></w:document>"}})));
    VERIFY(file(u"broken.png"_s,"broken"));
    VERIFY(file(u"broken.pdf"_s,"%PDF-broken"));
    auto* preview=app.m_preview.get();
    auto shot=[&](const QString& name){
        waitMs(120);
        return preview->window() && preview->window()->grabWindow().save(work+u"/"_s+name+u".png"_s);
    };
    VERIFY(until(visible));
    launcher->setScope(Launcher::Files);
    launcher->setQuery(u"probe"_s);
    VERIFY(until([&]{return launcher->results()->count()>=5;}));
    VERIFY(input(u"clip-preview"_s));
    VERIFY(until([&]{return preview->isOpen() && preview->window() && preview->window()->isExposed() && w->isActive();}));
    launcher->setPreviewFollowsPointer(true);
    launcher->setPreviewRestore(true);
    const auto nextRow=(launcher->currentRow()+1)%launcher->results()->count();
    launcher->previewHover(nextRow);
    VERIFY(until([&]{return preview->path()==launcher->results()->at(nextRow)->path;}));
    key(w,Qt::Key_Down);
    VERIFY(until([&]{return launcher->currentRow()==nextRow;}));
    app.hideLauncher();
    VERIFY(until(hidden) && until([&]{return !preview->isOpen();}));
    app.showLauncher(u"probe"_s);
    VERIFY(until([&]{return visible() && preview->isOpen() && launcher->results()->count()>=5;}));
    VERIFY(input(u"away"_s));
    VERIFY(until([&]{return w->property("receivedFocus").toBool() && launcher->currentRow()>=0 && preview->window()->isExposed();}));
    key(w,Qt::Key_Down);
    VERIFY(until([&]{
        const auto* selected=launcher->results()->at(launcher->currentRow());
        return selected && preview->isShowing(selected->path) && preview->path()==selected->path;
    }));
    launcher->setPreviewHotkey(u"Alt+U"_s);
    VERIFY(launcher->isPreviewKey(Qt::Key_U,Qt::AltModifier));
    VERIFY(input(u"preview-key"_s));
    if (!until([&]{return !preview->isOpen();})) {
        qCritical() << "Preview shortcut mismatch" << launcher->currentRow() << preview->path()
            << launcher->isPreviewKey(Qt::Key_U,Qt::AltModifier) << w->activeFocusItem();
        VERIFY(false);
    }
    VERIFY(input(u"preview-key"_s));
    VERIFY(until([&]{return preview->isOpen();}));
    QElapsedTimer timer;
    timer.start();
    for (int i=0;i<50;++i) {
        key(w,i%2?Qt::Key_Up:Qt::Key_Down);
        QCoreApplication::processEvents(QEventLoop::AllEvents,3);
    }
    qInfo() << "Preview navigation 50 keys (ms)" << timer.elapsed();
    VERIFY(timer.elapsed()<1500 && w->isActive());
    auto show=[&](QString name,FilePreview::Kind kind) {
        const auto path=folder+name;
        preview->show({path,name});
        if (!until([&]{return preview->path()==path && preview->kind()==kind;},5500)) {
            qWarning() << "Unexpected preview kind" << name << preview->kind() << preview->message();
            return false;
        }
        return shot(name.isEmpty()?u"folder"_s:name);
    };
    const auto probe=qScopeGuard([] {FilePreview::setReadProbe({});});
    auto blocked=std::make_shared<std::atomic<bool>>(false);
    FilePreview::setReadProbe([blocked](const QString& path){
        if (path.endsWith(u"slow.txt")) {blocked->store(true); QThread::msleep(1000);}
    });
    VERIFY(file(u"slow.txt"_s,"delayed"));
    preview->show({folder+u"slow.txt"_s,u"slow.txt"_s});
    VERIFY(until([&]{return blocked->load();}));
    timer.restart();
    int beats=0;
    while (timer.elapsed()<150) {waitMs(4);++beats;}
    VERIFY(beats>5);
    auto large=folder+u"large.txt"_s;
    QFile big(large);
    VERIFY(big.open(QIODevice::NewOnly|QIODevice::WriteOnly) && big.write("Large file\n")==11 && big.resize(512*1024*1024));
    big.close();
    preview->show({large,u"large.txt"_s});
    waitMs(35);
    VERIFY(show(u"probe1.cpp"_s,FilePreview::Text));
    preview->setSelection(0,0,0,3);
    preview->copySelection();
    VERIFY(qApp->clipboard()->text()==u"int");
    VERIFY(preview->selectAll() && preview->copyAllText());
    VERIFY(show(u"probe2.md"_s,FilePreview::Text) && preview->markdown());
    VERIFY(show(u"probe3.pdf"_s,FilePreview::Picture));
    VERIFY(!preview->pageSource().isEmpty());
    VERIFY(preview->zoom(FilePreview::ZoomIn) && preview->zoom(FilePreview::ZoomOut));
    VERIFY(show(u"probe4.zip"_s,FilePreview::Archive));
    VERIFY(show(u"probe5.docx"_s,FilePreview::Text) && preview->allText().contains(u"OfficePreview"));
    VERIFY(show(u"picture.jpg"_s,FilePreview::Picture) && preview->zoom(FilePreview::ZoomIn));
    VERIFY(!thumbnailhost::make(folder+u"picture.jpg"_s,128).image.isNull());
    launcher->results()->setThumbnails(true);
    launcher->setQuery(u"picture.jpg"_s);
    VERIFY(until([&]{return launcher->results()->count()==1 && launcher->results()->at(0)->path.endsWith(u"picture.jpg");}));
    auto thumb=launcher->results()->data(launcher->results()->index(0),ResultModel::ThumbnailRole).toString();
    VERIFY(!thumb.isEmpty());
    waitMs(160);
    VERIFY(w->grabWindow().save(work+u"/thumbnail.png"_s));
    VERIFY(show(u"broken.png"_s,FilePreview::Facts));
    VERIFY(show(u"broken.pdf"_s,FilePreview::Facts));
    VERIFY(show({},FilePreview::Facts) && preview->name()==u"owned");
    for (auto name : {u"movie.mp4"_s,u"audio.wav"_s}) {
        VERIFY(show(name,FilePreview::Video));
        VERIFY(until([&]{auto* media=preview->window()->findChild<VideoView*>();return media && media->status()==VideoView::Ready;}));
        VERIFY(shot(name));
    }
    preview->close();
    VERIFY(second({u"--show-preview"_s,folder+u"probe2.md"_s}));
    VERIFY(until([&]{return app.m_standalonePreview && app.m_standalonePreview->kind()==FilePreview::Text;}));
    app.m_standalonePreview->close();
    VERIFY(second({u"--search-in"_s,folder}));
    VERIFY(until([&]{return !launcher->folderFilter().isEmpty();}));
    app.hideLauncher();
    VERIFY(second({u"winshun://search/hello%20world"_s}) && until([&]{return launcher->query()==u"hello world";}));
    return true;
}
