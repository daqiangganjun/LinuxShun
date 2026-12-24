#include "LocalPlatform.h"
#include "winshun.h"
#include <QTemporaryDir>
#include <QProcess>
#include <QScopeGuard>
#include <QLockFile>
#include <QRegularExpression>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <unistd.h>
#include <fstream>
#include <chrono>

using namespace Qt::StringLiterals;
namespace lm {
namespace {
constexpr auto release = "https://github.com/ggml-org/llama.cpp/releases/download/b12359/llama-b12359-bin-ubuntu-vulkan-x64.tar.gz";
constexpr auto digest = "19b60f00395a3f4954e46a5037695bc1d843404fc9d3124f82a612ecd8fbe9f0";
constexpr auto bytes=36153377;
struct Part { const char* name; const char* source; const char* sha; };
constexpr Part parts[] = {
#include "RuntimeFiles.inc"
};
bool privatePath(const QString& path,bool directory)
{
    QFileInfo f(path);
    return f.isAbsolute() && f.canonicalFilePath()==QDir::cleanPath(path) && f.ownerId()==geteuid() &&
        (directory ? f.isDir():f.isFile()) && !(f.permissions() & (QFile::WriteGroup|QFile::WriteOther));
}
bool verify(const QString& path,bool gpu)
{
    if (!privatePath(path,true)) return false;
    QStringList allowed;
    for (const auto& part:parts) {
        if (!gpu && !strcmp(part.name,"libggml-vulkan.so")) continue;
        const auto name=QString::fromLatin1(part.name);
        const auto file=QDir(path).filePath(name);
        if (!privatePath(file,false) || sha256Of(file.toStdString(),std::atomic_bool{})!=part.sha) return false;
        allowed.append(name);
    }
    for (const auto& entry:QDir(path).entryList(QDir::AllEntries|QDir::NoDotAndDotDot|QDir::System|QDir::Hidden))
        if (!allowed.contains(entry) && (gpu || entry!=u"gpu")) return false;
    return true;
}
}
std::filesystem::path runtime(const std::string& data,bool gpu)
{
    return std::filesystem::path(data)/"llama-b12359"/(gpu ? "gpu/llama-server":"llama-server");
}
bool installed(const std::string& data)
{
    auto dir=QString::fromStdString(runtime(data).parent_path().string());
    return access(runtime(data).c_str(),X_OK)==0 && access(runtime(data,true).c_str(),X_OK)==0
        && verify(dir,false) && verify(dir+u"/gpu"_s,true);
}

DownloadResult install(const std::string& data,const std::atomic_bool& cancel,const DownloadProgress& tell,bool zh)
{
    const QString root=QString::fromStdString(data);
    auto fail=[&]{return DownloadResult{false,cancel.load(),zh ? "无法安装本地运行库，请检查磁盘空间和权限后重试下载" :
        "Cannot install the runtime. Check storage and permissions and retry."};};
    if (root.isEmpty() || !QDir::isAbsolutePath(root) || !QDir().mkpath(root) || QFileInfo(root).canonicalFilePath()!=QDir::cleanPath(root)) return fail();
    QLockFile lock(root+u"/.llama-install.lock"_s);
    if (!lock.tryLock(0)) return fail();
    auto target=root+u"/llama-b12359"_s;
    if (verify(target,false) && verify(target+u"/gpu"_s,true)) return {true};
    const auto archive=root+u"/llama-b12359.tar.gz"_s;
    if (QFileInfo(archive).isSymLink()) return fail();
    if (sha256Of(archive.toStdString(),cancel)!=digest) {
        auto result=download(release,archive.toStdString(),bytes,digest,cancel,tell,zh,{8ull<<20,2});
        if (!result.ok) return result;
    }
    if (cancel) return fail();
    QTemporaryDir temp(root+u"/.llama-XXXXXX"_s);
    if (!temp.isValid()) return fail();
    QStringList args{u"--no-same-owner"_s,u"--no-same-permissions"_s,u"-xzf"_s,archive,u"-C"_s,temp.path(),u"--strip-components=1"_s};
    for (auto& part:parts) args.append(u"llama-b12359/"_s+QString::fromLatin1(part.source));
    QProcess tar;
    tar.setProcessEnvironment(QProcessEnvironment{});
    tar.start(u"/usr/bin/tar"_s,args);
    if (!tar.waitForFinished(20000) || tar.exitCode()!=0 || tar.exitStatus()!=QProcess::NormalExit) return fail();
    QDir stage(temp.path());
    if (!stage.mkdir(u"gpu"_s,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner)) return fail();
    for (const auto& part:parts) {
        auto src=stage.filePath(QString::fromLatin1(part.source));
        const auto name=QString::fromLatin1(part.name);
        const auto cpu=stage.filePath(name), gpu=stage.filePath(u"gpu/"_s+name);
        if (src!=cpu && !QFile::rename(src,cpu)) return fail();
        if (::chmod(QFile::encodeName(cpu).constData(),0700)) return fail();
        if (name==u"libggml-vulkan.so") {
            if (!QFile::rename(cpu,gpu)) return fail();
        } else if (::link(QFile::encodeName(cpu).constData(),QFile::encodeName(gpu).constData())) return fail();
    }
    if (!verify(temp.path(),false) || !verify(stage.filePath(u"gpu"_s),true) || cancel) return fail();
    const bool exists=QFileInfo::exists(target);
    if (exists && !privatePath(target,true)) return fail();
    if (::renameat2(AT_FDCWD,QFile::encodeName(temp.path()).constData(),AT_FDCWD,QFile::encodeName(target).constData(),
        exists?RENAME_EXCHANGE:RENAME_NOREPLACE)) return fail();
    temp.setAutoRemove(false);
    return {true};
}

std::uint64_t rss(int pid)
{
    std::ifstream in("/proc/"+std::to_string(pid)+"/statm");
    std::uint64_t total=0,resident=0;
    return in>>total>>resident ? resident*sysconf(_SC_PAGESIZE):0;
}
unsigned long exitCode(int pid)
{
    siginfo_t info{};
    return pid>0 && waitid(P_PID,pid,&info,WEXITED|WNOHANG|WNOWAIT)==0 ? info.si_status : 0;
}
std::int64_t sleepOffset()
{
    timespec boot{},mono{};
    clock_gettime(CLOCK_BOOTTIME,&boot);
    clock_gettime(CLOCK_MONOTONIC,&mono);
    return boot.tv_sec-mono.tv_sec;
}

int launchProcess(const Launch& launch,int& readEnd,std::thread& owner)
{
    auto program=launch.program;
    const auto folder=startFolder(launch);
    if (program.filename()=="llama-server") {
        program=folder/"llama-server";
        if (!verify(QString::fromStdString(folder.string()),launch.gpu)) return -1;
    }
    int pipe[2];
    if (pipe2(pipe,O_CLOEXEC)<0) return -1;
    std::promise<int> started;
    auto result=started.get_future();
    // PDEATHSIG 绑定创建者线程，必须让该线程和子进程同寿命。
    owner=std::thread([=,signal=std::move(started)]() mutable {
        std::vector<std::string> text{program.string()};
        for (const auto& arg:arguments(launch)) text.push_back(winshun::utf8(arg));
        if (program.filename()=="llama-server") text.insert(text.end(),{"--threads","3","--threads-batch","3","--no-warmup"});
        std::vector<char*> argv;
        for (auto& s:text) argv.push_back(s.data());
        argv.push_back(nullptr);
        auto env=QProcessEnvironment::systemEnvironment();
        for (const char* key:{"LD_PRELOAD","LD_LIBRARY_PATH","GGML_BACKEND_PATH","LLAMA_ARG_HOST","LLAMA_ARG_PORT"})
            env.remove(QString::fromLatin1(key));
        for (const auto& key:env.keys()) if (key.startsWith(u"LLAMA_ARG_")) env.remove(key);
        env.insert(u"HF_HUB_OFFLINE"_s,u"1"_s);
        std::vector<QByteArray> values;
        for (const auto& item:env.toStringList()) values.push_back(item.toUtf8());
        std::vector<char*> envp;
        for (auto& pair:values) envp.push_back(pair.data());
        envp.push_back(nullptr);
        int parent=getpid();
        auto child=fork();
        if (child==0) {
            if (prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=parent || chdir(folder.c_str())) _exit(127);
            if (dup2(pipe[1],1)<0 || dup2(pipe[1],2)<0) _exit(127);
            int null=open("/dev/null",O_RDONLY);
            if (null<0 || dup2(null,0)<0) _exit(127);
            close_range(3,~0U,0);
            int model=open(launch.model.c_str(),O_RDONLY);
            if (model>=0 && flock(model,LOCK_SH|LOCK_NB)) _exit(126);
            execve(program.c_str(),argv.data(),envp.data());
            _exit(127);
        }
        close(pipe[1]);
        signal.set_value(child);
        if (child>0) {
            siginfo_t status{};
            while (waitid(P_PID,child,&status,WEXITED|WNOWAIT)<0 && errno==EINTR) {}
        }
    });
    auto pid=result.get();
    if (pid<=0) close(pipe[0]);
    else readEnd=pipe[0];
    return pid;
}
}
