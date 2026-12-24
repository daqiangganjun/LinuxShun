struct FileHandle {
    int handle=-1;
    explicit FileHandle(int fd):handle(fd){}
    ~FileHandle(){close();}
    void close(){if(handle>=0) ::close(std::exchange(handle,-1));}
    bool valid()const{return handle>=0;}
};

Step fetch(const std::wstring& address,int file,std::uint64_t from,std::uint64_t to,bool whole,
    const std::atomic_bool& cancel,std::atomic<std::uint64_t>& moved,std::string& error,bool zh)
{
    using namespace Qt::StringLiterals;
    QUrl url(QString::fromStdWString(address));
    QNetworkAccessManager manager;
    const bool local=ws::network::local(url);
    for (int i=0;i<8;++i) {
        if (cancel) return Step::Canceled;
        if (!ws::network::allowed(url) || ws::network::local(url)!=local || (!local && url.scheme()!=u"https")) break;
        manager.setProxy(ws::network::proxy(url));
        QNetworkRequest request(url);
        request.setTransferTimeout(30000);
        request.setRawHeader("Accept-Encoding","identity");
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        if (!whole) request.setRawHeader("Range","bytes="+QByteArray::number(qulonglong(from))+'-'+QByteArray::number(qulonglong(to)));
        auto* reply=manager.get(request);
        QEventLoop loop;
        QTimer timer;
        reply->setReadBufferSize(256<<10);
        auto status=[&]{return reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();};
        std::uint64_t at=from;
        std::optional<Step> stop;
        auto consume=[&] {
            while (!stop && reply->bytesAvailable()>0) {
                auto block=reply->read(256<<10);
                if (block.isEmpty()) break;
                if (!whole && (status()==200 || (status()==206 && rangeStart(QString::fromLatin1(reply->rawHeader("Content-Range")).toStdWString())!=from))) {
                    stop=Step::NoRanges;
                    reply->abort();
                    break;
                }
                if (status()!=(whole?200:206)) continue;
                if (at+block.size()>to+1 || pwrite(file,block.data(),block.size(),at)!=block.size()) {
                    error=zh?"下载过大或写入失败，请检查磁盘空间":"Download too large or disk write failed";
                    stop=Step::Failed;
                    reply->abort();
                    break;
                }
                at+=block.size();
                moved+=block.size();
            }
        };
        QObject::connect(reply,&QIODevice::readyRead,&loop,consume);
        QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
        QObject::connect(&timer,&QTimer::timeout,&loop,[&]{if(cancel) reply->abort();});
        timer.start(25);
        if (!reply->isFinished()) loop.exec();
        consume();
        if (cancel) return Step::Canceled;
        if (stop) return *stop;
        int code=status();
        auto redirect=reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (code>=300 && code<400 && !redirect.isEmpty()) {
            url=url.resolved(redirect);
            continue;
        }
        if (!reply->error() && at==to+1 && code==(whole?200:206)) return Step::Done;
        error=(zh?"下载中断，可重试续传。HTTP ":"Download interrupted. Retry to resume. HTTP ")+std::to_string(code);
        return code==404 || code==403 || reply->error()==QNetworkReply::SslHandshakeFailedError ? Step::Failed:Step::Again;
    }
    error=zh?"下载地址或重定向无效":"Invalid download URL or redirect";
    return Step::Failed;
}
