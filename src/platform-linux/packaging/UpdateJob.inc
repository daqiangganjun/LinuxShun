namespace {
constexpr qint64 maxDeb = 256 * 1024 * 1024;

QByteArray signingKey()
{
#ifdef LINUXSHUN_UPDATE_TEST
    return QByteArray::fromHex(qgetenv("LINUXSHUN_TEST_PUB"));
#else
    return QByteArray::fromHex(LINUXSHUN_PUBLIC_HEX);
#endif
}

bool verifies(QByteArrayView sums, QByteArrayView signature)
{
    const auto bytes = signingKey();
    if (bytes.size() != 32 || signature.size() != 64) return false;
    const auto raw = [](QByteArrayView b) { return reinterpret_cast<const unsigned char*>(b.data()); };
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, raw(bytes), bytes.size()), EVP_PKEY_free);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    return key && ctx && EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr, key.get()) == 1
        && EVP_DigestVerify(ctx.get(), raw(signature), signature.size(), raw(sums), sums.size()) == 1;
}

QUrl assetUrl(const QString& version, const QString& name)
{
    auto path = u"/daqiangganjun/LinuxShun/releases/download/v"_s + version + u'/' + name;
#ifdef LINUXSHUN_UPDATE_TEST
    return feed().resolved(QUrl(path));
#else
    return QUrl(u"https://github.com"_s + path);
#endif
}

bool allowedRedirect(const QUrl& url)
{
    return url.scheme() == u"https" && url.userInfo().isEmpty() && url.port(443) == 443
        && (url.host() == u"release-assets.githubusercontent.com" || url.host() == u"objects.githubusercontent.com");
}
}

bool Updater::packageInstall() const
{
    if (signingKey().size() != 32) return false;
#ifdef LINUXSHUN_UPDATE_TEST
    return qgetenv("LINUXSHUN_TEST_INSTALLED") == "1" && feed().scheme() == u"http";
#else
    return package::installed() && feed().scheme() == u"https";
#endif
}

struct Updater::Job {
    QString version;
    QString name;
    QByteArray sums;
    QByteArray signature;
    QByteArray expected;
    QCryptographicHash hash{QCryptographicHash::Sha256};
    QTemporaryFile payload;
    QPointer<QNetworkReply> reply;
    QUrl redirect;
    int redirects = 0;
    bool fetchingDeb = false;
};

void Updater::setStage(Stage stage)
{
    m_stage = stage;
    if (stage == Stage::Idle) m_job.reset();
    emit installChanged();
}

void Updater::fail(const QString& problem)
{
    qWarning("Package update failed at stage %d", int(m_stage));
    m_installProblem = problem;
    setStage(Stage::Idle);
}

void Updater::install()
{
    if (m_stage != Stage::Idle || !m_release || m_checking) return;
    if (!packageInstall()) return openDownloadPage();
    const QString version = availableVersion();
    if (!versionPattern.match(version).hasMatch() || version.count(u'.') != 3 || !release::isNewer(version, currentVersion()))
        return fail(tr("版本号不符合 LinuxShun 安装包格式，请手动下载。"));
    m_installProblem.clear();
    auto job = std::make_shared<Job>();
    job->version = version;
    job->name = u"linuxshun_"_s + version + u"_amd64.deb"_s;
    job->payload.setFileTemplate(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation)
                                 + u"/linuxshun-update-XXXXXX.deb"_s);
    if (!job->payload.open()) return fail(tr("无法创建更新文件，请检查运行目录权限和可用空间。"));
    m_received = m_total = 0;
    m_job = job;
    setStage(Stage::Downloading);
    emit installStarted(version);
    startDownload(job);
}

void Updater::cancelInstall()
{
    if (m_stage != Stage::Downloading || !m_job) return;
    auto job = m_job;
    setStage(Stage::Idle);
    if (job->reply) job->reply->abort();
}

void Updater::startDownload(const std::shared_ptr<Job>& job)
{
    if (m_job != job) return;
    const bool deb = job->fetchingDeb;
    const QString file = deb ? job->name : job->sums.isEmpty() ? u"SHA256SUMS"_s : u"SHA256SUMS.sig"_s;
    const QUrl url = job->redirect.isEmpty() ? assetUrl(job->version, file) : job->redirect;
    auto* network = networkFor(this, url);
    QNetworkRequest request(url);
    configure(request);
    auto* reply = network->get(request);
    reply->setReadBufferSize(256 * 1024);
    job->reply = reply;
    const auto receive = [this, job, deb, reply] {
        if (m_job != job || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) return;
        while (reply->bytesAvailable()) {
            auto bytes = reply->read(128 * 1024);
            if (bytes.isEmpty()) break;
            if (!deb) {
                if (reply->property("data").toByteArray().size() + bytes.size() > 4096) {
                    fail(tr("更新校验文件过大。"));
                    return reply->abort();
                }
                reply->setProperty("data", reply->property("data").toByteArray() + bytes);
                continue;
            }
            m_total = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
            if (m_received + bytes.size() > maxDeb || m_total > maxDeb) {
                fail(tr("安装包超过大小上限。"));
                return reply->abort();
            }
            if (job->payload.write(bytes) != bytes.size()) {
                fail(tr("安装包写入失败，请检查可用空间。"));
                return reply->abort();
            }
            job->hash.addData(bytes);
            m_received += bytes.size();
            emit installChanged();
        }
    };
    connect(reply, &QNetworkReply::readyRead, this, receive);
    connect(reply, &QNetworkReply::finished, this, [=, this] {
        network->deleteLater();
        if (m_job != job) return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status >= 300 && status < 400) {
            const auto target = url.resolved(reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl());
            if (++job->redirects > 3 || !allowedRedirect(target))
                return fail(tr("更新下载重定向到了不受信任的地址。"));
            job->redirect = target;
            return startDownload(job);
        }
        if (status != 200 || reply->error() != QNetworkReply::NoError)
            return fail(tr("下载 %1 失败，请检查网络连接（HTTP %2，%3）。").arg(file).arg(status).arg(int(reply->error())));
        receive();
        if (m_job != job) return;
        job->redirect = QUrl();
        job->redirects = 0;
        if (!deb) {
            auto bytes = reply->property("data").toByteArray();
            if (bytes.isEmpty()) return fail(tr("更新校验文件为空。"));
            if (job->sums.isEmpty()) job->sums = bytes;
            else {
                job->signature = bytes;
                if (!verifies(job->sums, bytes)) return fail(tr("发布签名无效，已停止安装。"));
                job->expected = job->sums.left(64);
                if (job->expected.size() != 64 || QByteArray::fromHex(job->expected).toHex() != job->expected
                    || job->sums != job->expected + "  " + job->name.toLatin1() + '\n')
                    return fail(tr("校验清单与目标版本不匹配。"));
                job->fetchingDeb = true;
            }
            return startDownload(job);
        }
        setStage(Stage::Verifying);
        if (!m_received || (m_total && m_received != m_total) || !job->payload.flush())
            return fail(tr("安装包下载不完整，请重试。"));
        if (job->hash.result().toHex() != job->expected) return fail(tr("安装包 SHA-256 校验失败，已停止安装。"));
        runSetup(job);
    });
}

void Updater::runSetup(const std::shared_ptr<Job>& job)
{
    state().setValue(u"PendingVersion"_s, job->version);
    setStage(Stage::Installing);
    // dpkg 会先让宿主正常退出，安装进程不能随 Updater 析构被终止。
    auto* process = new QProcess;
    process->setStandardInputFile(job->payload.fileName());
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    const QStringList args{job->version, QString::fromLatin1(job->expected), QString::fromLatin1(job->signature.toHex())};
    connect(process, &QProcess::errorOccurred, this, [this, job, process](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        state().setValue(u"PendingVersion"_s, QString());
        process->deleteLater();
        if (m_job == job) fail(tr("无法启动系统授权程序，请检查是否安装 pkexec。"));
    });
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    connect(process, &QProcess::finished, this, [this, job](int code, QProcess::ExitStatus status) {
        if (m_job != job) return;
        state().setValue(u"PendingVersion"_s, QString());
        if (status == QProcess::NormalExit && code == 0) return setStage(Stage::Idle);
        if (code == 126) return fail(tr("已取消安装授权。"));
        if (code == 127) return fail(tr("系统未授权安装，请检查权限。"));
        fail(tr("系统安装失败（退出码 %1），请检查磁盘空间和软件包依赖。").arg(code));
    });
#ifdef LINUXSHUN_UPDATE_TEST
    process->start(qEnvironmentVariable("LINUXSHUN_TEST_INSTALLER"), args);
#else
    process->start(u"/usr/bin/pkexec"_s, QStringList{u"--disable-internal-agent"_s, u"/usr/lib/linuxshun/install-update"_s} + args);
#endif
}
