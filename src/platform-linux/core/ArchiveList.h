#pragma once
#include "ArchiveProtocol.h"
#include <archive.h>
#include <archive_entry.h>
#include <algorithm>
#include <chrono>
#include <memory>
#include <unistd.h>

static ws::extractproto::Status listArchive(unsigned long limit,std::string& payload)
{
    using namespace ws::archiveproto;
    using Status=ws::extractproto::Status;
    using namespace std::chrono;
    const auto end=steady_clock::now()+milliseconds(std::min(limit,3000ul));
    std::unique_ptr<archive,decltype(&archive_read_free)> reader(archive_read_new(),archive_read_free);
    auto* a=reader.get();
    if (!a) return Status::Failed;
    archive_read_support_filter_none(a);
    archive_read_support_filter_gzip(a);
    archive_read_support_filter_bzip2(a);
    archive_read_support_filter_xz(a);
    archive_read_support_filter_zstd(a);
    archive_read_support_format_all(a);
    if (archive_read_open_fd(a,STDIN_FILENO,65536)!=ARCHIVE_OK) return Status::Unsupported;
    archive_entry* e=nullptr;
    std::uint32_t count=0;
    std::size_t bytes=0;
    Cut cut=Cut::None;
    while (true) {
        if (steady_clock::now()>end) { cut=Cut::Time; break; }
        const int result=archive_read_next_header(a,&e);
        if (result==ARCHIVE_EOF) break;
        if (result<ARCHIVE_WARN || !e) { cut=Cut::Damaged; break; }
        const char* name=archive_entry_pathname_utf8(e);
        if (!name) name=archive_entry_pathname(e);
        if (!name) { cut=Cut::Damaged; break; }
        Member member;
        member.path=name;
        std::replace(member.path.begin(),member.path.end(),'/','\\');
        while (!member.path.empty() && member.path.back()=='\\') member.path.pop_back();
        if (member.path.empty()) continue;
        bytes+=member.path.size();
        if (count>=kMaxMembers || bytes>kMaxNameBytes) {cut=Cut::Count;break;}
        member.folder=archive_entry_filetype(e)==AE_IFDIR;
        member.size=std::max<la_int64_t>(0,archive_entry_size(e));
        member.modified=archive_entry_mtime(e);
        member.locked=archive_entry_is_encrypted(e)>0;
        append(payload,member);
        ++count;
    }
    if (!count && cut==Cut::Damaged) return Status::Broken;
    payload=finish(std::move(payload),count,cut);
    return Status::Ok;
}
