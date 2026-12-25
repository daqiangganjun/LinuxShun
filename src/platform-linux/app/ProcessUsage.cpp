#include "platform/ProcessUsage.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSet>
#include <sys/mman.h>
#include <unistd.h>
#include <algorithm>

namespace ws::memory {
using namespace Qt::StringLiterals;
namespace {
QByteArray contents(const QString& name)
{
    QFile file(name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

quint64 bytes(const QByteArray& data,QByteArrayView name)
{
    for (const auto& line : data.split('\n'))
        if (line.startsWith(name)) return line.simplified().split(' ').value(1).toULongLong();
    return 0;
}
quint64 resident(const QByteArray& data) { return 1024*(bytes(data,"Private_Clean:")+bytes(data,"Private_Dirty:")); }
}
Look look(std::size_t&)
{
    const auto ticks=sysconf(_SC_CLK_TCK);
    const auto boot=bytes(contents(u"/proc/stat"_s),"btime ");
    Look out;
    out.atMs=QDateTime::currentMSecsSinceEpoch();
    out.atFt=out.atMs*10000;
    out.self=getpid();
    out.full=true;
    QList<uint> pending{out.self};
    QSet<uint> seen;
    while (!pending.isEmpty() && seen.size()<256) {
        const auto pid=pending.takeFirst();
        if (!pid || seen.contains(pid)) continue;
        seen.insert(pid);
        const auto base=u"/proc/%1/"_s.arg(pid);
        const auto exe=QFileInfo(QFileInfo(base+u"exe"_s).symLinkTarget()).fileName();
        if (pid!=out.self && !exe.startsWith(u"linuxshun", Qt::CaseInsensitive)) continue;
        const auto stat=contents(base+u"stat"_s);
        auto fields=stat.mid(stat.lastIndexOf(')')+2).split(' ');
        if (fields.size()<22) continue;
        Process p;
        p.pid=pid;
        p.parent=fields[1].toUInt();
        p.created=boot*10000000+fields[19].toULongLong()*10000000/ticks;
        p.cpu=(fields[11].toULongLong()+fields[12].toULongLong())*10000000/ticks;
        const auto pages=contents(base+u"smaps_rollup"_s);
        p.privateBytes=resident(pages);
        p.privateCommitBytes=p.privateBytes+bytes(pages,"Swap:")*1024;
        p.workingSetBytes=bytes(pages,"Rss:")*1024;
        const auto io=contents(base+u"io"_s);
        p.readBytes=bytes(io,"rchar:");
        p.writeBytes=bytes(io,"wchar:");
        exe.left(39).toWCharArray(p.exe);
        out.processes.push_back(p);
        const QDir tasks(base+u"task"_s);
        for (const auto& task : tasks.entryList(QDir::Dirs|QDir::NoDotAndDotDot))
            for (const auto& child : contents(tasks.filePath(task+u"/children"_s)).split(' '))
                if (!child.isEmpty()) pending.append(child.toUInt());
    }
    out.ok=!out.processes.empty();
    return out;
}
#include "processFamily.inc"

std::uint64_t residentBytes(const std::vector<std::pair<const void*,std::size_t>>& blocks)
{
    const auto page=static_cast<uintptr_t>(sysconf(_SC_PAGESIZE));
    std::uint64_t total=0;
    for (const auto& [data,length] : blocks) {
        const auto address=reinterpret_cast<uintptr_t>(data);
        const auto aligned=address/page*page;
        if (!length || length>1ULL<<40) continue;
        std::vector<unsigned char> pages((length+address-aligned+page-1)/page);
        if (::mincore(reinterpret_cast<void*>(aligned),length+address-aligned,pages.data())==0)
            total+=std::min(length,page*std::count_if(pages.begin(),pages.end(),[](auto status){return status&1;}));
    }
    return total;
}

Map map(std::vector<std::pair<const void*,std::size_t>> blocks)
{
    Map result;
    std::uint64_t* bucket=&result.other;
    for (const auto& line : contents(u"/proc/self/smaps"_s).split('\n')) {
        if (line.startsWith("Private_Clean:") || line.startsWith("Private_Dirty:")) {
            const auto size=1024*line.simplified().split(' ').value(1).toULongLong();
            result.total+=size;
            *bucket+=size;
        } else if (!line.isEmpty() && line.front()>='0' && line.front()<='9' && line.contains('-')) {
            bucket=line.contains("/linuxshun") ? &result.ownProgram : line.contains("libQt6") ? &result.qt
                : line.contains("libGL") || line.contains("mesa") ? &result.graphics : line.contains("[stack") ? &result.stacks
                : line.contains(".so") ? &result.system : &result.other;
        }
    }
    result.fileIndex=std::min(result.other,residentBytes(blocks));
    result.other-=result.fileIndex;
    return result;
}
}
