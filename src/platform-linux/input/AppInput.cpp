// 主程序这一端：接上插件入口、通知和授权管理页。
#include "InputBroker.h"
#include "PluginInput.h"

#include "App.h"
#include "Desktop.h"
#include "Diagnostics.h"
#include "Secrets.h"
#include "Settings.h"
#include "SettingsEditor.h"

#include <QQuickWindow>

using namespace Qt::StringLiterals;
namespace ws {
void App::attachInput(std::vector<plugin::Host::AppTool>& tools)
{
    auto& broker = input::broker(Settings::dataDir());
    input::PluginInput::Environment environment;
    environment.confirmed = [this](const QString& id) {
        const auto* config = m_settings.plugin(id);
        return config ? config->confirmed : QStringList();
    };
    environment.settings = [this](const QString& id) { return m_pluginHost->pluginSettings(id); };
    environment.setSwitches = [this](const QString& id, bool on) {
        const auto* installed = m_pluginHost->catalog().find(id);
        if (!installed || !installed->manifest) return;
        auto& config = m_settings.pluginConfig(id);
        for (const auto& key : {u"keyboard"_s, u"pointer"_s})
            plugin::secrets::store(id, *installed->manifest, key, on ? u"true"_s : u"false"_s, config.settings);
        if (!m_settings.saveChecked()) qWarning("Cannot save input permission");
        m_pluginHost->setPluginSettings(id, plugin::secrets::settingsOf(id, *installed->manifest, config.settings));
        if (m_settingsEditor) m_settingsEditor->setSettings(m_settings);
    };
    environment.language = [this] { return m_language; };
    environment.file = Settings::dataDir() + u"/input.ini"_s;
    auto* plugins = new input::PluginInput(*m_pluginHost, broker, std::move(environment), this);
    tools.push_back(plugins->tool());
    connect(&broker, &input::InputBroker::lost, this, [this](const QString& reason) {
        diagnostics::record(u"input-broker"_s, {{u"state"_s, u"lost"_s}});
        if (m_messages)
            m_messages->showNotification(tr("模拟键鼠已停用"), reason + u'\n' + tr("点这里重新授权"),
                [] { input::broker().connectInput(); });
    });
    connect(&broker, &input::InputBroker::showRequested, this, [this] {
        showSettings([](QQuickWindow* window) {
            QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, u"health"_s), Q_ARG(QVariant, 1));
        });
    });
    // 等界面和通知就绪再静默恢复。
    QTimer::singleShot(0, &broker, [] { input::broker().restore(); });
}
}
