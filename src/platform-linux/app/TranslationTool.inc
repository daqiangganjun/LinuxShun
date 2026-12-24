    tools.push_back({u"translate_text"_s, plugin::Permission::Ui,
        [this](const QString& owner, const QString&, const QJsonObject& args, std::function<void(mcp::ToolResult)> done) {
            if (owner != kScreenshotPlugin && owner != u"winshun.gestures") return done(toolError(u"Invalid translation client"_s));
            auto& jobs = m_desktop->translations;
            if (args.contains(u"cancel"_s)) {
                auto job = jobs.value(owner + u'/' + args.value(u"cancel"_s).toString());
                if (job) job->store(true);
                return done({{{u"cancelled"_s, bool(job)}}});
            }
            if (args.value(u"setup"_s).toBool()) {
                showDesktopError(tr("翻译插件暂未启用。截图和手势沿用 WinShun.ini 中的翻译服务设置。"));
                return done({{{u"state"_s, u"service"_s}}});
            }
            const auto requestId = args.value(u"requestId"_s).toString(QUuid::createUuid().toString());
            const auto id = owner + u'/' + requestId;
            const auto text = args.value(u"text"_s).toString().trimmed();
            if (requestId.isEmpty() || requestId.size()>128 || jobs.contains(id) || jobs.size()>=16 || text.isEmpty() || text.size()>4000)
                return done(toolError(u"Invalid or busy translation request"_s));
            const auto cancel = std::make_shared<std::atomic<bool>>(false);
            jobs.insert(id, cancel);
            capture::dispatch(this, [ini=Settings::filePath(), text, cancel] {
                return captureplugin::translateWords(ini, text, cancel);
            }, [this, id, cancel, done](const QJsonObject& answer) {
                if (m_desktop->translations.value(id) == cancel) m_desktop->translations.remove(id);
                if (cancel->load()) return done(toolError(u"Translation cancelled"_s));
                done(answer.isEmpty() ? toolError(u"Translation failed"_s) : mcp::ToolResult{answer});
            });
        }});
