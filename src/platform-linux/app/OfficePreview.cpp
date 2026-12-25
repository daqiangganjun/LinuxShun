#include "PreviewPlatform.h"
#include <QCoreApplication>
#include <QDateTime>
#include <unistd.h>
#include "ProfileSafety.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QProcess>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QDeadlineTimer>
#include <sys/resource.h>

namespace ws {
using namespace Qt::StringLiterals;
QString officePreview(const QString& path,const std::function<bool()>& stale,QString& note)
{
    const auto tr=[](const char* message){return QCoreApplication::translate("ws::FilePreview",message);};
    const QString lo=u"/usr/lib/libreoffice/program/soffice.bin"_s;
    QString fixture;
    if (qEnvironmentVariableIsSet("LINUXSHUN_NESTED")) fixture=qEnvironmentVariable("LINUXSHUN_TEST_OFFICE");
    if (!QFileInfo(fixture+lo).isExecutable()) {
        note=tr("未安装 LibreOffice，仅显示文字");
        return {};
    }
    note=tr("无法安全转换文档，仅显示文字。请检查 LibreOffice 和 bubblewrap。");
    constexpr qint64 limit=64LL<<20;
    const auto cache=QStandardPaths::writableLocation(QStandardPaths::CacheLocation)+u"/office-pages"_s;
    if (!QDir().mkpath(cache,QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner) || !profile::ownedDirectory(cache)) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size()>128LL*1024*1024) return {};
    QTemporaryDir temp(cache+u"/convert-XXXXXX"_s);
    if (!temp.isValid()) return {};
    const auto ext=QFileInfo(path).suffix().toLower();
    const auto input=temp.filePath(u"source."_s+ext);
    const auto output=temp.filePath(u"source.pdf"_s);
    temp.setAutoRemove(false);
    auto clean=qScopeGuard([&]{QFile::remove(output);QFile::remove(input);QDir().rmdir(temp.path());});
    QCryptographicHash digest(QCryptographicHash::Sha256);
    digest.addData(ext.toUtf8());
    digest.addData(QByteArray::number(QFileInfo(fixture+lo).lastModified().toMSecsSinceEpoch()));
    QFile staged(input);
    if (!staged.open(QIODevice::WriteOnly|QIODevice::NewOnly)) return {};
    while (!file.atEnd()) {
        auto block=file.read(256*1024);
        if (block.isEmpty() || stale() || staged.size()+block.size()>(128LL<<20) || staged.write(block)!=block.size()) return {};
        digest.addData(block);
    }
    staged.close();
    const auto cached=cache+u'/'+QString::fromLatin1(digest.result().toHex())+u".pdf"_s;
    QLockFile lock(cache+u"/convert.lock"_s);
    QDeadlineTimer deadline(20000);
    while (!lock.tryLock(80)) if (stale() || deadline.hasExpired()) return {};
    if (!profile::safeFile(cached)) return {};
    if (QFileInfo(cached).size()>0) {note.clear();return cached;}
    QStringList args{u"--die-with-parent"_s,u"--unshare-all"_s,u"--new-session"_s,u"--clearenv"_s,
        u"--symlink"_s,u"usr/bin"_s,u"/bin"_s,u"--symlink"_s,u"usr/lib"_s,u"/lib"_s,u"--symlink"_s,u"usr/lib64"_s,u"/lib64"_s,
        u"--ro-bind"_s,u"/etc/fonts"_s,u"/etc/fonts"_s,u"--ro-bind"_s,u"/etc/ld.so.cache"_s,u"/etc/ld.so.cache"_s,
        u"--dev"_s,u"/dev"_s,u"--proc"_s,u"/proc"_s,u"--tmpfs"_s,u"/private"_s,
        u"--setenv"_s,u"HOME"_s,u"/private"_s,u"--setenv"_s,u"TMPDIR"_s,u"/private"_s,
        u"--setenv"_s,u"PATH"_s,u"/usr/bin:/bin"_s,u"--setenv"_s,u"LANG"_s,u"C.UTF-8"_s,
        u"--setenv"_s,u"SAL_USE_VCLPLUGIN"_s,u"svp"_s,u"--setenv"_s,u"SAL_DISABLE_OPENCL"_s,u"1"_s};
    if (fixture.isEmpty()) {
        args<<u"--ro-bind"_s<<u"/usr"_s<<u"/usr"_s<<u"--ro-bind-try"_s<<u"/etc/libreoffice"_s<<u"/etc/libreoffice"_s;
    } else {
        for (const auto& dir:{u"/usr/bin"_s,u"/usr/lib/x86_64-linux-gnu"_s,u"/usr/lib64"_s,u"/usr/share/fonts"_s,u"/usr/share/fontconfig"_s})
            args<<u"--ro-bind"_s<<dir<<dir;
        for (const auto& dir:{u"/usr/lib/libreoffice"_s,u"/usr/share/libreoffice"_s,u"/etc/libreoffice"_s,u"/usr/share/liblangtag"_s,u"/usr/share/libexttextcat"_s})
            args<<u"--ro-bind"_s<<fixture+dir<<dir;
        args<<u"--ro-bind"_s<<fixture+u"/usr/lib/x86_64-linux-gnu"_s<<u"/opt/libs"_s;
    }
    args<<u"--setenv"_s<<u"LD_LIBRARY_PATH"_s<<u"/opt/libs:/usr/lib/libreoffice/program"_s
        <<u"--bind"_s<<temp.path()<<u"/output"_s<<u"--chdir"_s<<u"/private"_s
        <<u"/bin/sh"_s<<u"-c"_s<<uR"("$@"; rc=$?; if [ "$rc" = 81 ]; then exec "$@"; fi; exit "$rc")"_s
        <<u"converter"_s<<lo<<u"-env:UserInstallation=file:///private/profile"_s<<u"--headless"_s<<u"--norestore"_s
        <<u"--nodefault"_s<<u"--nolockcheck"_s<<u"--convert-to"_s<<u"pdf"_s<<u"--outdir"_s<<u"/output"_s<<u"/output/source."_s+ext;
    QProcess process;
    process.setChildProcessModifier([]{
        const rlimit memory{2ULL<<30,2ULL<<30},size{limit,limit},cpu{16,16},core{0,0};
        if (setrlimit(RLIMIT_AS,&memory) || setrlimit(RLIMIT_FSIZE,&size) || setrlimit(RLIMIT_CPU,&cpu) || setrlimit(RLIMIT_CORE,&core)) _exit(126);
    });
    process.start(u"/usr/bin/bwrap"_s,args);
    if (!process.waitForStarted(2000)) { qWarning("Office sandbox could not start");return {}; }
    while (process.state()!=QProcess::NotRunning && !process.waitForFinished(80)) {
        if (deadline.hasExpired() || stale()) { process.kill();process.waitForFinished(1500);return {}; }
    }
    if (process.exitCode() || !profile::safeFile(output) || QFileInfo(output).size()<5 || QFileInfo(output).size()>limit) {
        qWarning("Office conversion failed (exit %d)",process.exitCode());
        return {};
    }
    QFile pdf(output);
    if (!pdf.open(QIODevice::ReadOnly) || pdf.read(5)!="%PDF-") return {};
    pdf.close();
    if (!pdf.setPermissions(QFile::ReadOwner|QFile::WriteOwner) || !pdf.rename(cached)) return {};
    qint64 total=pdf.size();
    for (const auto& item:QDir(cache).entryInfoList({u"*.pdf"_s},QDir::Files|QDir::NoSymLinks,QDir::Time)) {
        if (item.filePath()==cached || item.baseName().size()!=64 || !profile::safeFile(item.filePath())) continue;
        total+=item.size();
        if (total>192LL*1024*1024) QFile::remove(item.filePath());
    }
    note.clear();
    return cached;
}
}
