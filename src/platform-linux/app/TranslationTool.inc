    tools.push_back({u"translate_text"_s, plugin::Permission::Ui,
        [this](const QString& owner, const QString&, const QJsonObject& args, std::function<void(mcp::ToolResult)> done) {
            auto& active=m_desktop->translatorCalls;
            const auto prefix=owner+u'/';
            auto& jobs = m_desktop->translations;
            if (args.contains(u"cancel"_s)) {
                const auto id=prefix+args.value(u"cancel"_s).toString();
                if (auto cancel=active.take(id)) {cancel();return done({{{u"cancelled"_s,true}}});}
                auto job = jobs.value(id);
                if (job) job->store(true);
                return done({{{u"cancelled"_s, bool(job)}}});
            }
            if (args.value(u"setup"_s).toBool()) {
                if (m_pluginHost && !m_pluginHost->catalog().translators().empty()) {
                    showPluginSettings(m_pluginHost->catalog().translators().front().pluginId);
                    return done({});
                }
                showDesktopError(tr("翻译插件暂未启用。截图和手势沿用 linuxshun.ini 中的翻译服务设置。"));
                return done({{{u"state"_s, u"service"_s}}});
            }
            const auto id = prefix+args.value(u"requestId"_s).toString(QUuid::createUuid().toString());
            const auto text = args.value(u"text"_s).toString().trimmed();
            if (id.size()==prefix.size() || id.size()>128+prefix.size() || jobs.contains(id) || active.contains(id) || jobs.size()+active.size()>=16 || text.isEmpty() || text.size()>4000)
                return done(toolError(u"Invalid or busy translation request"_s));
            if (m_pluginHost && !m_pluginHost->catalog().translators().empty()) {
                auto call=std::make_shared<std::uint64_t>(0);
                auto settled=std::make_shared<bool>(false);
                active.insert(id,[host=QPointer(m_pluginHost.get()),call,settled,done] {
                    if (std::exchange(*settled,true)) return;
                    if (host && *call) host->cancelCommand(*call);
                    done(toolError(u"Translation cancelled"_s));
                });
                plugin::translateText(*m_pluginHost,text,[this,id,settled,done](const QJsonObject& answer){
                    if (std::exchange(*settled,true)) return;
                    m_desktop->translatorCalls.remove(id);
                    done({answer});
                },args.value(u"dictionary"_s).toBool(),call);
                return;
            }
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
