#include "Packages.h"
#include "Programs.h"
#include "Sandbox.h"
#include "platform/Http.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QThreadPool>
#include <QTimer>

using namespace Qt::StringLiterals;
namespace ws::plugin::sandbox::packages {
namespace {
// 系统没有 pip 时用它引导，只在沙箱里运行。
constexpr auto kPipAddress = u"https://files.pythonhosted.org/packages/81/58/267b69da183283de67d6f1567dca30b7725f556a5a96451a096e426097e4/pip-26.3.1-py3-none-any.whl";
constexpr auto kPipDigest = "5a08f47025d7d2502ca1434017098ba9ad26ab253cbfde8065aa4accc0d22afb";
constexpr qint64 kPipBytes = 1951159;
constexpr int kInstallMs = 5 * 60 * 1000;

// 以点开头，和任何插件标识都不会重名。
QString folder(const QString& dataRoot, const QString& id) { return dataRoot + u"/.packages/"_s + id; }

void clear(const QString& path)
{
    const QFileInfo info(path);
    if (info.isSymLink()) QFile::remove(path);
    else if (info.isDir()) QDir(path).removeRecursively();
}

bool store(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes) == bytes.size();
}

QString interpreter() { return QFileInfo(programs::find(Program::Python)).canonicalFilePath(); }
QByteArray stamp(const QStringList& wanted) { return (QStringList {interpreter()} + wanted).join(u'\n').toUtf8(); }
}

std::optional<QStringList> wanted(const QString& pluginDir, QString* error)
{
    QFile file(pluginDir + u"/requirements.txt"_s);
    if (!file.exists()) return QStringList();
    const auto fail = [&](const QString& why) {
        if (error) *error = why;
        return std::nullopt;
    };
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024) return fail(u"requirements.txt 读不了或太大"_s);
    static const QRegularExpression form(
        u"^[A-Za-z0-9](?:[A-Za-z0-9._-]*[A-Za-z0-9])?(?:\\[[A-Za-z0-9._, -]+\\])?\\s*(?:(?:===|==|~=|!=|<=|>=|<|>)\\s*[A-Za-z0-9.*+!_-]+\\s*(?:,\\s*(?:===|==|~=|!=|<=|>=|<|>)\\s*[A-Za-z0-9.*+!_-]+\\s*)*)?(?:;[^#@\\\\]*)?$"_s);
    QStringList lines;
    for (const QString& raw : QString::fromUtf8(file.readAll()).split(u'\n')) {
        const auto line = raw.section(u" #"_s, 0, 0).trimmed();
        if (line.isEmpty() || line.startsWith(u'#')) continue;
        if (!form.match(line).hasMatch() || lines.size() >= 100)
            return fail(u"requirements.txt 里有不支持的写法：%1"_s.arg(line.left(80)));
        lines.append(line);
    }
    return lines;
}

QString environment(const QString& dataRoot, const QString& id) { return folder(dataRoot, id) + u"/venv"_s; }

bool ready(const QString& dataRoot, const QString& id, const QStringList& wanted)
{
    QFile mark(folder(dataRoot, id) + u"/installed"_s);
    return mark.open(QIODevice::ReadOnly) && mark.readAll() == stamp(wanted);
}

bool missing(const QString& dataRoot, const Entry& entry)
{
    if (!entry.manifest || !entry.manifest->runtime || entry.manifest->runtime->program != Program::Python) return false;
    const auto lines = wanted(entry.dir, nullptr);
    return !lines || (!lines->isEmpty() && !ready(dataRoot, entry.id, *lines));
}

void remove(const QString& dataRoot, const QString& id)
{
    if (!dataRoot.isEmpty() && validPluginId(id)) clear(folder(dataRoot, id));
}

void install(const QString& dataRoot, const QString& id, const QString& pluginDir, const QStringList& wanted,
    QObject* context, std::function<void(const QString&)> done)
{
    const auto root = folder(dataRoot, id);
    const auto work = root + u"/work"_s;
    const auto wheel = dataRoot + u"/.packages/pip.whl"_s;
    const auto python = interpreter();
    clear(root);
    if (python.isEmpty()) return done(u"需要 Python 3"_s);
    if (!validPluginId(id) || !QDir().mkpath(work) || !QDir().mkpath(environment(dataRoot, id))
        || !store(work + u"/requirements.txt"_s, wanted.join(u'\n').toUtf8() + '\n'))
        return done(u"建不了虚拟环境的文件夹 %1"_s.arg(root));
    QPointer guard(context);
    const auto run = [=] {
        Policy policy;
        policy.id = id;
        policy.pluginDir = pluginDir;
        policy.dataDir = work;
        policy.packagesDir = environment(dataRoot, id);
        policy.packagesWritable = true;
        policy.network = true;
        policy.memoryMB = 1024;
        policy.cpuPercent = 200;
        Command command {u"/bin/sh"_s, {u"-c"_s,
            u"set -e; \"$1\" -I -m venv --without-pip \"$2\"; "
            "exec \"$2/bin/python\" -I \"$3/pip.whl/pip\" --isolated install --no-input --disable-pip-version-check --no-cache-dir "
            "--no-warn-script-location --only-binary=:all: --index-url https://pypi.org/simple -r \"$3/requirements.txt\""_s,
            u"install"_s, python, policy.packagesDir, work}, work, {}};
        if (const auto proxy = http::proxyServer(); !proxy.isEmpty()) command.env.append({u"https_proxy"_s, u"http://"_s + proxy});
        if (!python.startsWith(u"/usr/"_s)) policy.runtimeDirs.append(QDir::cleanPath(QFileInfo(python).path() + u"/.."_s));
        QString error;
        std::shared_ptr<Cell> cell = Cell::make(policy, command, &error);
        if (!cell) return done(error);
        auto* process = new QProcess(context);
        process->setProcessChannelMode(QProcess::MergedChannels);
        process->setStandardInputFile(QProcess::nullDevice());
        cell->attach(*process);
        auto* limit = new QTimer(process);
        limit->setSingleShot(true);
        QObject::connect(limit, &QTimer::timeout, process, [process] { Cell::kill(*process); });
        const auto finish = [=](const QString& why) {
            process->deleteLater();
            clear(work);
            if (!why.isEmpty()) clear(root);
            done(why);
        };
        QObject::connect(process, &QProcess::errorOccurred, context, [=](QProcess::ProcessError what) {
            if (what == QProcess::FailedToStart) finish(u"安装程序启动不了"_s);
        });
        QObject::connect(process, &QProcess::finished, context, [=](int code, QProcess::ExitStatus status) {
            (void)cell; // 描述符保留到进程退出
            const auto lines = QString::fromUtf8(process->readAll().right(8192)).split(u'\n', Qt::SkipEmptyParts);
            if (code || status != QProcess::NormalExit) {
                qWarning().noquote() << "Plugin packages:" << id << "failed:" << lines.join(u" | "_s);
                const auto reason = std::find_if(lines.crbegin(), lines.crend(), [](const QString& l) { return l.startsWith(u"ERROR:"); });
                return finish(limit->isActive() ? u"Python 包没有装上：%1"_s.arg(reason == lines.crend() ? lines.value(lines.size() - 1) : reason->mid(6).trimmed())
                                                : u"安装 Python 包超时"_s);
            }
            finish(store(root + u"/installed"_s, stamp(wanted)) ? QString() : u"写不了 %1"_s.arg(root));
        });
        limit->start(kInstallMs);
        process->start();
    };
    const auto valid = [](const QByteArray& bytes) { return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() == kPipDigest; };
    const auto place = [=](const QByteArray& bytes) { return valid(bytes) && store(work + u"/pip.whl"_s, bytes); };
    if (QFile kept(wheel); kept.open(QIODevice::ReadOnly) && place(kept.readAll())) return run();
    QThreadPool::globalInstance()->start([=] {
        const auto got = http::get(QString(kPipAddress), {}, 30000, kPipBytes);
        QMetaObject::invokeMethod(qApp, [=, body = got.body] {
            if (!guard) return;
            if (!place(body)) {
                clear(root);
                return done(u"下载不了 pip（pypi.org），请检查网络或代理"_s);
            }
            store(wheel, body);
            run();
        }, Qt::QueuedConnection);
    });
}
}
