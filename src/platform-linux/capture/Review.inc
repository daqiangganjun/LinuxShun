namespace {
QString work(const QString& key)
{
    const auto path = qEnvironmentVariable("WORK") + u"/"_s + key;
    QDir().mkpath(path);
    return path;
}
bool put(const QString& name, const QByteArray& bytes)
{
    QFile file(name);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
}
QByteArray contents(const QString& name)
{
    QFile file(name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
std::atomic_bool noFrames{}, noSpace{}, failExchange{};
}
extern "C" int __real_memfd_create(const char*, unsigned);
extern "C" int __wrap_memfd_create(const char* name, unsigned flags)
{
    if (noFrames && !strcmp(name, "linuxshun-frame")) {
        errno = EMFILE;
        return -1;
    }
    return __real_memfd_create(name, flags);
}
extern "C" int __real_renameat2(int, const char*, int, const char*, unsigned);
extern "C" int __wrap_renameat2(int oldFd, const char* oldPath, int newFd, const char* newPath, unsigned flags)
{
    if (failExchange && flags == RENAME_EXCHANGE) {
        errno = ENOSPC;
        return -1;
    }
    return __real_renameat2(oldFd, oldPath, newFd, newPath, flags);
}
extern "C" int __real_posix_fallocate(int, off_t, off_t);
extern "C" int __wrap_posix_fallocate(int fd, off_t start, off_t bytes)
{
    if (noSpace)
        return ENOSPC;
    return __real_posix_fallocate(fd, start, bytes);
}

void CaptureFlow::ownedCopies()
{
    auto dir = work(u"copies"_s), outside = work(u"other"_s);
    auto link = dir + u"/copied"_s;
    QVERIFY(QFile::link(outside, link));
    const auto cleanup = qScopeGuard([&] { QFile::remove(link); });
    const auto source = dir + u"/sample.png"_s;
    QVERIFY(sample().save(source));
    QFile file(outside + u"/sentinel"_s);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.write("untouched") == 9);
    QVERIFY(file.flush());
    QVERIFY(file.setFileTime(QDateTime::currentDateTime().addDays(-2), QFileDevice::FileModificationTime));
    file.close();
    const auto staged = stageFileCopy(source, link);
    QCOMPARE(contents(file.fileName()), QByteArray("untouched"));
    QVERIFY(staged.isEmpty());
    QVERIFY(QFile::remove(link));
    const auto unowned = work(u"unowned"_s);
    QVERIFY(stageFileCopy(source, unowned).isEmpty());
    QVERIFY(QDir(unowned).isEmpty());
    const auto own = stageFileCopy(source, link);
    QVERIFY(!own.isEmpty());
    QVERIFY(put(link + u"/other.png"_s, "keep"));
    QCOMPARE(dropOldCopies(link, -1), 1);
    QCOMPARE(contents(link + u"/other.png"_s), QByteArray("keep"));
}

void CaptureFlow::lineCommit()
{
    QDir dir(work(u"commit"_s) + u"/line"_s);
    line::Store store(dir.path());
    QVERIFY(store.load());
    QVERIFY(!store.move(1, 0));
    store.setLimit(1);
    const auto add = [&](int n) {
        auto item = store.reserve({4,4}, false, n);
        put(item.file, "image");
        put(item.thumb, "thumbnail");
        store.add(item);
        return item;
    };
    auto first = add(1000);
    QVERIFY(store.find(first.id));
    QVERIFY(dir.rename(u"index.json"_s, u"original"_s));
    QVERIFY(dir.mkdir(u"index.json"_s));
    auto second = add(2000);
    QVERIFY(QFileInfo::exists(first.file) && QFileInfo::exists(first.thumb));
    QVERIFY(store.find(first.id) && !store.find(second.id));
    QVERIFY(!store.remove(first.id));
    QVERIFY(store.find(first.id));
    store.clear(true);
    QVERIFY(store.find(first.id));
}

void CaptureFlow::lineLink()
{
    const auto sentinel = work(u"safe"_s) + u"/keep"_s;
    QVERIFY(put(sentinel, "original"));
    const auto folder = work(u"links"_s) + u"/line"_s;
    int saved = 0;
    LineHost::Callbacks cb;
    cb.pin = [&](const auto&, const auto&, auto) { ++saved; };
    LineHost host(folder, cb);
    host.setOptions(true, false, false, 1);
    QDir().mkpath(folder);
    auto name = folder + u"/thumb-1.png"_s;
    QVERIFY(QFile::link(sentinel, name));
    const auto cleanup = qScopeGuard([&] { QFile::remove(name); });
    host.hang(sample(), "test");
    QTRY_COMPARE(pendingJobs.load(), 0);
    QCOMPARE(contents(sentinel), QByteArray("original"));
    QVERIFY(QFileInfo(name).isSymLink());
    QVERIFY(saved || host.count());
}

void CaptureFlow::preserveEdit()
{
    Protocol channel({});
    CaptureApp app(channel, qApp->applicationDirPath(), work(u"edit"_s));
    app.standalone = true;
    app.start({}, false);
    auto* editor = app.editor();
    QVERIFY(editor && editor->openImage(sample()));
    auto* model = editor->model();
    model->setTool(0);
    QVERIFY(model->pressFirst({15,15},{}) || model->pressSecond({15,15},{}));
    model->move({85,81},{});
    model->release({85,81});
    const auto before = model->composed();
    app.addToCollage(equation(), {100,100,350,120});
    app.collage().edit();
    QCOMPARE(model->itemCount(), 1);
    QCOMPARE(model->composed(), before);
    QCOMPARE(app.pins().count(), 1);
    app.m_line->hang(equation(), {});
    QTRY_COMPARE(app.m_line->count(), 1);
    app.m_line->edit(1);
    QTRY_COMPARE(app.pins().count(), 2);
    QCOMPARE(model->composed(), before);
    QVERIFY(model->canUndo());
}

void CaptureFlow::diskReservation()
{
    const QImage page = SamplePage::make();
    ScrollStitcher stitcher({700,480}, {30000,60000000,512 * 700});
    const auto first = page.copy(0,0,700,480);
    QCOMPARE(stitcher.add(first).state, ScrollStitcher::State::Appended);
    noSpace = true;
    const auto reset = qScopeGuard([] { noSpace = false; });
    QCOMPARE(stitcher.add(page.copy(0,160,700,480)).state, ScrollStitcher::State::Full);
    QCOMPARE(stitcher.result(), first);
}

void CaptureFlow::localOnly()
{
    QTcpServer sink, local;
    QVERIFY(sink.listen(QHostAddress::LocalHost));
    if (!local.listen(QHostAddress::LocalHost,39281))
        QSKIP("Test loopback port is busy");
    const QString base = work(u"private"_s);
    QVERIFY(put(base + u"/linuxshun.ini"_s, "[Plugin.linuxshun.translate]\nSetting.provider=local\nSetting.localEndpoint=http://127.0.0.1:"
        + QByteArray::number(sink.serverPort()) + "/v1\n"));
    Protocol channel({});
    CaptureApp app(channel, qApp->applicationDirPath(), base);
    app.standalone = true;
    app.translateTool({{u"text"_s,u"private test"_s}}, [](auto,auto){});
    QTRY_VERIFY(sink.hasPendingConnections() || local.hasPendingConnections());
    sink.setProperty("received",sink.hasPendingConnections());
    if (sink.hasPendingConnections())
        sink.nextPendingConnection()->abort();
    if (local.hasPendingConnections())
        local.nextPendingConnection()->abort();
    QTRY_COMPARE(pendingJobs.load(), 0);
    QCOMPARE(sink.property("received").toBool(), false);
}

void CaptureFlow::walletMissing()
{
    const QString dir = work(u"wallet"_s);
    QVERIFY(put(dir + u"/linuxshun.ini"_s, "[Plugin.linuxshun.translate]\nSetting.provider=deepl\n"));
    Protocol channel({});
    CaptureApp app(channel, qApp->applicationDirPath(), dir);
    app.standalone = true;
    QJsonObject result;
    app.translateTool({{u"text"_s,u"private test"_s}}, [&](QJsonValue obj, QString) { result=obj.toObject(); });
    QTRY_VERIFY(!result.isEmpty());
    QCOMPARE(result.value(u"state"_s).toString(), u"service"_s);
    QVERIFY(result.value(u"message"_s).toString().contains(u"系统密码保管服务"));
}

void CaptureFlow::cancelPin()
{
    const auto root = QDir::cleanPath(screens.absoluteFilePath(u"../components"_s));
    if (!QFileInfo::exists(root + u"/"_s + QString(ocr::kVersion) + u"/.ready"_s))
        QSKIP("OCR fixtures missing");
    qputenv("WS_COMPONENTS_DIR", root.toUtf8());
    const auto reset = qScopeGuard([]{ qunsetenv("WS_COMPONENTS_DIR"); });
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QString base = work(u"cancel"_s);
    QVERIFY(put(base + u"/linuxshun.ini"_s, "[Plugin.linuxshun.translate]\nSetting.provider=openai\nSetting.endpoint=http://127.0.0.1:"
        + QByteArray::number(server.serverPort()) + "/v1\nSetting.model=test\n"));
    Protocol channel({});
    CaptureApp app(channel, qApp->applicationDirPath(), base);
    app.standalone = true;
    app.start({},false);
    auto* pin = app.pins().pin(sample(), {100,100});
    app.translatePin(pin, false);
    QTRY_VERIFY(server.hasPendingConnections());
    auto* socket = server.nextPendingConnection();
    QTRY_VERIFY(socket->bytesAvailable() > 0);
    pin->close();
    QTRY_COMPARE_WITH_TIMEOUT(socket->state(), QAbstractSocket::UnconnectedState, 900);
    auto* other = app.pins().pin(sample(), {100,100});
    app.translatePin(other,false);
    other->close();
    QTest::qWait(700);
    QVERIFY(!server.hasPendingConnections());
    QVERIFY(!app.m_ocrWindow);
    auto* newer = app.pins().pin(sample(), {100,100});
    app.translatePin(newer, false);
    QTRY_VERIFY(server.hasPendingConnections());
    auto* second = server.nextPendingConnection();
    newer->setPicture(equation(), {});
    QTRY_COMPARE_WITH_TIMEOUT(second->state(), QAbstractSocket::UnconnectedState, 900);
    newer->setPicture(sample(), {});
    app.translatePin(newer, false);
    QTRY_VERIFY(server.hasPendingConnections());
    auto* third = server.nextPendingConnection();
    app.translatePin(newer, false);
    QTRY_COMPARE_WITH_TIMEOUT(third->state(), QAbstractSocket::UnconnectedState, 900);
    newer->close();
    QTRY_COMPARE(pendingJobs.load(), 0);
    while (server.hasPendingConnections()) server.nextPendingConnection()->abort();
    auto& reader=app.captureOcr();
    reader.showText(u"first"_s);
    reader.translate(u"first"_s);
    QTRY_VERIFY(server.hasPendingConnections());
    auto* active=server.nextPendingConnection();
    reader.translate(u"second"_s);
    QTRY_COMPARE_WITH_TIMEOUT(active->state(),QAbstractSocket::UnconnectedState,900);
    QTRY_VERIFY(server.hasPendingConnections());
    active=server.nextPendingConnection();
    reader.showText(u"new picture"_s);
    QTRY_COMPARE_WITH_TIMEOUT(active->state(),QAbstractSocket::UnconnectedState,900);
    reader.translate(u"third"_s);
    QTRY_VERIFY(server.hasPendingConnections());
    active=server.nextPendingConnection();
    app.closeCaptureOcr();
    QTRY_COMPARE_WITH_TIMEOUT(active->state(),QAbstractSocket::UnconnectedState,900);
    reader.read(sample(),1,true);
    app.closeCaptureOcr();
    QTRY_COMPARE(pendingJobs.load(),0);
    QTest::qWait(700);
    QVERIFY(!reader.translating());
    QVERIFY(!server.hasPendingConnections());
}

void CaptureFlow::runtimeIntegrity()
{
    const auto real = QDir::cleanPath(screens.absoluteFilePath(u"../components/"_s + QString(ocr::kVersion)));
    if (!QFileInfo::exists(real + u"/.ready"_s))
        QSKIP("OCR fixtures missing");
    const auto folder = work(u"trust"_s);
    const auto original = ocr::componentsRoot();
    ocr::setComponentsRoot(folder);
    const auto cleanup = qScopeGuard([&]{ ocr::setComponentsRoot(original); });
    const auto dest = folder + u"/"_s + QString(ocr::kVersion);
    for (const auto& f : ocr::package().files) {
        QVERIFY(QDir().mkpath(QFileInfo(dest + u'/' + f.path).path()));
        QVERIFY(QFile::copy(real + u'/' + f.path, dest + u'/' + f.path));
    }
    QVERIFY(QFile::copy(real + u"/.ready"_s, dest + u"/.ready"_s));
    for (const auto& path : {folder, dest, dest + u"/ocr"_s, dest + u"/table"_s})
        QVERIFY(QFile::setPermissions(path,QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    QCOMPARE(ocr::installedFolder(), dest);
    const auto lib = dest + u"/libonnxruntime.so.1.30.0"_s;
    QFile bad(lib);
    QVERIFY(bad.open(QIODevice::ReadWrite));
    QVERIFY(bad.write("X") == 1);
    bad.close();
    OcrPackage package(nullptr, folder);
    QVERIFY(!package.available());
    QVERIFY(package.status().contains(u"修复"));
    QVERIFY(bad.remove());
    QVERIFY(QFile::copy(real + u"/libonnxruntime.so.1.30.0"_s, lib));
    QVERIFY(QFile::setPermissions(lib,QFile::ReadOwner | QFile::WriteOwner | QFile::WriteGroup));
    QVERIFY(ocr::installedFolder().isEmpty());
    QVERIFY(bad.remove());
    QVERIFY(QFile::link(real + u"/libonnxruntime.so.1.30.0"_s, lib));
    QVERIFY(ocr::installedFolder().isEmpty());
    QVERIFY(QFile::remove(lib));
}

void CaptureFlow::readerChange()
{
    const auto source = QDir::cleanPath(screens.absoluteFilePath(u"../components"_s));
    if (!QFileInfo::exists(source + u"/"_s + QString(ocr::kPreciseVersion) + u"/.ready"_s))
        QSKIP("Precise OCR fixtures missing");
    const auto root = work(u"switch"_s);
    const auto old = ocr::componentsRoot();
    ocr::setComponentsRoot(root);
    const auto cleanup = qScopeGuard([&]{ ocr::setComponentsRoot(old); });
    CaptureOcr::setProgramFolder(source + u"/"_s + QString(ocr::kVersion));
    CaptureOcr reader;
    QImage image(700,100,QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    QFont font;
    font.setPixelSize(28);
    painter.setFont(font);
    painter.drawText(12,55,u"設定を保存しますか 2026年"_s);
    painter.end();
    reader.read(image,1.5);
    QTRY_VERIFY(!reader.busy());
    QVERIFY(!reader.text().contains(u"しますか"));
    const auto name = QString(ocr::kPreciseModel);
    QVERIFY(ocr::installPrecise(contents(source + u"/"_s + QString(ocr::kPreciseVersion) + u'/' + name), ocr::preciseSpec(), std::atomic_bool{}).isEmpty());
    reader.read(image,1.5);
    QTRY_VERIFY(!reader.busy());
    QVERIFY(reader.text().contains(u"しますか"));
    QVERIFY(ocr::removePrecise().isEmpty());
    reader.read(image,1.5);
    QTRY_VERIFY(!reader.busy());
    QVERIFY(!reader.text().contains(u"しますか"));
}

void CaptureFlow::lineResident()
{
    const auto folder = work(u"stay"_s);
    line::Store store(folder + u"/line"_s);
    QVERIFY(store.load());
    QDir().mkpath(store.folder());
    auto item = store.reserve(sample().size(), false, 1000);
    QVERIFY(sample().save(item.file));
    QVERIFY(sample().save(item.thumb));
    store.add(item);
    QProcess child;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(u"WS_DATA_DIR"_s, folder);
    child.setProcessEnvironment(env);
    child.start(qApp->applicationDirPath() + u"/LinuxShunCapture"_s, {u"--close-pins"_s});
    QVERIFY(child.waitForStarted());
    const auto stop = qScopeGuard([&]{ if (child.state() != QProcess::NotRunning) child.terminate(); child.waitForFinished(1500); });
    route.move(400, 500);
    QTest::qWait(2000);
    QCOMPARE(child.state(), QProcess::Running);
    route.move(640,0);
    QTest::qWait(850);
    QDeadlineTimer deadline(5000);
    const auto cardVisible=[] {
        std::vector<Output> outputs;
        QString error;
        if (!freeze(outputs,false,error)) return false;
        for (const auto& output:outputs) {
            if (!output.pixels.contains(640,52)) continue;
            const auto& image=output.image;
            const auto point=QPoint(640,52)-output.pixels.topLeft();
            int paper=0;
            for (int x=-60;x<60;++x)
                paper+=image.pixelColor(point+QPoint(x,0)).lightness()>190;
            return paper>64;
        }
        return false;
    };
    QVERIFY2(QTest::qWaitFor(cardVisible,2500),child.readAllStandardError().constData());
    route.move(640,52);
    route.button(true);
    route.button(false);
    QVERIFY2(QTest::qWaitFor([&] { return clipboardImage().size()==sample().size(); },
        int(deadline.remainingTime())),child.readAllStandardError().constData());
}

void CaptureFlow::clipboardFailure()
{
    Protocol channel({});
    CaptureApp app(channel, qApp->applicationDirPath(), work(u"clipboard"_s));
    app.standalone=true;
    app.start({},false);
    const auto original = qgetenv("WAYLAND_DISPLAY");
    const auto reset = qScopeGuard([&]{ qputenv("WAYLAND_DISPLAY", original); });
    auto& f = app.captureFormula();
    QSignalSpy notes(&f, &CaptureFormula::noticed);
    qputenv("WAYLAND_DISPLAY","absent");
    f.copy(u"x^2"_s);
    QTRY_COMPARE(pendingJobs.load(), 0);
    QVERIFY(!notes.isEmpty() && notes.last()[1].toBool());
    qputenv("WAYLAND_DISPLAY", original);
    for (int i=0; i<5; ++i)
        app.copyText(QString::number(i));
    QTRY_COMPARE(pendingJobs.load(), 0);
    QCOMPARE(readSelection("text/plain").bytes,QByteArray("4"));
    app.m_line->hang(sample(), {});
    QTRY_COMPARE(app.m_line->count(), 1);
    app.m_line->copy(1);
    app.copyText(u"after image"_s);
    QTRY_COMPARE(pendingJobs.load(), 0);
    QCOMPARE(readSelection("text/plain").bytes, QByteArray("after image"));
}

void CaptureFlow::downloadRetry()
{
    const auto old = ocr::componentsRoot();
    ocr::setComponentsRoot(work(u"retry"_s));
    const auto cleanup = qScopeGuard([&]{ ocr::setComponentsRoot(old); });
    std::atomic_bool cancel{};
    formula::Spec spec{u"test-data"_s, {u"https://example.invalid/"_s}, {}};
    for (const QString& name : {u"first"_s, u"second"_s})
        spec.files.append({name,QCryptographicHash::hash(name.toUtf8(),QCryptographicHash::Sha256).toHex(),name.size()});
    int fetched=0;
    bool retried=false;
    auto get=[&](const QString& url,qint64,qint64,const http::Sink& sink) {
        const auto bytes=QUrl(url).fileName().toUtf8();
        if(bytes=="first") ++fetched;
        else if (!std::exchange(retried,true)) return http::Response{0,{},42};
        sink(bytes.data(),bytes.size());
        return http::Response{200};
    };
    QVERIFY(!formula::install(spec,spec.sources,get,{},cancel).isEmpty());
    QVERIFY(formula::install(spec,spec.sources,get,{},cancel).isEmpty());
    QCOMPARE(fetched,1);
}

void CaptureFlow::hoverReset()
{
    QQuickWindow window;
    WindowFrame frame(false);
    frame.setWindow(&window);
    QMouseEvent move(QEvent::MouseMove,{11,12},{11,12}, Qt::NoButton, {}, {});
    QCoreApplication::sendEvent(&window,&move);
    QCOMPARE(frame.pointer(), QPointF(11,12));
    QEvent leave(QEvent::Leave);
    QCoreApplication::sendEvent(&window,&leave);
    QVERIFY(frame.pointer().x()<0 && frame.pointer().y()<0);
}

void CaptureFlow::scrollReview_data()
{
    QTest::addColumn<int>("issue");
    for (auto id : {2,9,10,11,12})
        QTest::newRow(qPrintable(QString::number(id))) << id;
}
void CaptureFlow::scrollReview()
{
    QFETCH(int,issue);
    Protocol channel({});
    CaptureApp app(channel,qApp->applicationDirPath(),work(QString::number(issue)));
    app.standalone = true;
    app.start({},false);
    route.move(400,320);
    QProcess child;
    child.start(qApp->applicationFilePath(), {u"--test-portal"_s});
    QVERIFY(child.waitForStarted());
    const auto stop=qScopeGuard([&] {noFrames=false; child.terminate(); child.waitForFinished(1500);});
    QTest::qWait(550);
    auto& ctrl = *app.m_capture;
    ctrl.triggerLong();
    QTRY_VERIFY(ctrl.m_reported);
    route.move(135,130);
    route.button(true);
    route.move(415,365);
    route.move(784,609);
    route.button(false);
    QTRY_VERIFY(ctrl.m_long && ctrl.m_long->hasPreview());
    auto& run=*ctrl.m_long;
    QDBusInterface portal(u"org.linuxshun.TestPortal"_s,u"/org/freedesktop/portal/desktop"_s,u"org.freedesktop.portal.RemoteDesktop"_s);
    auto count=[&]{ return portal.call(u"count"_s).arguments().value(0).toInt(); };
    route.move(391,320);
    if(issue==2) {
        bool shown=false, idle=false;
        QTimer poll;
        connect(&poll,&QTimer::timeout,&app,[&]{
            if(auto* dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                shown=true;
                idle=app.idle();
                dialog->reject();
            }
        });
        poll.start(250);
        run.exportTo(LongCapture::Output::SaveAs);
        QTRY_VERIFY(shown);
        QVERIFY(!idle);
        QTRY_VERIFY(app.m_editor && app.m_editor->isOpen());
        return;
    }
    if(issue==9){
        portal.call(u"cover"_s);
        QTest::qWait(250);
        run.setAutoScroll(true);
        QTest::qWait(1200);
        QCOMPARE(count(),0);
        run.cancel();
        return;
    }
    if(issue==11) {
        noFrames=true;
        // 单次取帧偶尔要几百毫秒，等到提示出现再放行。
        QTRY_VERIFY(run.hint().contains(u"重试") || run.hint().contains(u"中断"));
        noFrames=false;
        route.wheel(15);
        QTRY_VERIFY(run.pictureHeight()>480);
        run.cancel();
        return;
    }
    run.setAutoScroll(true);
    QTRY_VERIFY(run.autoScroll());
    QTRY_VERIFY(count()>0);
    if (issue==10) {
        ScrollLadder ladder(false,true);
        ladder.refused(ScrollCursorOutside);
        QCOMPARE(ladder.hint(),ScrollLadder::Hint::MouseOutside);
        route.move(44,780);
        const int sent=count();
        QTest::qWait(600);
        QCOMPARE(count(), sent);
        QCOMPARE(ScrollInput({135,130,650,480}).scroll(ScrollMethod::PostWheel,1).code, int(ScrollNoPattern));
        QVERIFY(run.hint().contains(u"暂停"));
    } else {
        portal.call(u"revoke"_s);
        QTest::qWait(400);
        QVERIFY(!run.autoScroll() && run.hint().contains(u"授权") && !run.hint().contains(u"管理员"));
    }
    run.cancel();
}

void CaptureFlow::downloadCancellation()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QUrl url(u"http://127.0.0.1:%1/test"_s.arg(server.serverPort()));
    std::atomic_bool cancel{}, complete{};
    std::jthread thread([&] {
        models::transfer(url,0,1024,[](auto,auto){ return true; }, true, &cancel);
        complete = true;
    });
    QTRY_VERIFY(server.hasPendingConnections());
    auto* socket = server.nextPendingConnection();
    QTRY_VERIFY(socket->bytesAvailable());
    cancel = true;
    QTRY_VERIFY_WITH_TIMEOUT(complete.load(), 500);
    QTRY_COMPARE_WITH_TIMEOUT(socket->state(), QAbstractSocket::UnconnectedState, 500);

    QTemporaryDir root;
    QVERIFY(root.isValid());
    const auto old = ocr::componentsRoot();
    const auto reset = qScopeGuard([&]{ ocr::setComponentsRoot(old); });
    ocr::setComponentsRoot(root.path());
    const auto spec = ocr::package();
    const auto fixture = screens.absoluteFilePath(u"../components/"_s + spec.version);
    if (QFileInfo::exists(fixture + u"/.ready"_s)) {
        models::Parts cache(root.path());
        cache.save(spec.files.first().sha256, contents(fixture + u'/' + spec.files.first().path));
        QList<int> visits;
        bool fail = true;
        auto get = [&](const QString& url, qint64, const auto&) {
            int at = models::urls.indexOf(url);
            visits << at;
            if (fail && at == 3) return download::Fetched{};
            return download::Fetched{200, contents(fixture + u'/' + spec.files.at(at).path)};
        };
        QVERIFY(models::bundle(get, [](qint64){return true;}).status != 200);
        fail=false;
        auto retry = models::bundle(get, [](qint64){return true;});
        QCOMPARE(visits, QList<int>({1,2,3,3}));
        QCOMPARE(retry.status,200);
        QVERIFY(ocr::verify(retry.body, spec, std::atomic_bool{}).isEmpty());
    }

    const auto previous = root.filePath(u"old"_s);
    QVERIFY(QDir().mkdir(previous));
    QVERIFY(put(previous + u"/model"_s, "old"));
    QTemporaryDir staged(root.filePath(u"pending-XXXXXX"_s));
    QVERIFY(put(staged.filePath(u"model"_s),"new"));
    cancel = false;
    failExchange = true;
    const bool success = models::publish(staged, previous, {u"model"_s}, cancel);
    failExchange = false;
    QVERIFY(!success);
    QCOMPARE(contents(previous + u"/model"_s), QByteArray("old"));
    QVERIFY(models::publish(staged,previous,{u"model"_s},cancel));
    QCOMPARE(contents(previous + u"/model"_s), QByteArray("new"));
}

void CaptureFlow::qrLink()
{
    Protocol channel({});
    CaptureApp app(channel,qApp->applicationDirPath(),work(u"links-open"_s));
    app.standalone=true;
    app.start({},false);
    QDesktopServices::setUrlHandler(u"http"_s, this, "acceptedUrl");
    QDesktopServices::setUrlHandler(u"https"_s, this, "acceptedUrl");
    const auto reset=qScopeGuard([]{ QDesktopServices::unsetUrlHandler(u"http"_s); QDesktopServices::unsetUrlHandler(u"https"_s); });
    for (const auto& url : {u"https://lcstp.com/"_s,u"https://cnb.cool/lcstp/"_s,u"http://lcstp.com./"_s,u"https://cnb.cool./lcstp/"_s}) {
        opened = QUrl();
        const QStringList texts{url};
        app.showCaptureOcr({},1,{320,200,90,90},&texts);
        QVERIFY(opened.isEmpty());
        app.captureOcr().openLink(url);
        QCOMPARE(opened, QUrl(url));
    }
}

void CaptureFlow::scriptCleanup()
{
    const auto folder = work(u"script-cleanup"_s);
    const auto name = u"linuxshun.capture."_s + QString::fromLatin1(QCryptographicHash::hash(folder.toUtf8(),
        QCryptographicHash::Sha256).toHex().left(20)) + u"-scroll"_s;
    QDBusInterface scripts(u"org.kde.KWin"_s,u"/Scripting"_s,u"org.kde.kwin.Scripting"_s);
    auto loaded = [&]{return scripts.call(u"isScriptLoaded"_s,name).arguments().value(0).toBool();};
    QProcess child;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(u"WS_DATA_DIR"_s,folder);
    child.setProcessEnvironment(env);
    child.setProcessChannelMode(QProcess::MergedChannels);
    const auto executable=qApp->applicationDirPath() + u"/LinuxShunCapture"_s;
    child.start(executable,{u"--long"_s});
    QVERIFY(child.waitForStarted());
    const auto stop=qScopeGuard([&]{ if(child.state()!=QProcess::NotRunning){child.kill(); child.waitForFinished(1500);} });
    QByteArray log;
    QTRY_VERIFY_WITH_TIMEOUT((log+=child.readAll()).contains("Capture latency"),5000);
    route.move(130,170);
    route.button(true);
    route.move(370,280);
    route.move(794,590);
    route.button(false);
    QTRY_VERIFY_WITH_TIMEOUT(loaded(),3000);
    child.kill();
    QVERIFY(child.waitForFinished(2000));
    QVERIFY(loaded());
    child.start(executable,{u"--close-pins"_s});
    QVERIFY(child.waitForFinished(5000));
    QCOMPARE(child.exitCode(),0);
    QVERIFY(!loaded());
}
