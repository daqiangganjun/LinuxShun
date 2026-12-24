#pragma once
#include "ContentIndexer.h"
#include "IdleProbe.h"
#include "PosixPath.h"
#include "WebCodec.h"
#include <QLocale>
#include <QStringEncoder>
#include <sys/stat.h>

namespace ws::posix {
std::optional<QByteArray> hashDocument(const std::wstring&, std::uint32_t, const std::function<bool()>&);
ContentIndexer::Scanned readLocal(std::wstring_view, std::int64_t, const std::function<bool()>&, DocExtractor*, const ContentScanner*);
bool runExtractor(HANDLE, std::chrono::milliseconds, bool, unsigned, std::uint64_t, std::uint32_t, std::uint64_t,
    std::uint64_t, const std::function<bool()>&, extractproto::Status&, std::string&, bool&);
inline unsigned legacyPage()
{
    const auto locale = QLocale::system();
    switch (locale.language()) {
    case QLocale::Chinese: return locale.script() == QLocale::TraditionalHanScript ? 950 : 936;
    case QLocale::Korean: return 949;
    case QLocale::Japanese: return 932;
    default: return 1252;
    }
}

inline bool lead(unsigned page, unsigned char c)
{
    if (page == 932)
        return (c >= 0x81 && c <= 0x9f) || (c >= 0xe0 && c <= 0xfc);
    return (page == 936 || page == 949 || page == 950) && c >= 0x81 && c <= 0xfe;
}

inline std::uint32_t stamp(const struct stat& st)
{
    auto hash = qHashMulti(0, st.st_dev, st.st_ino, st.st_size, st.st_ctim.tv_sec, st.st_ctim.tv_nsec,
                           st.st_mtim.tv_sec, st.st_mtim.tv_nsec);
    return std::uint32_t(hash ^ (hash >> 32));
}

inline HANDLE handle(int fd) { return reinterpret_cast<HANDLE>(intptr_t(fd)); }
inline int descriptor(HANDLE h) { return int(reinterpret_cast<intptr_t>(h)); }
}
