bool VideoView::open()
{
    const auto epoch=++m_generation;
    auto* player=new QMediaPlayer(this);
    m_engine=player;
    if (!qEnvironmentVariableIsSet("LINUXSHUN_NESTED") && QGuiApplication::platformName()==QStringLiteral("wayland")) {
        m_output=new QAudioOutput(player);
        m_output->setVolume(float(s_volume));
        m_output->setMuted(s_muted);
        player->setAudioOutput(m_output);
    }
    auto* sink=new QVideoSink(player);
    player->setVideoSink(sink);
    connect(sink,&QVideoSink::videoFrameChanged,this,[this,epoch](const QVideoFrame& frame) {
        if (epoch!=m_generation || !frame.isValid()) return;
        auto image=frame.toImage();
        if (image.isNull()) return;
        if (m_videoSize!=image.size()) {
            m_videoSize=image.size();
            emit videoSizeChanged();
            emit videoRectChanged();
        }
        const bool first=m_frame.isNull();
        m_frame=std::move(image);
        m_frameNew=true;
        update();
        if (first) emit hasFrameChanged();
    },Qt::QueuedConnection);
    auto sync=[this,epoch,player] {
        if (epoch!=m_generation) return;
        if (player->mediaStatus()==QMediaPlayer::InvalidMedia) {
            qWarning("Media preview failed (Qt error %d)",int(player->error()));
            setStatus(Failed);
        } else if (player->mediaStatus()>=QMediaPlayer::LoadedMedia) setStatus(Ready);
        m_position=player->position()/1000.0;
        m_duration=player->duration()/1000.0;
        m_playing=player->isPlaying();
        m_ended=player->mediaStatus()==QMediaPlayer::EndOfMedia;
        emit playingChanged();
        emit positionChanged();
        emit durationChanged();
    };
    connect(player,&QMediaPlayer::positionChanged,this,sync);
    connect(player,&QMediaPlayer::mediaStatusChanged,this,sync);
    connect(player,&QMediaPlayer::durationChanged,this,sync);
    connect(player,&QMediaPlayer::playbackStateChanged,this,sync);
    connect(player,&QMediaPlayer::errorOccurred,this,sync);
    setStatus(Loading);
    player->setSource(QUrl::fromLocalFile(m_source));
    player->play();
    return true;
}

void VideoView::close()
{
    ++m_generation;
    if (auto* player=std::exchange(m_engine,nullptr)) {
        player->stop();
        player->deleteLater();
    }
    m_output=nullptr;
    m_frame={};
    m_frameNew=m_playing=m_ended=false;
    m_duration=m_position=0;
    m_videoSize={};
    update();
    emit playingChanged();
    emit hasFrameChanged();
    emit durationChanged();
    emit positionChanged();
    emit videoSizeChanged();
}
