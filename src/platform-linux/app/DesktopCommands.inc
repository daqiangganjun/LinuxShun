void addDesktopOptions(QCommandLineParser& parser)
{
    for (auto name : {u"search-in"_s,u"pin"_s,u"hang"_s,u"read-text"_s,u"show-preview"_s,u"open-file"_s})
        parser.addOption({QString(name),QStringLiteral("Open a desktop action."),QStringLiteral("path")});
    parser.addOption({u"plugin-files"_s,u"Open a bundled plugin file action."_s,u"plugin/command"_s});
    parser.addPositionalArgument(u"links"_s,u"More image paths or a linuxshun:// link."_s);
}

static bool validDesktopCount(QStringView verb, qsizetype count)
{
    if (verb.startsWith(u"files/")) return count>0 && count<=1000;
    if (verb==u"pin" || verb==u"hang") return count>0 && count<=100;
    return count==1;
}

std::optional<QString> desktopCommand(const QCommandLineParser& parser)
{
    auto paths=parser.positionalArguments();
    QString verb;
    if (parser.isSet(u"plugin-files"_s)) {
        const auto action=parser.value(u"plugin-files"_s);
        if (action.count(u'/')!=1 || action.size()>256) return {};
        verb=u"files/"_s+action;
    }
    for (auto name : {u"search-in"_s,u"pin"_s,u"hang"_s,u"read-text"_s,u"show-preview"_s,u"open-file"_s}) {
        if (!parser.isSet(name)) continue;
        if (!verb.isEmpty()) return {};
        verb=name;
        paths=parser.values(name)+paths;
    }
    if (verb.isEmpty()) {
        if (paths.isEmpty()) return QString();
        if (paths.size()!=1 || !paths.front().startsWith(u"linuxshun://",Qt::CaseInsensitive)) return {};
        verb=u"url"_s;
    } else {
        if (!validDesktopCount(verb,paths.size())) return {};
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
    if (!validDesktopCount(verb,paths.size())) return showDesktopError(tr("无法识别桌面命令。"));
    const auto path=paths.first();
    if (verb==u"url") {
        const auto request=winshunuri::parse(path);
        if (request.kind==winshunuri::Kind::Settings) showSettingsAt(request);
        else showLauncher(request.text);
        return;
    }
    if (std::ranges::any_of(paths,[](const auto& name){return !name.startsWith(u'/') || name.contains(QChar::Null);}))
        return showDesktopError(tr("只支持本机绝对路径。"));
    if (verb.startsWith(u"files/")) {
        const auto id=verb.section(u'/',1,1);
        const auto command=verb.section(u'/',2);
        const auto* entry=m_pluginHost ? m_pluginHost->catalog().find(id) : nullptr;
        if (!entry || !entry->usable() || !entry->trusted() || !m_pluginHost->catalog().enabled(id))
            return showDesktopError(tr("插件未启用，请检查插件设置。"));
        auto& catalog=m_pluginHost->catalog();
        if (id==u"linuxshun.archive" && command==u"find" && paths.size()==1 && integration::archiveFile(path)) {
            const auto keyword=catalog.keywordsOf(id,command).value(0);
            if (keyword.isEmpty()) return showDesktopError(tr("请先在插件设置中为压缩包搜索指定关键词。"));
            m_launcher->setScope(Launcher::All);
            showLauncher(keyword+u' ', {}, false, nullptr, nullptr, false, {}, true);
            m_launcher->setFolderFilter(path);
            return;
        }
        QList<bool> folders;
        for (const auto& name:paths) folders.append(QFileInfo(name).isDir());
        if (!plugin::Catalog::hasFileCommand(catalog.fileCommands(paths,folders),id,command))
            return showDesktopError(tr("插件不支持当前选择，请检查文件类型、数量和插件设置。"));
        if (id==u"linuxshun.localsend" && command==u"send") return lanSend({},paths,false);
        m_launcher->runPluginCommand(id,command,u"files"_s,{},paths);
    } else if (verb==u"show-preview") {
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
    } else if (verb==u"open-file") {
        shell::open(path,false,[](bool ok){if (!ok) showDesktopError(tr("请检查文件权限和默认应用。"));});
    } else if (verb==u"search-in") {
        m_launcher->setScope(Launcher::Files);
        showSearchPanel();
        m_launcher->setFolderFilter(path);
    } else if (verb==u"pin" || verb==u"hang" || verb==u"read-text") {
        const auto action=verb==u"read-text"?u"ocr"_s:verb;
        const auto dispatch=[this,action,paths] {
            int slot=0;
            for (const auto& image:paths) pictureAction(action,0,image,false,slot++);
        };
        if (!m_pluginHost || !screenshotPluginOn()) return showDesktopError(tr("请先在设置里启用截图插件。"));
        const auto ready=[this] {
            return m_pluginHost->state(u"linuxshun.capture"_s).status==plugin::Host::State::Status::Running;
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
