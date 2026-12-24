#include "Exports.h"
#include <QUuid>

using namespace Qt::StringLiterals;
namespace ws::exports {
void recover(const QString& root)
{
    const int fd=openRoot(root);
    if (fd<0) return;
    static const QRegularExpression ours(u"^(?:(?:drag |send )?[0-9]+|session-[0-9a-f]{32})\\z"_s);
    for (const auto& name : QDir(root).entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks))
        if (ours.match(name).hasMatch()) discard(fd,QFile::encodeName(name));
    ::close(fd);
}
Batch::Batch(const QString& root,clipfiles::Plan data)
    : folder(root+u"/session-"_s+QUuid::createUuid().toString(QUuid::Id128)),plan(std::move(data)) {}
bool Batch::prepare(QStringList& paths)
{
    const auto root=QFileInfo(folder).absolutePath();
    if (!clipprivate::directory(root) || QFileInfo(root).canonicalFilePath()!=root
        || ::mkdir(QFile::encodeName(folder),0700) || !lease.acquire(folder)) return false;
    const auto result=clipfiles::save(plan,folder);
    plan={};
    if (result.failed || result.missing || result.paths.isEmpty()) return false;
    for (const auto& path : result.paths) if (!clipprivate::secure(path,false)) return false;
    paths=result.paths;
    return true;
}

void attach(ClipWrite& write,const ClipStore& store,const std::vector<const Clip*>& clips,const QString& root)
{
    auto plan=clipfiles::plan(store,clips,false);
    if (plan.missing || plan.files.size()!=clips.size()) return;
    for (const auto& file : plan.files) write.files.append(file.source);
    write.exports=std::make_shared<Batch>(root,std::move(plan));
}
}
