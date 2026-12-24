void addDesktopOptions(QCommandLineParser& parser)
{
    for (auto name : {u"search-in"_s,u"pin"_s,u"hang"_s,u"read-text"_s,u"show-preview"_s})
        parser.addOption({QString(name),QStringLiteral("Open a desktop action."),QStringLiteral("path")});
    parser.addPositionalArgument(u"links"_s,u"More image paths or a winshun:// link."_s);
}

std::optional<QString> desktopCommand(const QCommandLineParser& parser)
{
    auto paths=parser.positionalArguments();
    QString verb;
    for (auto name : {u"search-in"_s,u"pin"_s,u"hang"_s,u"read-text"_s,u"show-preview"_s}) {
        if (!parser.isSet(name)) continue;
        if (!verb.isEmpty()) return {};
        verb=name;
        paths=parser.values(name)+paths;
    }
    if (verb.isEmpty()) {
        if (paths.isEmpty()) return QString();
        if (paths.size()!=1 || !paths.front().startsWith(u"winshun://",Qt::CaseInsensitive)) return {};
        verb=u"url"_s;
    } else {
        if (paths.isEmpty() || paths.size()>100 || (verb!=u"pin" && verb!=u"hang" && paths.size()!=1)) return {};
        for (auto& path : paths) {
            if (path.isEmpty()) return {};
            if (path.startsWith(u"file://")) {
                auto url=QUrl(path);
                if (!url.isLocalFile() || !url.host().isEmpty()) return {};
                path=url.toLocalFile();
            }
            path=QFileInfo(path).absoluteFilePath();
        }
    }
    const auto data=QJsonDocument(QJsonObject{{u"verb"_s,verb},{u"paths"_s,QJsonArray::fromStringList(paths)}}).toJson(QJsonDocument::Compact);
    if (data.size()>48000) return {};
    return u"desktop:"_s+QString::fromUtf8(data);
}

void App::runDesktopCommand(const QString& encoded)
{
    const auto data=QJsonDocument::fromJson(encoded.toUtf8()).object();
    const auto verb=data.value(u"verb"_s).toString();
    auto paths=data.value(u"paths"_s).toVariant().toStringList();
    if (paths.isEmpty() || paths.size()>100) return showDesktopError(tr("无法识别桌面命令。"));
    const auto path=paths.first();
    if (verb==u"url") {
        const auto request=winshunuri::parse(path);
        if (request.kind==winshunuri::Kind::Settings) showSettingsAt(request);
        else showLauncher(request.text);
        return;
    }
    if (std::ranges::any_of(paths,[](const auto& name){return !name.startsWith(u'/') || name.contains(QChar::Null);}))
        return showDesktopError(tr("只支持本机绝对路径。"));
    if (verb==u"show-preview") {
        if (!m_standalonePreview) {
            m_standalonePreview=std::make_unique<FilePreview>(u"quicklook"_s,false);
            m_qml->addImageProvider(u"quicklook"_s,m_standalonePreview->imageProvider());
            m_standalonePreview->setWindowFactory([this]{
                return makePreviewWindow(*m_standalonePreview,nullptr,m_standaloneFrame,u"QuickLook"_s);
            });
            connect(m_standalonePreview.get(),&FilePreview::openRequested,this,[this]{
                shell::open(m_standalonePreview->path(),false,[](bool ok){if (!ok) showDesktopError(tr("请检查文件权限和默认应用。"));});
            });
        }
        m_standalonePreview->setStandalone(activeOutput());
        m_standalonePreview->show({path,QFileInfo(path).fileName()});
    } else if (verb==u"search-in") {
        m_launcher->setScope(Launcher::Files);
        showLauncher();
        setPanel(true);
        m_launcher->setFolderFilter(path);
    } else if (verb==u"pin" || verb==u"hang" || verb==u"read-text") {
        const auto action=verb==u"read-text"?u"ocr"_s:verb;
        const auto dispatch=[this,action,paths] {
            int slot=0;
            for (const auto& image:paths) pictureAction(action,0,image,false,slot++);
        };
        if (!m_pluginHost || !screenshotPluginOn()) return showDesktopError(tr("请先在设置里启用截图插件。"));
        const auto ready=[this] {
            return m_pluginHost->state(u"winshun.capture"_s).status==plugin::Host::State::Status::Running;
        };
        if (ready()) return dispatch();
        auto* wait=new QTimer(this);
        connect(wait,&QTimer::timeout,this,[this,wait,dispatch,ready,end=QDeadlineTimer(8000)] {
            if (m_desktop->stopping) {wait->stop();wait->deleteLater();return;}
            if (!ready() && screenshotPluginOn() && !end.hasExpired()) return;
            wait->stop();
            wait->deleteLater();
            if (ready()) dispatch();
            else showDesktopError(tr("截图插件启动超时，请在插件页检查运行状态。"));
        });
        wait->start(50);
    } else showDesktopError(tr("不支持此桌面命令。"));
}
