#include "Host.h"
#include "Install.h"
#include "McpClients.h"
#include "Updates.h"
#include "platform/Power.h"
#include "platform/Shell.h"
#include "platform/ContentOpen.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QCoreApplication>
#include <QSemaphore>
#include <QThread>
#include <QThreadPool>

using namespace Qt::StringLiterals;
using namespace ws;
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    plugin::Manifest manifest;
    manifest.permissions.flags = unsigned(plugin::Permission::Network);
    const auto approved = manifest.permissions.names();
    if (!plugin::install::unconfirmed(manifest, approved).isEmpty())
        return 1;
    manifest.permissions.flags |= unsigned(plugin::Permission::ClipboardRead);
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto more = plugin::install::unconfirmed(manifest, approved);
        if (more != QStringList{u"clipboard:read"_s} || plugin::updates::permissionsToAllow(manifest, true, approved) != more)
            return 2;
    }
    manifest.permissions.flags = 0x80000000u;
    if (plugin::install::unconfirmed(manifest, approved).isEmpty())
        return 3;
    QTemporaryDir dir(QDir(QCoreApplication::applicationDirPath()).filePath(u"permissions-XXXXXX"_s));
    if (!dir.isValid()) return 8;
    dir.setAutoRemove(false);
    const QString id = u"test.consent"_s;
    if (!QDir(dir.path()).mkdir(id)) return 9;
    plugin::Catalog catalog(dir.path(), {});
    const auto publish = [&](QByteArray permissions) {
        QFile file(dir.filePath(id + u"/plugin.json"_s));
        const QByteArray json = R"({"manifest":1,"id":"test.consent","version":"1.0.0","name":"Demo","commands":[{"id":"c","keyword":"ask","run":{"folder":"C:\\"}}],"permissions":)"
            + permissions + "}";
        if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size()) return false;
        file.close();
        catalog.scan();
        return catalog.find(id) && catalog.find(id)->usable();
    };
    if (!publish(R"(["network"])")) return 10;
    catalog.setEnabled(id, true);
    catalog.setConfirmed({{id, approved}});
    if (!catalog.enabled(id) || !publish(R"(["network","clipboard:read"])") || catalog.enabled(id)) return 11;
    // 用户拒绝后再次应用原授权，不能自动扩大授权集。
    catalog.setConfirmed({{id, approved}});
    if (catalog.enabled(id) || catalog.awaitingConsent(id) != QStringList{u"clipboard:read"_s}) return 12;
    plugin::Host host({});
    int failed = 0;
    for (int i = 0; i < 2; ++i) {
        if (host.request({}, {}, {}, [&](bool ok, auto) { if (!ok) ++failed; })
            || host.requestSettings({}, [&](bool ok, auto why) { if (!ok && !why.isEmpty()) ++failed; }))
            return 4;
        auto done = [&](mcpclients::Result r) { if (!r.ok && !r.message.isEmpty() && QThread::isMainThread()) ++failed; };
        mcpclients::connect(u"cursor"_s, &app, done);
        mcpclients::installSkill({}, &app, done);
        { QObject shortLived; mcpclients::connect(u"claude-code"_s, &shortLived, done); }
        mcpclients::connect(u"claude-code"_s, &app, done);
        app.processEvents();
        if (failed != 5 * (i + 1))
            return 5;
    }
    if (host.state({}).status != plugin::Host::State::Status::Unusable)
        return 6;
    QSemaphore calls;
    auto worker = [&](bool ok) { calls.release(!ok && !QThread::isMainThread() ? 1 : 100); };
    shell::rename({}, {}, nullptr, worker);
    shell::recycle({}, nullptr, worker);
    shell::open({}, false, worker);
    shell::openWith({}, {}, worker);
    shell::openTerminalIn({}, {}, {}, worker);
    shell::openTerminalProgram({}, {}, {}, worker);
    shell::run({}, worker);
    shell::runLine({}, false, worker);
    shell::runCustom({}, {}, {}, worker);
    shell::launchApp({}, false, worker);
    shell::emptyRecycleBin([&](const QString& why) { worker(why.isEmpty()); });
    contentopen::open({}, 0, worker);
    power::execute(power::Action::Lock, [&](const QString& why) {
        if (!why.isEmpty() && QThread::isMainThread()) ++failed;
    });
    QThreadPool::globalInstance()->waitForDone();
    if (failed != 11 || calls.available() != 12)
        return 7;
    qInfo("Permission gate, rejected requests, context lifetime and worker callbacks passed");
}
