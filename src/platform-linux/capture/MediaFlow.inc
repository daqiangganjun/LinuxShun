namespace {
class MediaPage {
    QProcess page;
public:
    explicit MediaPage(bool windowed=false)
    {
        page.setProcessChannelMode(QProcess::ForwardedChannels);
        QStringList args{u"--motion"_s};
        if (windowed) args<<u"--windowed"_s;
        page.start(qApp->applicationFilePath(),args);
        page.waitForStarted(2000);
        QTest::qWait(750);
    }
    ~MediaPage() { page.terminate(); page.waitForFinished(2000); }
};
void chooseRegion(NestedInput& route)
{
    route.move(165,175);
    route.button(true);
    route.move(360,330);
    route.move(964,654);
    route.button(false);
}
void validateVideo(const QString& path,QSize size,bool sound,int minFrames)
{
    using namespace recording;
    const auto details=probe(path);
    const auto streams=details.value(u"streams"_s).toArray();
    QCOMPARE(streams.size(),sound ? 2 : 1);
    const auto video=streams.first().toObject();
    QCOMPARE(video.value(u"codec_name"_s).toString(),u"h264"_s);
    QCOMPARE(QSize(video.value(u"width"_s).toInt(),video.value(u"height"_s).toInt()),size);
    const double seconds=video.value(u"duration"_s).toString().toDouble();
    QVERIFY(seconds>0.35);
    if (sound) {
        const auto audio=streams.last().toObject();
        QCOMPARE(audio.value(u"codec_name"_s).toString(),u"aac"_s);
        QVERIFY(std::abs(seconds-audio.value(u"duration"_s).toString().toDouble())<0.12);
        QVERIFY(peakPcm(path)>100);
    }
    int count=0,background=0;
    QCOMPARE(forEachFrame(path,[&](qint64,const uchar* pixels,LONG stride) {
        ++count;
        const uchar* bgr=pixels+stride*size.height()/4+48;
        if (bgr[0]>120 && bgr[1]>85 && bgr[2]<65) ++background;
    }),0);
    QVERIFY2(count>=minFrames,qPrintable(QString::number(count)));
    QVERIFY2(background>=count*0.90,qPrintable(QString::number(background)));
}
}

void CaptureFlow::mediaRecording()
{
    if (!qEnvironmentVariableIsSet("MEDIA_FLOW")) QSKIP("Private PipeWire session required");
    MediaPage page;
    Protocol channel({});
    CaptureApp app(channel,qApp->applicationDirPath(),work(u"media"_s));
    app.standalone=true;
    app.start({},false);
    auto& ctrl=*app.m_capture;
    ctrl.triggerRecord();
    QTRY_VERIFY(ctrl.m_reported);
    record(u"42-record-select"_s);
    chooseRegion(route);
    QTRY_VERIFY(ctrl.m_recorder && ctrl.m_recorder->visible());
    auto& r=*ctrl.m_recorder;
    QCOMPARE(r.region().size(),QSize(800,480));
    r.setCountdown(true);
    r.setSystemAudio(true);
    r.setMicrophone(true);
    r.setFrameRate(30);
    r.setCursorTrail(true);
    r.setMouseButtons(true);
    r.setKeys(Recorder::KeysAll);
    r.setClickHighlights(true);
    QTest::qWait(450);
    record(u"43-record-ready"_s);
    r.start();
    QCOMPARE(r.stage(),Recorder::Counting);
    record(u"44-counting"_s);
    r.skipCountdown();
    QTRY_VERIFY_WITH_TIMEOUT(r.stage()==Recorder::Recording || r.stage()==Recorder::Failed,10000);
    QCOMPARE(r.stage(),Recorder::Recording);
    QProcess mic, speaker;
    const auto play=[&](QProcess& proc,QString device) {
        proc.start(u"pw-play"_s,{u"--target"_s,device,u"resources/sounds/shutter.wav"_s});
        QVERIFY(proc.waitForStarted());
        QTest::qWait(500);
        QVERIFY(proc.waitForFinished(1000) || proc.state()==QProcess::NotRunning);
        QCOMPARE(proc.exitCode(),0);
    };
    play(speaker,u"VirtualSpeakers"_s);
    r.pause();
    QCOMPARE(r.stage(),Recorder::Paused);
    record(u"45-paused"_s);
    QTest::qWait(350);
    r.pause();
    QCOMPARE(r.stage(),Recorder::Recording);
    play(mic,u"TestMicFeed"_s);
    r.draw();
    QTRY_VERIFY(app.presenterOpen());
    QVERIFY(app.presenter().presenter().current()->cursorItem());
    auto* ink=app.presenter().presenter().current()->cursorItem()->window();
    QVERIFY(ink);
    QTRY_VERIFY(ink->isExposed());
    QSignalSpy painted(ink,&QQuickWindow::frameSwapped);
    ink->update();
    QTRY_VERIFY(!painted.isEmpty());
    route.move(340,330);
    route.button(true);
    route.move(460,416);
    route.move(665,345);
    route.button(false);
    QTRY_VERIFY(app.presenter().presenter().canUndo());
    route.key(KEY_LEFTCTRL);
    record(u"46-ink-record"_s);
    QTest::qWait(550);
    r.finish();
    QTRY_VERIFY_WITH_TIMEOUT(!r.running(),7000);
    app.togglePresenter();
    QVERIFY2(r.stage()==Recorder::Done,qPrintable(r.error()));
    QQuickWindow* panel=nullptr;
    for (auto* w:qGuiApp->allWindows()) if (w->property("recorder").isValid()) panel=qobject_cast<QQuickWindow*>(w);
    QVERIFY(panel);
    QVERIFY(!panel->findChild<QQuickItem*>(u"recordingPreview"_s));
    QVERIFY(!panel->findChild<QQuickItem*>(u"exportGIF"_s));
    record(u"47-recorded"_s);
    validateVideo(r.filePath(),{800,480},true,25);
    auto samples=recording::decodeWith(u"ffmpeg"_s,{u"-v"_s,u"error"_s,u"-i"_s,r.filePath(),u"-vn"_s,u"-ac"_s,u"1"_s,u"-f"_s,u"s16le"_s,u"pipe:1"_s});
    int first=-1,lastPeak=-1;
    for (int i=0;i+1<samples.size();i+=2) {
        qint16 amplitude;
        memcpy(&amplitude,samples.constData()+i,2);
        if (std::abs(int(amplitude))>1000) {
            if (first<0) first=i;
            lastPeak=i;
        }
    }
    qInfo()<<"Audio endpoints, first and last peak ms"<<first/96<<lastPeak/96;
    QVERIFY(first>=0 && lastPeak-first>96*400);
    QImage last=recording::lastFrame(r.filePath(),{800,480},1);
    int red=0, keys=0;
    for (int y=0;y<last.height();++y) for(int x=0;x<last.width();++x) {
        const auto color=last.pixelColor(x,y);
        if (x>100 && x<510 && y>90 && y<272 && color.red()>170 && color.green()<75) ++red;
        if (x>710 && y>345 && color.value()<90) ++keys;
    }
    QVERIFY(last.save(screens.filePath(u"48-mp4-frame.png"_s)));
    QVERIFY(red>300);
    QVERIFY(keys>80);
    r.close();
}

void CaptureFlow::mediaGif()
{
    if (!qEnvironmentVariableIsSet("MEDIA_FLOW")) QSKIP("Private PipeWire session required");
    MediaPage page;
    Protocol channel({});
    CaptureApp app(channel,qApp->applicationDirPath(),work(u"gif"_s));
    app.standalone=true;
    app.start({},false);
    auto& ctrl=*app.m_capture;
    ctrl.triggerRecord();
    QTRY_VERIFY(ctrl.m_reported);
    chooseRegion(route);
    QTRY_VERIFY(ctrl.m_recorder && ctrl.m_recorder->visible());
    auto& r=*ctrl.m_recorder;
    r.setFormat(Recorder::Gif);
    r.setQuality(Recorder::SmallFile);
    r.setCountdown(false);
    QCOMPARE(r.savedFrameRate(),10);
    r.start();
    QTRY_VERIFY_WITH_TIMEOUT(r.stage()==Recorder::Recording || r.stage()==Recorder::Failed,10000);
    QVERIFY2(r.stage()==Recorder::Recording,qPrintable(r.error()));
    record(u"49-record-gif"_s);
    QTest::qWait(1100);
    r.finish();
    QTRY_VERIFY_WITH_TIMEOUT(!r.running(),8500);
    QVERIFY2(r.stage()==Recorder::Done,qPrintable(r.error()));
    QImageReader gif(r.filePath());
    QCOMPARE(gif.size(),QSize(800,480));
    QVERIFY(gif.imageCount()>=8);
    QVERIFY(gif.read().pixelColor(80,80).blue()>115);
    record(u"50-gif-saved"_s);
    r.close();
}

void CaptureFlow::mediaPerformance()
{
    if (!qEnvironmentVariableIsSet("MEDIA_FLOW")) QSKIP("Private PipeWire session required");
    MediaPage page;
    Protocol channel({});
    CaptureApp app(channel,qApp->applicationDirPath(),work(u"perf"_s));
    app.standalone=true;
    app.start({},false);
    auto& r=app.m_capture->recorder();
    r.prepare({165,175,800,480},nullptr,1);
    r.setFullScreen(true);
    QCOMPARE(r.region().size(),QSize(1920,1080));
    r.setFrameRate(60);
    r.setCountdown(false);
    r.setSystemAudio(false);
    r.setMicrophone(false);
    r.setCursor(false);
    auto cpu=[] {
        rusage children{},self{};
        getrusage(RUSAGE_CHILDREN,&children);
        getrusage(RUSAGE_SELF,&self);
        double seconds=0;
        for (const auto& t:{children.ru_utime,children.ru_stime,self.ru_utime,self.ru_stime})
            seconds+=t.tv_sec+t.tv_usec/1e6;
        return seconds;
    };
    const auto from=cpu();
    r.start();
    QTRY_VERIFY_WITH_TIMEOUT(r.stage()==Recorder::Recording || r.stage()==Recorder::Failed,10000);
    QVERIFY2(r.stage()==Recorder::Recording,qPrintable(r.error()));
    QTest::qWait(5100);
    r.finish();
    QTRY_VERIFY_WITH_TIMEOUT(!r.running(),6000);
    const double used=cpu()-from;
    QVERIFY2(r.stage()==Recorder::Done,qPrintable(r.error()));
    auto stream=recording::probe(r.filePath()).value(u"streams"_s).toArray().first().toObject();
    const auto duration=stream.value(u"duration"_s).toString().toDouble();
    QVERIFY(duration>=5);
    int frames=0;
    QImage last;
    recording::Decoder decoder(r.filePath());
    qint64 time=0, span=0;
    while (decoder.next(time,span)) { ++frames; if (frames==1) last=decoder.image(); }
    QVERIFY(frames>0);
    QVERIFY(last.save(screens.filePath(u"51-full-frame.png"_s)));
    QCOMPARE(last.size(),QSize(1920,1080));
    int panelPixels=0;
    for (int y=130;y<310;++y)
        for (int x=825;x<1650;++x)
            if (last.pixelColor(x,y).red()>210) ++panelPixels;
    QVERIFY(panelPixels<20);
    qInfo()<<"Full HD capture CPU percent"<<used*100/duration<<"frames"<<frames<<"seconds"<<duration
           <<"drop percent"<<100*std::max(0.,1.-frames/(duration*60));
    r.close();
}
void CaptureFlow::mediaWindow()
{
    if (!qEnvironmentVariableIsSet("MEDIA_FLOW")) QSKIP("Private PipeWire session required");
    Protocol channel({});
    CaptureApp app(channel,qApp->applicationDirPath(),work(u"win"_s));
    app.standalone=true;
    app.start({},false);
    MediaPage page(true);
    auto& ctrl=*app.m_capture;
    ctrl.platform->outputs=currentOutputs();
    QTRY_VERIFY((ctrl.platform->snapshot(),!ctrl.platform->whole(true).isEmpty()));
    auto region=ctrl.platform->whole(true);
    auto id=ctrl.platform->windowId(region);
    QVERIFY(!id.isEmpty());
    auto& r=ctrl.recorder();
    qInfo()<<"KWin window stream selected";
    r.selectedWindow=id;
    r.prepare(region,nullptr,1);
    r.setCountdown(false);
    r.setSystemAudio(false);
    r.setMicrophone(false);
    r.start();
    QTRY_VERIFY_WITH_TIMEOUT(r.stage()==Recorder::Recording || r.stage()==Recorder::Failed,11000);
    QVERIFY2(r.stage()==Recorder::Recording,qPrintable(r.error()));
    QTest::qWait(1100);
    r.finish();
    QTRY_VERIFY_WITH_TIMEOUT(!r.running(),7000);
    QVERIFY2(r.stage()==Recorder::Done,qPrintable(r.error()));
    validateVideo(r.filePath(),region.size(),false,10);
    record(u"52-window-saved"_s);
    r.close();
}
void CaptureFlow::mediaCrash()
{
    if (!qEnvironmentVariableIsSet("MEDIA_FLOW")) QSKIP("Private PipeWire session required");
    QProcess proc;
    proc.start(qApp->applicationDirPath()+u"/WinShunCapture"_s,{u"--recording-worker"_s});
    QVERIFY(proc.waitForStarted());
    const auto path=work(u"recovery"_s)+u"/clip.mp4"_s;
    const QJsonObject request{{u"operation"_s,u"record"_s},{u"path"_s,path},{u"temporary"_s,path+u".partial.mp4"_s},
        {u"software"_s,true},{u"region"_s,QJsonArray{0,0,320,240}},{u"syntheticMs"_s,15000}};
    proc.write(QJsonDocument(request).toJson(QJsonDocument::Compact)+'\n');
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(path+u".partial.mp4"_s).size()>2500,5000);
    QTest::qWait(1000);
    proc.kill();
    QVERIFY(proc.waitForFinished(2000));
    QVERIFY(!QFileInfo::exists(path));
    int decoded=0;
    QCOMPARE(recording::forEachFrame(path+u".partial.mp4"_s,[&](auto,auto,auto){++decoded;}),0);
    QVERIFY(decoded>=10);
    QProcess limited;
    limited.setChildProcessModifier([] {
        ::signal(SIGXFSZ,SIG_IGN);
        const rlimit limit{56*1024,56*1024};
        if (setrlimit(RLIMIT_FSIZE,&limit)) _exit(2);
    });
    limited.start(qApp->applicationDirPath()+u"/WinShunCapture"_s,{u"--recording-worker"_s});
    QVERIFY(limited.waitForStarted());
    auto full=request;
    full[u"path"_s]=path+u"-full.mp4"_s;
    full[u"temporary"_s]=path+u"-full.partial.mp4"_s;
    limited.write(QJsonDocument(full).toJson(QJsonDocument::Compact)+'\n');
    QVERIFY(limited.waitForFinished(12500));
    QCOMPARE(limited.exitCode(),0);
    const auto answer=QJsonDocument::fromJson(limited.readAllStandardOutput().trimmed().split('\n').last()).object();
    QVERIFY(!answer.value(u"error"_s).toString().isEmpty());
    QVERIFY(!QFileInfo::exists(path+u"-full.mp4"_s));
    decoded=0;
    const auto partial=answer.value(u"path"_s).toString();
    QVERIFY(QFileInfo::exists(partial));
    QCOMPARE(recording::forEachFrame(partial,[&](auto,auto,auto){++decoded;}),0);
    const auto metadata=recording::probe(partial).value(u"format"_s).toObject();
    QVERIFY(metadata.value(u"duration"_s).toString().toDouble()>=0.3);
    QVERIFY(decoded>=10);
}
void CaptureFlow::mediaPresenter()
{
    if (!qEnvironmentVariableIsSet("MEDIA_FLOW")) QSKIP("Private PipeWire session required");
    MediaPage page;
    Protocol channel({});
    CaptureApp app(channel,qApp->applicationDirPath(),work(u"present"_s));
    app.standalone=true;
    app.start({},false);
    app.togglePresenter();
    auto& presenter=app.presenter().presenter();
    QTRY_VERIFY(presenter.isOpen());
    QVERIFY(presenter.current()->cursorItem());
    QTRY_VERIFY(presenter.current()->cursorItem()->window()->isExposed());
    route.move(280,410);
    route.button(true);
    route.move(410,340);
    route.move(720,550);
    route.button(false);
    QTRY_VERIFY(presenter.canUndo());
    record(u"53-present-pen"_s);
    presenter.setLaser(true);
    route.move(510,230);
    route.button(true);
    route.move(618,275);
    route.move(900,320);
    QTimer motion;
    int step=0;
    connect(&motion,&QTimer::timeout,&app,[&]{route.move(930+(step++%6)*40,350);});
    motion.start(70);
    record(u"54-laser"_s);
    motion.stop();
    route.button(false);
    presenter.setLaser(false);
    route.key(KEY_K);
    QTRY_COMPARE(presenter.board(),int(capture::presenter::Board::Black));
    record(u"55-black"_s);
    route.key(KEY_K);
    QTRY_COMPARE(presenter.board(),0);
    presenter.through();
    QCOMPARE(presenter.mode(),capture::presenter::Mode::Through);
    presenter.hotkey();
    QCOMPARE(presenter.mode(),capture::presenter::Mode::Draw);
    presenter.close();
    QVERIFY(!app.presenterOpen());
}

void CaptureFlow::selectedTranslation()
{
    const QString root=work(u"selection"_s);
    QTcpServer service;
    QVERIFY(service.listen(QHostAddress::LocalHost));
    QVERIFY(put(root+u"/WinShun.ini"_s,"[Plugin.winshun.translate]\nSetting.provider=openai\nSetting.endpoint=http://127.0.0.1:"
        +QByteArray::number(service.serverPort())+"/v1\nSetting.model=example\n"));
    Protocol channel({});
    CaptureApp app(channel,qApp->applicationDirPath(),root);
    app.standalone=true;
    app.start({},false);
    LayerImage owner(true);
    owner.image=sample();
    owner.place({120,120},true);
    owner.show();
    QTRY_VERIFY(owner.isExposed());
    route.move(188,180);
    route.button(true);
    route.button(false);
    auto* clip=QGuiApplication::clipboard();
    QVERIFY(clip->supportsSelection());
    clip->setText(u"selected phrase"_s,QClipboard::Selection);
    QTest::qWait(120);
    app.localCommand({u"--translate-selection"_s});
    QTRY_VERIFY(service.hasPendingConnections());
    auto* socket=service.nextPendingConnection();
    QByteArray bytes;
    QTRY_VERIFY((bytes+=socket->readAll()).contains("selected phrase"));
    const QByteArray body=R"({"choices":[{"message":{"content":"选中的短语"}}]})";
    socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "+
        QByteArray::number(body.size())+"\r\nConnection: close\r\n\r\n"+body);
    socket->disconnectFromHost();
    QTRY_COMPARE(app.captureOcr().translation(),u"选中的短语"_s);
    QCOMPARE(app.captureOcr().text(),u"selected phrase"_s);
    record(u"58-selection-translation"_s);
    app.closeCaptureOcr();
}
