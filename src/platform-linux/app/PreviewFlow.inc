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
    VERIFY(file(u"shortcut-test.txt"_s,"Local shortcut target"));
    VERIFY(file(u"broken.png"_s,"broken"));
    VERIFY(file(u"broken.pdf"_s,"%PDF-broken"));
    auto* preview=app.m_preview.get();
    auto shot=[&](const QString& name){
        waitMs(120);
        return preview->window() && preview->window()->grabWindow().save(work+u"/"_s+name+u".png"_s);
    };
    VERIFY(until(visible));
    app.hideLauncher();
    VERIFY(until(hidden));
    app.showSettings();
    auto* editor=app.m_settingsEditor.data();
    VERIFY(editor && app.m_settingsWindow && until([&]{return app.m_settingsWindow->isActive();}));
    editor->setPreviewFollowsPointer(true);
    editor->setPreviewRestore(true);
    editor->setTerminal(u"kitty"_s);
    editor->setOpenHotkey(u"Alt+Q"_s);
    editor->setFileActionKey(-1,u"Alt+T"_s);
    const auto program=work+u"/tools/自选程序 A"_s;
    QTimer::singleShot(0,editor,[program] {
        for (auto* widget:QApplication::topLevelWidgets()) {
            if (auto* picker=qobject_cast<QFileDialog*>(widget); picker && picker->isVisible()) {
                picker->selectFile(program);
                QMetaObject::invokeMethod(picker,"accept");
                if (picker->isVisible()) picker->reject();
            }
        }
    });
    editor->addResultProgram();
    VERIFY(editor->resultPrograms().size()==1);
    editor->setFileActionKey(0,u"Alt+J"_s);
    VERIFY(editor->fileActionError().isEmpty());
    app.m_settingsWindow->hide();
    app.showLauncher();
    VERIFY(until(visible));
    launcher->setScope(Launcher::Files);
    launcher->setQuery(u"probe"_s);
    VERIFY(until([&]{return launcher->results()->count()>=5;}));
    VERIFY(input(u"clip-preview"_s));
    VERIFY(until([&]{return preview->isOpen() && preview->window() && preview->window()->isExposed() && w->isActive();}));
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
    // 常驻插件回写也会触发设置重读。走编辑器的保存和应用流程。
    editor->setPreviewHotkey(u"Alt+U"_s);
    VERIFY(editor->previewHotkeyError().isEmpty() && launcher->isPreviewKey(Qt::Key_U,Qt::AltModifier));
    VERIFY(ini::flush(Settings::filePath(),std::chrono::seconds(2)));
    Settings saved;
    saved.load();
    VERIFY(saved.previewHotkey==u"Alt+U" && saved.previewRestore && saved.previewFollowsPointer);
    VERIFY(saved.openHotkey==u"Alt+Q" && saved.terminalHotkey==u"Alt+T");
    VERIFY(saved.resultPrograms.size()==1 && saved.resultPrograms.first().path==program
        && saved.resultPrograms.first().hotkey==u"Alt+J");
    app.reloadSettings();
    VERIFY(!launcher->isPreviewKey(Qt::Key_P,Qt::AltModifier) && launcher->isPreviewKey(Qt::Key_U,Qt::AltModifier));
    VERIFY(launcher->isOpenKey(Qt::Key_Q,Qt::AltModifier));
    VERIFY(launcher->fileActionKey(Qt::Key_T,Qt::AltModifier)==Launcher::OpenTerminal);
    VERIFY(launcher->fileActionKey(Qt::Key_J,Qt::AltModifier)>=0);
    VERIFY(input(u"preview-key"_s));
    VERIFY(until([&]{return !preview->isOpen();}) && launcher->query()==u"probe");
    VERIFY(input(u"preview-key"_s));
    VERIFY(until([&]{return preview->isOpen();}) && launcher->query()==u"probe");
    qInfo("Custom preview shortcut closed and reopened the preview without inserting text");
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
    {
        // 页数刚变化、缩放还在排队时换走文件。页面控件此时已销毁，不能再调用它。运行日志里出现 QML 报错即失败。
        // 先前预览留下、等待回收的控件已没有父项。
        const auto shownPages=[&]{
            const auto all=preview->window()->findChildren<QQuickItem*>(u"documentPages"_s);
            const auto it=std::ranges::find_if(all,[](auto* item){return item->parentItem();});
            return it==all.end() ? nullptr : *it;
        };
        auto* pages=shownPages();
        VERIFY(pages);
        auto* document=pages->property("document").value<QObject*>();
        VERIFY(document && QMetaObject::invokeMethod(document,"pageCountChanged",Q_ARG(int,document->property("pageCount").toInt())));
        // 等同于换到不是 PDF 的文件，在同一轮事件里撤下页面控件。
        pages->parentItem()->setProperty("active",false);
        waitMs(120);
        VERIFY(!shownPages());
    }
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
    app.hideLauncher();
    VERIFY(until(hidden));
    const auto target=folder+u"shortcut-test.txt"_s;
    const auto runAction=[&](int code, const QString& output, const QByteArray& expected) {
        app.showLauncher(u"shortcut-test.txt"_s);
        // Launcher::trigger 在结果行刚被替换时保护 800 毫秒，确认目标行稳定后再操作。
        QElapsedTimer stable;
        if (!until([&] {
            if (!visible() || launcher->searching() || launcher->currentRow()!=0
                || launcher->results()->count()!=1 || launcher->results()->at(0)->path!=target) {
                stable.invalidate();
                return false;
            }
            if (!stable.isValid()) stable.start();
            return stable.elapsed()>=800;
        })) {
            qWarning("Shortcut target did not settle");
            return false;
        }
        if (!input(u"integration:%1+%2"_s.arg(KEY_LEFTALT).arg(code)) || !until(hidden)) {
            qWarning()<<"Shortcut did not dismiss launcher"<<code<<launcher->statusText();
            return false;
        }
        return until([&]{
            QFile result(work+u'/' +output);
            return result.open(QIODevice::ReadOnly) && result.readAll()==expected;
        });
    };
    VERIFY(runAction(KEY_T,u"terminal"_s,folder.chopped(1).toUtf8()+"|0"));
    VERIFY(runAction(KEY_J,u"custom-opened"_s,target.toUtf8()));
    VERIFY(runAction(KEY_Q,u"opened"_s,target.toUtf8()));
    qInfo("Terminal, custom program and open shortcuts delivered their selected target");
    VERIFY(second({u"--show-preview"_s,folder+u"probe2.md"_s}));
    VERIFY(until([&]{return app.m_standalonePreview && app.m_standalonePreview->kind()==FilePreview::Text;}));
    app.m_standalonePreview->close();
    VERIFY(second({u"--search-in"_s,folder}));
    VERIFY(until([&]{return !launcher->folderFilter().isEmpty();}));
    app.hideLauncher();
    VERIFY(second({u"linuxshun://search/hello%20world"_s}) && until([&]{return launcher->query()==u"hello world";}));
    return true;
}
