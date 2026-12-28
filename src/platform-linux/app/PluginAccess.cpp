#include "PluginSettings.h"
#include "../access/Registry.h"
#include <algorithm>
#include "../sandbox/Access.h"
#include "../sandbox/Backends.h"
#include "../sandbox/Packages.h"
#include "Host.h"
#include "Install.h"
#include "Settings.h"
#include "SettingsEditor.h"
#include <QDir>
#include <QFileInfo>

using namespace Qt::StringLiterals;
namespace ws {
namespace sandbox = plugin::sandbox;

// 第三方插件的权限说明。每一行写的都是沙箱实际做到的。
QVariantList PluginSettings::isolatedRows(const plugin::Manifest& m) const
{
    using P = plugin::Permission;
    QVariantList rows;
    // 沙箱本身的几行。
    const auto row = [&](const char* name, const QString& text, bool enforced, const QString& note = {}) {
        rows.push_back(QVariantMap {{u"name"_s, QString::fromLatin1(name)}, {u"text"_s, text}, {u"enforced"_s, enforced}, {u"note"_s, note},
            {u"tag"_s, tr("不限制")}}); // 没打勾时显示
    };
    // 请求的接口：说法取自登记表，这里只写沙箱实际怎么限制。
    const auto asked = [&](P permission, bool enforced, const QString& note = {}) {
        auto one = access::row(permission, enforced, note);
        one.insert(u"tag"_s, tr("不限制"));
        rows.push_back(one);
    };
    const auto& p = m.permissions;
    const auto* entry = m_host ? m_host->catalog().find(m.id) : nullptr;
    if (!m.runtime) {
        row("", tr("不运行自己的程序，只按清单打开网址、文件夹或搜索。"), true);
        for (const access::Access& one : access::table())
            if (p.has(one.permission)) asked(one.permission, true, one.permission == P::Processes ? tr("清单里写明的程序会在沙箱外启动") : QString());
        return rows;
    }
    const bool here = entry && entry->source == plugin::Entry::Source::User;
    const auto traces = here ? sandbox::windowsTraces(entry->dir) : QStringList();
    const bool managed = sandbox::managed();
    row("", tr("在沙箱里运行：看不到你的主目录、其他程序和桌面会话，只能写自己的数据文件夹。下面没列出的都不允许。")
            + (managed ? tr("内存上限 %1 MB。").arg(m.runtime->memoryMB) : QString()), true,
        traces.isEmpty() ? QString() : tr("代码里用到沙箱里没有的接口 %1，部分或全部功能可能用不了").arg(traces.join(u"、"_s)));
    if (!managed) row("", tr("没有可用的 systemd 用户管理器：内存超过 %1 MB 时只能靠定时检查发现，CPU 占用没有限制。").arg(m.runtime->memoryMB), false);
    if (here) {
        const auto wanted = m.runtime->program == plugin::Program::Python ? sandbox::packages::wanted(entry->dir, nullptr) : std::nullopt;
        if (wanted && !wanted->isEmpty())
            row("", tr("从 pypi.org 下载 Python 包：%1").arg(wanted->join(u"、"_s)), true, tr("只装进它自己的文件夹，安装时也在沙箱里"));
    }
    if (p.has(P::Network)) asked(P::Network, false, tr("也能访问本机和局域网里的服务、收发 UDP，看到这台电脑的网卡和地址。看不到其他程序的网络连接"));
    if (p.has(P::NetworkListen)) {
        const auto ports = sandbox::portsOf(p);
        const bool strict = !ports.anyTcp && !ports.udp && !p.has(P::Network);
        QString note = strict ? tr("不能主动向外连接。声明以外的端口只能由系统随机分配")
            : ports.anyTcp ? tr("没有写明端口，能用任何端口，也能用 UDP 向外发送") : tr("声明以外的 TCP 端口只能由系统随机分配。UDP 端口不受限制，也能向外发送");
        if (!p.listens.isEmpty()) note = tr("在局域网上开端口，让别的设备连进来：%1").arg(p.listens.join(u"、"_s)) + u"。"_s + note;
        asked(P::NetworkListen, strict, note);
    }
    if (p.has(P::FilesRead) || p.has(P::FilesWrite)) {
        const auto granted = sandbox::accessFor(m, m_editor ? plainSettings(m.id) : QJsonObject(), m_dataRoot);
        QStringList open;
        for (const auto& grant : granted.grants) open.append(grant.write ? tr("%1（可读写）").arg(grant.path) : tr("%1（只读）").arg(grant.path));
        for (const auto& [path, why] : granted.refused) open.append(tr("%1 没有开放：%2").arg(path, why));
        const auto note = open.isEmpty() ? tr("在插件卡片上选文件夹后，只开放选中的位置") : open.join(u"；"_s);
        asked(p.has(P::FilesWrite) ? P::FilesWrite : P::FilesRead, true, note);
    }
    for (const access::Access& one : access::table()) {
        const P what = one.permission;
        if (!p.has(what) || what == P::Network || what == P::NetworkListen || what == P::FilesRead || what == P::FilesWrite) continue;
        const QString note = what == P::Ui ? tr("窗口由 LinuxShun 代为绘制。插件自己画的窗口显示不出来，也看不到其他窗口")
            : what == P::ClipboardRead ? tr("只能向 LinuxShun 要剪贴板历史，不能自己监听")
            : what == P::ClipboardWrite ? tr("由 LinuxShun 代写")
            : what == P::Processes ? tr("它的子进程也在沙箱里。还可以让 LinuxShun 打开系统里安装的程序")
            : what == P::Notifications ? tr("经 Win顺 弹出，每 2 秒最多一条")
            : what == P::SystemSettings ? tr("沙箱里没有系统设置接口，这项用不了") : QString();
        asked(what, true, note);
    }
    return rows;
}

// 官方插件不在沙箱里运行：只有经 LinuxShun 代办的接口拦得住，其余如实写“仅声明”。
QVariantList PluginSettings::trustedRows(const plugin::Manifest& m) const
{
    using P = plugin::Permission;
    QVariantList rows {QVariantMap {{u"name"_s, QString()}, {u"enforced"_s, true}, {u"note"_s, QString()},
        {u"text"_s, m.runtime ? tr("以当前用户身份运行，不提升权限。") : tr("不运行自己的程序，只按清单打开网址、文件夹或搜索。")}}};
    const auto& p = m.permissions;
    for (const access::Access& one : access::table()) {
        if (!p.has(one.permission)) continue;
        const QString note = one.permission == P::FilesRead && !p.readPaths.isEmpty() ? tr("读这些文件：%1").arg(p.readPaths.join(u"、"_s))
            : one.permission == P::NetworkListen && !p.listens.isEmpty() ? tr("在局域网上开端口，让别的设备连进来：%1").arg(p.listens.join(u"、"_s))
            : QString();
        rows.push_back(access::row(one.permission, one.hosted, note));
    }
    return rows;
}

void PluginSettings::dangerousFirst(QVariantList& rows)
{
    // 沙箱说明那几行没有级别，留在最前。
    const auto rank = [](const QVariant& value) {
        const QString level = value.toMap().value(u"level"_s).toString();
        return level.isEmpty() ? 0 : level == u"dangerous" ? 1 : level == u"sensitive" ? 2 : 3;
    };
    std::stable_sort(rows.begin(), rows.end(), [&](const QVariant& a, const QVariant& b) { return rank(a) < rank(b); });
}

// 用户设过的值，不含清单的默认值。
QJsonObject PluginSettings::plainSettings(const QString& id) const
{
    QJsonObject values;
    if (const auto* config = m_editor->m_settings.plugin(id))
        for (const auto& [key, value] : config->settings) values.insert(key, value);
    return values;
}

bool PluginSettings::packagesMissing(const plugin::Entry& entry) const
{
    return entry.source == plugin::Entry::Source::User && sandbox::packages::missing(m_dataRoot, entry);
}

void PluginSettings::askToEnable(const plugin::Entry& entry)
{
    const auto* config = m_editor->m_settings.plugin(entry.id);
    const auto confirmed = config ? config->confirmed : QStringList();
    emit confirmationNeeded({{u"id"_s, entry.id}, {u"name"_s, entry.manifest->name.pick(m_locale)}, {u"version"_s, entry.manifest->version},
        {u"author"_s, entry.manifest->author}, {u"homepage"_s, entry.manifest->homepage}, {u"source"_s, tr("你的插件文件夹")},
        {u"permissions"_s, permissionRows(entry.id)}, {u"more"_s, false}, {u"unofficial"_s, !entry.trusted()},
        {u"newNames"_s, plugin::install::unconfirmed(*entry.manifest, confirmed)}, {u"folders"_s, folderChoices(*entry.manifest)}});
}

QString PluginSettings::folderTitle(const QString& key)
{
    const auto first = key.section(u'/', 0, 0);
    const auto rest = key.mid(first.size());
    const auto name = first == u"documents" ? tr("文档") : first == u"downloads" ? tr("下载") : first == u"desktop" ? tr("桌面")
        : first == u"pictures" ? tr("图片") : first == u"music" ? tr("音乐") : tr("视频");
    return u"“"_s + name + rest + u"”"_s;
}

QVariantList PluginSettings::folderChoices(const plugin::Manifest& m, const QStringList& newNames) const
{
    QVariantList rows;
    for (const auto& folder : sandbox::namedFolders(m)) {
        const bool isNew = newNames.contains(sandbox::kFolderName + folder.key);
        if (!isNew && !QFileInfo::exists(folder.path)) continue;
        const auto problem = sandbox::grantProblem(folder.path, QFileInfo(m_dataRoot).absolutePath());
        rows.push_back(QVariantMap {{u"key"_s, folder.key}, {u"title"_s, folderTitle(folder.key)}, {u"path"_s, folder.path}, {u"problem"_s, problem},
            {u"chosen"_s, problem.isEmpty() && sandbox::folderAllowed(m_dataRoot, m.id, folder.key)},
            {u"isNew"_s, isNew}});
    }
    return rows;
}

void PluginSettings::chooseFolders(const QString& id, const QStringList& keys)
{
    const auto* entry = m_host ? m_host->catalog().find(id) : nullptr;
    const bool pending = m_pendingInstall && m_pendingInstall->manifest && m_pendingInstall->manifest->id == id;
    if (!pending && (!entry || !entry->manifest)) return;
    for (const auto& folder : sandbox::namedFolders(pending ? *m_pendingInstall->manifest : *entry->manifest))
        sandbox::allowFolder(m_dataRoot, id, folder.key, keys.contains(folder.key));
}

void PluginSettings::shareNamed(const QString& id, const QString& key, bool on)
{
    const auto* entry = m_host->catalog().find(id);
    if (!entry || !entry->manifest || std::ranges::none_of(sandbox::namedFolders(*entry->manifest), [&](const auto& f) { return f.key == key; })) return;
    sandbox::allowFolder(m_dataRoot, id, key, on);
    if (m_host->state(id).pid) m_host->reload(id); // 挂载在启动时定下
    rebuild();
}

// 缺 Python 包时先装，装好再回来打开开关。
bool PluginSettings::installPackages(const plugin::Entry& entry)
{
    if (!packagesMissing(entry)) return false;
    const auto id = entry.id;
    if (m_packagesFor.contains(id)) return true;
    const auto name = entry.manifest->name.pick(m_locale);
    QString error;
    const auto wanted = sandbox::packages::wanted(entry.dir, &error);
    if (!wanted) {
        setMessage(tr("%1 没有启用：%2").arg(name, error));
        return true;
    }
    m_packagesFor.insert(id);
    setMessage(tr("正在为 %1 安装 Python 包…").arg(name));
    sandbox::packages::install(m_dataRoot, id, entry.dir, *wanted, this, [this, id, name](const QString& why) {
        m_packagesFor.remove(id);
        if (!why.isEmpty()) return setMessage(tr("%1 没有启用：%2").arg(name, why));
        setMessage(tr("%1 需要的 Python 包已装好").arg(name));
        confirmEnable(id);
    });
    return true;
}

// 在界面上选的文件夹和文件才会开放给插件。
void PluginSettings::rememberAccess(const plugin::Manifest& m, const QString& key, const QString& value)
{
    if (plugin::officialPluginId(m.id)) return;
    const auto setting = std::ranges::find(m.settings, key, &plugin::Setting::key);
    if (setting == m.settings.end() || (setting->type != u"folder" && setting->type != u"file")) return;
    sandbox::rememberChoice(m_dataRoot, m.id, key, value);
    if (value.isEmpty()) return;
    const auto access = sandbox::accessFor(m, {{key, value}}, m_dataRoot);
    if (!access.refused.isEmpty()) setMessage(tr("%1 没有开放给插件：%2").arg(access.refused.first().first, access.refused.first().second));
}

QVariantMap PluginSettings::folderRow(const plugin::Manifest& m) const
{
    if (!sandbox::needsExtraFolder(m)) return {};
    return {{u"key"_s, sandbox::kExtraFolder.toString()}, {u"type"_s, u"folder"_s}, {u"title"_s, tr("允许它访问的文件夹")},
        {u"hint"_s, tr("沙箱默认挡住所有个人文件，只开放这里选的文件夹")}, {u"disabled"_s, false}, {u"value"_s, sandbox::extraFolder(m_dataRoot, m.id)}};
}

void PluginSettings::shareFolder(const plugin::Manifest& m, const QString& folder)
{
    if (!sandbox::needsExtraFolder(m) || folder == sandbox::extraFolder(m_dataRoot, m.id)) return;
    const auto why = folder.isEmpty() ? QString() : sandbox::grantProblem(folder, QFileInfo(m_dataRoot).absolutePath());
    if (!why.isEmpty()) return setMessage(tr("%1 没有开放给插件：%2").arg(folder, why));
    sandbox::rememberChoice(m_dataRoot, m.id, sandbox::kExtraFolder.toString(), folder);
    const auto id = m.id;
    if (m_host->state(id).pid) m_host->reload(id); // 挂载在启动时定下
    rebuild();
}

void PluginSettings::forgetIsolation(const QString& id)
{
    sandbox::packages::remove(m_dataRoot, id);
    sandbox::forgetChoices(m_dataRoot, id);
}
}
