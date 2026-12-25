#include "Backends.h"
#include "Access.h"
#include "Programs.h"
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>

using namespace Qt::StringLiterals;
namespace ws::plugin::sandbox {
namespace {
bool windowsFile(QStringView file)
{
    static constexpr QStringView kEndings[] {u".exe", u".com", u".bat", u".cmd", u".ps1", u".msi", u".dll", u".scr"};
    return file.isEmpty() || std::ranges::any_of(kEndings, [&](QStringView end) { return file.endsWith(end, Qt::CaseInsensitive); });
}

// 解释器不在 /usr 时（nvm、uv 等），只把它自己的安装目录放进沙箱。
bool exposeInterpreter(const QString& program, Policy& policy, QString* error)
{
    const auto real = QFileInfo(program).canonicalFilePath();
    if (real.startsWith(u"/usr/"_s)) return true;
    const auto folder = QFileInfo(real).dir();
    const auto root = QDir::cleanPath(folder.path() + u"/.."_s);
    const auto home = QFileInfo(QDir::homePath()).canonicalFilePath();
    const bool wide = root == u"/" || root == home || home.startsWith(root + u'/') || root.count(u'/') < 2;
    if (real.isEmpty() || folder.dirName() != u"bin" || wide) {
        *error = u"%1 的安装目录太宽，不能放进沙箱。请改用系统软件包里的版本"_s.arg(program);
        return false;
    }
    policy.runtimeDirs.append(root);
    return true;
}

bool fromPrograms(const Runtime& runtime, const QString& dir, Command& command, QString* error)
{
    const auto launch = programs::launchFor(runtime, dir, error);
    if (!launch) return false;
    command.program = launch->exe;
    command.args = launch->args;
    command.cwd = launch->cwd;
    command.env = launch->env;
    return true;
}

bool runPython(const Runtime& runtime, const QString& dir, Policy& policy, Command& command, QString* error)
{
    if (!fromPrograms(runtime, dir, command, error) || !exposeInterpreter(command.program, policy, error)) return false;
    command.env.append({u"PYTHONNOUSERSITE"_s, u"1"_s});
    if (!policy.packagesDir.isEmpty()) command.program = policy.packagesDir + u"/bin/python"_s;
    return true;
}

bool runNode(const Runtime& runtime, const QString& dir, Policy& policy, Command& command, QString* error)
{
    if (!fromPrograms(runtime, dir, command, error) || !exposeInterpreter(command.program, policy, error)) return false;
    command.program = QFileInfo(command.program).canonicalFilePath();
    command.args.prepend(u"--max-old-space-size=%1"_s.arg(std::max(32, policy.memoryMB * 3 / 4)));
    return true;
}

bool runNative(const Runtime& runtime, const QString& dir, Policy&, Command& command, QString* error)
{
    if (!fromPrograms(runtime, dir, command, error)) return false;
    QFile file(command.program);
    const auto root = QFileInfo(dir).canonicalFilePath();
    if (!QFileInfo(command.program).canonicalFilePath().startsWith(root + u'/') || !file.open(QIODevice::ReadOnly) || file.read(4) != "\x7f""ELF") {
        *error = u"%1 不是 Linux 程序"_s.arg(runtime.programPath);
        return false;
    }
    if (!(file.permissions() & QFile::ExeOwner)) file.setPermissions(file.permissions() | QFile::ExeOwner); // 压缩包不带执行位
    return true;
}

constexpr Backend kBackends[] {
    {"python", [](Program p, QStringView) { return p == Program::Python; }, Support::Try, runPython},
    {"node", [](Program p, QStringView) { return p == Program::Node; }, Support::Try, runNode},
    {"native", [](Program p, QStringView file) { return p == Program::Exe && !windowsFile(file); }, Support::Try, runNative},
};
}

const Backend* backendFor(Program program, QStringView file)
{
    const auto found = std::ranges::find_if(kBackends, [&](const Backend& b) { return b.handles(program, file); });
    return found == std::end(kBackends) ? nullptr : found;
}

Support supportOf(const std::optional<Program>& program, QStringView file)
{
    if (!program) return Support::Declarative;
    const auto* backend = backendFor(*program, file);
    return backend ? backend->support : Support::Unsupported;
}

QString refusal(const Manifest& manifest)
{
    if (officialPluginId(manifest.id)) return u"官方插件随 LinuxShun 安装包提供，不能用下载的包替换"_s;
    if (manifest.runtime && supportOf(manifest.runtime->program, manifest.runtime->programPath) == Support::Unsupported)
        return u"这是 Windows 程序，Linux 版暂不支持"_s;
    // 卡片上开放文件夹的开关用这些键名。插件占用了，就能给它配上别的标题骗用户打开。
    for (const Setting& setting : manifest.settings)
        if (setting.key == kExtraFolder || setting.key.startsWith(kFolderName)) return u"清单里的设置项用了保留的名字 %1"_s.arg(setting.key);
    return {};
}

QStringList windowsTraces(const QString& dir)
{
    static QHash<QString, std::pair<QDateTime, QStringList>> known;
    const auto stamp = QFileInfo(dir + u"/plugin.json"_s).lastModified();
    if (const auto found = known.constFind(dir); found != known.cend() && found->first == stamp) return found->second;
    static const QRegularExpression marks(
        u"^\\s*(?:import|from)\\s+(winreg|winsound|msvcrt|win32\\w*|pythoncom|pywintypes|comtypes|tkinter)\\b|\\b(ctypes\\.(?:windll|WinDLL|oledll|OleDLL))\\b"_s,
        QRegularExpression::MultilineOption);
    QStringList traces;
    QDirIterator files(dir, {u"*.py"_s}, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    qint64 budget = 4 << 20;
    while (files.hasNext() && budget > 0) {
        QFile file(files.next());
        const auto name = QFileInfo(file).fileName();
        if (name == u"winshun.py" || name.startsWith(u"test") || file.fileName().contains(u"/tests/"_s) || !file.open(QIODevice::ReadOnly)) continue;
        const auto text = QString::fromUtf8(file.read(budget));
        budget -= file.size();
        for (const auto& hit : marks.globalMatch(text)) {
            const auto mark = hit.captured(1) + hit.captured(2);
            if (!traces.contains(mark)) traces.append(mark);
        }
    }
    traces.sort();
    known.insert(dir, {stamp, traces});
    return traces;
}

QString explain(const QStringList& stderrTail, bool* final)
{
    static const QRegularExpression module(u"No module named '([\\w.]+)'"_s);
    static const QRegularExpression native(
        u"(?:module 'ctypes' has no attribute|cannot import name) '(windll|WinDLL|oledll|OleDLL|WINFUNCTYPE|WinError|GetLastError|get_last_error|FormatError)'"_s);
    static const QRegularExpression windowsOnly(
        u"^(?:_?winreg|winsound|msvcrt|_winapi|win32\\w*|pythoncom|pywintypes|pythonwin|comtypes|wmi|winrt|winsdk|pycaw|uiautomation|pywinauto|dxcam)(?:\\.|$)"_s);
    if (final) *final = false;
    const auto surely = [&](const QString& why) {
        if (final) *final = true;
        return why;
    };
    for (auto line = stderrTail.crbegin(); line != stderrTail.crend(); ++line) {
        if (line->startsWith(u"bwrap: "))
            return surely(u"沙箱建立失败：%1。请检查系统是否允许普通用户建立命名空间"_s.arg(line->mid(7).left(200)));
        if (line->startsWith(u"Failed to start transient scope unit") || line->startsWith(u"Failed to connect to user scope bus"))
            return u"资源限制建立失败，请检查 systemd 用户服务：%1"_s.arg(line->left(200));
        if (const auto m = native.match(*line); m.hasMatch())
            return surely(u"这个插件调用 Windows 专用接口 ctypes.%1，不能在 Linux 上运行"_s.arg(m.captured(1)));
        if (const auto m = module.match(*line); m.hasMatch()) {
            const auto name = m.captured(1);
            if (windowsOnly.match(name).hasMatch()) return surely(u"这个插件用到 Windows 专用模块 %1，不能在 Linux 上运行"_s.arg(name));
            if (name == u"tkinter" || name == u"_tkinter")
                return surely(u"这个插件的窗口用 tkinter 绘制，需要 X11。沙箱不开放 X11，不能运行"_s);
            return surely(u"缺少 Python 包 %1，插件没有在 requirements.txt 里写明，请向作者反馈"_s.arg(name));
        }
    }
    return {};
}
}
